/*
• GSV6201 / GSV2201 USB-CDC Firmware Flasher
• Copyright (C) 2026 
• SPDX-License-Identifier: GPL-3.0-or-later
• This program is free software: you can redistribute it and/or modify
• it under the terms of the GNU General Public License as published by
• the Free Software Foundation, either version 3 of the License, or
• (at your option) any later version.
• This program is distributed in the hope that it will be useful,
• but WITHOUT ANY WARRANTY; without even the implied warranty of
• MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
• GNU General Public License for more details.
• You should have received a copy of the GNU General Public License
• along with this program.  If not, see https://www.gnu.org/licenses/.
*/

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int write_all(HANDLE h, const uint8_t *buf, DWORD len) {
    DWORD written = 0;
    Sleep(5);
    return WriteFile(h, buf, len, &written, NULL) && written == len;
}

static int configure_port(HANDLE h) {
    DCB dcb;
    ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(h, &dcb)) return 0;

    dcb.BaudRate = CBR_115200;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(h, &dcb)) return 0;

    COMMTIMEOUTS to;
    ZeroMemory(&to, sizeof(to));
    to.ReadIntervalTimeout = 50;
    to.ReadTotalTimeoutConstant = 500;
    to.ReadTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 500;
    to.WriteTotalTimeoutMultiplier = 0;
    if (!SetCommTimeouts(h, &to)) return 0;

    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    return 1;
}

static int read_flash_chunk(HANDLE h, uint32_t offset, uint8_t len, uint8_t *out) {
    const uint8_t cmd[3] = { 0xCC, 0x02, 0x33 };
    uint8_t ack = 0;
    DWORD got = 0;

    if (!write_all(h, cmd, 3)) {
        printf("\n[0x%06X] write CC 02 33 failed\n", offset);
        return 0;
    }
    if (!ReadFile(h, &ack, 1, &got, NULL) || got != 1 || ack != 0xA0) {
        printf("\n[0x%06X] cmd ack failed (got=%lu, byte=0x%02X)\n", offset, got, ack);
        return 0;
    }

    uint8_t req[6];
    req[0] = (uint8_t)(offset & 0xFF);
    req[1] = (uint8_t)((offset >> 8) & 0xFF);
    req[2] = (uint8_t)((offset >> 16) & 0xFF);
    req[3] = (uint8_t)((offset >> 24) & 0xFF);
    req[4] = len;
    req[5] = (uint8_t)(req[0] + req[1] + req[2] + req[3] + req[4]);

    if (!write_all(h, req, 6)) {
        printf("\n[0x%06X] write req failed\n", offset);
        return 0;
    }

    DWORD total = 0;
    while (total < len) {
        DWORD n = 0;
        if (!ReadFile(h, out + total, len - total, &n, NULL) || n == 0) {
            printf("\n[0x%06X] data read stopped at %lu / %u bytes\n", offset, total, len);
            return 0;
        }
        total += n;
    }
    return 1;
}


int main(int argc, char **argv) {
    if (argc < 2 || (strcmp(argv[1], "version") != 0 &&
                     strcmp(argv[1], "id") != 0 &&
                     strcmp(argv[1], "dump") != 0)) {
        printf("Usage: probe.exe <version|id|dump> [\\\\.\\COM8] [out.bin]\n");
        return 1;
    }
    const char *port = (argc >= 3) ? argv[2] : "\\\\.\\COM8";

    HANDLE h = CreateFileA(port, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("CreateFileA(%s) failed: %lu\n", port, GetLastError());
        return 1;
    }
    if (!configure_port(h)) {
        printf("Port config failed: %lu\n", GetLastError());
        CloseHandle(h);
        return 1;
    }

    if (strcmp(argv[1], "version") == 0) {
        const uint8_t cmd[5] = { 0x31, 0x32, 0x33, 0x34, 0x0D };
        uint8_t buf[256];
        DWORD got = 0;
        if (!write_all(h, cmd, 5)) {
            printf("Write failed: %lu\n", GetLastError());
            CloseHandle(h);
            return 1;
        }
        Sleep(100);
        if (ReadFile(h, buf, sizeof(buf) - 1, &got, NULL)) {
            buf[got] = '\0';
            printf("Read %lu bytes:\n%s\n", got, (char *)buf);
        }
        write_all(h, cmd, 5);
    } else {
        const uint8_t enter_bl[8] = { 0x5A, 0xA5, 0x55, 0xAA, 0x55, 0x50, 0x44, 0x54 };
        const uint8_t rd_id[3]    = { 0xCC, 0x01, 0x33 };
        const uint8_t exit_bl[3]  = { 0xCC, 0x0A, 0x33 };
        uint8_t resp[4] = {0};
        DWORD got = 0;

        int entered = 0;
        for (int attempt = 1; attempt <= 10; attempt++) {
            uint8_t rx[32] = {0};
            DWORD n = 0;
            PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
            write_all(h, enter_bl, 8);
            Sleep(100);
            ReadFile(h, rx, sizeof(rx), &n, NULL);
            for (DWORD i = 0; i < n; i++) {
                if (rx[i] == 0xA0) { entered = 1; break; }
            }
            if (entered) break;
            Sleep(200);
        }
        if (!entered) {
            printf("enter_update failed after 10 attempts\n");
            CloseHandle(h);
            return 1;
        }

        if (!write_all(h, rd_id, 3) || !ReadFile(h, resp, 4, &got, NULL) || got != 4 || resp[0] != 0xA0) {
            printf("rd_flashid failed (got=%lu, byte0=0x%02X)\n", got, resp[0]);
            write_all(h, exit_bl, 3);
            CloseHandle(h);
            return 1;
        }
        uint32_t jedec = (uint32_t)resp[1] | ((uint32_t)resp[2] << 8) | ((uint32_t)resp[3] << 16);
        printf("Raw ID bytes: %02X %02X %02X (LE 24-bit: 0x%06X)\n", resp[1], resp[2], resp[3], jedec);

        if (strcmp(argv[1], "dump") == 0) {
            uint8_t val = 0;
            if (read_flash_chunk(h, 0x2003FFFF, 1, &val)) {
                printf("0x2003FFFF = 0x%02X\n", val);
            }
            if (read_flash_chunk(h, 0x2007EFFF, 1, &val)) {
                printf("0x2007EFFF = 0x%02X\n", val);
            }
            if (read_flash_chunk(h, 0x2007DFFF, 1, &val)) {
                printf("0x2007DFFF = 0x%02X\n", val);
            }
            if (read_flash_chunk(h, 0x2007FFFF, 1, &val)) {
                printf("0x2007FFFF = 0x%02X\n", val);
            }
        }

        got = 0;
        resp[0] = 0;
        if (write_all(h, exit_bl, 3) && ReadFile(h, resp, 1, &got, NULL)) {
            printf("exit_update reply: %02X (got=%lu)\n", resp[0], got);
        }
    }

    CloseHandle(h);
    return 0;
}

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
#include <stdlib.h>
#include <string.h>

static int write_all(HANDLE h, const uint8_t *buf, DWORD len) {
    DWORD written = 0;
    Sleep(5);
    return WriteFile(h, buf, len, &written, NULL) && written == len;
}

static int read_exact(HANDLE h, uint8_t *buf, DWORD len) {
    DWORD total = 0;
    while (total < len) {
        DWORD n = 0;
        if (!ReadFile(h, buf + total, len - total, &n, NULL) || n == 0)
            return 0;
        total += n;
    }
    return 1;
}

static int configure_port(HANDLE h, DWORD read_timeout_ms) {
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
    to.ReadTotalTimeoutConstant = read_timeout_ms;
    to.ReadTotalTimeoutMultiplier = 0;
    to.WriteTotalTimeoutConstant = 1000;
    to.WriteTotalTimeoutMultiplier = 0;
    if (!SetCommTimeouts(h, &to)) return 0;

    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    return 1;
}

static uint32_t crc32_mpeg2(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i] << 24;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
        }
    }
    return crc;
}

static void put_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint8_t sum8_bytes(const uint8_t *p, size_t n) {
    uint8_t s = 0;
    for (size_t i = 0; i < n; i++) s = (uint8_t)(s + p[i]);
    return s;
}

static int wait_ack(HANDLE h) {
    uint8_t b = 0;
    return read_exact(h, &b, 1) && b == 0xA0;
}

static int rd_flash_u8(HANDLE h, uint32_t offset, uint8_t *out) {
    const uint8_t cmd[3] = { 0xCC, 0x02, 0x33 };
    if (!write_all(h, cmd, 3) || !wait_ack(h)) return 0;
    uint8_t req[6];
    put_u32_le(req, offset);
    req[4] = 1;
    req[5] = sum8_bytes(req, 5);
    return write_all(h, req, 6) && read_exact(h, out, 1);
}

static int rd_flashsr(HANDLE h, uint8_t *sr) {
    const uint8_t cmd[3] = { 0xCC, 0x03, 0x33 };
    return write_all(h, cmd, 3) && read_exact(h, sr, 1);
}

static int wr_flashsr(HANDLE h, uint8_t sr) {
    const uint8_t cmd[4] = { 0xCC, 0x04, 0x33, sr };
    return write_all(h, cmd, 4) && wait_ack(h);
}

static int erase_block(HANDLE h, uint32_t start_addr, uint32_t end_addr) {
    const uint8_t cmd[3] = { 0xCC, 0x05, 0x33 };
    if (!write_all(h, cmd, 3) || !wait_ack(h)) return 0;
    uint8_t req[9];
    put_u32_le(req, start_addr);
    put_u32_le(req + 4, end_addr);
    req[8] = sum8_bytes(req, 8);
    return write_all(h, req, 9) && wait_ack(h);
}

static int enter_program(HANDLE h, uint32_t start_addr, uint32_t end_addr) {
    const uint8_t cmd[3] = { 0xCC, 0x06, 0x33 };
    if (!write_all(h, cmd, 3) || !wait_ack(h)) return 0;
    uint8_t req[10];
    put_u32_le(req, start_addr);
    put_u32_le(req + 4, end_addr);
    req[8] = 0x00;
    req[9] = sum8_bytes(req, 9);
    return write_all(h, req, 10) && wait_ack(h);
}

static int send_page_256(HANDLE h, const uint8_t page[256]) {
    for (int c = 0; c < 4; c++) {
        if (!write_all(h, page + (c * 64), 64)) return 0;
        if (c < 3) {
            if (!wait_ack(h)) return 0;
        } else {
            uint8_t tail[5] = {0};
            if (!read_exact(h, tail, 5) || tail[0] != 0xA0) return 0;
            uint32_t dev_crc = (uint32_t)tail[1] |
                               ((uint32_t)tail[2] << 8) |
                               ((uint32_t)tail[3] << 16) |
                               ((uint32_t)tail[4] << 24);
            uint32_t host_crc = crc32_mpeg2(page, 256);
            if (dev_crc != host_crc) {
                printf("\nCRC mismatch: device=0x%08X host=0x%08X\n", dev_crc, host_crc);
                return 0;
            }
        }
    }
    return 1;
}

static uint32_t measure_bank_len(const uint8_t *fw, uint32_t start_off, uint32_t limit_off) {
    uint32_t ff_run = 0;
    uint32_t pos = start_off;
    for (; pos < limit_off; pos++) {
        if (fw[pos] == 0xFF) {
            if (++ff_run > 512) return (pos - start_off) - 512;
        } else {
            ff_run = 0;
        }
    }
    return limit_off - start_off;
}

static int erase_block_diag(HANDLE h, uint32_t start, uint32_t end) {
    const uint8_t cmd[3] = { 0xCC, 0x05, 0x33 };
    uint8_t ack = 0;
    DWORD got = 0;

    if (!write_all(h, cmd, 3) || !ReadFile(h, &ack, 1, &got, NULL) || got != 1 || ack != 0xA0) {
        printf("  [erase] cmd ACK failed: got=%lu byte=0x%02X\n", got, ack);
        return 0;
    }

    uint8_t req[9];
    req[0] = (uint8_t)(start);
    req[1] = (uint8_t)(start >> 8);
    req[2] = (uint8_t)(start >> 16);
    req[3] = (uint8_t)(start >> 24);
    req[4] = (uint8_t)(end);
    req[5] = (uint8_t)(end >> 8);
    req[6] = (uint8_t)(end >> 16);
    req[7] = (uint8_t)(end >> 24);
    uint8_t sum = 0;
    for (int i = 0; i < 8; i++) sum = (uint8_t)(sum + req[i]);
    req[8] = sum;

    if (!write_all(h, req, 9)) {
        printf("  [erase] req write failed\n");
        return 0;
    }

    ack = 0;
    got = 0;
    for (int wait = 0; wait < 10; wait++) {
        if (ReadFile(h, &ack, 1, &got, NULL) && got == 1) {
            printf("  [erase] reply byte=0x%02X\n", ack);
            return ack == 0xA0;
        }
    }
    printf("  [erase] timed out waiting for completion ACK\n");
    return 0;
}

int main(int argc, char **argv) {
    int do_write = 0;
    const char *fw_path = NULL;
    const char *port = "\\\\.\\COM8";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--write") == 0) {
            do_write = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: flash.exe <firmware.bin> [--write] [\\\\.\\COM8]\n");
            return 0;
        } else if (strncmp(argv[i], "\\\\.\\", 4) == 0) {
            port = argv[i];
        } else if (strncmp(argv[i], "COM", 3) == 0 || strncmp(argv[i], "com", 3) == 0) {
            static char com_buf[32];
            snprintf(com_buf, sizeof(com_buf), "\\\\.\\%s", argv[i]);
            port = com_buf;
        } else if (!fw_path) {
            fw_path = argv[i];
        } else {
            printf("Unexpected argument: %s\n", argv[i]);
            printf("Usage: flash.exe <firmware.bin> [--write] [\\\\.\\COM8]\n");
            return 1;
        }
    }

    if (!fw_path) {
        printf("Usage: flash.exe <firmware.bin> [--write] [\\\\.\\COM8]\n");
        return 1;
    }

    FILE *fp = fopen(fw_path, "rb");
    if (!fp) {
        printf("Cannot open %s\n", fw_path);
        return 1;
    }
    uint8_t *fw = (uint8_t *)malloc(0x80000);
    if (!fw || fread(fw, 1, 0x80000, fp) != 0x80000) {
        printf("Expected 524288-byte image at %s\n", fw_path);
        fclose(fp);
        free(fw);
        return 1;
    }
    fclose(fp);

    uint32_t flash_shift = 0;
    for (uint32_t k = 0; k + 14 <= 0x40000; k++) {
        if (fw[k] == 0xAA && fw[k + 1] == 0xAA && fw[k + 2] == 0xAA && fw[k + 3] == 0xAA &&
            fw[k + 10] == 0x55 && fw[k + 11] == 0x55 && fw[k + 12] == 0x55 && fw[k + 13] == 0x55) {
            printf("SVDM tag at 0x%06X: %02X %02X %02X %02X %02X %02X\n",
                   k, fw[k + 4], fw[k + 5], fw[k + 6], fw[k + 7], fw[k + 8], fw[k + 9]);
            if (fw[k + 4] == 0x22 && fw[k + 5] == 0x02) flash_shift = 0x1000;
            break;
        }
    }

    uint32_t par1_start = 0x20001000u + flash_shift;
    uint32_t par1_flag  = 0x2003FFFFu;
    uint32_t par2_start = 0x20040000u;
    uint32_t par2_flag  = 0x2007EFFFu - flash_shift;

    HANDLE h = CreateFileA(port, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !configure_port(h, 3000)) {
        printf("Failed to open/configure %s (err=%lu)\n", port, GetLastError());
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        free(fw);
        return 1;
    }

    const uint8_t enter_bl[8] = { 0x5A, 0xA5, 0x55, 0xAA, 0x55, 0x50, 0x44, 0x54 };
    const uint8_t rd_id[3]    = { 0xCC, 0x01, 0x33 };
    const uint8_t exit_bl[3]  = { 0xCC, 0x0A, 0x33 };

    int entered = 0;
    for (int i = 0; i < 10 && !entered; i++) {
        uint8_t rx[32] = {0};
        DWORD n = 0;
        PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
        write_all(h, enter_bl, 8);
        Sleep(100);
        ReadFile(h, rx, sizeof(rx), &n, NULL);
        for (DWORD j = 0; j < n; j++) {
            if (rx[j] == 0xA0) { entered = 1; break; }
        }
        if (!entered) Sleep(200);
    }
    if (!entered) {
        printf("Bootloader handshake failed\n");
        goto done;
    }

    uint8_t id[4] = {0};
    if (!write_all(h, rd_id, 3) || !read_exact(h, id, 4) || id[0] != 0xA0) {
        printf("rd_flashid failed\n");
        goto done;
    }
    printf("Flash ID: %02X %02X %02X\n", id[1], id[2], id[3]);

    uint8_t sr = 0, flag2 = 0;
    rd_flashsr(h, &sr);
    rd_flash_u8(h, par2_flag, &flag2);

    int target_par1 = (flag2 == 0xAA);
    uint32_t t_start = target_par1 ? par1_start : par2_start;
    uint32_t t_flag  = target_par1 ? par1_flag  : par2_flag;
    uint32_t o_flag  = target_par1 ? par2_flag  : par1_flag;
    uint32_t raw_len = measure_bank_len(fw, t_start & 0xFFFFFFu, (t_flag & 0xFFFFFFu) - 1023u);
    uint32_t prog_len = ((raw_len / 256u) + 1u) * 256u;

    printf("flash_shift=0x%X SR=0x%02X par2_flag=0x%02X -> target=%s start=0x%08X len=0x%X\n",
           flash_shift, sr, flag2, target_par1 ? "PAR1" : "PAR2", t_start, prog_len);

    if (!do_write) {
        printf("Dry run complete. Re-run with --write to flash.\n");
        goto done;
    }

    if ((sr & 0xFC) != 0 && !wr_flashsr(h, 0x00)) {
        printf("Failed to clear FLASH_SR\n");
        goto done;
    }

    printf("Erasing 0x%08X .. 0x%08X...\n", t_start, t_flag + 1);
    // if (!erase_block(h, t_start, t_flag + 1)) {
    if (!erase_block_diag(h, t_start, t_flag + 1)) {
        printf("Erase failed\n");
        goto done;
    }

    printf("Programming %u pages...\n", prog_len / 256u);
    if (!enter_program(h, t_start, t_start + prog_len)) {
        printf("enter_program failed\n");
        goto done;
    }
    for (uint32_t off = 0; off < prog_len; off += 256u) {
        if (!send_page_256(h, fw + (t_start & 0xFFFFFFu) + off)) {
            printf("\nPage write failed at +0x%X\n", off);
            goto done;
        }
        if ((off & 0x3FFF) == 0) {
            printf("\rWrote 0x%X / 0x%X", off + 256u, prog_len);
            fflush(stdout);
        }
    }
    printf("\nUpdating active bank flag...\n");
    if (!erase_block(h, o_flag - 4095u, o_flag + 1u)) {
        printf("Failed erasing old flag sector\n");
        goto done;
    }
    uint8_t flag_page[256];
    memset(flag_page, 0xFF, sizeof(flag_page));
    flag_page[255] = 0xAA;
    if (!enter_program(h, t_flag - 255u, t_flag + 1u) || !send_page_256(h, flag_page)) {
        printf("Failed writing active flag page\n");
        goto done;
    }
    wr_flashsr(h, 0x7C);
    printf("Flash complete.\n");

done:
    write_all(h, exit_bl, 3);
    CancelIo(h);
    CloseHandle(h);
    free(fw);
    return 0;
}

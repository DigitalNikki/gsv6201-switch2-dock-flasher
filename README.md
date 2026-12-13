GSV6201 / GSV2201 USB-CDC Firmware Flasher

License

This project is licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later). See the LICENSE file for the full text.
This software is provided as-is without warranty of any kind (see Sections 15 and 16 of the GPLv3), and you use it at your own risk. Writing to SPI flash can leave hardware unbootable if interrupted or fed an incompatible image; run probe.exe and a dry run of flash.exe without --write first.
Proprietary vendor firmware images (.bin) are intentionally excluded from this repository. Supply your own compatible firmware dump or image when running flash.exe.


Minimal native Win32 C tools (probe.exe and flash.exe) for querying and flashing dual-bank firmware images onto GScoolink GSV6201 / GSV2201 docks equipped with a GigaDevice GD25Q40 (512 KB / 4 Mbit, JEDEC ID 0x1340C8) SPI NOR flash chip. Zero external dependencies, Python, PowerShell, or vendor updater binaries are required.

Building (Windows / MinGW-w64)

Compile with gcc (tested with w64devkit, linking only standard kernel32.dll Win32 serial APIs):
cmd
gcc -O2 -Wall probe.c -o probe.exe
gcc -O2 -Wall flash.c -o flash.exe
Use code with caution.

Usage


probe.exe (Read-Only Checks)

cmd
probe.exe version [\\.\COM8]
probe.exe id [\\.\COM8]
probe.exe dump [\\.\COM8]
Use code with caution.
• version: Sends the 5-byte ASCII toggle 1234\r (31 32 33 34 0D), reads the runtime banner (SVID, FW_VER, BuildTime, CFG_MAP1), and sends 1234\r again to disable CDC logging.
• id: Enters the resident bootloader, reads the 24-bit JEDEC flash ID (C8 40 13 -> 0x1340C8), and exits cleanly.
• dump: Reads single-byte partition flag addresses (len = 1) over CC 02 33.

flash.exe (Dry Run & Dual-Bank Flash)

Arguments (<firmware.bin>, --write, and COM port) may be passed in any order. Both COM8 and \\.\COM8 formats are accepted (\\.\COM8 is the default).
cmd
:: Dry run (validates firmware image, SVDM tag, JEDEC ID, SR, and target bank without erasing)
flash.exe firmware.bin

:: Erase inactive bank, program 256-byte pages with CRC-32 check, and flip active bank flag
flash.exe --write firmware.bin COM8
Use code with caution.
Sample dry-run output when Partition B (PAR2) is active (par2_flag=0xAA):
text
SVDM tag at 0x027E64: 22 02 61 25 81 13
Flash ID: C8 40 13
flash_shift=0x1000 SR=0x7C par2_flag=0xAA -> target=PAR1 start=0x20002000 len=0x29500
Dry run complete. Re-run with --write to flash.
Use code with caution.

Serial Bootloader Protocol

• Port settings: 115200 baud, 8N1, no hardware or software flow control, DTR and RTS disabled, 5 ms delay before each write.
• USB VIDs: 0x3679, 0x1E00, or 0x057E.
• ACK / NACK: 0xA0 (ACK), 0x00 (NACK).
• Checksums:
	• Payload sum8: 8-bit modular sum of all preceding bytes in the payload packet.
	• Page CRC: CRC-32/MPEG-2 (polynomial 0x04C11DB7, init 0xFFFFFFFF, no final XOR), returned little-endian after chunk 4.

Commands


Step / Command	Host TX	Device RX	Notes
Runtime version toggle
	31 32 33 34 0D (1234\r)	ANSI banner text	Send a second time to turn CDC print back off
Enter bootloader
	5A A5 55 AA 55 50 44 54	A0	Magic prefix + ASCII "UPDT"
Read JEDEC ID
	CC 01 33	A0 <id0> <id1> <id2>	Little-endian 24-bit ID (C8 40 13 = GD25Q40)
Read flash byte
	CC 02 33, then <off:u32_le> <len:u8> <sum8>	A0, then <len> bytes	Wait for A0 after command; used with len = 1 for partition flags
Read status register
	CC 03 33	<sr:u8>	0x7C indicates block-protect bits set
Write status register
	CC 04 33 <sr:u8>	A0	Send 0x00 before erase/write; restore 0x7C after
Erase block
	CC 05 33, then <start:u32_le> <end:u32_le> <sum8>		A0 (allow up to 3 s+ for full bank erase)
Program pages
	CC 06 33, then <start:u32_le> <end:u32_le> 00 <sum8>	A0, then A0

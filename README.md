GSV6201 / GSV2201 Serial Flash Tool

Two standalone Windows C utilities (probe.c and flash.c) talk over USB serial to GScoolink GSV6201 and GSV2201 docks with a 512 KB GigaDevice GD25Q40 NOR flash (0x1340C8). They link only kernel32.dll and skip Python, PowerShell, and vendor installers.

Build

Run build.cmd or invoke MinGW-w64 gcc directly (-O2 -Wall) to build probe.exe and flash.exe. Set CC if gcc.exe lives outside PATH.

Commands

Run probe.exe with version, id, or dump plus an optional port (defaults to COM8):
• version toggles runtime console text using ASCII 1234 followed by CR (0x0D), reads the banner, then toggles logging off again.
• id enters the updater (5A A5 55 AA 55 50 44 54), queries JEDEC bytes, and exits.
• dump reads single flag bytes (len = 1) via opcode 0x02.
Run flash.exe with an image path, optional --write, and optional port in any order. Leaving off --write runs a safe check showing the tag offset, flash ID, status byte, and inactive target partition.

Wire Notes

Links run at 115200 8N1 with flow control, DTR, and RTS off, pausing 5 ms before each write (VIDs 0x3679, 0x1E00, 0x057E). Positive replies begin with 0xA0; failures return 0x00.
• sum8 adds all prior payload bytes modulo 256.
• Page checks use big-endian CRC-32/MPEG-2 (0x04C11DB7, seed 0xFFFFFFFF, no final XOR), sent back little-endian after chunk 4.
• Updater opcodes wrap one byte inside CC op 33: 0x01 reads 3 ID bytes; 0x02 takes u32_le offset, u8 len, and sum8; 0x03 and 0x04 read or write the status byte (0x00 unlocks, 0x7C re-locks).
• Opcode 0x05 erases u32_le start through u32_le end plus sum8 (allow 3+ seconds); 0x06 starts page writes (start, end, 0x00, sum8) in four 64-byte chunks per 256-byte page; 0x0A reboots.

Partition Map

Images span 524,288 bytes across two halves. Finding AA AA AA AA, six tag bytes, and 55 55 55 55 shifts partition offsets by 0x1000 when tag bytes 4 and 5 equal 0x22 0x02.
• Slot A starts at 0x20001000 plus shift and stores its flag at 0x2003FFFF.
• Slot B starts at 0x20040000 and stores its flag at 0x2007EFFF minus shift.
• If slot B's flag byte is 0xAA, slot A is targeted; otherwise slot B is targeted, the old flag sector (4 KB) is erased, and 0xAA is written at byte 255 of the new flag page.

License

Released under GPLv3 or later (LICENSE), with no warranty and at your own risk. Vendor .bin dumps are omitted; supply your own image.

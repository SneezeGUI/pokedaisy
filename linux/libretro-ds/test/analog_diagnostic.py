"""Give the original diagnostic cart the exact SM64DS analog-database identity."""

from pathlib import Path
import struct
import sys
import zlib

from cheat_diagnostic import diagnostic as base_diagnostic

TARGET_CRC = 0xAEA63749 ^ 0xFFFFFFFF  # the database stores ~CRC32
PATCH_AT = 0xC0


def force_crc(rom, target):
    rom[PATCH_AT:PATCH_AT + 4] = bytes(4)
    base = zlib.crc32(rom[:512])
    columns = []
    for bit in range(32):
        changed = rom.copy()
        changed[PATCH_AT + bit // 8] ^= 1 << bit % 8
        columns.append(zlib.crc32(changed[:512]) ^ base)
    wanted = target ^ base
    rows = []
    for output in range(32):
        coefficients = sum(((columns[column] >> output) & 1) << column for column in range(32))
        rows.append(coefficients | (((wanted >> output) & 1) << 32))
    pivot = 0
    for column in range(32):
        selected = next(row for row in range(pivot, 32) if rows[row] >> column & 1)
        rows[pivot], rows[selected] = rows[selected], rows[pivot]
        for row in range(32):
            if row != pivot and (rows[row] >> column & 1):
                rows[row] ^= rows[pivot]
        pivot += 1
    patch = 0
    for row in rows:
        coefficients = row & 0xFFFFFFFF
        assert coefficients and not coefficients & (coefficients - 1)
        if row >> 32 & 1:
            patch |= coefficients
    rom[PATCH_AT:PATCH_AT + 4] = struct.pack("<I", patch)
    assert zlib.crc32(rom[:512]) == target


def diagnostic():
    rom = bytearray(base_diagnostic())
    rom[12:16] = b"ASME"
    force_crc(rom, TARGET_CRC)
    return rom


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(diagnostic())

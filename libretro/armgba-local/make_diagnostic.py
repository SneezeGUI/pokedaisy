"""Build an original ARM7TDMI diagnostic with no commercial code or assets."""
from pathlib import Path
import struct
import sys

if len(sys.argv) != 2:
    raise SystemExit(f"usage: {sys.argv[0]} OUTPUT.gba")

rom = bytearray(32768)
rom[0:4] = struct.pack("<I", 0xEA00002E)
rom[0xA0:0xAC] = b"PD CHEAT GBA"
rom[0xAC:0xB0] = b"PDCT"
rom[0xB2] = 0x96
rom[0xBC] = 1
ops = [
    0xE59F0024, 0xE59F1024, 0xE1C010B0,
    0xE59F0020, 0xE59F1020, 0xE59F2020,
    0xE0C010B2, 0xE2211901, 0xE2522001, 0x1AFFFFFB,
    0xEAFFFFFE, 0x04000000, 0x403, 0x06000000, 0x4A52, 38400,
]
rom[0xC0:0xC0 + 4 * len(ops)] = struct.pack("<" + "I" * len(ops), *ops)
rom[0xBD] = (-sum(rom[0xA0:0xBD]) - 0x19) & 255

output = Path(sys.argv[1])
output.parent.mkdir(parents=True, exist_ok=True)
output.write_bytes(rom)

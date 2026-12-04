"""Original diagnostic cart with ARM7 VBlank IRQs enabled for Action Replay."""

import importlib.util
from pathlib import Path
import struct
import sys


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("make_diagnostic", ROOT / "dsperate/make_diagnostic.py")
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


def diagnostic():
    rom = bytearray(MODULE.diagnostic())
    arm7 = [
        0xE59F0030, 0xE59F1030, 0xE5801000,  # IRQ_HANDLER = 0x03800100
        0xE59F002C, 0xE3A01008, 0xE1C010B0,  # DISPSTAT = VBlank IRQ
        0xE59F0024, 0xE3A01001, 0xE5801000,  # IME = 1
        0xE5801008,                          # IE = VBlank
        0xE10F0000, 0xE3C00080, 0xE121F000,  # unmask IRQ in CPSR
        0xEAFFFFFE,
        0x0380FFFC, 0x03800100, 0x04000004, 0x04000208,
    ]
    arm7 += [0] * (64 - len(arm7))
    arm7 += [
        0xE59F0008, 0xE3A01001, 0xE5801000,  # IF = VBlank (acknowledge)
        0xE12FFF1E,                          # bx lr, back to FreeBIOS
        0x04000214,
    ]
    struct.pack_into("<I", rom, 0x3C, len(arm7) * 4)
    rom[0x400:0x400 + len(arm7) * 4] = struct.pack(f"<{len(arm7)}I", *arm7)
    return rom


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(diagnostic())

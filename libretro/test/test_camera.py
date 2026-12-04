#!/usr/bin/env python3
"""Right-analog routing through real libretro cores on original diagnostic ROMs."""

import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def run_input_case(host: Path, core: Path, rom: Path, root: Path, exact: bool = True) -> None:
    saves = root / "saves"
    saves.mkdir(parents=True)
    args = [
        str(host), str(core), str(rom), str(saves),
        "-o", "mgba_use_bios=OFF",
        "-a", "0:32767:-32768:2",
        "-a", "2:19660:0:2",
        "-n", "4",
    ]
    env = os.environ.copy()
    env["PD_ANALOG_LOG"] = "1"
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    if result.returncode:
        raise AssertionError(f"{core.name}/{rom.name}: host exited {result.returncode}\n{result.stdout}\n{result.stderr}")
    entries = [
        (int(frame), int(index), int(axis), int(value))
        for frame, index, axis, value in re.findall(
            r"^analog (\d+) (\d+) (\d+) (-?\d+)$", result.stderr, re.MULTILINE
        )
    ]
    expected = []
    for frame, (x, y) in enumerate(((32767, -32768), (32767, -32768), (19660, 0), (19660, 0))):
        expected.extend(((frame, 1, 0, x), (frame, 1, 1, y)))
    if exact:
        assert entries == expected, f"{rom.name}: analog route mismatch\nexpected: {expected}\nactual: {entries}\n{result.stderr}"
    else:
        for frame, index, axis, value in expected:
            assert (frame, index, axis, value) in entries, (
                f"{core.name}: missing right-stick query {(frame, index, axis, value)}\n{result.stderr}"
            )


def main() -> None:
    if len(sys.argv) not in (4, 5):
        raise SystemExit("usage: test_camera.py PD_LR_HOST CORE BUILD_DIR [ARMGBA_CORE]")
    host, core, build = map(lambda value: Path(value).resolve(), sys.argv[1:4])
    arm_core = Path(sys.argv[4]).resolve() if len(sys.argv) == 5 else None
    source = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix="core-camera-", dir=build) as tmp:
        root = Path(tmp)
        subprocess.run([sys.executable, str(source / "linux/make_diagnostic.py")], cwd=root, check=True)
        gb = root / "diagnostic.gb"
        run_input_case(host, core, gb, root / "gb")

        gbc_bytes = bytearray(gb.read_bytes())
        gbc_bytes[0x143] = 0x80
        gbc_bytes[0x14D] = (-sum(gbc_bytes[0x134:0x14D]) - 25) & 0xFF
        gbc = root / "diagnostic.gbc"
        gbc.write_bytes(gbc_bytes)
        run_input_case(host, core, gbc, root / "gbc")

        gba = root / "diagnostic.gba"
        subprocess.run([sys.executable, str(source / "libretro/armgba-local/make_diagnostic.py"), str(gba)], check=True)
        run_input_case(host, core, gba, root / "gba")
        if arm_core:
            run_input_case(host, arm_core, gba, root / "armgba", exact=False)
    print("core camera input: GB, GBC and GBA diagnostic tests passed" + (", including armGBA" if arm_core else ""))


if __name__ == "__main__":
    main()

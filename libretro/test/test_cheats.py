#!/usr/bin/env python3
"""Real libretro-core cheat regression tests on original diagnostic ROMs."""

from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def run_case(host: Path, core: Path, rom: Path, root: Path) -> None:
    root.mkdir()
    saves = root / "saves"
    saves.mkdir()
    state_with = root / "with-cheats.state"
    state_without = root / "without-cheats.state"
    args = [str(host), str(core), str(rom), str(saves), "-o", "mgba_use_bios=OFF", "-n", "24", "-R", "19"]
    expected = []

    def cheat(frame: int, index: int, enabled: bool, code: str) -> None:
        args.extend(("-c", f"{frame}:{index}:{int(enabled)}:{code}"))

    def reset(frame: int) -> None:
        args.extend(("-C", str(frame)))

    def clear(frame: int, index: int) -> None:
        args.extend(("-c", f"{frame}:{index}:0:-"))

    def poke(frame: int, offset: int, value: int) -> None:
        args.extend(("-w", f"{frame}:{offset:#x}:{value:02x}"))

    def peek(frame: int, address: int, value: int) -> None:
        args.extend(("-b", f"{frame}:{address:#x}:1"))
        expected.append((frame, address, f"{value:02x}"))

    cheat(0, 0, True, "015A01C0")
    cheat(0, 2, True, "C002:A5")
    cheat(0, 3, True, "5A1-05F")
    peek(0, 0xC001, 0x5A)
    peek(0, 0xC002, 0xA5)

    poke(1, 1, 0x11)
    cheat(1, 0, False, "015A01C0")
    peek(1, 0xC001, 0x11)
    peek(1, 0xC002, 0xA5)
    poke(2, 2, 0x12)
    peek(2, 0xC001, 0x11)
    peek(2, 0xC002, 0x12)

    cheat(3, 0, True, "016601C0")
    peek(3, 0xC001, 0x66)
    peek(3, 0xC002, 0xA5)
    cheat(4, 3, True, "771-05F")
    cheat(4, 2, True, "C002:123")
    peek(4, 0xC001, 0x66)
    peek(4, 0xC002, 0xA5)

    args.extend(("-S", f"5:{state_with}"))
    peek(5, 0xC001, 0x66)
    peek(5, 0xC002, 0xA5)
    cheat(6, 0, True, "017701C0")
    cheat(6, 2, False, "C002:A5")
    cheat(6, 3, True, "5A1-05F")
    peek(6, 0xC001, 0x77)
    peek(6, 0xC002, 0xA5)

    args.extend(("-L", f"7:{state_with}"))
    peek(7, 0xC001, 0x77)
    peek(7, 0xC002, 0xA5)
    poke(8, 2, 0x12)
    peek(8, 0xC001, 0x77)
    peek(8, 0xC002, 0x12)
    peek(9, 0xC002, 0x12)

    poke(10, 1, 0x11)
    poke(10, 2, 0x12)
    reset(10)
    peek(10, 0xC001, 0x11)
    peek(10, 0xC002, 0x12)
    args.extend(("-S", f"11:{state_without}"))
    peek(11, 0xC001, 0x11)
    peek(11, 0xC002, 0x12)

    cheat(12, 1, True, "c003:5c")
    peek(12, 0xC003, 0x5C)
    cheat(13, 1, True, "C003:123")
    peek(13, 0xC003, 0x5C)
    cheat(14, 1, True, "017B03C0")
    peek(14, 0xC003, 0x7B)
    poke(15, 3, 0x11)
    clear(15, 1)
    peek(15, 0xC003, 0x11)
    peek(16, 0xC003, 0x11)
    peek(17, 0xC003, 0x11)

    cheat(18, 0, True, "014401C0")
    cheat(18, 3, True, "5A1-05F")
    peek(18, 0xC001, 0x44)
    peek(19, 0xC001, 0x44)
    poke(20, 1, 0x11)
    peek(20, 0xC001, 0x11)
    peek(21, 0xC001, 0x11)
    cheat(22, 4, True, "018801C0")
    peek(22, 0xC001, 0x88)
    reset(23)

    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise AssertionError(f"{rom.name}: host exited {result.returncode}\n{result.stdout}\n{result.stderr}")
    actual = [
        (int(frame), int(address, 16), value.strip())
        for frame, address, value in re.findall(
            r"^mem (\d+) @0x([0-9a-f]+):((?: [0-9a-f?]{2})+)$", result.stderr, re.MULTILINE
        )
    ]
    if actual != expected:
        raise AssertionError(f"{rom.name}: memory mismatch\nexpected: {expected}\nactual:   {actual}\n{result.stderr}")
    with_bytes = state_with.read_bytes()
    without_bytes = state_without.read_bytes()
    assert len(with_bytes) == len(without_bytes), "cheat definitions changed the state format size"
    assert b"016601C0" not in with_bytes and b"771-05F" not in with_bytes, "cheat text leaked into a state"


def run_game_genie_case(host: Path, core: Path, rom: Path, root: Path) -> None:
    root.mkdir()
    saves = root / "saves"
    saves.mkdir()
    state = root / "game-genie.state"
    args = [str(host), str(core), str(rom), str(saves), "-o", "mgba_use_bios=OFF", "-n", "29", "-R", "21"]
    frames = [8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 28]
    for frame in frames:
        args.extend(("-b", f"{frame}:0xc000:1"))
    args.extend(("-c", "8:0:1:001-A9F-30A"))
    args.extend(("-c", "10:0:1:341-A9F"))
    args.extend(("-c", "11:0:1:001-A9F"))
    args.extend(("-C", "13"))
    args.extend(("-c", "16:0:1:001-A9F"))
    args.extend(("-S", f"16:{state}"))
    args.extend(("-c", "17:0:1:341-A9F"))
    args.extend(("-L", f"18:{state}"))
    args.extend(("-c", "20:0:1:001-A9F"))

    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise AssertionError(f"{rom.name} Game Genie: host exited {result.returncode}\n{result.stderr}")
    actual = [int(value, 16) for value in re.findall(r"^mem \d+ @0xc000: ([0-9a-f]{2})$", result.stderr, re.MULTILINE)]
    assert len(actual) == len(frames), f"missing Game Genie reads\n{result.stderr}"
    base = actual[0]
    expected = [base, base, base, base + 1, base + 1, base + 1, base + 2, base + 3,
                base + 4, base + 4, base + 4, base + 5, base + 6, base + 6]
    expected = [value & 0xFF for value in expected]
    assert actual[:-1] == expected, f"Game Genie execution mismatch: expected {expected}, got {actual[:-1]}\n{result.stderr}"
    assert actual[-1] > 0, "the original counter instruction did not resume after unload/reload"
    assert b"001-A9F" not in state.read_bytes(), "Game Genie definition leaked into a state"


def run_gba_case(host: Path, core: Path, rom: Path, root: Path) -> None:
    root.mkdir()
    saves = root / "saves"
    saves.mkdir()
    args = [str(host), str(core), str(rom), str(saves), "-o", "mgba_use_bios=OFF", "-n", "16"]
    expected = []

    def cheat(frame: int, index: int, enabled: bool, code: str) -> None:
        args.extend(("-c", f"{frame}:{index}:{int(enabled)}:{code}"))

    def poke(frame: int, offset: int, value: int) -> None:
        args.extend(("-w", f"{frame}:{offset:#x}:{value:02x}"))

    def peek(frame: int, address: int, value: int) -> None:
        args.extend(("-b", f"{frame}:{address:#x}:1"))
        expected.append((frame, address, f"{value:02x}"))

    poke(0, 0x3000, 0x11)
    poke(0, 0x3001, 0x12)
    cheat(0, 0, True, "32003000 005A 32003001 00A5")
    peek(1, 0x02003000, 0x5A)
    peek(1, 0x02003001, 0xA5)

    cheat(2, 0, True, "32003000 0066 ZZZZZZZZ ZZZZ")
    poke(3, 0x3000, 0x11)
    poke(3, 0x3001, 0x12)
    peek(3, 0x02003000, 0x11)
    peek(3, 0x02003001, 0x12)
    peek(4, 0x02003000, 0x5A)
    peek(4, 0x02003001, 0xA5)

    cheat(5, 6, True, "32003002 0033 ZZZZZZZZ ZZZZ")
    poke(6, 0x3000, 0x11)
    poke(6, 0x3001, 0x12)
    peek(6, 0x02003000, 0x11)
    peek(6, 0x02003001, 0x12)
    peek(7, 0x02003000, 0x5A)
    peek(7, 0x02003001, 0xA5)

    for offset in (0x3004, 0x3008, 0x3009, 0x300A, 0x300B):
        poke(8, offset, 0x11)
    cheat(8, 1, True, "00203004 000000A5 04203008 12345678")
    peek(9, 0x02003004, 0xA5)
    peek(9, 0x02003008, 0x78)
    peek(9, 0x02003009, 0x56)
    peek(9, 0x0200300A, 0x34)
    peek(9, 0x0200300B, 0x12)

    for offset in (0x3002, 0x3003, 0x300C, 0x300D):
        poke(10, offset, 0x11)
    cheat(10, 2, True, "32003002 003C+32003003 007E\n0220300C 0000C33C")
    peek(11, 0x02003002, 0x3C)
    peek(11, 0x02003003, 0x7E)
    peek(11, 0x0200300C, 0x3C)
    peek(11, 0x0200300D, 0xC3)

    poke(12, 0x3000, 0x11)
    cheat(12, 0xFFFFFFFF, True, "32003000 0066")
    peek(12, 0x02003000, 0x11)
    peek(13, 0x02003000, 0x5A)

    for offset, value in ((0x3000, 0x11), (0x3001, 0x12), (0x3004, 0x13), (0x3008, 0x14)):
        poke(14, offset, value)
    args.extend(("-C", "14"))
    peek(14, 0x02003000, 0x11)
    peek(14, 0x02003001, 0x12)
    peek(14, 0x02003004, 0x13)
    peek(14, 0x02003008, 0x14)
    peek(15, 0x02003000, 0x11)

    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise AssertionError(f"{rom.name}: host exited {result.returncode}\n{result.stdout}\n{result.stderr}")
    actual = [
        (int(frame), int(address, 16), value.strip())
        for frame, address, value in re.findall(
            r"^mem (\d+) @0x([0-9a-f]+):((?: [0-9a-f?]{2})+)$", result.stderr, re.MULTILINE
        )
    ]
    if actual != expected:
        raise AssertionError(f"{rom.name}: memory mismatch\nexpected: {expected}\nactual:   {actual}\n{result.stderr}")


def run_gba_directive_case(host: Path, core: Path, rom: Path, root: Path) -> None:
    root.mkdir()
    saves = root / "saves"
    saves.mkdir()
    reader = bytearray(rom.read_bytes())
    reader.extend(b"\xFF" * (0x10001 - len(reader)))
    reader[0xC0:0xE0] = struct.pack(
        "<8I", 0xE59F0010, 0xE1D010B0, 0xE59F000C, 0xE1C010B0,
        0xEAFFFFFA, 0x080000A0, 0x080000A0, 0x0200300C,
    )
    reader_rom = root / "rom-reader.gba"
    reader_rom.write_bytes(reader)
    args = [str(host), str(core), str(reader_rom), str(saves), "-o", "mgba_use_bios=OFF", "-n", "8"]
    expected = []

    def cheat(frame: int, index: int, enabled: bool, code: str) -> None:
        args.extend(("-c", f"{frame}:{index}:{int(enabled)}:{code}"))

    def clear(frame: int, index: int) -> None:
        args.extend(("-c", f"{frame}:{index}:0:-"))

    def poke(frame: int, offset: int, value: int) -> None:
        args.extend(("-w", f"{frame}:{offset:#x}:{value:02x}"))

    def peek(frame: int, address: int, value: int) -> None:
        args.extend(("-b", f"{frame}:{address:#x}:1"))
        expected.append((frame, address, f"{value:02x}"))

    # Encrypted GSAv1 forms of armGBA's RAM/ROM operations, and PARv3 forms of
    # mGBA's doPARv3Assign vectors. CRLF and multiple lines exercise core import input.
    cheat(0, 0, True, "!GSAv1\r\n8A6F7662 8669B6A2\r\n3A4C4626 D383C362")
    cheat(0, 1, True, "!PARv3\n7277AF36 43B4F64C\n927B03C9 0F6C7CD4\n8A626942 FE753231")
    cheat(0, 2, True, "!GSAv1\nF3D6B901 510954C4")
    cheat(0, 3, True, "!GSAv1 raw\n02003002 0000006C")
    cheat(0, 4, True, "!PARv3 raw\n04203008 12345678")
    for address, value in ((0x02003000, 0x5A), (0x02003001, 0xA5), (0x02003002, 0x6C),
                           (0x03000000, 0x78), (0x03000002, 0x78), (0x03000003, 0x56),
                           (0x03000004, 0x78), (0x03000005, 0x56), (0x03000006, 0x34),
                           (0x03000007, 0x12), (0x02003008, 0x78), (0x02003009, 0x56),
                           (0x0200300A, 0x34), (0x0200300B, 0x12), (0x0200300C, 0x77),
                           (0x0200300D, 0x00)):
        peek(1, address, value)

    for offset, value in ((0x3000, 0x11), (0x3001, 0x12), (0x3002, 0x13), (0x3008, 0x14)):
        poke(2, offset, value)
    cheat(2, 0, True, "!GSAv1\n8A6F7662 8669B6A2\nZZZZZZZZ ZZZZZZZZ")
    for address, value in ((0x02003000, 0x11), (0x02003001, 0x12), (0x02003002, 0x13),
                           (0x02003008, 0x14), (0x0200300C, 0x77)):
        peek(2, address, value)
    for address, value in ((0x02003000, 0x5A), (0x02003001, 0xA5), (0x02003002, 0x6C),
                           (0x02003008, 0x78), (0x03000000, 0x78), (0x0200300C, 0x77)):
        peek(3, address, value)

    clear(4, 0)
    clear(4, 1)
    clear(4, 3)
    for offset, value in ((0x3000, 0x21), (0x3001, 0x22), (0x3002, 0x23), (0x3008, 0x24),
                          (0x3009, 0x25), (0x300A, 0x26), (0x300B, 0x27)):
        poke(5, offset, value)
    for address, value in ((0x02003000, 0x21), (0x02003001, 0x22), (0x02003002, 0x23),
                           (0x02003008, 0x24), (0x02003009, 0x25), (0x0200300A, 0x26),
                           (0x0200300B, 0x27), (0x0200300C, 0x77)):
        peek(5, address, value)
    for address, value in ((0x02003000, 0x21), (0x02003001, 0x22), (0x02003002, 0x23),
                           (0x02003008, 0x78), (0x02003009, 0x56), (0x0200300A, 0x34),
                           (0x0200300B, 0x12), (0x0200300C, 0x77)):
        peek(6, address, value)

    clear(6, 2)
    clear(6, 4)
    for offset, value in ((0x3008, 0x31), (0x3009, 0x32), (0x300A, 0x33), (0x300B, 0x34)):
        poke(7, offset, value)
    for address, value in ((0x02003008, 0x31), (0x02003009, 0x32), (0x0200300A, 0x33),
                           (0x0200300B, 0x34), (0x0200300C, 0x50), (0x0200300D, 0x44)):
        peek(7, address, value)

    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise AssertionError(f"{rom.name} directives: host exited {result.returncode}\n{result.stderr}")
    actual = [
        (int(frame), int(address, 16), value.strip())
        for frame, address, value in re.findall(
            r"^mem (\d+) @0x([0-9a-f]+):((?: [0-9a-f?]{2})+)$", result.stderr, re.MULTILINE
        )
    ]
    if actual != expected:
        raise AssertionError(f"{rom.name} directives: memory mismatch\nexpected: {expected}\nactual:   {actual}\n{result.stderr}")


def main() -> None:
    if len(sys.argv) != 4:
        raise SystemExit("usage: test_cheats.py PD_LR_HOST CORE BUILD_DIR")
    host, core = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    build = Path(sys.argv[3]).resolve()
    source = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix="core-cheats-", dir=build) as tmp:
        root = Path(tmp)
        subprocess.run([sys.executable, str(source / "linux/make_diagnostic.py")], cwd=root, check=True)
        gb = root / "diagnostic.gb"
        run_case(host, core, gb, root / "gb")
        run_game_genie_case(host, core, gb, root / "gb-game-genie")
        gbc_bytes = bytearray(gb.read_bytes())
        gbc_bytes[0x143] = 0x80
        gbc_bytes[0x14D] = (-sum(gbc_bytes[0x134:0x14D]) - 25) & 0xFF
        gbc = root / "diagnostic.gbc"
        gbc.write_bytes(gbc_bytes)
        run_case(host, core, gbc, root / "gbc")
        run_game_genie_case(host, core, gbc, root / "gbc-game-genie")
        gba = root / "diagnostic.gba"
        subprocess.run([sys.executable, str(source / "libretro/armgba-local/make_diagnostic.py"), str(gba)], check=True)
        run_gba_case(host, core, gba, root / "gba")
        run_gba_directive_case(host, core, gba, root / "gba-directives")
    print("core cheats: GB, GBC and GBA diagnostic tests passed")


if __name__ == "__main__":
    main()

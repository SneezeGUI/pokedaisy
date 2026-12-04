#!/usr/bin/env python3
"""Decode the original HQ3X LUT and regenerate/verify the embedded C representation."""
from pathlib import Path
import hashlib
import re
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[2]
PNG = ROOT / "third_party/hqx/upstream/libretro/hqx/resources/hq3x.png"
SHADER = ROOT / "linux/display_gl_shaders.c"
GL = ROOT / "linux/display_gl.c"
EXPECTED_SHA256 = "d83f491caf19255426749e1b7b91be3fe4910bada78c541523835602085d948d"
WEIGHTS = (
    (1, 0, 0, 0), (3, 0, 1, 0), (3, 0, 0, 1), (3, 1, 0, 0),
    (2, 0, 1, 1), (2, 0, 7, 7), (7, 0, 0, 1), (7, 0, 1, 0),
    (0, 0, 1, 1), (1, 0, 0, 3), (1, 0, 3, 0),
)
DIGITS = "0123456789A"


def decode_rgba_png(path):
    data = path.read_bytes()
    assert hashlib.sha256(data).hexdigest() == EXPECTED_SHA256
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, compressed = 8, bytearray()
    while pos < len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        pos += 12 + size
        if kind == b"IHDR":
            width, height, depth, color = struct.unpack(">IIBB", body[:10])
        elif kind == b"IDAT":
            compressed.extend(body)
    assert (width, height, depth, color) == (256, 144, 8, 6)
    raw = zlib.decompress(compressed)
    stride = width * 4
    rows, previous = [], bytearray(stride)
    for y in range(height):
        filter_type = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = previous[i]
            c = previous[i - 4] if i >= 4 else 0
            if filter_type == 1:
                line[i] = (line[i] + a) & 255
            elif filter_type == 2:
                line[i] = (line[i] + b) & 255
            elif filter_type == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif filter_type == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
            else:
                assert filter_type == 0
        rows.append(bytes(line))
        previous = line
    return [tuple(row[x:x + 4]) for row in rows for x in range(0, stride, 4)]


def embedded_indices():
    section = SHADER.read_text().split("const char pocket_display_gl_hq3x_lut_indices[] =", 1)[1].split(";", 1)[0]
    return "".join(re.findall(r'"([0-9A-F]+)"', section))


def embedded_weights():
    section = GL.read_text().split("static const uint8_t weights[][4] =", 1)[1].split(";", 1)[0]
    return tuple(tuple(map(int, match)) for match in re.findall(r"\{(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\}", section))


def generate():
    pixels = decode_rgba_png(PNG)
    return "".join(DIGITS[WEIGHTS.index(pixel)] for pixel in pixels)


def main():
    indices = generate()
    if "--check" in sys.argv[1:]:
        assert embedded_weights() == WEIGHTS, "display_gl.c weight tuples differ from the original LUT"
        actual = embedded_indices()
        assert actual == indices, "display_gl_shaders.c LUT indices differ from the original PNG"
        assert len(indices) == 256 * 144
        print("PASS original HQ3X PNG SHA-256, 256x144 geometry, all 36864 indices and exact weight tuples")
        return
    for index, weight in enumerate(WEIGHTS):
        print(f"/* {DIGITS[index]} */ {{{', '.join(map(str, weight))}}},")
    for offset in range(0, len(indices), 128):
        print(f'"{indices[offset:offset + 128]}"')


if __name__ == "__main__":
    main()

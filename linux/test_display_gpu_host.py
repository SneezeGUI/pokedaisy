"""Actual-host offscreen diagnostics for opt-in GPU smoothing on the original GBA diagnostic ROM."""
from pathlib import Path
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

binary, cores, diagnostic = (Path(a).resolve() for a in sys.argv[1:4])
mode = sys.argv[4] if len(sys.argv) == 5 else 'real'
assert mode in ('real', 'force-no-gl')
base = dict(os.environ, POCKET_CORE_DIR=str(cores), SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software',
            POCKET_WINDOW='480x320', XDG_CURRENT_DESKTOP='pd-test')
if mode == 'force-no-gl':
    base['SDL_VIDEODRIVER'] = 'dummy'
else:
    base.setdefault('SDL_VIDEODRIVER', 'offscreen')
base.pop('POCKET_SMOOTHING_GPU', None)
base.pop('POCKET_KEYS', None)


def read_png(path):
    data = path.read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    pos, idat = 8, b''
    while pos < len(data):
        size, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        pos += 12 + size
        if kind == b'IHDR':
            width, height, depth, color = struct.unpack('>IIBB', body[:10])
        elif kind == b'IDAT':
            idat += body
    assert depth == 8 and color in (2, 6)
    bpp = 3 if color == 2 else 4
    raw = zlib.decompress(idat)
    stride = width * bpp
    rows, previous = [], bytearray(stride)
    for y in range(height):
        filter_type = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = previous[i]
            c = previous[i - bpp] if i >= bpp else 0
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
    return width, height, bpp, rows


def run(root, smoothing, gpu=None):
    root.mkdir()
    (root / 'roms').mkdir()
    shutil.copy(diagnostic, root / 'roms/diagnostic.gba')
    (root / 'host.ini').write_text('display_filter=6\nsmoothing=%d\ngba_colors=1\nunlit=1\n' % smoothing)
    env = dict(base)
    if gpu is not None:
        env['POCKET_SMOOTHING_GPU'] = gpu
    shot = root / 'capture.png'
    result = subprocess.run([str(binary), '--data', str(root), str(root / 'roms/diagnostic.gba'),
                             '--frames', '30', '--shot', str(shot)], env=env, capture_output=True, text=True,
                            timeout=90)
    if result.returncode != 0 and mode == 'real' and (result.stderr.startswith('SDL: ') or
                                                       result.stderr.startswith('Video: ')):
        print(f'SKIP actual-host video initialization unavailable: {result.stderr.strip()}')
        sys.exit(77)
    assert result.returncode == 0, result.stderr[-5000:]
    assert 'Display filter unavailable; using the normal picture' not in result.stderr, result.stderr[-5000:]
    image = read_png(shot)
    assert image[:2] == (480, 320)
    return image, result.stderr


def compare(actual, expected):
    assert actual[:3] == expected[:3]
    width, height, bpp = actual[:3]
    differing, maximum = 0, 0
    for y in range(height):
        for x in range(width * bpp):
            a = actual[3][y][x]
            e = expected[3][y][x]
            differing += a != e
            maximum = max(maximum, abs(a - e))
    digest = hashlib.sha256(b''.join(actual[3])).hexdigest()[:16]
    return differing, maximum, digest


with tempfile.TemporaryDirectory(prefix='pd-display-gpu-host-') as temporary:
    root = Path(temporary)
    for smoothing, name in ((3, 'xBRZ'), (4, 'ScaleFX'), (5, 'sharp-bilinear'), (6, 'CAS'), (7, 'HQ3X')):
        cpu, cpu_log = run(root / f'{name}-cpu', smoothing)
        assert 'GPU smoothing' not in cpu_log, cpu_log[-3000:]
        if mode == 'force-no-gl':
            fallback, fallback_log = run(root / f'{name}-fallback', smoothing, '1')
            assert 'GPU smoothing unavailable; using complete CPU smoothing:' in fallback_log, fallback_log[-3000:]
            difference = compare(fallback, cpu)
            assert difference[:2] == (0, 0), (name, difference)
            print(f'PASS actual-host {name} dummy opt-in fallback is byte-exact CPU; hash={difference[2]}')
        else:
            gpu, gpu_log = run(root / f'{name}-gpu', smoothing, '1')
            if 'GPU smoothing unavailable; using complete CPU smoothing:' in gpu_log:
                creation_failure = ('SDL OpenGL window creation failed:' in gpu_log or
                                    'SDL OpenGL 3.2 core context creation failed:' in gpu_log or
                                    'Could not load SDL OpenGL support:' in gpu_log or
                                    'Could not save SDL OpenGL window attributes:' in gpu_log)
                assert creation_failure, gpu_log[-5000:]
                print(f'SKIP actual-host offscreen OpenGL context unavailable for {name}')
                sys.exit(77)
            assert 'GPU smoothing: ' in gpu_log and 'smoothing failed;' not in gpu_log, gpu_log[-5000:]
            difference = compare(gpu, cpu)
            if smoothing == 4:
                assert difference[:2] == (0, 0), (name, difference)
            else:
                tolerance = {3: 1, 5: 1, 6: 2, 7: 1}[smoothing]
                assert difference[1] <= tolerance, (name, difference)
            print(f'PASS actual-host {name} real offscreen GPU chain; differing_bytes={difference[0]} '
                  f'max_rgb_delta={difference[1]} hash={difference[2]}')
print('PASS actual-host GPU opt-in diagnostics' if mode == 'real' else 'PASS actual-host forced-fallback diagnostics')

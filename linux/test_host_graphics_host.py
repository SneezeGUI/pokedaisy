"""Real host graphics menu, built-in overlay pixels and FF thumbnails on the original GBA diagnostic ROM."""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parent
SOURCE = (ROOT / 'main.c').read_text()


def source_section(start, end):
    first = SOURCE.index(start)
    return SOURCE[first:SOURCE.index(end, first)]


def check_overlay_source_policy():
    assert '#include "host_overlay.h"' in SOURCE
    assert SOURCE.count('game_overlay=') >= 2
    assert 'gameOverlayNames[] = {"OFF", "DAISY", "BEZEL"}' in SOURCE
    assert '"SHARP-BIL.", "CAS", "HQ3X"' in SOURCE
    assert SOURCE.count('POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X + 1') == 3
    assert 'v <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X' in SOURCE
    assert '"GAME OVERLAY  %s"' in SOURCE and '"GAME OVERLAY"' in SOURCE
    assert 'static SDL_Texture *overlayTexture;' in SOURCE
    assert 'static SDL_Texture *performanceTexture;' in SOURCE
    assert 'static SDL_Texture *borderTexture;' in SOURCE
    frame = source_section('static SDL_Rect frame_place', '/* The overlay (notices')
    assert 'pd_host_overlay_viewport((size_t)frameW, (size_t)frameH, (size_t)ow, (size_t)oh, &fit)' in frame
    border = source_section('static void border_render', 'static struct pocket_display_shader *displayShader')
    off = border.index('if (mode == PD_HOST_OVERLAY_OFF)')
    assert off < border.index('realloc(borderPixels, bytes)')
    assert off < border.index('SDL_RenderCopy(renderer, borderTexture, NULL, NULL)')
    assert 'borderMode == mode && borderW == ow && borderH == oh' in SOURCE
    for field in ('x', 'y', 'width', 'height'):
        assert f'borderViewport.{field} == viewport.{field}' in SOURCE
    assert 'row / 4u != (size_t)ow || row > SIZE_MAX / (size_t)oh' in border
    assert 'memset(borderPixels, 0, bytes);' in border
    assert 'pd_host_overlay_composite(mode, &frame, viewport)' in border
    present = source_section('static uint64_t present_game', 'static bool capture')
    assert present.index('display_filter_render(ow, oh)') < present.index('border_render(ow, oh)')
    assert present.index('render_legacy_lcd();') < present.index('border_render(ow, oh)')
    assert present.index('border_render(ow, oh)') < present.index('overlay_begin();')
    assert present.index('border_render(ow, oh)') < present.index('overlay_performance();')
    menu = source_section('enum { M_RESUME', 'static void run_game')
    assert menu.index('M_GAME_OVERLAY') < menu.index('M_CHEATS') < menu.index('M_QUIT')
    assert 'M_GAME_OVERLAY, M_CHEATS, M_QUIT' in menu
    assert menu.index('M_SWAP') < menu.index('M_LOOK') < menu.index('M_GRID')
    library = source_section('enum {\n  LIB_FILTER', 'static const char *lib_label')
    assert library.index('LIB_CHEATS') < library.index('LIB_GAME_OVERLAY') < library.index('LIB_GRID')
    assert library.index('LIB_KEYBOARD') < library.index('LIB_LOOK') < library.index('LIB_CHEATS')
    linux_cmake = (ROOT / 'CMakeLists.txt').read_text()
    windows_cmake = (ROOT.parent / 'windows/CMakeLists.txt').read_text()
    assert 'host_overlay.c' in linux_cmake and '../linux/host_overlay.c' in windows_cmake
    assert 'add_executable(linux-host-overlay-test test_host_overlay.c host_overlay.c)' in linux_cmake
    print('PASS game-overlay source policy, persistent setting, cache keys, draw order and distinct textures')


binary, cores, diagnostic = (Path(a).resolve() for a in sys.argv[1:4])
base = dict(os.environ, POCKET_CORE_DIR=str(cores), SDL_AUDIODRIVER='dummy', POCKET_WINDOW='480x320',
            XDG_CURRENT_DESKTOP='pd-test')
base.setdefault('SDL_VIDEODRIVER', 'dummy')
base.setdefault('SDL_RENDER_DRIVER', 'software')
base.pop('POCKET_KEYS', None)
base.pop('POCKET_RESUME', None)
base.pop('POCKET_RESIZE', None)
base.pop('POCKET_FULLSCREEN', None)
base.pop('POCKET_SMOOTHING_GPU', None)


def run(data, script=None, frames=30, window=None, shot=None, resize=None, extra=None):
    env = dict(base)
    if extra:
        env.update(extra)
    if script is not None:
        env['POCKET_KEYS'] = script
    if window is not None:
        env['POCKET_WINDOW'] = window
    if resize is not None:
        env['POCKET_RESIZE'] = resize
    command = [str(binary), '--data', str(data), str(data / 'roms/diagnostic.gba'),
               '--frames', str(frames)]
    if shot is not None:
        command += ['--shot', str(shot)]
    result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=90)
    assert result.returncode == 0, result.stderr[-5000:]
    return result.stderr


def run_library(data, script=None, frames=30):
    env = dict(base)
    if script is not None:
        env['POCKET_KEYS'] = script
    result = subprocess.run([str(binary), '--data', str(data), '--frames', str(frames)],
                            env=env, capture_output=True, text=True, timeout=90)
    assert result.returncode == 0, result.stderr[-5000:]
    return result.stderr


def settings(data):
    return dict(line.split('=', 1) for line in (data / 'host.ini').read_text().splitlines() if '=' in line)


def menu_script(actions, final_b=True):
    at = 10
    script = [f'{at}:menu']
    at = 20
    last = max(actions)
    for row in range(1, last + 1):
        script.append(f'{at}:down')
        at += 10
        if row in actions:
            script.append(f'{at}:a')
            at += 10
    if final_b:
        script.append(f'{at}:b')
        at += 10
    return ','.join(script), at + 20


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


def pixel(image, x, y):
    _, _, bpp, rows = image
    return tuple(rows[y][x * bpp:x * bpp + 3])


def assert_performance_half_size(image, scale, fixed_text=True):
    width, height = image[:2]
    background = (24, 24, 24)
    x0 = y0 = 2 * scale
    filtered_edge = 1 if scale > 1 and scale % 2 else 0
    solid_x, solid_y = x0 + filtered_edge, y0 + filtered_edge
    assert pixel(image, solid_x, solid_y) == background, (scale, pixel(image, solid_x, solid_y))
    x1 = solid_x
    while x1 < width and pixel(image, x1, solid_y) == background:
        x1 += 1
    y1 = solid_y
    while y1 < height and pixel(image, solid_x, y1) == background:
        y1 += 1
    box_width = x1 - solid_x + 2 * filtered_edge
    box_height = y1 - solid_y + filtered_edge
    tolerance = 0 if scale % 2 == 0 else 1
    # Before the change the first-frame box was (4,4,227,20) in logical pixels; now every linear dimension is half.
    if fixed_text:
        assert abs(2 * box_width - 227 * scale) <= tolerance, (scale, box_width)
    assert box_height == 10 * scale, (scale, box_height)

    # The invariant capital E formerly occupied a 5x9 ink box at (11,12). Isolate it from the following M.
    ink = [(x, y) for y in range(4 * scale, 12 * scale)
           for x in range(5 * scale, 17 * scale // 2)
           if min(pixel(image, x, y)) > 100]
    assert ink, (scale, 'missing performance text')
    ex0, ey0 = min(x for x, y in ink), min(y for x, y in ink)
    ex1, ey1 = max(x for x, y in ink), max(y for x, y in ink)
    ew, eh = ex1 - ex0 + 1, ey1 - ey0 + 1
    assert abs(2 * ex0 - 11 * scale) <= tolerance, (scale, ex0)
    assert ey0 == 6 * scale, (scale, ey0)
    assert abs(2 * ew - 5 * scale) <= tolerance, (scale, ew)
    assert abs(2 * eh - 9 * scale) <= tolerance, (scale, eh)


def assert_border_and_cutout(off, on, viewport, mode, size, log):
    width, height = size
    assert on[:2] == off[:2] == size
    x0, y0, viewport_width, viewport_height = viewport
    changed_outside = 0
    for y in range(height):
        for x in range(width):
            inside = x0 <= x < x0 + viewport_width and y0 <= y < y0 + viewport_height
            if inside:
                assert pixel(on, x, y) == pixel(off, x, y), (mode, size, x, y, 'cutout')
            elif pixel(on, x, y) != pixel(off, x, y):
                changed_outside += 1
    outside = width * height - viewport_width * viewport_height
    assert outside > 0 and changed_outside == outside, (mode, size, changed_outside, outside)
    expected_log = (f'Game overlay: {mode} {width}x{height}, viewport {x0},{y0} '
                    f'{viewport_width}x{viewport_height}')
    assert expected_log in log, log[-4000:]


check_overlay_source_policy()


with tempfile.TemporaryDirectory(prefix='pd-host-graphics-host-') as temporary:
    root = Path(temporary)

    def data_dir(name, initial=None):
        data = root / name
        (data / 'roms').mkdir(parents=True)
        shutil.copy(diagnostic, data / 'roms/diagnostic.gba')
        if initial is not None:
            (data / 'host.ini').write_text(initial)
        return data

    data = data_dir('menu')
    # Preserve every old row through A/B BUTTONS; CHEATS remains immediately before QUIT for its existing navigation.
    # VSYNC is deliberately left AUTO.
    actions = {11, 12, 15, 16, 17, 18, 19, 20, 21, 22, 24, 25, 26}
    script, frames = menu_script(actions)
    log = run(data, script, frames)
    ini = settings(data)
    expected = {
        'ff_speed_index': '0',       # 1.5x
        'display_filter': '1',      # LCD
        'game_overlay': '1',        # DAISY
        'grid_strength': '1',       # SOFT
        'smoothing': '1',           # SCALE2X
        'gba_colors': '1',
        'unlit': '1',
        'scale_mode': '1',          # ORIGINAL
        'scale_quality': '1',       # LINEAR
        'fullscreen': '1',
        'output_preset': '2',       # 1440p60
        'vsync_off': '0',           # AUTO
        'performance_overlay': '1',
        'look_around': '1',         # default ON
        'game_speed': '3',          # 1.5x
        'auto_resume': '0',
        'cheats_enabled': '0',
    }
    for key, value in expected.items():
        assert ini.get(key) == value, (key, ini.get(key), value, ini)
    assert 'Display filter: LCD + GBA COLORS + SCALE2X + UNLIT + GRID SOFT 480x320 (source 240x160)' in log, log[-4000:]
    assert 'Output:' in log and 'Display: index' in log

    # A restart uses the saved passes and speed/output choices, not just the current process's fields.
    log = run(data, frames=8)
    assert 'Display filter: LCD + GBA COLORS + SCALE2X + UNLIT + GRID SOFT ' in log, log[-4000:]
    for key, value in expected.items():
        assert settings(data).get(key) == value, key

    # Each appended value loads and saves unchanged, renders the generated stripe pattern on the CPU by default,
    # falls back byte-for-byte when GL is requested but unavailable, and advances/wraps through the real host row.
    for smoothing, label, intermediate in ((5, 'SHARP-BIL.', '480x320'), (6, 'CAS', '480x320'),
                                           (7, 'HQ3X', '720x480')):
        smoothed = data_dir(f'smoothing-{smoothing}', f'smoothing={smoothing}\nauto_resume=0\n')
        cpu_shot = smoothed / 'cpu.png'
        cpu_log = run(smoothed, frames=12, shot=cpu_shot)
        assert settings(smoothed).get('smoothing') == str(smoothing), settings(smoothed)
        assert f'Display filter: OFF + {label} {intermediate} (source 240x160)' in cpu_log, cpu_log[-4000:]
        assert 'GPU smoothing' not in cpu_log and 'Display filter unavailable' not in cpu_log, cpu_log[-4000:]
        cpu_image = read_png(cpu_shot)
        assert cpu_image[:2] == (480, 320)
        colors = {pixel(cpu_image, x, y) for y in range(0, 320, 7) for x in range(0, 480, 7)}
        assert len(colors) >= 2, (label, 'generated stripe pattern was not rendered')

        fallback_shot = smoothed / 'fallback.png'
        fallback_log = run(smoothed, frames=12, shot=fallback_shot, extra={'POCKET_SMOOTHING_GPU': '1'})
        assert 'GPU smoothing unavailable; using complete CPU smoothing:' in fallback_log, fallback_log[-4000:]
        assert 'Display filter unavailable' not in fallback_log, fallback_log[-4000:]
        assert read_png(fallback_shot) == cpu_image, f'{label} forced fallback differs from complete CPU output'

        script, frames = menu_script({16})
        cycle_log = run(smoothed, script, frames)
        following = (smoothing + 1) % 8
        assert settings(smoothed).get('smoothing') == str(following), settings(smoothed)
        run(smoothed, frames=8)
        assert settings(smoothed).get('smoothing') == str(following), settings(smoothed)
        if following:
            next_label = 'CAS' if following == 6 else 'HQ3X'
            assert f' + {next_label} ' in cycle_log, cycle_log[-4000:]
        print(f'PASS host {label} generated pixels, persistence, CPU default and forced-fallback identity')

    appended = data_dir('smoothing-appended', 'smoothing=4\n')
    script, frames = menu_script({16})
    run(appended, script, frames)
    assert settings(appended).get('smoothing') == '5', settings(appended)
    run(appended, frames=8)
    assert settings(appended).get('smoothing') == '5', settings(appended)
    rejected = data_dir('smoothing-rejected', 'smoothing=8\n')
    script, frames = menu_script({16})
    run(rejected, script, frames)
    assert settings(rejected).get('smoothing') == '1', settings(rejected)
    run(rejected, frames=8)
    assert settings(rejected).get('smoothing') == '1', settings(rejected)

    # LOOK AROUND starts ON and toggles OFF/ON through both the in-game host row and the library SETTINGS row.
    look = data_dir('look-host')
    script, frames = menu_script({14})
    for value in ('0', '1'):
        run(look, script, frames)
        assert settings(look).get('look_around') == value, settings(look)
        run(look, frames=8)
        assert settings(look).get('look_around') == value, settings(look)
    library_look = data_dir('look-library')
    library_script = ','.join(['10:y'] + [f'{20 + 10 * i}:down' for i in range(10)] + ['120:a'])
    for value in ('0', '1'):
        run_library(library_look, library_script, 150)
        assert settings(library_look).get('look_around') == value, settings(library_look)
        run_library(library_look, frames=8)
        assert settings(library_look).get('look_around') == value, settings(library_look)

    performance_setting = data_dir('performance-setting', 'performance_overlay=0\n')
    script, frames = menu_script({24})
    for value in ('1', '0'):
        run(performance_setting, script, frames)
        assert settings(performance_setting).get('performance_overlay') == value
        run(performance_setting, frames=8)
        assert settings(performance_setting).get('performance_overlay') == value

    # Environment-forced fullscreen exits on the first WINDOW activation, not the second. The actual
    # windowed state is what gets persisted and used on an ordinary restart.
    forced = data_dir('forced-fullscreen')
    script, frames = menu_script({21})
    log = run(forced, script, frames, extra={'POCKET_FULLSCREEN': '1'})
    assert settings(forced).get('fullscreen') == '0', settings(forced)
    assert 'windowed' in log, log[-3000:]
    log = run(forced, frames=8)
    assert settings(forced).get('fullscreen') == '0'
    assert 'windowed' in log and 'fullscreen, preset' not in log, log[-3000:]

    # The same fixed row wraps DAISY -> BEZEL -> OFF across restarts; CHEATS still immediately precedes QUIT.
    bezel = data_dir('overlay-bezel', 'game_overlay=1\n')
    script, frames = menu_script({26})
    run(bezel, script, frames)
    assert settings(bezel).get('game_overlay') == '2', settings(bezel)
    run(bezel, frames=8)
    assert settings(bezel).get('game_overlay') == '2'
    off = data_dir('overlay-off', 'game_overlay=2\n')
    run(off, script, frames)
    assert settings(off).get('game_overlay') == '0', settings(off)
    run(off, frames=8)
    assert settings(off).get('game_overlay') == '0'

    # Legacy combined modes migrate into independent passes on the next ordinary settings save.
    for mode, key, value in ((4, 'gba_colors', '1'), (5, 'smoothing', '1')):
        migrated = data_dir(f'legacy-{mode}', f'display_filter={mode}\n')
        script, frames = menu_script({24})
        run(migrated, script, frames)
        ini = settings(migrated)
        assert ini['display_filter'] == '0' and ini[key] == value, ini
        assert ini['auto_resume'] == '0' and ini['vsync_off'] == '0'

    # Fractional FF hides intermediate video without losing the visible callback frame used by a thumbnail.
    ff = data_dir('ff-thumbnail', 'ff_speed_index=0\nperformance_overlay=1\n')
    log = run(ff, '10:ff:30,20:savestate', 55)
    thumb = ff / 'states/diagnostic.gba.armgba.ss.thumb'
    magic, w, h = struct.unpack_from('<4sII', thumb.read_bytes())
    assert magic == b'PDT1' and (w, h) == (96, 64), (magic, w, h)
    assert any(thumb.read_bytes()[12:])

    def overlay_capture(name, size, mode, initial='', start_size=None, resize=None):
        data = data_dir(name, f'game_overlay={mode}\n{initial}')
        shot = data / 'capture.png'
        shown_size = start_size or size
        log = run(data, frames=50 if resize else 30, window=f'{shown_size[0]}x{shown_size[1]}',
                  shot=shot, resize=resize)
        return read_png(shot), log

    # FIT at one size, then INTEGER + SCANLINES at another. DAISY also crosses a live 500x320 -> 640x400 resize.
    # Comparing against the identical overlay-off run proves both real border pixels and an untouched game/filter cutout.
    cases = [
        ((500, 320), 'scale_mode=0\n', (10, 0, 480, 320)),
        ((640, 400), 'scale_mode=2\ndisplay_filter=2\n', (80, 40, 480, 320)),
    ]
    for case_index, (size, initial, viewport) in enumerate(cases):
        off_image, off_log = overlay_capture(f'pixels-{case_index}-off', size, 0, initial)
        assert 'Game overlay:' not in off_log
        for mode, name in ((1, 'DAISY'), (2, 'BEZEL')):
            resize = f'20:{size[0]}x{size[1]}' if case_index == 1 and mode == 1 else None
            start_size = (500, 320) if resize else None
            on_image, on_log = overlay_capture(f'pixels-{case_index}-{name.lower()}', size, mode, initial,
                                               start_size=start_size, resize=resize)
            assert_border_and_cutout(off_image, on_image, viewport, name, size, on_log)
            if resize:
                assert on_log.count('Game overlay: DAISY') == 2, on_log[-4000:]

    # Real diagnostic pixels: the original box/font are exactly half at even scale, with only raster rounding at odd scale.
    for case_index, (size, scale) in enumerate([((480, 320), 1), ((640, 480), 2), ((1024, 768), 3)]):
        performance = data_dir(f'performance-pixels-{case_index}', 'performance_overlay=1\nauto_resume=0\n')
        shot = performance / 'capture.png'
        run(performance, frames=1, window=f'{size[0]}x{size[1]}', shot=shot)
        image = read_png(shot)
        assert image[:2] == size, (image[:2], size)
        assert_performance_half_size(image, scale)

    resized = data_dir('performance-resize', 'performance_overlay=1\nauto_resume=0\n')
    shot = resized / 'capture.png'
    run(resized, frames=30, window='500x320', shot=shot, resize='20:640x480')
    image = read_png(shot)
    assert image[:2] == (640, 480)
    assert_performance_half_size(image, 2, fixed_text=False)

print('PASS real graphics menu persistence/restart, appended smoothing pixels and CPU fallbacks, LOOK AROUND OFF/ON '
      'in host and library, all overlay values, two-size border/cutout pixels, three-size half-scale FPS/CPU '
      'box/font pixels, performance resize and OFF/ON persistence, resize/filter/placement, legacy migration, '
      'AUTO vsync and fractional-FF thumbnails')

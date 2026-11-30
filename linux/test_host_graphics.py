"""SDL-free host graphics policy checks and GCC tests of the exact main.c helper seams."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
SOURCE = (ROOT / 'main.c').read_text()
CPU_SOURCE = (ROOT / 'display_shader.c').read_text()
GL_SOURCE = (ROOT / 'display_gl.c').read_text()
GL_SHADER_SOURCE = (ROOT / 'display_gl_shaders.c').read_text()
NOTICE = (ROOT.parent / 'NOTICE').read_text()
CAS_LICENSE = (ROOT.parent / 'third_party/licenses/AMD-FidelityFX-CAS-MIT.txt').read_text()
HQX_LICENSE = (ROOT.parent / 'third_party/licenses/hqx-LGPL-2.1.txt').read_text()
PACKAGE_SOURCE = (ROOT / 'package.py').read_text()
GL_INTEGRATION_SOURCE = (ROOT / 'test_display_gl_integration.c').read_text()
GPU_HOST_SOURCE = (ROOT / 'test_display_gpu_host.py').read_text()
INPUT_SOURCE = (ROOT / 'host_input.c').read_text()
HOST_CMAKE = (ROOT / 'CMakeLists.txt').read_text()
WINDOWS_CMAKE = (ROOT.parent / 'windows/CMakeLists.txt').read_text()
LINUX_WORKFLOW = (ROOT.parent / '.github/workflows/linux.yml').read_text()


def section(start, end):
    first = SOURCE.index(start)
    last = SOURCE.index(end, first)
    return SOURCE[first:last]


def test_source_contract():
    for key in ('ff_speed_index', 'game_speed', 'smoothing', 'grid_strength', 'gba_colors', 'unlit',
                'scale_mode', 'scale_quality', 'output_preset', 'vsync_off', 'performance_overlay', 'look_around'):
        assert SOURCE.count(f'{key}=') >= 2, f'{key} is not loaded and saved'
    assert '.lookAround = true' in SOURCE
    assert '.outputPreset = PD_VIDEO_DEFAULT_OUTPUT_PRESET' in SOURCE
    assert '.gameSpeed = PD_VIDEO_GAME_1X' in SOURCE
    assert '.ffSpeed = PD_VIDEO_FF_MAX' in SOURCE
    assert 'pocket_display_shader_create_ex(config)' in SOURCE
    assert 'getenv("POCKET_SMOOTHING_GPU")' in SOURCE
    assert 'if (!opt_in || strcmp(opt_in, "1"))' in SOURCE
    assert 'pocket_display_gl_process_gpu(context' in SOURCE
    assert 'pocket_display_shader_set_smoothing_callback(displayShader, displayGPU ? display_gpu_smooth : NULL' in SOURCE
    assert 'pocket_display_gl_destroy(displayGPU);' in SOURCE
    assert 'display_gpu_attach(config);' in SOURCE
    assert '{"OFF", "SCALE2X", "XBR", "XBRZ", "SCALEFX",\n                                               "SHARP-BIL.", "CAS", "HQ3X"}' in SOURCE
    assert 'v <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X' in SOURCE
    assert SOURCE.count('POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X + 1') == 3
    assert 'POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX + 1' not in SOURCE
    gpu_attach = section('static void display_gpu_attach', 'static void display_shader_cleanup')
    for smoothing, gl_mode in (('XBRZ', 'XBRZ'), ('SCALEFX', 'SCALEFX'), ('SHARP_BILINEAR', 'SHARP_BILINEAR'),
                               ('CAS', 'CAS'), ('HQ3X', 'HQ3X')):
        assert f'case POCKET_DISPLAY_SHADER_SMOOTHING_{smoothing}:' in gpu_attach
        assert f'mode = POCKET_DISPLAY_GL_{gl_mode};' in gpu_attach
    assert 'if (!opt_in || strcmp(opt_in, "1"))' in gpu_attach
    for source in (HOST_CMAKE, WINDOWS_CMAKE):
        assert 'display_shader.c' in source and 'display_gl.c' in source and 'display_gl_shaders.c' in source
    assert 'if (displayShader || displayGPU || displayTexture || displayInput)' in SOURCE
    assert 'e.type == SDL_WINDOWEVENT && window && e.window.windowID != SDL_GetWindowID(window)' in SOURCE
    for target in ('linux-display-gl-test', 'linux-display-gl-integration-test'):
        assert f'add_executable({target} ' in HOST_CMAKE
    assert 'add_test(NAME ${gl_test}-real COMMAND ${gl_test})' in HOST_CMAKE
    assert 'add_test(NAME ${gl_test}-fallback COMMAND ${gl_test} --force-no-gl)' in HOST_CMAKE
    for test in ('linux-display-gpu-host-real', 'linux-display-gpu-host-fallback'):
        assert f'add_test(NAME {test}' in HOST_CMAKE
    assert HOST_CMAKE.count('SKIP_RETURN_CODE 77') == 2
    assert 'linux-display-gpu-host-real|linux-display-gpu-host-fallback' in LINUX_WORKFLOW
    assert SOURCE.rindex('display_filter_cleanup();') < SOURCE.rindex('SDL_Quit();')
    assert 'pd_video_destination(frameW, frameH, ow, oh' in SOURCE
    assert 'SDL_GetWindowDisplayIndex(window)' in SOURCE
    assert 'SDL_GetClosestDisplayMode(host_display_index()' in SOURCE
    assert 'SDL_SetWindowDisplayMode(window, &closest)' in SOURCE
    assert 'SDL_GetDisplayBounds(host_display_index(), &bounds)' in SOURCE
    assert 'host_window_size_to_display(&winW, &winH)' in SOURCE
    assert 'host_window_size_to_display(&width, &height)' in SOURCE
    assert 'SDL_SetWindowSize(window, width, height)' in SOURCE
    assert 'pd_host_video_set_core_fps(&hostVideo, av.timing.fps' in SOURCE
    assert 'pd_host_video_set_display(&hostVideo, screenHz, rendererVsync' in SOURCE
    assert '*(int *)data = coreVideoWanted ? 3 : 2' in SOURCE
    assert 'coreVideoWanted = i + 1 == runs' in SOURCE
    assert 'if (!coreVideoWanted || !data || !frameTexture)' in SOURCE
    assert 'presentWorkNs += present_game(NULL, &waitNs);' in SOURCE
    assert 'presentWaitNs += waitNs;' in SOURCE
    assert 'activeNs > coreWorkNs ? activeNs - coreWorkNs : presentWorkNs' in SOURCE
    assert 'pd_host_video_record(&hostVideo, &sample)' in SOURCE
    perf = section('static void perf_frame', '/* ---- a game ---- */')
    assert 'end - windowStart >= 5 * f' in perf
    assert 'pd_host_video_metrics_snapshot' not in perf and 'pd_host_video_metrics_reset' not in perf
    assert 'overlay_performance()' in SOURCE and 'performance_overlay=' in SOURCE
    performance = section('static bool overlay_performance', 'static const char *const displayModeNames')
    assert 'int w = overlay.w, h = 24;' in performance
    assert 'pd_fill(&performance, 4, 4, width, 20, 0x181818)' in performance
    assert 'pd_text_fit(&performance, 10, 8, width - 12, text' in performance
    assert 'float scale = s / 2.0f;' in performance
    assert 'SDL_RenderCopyF(renderer, performanceTexture, NULL, &r)' in performance
    assert 'SDL_SetTextureScaleMode(created, SDL_ScaleModeLinear)' in performance
    assert 'performancePixelsCapacity < count' in performance
    assert 'performanceTexW != w || performanceTexH != h' in performance
    present = section('static uint64_t present_game', 'static bool capture')
    assert present.index('overlay_draw(false);') < present.index('overlay_performance();')
    assert 'performance_cleanup();' in SOURCE
    assert 'pd_right_stick_axis(&rightStick, e.caxis.axis, e.caxis.value);' in SOURCE
    assert 'axis != SDL_CONTROLLER_AXIS_RIGHTX && axis != SDL_CONTROLLER_AXIS_RIGHTY' in INPUT_SOURCE
    assert 'value == -32768 ? -32767 : value' in INPUT_SOURCE
    analog = section('static int16_t input_state', 'static unsigned joypad')
    assert 'if (!lookCore || !hostSet.lookAround || index != RETRO_DEVICE_INDEX_ANALOG_RIGHT)' in analog
    assert 'id == RETRO_DEVICE_ID_ANALOG_X ? rightStick.x' in analog
    assert 'lookCore = strstr(coreName, "_gba_") || strstr(coreName, "_gbc_");' in SOURCE
    assert SOURCE.count('pd_right_stick_clear(&rightStick);') >= 6
    assert 'SDL_RenderSetVSync(renderer, host_vsync_disabled() ? 0 : 1)' in SOURCE
    assert 'pd_host_video_vsync_wanted(&hostVideo)' in SOURCE
    assert 'SDL_RenderSetVSync(renderer, wanted)' in SOURCE
    assert 'audioKeepEvery' not in SOURCE
    assert 'audio_rate_set(ffOption->unlimited ? runs : ffOption->numerator' in SOURCE
    assert SOURCE.count('windowFullscreen = !windowFullscreen;') == 2
    assert 'hostSet.fullscreen = !hostSet.fullscreen' not in SOURCE
    assert 'int key = text_controller_key(e.cbutton.button);' in SOURCE
    assert SOURCE.count('modal_input_reset();') >= 2
    loop = section('if (hostVideoReady) {\n      pd_host_video_set_paused(&hostVideo, false',
                   'struct pd_video_frame_plan plan = pd_host_video_plan')
    assert loop.index('pd_host_video_set_fast_forward') < loop.index('pacing_vsync_follow();')

    menu = section('enum { M_RESUME', 'static void run_game')
    for earlier, later in ((('M_SWAP', 'M_LOOK'), ('M_LOOK', 'M_GRID'), ('M_GRID', 'M_CHEATS'), ('M_CHEATS', 'M_QUIT'))):
        assert menu.index(earlier) < menu.index(later)
    assert '"LOOK AROUND  %s"' in SOURCE and 'case M_LOOK:' in SOURCE
    library = section('enum {\n  LIB_FILTER', 'static const char *lib_label')
    original = ['LIB_FILTER', 'LIB_FF_SPEED', 'LIB_REWIND', 'LIB_AUTO_RESUME', 'LIB_SWAP',
                'LIB_CONTROLLER', 'LIB_KEYBOARD', 'LIB_CHEATS']
    assert [library.index(name) for name in original] == sorted(library.index(name) for name in original)
    assert library.index('LIB_KEYBOARD') < library.index('LIB_LOOK') < library.index('LIB_CHEATS')
    assert '"LOOK AROUND"' in SOURCE and 'row == LIB_LOOK' in SOURCE
    assert 'DS INTERNAL' not in SOURCE and 'DS RESOLUTION' not in SOURCE


def test_new_smoothing_source_policy():
    renderers = {
        'SHARP_BILINEAR': 'render_sharp_bilinear',
        'CAS': 'render_cas',
        'HQ3X': 'render_hq3x',
    }
    shaders = {
        'SHARP_BILINEAR': ('pocket_display_gl_sharp_bilinear_shader',),
        'CAS': ('pocket_display_gl_cas_shader',),
        'HQ3X': ('pocket_display_gl_hq3x_pass0_shader', 'pocket_display_gl_hq3x_pass1_shader',
                 'pocket_display_gl_hq3x_lut_indices'),
    }
    dispatch = CPU_SOURCE[CPU_SOURCE.rindex('if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X'):]
    for mode, renderer in renderers.items():
        smoothing = f'POCKET_DISPLAY_SHADER_SMOOTHING_{mode}'
        if mode == 'HQ3X':
            assert f'}} else\n        {renderer}(work, input, input_stride, sw, sh);' in dispatch, \
                'the final validated smoothing value must be HQ3X'
        else:
            branch = dispatch.index(f'else if (smoothing == {smoothing})')
            assert renderer in dispatch[branch:branch + 200], f'{mode} lacks its CPU dispatch'
        assert f'gl->mode == POCKET_DISPLAY_GL_{mode}' in GL_SOURCE, f'{mode} lacks its real GL path'
        for shader in shaders[mode]:
            assert shader in GL_SHADER_SOURCE and shader in GL_SOURCE, f'{mode} shader/LUT is not wired'
        assert smoothing in section('static void display_gpu_attach', 'static void display_shader_cleanup')
    for attribution in ('Themaister', 'public-domain', 'FidelityFX CAS', 'Advanced Micro Devices',
                        'Maxim Stepin', 'Cameron Zemek', 'Jules Blok', 'LGPL-2.1-or-later'):
        assert attribution in CPU_SOURCE + GL_SHADER_SOURCE, f'missing smoothing attribution: {attribution}'
    assert 'hqx/resources/hq3x.png' in GL_SHADER_SOURCE
    assert 'd83f491caf19255426749e1b7b91be3fe4910bada78c541523835602085d948d' in GL_SHADER_SOURCE
    for notice in ('SHARP-BILINEAR by Themaister', 'Advanced Micro Devices', 'HQ3X',
                   'a1c7d415f4bb7b947c4c2e47faf220b0148f4bac'):
        assert notice in NOTICE, f'missing packaged NOTICE entry: {notice}'
    assert 'Permission is hereby granted' in CAS_LICENSE and 'Advanced Micro Devices' in CAS_LICENSE
    assert 'GNU LESSER GENERAL PUBLIC LICENSE' in HQX_LICENSE and 'Version 2.1, February 1999' in HQX_LICENSE
    assert 'under section 3 of LGPL 2.1' in HQX_LICENSE and 'apply GNU GPL version 3' in HQX_LICENSE
    assert 'not a GPL-2.0-only combination' in HQX_LICENSE and 'Jules Blok' in NOTICE
    assert 'smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X' in GL_INTEGRATION_SOURCE
    assert "(7, 'HQ3X')" in GPU_HOST_SOURCE and '{3: 1, 5: 1, 6: 2, 7: 1}' in GPU_HOST_SOURCE
    for relative in ('README.md', 'generate_hq3x_lut.py', 'upstream/grom/src/hq3x.c',
                     'upstream/grom/src/common.h', 'upstream/grom/src/init.c', 'upstream/grom/src/hqx.h',
                     'upstream/libretro/hqx/shader-files/hqx-pass1.glsl',
                     'upstream/libretro/hqx/shader-files/hqx-pass2.glsl',
                     'upstream/libretro/hqx/resources/hq3x.png'):
        assert (ROOT.parent / 'third_party/hqx' / relative).is_file(), relative
    subprocess.run([os.environ.get('PYTHON', 'python3'), str(ROOT.parent / 'third_party/hqx/generate_hq3x_lut.py'),
                    '--check'], check=True)
    for license_name in ('AMD-FidelityFX-CAS-MIT.txt', 'hqx-LGPL-2.1.txt', 'libretro-shaders.txt'):
        assert license_name in PACKAGE_SOURCE
    assert "licenses/'hqx'" in PACKAGE_SOURCE
    print('PASS appended smoothing CPU dispatches, all-mode real GL paths, exact LUT/source, license election and package provenance')


def compile_main_syntax():
    project = ROOT.parent
    with tempfile.TemporaryDirectory(prefix='pd-main-syntax-') as temporary:
        extra_sdl = Path(temporary) / 'extra_sdl.h'
        extra_sdl.write_text('#include <SDL.h>\nint SDL_GetDisplayBounds(int display, SDL_Rect *bounds);\n'
                             'Uint32 SDL_GetWindowID(SDL_Window *window);\n')
        sdl_stub = Path(temporary) / 'SDL.h'
        sdl_stub.write_text((ROOT / 'test_sdl_stub/SDL.h').read_text().replace(
            'struct { Uint32 type; Uint8 event; } window;',
            'struct { Uint32 type; Uint32 windowID; Uint8 event; } window;'))
        subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror',
                        '-I', str(temporary), '-I', str(ROOT), '-I', str(project / '3ds/core'),
                        '-I', str(project / 'third_party/mgba/src/platform/libretro'), '-include', str(extra_sdl),
                        '-fsyntax-only', str(ROOT / 'main.c')], check=True)
    print('PASS full main.c syntax with test-only SDL declarations (not native SDL verification)')


def compile_main_host_tests():
    project = ROOT.parent
    sdl_cflags = subprocess.check_output(['pkg-config', '--cflags', 'sdl2'], text=True).split()
    with tempfile.TemporaryDirectory(prefix='pd-main-host-') as temporary:
        binary = Path(temporary) / 'main-host-test'
        subprocess.run([os.environ.get('CC', 'gcc'), '-std=gnu11', '-D_GNU_SOURCE', '-UNDEBUG',
                        '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                        '-I', str(ROOT), '-I', str(project / '3ds/core'),
                        '-I', str(project / 'third_party/mgba/src/platform/libretro'), *sdl_cflags,
                        str(ROOT / 'test_main_host.c'), str(ROOT / 'host_input.c'), str(ROOT / 'host_video.c'),
                        '-Wl,--gc-sections', '-lm', '-ldl', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


def compile_helper_tests():
    helpers = (section('static bool display_config_equal', 'static bool display_legacy_lcd') +
               section('static bool display_dimensions', 'static const char *display_gpu_smoothing_name'))
    harness = r'''
#include "display_shader.h"
#include "display_gl.h"
#include <assert.h>
#include <stdio.h>

_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_OFF == 0, "existing smoothing values must not move");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X == 1, "existing smoothing values must not move");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_XBR == 2, "existing smoothing values must not move");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ == 3, "existing smoothing values must not move");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX == 4, "existing smoothing values must not move");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR == 5, "SHARP_BILINEAR is appended");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_CAS == 6, "CAS is appended");
_Static_assert(POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X == 7, "HQ3X is appended");
_Static_assert(POCKET_DISPLAY_GL_OFF == 0 && POCKET_DISPLAY_GL_XBRZ == 1 && POCKET_DISPLAY_GL_SCALEFX == 2,
               "existing GL mode values must not move");
_Static_assert(POCKET_DISPLAY_GL_SHARP_BILINEAR == 3 && POCKET_DISPLAY_GL_CAS == 4 && POCKET_DISPLAY_GL_HQ3X == 5,
               "new GL modes are appended");

static void expect_size(struct pocket_display_shader_config_ex config, int sw, int sh, int dw, int dh,
                        int expected_w, int expected_h) {
  int w = 0, h = 0;
  assert(display_dimensions(config, sw, sh, dw, dh, &w, &h));
  assert(w == expected_w && h == expected_h);
  assert(w <= sw * 3 && h <= sh * 3);
}

int main(void) {
  struct pocket_display_shader_config_ex full = {
      POCKET_DISPLAY_SHADER_LCD_PAPER, true, POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, true,
      POCKET_DISPLAY_SHADER_GRID_STRONG};
  assert(display_config_equal(full, full));
  struct pocket_display_shader_config_ex changed = full;
  changed.mode = POCKET_DISPLAY_SHADER_NONE;
  assert(!display_config_equal(full, changed));
  changed = full; changed.gba_colors = false;
  assert(!display_config_equal(full, changed));
  changed = full; changed.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  assert(!display_config_equal(full, changed));
  changed = full; changed.unlit_screen = false;
  assert(!display_config_equal(full, changed));
  changed = full; changed.grid_strength = POCKET_DISPLAY_SHADER_GRID_SOFT;
  assert(!display_config_equal(full, changed));

  struct pocket_display_shader_config_ex config = {
      POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, false,
      POCKET_DISPLAY_SHADER_GRID_MEDIUM};
  expect_size(config, 240, 160, 1620, 1080, 720, 480);
  expect_size(config, 240, 160, 377, 251, 240, 160);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_XBR;
  expect_size(config, 240, 160, 1920, 1080, 720, 480);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
  expect_size(config, 240, 160, 240, 160, 480, 320);
  expect_size(config, 240, 160, 377, 251, 480, 320);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX;
  expect_size(config, 240, 160, 377, 251, 720, 480);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR;
  expect_size(config, 240, 160, 1620, 1080, 720, 480);
  expect_size(config, 240, 160, 500, 320, 480, 320);
  expect_size(config, 240, 160, 377, 251, 240, 160);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_CAS;
  expect_size(config, 240, 160, 1620, 1080, 720, 480);
  expect_size(config, 240, 160, 500, 320, 480, 320);
  expect_size(config, 240, 160, 377, 251, 240, 160);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X;
  expect_size(config, 240, 160, 1620, 1080, 720, 480);
  expect_size(config, 240, 160, 377, 251, 720, 480);
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  config.mode = POCKET_DISPLAY_SHADER_SCANLINES;
  expect_size(config, 240, 160, 1920, 1080, 480, 320);
  config.mode = POCKET_DISPLAY_SHADER_CRT;
  expect_size(config, 240, 160, 240, 160, 240, 160);
  expect_size(config, 240, 160, 480, 320, 480, 320);
  config.mode = POCKET_DISPLAY_SHADER_LCD_PAPER;
  expect_size(config, 240, 160, 1920, 1080, 480, 320);
  config.mode = POCKET_DISPLAY_SHADER_NONE; config.unlit_screen = true;
  expect_size(config, 240, 160, 1920, 1080, 480, 320);
  config.unlit_screen = false; config.gba_colors = true;
  expect_size(config, 240, 160, 1920, 1080, 240, 160);
  int w = 7, h = 8;
  assert(!display_dimensions(config, 0, 160, 480, 320, &w, &h));
  assert(!display_dimensions(config, 240, 160, 0, 320, &w, &h));
  assert(!display_dimensions(config, 240, 160, 480, 320, NULL, &h));
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX;
  assert(!display_dimensions(config, POCKET_DISPLAY_SHADER_MAX_DIMENSION, 1, 1, 1, &w, &h));
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X;
  assert(!display_dimensions(config, POCKET_DISPLAY_SHADER_MAX_DIMENSION, 1, 1, 1, &w, &h));
  config.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR;
  assert(!display_dimensions(config, POCKET_DISPLAY_SHADER_MAX_DIMENSION, 1, POCKET_DISPLAY_SHADER_MAX_DIMENSION * 3,
                             POCKET_DISPLAY_SHADER_MAX_DIMENSION * 3, &w, &h));
  puts("PASS appended enum values and bounded sharp/CAS 1x-3x plus fixed-HQ3X host filter sizes");
  return 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='pd-host-graphics-') as temporary:
        source = Path(temporary) / 'helpers.c'
        binary = Path(temporary) / 'helpers'
        source.write_text('#include "display_shader.h"\n' + helpers + harness)
        subprocess.run([os.environ.get('CC', 'gcc'), '-std=c11', '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT), str(source), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    test_source_contract()
    test_new_smoothing_source_policy()
    compile_main_syntax()
    compile_main_host_tests()
    compile_helper_tests()
    print('PASS host menu persistence seams, SDL output calls, AV gating, display tracking and timing integration')

"""SDL-free host graphics policy checks and GCC tests of the exact main.c helper seams."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
SOURCE = (ROOT / 'main.c').read_text()
INPUT_SOURCE = (ROOT / 'host_input.c').read_text()
HOST_CMAKE = (ROOT / 'CMakeLists.txt').read_text()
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
               section('static bool display_dimensions', 'static bool display_gpu_smooth'))
    harness = r'''
#include "display_shader.h"
#include <assert.h>
#include <stdio.h>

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
  puts("PASS all-pass recreation keys and bounded 1x/2x/3x integer/fractional host filter sizes");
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
    compile_main_syntax()
    compile_main_host_tests()
    compile_helper_tests()
    print('PASS host menu persistence seams, SDL output calls, AV gating, display tracking and timing integration')

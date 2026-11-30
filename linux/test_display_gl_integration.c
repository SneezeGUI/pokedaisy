/* End-to-end offscreen GL diagnostics for the display shader's optional smoothing callback. */
#include "display_gl.h"
#include "display_shader.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                                               \
  do {                                                                                                                 \
    if (!(condition)) {                                                                                                \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                                          \
      exit(1);                                                                                                         \
    }                                                                                                                  \
  } while (0)

struct gpu_callback {
  struct pocket_display_gl *gl;
  unsigned calls;
  size_t src_width, src_height, dst_width, dst_height;
};

static bool gpu_smooth(void *context, enum pocket_display_shader_smoothing smoothing, const void *src,
                       size_t sw, size_t sh, size_t stride, size_t dw, size_t dh,
                       struct pocket_display_shader_frame *out) {
  (void)smoothing;
  struct gpu_callback *callback = context;
  callback->calls++;
  callback->src_width = sw;
  callback->src_height = sh;
  callback->dst_width = dw;
  callback->dst_height = dh;
  struct pocket_display_gl_frame accelerated;
  if (pocket_display_gl_process_gpu(callback->gl, src, sw, sh, stride, dw, dh, &accelerated) !=
      POCKET_DISPLAY_GL_OK_GPU)
    return false;
  *out = (struct pocket_display_shader_frame){accelerated.pixels, accelerated.width, accelerated.height,
                                              accelerated.stride};
  return true;
}

static enum pocket_display_gl_mode gl_mode(enum pocket_display_shader_smoothing smoothing) {
  switch (smoothing) {
  case POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ:
    return POCKET_DISPLAY_GL_XBRZ;
  case POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX:
    return POCKET_DISPLAY_GL_SCALEFX;
  case POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR:
    return POCKET_DISPLAY_GL_SHARP_BILINEAR;
  case POCKET_DISPLAY_SHADER_SMOOTHING_CAS:
    return POCKET_DISPLAY_GL_CAS;
  case POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X:
    return POCKET_DISPLAY_GL_HQ3X;
  default:
    return POCKET_DISPLAY_GL_OFF;
  }
}

static const char *mode_name(enum pocket_display_shader_smoothing smoothing) {
  switch (smoothing) {
  case POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ:
    return "xBRZ";
  case POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX:
    return "ScaleFX";
  case POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR:
    return "sharp-bilinear";
  case POCKET_DISPLAY_SHADER_SMOOTHING_CAS:
    return "CAS";
  case POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X:
    return "HQ3X";
  default:
    return "OFF";
  }
}

static uint64_t frame_hash(const struct pocket_display_shader_frame *frame) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t y = 0; y < frame->height; y++)
    for (size_t x = 0; x < frame->width * 4; x++) {
      hash ^= frame->pixels[y * frame->stride + x];
      hash *= UINT64_C(1099511628211);
    }
  return hash;
}

struct difference {
  size_t pixels;
  unsigned max_rgb, max_alpha;
};

static struct difference compare_frames(const struct pocket_display_shader_frame *actual,
                                        const struct pocket_display_shader_frame *expected) {
  struct difference difference = {0};
  CHECK(actual->width == expected->width && actual->height == expected->height);
  for (size_t y = 0; y < actual->height; y++)
    for (size_t x = 0; x < actual->width; x++) {
      const uint8_t *a = actual->pixels + y * actual->stride + x * 4;
      const uint8_t *e = expected->pixels + y * expected->stride + x * 4;
      bool different = false;
      for (unsigned channel = 0; channel < 4; channel++) {
        unsigned delta = a[channel] > e[channel] ? a[channel] - e[channel] : e[channel] - a[channel];
        if (channel == 3) {
          if (delta > difference.max_alpha)
            difference.max_alpha = delta;
        } else if (delta > difference.max_rgb)
          difference.max_rgb = delta;
        different |= delta != 0;
      }
      difference.pixels += different;
    }
  return difference;
}

static void run_case(enum pocket_display_shader_smoothing smoothing,
                     struct pocket_display_shader_config_ex config, const uint8_t *src, size_t src_stride,
                     bool expect_gpu, SDL_Window *prior_window, SDL_GLContext prior_context) {
  const size_t sw = 7, sh = 5, dw = 21, dh = 15;
  struct pocket_display_shader *reference = pocket_display_shader_create_ex(config);
  struct pocket_display_shader *integrated = pocket_display_shader_create_ex(config);
  struct pocket_display_gl *gl = pocket_display_gl_create(gl_mode(smoothing));
  CHECK(reference && integrated && gl);
  CHECK(pocket_display_gl_gpu_ready(gl) == expect_gpu);
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  struct gpu_callback callback;
  memset(&callback, 0, sizeof callback);
  callback.gl = gl;
  pocket_display_shader_set_smoothing_callback(integrated, gpu_smooth, &callback);
  struct pocket_display_shader_frame expected, actual;
  CHECK(pocket_display_shader_process(reference, src, sw, sh, src_stride, dw, dh, &expected) ==
        POCKET_DISPLAY_SHADER_OK);
  CHECK(pocket_display_shader_process(integrated, src, sw, sh, src_stride, dw, dh, &actual) ==
        POCKET_DISPLAY_SHADER_OK);
  CHECK(callback.calls == 1 && callback.src_width == sw && callback.src_height == sh);
  CHECK(callback.dst_width == dw && callback.dst_height == dh);
  CHECK(actual.pixels && actual.width == dw && actual.height == dh && actual.stride == dw * 4);
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  struct difference difference = compare_frames(&actual, &expected);
  printf("%s integrated mode=%d color=%d unlit=%d differing_pixels=%zu max_rgb_delta=%u max_alpha_delta=%u "
         "hash=%016llx\n",
         mode_name(smoothing), config.mode, config.gba_colors, config.unlit_screen, difference.pixels,
         difference.max_rgb, difference.max_alpha, (unsigned long long)frame_hash(&actual));
  if (!expect_gpu || smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX)
    CHECK(difference.pixels == 0);
  else {
    unsigned tolerance = smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_CAS ? 2 : 1;
    CHECK(difference.max_rgb <= tolerance);
    CHECK(difference.max_alpha <= (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR ? 1u : 0u));
  }
  pocket_display_gl_destroy(gl);
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  pocket_display_shader_destroy(integrated);
  pocket_display_shader_destroy(reference);
}

static bool real_gl_available(void) {
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_Window *probe = SDL_CreateWindow("integrated OpenGL diagnostic probe", 0, 0, 1, 1,
                                       SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
  SDL_GLContext context = probe ? SDL_GL_CreateContext(probe) : NULL;
  if (context)
    SDL_GL_DeleteContext(context);
  if (probe)
    SDL_DestroyWindow(probe);
  return context != NULL;
}

int main(int argc, char **argv) {
  bool force_no_gl = argc == 2 && !strcmp(argv[1], "--force-no-gl");
  CHECK(argc == 1 || force_no_gl);
  if (force_no_gl)
    CHECK(SDL_setenv("SDL_VIDEODRIVER", "dummy", 1) == 0);
  if (SDL_Init(SDL_INIT_VIDEO) < 0) {
    fprintf(stderr, "%s SDL video initialization unavailable: %s\n", force_no_gl ? "FAIL" : "SKIP", SDL_GetError());
    return force_no_gl ? 1 : 77;
  }
  if (!force_no_gl && !real_gl_available()) {
    fprintf(stderr, "SKIP integrated real OpenGL context unavailable: %s\n", SDL_GetError());
    SDL_Quit();
    return 77;
  }
  SDL_Window *presentation = SDL_CreateWindow("integrated presentation context", 0, 0, 1, 1,
                                               SDL_WINDOW_HIDDEN | (force_no_gl ? 0 : SDL_WINDOW_OPENGL));
  CHECK(presentation);
  SDL_GLContext presentation_context = force_no_gl ? NULL : SDL_GL_CreateContext(presentation);
  CHECK(force_no_gl || presentation_context);
  SDL_Window *prior_window = SDL_GL_GetCurrentWindow();
  SDL_GLContext prior_context = SDL_GL_GetCurrentContext();

  static const uint8_t palette[][4] = {{9, 18, 31, 173},   {238, 228, 201, 173}, {208, 36, 52, 174},
                                       {24, 178, 83, 175}, {35, 79, 216, 176},  {224, 172, 33, 177},
                                       {118, 49, 158, 178}, {16, 133, 143, 179}};
  const size_t sw = 7, sh = 5, stride = sw * 4 + 3;
  uint8_t src[stride * sh], original[stride * sh];
  memset(src, 0xcd, sizeof src);
  for (size_t y = 0; y < sh; y++)
    for (size_t x = 0; x < sw; x++) {
      size_t index = ((x + 2 * y) / 2 + (x > y ? x - y : y - x) + (x * y) % 3) % 8;
      memcpy(src + y * stride + x * 4, palette[index], 4);
    }
  memcpy(original, src, sizeof src);
  const struct pocket_display_shader_config_ex configs[] = {
      {POCKET_DISPLAY_SHADER_NONE, true, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
       POCKET_DISPLAY_SHADER_GRID_MEDIUM},
      {POCKET_DISPLAY_SHADER_LCD, true, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, true,
       POCKET_DISPLAY_SHADER_GRID_SOFT},
      {POCKET_DISPLAY_SHADER_LCD_PAPER, true, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, true,
       POCKET_DISPLAY_SHADER_GRID_STRONG},
      {POCKET_DISPLAY_SHADER_CRT, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
       POCKET_DISPLAY_SHADER_GRID_MEDIUM}};
  for (enum pocket_display_shader_smoothing smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ;
       smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X; smoothing++) {
    if (!force_no_gl) {
      struct pocket_display_gl *diagnostic = pocket_display_gl_create(gl_mode(smoothing));
      CHECK(diagnostic && pocket_display_gl_gpu_ready(diagnostic));
      printf("%s integrated OpenGL renderer: %s\n", mode_name(smoothing), pocket_display_gl_renderer(diagnostic));
      pocket_display_gl_destroy(diagnostic);
      CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
    }
    for (size_t i = 0; i < sizeof configs / sizeof *configs; i++) {
      struct pocket_display_shader_config_ex config = configs[i];
      config.smoothing = smoothing;
      run_case(smoothing, config, src, stride, !force_no_gl, prior_window, prior_context);
      CHECK(!memcmp(src, original, sizeof src));
    }
  }
  pocket_display_gl_destroy(NULL);
  if (presentation_context)
    SDL_GL_DeleteContext(presentation_context);
  SDL_DestroyWindow(presentation);
  SDL_Quit();
  puts(force_no_gl ? "PASS integrated forced-fallback byte-exact CPU pipelines"
                   : "PASS integrated real-GL color/smoothing/UNLIT/filter diagnostics");
  return 0;
}

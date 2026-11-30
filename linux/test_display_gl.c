/* Original-pattern pixel tests for the isolated OpenGL smoother and its CPU fallback. */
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

struct fixture {
  size_t width;
  size_t height;
  size_t stride;
  uint8_t *pixels;
};

struct difference {
  size_t pixels;
  unsigned max_rgb;
  unsigned max_alpha;
  size_t first_x;
  size_t first_y;
  uint8_t expected[4];
  uint8_t actual[4];
};

static const char *mode_name(enum pocket_display_gl_mode mode) {
  switch (mode) {
  case POCKET_DISPLAY_GL_XBRZ:
    return "xBRZ";
  case POCKET_DISPLAY_GL_SCALEFX:
    return "ScaleFX";
  case POCKET_DISPLAY_GL_SHARP_BILINEAR:
    return "sharp-bilinear";
  case POCKET_DISPLAY_GL_CAS:
    return "CAS";
  case POCKET_DISPLAY_GL_HQ3X:
    return "HQ3X";
  default:
    return "OFF";
  }
}

#define TEST_GL_ATTRIBUTES 6
static const SDL_GLattr test_gl_attributes[TEST_GL_ATTRIBUTES] = {
    SDL_GL_CONTEXT_MAJOR_VERSION, SDL_GL_CONTEXT_MINOR_VERSION, SDL_GL_CONTEXT_PROFILE_MASK,
    SDL_GL_DOUBLEBUFFER, SDL_GL_DEPTH_SIZE, SDL_GL_STENCIL_SIZE};
static const int custom_gl_attributes[TEST_GL_ATTRIBUTES] = {2, 0, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY, 1, 24, 8};

struct test_gl_attribute_state {
  int value[TEST_GL_ATTRIBUTES];
};

static bool save_test_gl_attributes(struct test_gl_attribute_state *state) {
  SDL_Window *window = SDL_GL_GetCurrentWindow();
  SDL_GLContext context = SDL_GL_GetCurrentContext();
  if (context && SDL_GL_MakeCurrent(window, NULL) < 0)
    return false;
  bool load_library = SDL_GL_GetProcAddress("glGetString") == NULL;
  if (load_library && SDL_GL_LoadLibrary(NULL) < 0) {
    if (context)
      (void)SDL_GL_MakeCurrent(window, context);
    return false;
  }
  bool ok = true;
  for (unsigned i = 0; i < TEST_GL_ATTRIBUTES; i++)
    if (SDL_GL_GetAttribute(test_gl_attributes[i], &state->value[i]) < 0)
      ok = false;
  if (load_library)
    SDL_GL_UnloadLibrary();
  if (context && SDL_GL_MakeCurrent(window, context) < 0)
    return false;
  return ok;
}

static void set_custom_test_gl_attributes(void) {
  for (unsigned i = 0; i < TEST_GL_ATTRIBUTES; i++)
    CHECK(SDL_GL_SetAttribute(test_gl_attributes[i], custom_gl_attributes[i]) == 0);
}

static void check_test_gl_attributes(const struct test_gl_attribute_state *expected) {
  struct test_gl_attribute_state actual;
  CHECK(save_test_gl_attributes(&actual));
  for (unsigned i = 0; i < TEST_GL_ATTRIBUTES; i++) {
    if (actual.value[i] != expected->value[i])
      fprintf(stderr, "GL attribute %u (%d): expected %d, got %d\n", i, test_gl_attributes[i], expected->value[i],
              actual.value[i]);
    CHECK(actual.value[i] == expected->value[i]);
  }
}

static void restore_test_gl_attributes(const struct test_gl_attribute_state *state) {
  for (unsigned i = 0; i < TEST_GL_ATTRIBUTES; i++)
    CHECK(SDL_GL_SetAttribute(test_gl_attributes[i], state->value[i]) == 0);
}

static enum pocket_display_shader_smoothing cpu_smoothing(enum pocket_display_gl_mode mode) {
  switch (mode) {
  case POCKET_DISPLAY_GL_XBRZ:
    return POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ;
  case POCKET_DISPLAY_GL_SCALEFX:
    return POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX;
  case POCKET_DISPLAY_GL_SHARP_BILINEAR:
    return POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR;
  case POCKET_DISPLAY_GL_CAS:
    return POCKET_DISPLAY_SHADER_SMOOTHING_CAS;
  case POCKET_DISPLAY_GL_HQ3X:
    return POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X;
  default:
    return POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  }
}

static struct pocket_display_shader *make_reference(enum pocket_display_gl_mode mode) {
  const struct pocket_display_shader_config_ex config = {POCKET_DISPLAY_SHADER_NONE, false, cpu_smoothing(mode),
                                                          false, POCKET_DISPLAY_SHADER_GRID_MEDIUM};
  struct pocket_display_shader *reference = pocket_display_shader_create_ex(config);
  CHECK(reference);
  return reference;
}

static uint32_t prng(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return *state = x;
}

static struct fixture make_fixture(size_t width, size_t height, size_t padding, unsigned pattern) {
  struct fixture fixture = {width, height, width * 4 + padding, NULL};
  fixture.pixels = malloc(fixture.stride * height);
  CHECK(fixture.pixels);
  memset(fixture.pixels, 0xcd, fixture.stride * height);
  static const uint8_t palette[][4] = {{9, 18, 31, 173},   {238, 228, 201, 173}, {208, 36, 52, 174},
                                       {24, 178, 83, 175}, {35, 79, 216, 176},  {224, 172, 33, 177},
                                       {118, 49, 158, 178}, {16, 133, 143, 179}};
  uint32_t random = 0x71c39a5bu + pattern;
  for (size_t y = 0; y < height; y++) {
    for (size_t x = 0; x < width; x++) {
      uint8_t *pixel = fixture.pixels + y * fixture.stride + x * 4;
      if (pattern == 0) {
        pixel[0] = 12;
        pixel[1] = 34;
        pixel[2] = 56;
        pixel[3] = 173;
      } else if (pattern == 1) {
        size_t index = ((x + 2 * y) / 2 + (x > y ? x - y : y - x) + (x * y) % 3) % 8;
        memcpy(pixel, palette[index], 4);
      } else if (pattern == 2) {
        size_t index = prng(&random) % 8;
        memcpy(pixel, palette[index], 4);
        pixel[3] = (uint8_t)(1 + prng(&random) % 254);
      } else {
        uint32_t value = prng(&random);
        pixel[0] = (uint8_t)value;
        pixel[1] = (uint8_t)(value >> 8);
        pixel[2] = (uint8_t)(value >> 16);
        pixel[3] = (uint8_t)(value >> 24);
      }
    }
  }
  return fixture;
}

static void free_fixture(struct fixture *fixture) {
  free(fixture->pixels);
  memset(fixture, 0, sizeof *fixture);
}

static uint64_t frame_hash(const struct pocket_display_gl_frame *frame) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t y = 0; y < frame->height; y++)
    for (size_t x = 0; x < frame->width * 4; x++) {
      hash ^= frame->pixels[y * frame->stride + x];
      hash *= UINT64_C(1099511628211);
    }
  return hash;
}

static struct difference compare_frames(const struct pocket_display_gl_frame *actual,
                                        const struct pocket_display_shader_frame *expected) {
  struct difference difference = {0};
  CHECK(actual->width == expected->width && actual->height == expected->height && actual->stride == actual->width * 4);
  for (size_t y = 0; y < actual->height; y++) {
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
      if (different) {
        if (!difference.pixels) {
          difference.first_x = x;
          difference.first_y = y;
          memcpy(difference.actual, a, 4);
          memcpy(difference.expected, e, 4);
        }
        difference.pixels++;
      }
    }
  }
  return difference;
}

static void print_difference(enum pocket_display_gl_mode mode, const char *label, struct difference difference,
                             uint64_t hash) {
  printf("%s %-30s differing_pixels=%zu max_rgb_delta=%u max_alpha_delta=%u hash=%016llx\n", mode_name(mode),
         label, difference.pixels, difference.max_rgb, difference.max_alpha, (unsigned long long)hash);
  if (difference.pixels)
    printf("  first=%zu,%zu expected=%u,%u,%u,%u actual=%u,%u,%u,%u\n", difference.first_x, difference.first_y,
           difference.expected[0], difference.expected[1], difference.expected[2], difference.expected[3],
           difference.actual[0], difference.actual[1], difference.actual[2], difference.actual[3]);
}

static unsigned rgb_tolerance(enum pocket_display_gl_mode mode) {
  if (mode == POCKET_DISPLAY_GL_CAS)
    return 2;
  return mode == POCKET_DISPLAY_GL_XBRZ || mode == POCKET_DISPLAY_GL_SHARP_BILINEAR ||
                 mode == POCKET_DISPLAY_GL_HQ3X
             ? 1
             : 0;
}

static unsigned alpha_tolerance(enum pocket_display_gl_mode mode) {
  return mode == POCKET_DISPLAY_GL_SHARP_BILINEAR ? 1 : 0;
}

static void run_case_mode(struct pocket_display_gl *gl, struct pocket_display_shader *reference,
                          enum pocket_display_gl_mode mode, const struct fixture *fixture, size_t dst_width,
                          size_t dst_height, enum pocket_display_gl_result expected_result, const char *label,
                          bool gpu_only) {
  struct pocket_display_shader_frame expected;
  CHECK(pocket_display_shader_process(reference, fixture->pixels, fixture->width, fixture->height, fixture->stride,
                                      dst_width, dst_height, &expected) == POCKET_DISPLAY_SHADER_OK);
  uint8_t *original = malloc(fixture->stride * fixture->height);
  CHECK(original);
  memcpy(original, fixture->pixels, fixture->stride * fixture->height);
  struct pocket_display_gl_frame actual;
  enum pocket_display_gl_result result =
      gpu_only ? pocket_display_gl_process_gpu(gl, fixture->pixels, fixture->width, fixture->height, fixture->stride,
                                               dst_width, dst_height, &actual)
               : pocket_display_gl_process(gl, fixture->pixels, fixture->width, fixture->height, fixture->stride,
                                           dst_width, dst_height, &actual);
  CHECK(result == expected_result);
  CHECK(actual.pixels && actual.width == dst_width && actual.height == dst_height && actual.stride == dst_width * 4);
  CHECK(!memcmp(original, fixture->pixels, fixture->stride * fixture->height));
  free(original);
  struct difference difference = compare_frames(&actual, &expected);
  print_difference(mode, label, difference, frame_hash(&actual));
  if (expected_result == POCKET_DISPLAY_GL_OK_GPU) {
    CHECK(difference.max_rgb <= rgb_tolerance(mode));
    CHECK(difference.max_alpha <= alpha_tolerance(mode));
  } else {
    CHECK(difference.pixels == 0);
  }
}

static void run_case(struct pocket_display_gl *gl, struct pocket_display_shader *reference,
                     enum pocket_display_gl_mode mode, const struct fixture *fixture, size_t dst_width,
                     size_t dst_height, enum pocket_display_gl_result expected_result, const char *label) {
  run_case_mode(gl, reference, mode, fixture, dst_width, dst_height, expected_result, label, false);
}

static void test_invalid_and_off(struct pocket_display_shader *reference) {
  CHECK(POCKET_DISPLAY_GL_OFF == 0 && POCKET_DISPLAY_GL_XBRZ == 1 && POCKET_DISPLAY_GL_SCALEFX == 2);
  CHECK(POCKET_DISPLAY_GL_SHARP_BILINEAR == 3 && POCKET_DISPLAY_GL_CAS == 4 && POCKET_DISPLAY_GL_HQ3X == 5);
  CHECK(POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR == 5 && POCKET_DISPLAY_SHADER_SMOOTHING_CAS == 6 &&
        POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X == 7);
  CHECK(!pocket_display_gl_create((enum pocket_display_gl_mode)99));
  pocket_display_gl_destroy(NULL);
  struct pocket_display_gl *gl = pocket_display_gl_create(POCKET_DISPLAY_GL_OFF);
  CHECK(gl && !pocket_display_gl_gpu_ready(gl));
  CHECK(!pocket_display_gl_retry(gl));
  struct pocket_display_gl_frame out;
  const uint8_t pixel[4] = {1, 2, 3, 4};
  CHECK(pocket_display_gl_process(NULL, pixel, 1, 1, 4, 1, 1, &out) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(!out.pixels);
  CHECK(pocket_display_gl_process(gl, NULL, 1, 1, 4, 1, 1, &out) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(pocket_display_gl_process(gl, pixel, 0, 1, 4, 1, 1, &out) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(pocket_display_gl_process(gl, pixel, 1, 1, 3, 1, 1, &out) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(pocket_display_gl_process(gl, pixel, 2, 2, SIZE_MAX, 1, 1, &out) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(pocket_display_gl_process(gl, pixel, 1, 1, 4, POCKET_DISPLAY_SHADER_MAX_DIMENSION + 1, 1, &out) ==
        POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  CHECK(pocket_display_gl_process(gl, pixel, 1, 1, 4, 1, 1, NULL) == POCKET_DISPLAY_GL_INVALID_ARGUMENT);
  struct fixture fixture = make_fixture(3, 2, 5, 1);
  run_case(gl, reference, POCKET_DISPLAY_GL_OFF, &fixture, 7, 5, POCKET_DISPLAY_GL_OK_CPU,
           "OFF nearest/padded RGBA");
  CHECK(pocket_display_gl_process_gpu(gl, fixture.pixels, fixture.width, fixture.height, fixture.stride, 7, 5, &out) ==
        POCKET_DISPLAY_GL_GPU_UNAVAILABLE);
  CHECK(!out.pixels && !out.width && !out.height && !out.stride);
  free_fixture(&fixture);
  pocket_display_gl_destroy(gl);
  pocket_display_shader_destroy(reference);
  puts("PASS invalid arguments, overflow guards, OFF CPU path");
}

static void test_fixed_3x_overflow(void) {
  const enum pocket_display_gl_mode modes[] = {POCKET_DISPLAY_GL_SCALEFX, POCKET_DISPLAY_GL_HQ3X};
  for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
    struct pocket_display_gl *gl = pocket_display_gl_create(modes[i]);
    CHECK(gl);
    const uint8_t pixel[4] = {1, 2, 3, 4};
    struct pocket_display_gl_frame out;
    CHECK(pocket_display_gl_process(gl, pixel, POCKET_DISPLAY_SHADER_MAX_DIMENSION, 1,
                                    POCKET_DISPLAY_SHADER_MAX_DIMENSION * 4, 1, 1, &out) ==
          POCKET_DISPLAY_GL_INVALID_ARGUMENT);
    CHECK(!out.pixels && !out.width && !out.height && !out.stride);
    pocket_display_gl_destroy(gl);
  }
  puts("PASS ScaleFX/HQ3X 3x intermediate dimension guards");
}

static void run_gpu_suite(enum pocket_display_gl_mode mode) {
  SDL_Window *presentation = SDL_CreateWindow("presentation state fixture", 0, 0, 1, 1,
                                               SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
  CHECK(presentation);
  SDL_GLContext presentation_context = SDL_GL_CreateContext(presentation);
  CHECK(presentation_context && SDL_GL_GetCurrentContext() == presentation_context);
  struct test_gl_attribute_state attributes, expected_attributes;
  CHECK(save_test_gl_attributes(&attributes));
  set_custom_test_gl_attributes();
  CHECK(save_test_gl_attributes(&expected_attributes));
  struct pocket_display_gl *gl = pocket_display_gl_create(mode);
  struct pocket_display_shader *reference = make_reference(mode);
  CHECK(gl && pocket_display_gl_gpu_ready(gl));
  check_test_gl_attributes(&expected_attributes);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  printf("%s OpenGL renderer: %s\n", mode_name(mode), pocket_display_gl_renderer(gl));

  struct fixture geometric = make_fixture(7, 5, 3, 1);
  run_case(gl, reference, mode, &geometric, 21, 15, POCKET_DISPLAY_GL_OK_GPU, "NPOT 7x5 arbitrary byte padding");
  run_case_mode(gl, reference, mode, &geometric, 21, 15, POCKET_DISPLAY_GL_OK_GPU, "GPU-only callback entry", true);
  run_case(gl, reference, mode, &geometric, 17, 13, POCKET_DISPLAY_GL_OK_GPU, "fractional output 17x13");
  run_case(gl, reference, mode, &geometric, 21, 15, POCKET_DISPLAY_GL_OK_GPU, "repeat after target shrink");
  if (mode == POCKET_DISPLAY_GL_CAS)
    run_case(gl, reference, mode, &geometric, 7, 5, POCKET_DISPLAY_GL_OK_GPU, "same-size CAS sharpening");
  if (mode == POCKET_DISPLAY_GL_SHARP_BILINEAR)
    run_case(gl, reference, mode, &geometric, 35, 10, POCKET_DISPLAY_GL_OK_GPU,
             "anisotropic 5x/2x sharp prescale");
  if (mode >= POCKET_DISPLAY_GL_SHARP_BILINEAR)
    run_case(gl, reference, mode, &geometric, 4, 3, POCKET_DISPLAY_GL_OK_GPU, "downscale 4x3");

  pocket_display_gl_test_fail_next_draw();
  run_case(gl, reference, mode, &geometric, 17, 13, POCKET_DISPLAY_GL_OK_CPU, "simulated draw failure fallback");
  CHECK(!pocket_display_gl_gpu_ready(gl));
  struct pocket_display_gl_frame unavailable;
  CHECK(pocket_display_gl_process_gpu(gl, geometric.pixels, geometric.width, geometric.height, geometric.stride, 17,
                                      13, &unavailable) == POCKET_DISPLAY_GL_GPU_UNAVAILABLE);
  CHECK(!unavailable.pixels && !unavailable.width && !unavailable.height && !unavailable.stride);
  CHECK(pocket_display_gl_retry(gl));
  CHECK(pocket_display_gl_gpu_ready(gl));
  check_test_gl_attributes(&expected_attributes);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  run_case(gl, reference, mode, &geometric, 17, 13, POCKET_DISPLAY_GL_OK_GPU,
           "retry after simulated draw failure");
  pocket_display_gl_test_fail_next_draw();
  CHECK(pocket_display_gl_process_gpu(gl, geometric.pixels, geometric.width, geometric.height, geometric.stride, 17,
                                      13, &unavailable) == POCKET_DISPLAY_GL_GPU_UNAVAILABLE);
  CHECK(!unavailable.pixels && !unavailable.width && !unavailable.height && !unavailable.stride);
  CHECK(!pocket_display_gl_gpu_ready(gl));
  CHECK(pocket_display_gl_retry(gl));
  run_case(gl, reference, mode, &geometric, 17, 13, POCKET_DISPLAY_GL_OK_GPU,
           "retry after GPU-only draw failure");

  struct fixture palette = make_fixture(13, 11, 8, 2);
  run_case(gl, reference, mode, &palette, 39, 33, POCKET_DISPLAY_GL_OK_GPU, "palette/alpha 13x11 row length");
  run_case(gl, reference, mode, &palette, 20, 17, POCKET_DISPLAY_GL_OK_GPU, "palette/alpha resample 20x17");

  struct fixture random = make_fixture(11, 9, 0, 3);
  run_case(gl, reference, mode, &random, 13, 11, POCKET_DISPLAY_GL_OK_GPU, "original random RGBA 11x9");
  free_fixture(&random);
  if (mode >= POCKET_DISPLAY_GL_SHARP_BILINEAR) {
    struct fixture dense = make_fixture(31, 29, 5, 3);
    run_case(gl, reference, mode, &dense, mode == POCKET_DISPLAY_GL_HQ3X ? 93 : 37,
             mode == POCKET_DISPLAY_GL_HQ3X ? 87 : 33, POCKET_DISPLAY_GL_OK_GPU,
             "dense generated RGBA thresholds");
    free_fixture(&dense);
  }

  struct fixture flat = make_fixture(1, 1, 0, 0);
  const size_t sizes[][2] = {{1, 1}, {5, 2}, {3, 3}};
  for (unsigned i = 0; i < 3; i++)
    run_case(gl, reference, mode, &flat, sizes[i][0], sizes[i][1], POCKET_DISPLAY_GL_OK_GPU,
             i == 0 ? "flat 1x1 RGBA" : i == 1 ? "flat fractional 5x2" : "flat 3x3");
  free_fixture(&flat);

  CHECK(pocket_display_gl_retry(gl));
  CHECK(pocket_display_gl_gpu_ready(gl));
  check_test_gl_attributes(&expected_attributes);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  run_case(gl, reference, mode, &geometric, 21, 15, POCKET_DISPLAY_GL_OK_GPU, "explicit context retry");
  pocket_display_gl_test_simulate_context_loss(gl);
  CHECK(pocket_display_gl_retry(gl));
  CHECK(pocket_display_gl_gpu_ready(gl));
  check_test_gl_attributes(&expected_attributes);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  run_case(gl, reference, mode, &geometric, 21, 15, POCKET_DISPLAY_GL_OK_GPU,
           "same-size simulated-loss reinit");
  free_fixture(&palette);
  free_fixture(&geometric);
  pocket_display_shader_destroy(reference);
  pocket_display_gl_destroy(gl);
  check_test_gl_attributes(&expected_attributes);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  pocket_display_gl_test_fail_next_window_creation();
  gl = pocket_display_gl_create(mode);
  CHECK(gl && !pocket_display_gl_gpu_ready(gl));
  CHECK(strstr(pocket_display_gl_last_error(gl), "simulated offscreen window creation failure"));
  check_test_gl_attributes(&expected_attributes);
  pocket_display_gl_destroy(gl);
  CHECK(SDL_GL_GetCurrentWindow() == presentation && SDL_GL_GetCurrentContext() == presentation_context);
  restore_test_gl_attributes(&attributes);
  SDL_GL_DeleteContext(presentation_context);
  SDL_DestroyWindow(presentation);
  printf("PASS %s GPU versus CPU, context isolation/resize/retry/simulated-loss reinit, six-attribute restore\n",
         mode_name(mode));
}

static void run_fallback_suite(enum pocket_display_gl_mode mode) {
  struct test_gl_attribute_state attributes, expected_attributes;
  bool attributes_tested = save_test_gl_attributes(&attributes);
  if (attributes_tested) {
    set_custom_test_gl_attributes();
    attributes_tested = save_test_gl_attributes(&expected_attributes);
  }
  struct pocket_display_gl *gl = pocket_display_gl_create(mode);
  struct pocket_display_shader *reference = make_reference(mode);
  CHECK(gl && !pocket_display_gl_gpu_ready(gl));
  if (attributes_tested)
    check_test_gl_attributes(&expected_attributes);
  CHECK(pocket_display_gl_last_error(gl)[0]);
  fprintf(stderr, "Expected fallback for %s: %s\n", mode_name(mode), pocket_display_gl_last_error(gl));
  struct fixture fixture = make_fixture(7, 5, 3, 2);
  struct pocket_display_gl_frame gpu_only;
  CHECK(pocket_display_gl_process_gpu(gl, fixture.pixels, fixture.width, fixture.height, fixture.stride, 17, 13,
                                      &gpu_only) == POCKET_DISPLAY_GL_GPU_UNAVAILABLE);
  CHECK(!gpu_only.pixels && !gpu_only.width && !gpu_only.height && !gpu_only.stride);
  run_case(gl, reference, mode, &fixture, 17, 13, POCKET_DISPLAY_GL_OK_CPU, "forced unavailable CPU fallback");
  CHECK(!pocket_display_gl_retry(gl));
  if (attributes_tested)
    check_test_gl_attributes(&expected_attributes);
  CHECK(pocket_display_gl_last_error(gl)[0]);
  run_case(gl, reference, mode, &fixture, 21, 15, POCKET_DISPLAY_GL_OK_CPU, "fallback after failed retry");
  free_fixture(&fixture);
  pocket_display_shader_destroy(reference);
  pocket_display_gl_destroy(gl);
  if (attributes_tested) {
    check_test_gl_attributes(&expected_attributes);
    restore_test_gl_attributes(&attributes);
  }
  printf("PASS %s unavailable/retry CPU fallback%s\n", mode_name(mode),
         attributes_tested ? " with six-attribute failure-path restore" : " (dummy GL attributes not queryable)");
}

static void run_without_current_context(void) {
  SDL_Window *presentation = SDL_CreateWindow("detached context fixture", 0, 0, 1, 1,
                                               SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
  CHECK(presentation);
  CHECK(SDL_GL_MakeCurrent(presentation, NULL) == 0);
  SDL_Window *prior_window = SDL_GL_GetCurrentWindow();
  SDL_GLContext prior_context = SDL_GL_GetCurrentContext();
  CHECK(!prior_context);
  struct pocket_display_gl *gl = pocket_display_gl_create(POCKET_DISPLAY_GL_XBRZ);
  struct pocket_display_shader *reference = make_reference(POCKET_DISPLAY_GL_XBRZ);
  CHECK(gl && pocket_display_gl_gpu_ready(gl));
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  struct fixture fixture = make_fixture(7, 5, 3, 1);
  run_case_mode(gl, reference, POCKET_DISPLAY_GL_XBRZ, &fixture, 21, 15, POCKET_DISPLAY_GL_OK_GPU,
                "no prior current GL context", true);
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  pocket_display_gl_destroy(gl);
  CHECK(SDL_GL_GetCurrentWindow() == prior_window && SDL_GL_GetCurrentContext() == prior_context);
  free_fixture(&fixture);
  pocket_display_shader_destroy(reference);
  SDL_DestroyWindow(presentation);
  puts("PASS exact restoration of a prior window with no current GL context");
}

static void benchmark(void) {
  const size_t sw = 240, sh = 160, dw = 720, dh = 480;
  const unsigned iterations = 3;
  struct fixture fixture = make_fixture(sw, sh, 12, 1);
  puts("BENCH diagnostic wall-clock measurements only; no hardware performance claim");
  for (enum pocket_display_gl_mode mode = POCKET_DISPLAY_GL_XBRZ; mode <= POCKET_DISPLAY_GL_HQ3X; mode++) {
    struct pocket_display_gl *gl = pocket_display_gl_create(mode);
    struct pocket_display_shader *reference = make_reference(mode);
    CHECK(gl && pocket_display_gl_gpu_ready(gl));
    struct pocket_display_shader_frame expected;
    struct pocket_display_gl_frame actual;
    CHECK(pocket_display_shader_process(reference, fixture.pixels, sw, sh, fixture.stride, dw, dh, &expected) ==
          POCKET_DISPLAY_SHADER_OK);
    CHECK(pocket_display_gl_process_gpu(gl, fixture.pixels, sw, sh, fixture.stride, dw, dh, &actual) ==
          POCKET_DISPLAY_GL_OK_GPU);
    uint64_t started = SDL_GetPerformanceCounter();
    for (unsigned i = 0; i < iterations; i++)
      CHECK(pocket_display_shader_process(reference, fixture.pixels, sw, sh, fixture.stride, dw, dh, &expected) ==
            POCKET_DISPLAY_SHADER_OK);
    double cpu_ms = (double)(SDL_GetPerformanceCounter() - started) * 1000.0 /
                    (SDL_GetPerformanceFrequency() * iterations);
    started = SDL_GetPerformanceCounter();
    for (unsigned i = 0; i < iterations; i++)
      CHECK(pocket_display_gl_process_gpu(gl, fixture.pixels, sw, sh, fixture.stride, dw, dh, &actual) ==
            POCKET_DISPLAY_GL_OK_GPU);
    double gpu_ms = (double)(SDL_GetPerformanceCounter() - started) * 1000.0 /
                    (SDL_GetPerformanceFrequency() * iterations);
    struct difference difference = compare_frames(&actual, &expected);
    CHECK(difference.max_rgb <= rgb_tolerance(mode));
    CHECK(difference.max_alpha <= alpha_tolerance(mode));
    printf("BENCH %s 240x160 -> 720x480 cpu=%.3f ms gpu_readback=%.3f ms differing_pixels=%zu max_rgb_delta=%u\n",
           mode_name(mode), cpu_ms, gpu_ms, difference.pixels, difference.max_rgb);
    pocket_display_shader_destroy(reference);
    pocket_display_gl_destroy(gl);
  }
  free_fixture(&fixture);
}

static bool real_gl_available(void) {
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_Window *probe = SDL_CreateWindow("OpenGL diagnostic probe", 0, 0, 1, 1,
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
  bool run_benchmark = argc == 2 && !strcmp(argv[1], "--benchmark");
  CHECK(argc == 1 || force_no_gl || run_benchmark);
  if (force_no_gl)
    CHECK(SDL_setenv("SDL_VIDEODRIVER", "dummy", 1) == 0);
  if (SDL_Init(SDL_INIT_VIDEO) < 0) {
    fprintf(stderr, "%s SDL video initialization unavailable: %s\n", force_no_gl ? "FAIL" : "SKIP", SDL_GetError());
    return force_no_gl ? 1 : 77;
  }
  if (!force_no_gl && !real_gl_available()) {
    fprintf(stderr, "SKIP real OpenGL context unavailable: %s\n", SDL_GetError());
    SDL_Quit();
    return 77;
  }
  test_invalid_and_off(make_reference(POCKET_DISPLAY_GL_OFF));
  if (!force_no_gl)
    test_fixed_3x_overflow();
  for (enum pocket_display_gl_mode mode = POCKET_DISPLAY_GL_XBRZ; mode <= POCKET_DISPLAY_GL_HQ3X; mode++) {
    if (force_no_gl)
      run_fallback_suite(mode);
    else
      run_gpu_suite(mode);
  }
  if (!force_no_gl)
    run_without_current_context();
  if (run_benchmark)
    benchmark();
  SDL_Quit();
  puts(force_no_gl ? "PASS all forced-CPU fallback tests" : "PASS all real-OpenGL comparison tests");
  return 0;
}

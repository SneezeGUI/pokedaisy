/* Pixel-level tests for the portable display shader; no renderer or emulator required. */
#include "display_shader.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t rgba(unsigned r, unsigned g, unsigned b, unsigned a) {
  return (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | a;
}

static void put(uint8_t *p, size_t stride, size_t x, size_t y, uint32_t c) {
  p += y * stride + x * 4;
  p[0] = (uint8_t)(c >> 24);
  p[1] = (uint8_t)(c >> 16);
  p[2] = (uint8_t)(c >> 8);
  p[3] = (uint8_t)c;
}

static uint32_t at(const struct pocket_display_shader_frame *f, size_t x, size_t y) {
  const uint8_t *p = f->pixels + y * f->stride + x * 4;
  return rgba(p[0], p[1], p[2], p[3]);
}

static uint32_t dim(uint32_t p, unsigned n, unsigned d) {
  unsigned r = ((p >> 24) * n + d / 2) / d;
  unsigned g = (((p >> 16) & 0xff) * n + d / 2) / d;
  unsigned b = (((p >> 8) & 0xff) * n + d / 2) / d;
  return rgba(r, g, b, p & 0xff);
}

static struct pocket_display_shader_frame render(struct pocket_display_shader *s, const void *src, size_t sw,
                                                 size_t sh, size_t stride, size_t dw, size_t dh) {
  struct pocket_display_shader_frame f;
  assert(pocket_display_shader_process(s, src, sw, sh, stride, dw, dh, &f) == POCKET_DISPLAY_SHADER_OK);
  assert(f.pixels && f.width == dw && f.height == dh && f.stride == dw * 4);
  return f;
}

static struct pocket_display_shader *shader(enum pocket_display_shader_mode mode) {
  struct pocket_display_shader_config config = {mode, false};
  struct pocket_display_shader *s = pocket_display_shader_create(config);
  assert(s);
  return s;
}

static struct pocket_display_shader *shader_ex(enum pocket_display_shader_mode mode, bool gba_colors,
                                               enum pocket_display_shader_smoothing smoothing, bool unlit,
                                               enum pocket_display_shader_grid_strength grid) {
  struct pocket_display_shader_config_ex config;
  memset(&config, 0, sizeof config);
  config.mode = mode;
  config.gba_colors = gba_colors;
  config.smoothing = smoothing;
  config.unlit_screen = unlit;
  config.grid_strength = grid;
  struct pocket_display_shader *s = pocket_display_shader_create_ex(config);
  assert(s);
  return s;
}

static uint64_t frame_hash(const struct pocket_display_shader_frame *f) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t y = 0; y < f->height; y++)
    for (size_t x = 0; x < f->width * 4; x++) {
      hash ^= f->pixels[y * f->stride + x];
      hash *= UINT64_C(1099511628211);
    }
  return hash;
}

static void assert_same_frame(struct pocket_display_shader_frame a, struct pocket_display_shader_frame b) {
  assert(a.width == b.width && a.height == b.height && a.stride == b.stride);
  for (size_t y = 0; y < a.height; y++)
    assert(!memcmp(a.pixels + y * a.stride, b.pixels + y * b.stride, a.width * 4));
}

static void test_nearest_rgba_and_ownership(void) {
  uint8_t src[24], original[24];
  memset(src, 0xcd, sizeof src);
  const uint32_t pixels[] = {rgba(0x11, 0x22, 0x33, 0x44), rgba(0x55, 0x66, 0x77, 0x88),
                             rgba(0x99, 0xaa, 0xbb, 0xcc), rgba(0xdd, 0xee, 0x12, 0x34)};
  put(src, 12, 0, 0, pixels[0]);
  put(src, 12, 1, 0, pixels[1]);
  put(src, 12, 0, 1, pixels[2]);
  put(src, 12, 1, 1, pixels[3]);
  memcpy(original, src, sizeof src);
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_NONE);
  struct pocket_display_shader_frame f = render(s, src, 2, 2, 12, 4, 4);
  assert(!memcmp(src, original, sizeof src));
  for (size_t y = 0; y < 4; y++)
    for (size_t x = 0; x < 4; x++)
      assert(at(&f, x, y) == pixels[(y / 2) * 2 + x / 2]);
  assert(f.pixels[0] == 0x11 && f.pixels[1] == 0x22 && f.pixels[2] == 0x33 && f.pixels[3] == 0x44);

  uint8_t *owned = f.pixels;
  f = render(s, src, 2, 2, 12, 4, 4);
  assert(f.pixels == owned);
  f = render(s, src, 2, 2, 12, 6, 2);
  for (size_t x = 0; x < 6; x++)
    assert(at(&f, x, 1) == pixels[2 + x / 3]);
  f = render(s, src, 2, 2, 12, 1, 1);
  assert(at(&f, 0, 0) == pixels[3]);
  pocket_display_shader_destroy(s);
  puts("PASS nearest RGBA, padded stride, resize, and owned output reuse");
}

static void test_invalid_arguments(void) {
  struct pocket_display_shader_config bad_config = {(enum pocket_display_shader_mode)99, false};
  assert(!pocket_display_shader_create(bad_config));
  pocket_display_shader_destroy(NULL);
  uint8_t src[16] = {0};
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_NONE);
  struct pocket_display_shader_frame f;
  assert(pocket_display_shader_process(s, NULL, 1, 1, 4, 1, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(!f.pixels && !f.width && !f.height && !f.stride);
  assert(pocket_display_shader_process(NULL, src, 1, 1, 4, 1, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 0, 1, 4, 1, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 1, 1, 3, 1, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 1, 1, 4, 0, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 1, 1, 4, POCKET_DISPLAY_SHADER_MAX_DIMENSION + 1, 1, &f) ==
         POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 2, 2, SIZE_MAX, 1, 1, &f) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  assert(pocket_display_shader_process(s, src, 1, 1, 4, 1, 1, NULL) == POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
  pocket_display_shader_destroy(s);
  struct pocket_display_shader_config_ex extended;
  memset(&extended, 0, sizeof extended);
  extended.mode = (enum pocket_display_shader_mode)(POCKET_DISPLAY_SHADER_LCD_PAPER + 1);
  assert(!pocket_display_shader_create_ex(extended));
  extended.mode = POCKET_DISPLAY_SHADER_NONE;
  extended.smoothing = (enum pocket_display_shader_smoothing)99;
  assert(!pocket_display_shader_create_ex(extended));
  extended.smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  extended.grid_strength = (enum pocket_display_shader_grid_strength)99;
  assert(!pocket_display_shader_create_ex(extended));
  extended.grid_strength = POCKET_DISPLAY_SHADER_GRID_MEDIUM;
  struct pocket_display_shader *valid = pocket_display_shader_create_ex(extended);
  assert(valid);
  pocket_display_shader_destroy(valid);
  puts("PASS invalid legacy/extended modes, nulls, dimensions, strides, and overflow rejection");
}

static void test_lcd_pixels(void) {
  uint8_t src[8];
  uint32_t left = rgba(200, 100, 40, 201), right = rgba(20, 40, 80, 202);
  put(src, 8, 0, 0, left);
  put(src, 8, 1, 0, right);
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_LCD);
  struct pocket_display_shader_frame f = render(s, src, 2, 1, 8, 6, 3);
  for (size_t y = 0; y < 3; y++)
    for (size_t x = 0; x < 6; x++) {
      uint32_t p = x < 3 ? left : right;
      bool grid = y == 0 || x == 0 || x == 3;
      assert(at(&f, x, y) == (grid ? dim(p, 13, 20) : p));
    }
  assert(at(&f, 1, 1) == left && at(&f, 0, 1) == dim(left, 13, 20));
  pocket_display_shader_destroy(s);
  puts("PASS LCD top/left thirds, RGB darkening, source cells, and alpha");
}

static void test_scanline_pixels(void) {
  uint8_t src[8];
  uint32_t top = rgba(200, 100, 40, 201), bottom = rgba(20, 40, 80, 202);
  put(src, 4, 0, 0, top);
  put(src, 4, 0, 1, bottom);
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_SCANLINES);
  struct pocket_display_shader_frame f = render(s, src, 1, 2, 4, 2, 4);
  for (size_t y = 0; y < 4; y++)
    for (size_t x = 0; x < 2; x++) {
      uint32_t p = y < 2 ? top : bottom;
      assert(at(&f, x, y) == (!(y & 1) ? dim(p, 1, 2) : p));
    }
  pocket_display_shader_destroy(s);
  puts("PASS scanline top halves, row mapping, RGB darkening, and alpha");
}

static uint32_t reference_gba(uint32_t p) {
  double in[3] = {pow((p >> 24) / 255.0, 2.7) * 0.99, pow(((p >> 16) & 0xff) / 255.0, 2.7) * 0.99,
                  pow(((p >> 8) & 0xff) / 255.0, 2.7) * 0.99};
  double out[3] = {0.84 * in[0] + 0.18 * in[1], 0.09 * in[0] + 0.67 * in[1] + 0.26 * in[2],
                   0.15 * in[0] + 0.10 * in[1] + 0.73 * in[2]};
  unsigned c[3];
  for (unsigned i = 0; i < 3; i++) {
    if (out[i] < 0)
      out[i] = 0;
    if (out[i] > 1)
      out[i] = 1;
    c[i] = (unsigned)lrint(pow(out[i], 0.4625) * 255.0);
  }
  return rgba(c[0], c[1], c[2], p & 0xff);
}

static unsigned channel_delta(uint32_t a, uint32_t b, unsigned shift) {
  unsigned x = (a >> shift) & 0xff, y = (b >> shift) & 0xff;
  return x > y ? x - y : y - x;
}

static void test_gba_color_pixels(void) {
  const uint32_t colors[] = {rgba(0, 0, 0, 1), rgba(255, 255, 255, 2), rgba(255, 0, 0, 3),
                                    rgba(0, 255, 0, 4), rgba(0, 0, 255, 5), rgba(37, 121, 203, 6)};
  uint8_t src[sizeof colors / sizeof *colors * 4];
  for (size_t i = 0; i < sizeof colors / sizeof *colors; i++)
    put(src, sizeof src, i, 0, colors[i]);
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_GBA_COLOR);
  struct pocket_display_shader_frame f = render(s, src, 6, 1, sizeof src, 6, 1);
  for (size_t i = 0; i < 6; i++) {
    uint32_t actual = at(&f, i, 0), expected = reference_gba(colors[i]);
    for (unsigned shift = 0; shift <= 24; shift += 8)
      assert(channel_delta(actual, expected, shift) <= 2);
    assert((actual & 0xff) == (colors[i] & 0xff));
  }
  struct pocket_display_shader *once = shader(POCKET_DISPLAY_SHADER_GBA_COLOR);
  struct pocket_display_shader_config config = {POCKET_DISPLAY_SHADER_GBA_COLOR, true};
  struct pocket_display_shader *also_once = pocket_display_shader_create(config);
  assert(also_once);
  struct pocket_display_shader_frame a = render(once, src, 6, 1, sizeof src, 12, 2);
  struct pocket_display_shader_frame b = render(also_once, src, 6, 1, sizeof src, 12, 2);
  assert(!memcmp(a.pixels, b.pixels, a.height * a.stride));
  pocket_display_shader_destroy(also_once);
  pocket_display_shader_destroy(once);
  pocket_display_shader_destroy(s);
  puts("PASS GBA colour reference values, matrix/gamma, alpha, and single application");
}

static void test_edge_smooth_pixels(void) {
  uint32_t a = rgba(10, 10, 10, 50), red = rgba(200, 0, 0, 51);
  uint32_t green = rgba(0, 200, 0, 52), blue = rgba(0, 0, 200, 53);
  const uint32_t source[] = {a, red, a, red, green, blue, a, blue, a};
  uint8_t src[36];
  for (size_t y = 0; y < 3; y++)
    for (size_t x = 0; x < 3; x++)
      put(src, 12, x, y, source[y * 3 + x]);
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_EDGE_SMOOTH);
  struct pocket_display_shader_frame f = render(s, src, 3, 3, 12, 6, 6);
  assert(at(&f, 2, 2) == red && at(&f, 3, 2) == green);
  assert(at(&f, 2, 3) == green && at(&f, 3, 3) == blue);
  assert(at(&f, 0, 0) == a && at(&f, 5, 5) == a);

  uint8_t flat[16];
  for (size_t y = 0; y < 2; y++)
    for (size_t x = 0; x < 2; x++)
      put(flat, 8, x, y, rgba(12, 34, 56, 173));
  f = render(s, flat, 2, 2, 8, 5, 5);
  for (size_t y = 0; y < 5; y++)
    for (size_t x = 0; x < 5; x++)
      assert(at(&f, x, y) == rgba(12, 34, 56, 173));
  pocket_display_shader_destroy(s);
  puts("PASS Scale2x edge quadrants, clamped borders, flat colors, resize, and alpha");
}

static uint32_t reference_crt_fetch(const uint32_t *src, size_t w, size_t h, long x, long y) {
  x = x < 0 ? 0 : x >= (long)w ? (long)w - 1 : x;
  y = y < 0 ? 0 : y >= (long)h ? (long)h - 1 : y;
  return src[y * w + x];
}

static double reference_beam(double color, double distance) {
  double width = 0.22 + 0.10 * color;
  return exp(-distance * distance / (2.0 * width * width));
}

static uint32_t reference_crt(const uint32_t *src, size_t sw, size_t sh, size_t dw, size_t dh, size_t x, size_t y) {
  double px = (x + 0.5) * sw / dw - 0.5, py = (y + 0.5) * sh / dh - 0.5;
  long bx = (long)floor(px), by = (long)floor(py);
  double fx = px - bx, fy = py - by;
  fx = (fx - 0.2) / 0.6;
  fx = fx < 0 ? 0 : fx > 1 ? 1 : fx;
  fx = fx * fx * (3.0 - 2.0 * fx);
  uint32_t p00 = reference_crt_fetch(src, sw, sh, bx, by);
  uint32_t p10 = reference_crt_fetch(src, sw, sh, bx + 1, by);
  uint32_t p01 = reference_crt_fetch(src, sw, sh, bx, by + 1);
  uint32_t p11 = reference_crt_fetch(src, sw, sh, bx + 1, by + 1);
  unsigned rgb[3];
  for (unsigned channel = 0; channel < 3; channel++) {
    unsigned shift = 24 - channel * 8;
    double a = pow(((p00 >> shift) & 0xff) / 255.0, 2.2);
    double b = pow(((p10 >> shift) & 0xff) / 255.0, 2.2);
    double c = pow(((p01 >> shift) & 0xff) / 255.0, 2.2);
    double d = pow(((p11 >> shift) & 0xff) / 255.0, 2.2);
    double row0 = a + (b - a) * fx, row1 = c + (d - c) * fx;
    double linear = row0 * reference_beam(row0, fy) + row1 * reference_beam(row1, 1.0 - fy);
    linear *= (x % 3 == channel ? 1.0 : 0.6) * 1.5;
    linear = linear < 0 ? 0 : linear > 1 ? 1 : linear;
    rgb[channel] = (unsigned)lrint(pow(linear, 1.0 / 2.2) * 255.0);
  }
  size_t sx = (2 * x + 1) * sw / (2 * dw), sy = (2 * y + 1) * sh / (2 * dh);
  return rgba(rgb[0], rgb[1], rgb[2], src[sy * sw + sx] & 0xff);
}

static void test_crt_pixels(void) {
  uint8_t src[4];
  put(src, 4, 0, 0, rgba(255, 255, 255, 123));
  struct pocket_display_shader *s = shader(POCKET_DISPLAY_SHADER_CRT);
  struct pocket_display_shader_frame f = render(s, src, 1, 1, 4, 3, 3);
  double bloom = 1.0 + exp(-1.0 / (2.0 * 0.32 * 0.32));
  unsigned off = (unsigned)lrint(pow(bloom * 0.6 * 1.5, 1.0 / 2.2) * 255.0);
  const uint32_t expected[] = {rgba(255, off, off, 123), rgba(off, 255, off, 123), rgba(off, off, 255, 123)};
  for (size_t x = 0; x < 3; x++) {
    uint32_t actual = at(&f, x, 1);
    for (unsigned shift = 0; shift <= 24; shift += 8)
      assert(channel_delta(actual, expected[x], shift) <= 2);
  }
  for (size_t y = 0; y < 3; y++)
    for (size_t x = 0; x < 3; x++)
      assert((at(&f, x, y) & 0xff) == 123);

  const uint32_t colors[] = {rgba(230, 20, 10, 173), rgba(15, 190, 45, 173), rgba(25, 60, 220, 173),
                             rgba(180, 160, 90, 173)};
  uint8_t sample[16];
  for (size_t y = 0; y < 2; y++)
    for (size_t x = 0; x < 2; x++)
      put(sample, 8, x, y, colors[y * 2 + x]);
  f = render(s, sample, 2, 2, 8, 5, 4);
  for (size_t y = 0; y < 4; y++)
    for (size_t x = 0; x < 5; x++) {
      uint32_t actual = at(&f, x, y), reference = reference_crt(colors, 2, 2, 5, 4, x, y);
      for (unsigned shift = 0; shift <= 24; shift += 8)
        assert(channel_delta(actual, reference, shift) <= 4);
      assert((actual & 0xff) == 173);
    }
  pocket_display_shader_destroy(s);
  puts("PASS CRT linear beams, RGB mask, full fractional-scale reference, clamping, and alpha");
}

static void test_determinism_and_input_ownership(void) {
  uint8_t src[32], original[32];
  for (size_t i = 0; i < sizeof src; i++)
    src[i] = (uint8_t)(i * 37 + 11);
  for (size_t y = 0; y < 2; y++)
    for (size_t x = 0; x < 3; x++)
      src[y * 16 + x * 4 + 3] = 173;
  memcpy(original, src, sizeof src);
  for (unsigned mode = 0; mode <= POCKET_DISPLAY_SHADER_EDGE_SMOOTH; mode++) {
    struct pocket_display_shader_config config = {(enum pocket_display_shader_mode)mode, mode & 1};
    struct pocket_display_shader *s = pocket_display_shader_create(config);
    assert(s);
    struct pocket_display_shader_frame f = render(s, src, 3, 2, 16, 9, 6);
    size_t bytes = f.height * f.stride;
    uint8_t *copy = malloc(bytes);
    assert(copy);
    memcpy(copy, f.pixels, bytes);
    f = render(s, src, 3, 2, 16, 9, 6);
    assert(!memcmp(copy, f.pixels, bytes));
    assert(!memcmp(src, original, sizeof src));
    for (size_t y = 0; y < f.height; y++)
      for (size_t x = 0; x < f.width; x++)
        assert(f.pixels[y * f.stride + x * 4 + 3] == 173);
    free(copy);
    pocket_display_shader_destroy(s);
  }
  puts("PASS every mode deterministic, composable with GBA colour, and input read-only");
}

static void test_grid_strengths(void) {
  uint8_t src[8];
  uint32_t left = rgba(200, 100, 40, 201), right = rgba(20, 40, 80, 202);
  put(src, 8, 0, 0, left);
  put(src, 8, 1, 0, right);
  const enum pocket_display_shader_grid_strength grids[] = {
      POCKET_DISPLAY_SHADER_GRID_SOFT, POCKET_DISPLAY_SHADER_GRID_MEDIUM, POCKET_DISPLAY_SHADER_GRID_STRONG};
  const unsigned numerators[] = {4, 13, 1}, denominators[] = {5, 20, 2};
  for (unsigned i = 0; i < 3; i++) {
    struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_LCD, false,
                                                POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false, grids[i]);
    struct pocket_display_shader_frame f = render(s, src, 2, 1, 8, 6, 3);
    for (size_t y = 0; y < 3; y++)
      for (size_t x = 0; x < 6; x++) {
        uint32_t p = x < 3 ? left : right;
        bool grid = y == 0 || x == 0 || x == 3;
        assert(at(&f, x, y) == (grid ? dim(p, numerators[i], denominators[i]) : p));
      }
    pocket_display_shader_destroy(s);
  }
  puts("PASS LCD SOFT/MEDIUM/STRONG independent grid strengths");
}

static void test_unlit_pixels(void) {
  uint8_t white[4], black[4];
  put(white, 4, 0, 0, rgba(255, 255, 255, 201));
  put(black, 4, 0, 0, rgba(0, 0, 0, 202));
  struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                              POCKET_DISPLAY_SHADER_SMOOTHING_OFF, true,
                                              POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame f = render(s, white, 1, 1, 4, 1, 1);
  assert(at(&f, 0, 0) == rgba(209, 214, 196, 201));
  f = render(s, black, 1, 1, 4, 1, 1);
  assert(at(&f, 0, 0) == rgba(0, 0, 0, 202));

  uint8_t shadow[12];
  put(shadow, 12, 0, 0, rgba(0, 0, 0, 203));
  put(shadow, 12, 1, 0, rgba(255, 255, 255, 203));
  put(shadow, 12, 2, 0, rgba(255, 255, 255, 203));
  f = render(s, shadow, 3, 1, 12, 3, 1);
  uint32_t first = at(&f, 1, 0), last = at(&f, 2, 0);
  assert((first >> 24) < 209 && (last >> 24) == 209);
  assert((first & 0xff) == 203 && (last & 0xff) == 203);
  assert(at(&f, 0, 0) == rgba(0, 0, 0, 203));
  f = render(s, shadow, 3, 1, 12, 7, 5);
  for (size_t y = 0; y < f.height; y++)
    for (size_t x = 0; x < f.width; x++)
      assert((at(&f, x, y) & 0xff) == 203);
  pocket_display_shader_destroy(s);
  puts("PASS UNLIT backing, dark ink, up-left shadow, fractional output, and alpha");
}

static double reference_fract(double x) {
  return x - floor(x);
}

static double reference_hash(double x, double y) {
  x = reference_fract(x * 0.1031);
  y = reference_fract(y * 0.1030);
  double dot = x * (y + 33.33) + y * (x + 33.33);
  x += dot;
  y += dot;
  return reference_fract((x + y) * x);
}

static double reference_noise(double x, double y) {
  double ix = floor(x), iy = floor(y), fx = x - ix, fy = y - iy;
  fx = fx * fx * (3.0 - 2.0 * fx);
  fy = fy * fy * (3.0 - 2.0 * fy);
  double h00 = reference_hash(ix, iy), h10 = reference_hash(ix + 1, iy);
  double h01 = reference_hash(ix, iy + 1), h11 = reference_hash(ix + 1, iy + 1);
  double top = h00 + (h10 - h00) * fx, bottom = h01 + (h11 - h01) * fx;
  return top + (bottom - top) * fy;
}

static double reference_smoothstep(double lo, double hi, double x) {
  double t = (x - lo) / (hi - lo);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return t * t * (3 - 2 * t);
}

static struct zrgb_test {
  double r, g, b;
} reference_paper(double x, double y) {
  double n = 0.2 * reference_noise(x / 90, y / 90) + 0.3 * reference_noise(x / 22, y / 22) +
             0.3 * reference_noise(x / 5, y / 5) + 0.2 * reference_hash(x, y);
  double fibre = fmax(reference_smoothstep(0.7, 0.95, reference_noise(x / 2 + 17, y / 14 + 17)),
                      reference_smoothstep(0.7, 0.95, reference_noise(x / 14 + 51, y / 2 + 51)));
  double level = 0.88 + 0.12 * n - 0.025 * fibre;
  return (struct zrgb_test){0.98 * level, 0.96 * level, 0.90 * level};
}

static void test_lcd_paper_pixels(void) {
  uint8_t white[4], black[4];
  put(white, 4, 0, 0, rgba(255, 255, 255, 207));
  put(black, 4, 0, 0, rgba(0, 0, 0, 208));
  struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_LCD_PAPER, false,
                                              POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                                              POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame f = render(s, white, 1, 1, 4, 1, 1);
  struct zrgb_test paper = reference_paper(0.5, 0.5);
  uint32_t expected = rgba((unsigned)lrint(paper.r * 255), (unsigned)lrint(paper.g * 255),
                           (unsigned)lrint(paper.b * 255), 207);
  for (unsigned shift = 0; shift <= 16; shift += 8)
    assert(channel_delta(at(&f, 0, 0), expected, shift) <= 1);
  assert((at(&f, 0, 0) & 0xff) == 207);
  f = render(s, black, 1, 1, 4, 5, 4);
  for (size_t y = 0; y < f.height; y++)
    for (size_t x = 0; x < f.width; x++)
      assert(at(&f, x, y) == rgba(0, 0, 0, 208));
  pocket_display_shader_destroy(s);

  struct pocket_display_shader *soft = shader_ex(POCKET_DISPLAY_SHADER_LCD_PAPER, false,
                                                 POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                                                 POCKET_DISPLAY_SHADER_GRID_SOFT);
  struct pocket_display_shader *medium = shader_ex(POCKET_DISPLAY_SHADER_LCD_PAPER, false,
                                                   POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                                                   POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader *strong = shader_ex(POCKET_DISPLAY_SHADER_LCD_PAPER, false,
                                                   POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                                                   POCKET_DISPLAY_SHADER_GRID_STRONG);
  struct pocket_display_shader_frame a = render(soft, white, 1, 1, 4, 3, 3);
  struct pocket_display_shader_frame b = render(medium, white, 1, 1, 4, 3, 3);
  struct pocket_display_shader_frame c = render(strong, white, 1, 1, 4, 3, 3);
  assert((at(&a, 0, 0) >> 24) > (at(&b, 0, 0) >> 24));
  assert((at(&b, 0, 0) >> 24) > (at(&c, 0, 0) >> 24));
  assert(frame_hash(&a) != frame_hash(&b) && frame_hash(&b) != frame_hash(&c));
  pocket_display_shader_destroy(strong);
  pocket_display_shader_destroy(medium);
  pocket_display_shader_destroy(soft);
  puts("PASS LCD PAPER independent noise golden, dark ink, grid curve strengths, and alpha");
}

static size_t make_smoothing_fixture(uint8_t *src, uint32_t *palette) {
  const uint32_t a = rgba(20, 30, 40, 173), b = rgba(230, 240, 220, 173);
  const uint32_t c = rgba(200, 30, 40, 173), d = rgba(20, 180, 80, 173), e = rgba(30, 80, 220, 173);
  const uint32_t pixels[49] = {a, a, a, b, b, b, b, a, a, a, a, b, b, b, c, a, a, a, a, b, b,
                               c, c, a, e, a, b, b, c, c, a, a, a, b, b, c, c, c, a, a, a, d,
                               c, c, c, c, a, d, d};
  for (size_t i = 0; i < 49; i++)
    put(src, 7 * 4, i % 7, i / 7, pixels[i]);
  palette[0] = a;
  palette[1] = b;
  palette[2] = c;
  palette[3] = d;
  palette[4] = e;
  return 49;
}

static double reference_clamp01(double x) {
  return x < 0 ? 0 : x > 1 ? 1 : x;
}

static uint32_t reference_bilinear_rgba(const uint32_t *src, size_t sw, size_t sh, double u, double v) {
  double px = u * sw - 0.5, py = v * sh - 0.5;
  long bx = (long)floor(px), by = (long)floor(py);
  double fx = px - bx, fy = py - by;
  uint32_t p00 = reference_crt_fetch(src, sw, sh, bx, by);
  uint32_t p10 = reference_crt_fetch(src, sw, sh, bx + 1, by);
  uint32_t p01 = reference_crt_fetch(src, sw, sh, bx, by + 1);
  uint32_t p11 = reference_crt_fetch(src, sw, sh, bx + 1, by + 1);
  unsigned channels[4];
  for (unsigned c = 0; c < 4; c++) {
    unsigned shift = 24 - c * 8;
    double a = ((p00 >> shift) & 0xff) / 255.0, b = ((p10 >> shift) & 0xff) / 255.0;
    double d = ((p01 >> shift) & 0xff) / 255.0, e = ((p11 >> shift) & 0xff) / 255.0;
    double top = a + (b - a) * fx, bottom = d + (e - d) * fx;
    channels[c] = (unsigned)lrint(reference_clamp01(top + (bottom - top) * fy) * 255.0);
  }
  return rgba(channels[0], channels[1], channels[2], channels[3]);
}

static uint32_t reference_sharp_bilinear(const uint32_t *src, size_t sw, size_t sh, size_t dw, size_t dh,
                                         size_t x, size_t y) {
  size_t scale_x = dw / sw ? dw / sw : 1, scale_y = dh / sh ? dh / sh : 1;
  double range_x = 0.5 - 0.5 / scale_x, range_y = 0.5 - 0.5 / scale_y;
  double texel_x = (x + 0.5) / dw * sw, texel_y = (y + 0.5) / dh * sh;
  double base_x = floor(texel_x), base_y = floor(texel_y);
  double center_x = texel_x - base_x - 0.5, center_y = texel_y - base_y - 0.5;
  double clamped_x = fmax(-range_x, fmin(range_x, center_x));
  double clamped_y = fmax(-range_y, fmin(range_y, center_y));
  double fx = (center_x - clamped_x) * scale_x + 0.5;
  double fy = (center_y - clamped_y) * scale_y + 0.5;
  return reference_bilinear_rgba(src, sw, sh, (base_x + fx) / sw, (base_y + fy) / sh);
}

static uint32_t reference_resample(const uint32_t *src, size_t sw, size_t sh, size_t dw, size_t dh, size_t x,
                                   size_t y) {
  double u = (x + 0.5) / dw, v = (y + 0.5) / dh;
  uint32_t p = reference_bilinear_rgba(src, sw, sh, u, v);
  uint32_t alpha = reference_crt_fetch(src, sw, sh, (long)floor(u * sw), (long)floor(v * sh)) & 0xff;
  return (p & UINT32_C(0xffffff00)) | alpha;
}

static void reference_cas_load(uint32_t p, double *c) {
  c[0] = (p >> 24) / 255.0;
  c[1] = ((p >> 16) & 0xff) / 255.0;
  c[2] = ((p >> 8) & 0xff) / 255.0;
  for (unsigned i = 0; i < 3; i++)
    c[i] *= c[i];
}

static uint32_t reference_cas_pixel(const uint32_t *scaled, size_t w, size_t h, size_t x, size_t y) {
  double b[3], d[3], e[3], f[3], hh[3];
  reference_cas_load(reference_crt_fetch(scaled, w, h, (long)x, (long)y - 1), b);
  reference_cas_load(reference_crt_fetch(scaled, w, h, (long)x - 1, (long)y), d);
  reference_cas_load(reference_crt_fetch(scaled, w, h, (long)x, (long)y), e);
  reference_cas_load(reference_crt_fetch(scaled, w, h, (long)x + 1, (long)y), f);
  reference_cas_load(reference_crt_fetch(scaled, w, h, (long)x, (long)y + 1), hh);
  double mn = fmin(fmin(fmin(d[1], e[1]), f[1]), fmin(b[1], hh[1]));
  double mx = fmax(fmax(fmax(d[1], e[1]), f[1]), fmax(b[1], hh[1]));
  double weight = mx > 0 ? -sqrt(reference_clamp01(fmin(mn, 1.0 - mx) / mx)) / 8.0 : 0;
  double rcp_weight = 1.0 / (1.0 + 4.0 * weight);
  unsigned rgb[3];
  for (unsigned c = 0; c < 3; c++) {
    double value = (b[c] * weight + d[c] * weight + f[c] * weight + hh[c] * weight + e[c]) * rcp_weight;
    rgb[c] = (unsigned)lrint(sqrt(reference_clamp01(value)) * 255.0);
  }
  return rgba(rgb[0], rgb[1], rgb[2], scaled[y * w + x] & 0xff);
}

static void test_new_smoothing_references(void) {
  assert(POCKET_DISPLAY_SHADER_SMOOTHING_OFF == 0 && POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X == 1 &&
         POCKET_DISPLAY_SHADER_SMOOTHING_XBR == 2 && POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ == 3 &&
         POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX == 4 && POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR == 5 &&
         POCKET_DISPLAY_SHADER_SMOOTHING_CAS == 6 && POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X == 7);
  uint8_t src[49 * 4];
  uint32_t palette[5], colors[49];
  make_smoothing_fixture(src, palette);
  for (size_t i = 0; i < 49; i++)
    colors[i] = rgba(src[i * 4], src[i * 4 + 1], src[i * 4 + 2], src[i * 4 + 3]);

  struct pocket_display_shader *sharp = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                  POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR, false,
                                                  POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame f = render(sharp, src, 7, 7, 7 * 4, 17, 13);
  for (size_t y = 0; y < f.height; y++)
    for (size_t x = 0; x < f.width; x++) {
      uint32_t actual = at(&f, x, y), expected = reference_sharp_bilinear(colors, 7, 7, 17, 13, x, y);
      for (unsigned shift = 0; shift <= 24; shift += 8)
        assert(channel_delta(actual, expected, shift) <= 2);
    }
  uint8_t edge[8];
  put(edge, 8, 0, 0, rgba(10, 20, 30, 40));
  put(edge, 8, 1, 0, rgba(200, 210, 220, 230));
  f = render(sharp, edge, 2, 1, 8, 6, 3);
  for (size_t y = 0; y < f.height; y++)
    for (size_t x = 0; x < f.width; x++)
      assert(at(&f, x, y) == (x < 3 ? rgba(10, 20, 30, 40) : rgba(200, 210, 220, 230)));
  pocket_display_shader_destroy(sharp);

  const size_t cas_w = 11, cas_h = 9;
  uint32_t *scaled = malloc(cas_w * cas_h * sizeof *scaled);
  assert(scaled);
  for (size_t y = 0; y < cas_h; y++)
    for (size_t x = 0; x < cas_w; x++)
      scaled[y * cas_w + x] = reference_resample(colors, 7, 7, cas_w, cas_h, x, y);
  struct pocket_display_shader *cas = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                POCKET_DISPLAY_SHADER_SMOOTHING_CAS, false,
                                                POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  f = render(cas, src, 7, 7, 7 * 4, cas_w, cas_h);
  for (size_t y = 0; y < cas_h; y++)
    for (size_t x = 0; x < cas_w; x++) {
      uint32_t actual = at(&f, x, y), expected = reference_cas_pixel(scaled, cas_w, cas_h, x, y);
      for (unsigned shift = 0; shift <= 24; shift += 8)
        assert(channel_delta(actual, expected, shift) <= 2);
    }
  free(scaled);
  put(edge, 8, 0, 0, rgba(0, 0, 0, 173));
  put(edge, 8, 1, 0, rgba(255, 255, 255, 173));
  f = render(cas, edge, 2, 1, 8, 8, 1);
  bool interpolated = false;
  for (size_t x = 0; x < f.width; x++) {
    unsigned red = at(&f, x, 0) >> 24;
    interpolated |= red > 0 && red < 255;
    assert((at(&f, x, 0) & 0xff) == 173);
  }
  assert(interpolated);
  pocket_display_shader_destroy(cas);

  struct pocket_display_shader *hq = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                               POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X, false,
                                               POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  f = render(hq, src, 7, 7, 7 * 4, 21, 21);
  /* Generated by unmodified hq3x_32_rb from grom358/hqx a1c7d415 on this synthetic fixture. */
  assert(frame_hash(&f) == UINT64_C(0x4835529424d23819));
  assert(at(&f, 0, 0) == rgba(20, 30, 40, 173));
  assert(at(&f, 9, 0) == rgba(177, 187, 175, 173));
  assert(at(&f, 9, 9) == rgba(25, 55, 130, 173));
  assert(at(&f, 12, 12) == rgba(20, 30, 40, 173));
  assert(at(&f, 20, 20) == rgba(20, 180, 80, 173));
  put(edge, 8, 0, 0, rgba(0, 0, 0, 40));
  put(edge, 8, 1, 0, rgba(255, 255, 255, 230));
  f = render(hq, edge, 2, 1, 8, 6, 3);
  for (size_t y = 0; y < f.height; y++)
    for (size_t x = 0; x < f.width; x++)
      assert((at(&f, x, y) & 0xff) == (x < 3 ? 40u : 230u));
  pocket_display_shader_destroy(hq);
  puts("PASS SHARP_BILINEAR/CAS independent pixel references, integer geometry, and upstream HQ3X golden");
}

static void test_smoothing_goldens(void) {
  uint8_t src[49 * 4];
  uint32_t palette[5];
  make_smoothing_fixture(src, palette);
  const uint64_t expected[] = {UINT64_C(0x92fdcfb1247b912b), UINT64_C(0x4e1f0f30f39b2e67),
                               UINT64_C(0x72f3c93d4963f747), UINT64_C(0xec8dae81f9a19518)};
  for (unsigned smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
       smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX; smoothing++) {
    struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                (enum pocket_display_shader_smoothing)smoothing, false,
                                                POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader_frame f = render(s, src, 7, 7, 7 * 4, 21, 21);
    assert(frame_hash(&f) == expected[smoothing - 1]);
    for (size_t y = 0; y < f.height; y++)
      for (size_t x = 0; x < f.width; x++) {
        uint32_t p = at(&f, x, y);
        assert((p & 0xff) == 173);
        if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX) {
          bool found = false;
          for (size_t color = 0; color < 5; color++)
            found |= p == palette[color];
          assert(found);
        }
      }
    if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBR)
      assert(at(&f, 9, 0) == rgba(178, 188, 175, 173));
    if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ)
      assert(at(&f, 9, 0) == rgba(173, 183, 171, 173));
    pocket_display_shader_destroy(s);
  }

  struct pocket_display_shader *fractional = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                       POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, false,
                                                       POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame fractional_frame = render(fractional, src, 7, 7, 7 * 4, 17, 13);
  assert(frame_hash(&fractional_frame) == UINT64_C(0xcbce32ae4c59d098));
  pocket_display_shader_destroy(fractional);

  struct pocket_display_shader *legacy = shader(POCKET_DISPLAY_SHADER_EDGE_SMOOTH);
  struct pocket_display_shader *independent = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                        POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X, false,
                                                        POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame a = render(legacy, src, 7, 7, 7 * 4, 14, 14);
  struct pocket_display_shader_frame b = render(independent, src, 7, 7, 7 * 4, 14, 14);
  assert_same_frame(a, b);
  pocket_display_shader_destroy(independent);
  pocket_display_shader_destroy(legacy);

  uint8_t flat[4];
  put(flat, 4, 0, 0, rgba(12, 34, 56, 174));
  const size_t sizes[][2] = {{1, 1}, {3, 3}, {5, 2}};
  for (unsigned smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
       smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX; smoothing++) {
    struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                (enum pocket_display_shader_smoothing)smoothing, false,
                                                POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    for (size_t size = 0; size < 3; size++) {
      struct pocket_display_shader_frame f = render(s, flat, 1, 1, 4, sizes[size][0], sizes[size][1]);
      for (size_t y = 0; y < f.height; y++)
        for (size_t x = 0; x < f.width; x++)
          assert(at(&f, x, y) == rgba(12, 34, 56, 174));
    }
    pocket_display_shader_destroy(s);
  }
  puts("PASS Scale2x/xBR/xBRZ/ScaleFX fixed goldens, exact blends, source colors, flat 1x/fractional output");
}

struct smoothing_mock {
  struct pocket_display_shader *cpu;
  unsigned calls;
  enum pocket_display_shader_smoothing smoothing;
  size_t sw, sh, dw, dh;
  uint64_t input_hash;
  bool fail, invalid;
};

static bool smoothing_callback(void *context, enum pocket_display_shader_smoothing smoothing, const void *src,
                               size_t sw, size_t sh, size_t stride, size_t dw, size_t dh,
                               struct pocket_display_shader_frame *out) {
  struct smoothing_mock *mock = context;
  mock->calls++;
  mock->smoothing = smoothing;
  mock->sw = sw;
  mock->sh = sh;
  mock->dw = dw;
  mock->dh = dh;
  const struct pocket_display_shader_frame input = {(uint8_t *)src, sw, sh, stride};
  mock->input_hash = frame_hash(&input);
  if (mock->fail)
    return false;
  if (mock->invalid) {
    static uint8_t pixel[4] = {1, 2, 3, 4};
    *out = (struct pocket_display_shader_frame){pixel, dw, dh, 4};
    return true;
  }
  *out = render(mock->cpu, src, sw, sh, stride, dw, dh);
  return true;
}

static void test_smoothing_callback(void) {
  uint8_t src[49 * 4];
  uint32_t palette[5];
  make_smoothing_fixture(src, palette);
  struct pocket_display_shader *color = shader(POCKET_DISPLAY_SHADER_GBA_COLOR);
  struct pocket_display_shader_frame colored = render(color, src, 7, 7, 7 * 4, 7, 7);
  uint64_t colored_hash = frame_hash(&colored);
  pocket_display_shader_destroy(color);
  pocket_display_shader_set_smoothing_callback(NULL, smoothing_callback, NULL);

  for (unsigned smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
       smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X; smoothing++) {
    const struct pocket_display_shader_config_ex config = {
        POCKET_DISPLAY_SHADER_LCD_PAPER, true, (enum pocket_display_shader_smoothing)smoothing, true,
        POCKET_DISPLAY_SHADER_GRID_STRONG};
    struct pocket_display_shader *expected_shader = pocket_display_shader_create_ex(config);
    struct pocket_display_shader *actual_shader = pocket_display_shader_create_ex(config);
    const struct pocket_display_shader_config_ex cpu_config = {
        POCKET_DISPLAY_SHADER_NONE, false, (enum pocket_display_shader_smoothing)smoothing, false,
        POCKET_DISPLAY_SHADER_GRID_MEDIUM};
    struct smoothing_mock mock;
    memset(&mock, 0, sizeof mock);
    mock.cpu = pocket_display_shader_create_ex(cpu_config);
    assert(expected_shader && actual_shader && mock.cpu);
    struct pocket_display_shader_frame expected =
        render(expected_shader, src, 7, 7, 7 * 4, 11, 9);
    pocket_display_shader_set_smoothing_callback(actual_shader, smoothing_callback, &mock);
    struct pocket_display_shader_frame actual = render(actual_shader, src, 7, 7, 7 * 4, 11, 9);
    bool accelerated = smoothing != POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X &&
                       smoothing != POCKET_DISPLAY_SHADER_SMOOTHING_XBR;
    assert(mock.calls == (accelerated ? 1u : 0u));
    assert_same_frame(actual, expected);
    if (accelerated) {
      bool fixed3x = smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX ||
                     smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X;
      size_t expected_w = fixed3x ? 21 : 11;
      size_t expected_h = fixed3x ? 21 : 9;
      assert(mock.smoothing == (enum pocket_display_shader_smoothing)smoothing);
      assert(mock.sw == 7 && mock.sh == 7 && mock.dw == expected_w && mock.dh == expected_h);
      assert(mock.input_hash == colored_hash);
      mock.fail = true;
      actual = render(actual_shader, src, 7, 7, 7 * 4, 11, 9);
      assert(mock.calls == 2);
      assert_same_frame(actual, expected);
      mock.fail = false;
      mock.invalid = true;
      actual = render(actual_shader, src, 7, 7, 7 * 4, 11, 9);
      assert(mock.calls == 3);
      assert_same_frame(actual, expected);
    }
    pocket_display_shader_set_smoothing_callback(actual_shader, NULL, &mock);
    actual = render(actual_shader, src, 7, 7, 7 * 4, 11, 9);
    assert(mock.calls == (accelerated ? 3u : 0u));
    assert_same_frame(actual, expected);
    pocket_display_shader_destroy(mock.cpu);
    pocket_display_shader_destroy(actual_shader);
    pocket_display_shader_destroy(expected_shader);
  }
  puts("PASS callback GBA->smooth->UNLIT->filter order, xBR/Scale2x bypass, and exact CPU fallback");
}

static void test_extended_composition(void) {
  uint8_t src[49 * 4];
  uint32_t palette[5];
  make_smoothing_fixture(src, palette);
  struct pocket_display_shader *color = shader(POCKET_DISPLAY_SHADER_GBA_COLOR);
  struct pocket_display_shader *smooth = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                   POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X, false,
                                                   POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader *combined = shader_ex(POCKET_DISPLAY_SHADER_NONE, true,
                                                     POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X, false,
                                                     POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame colored = render(color, src, 7, 7, 7 * 4, 7, 7);
  struct pocket_display_shader_frame expected = render(smooth, colored.pixels, 7, 7, colored.stride, 14, 14);
  struct pocket_display_shader_frame actual = render(combined, src, 7, 7, 7 * 4, 14, 14);
  assert_same_frame(actual, expected);
  pocket_display_shader_destroy(combined);
  pocket_display_shader_destroy(smooth);
  pocket_display_shader_destroy(color);

  struct pocket_display_shader *legacy_color = shader_ex(POCKET_DISPLAY_SHADER_GBA_COLOR, true,
                                                         POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, false,
                                                         POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader *color_once = shader_ex(POCKET_DISPLAY_SHADER_NONE, true,
                                                       POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, false,
                                                       POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader_frame a = render(legacy_color, src, 7, 7, 7 * 4, 11, 9);
  struct pocket_display_shader_frame b = render(color_once, src, 7, 7, 7 * 4, 11, 9);
  assert_same_frame(a, b);
  pocket_display_shader_destroy(color_once);
  pocket_display_shader_destroy(legacy_color);

  struct pocket_display_shader *legacy_edge = shader_ex(POCKET_DISPLAY_SHADER_EDGE_SMOOTH, false,
                                                        POCKET_DISPLAY_SHADER_SMOOTHING_OFF, true,
                                                        POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  struct pocket_display_shader *explicit_edge = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                          POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X, true,
                                                          POCKET_DISPLAY_SHADER_GRID_MEDIUM);
  a = render(legacy_edge, src, 7, 7, 7 * 4, 11, 9);
  b = render(explicit_edge, src, 7, 7, 7 * 4, 11, 9);
  assert_same_frame(a, b);
  pocket_display_shader_destroy(explicit_edge);
  pocket_display_shader_destroy(legacy_edge);

  struct pocket_display_shader *full = shader_ex(POCKET_DISPLAY_SHADER_LCD_PAPER, true,
                                                 POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, true,
                                                 POCKET_DISPLAY_SHADER_GRID_STRONG);
  struct pocket_display_shader_frame full_frame = render(full, src, 7, 7, 7 * 4, 11, 9);
  assert(frame_hash(&full_frame) == UINT64_C(0xfa0e7e5ebd9c65dc));
  for (size_t y = 0; y < full_frame.height; y++)
    for (size_t x = 0; x < full_frame.width; x++)
      assert((at(&full_frame, x, y) & 0xff) == 173);
  pocket_display_shader_destroy(full);
  puts("PASS GBA->smoothing staged equality, single color, Scale2x alias, full composition golden");
}

static void test_new_smoothing_stride_and_composition(void) {
  uint8_t tight[49 * 4], padded[7 * 40], original[7 * 40];
  uint32_t palette[5];
  make_smoothing_fixture(tight, palette);
  memset(padded, 0xcd, sizeof padded);
  for (size_t y = 0; y < 7; y++)
    memcpy(padded + y * 40, tight + y * 28, 28);
  memcpy(original, padded, sizeof padded);
  const enum pocket_display_shader_smoothing modes[] = {POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR,
                                                        POCKET_DISPLAY_SHADER_SMOOTHING_CAS,
                                                        POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X};
  struct pocket_display_shader *color = shader(POCKET_DISPLAY_SHADER_GBA_COLOR);
  struct pocket_display_shader_frame colored = render(color, tight, 7, 7, 28, 7, 7);
  for (size_t i = 0; i < sizeof modes / sizeof *modes; i++) {
    struct pocket_display_shader *padded_shader = shader_ex(POCKET_DISPLAY_SHADER_NONE, false, modes[i], false,
                                                            POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader *tight_shader = shader_ex(POCKET_DISPLAY_SHADER_NONE, false, modes[i], false,
                                                           POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader_frame f = render(padded_shader, padded, 7, 7, 40, 17, 13);
    size_t bytes = f.height * f.stride;
    uint8_t *copy = malloc(bytes);
    assert(copy);
    memcpy(copy, f.pixels, bytes);
    struct pocket_display_shader_frame first = {copy, f.width, f.height, f.stride};
    f = render(padded_shader, padded, 7, 7, 40, 17, 13);
    assert_same_frame(f, first);
    f = render(tight_shader, tight, 7, 7, 28, 17, 13);
    assert_same_frame(f, first);
    assert(!memcmp(padded, original, sizeof padded));
    free(copy);
    pocket_display_shader_destroy(tight_shader);
    pocket_display_shader_destroy(padded_shader);

    struct pocket_display_shader *smooth = shader_ex(POCKET_DISPLAY_SHADER_NONE, false, modes[i], false,
                                                     POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader *combined = shader_ex(POCKET_DISPLAY_SHADER_NONE, true, modes[i], false,
                                                       POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader_frame expected = render(smooth, colored.pixels, 7, 7, colored.stride, 17, 13);
    struct pocket_display_shader_frame actual = render(combined, tight, 7, 7, 28, 17, 13);
    assert_same_frame(actual, expected);
    for (size_t y = 0; y < actual.height; y++)
      for (size_t x = 0; x < actual.width; x++)
        assert((at(&actual, x, y) & 0xff) == 173);
    pocket_display_shader_destroy(combined);
    pocket_display_shader_destroy(smooth);
  }
  pocket_display_shader_destroy(color);
  puts("PASS new smoothers: padded/tight stride equality, determinism, read-only input, and GBA composition");
}

static void test_extended_sizes_and_guards(void) {
  uint8_t src[32], original[32];
  memset(src, 0xcd, sizeof src);
  const uint32_t pixels[] = {rgba(10, 20, 30, 173), rgba(200, 30, 40, 173), rgba(20, 210, 50, 173),
                             rgba(30, 40, 220, 173), rgba(220, 210, 40, 173), rgba(50, 190, 200, 173)};
  for (size_t i = 0; i < 6; i++)
    put(src, 16, i % 3, i / 3, pixels[i]);
  memcpy(original, src, sizeof src);
  const size_t sizes[][2] = {{1, 1}, {6, 4}, {7, 5}, {11, 8}};
  for (unsigned smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
       smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X; smoothing++) {
    struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_NONE, false,
                                                (enum pocket_display_shader_smoothing)smoothing, false,
                                                POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    for (size_t size = 0; size < 4; size++) {
      struct pocket_display_shader_frame f = render(s, src, 3, 2, 16, sizes[size][0], sizes[size][1]);
      uint64_t first = frame_hash(&f);
      f = render(s, src, 3, 2, 16, sizes[size][0], sizes[size][1]);
      assert(frame_hash(&f) == first);
      assert(!memcmp(src, original, sizeof src));
      for (size_t y = 0; y < f.height; y++)
        for (size_t x = 0; x < f.width; x++)
          assert((at(&f, x, y) & 0xff) == 173);
    }
    pocket_display_shader_destroy(s);
  }

  const enum pocket_display_shader_mode filters[] = {
      POCKET_DISPLAY_SHADER_NONE, POCKET_DISPLAY_SHADER_LCD, POCKET_DISPLAY_SHADER_LCD_PAPER,
      POCKET_DISPLAY_SHADER_SCANLINES, POCKET_DISPLAY_SHADER_CRT};
  for (size_t filter = 0; filter < sizeof filters / sizeof *filters; filter++)
    for (unsigned smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
         smoothing <= POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X; smoothing++)
      for (unsigned unlit = 0; unlit <= 1; unlit++) {
        struct pocket_display_shader *s = shader_ex(filters[filter], false,
                                                    (enum pocket_display_shader_smoothing)smoothing, unlit != 0,
                                                    POCKET_DISPLAY_SHADER_GRID_MEDIUM);
        struct pocket_display_shader_frame f = render(s, src, 3, 2, 16, 11, 8);
        uint64_t first = frame_hash(&f);
        f = render(s, src, 3, 2, 16, 11, 8);
        assert(frame_hash(&f) == first && !memcmp(src, original, sizeof src));
        for (size_t y = 0; y < f.height; y++)
          for (size_t x = 0; x < f.width; x++)
            assert((at(&f, x, y) & 0xff) == 173);
        pocket_display_shader_destroy(s);
      }

  uint8_t tiny[4] = {1, 2, 3, 4};
  const enum pocket_display_shader_smoothing oversized[] = {POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X,
                                                            POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX,
                                                            POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X};
  for (size_t i = 0; i < sizeof oversized / sizeof *oversized; i++) {
    struct pocket_display_shader *s = shader_ex(POCKET_DISPLAY_SHADER_NONE, false, oversized[i], false,
                                                POCKET_DISPLAY_SHADER_GRID_MEDIUM);
    struct pocket_display_shader_frame f;
    assert(pocket_display_shader_process(s, tiny, POCKET_DISPLAY_SHADER_MAX_DIMENSION, 1,
                                         POCKET_DISPLAY_SHADER_MAX_DIMENSION * 4, 1, 1, &f) ==
           POCKET_DISPLAY_SHADER_INVALID_ARGUMENT);
    assert(!f.pixels && !f.width && !f.height && !f.stride);
    pocket_display_shader_destroy(s);
  }
  puts("PASS every smoother at 1x/integer/fractional sizes, 80 compositions, guards, and intermediate overflow");
}

static void benchmark(void) {
  const size_t sw = 240, sh = 160;
  uint8_t *src = malloc(sw * sh * 4);
  assert(src);
  for (size_t i = 0; i < sw * sh; i++) {
    src[i * 4] = (uint8_t)(i * 3);
    src[i * 4 + 1] = (uint8_t)(i * 5);
    src[i * 4 + 2] = (uint8_t)(i * 7);
    src[i * 4 + 3] = 255;
  }
  static const char *const names[] = {"none", "lcd", "scanlines", "crt", "gba-color", "edge-smooth"};
  const size_t sizes[][2] = {{480, 320}, {960, 640}, {1920, 1080}};
  for (size_t size = 0; size < 3; size++) {
    for (unsigned mode = 0; mode <= POCKET_DISPLAY_SHADER_EDGE_SMOOTH; mode++) {
      struct pocket_display_shader *s = shader((enum pocket_display_shader_mode)mode);
      unsigned iterations = size == 0 ? 20 : size == 1 ? 10 : 5;
      clock_t start = clock();
      struct pocket_display_shader_frame f = {0};
      for (unsigned i = 0; i < iterations; i++)
        f = render(s, src, sw, sh, sw * 4, sizes[size][0], sizes[size][1]);
      double ms = (double)(clock() - start) * 1000.0 / CLOCKS_PER_SEC / iterations;
      printf("BENCH %ux%u %-15s %.3f ms/frame (last pixel %02x%02x%02x%02x)\n", (unsigned)f.width,
             (unsigned)f.height, names[mode], ms, f.pixels[f.height * f.stride - 4], f.pixels[f.height * f.stride - 3],
             f.pixels[f.height * f.stride - 2], f.pixels[f.height * f.stride - 1]);
      pocket_display_shader_destroy(s);
    }
  }
  struct benchmark_case {
    const char *name;
    struct pocket_display_shader_config_ex config;
  };
  const struct benchmark_case cases[] = {
      {"scale2x", {POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X, false,
                   POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"xbr", {POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_XBR, false,
               POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"xbrz", {POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, false,
                POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"scalefx", {POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX, false,
                   POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"unlit", {POCKET_DISPLAY_SHADER_NONE, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, true,
                 POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"lcd-soft", {POCKET_DISPLAY_SHADER_LCD, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                    POCKET_DISPLAY_SHADER_GRID_SOFT}},
      {"lcd-strong", {POCKET_DISPLAY_SHADER_LCD, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                      POCKET_DISPLAY_SHADER_GRID_STRONG}},
      {"paper-soft", {POCKET_DISPLAY_SHADER_LCD_PAPER, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                      POCKET_DISPLAY_SHADER_GRID_SOFT}},
      {"paper-medium", {POCKET_DISPLAY_SHADER_LCD_PAPER, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                        POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
      {"paper-strong", {POCKET_DISPLAY_SHADER_LCD_PAPER, false, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
                        POCKET_DISPLAY_SHADER_GRID_STRONG}},
      {"full-parity", {POCKET_DISPLAY_SHADER_LCD_PAPER, true, POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ, true,
                       POCKET_DISPLAY_SHADER_GRID_MEDIUM}},
  };
  for (size_t size = 0; size < 3; size++)
    for (size_t item = 0; item < sizeof cases / sizeof *cases; item++) {
      struct pocket_display_shader *s = pocket_display_shader_create_ex(cases[item].config);
      assert(s);
      unsigned iterations = size == 0 ? 3 : 1;
      clock_t start = clock();
      struct pocket_display_shader_frame f = {0};
      for (unsigned i = 0; i < iterations; i++)
        f = render(s, src, sw, sh, sw * 4, sizes[size][0], sizes[size][1]);
      double ms = (double)(clock() - start) * 1000.0 / CLOCKS_PER_SEC / iterations;
      printf("BENCH %ux%u %-15s %.3f ms/frame (last pixel %02x%02x%02x%02x)\n", (unsigned)f.width,
             (unsigned)f.height, cases[item].name, ms, f.pixels[f.height * f.stride - 4],
             f.pixels[f.height * f.stride - 3], f.pixels[f.height * f.stride - 2],
             f.pixels[f.height * f.stride - 1]);
      pocket_display_shader_destroy(s);
    }
  free(src);
}

int main(int argc, char **argv) {
  assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--benchmark")));
  test_nearest_rgba_and_ownership();
  test_invalid_arguments();
  test_lcd_pixels();
  test_scanline_pixels();
  test_gba_color_pixels();
  test_edge_smooth_pixels();
  test_crt_pixels();
  test_determinism_and_input_ownership();
  test_grid_strengths();
  test_unlit_pixels();
  test_lcd_paper_pixels();
  test_new_smoothing_references();
  test_smoothing_goldens();
  test_smoothing_callback();
  test_extended_composition();
  test_new_smoothing_stride_and_composition();
  test_extended_sizes_and_guards();
  puts("PASS all 17 display-shader test groups");
  if (argc == 2)
    benchmark();
  return 0;
}

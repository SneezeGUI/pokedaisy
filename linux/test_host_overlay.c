/* Deterministic pixel and layout tests for procedural host overlays; no SDL, renderer or emulator required. */
#include "host_overlay.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rgba(unsigned r, unsigned g, unsigned b, unsigned a) {
  return (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | a;
}

static void put(uint8_t *pixels, size_t stride, size_t x, size_t y, uint32_t color) {
  uint8_t *p = pixels + y * stride + x * 4u;
  p[0] = (uint8_t)(color >> 24);
  p[1] = (uint8_t)(color >> 16);
  p[2] = (uint8_t)(color >> 8);
  p[3] = (uint8_t)color;
}

static uint32_t at(const uint8_t *pixels, size_t stride, size_t x, size_t y) {
  const uint8_t *p = pixels + y * stride + x * 4u;
  return rgba(p[0], p[1], p[2], p[3]);
}

static void initialize(uint8_t *pixels, size_t width, size_t height, size_t stride) {
  memset(pixels, 0xa5, stride * height);
  for (size_t y = 0; y < height; y++)
    for (size_t x = 0; x < width; x++)
      put(pixels, stride, x, y,
          rgba((unsigned)(x * 17u + y * 3u) & 255u, (unsigned)(x * 5u + y * 29u) & 255u,
               (unsigned)(x * 43u + y * 7u) & 255u, (unsigned)(x * 37u + y * 61u) & 255u));
}

static bool inside(size_t x, size_t y, struct pd_host_overlay_rect viewport) {
  return x >= viewport.x && x < viewport.x + viewport.width && y >= viewport.y &&
         y < viewport.y + viewport.height;
}

static void assert_viewport_unchanged(const uint8_t *before, const uint8_t *after, size_t stride,
                                      struct pd_host_overlay_rect viewport) {
  for (size_t y = viewport.y; y < viewport.y + viewport.height; y++)
    for (size_t x = viewport.x; x < viewport.x + viewport.width; x++)
      assert(at(before, stride, x, y) == at(after, stride, x, y));
}

static void assert_padding_unchanged(const uint8_t *before, const uint8_t *after, size_t width, size_t height,
                                     size_t stride) {
  for (size_t y = 0; y < height; y++)
    for (size_t x = width * 4u; x < stride; x++)
      assert(before[y * stride + x] == after[y * stride + x]);
}

static bool border_changed(const uint8_t *before, const uint8_t *after, size_t width, size_t height, size_t stride,
                           struct pd_host_overlay_rect viewport) {
  for (size_t y = 0; y < height; y++)
    for (size_t x = 0; x < width; x++)
      if (!inside(x, y, viewport) && at(before, stride, x, y) != at(after, stride, x, y))
        return true;
  return false;
}

static uint64_t frame_hash(const uint8_t *pixels, size_t width, size_t height, size_t stride) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t y = 0; y < height; y++)
    for (size_t x = 0; x < width * 4u; x++) {
      hash ^= pixels[y * stride + x];
      hash *= UINT64_C(1099511628211);
    }
  return hash;
}

static void expect_viewport(size_t source_width, size_t source_height, size_t destination_width,
                            size_t destination_height, size_t x, size_t y, size_t width, size_t height) {
  struct pd_host_overlay_rect rect;
  assert(pd_host_overlay_viewport(source_width, source_height, destination_width, destination_height, &rect));
  assert(rect.x == x && rect.y == y && rect.width == width && rect.height == height);
}

static void test_viewports(void) {
  expect_viewport(240, 160, 1920, 1080, 150, 0, 1620, 1080);
  expect_viewport(160, 144, 1920, 1080, 360, 0, 1200, 1080);
  expect_viewport(3, 2, 10, 10, 0, 1, 10, 7);
  expect_viewport(2, 3, 10, 10, 1, 0, 7, 10);
  expect_viewport(1, 1000, 10, 10, 4, 0, 1, 10);
  expect_viewport(1000, 1, 10, 10, 0, 4, 10, 1);
  expect_viewport(PD_HOST_OVERLAY_MAX_DIMENSION, PD_HOST_OVERLAY_MAX_DIMENSION, PD_HOST_OVERLAY_MAX_DIMENSION,
                  PD_HOST_OVERLAY_MAX_DIMENSION, 0, 0, PD_HOST_OVERLAY_MAX_DIMENSION, PD_HOST_OVERLAY_MAX_DIMENSION);

  struct pd_host_overlay_rect rect = {1, 2, 3, 4};
  assert(!pd_host_overlay_viewport(0, 160, 100, 100, &rect));
  assert(!rect.x && !rect.y && !rect.width && !rect.height);
  rect = (struct pd_host_overlay_rect){1, 2, 3, 4};
  assert(!pd_host_overlay_viewport(240, 160, 100, 0, &rect));
  assert(!rect.x && !rect.y && !rect.width && !rect.height);
  assert(!pd_host_overlay_viewport(PD_HOST_OVERLAY_MAX_DIMENSION + 1u, 1, 1, 1, &rect));
  assert(!pd_host_overlay_viewport(1, 1, PD_HOST_OVERLAY_MAX_DIMENSION + 1u, 1, &rect));
  assert(!pd_host_overlay_viewport(1, 1, 1, 1, NULL));
  puts("PASS centred aspect viewports, extreme ratios, rounding and dimension limits");
}

static void test_small_viewports(void) {
  for (size_t sw = 1; sw <= 12; sw++)
    for (size_t sh = 1; sh <= 12; sh++)
      for (size_t dw = 1; dw <= 16; dw++)
        for (size_t dh = 1; dh <= 16; dh++) {
          struct pd_host_overlay_rect rect;
          assert(pd_host_overlay_viewport(sw, sh, dw, dh, &rect));
          assert(rect.width && rect.height && rect.width <= dw && rect.height <= dh);
          assert(rect.x <= dw - rect.width && rect.y <= dh - rect.height);
          assert(rect.width == dw || rect.height == dh);
          assert(dw - rect.width - rect.x * 2u <= 1u);
          assert(dh - rect.height - rect.y * 2u <= 1u);
        }
  puts("PASS 36,864 tiny viewport layouts with bounded dimensions and centring");
}

static void test_modes_clipping_and_padding(void) {
  enum { WIDTH = 37, HEIGHT = 29, STRIDE = WIDTH * 4 + 9, SIZE = STRIDE * HEIGHT, GUARD = 16 };
  uint8_t storage[SIZE + GUARD * 2], original[SIZE];
  uint8_t *pixels = storage + GUARD;
  const struct pd_host_overlay_rect viewport = {5, 4, 23, 17};
  const struct pd_host_overlay_frame frame = {pixels, WIDTH, HEIGHT, STRIDE};
  memset(storage, 0x3c, sizeof storage);
  initialize(pixels, WIDTH, HEIGHT, STRIDE);
  memcpy(original, pixels, SIZE);

  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_OFF, &frame, viewport));
  assert(!memcmp(original, pixels, SIZE));
  for (enum pd_host_overlay_mode mode = PD_HOST_OVERLAY_DAISY; mode <= PD_HOST_OVERLAY_BEZEL;
       mode = (enum pd_host_overlay_mode)(mode + 1)) {
    assert(pd_host_overlay_composite(mode, &frame, viewport));
    assert(border_changed(original, pixels, WIDTH, HEIGHT, STRIDE, viewport));
    assert_viewport_unchanged(original, pixels, STRIDE, viewport);
    assert_padding_unchanged(original, pixels, WIDTH, HEIGHT, STRIDE);
    for (size_t i = 0; i < GUARD; i++) {
      assert(storage[i] == 0x3c);
      assert(storage[GUARD + SIZE + i] == 0x3c);
    }
    memcpy(pixels, original, SIZE);
  }

  const struct pd_host_overlay_rect full = {0, 0, WIDTH, HEIGHT};
  for (enum pd_host_overlay_mode mode = PD_HOST_OVERLAY_DAISY; mode <= PD_HOST_OVERLAY_BEZEL;
       mode = (enum pd_host_overlay_mode)(mode + 1)) {
    assert(pd_host_overlay_composite(mode, &frame, full));
    assert(!memcmp(original, pixels, SIZE));
  }
  puts("PASS OFF, both built-ins, exact viewport clipping, padding and allocation guards");
}

static void test_small_compositing(void) {
  enum { MAX_SIDE = 6, STRIDE = MAX_SIDE * 4 + 3, SIZE = STRIDE * MAX_SIDE };
  uint8_t original[SIZE], pixels[SIZE];
  for (size_t width = 1; width <= MAX_SIDE; width++)
    for (size_t height = 1; height <= MAX_SIDE; height++) {
      memset(original, 0x3c, sizeof original);
      initialize(original, width, height, STRIDE);
      const struct pd_host_overlay_frame frame = {pixels, width, height, STRIDE};
      for (size_t x = 0; x < width; x++)
        for (size_t y = 0; y < height; y++)
          for (size_t viewport_width = 1; viewport_width <= width - x; viewport_width++)
            for (size_t viewport_height = 1; viewport_height <= height - y; viewport_height++) {
              const struct pd_host_overlay_rect viewport = {x, y, viewport_width, viewport_height};
              for (enum pd_host_overlay_mode mode = PD_HOST_OVERLAY_DAISY; mode <= PD_HOST_OVERLAY_BEZEL;
                   mode = (enum pd_host_overlay_mode)(mode + 1)) {
                memcpy(pixels, original, SIZE);
                assert(pd_host_overlay_composite(mode, &frame, viewport));
                assert_viewport_unchanged(original, pixels, STRIDE, viewport);
                assert_padding_unchanged(original, pixels, width, height, STRIDE);
                for (size_t i = height * STRIDE; i < SIZE; i++)
                  assert(pixels[i] == original[i]);
              }
            }
    }
  puts("PASS all 3,136 small frame/viewport combinations per built-in without stray writes");
}

static uint32_t reference_source_over(uint32_t source, uint32_t destination) {
  unsigned sr = source >> 24, sg = (source >> 16) & 255u, sb = (source >> 8) & 255u, sa = source & 255u;
  unsigned dr = destination >> 24, dg = (destination >> 16) & 255u, db = (destination >> 8) & 255u;
  unsigned da = destination & 255u;
  if (!sa)
    return destination;
  if (sa == 255)
    return source;
  unsigned output_alpha = sa * 255u + da * (255u - sa);
  unsigned r = (sr * sa * 255u + dr * da * (255u - sa) + output_alpha / 2u) / output_alpha;
  unsigned g = (sg * sa * 255u + dg * da * (255u - sa) + output_alpha / 2u) / output_alpha;
  unsigned b = (sb * sa * 255u + db * da * (255u - sa) + output_alpha / 2u) / output_alpha;
  return rgba(r, g, b, (output_alpha + 127u) / 255u);
}

static void test_alpha_compositing(void) {
  enum { WIDTH = 32, HEIGHT = 32, STRIDE = WIDTH * 4 };
  uint8_t pixels[STRIDE * HEIGHT];
  const struct pd_host_overlay_frame frame = {pixels, WIDTH, HEIGHT, STRIDE};
  const struct pd_host_overlay_rect viewport = {8, 8, 16, 16};
  initialize(pixels, WIDTH, HEIGHT, STRIDE);
  const uint32_t translucent = rgba(100, 150, 200, 128);
  const uint32_t transparent = rgba(211, 112, 45, 0);
  const uint32_t matte = rgba(18, 24, 34, 224);
  put(pixels, STRIDE, 0, 15, translucent);
  put(pixels, STRIDE, 1, 15, transparent);
  put(pixels, STRIDE, 7, 16, translucent);
  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  assert(at(pixels, STRIDE, 0, 15) == reference_source_over(matte, translucent));
  assert(at(pixels, STRIDE, 0, 15) == rgba(23, 32, 45, 240));
  assert(at(pixels, STRIDE, 1, 15) == reference_source_over(matte, transparent));
  assert(at(pixels, STRIDE, 7, 16) == rgba(202, 164, 94, 255));
  puts("PASS straight-alpha source-over RGB and alpha, transparent destinations and opaque accents");
}

static void test_invalid_arguments(void) {
  uint8_t pixels[16], original[16];
  initialize(pixels, 2, 2, 8);
  memcpy(original, pixels, sizeof pixels);
  struct pd_host_overlay_frame frame = {pixels, 2, 2, 8};
  struct pd_host_overlay_rect viewport = {0, 0, 1, 1};
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_OFF, NULL, viewport));
  assert(!pd_host_overlay_composite((enum pd_host_overlay_mode)-1, &frame, viewport));
  assert(!pd_host_overlay_composite((enum pd_host_overlay_mode)99, &frame, viewport));
  frame.pixels = NULL;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_OFF, &frame, viewport));
  frame.pixels = pixels;
  frame.width = 0;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  frame.width = PD_HOST_OVERLAY_MAX_DIMENSION + 1u;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  frame.width = 2;
  frame.height = 0;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  frame.height = 2;
  frame.stride = 7;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  frame.stride = SIZE_MAX;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  frame.stride = 8;
  viewport.width = 0;
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_OFF, &frame, viewport));
  viewport = (struct pd_host_overlay_rect){2, 0, 1, 1};
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  viewport = (struct pd_host_overlay_rect){SIZE_MAX, 0, SIZE_MAX, 1};
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  viewport = (struct pd_host_overlay_rect){0, 1, 1, 2};
  assert(!pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  assert(!memcmp(original, pixels, sizeof pixels));
  puts("PASS invalid modes, nulls, zero/oversized dimensions, bad strides and rectangle overflow");
}

static void test_maximum_one_pixel_borders(void) {
  size_t bytes = PD_HOST_OVERLAY_MAX_DIMENSION * 4u;
  uint8_t *pixels = malloc(bytes);
  assert(pixels);
  memset(pixels, 0x6b, bytes);
  struct pd_host_overlay_frame frame = {pixels, PD_HOST_OVERLAY_MAX_DIMENSION, 1, bytes};
  struct pd_host_overlay_rect viewport = {0, 0, PD_HOST_OVERLAY_MAX_DIMENSION - 1u, 1};
  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  frame = (struct pd_host_overlay_frame){pixels, 1, PD_HOST_OVERLAY_MAX_DIMENSION, 4};
  viewport = (struct pd_host_overlay_rect){0, 0, 1, PD_HOST_OVERLAY_MAX_DIMENSION - 1u};
  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_BEZEL, &frame, viewport));
  assert(pd_host_overlay_composite(PD_HOST_OVERLAY_DAISY, &frame, viewport));
  free(pixels);
  puts("PASS maximum-width and maximum-height frames with one-pixel borders");
}

static void test_golden_frames(void) {
  enum { WIDTH = 64, HEIGHT = 48, STRIDE = WIDTH * 4 + 11, SIZE = STRIDE * HEIGHT };
  uint8_t original[SIZE], first[SIZE], second[SIZE];
  const struct pd_host_overlay_rect viewport = {16, 12, 32, 24};
  static const uint64_t expected[] = {UINT64_C(6281999257209163541), UINT64_C(10850838082263921760)};
  initialize(original, WIDTH, HEIGHT, STRIDE);
  for (enum pd_host_overlay_mode mode = PD_HOST_OVERLAY_DAISY; mode <= PD_HOST_OVERLAY_BEZEL;
       mode = (enum pd_host_overlay_mode)(mode + 1)) {
    memcpy(first, original, SIZE);
    memcpy(second, original, SIZE);
    const struct pd_host_overlay_frame a = {first, WIDTH, HEIGHT, STRIDE};
    const struct pd_host_overlay_frame b = {second, WIDTH, HEIGHT, STRIDE};
    assert(pd_host_overlay_composite(mode, &a, viewport));
    assert(pd_host_overlay_composite(mode, &b, viewport));
    assert(!memcmp(first, second, SIZE));
    size_t index = mode == PD_HOST_OVERLAY_DAISY ? 0 : 1;
    assert(frame_hash(first, WIDTH, HEIGHT, STRIDE) == expected[index]);
  }
  puts("PASS deterministic DAISY and BEZEL golden-frame hashes");
}

int main(void) {
  test_viewports();
  test_small_viewports();
  test_modes_clipping_and_padding();
  test_small_compositing();
  test_alpha_compositing();
  test_invalid_arguments();
  test_maximum_one_pixel_borders();
  test_golden_frames();
  puts("All host overlay tests passed");
  return 0;
}

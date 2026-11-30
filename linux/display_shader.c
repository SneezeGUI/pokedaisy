/* GPL-3.0. Portable, output-space display effects over packed RGBA pixels.
 * GBA colour follows mGBA's gba-color.shader defaults (Pokefan531 and hunterk, MPL-2.0).
 * LCD and scanline cell masks follow mGBA's shaders by Dominus Iniquitatis (MIT).
 * LCD PAPER and UNLIT follow PokeDaisy's ScreenShaders.kt. xBR (Hyllian), xBRZ
 * (Hyllian / Zenju), and ScaleFX (Sp00kyFox) are CPU ports of the bundled MIT shaders.
 * Sharp-bilinear is Themaister's public-domain shader, CAS is AMD's MIT FidelityFX CAS,
 * and HQ3X is Maxim Stepin / Cameron Zemek's LGPL-2.1-or-later algorithm. See NOTICE. */
#include "display_shader.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GAMMA_STEPS 4096u
#define BEAM_COLOR_STEPS 65u
#define BEAM_DISTANCE_STEPS 256u

struct crt_axis {
  size_t first, second;
  uint16_t fraction;
};

struct pocket_display_shader {
  struct pocket_display_shader_config_ex config;
  pocket_display_shader_smoothing_callback smoothing_callback;
  void *smoothing_context;
  uint8_t *pixels;
  size_t pixel_capacity;
  uint8_t *color;
  size_t color_capacity;
  uint8_t *work[3];
  size_t work_capacity[3];
  float *fx_metric;
  size_t fx_metric_capacity;
  float *fx_strength;
  size_t fx_strength_capacity;
  uint8_t *fx_junction;
  size_t fx_junction_capacity;
  uint8_t *fx_tags;
  size_t fx_tags_capacity;
  size_t *map;
  size_t map_capacity;
  uint8_t *phase;
  size_t phase_capacity;
  struct crt_axis *crt_axis;
  size_t crt_capacity;
  float gba_in[256];
  float gba_out[GAMMA_STEPS + 1];
  uint16_t crt_in[256];
  uint8_t crt_out[GAMMA_STEPS + 1];
  uint16_t beam[BEAM_COLOR_STEPS][BEAM_DISTANCE_STEPS];
};

static uint32_t load_rgba(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void store_rgba(uint8_t *p, uint32_t c) {
  p[0] = (uint8_t)(c >> 24);
  p[1] = (uint8_t)(c >> 16);
  p[2] = (uint8_t)(c >> 8);
  p[3] = (uint8_t)c;
}

static void *grow(void *old, size_t *capacity, size_t bytes) {
  if (*capacity >= bytes)
    return old;
  void *p = realloc(old, bytes);
  if (p)
    *capacity = bytes;
  return p;
}

static bool frame_layout(size_t w, size_t h, size_t *stride, size_t *bytes) {
  if (!w || !h || w > POCKET_DISPLAY_SHADER_MAX_DIMENSION || h > POCKET_DISPLAY_SHADER_MAX_DIMENSION ||
      w > SIZE_MAX / 4)
    return false;
  *stride = w * 4;
  if (h > SIZE_MAX / *stride)
    return false;
  *bytes = h * *stride;
  return true;
}

static size_t map_pixel(size_t pos, size_t src_size, size_t dst_size) {
  return (size_t)((((uint64_t)pos * 2 + 1) * src_size) / ((uint64_t)dst_size * 2));
}

static uint8_t map_phase(size_t pos, size_t src_size, size_t dst_size, unsigned parts) {
  uint64_t subpixel = (((uint64_t)pos * 2 + 1) * src_size * parts) / ((uint64_t)dst_size * 2);
  return (uint8_t)(subpixel % parts);
}

static uint32_t dim(uint32_t p, unsigned numerator, unsigned denominator) {
  uint32_t a = p & 0xffu;
  uint32_t r = ((p >> 24) * numerator + denominator / 2) / denominator;
  uint32_t g = (((p >> 16) & 0xffu) * numerator + denominator / 2) / denominator;
  uint32_t b = (((p >> 8) & 0xffu) * numerator + denominator / 2) / denominator;
  return r << 24 | g << 16 | b << 8 | a;
}

static bool needs_color(const struct pocket_display_shader *s) {
  return s->config.gba_colors || s->config.mode == POCKET_DISPLAY_SHADER_GBA_COLOR;
}

static uint32_t grid_dim(const struct pocket_display_shader *s, uint32_t p) {
  if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_SOFT)
    return dim(p, 4, 5);
  if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_STRONG)
    return dim(p, 1, 2);
  return dim(p, 13, 20);
}

struct pocket_display_shader *
pocket_display_shader_create_ex(struct pocket_display_shader_config_ex config) {
  if ((unsigned)config.mode > POCKET_DISPLAY_SHADER_LCD_PAPER ||
      (unsigned)config.smoothing > POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X ||
      (unsigned)config.grid_strength > POCKET_DISPLAY_SHADER_GRID_STRONG)
    return NULL;
  struct pocket_display_shader *s = calloc(1, sizeof *s);
  if (!s)
    return NULL;
  s->config = config;
  if (needs_color(s)) {
    for (unsigned i = 0; i < 256; i++)
      s->gba_in[i] = (float)pow(i / 255.0, 2.7);
    for (unsigned i = 0; i <= GAMMA_STEPS; i++)
      s->gba_out[i] = (float)pow(i / (double)GAMMA_STEPS, 0.4625);
  }
  if (config.mode == POCKET_DISPLAY_SHADER_CRT) {
    for (unsigned i = 0; i < 256; i++)
      s->crt_in[i] = (uint16_t)lrint(pow(i / 255.0, 2.2) * 65535.0);
    for (unsigned i = 0; i <= GAMMA_STEPS; i++)
      s->crt_out[i] = (uint8_t)lrint(pow(i / (double)GAMMA_STEPS, 1.0 / 2.2) * 255.0);
    for (unsigned c = 0; c < BEAM_COLOR_STEPS; c++) {
      double intensity = c / (double)(BEAM_COLOR_STEPS - 1);
      double width = 0.22 + 0.10 * intensity;
      for (unsigned d = 0; d < BEAM_DISTANCE_STEPS; d++) {
        double distance = d / (double)(BEAM_DISTANCE_STEPS - 1);
        s->beam[c][d] = (uint16_t)lrint(exp(-distance * distance / (2.0 * width * width)) * 65535.0);
      }
    }
  }
  return s;
}

struct pocket_display_shader *pocket_display_shader_create(struct pocket_display_shader_config config) {
  const struct pocket_display_shader_config_ex extended = {
      config.mode, config.gba_colors, POCKET_DISPLAY_SHADER_SMOOTHING_OFF, false,
      POCKET_DISPLAY_SHADER_GRID_MEDIUM};
  return pocket_display_shader_create_ex(extended);
}

void pocket_display_shader_set_smoothing_callback(struct pocket_display_shader *s,
                                                  pocket_display_shader_smoothing_callback callback, void *context) {
  if (!s)
    return;
  s->smoothing_callback = callback;
  s->smoothing_context = callback ? context : NULL;
}

void pocket_display_shader_destroy(struct pocket_display_shader *s) {
  if (!s)
    return;
  free(s->fx_tags);
  free(s->fx_junction);
  free(s->fx_strength);
  free(s->fx_metric);
  for (unsigned i = 0; i < 3; i++)
    free(s->work[i]);
  free(s->crt_axis);
  free(s->phase);
  free(s->map);
  free(s->color);
  free(s->pixels);
  free(s);
}

static float clamp01(float c) {
  return c < 0 ? 0 : c > 1 ? 1 : c;
}

static uint8_t encode_gamma(const float *table, float c) {
  c = clamp01(c);
  unsigned i = (unsigned)(c * GAMMA_STEPS + 0.5f);
  return (uint8_t)(table[i] * 255.0f + 0.5f);
}

static void colorize(struct pocket_display_shader *s, const uint8_t *src, size_t src_stride, size_t w, size_t h) {
  size_t dst_stride = w * 4;
  for (size_t y = 0; y < h; y++) {
    const uint8_t *in = src + y * src_stride;
    uint8_t *out = s->color + y * dst_stride;
    for (size_t x = 0; x < w; x++, in += 4, out += 4) {
      float r = s->gba_in[in[0]] * 0.99f;
      float g = s->gba_in[in[1]] * 0.99f;
      float b = s->gba_in[in[2]] * 0.99f;
      out[0] = encode_gamma(s->gba_out, 0.84f * r + 0.18f * g);
      out[1] = encode_gamma(s->gba_out, 0.09f * r + 0.67f * g + 0.26f * b);
      out[2] = encode_gamma(s->gba_out, 0.15f * r + 0.10f * g + 0.73f * b);
      out[3] = in[3];
    }
  }
}

static uint32_t fetch(const uint8_t *src, size_t stride, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y) {
  x = x < 0 ? 0 : x >= (ptrdiff_t)w ? (ptrdiff_t)w - 1 : x;
  y = y < 0 ? 0 : y >= (ptrdiff_t)h ? (ptrdiff_t)h - 1 : y;
  return load_rgba(src + (size_t)y * stride + (size_t)x * 4);
}

static float smooth_fraction(float f) {
  float t = clamp01((f - 0.2f) / 0.6f);
  return t * t * (3.0f - 2.0f * t);
}

static size_t crt_index(ptrdiff_t p, size_t size) {
  return p < 0 ? 0 : p >= (ptrdiff_t)size ? size - 1 : (size_t)p;
}

static void prepare_crt_axis(struct pocket_display_shader *s, size_t sw, size_t sh, size_t dw, size_t dh) {
  for (size_t x = 0; x < dw; x++) {
    float px = ((x + 0.5f) * sw / dw) - 0.5f;
    ptrdiff_t base = (ptrdiff_t)floorf(px);
    s->crt_axis[x] = (struct crt_axis){crt_index(base, sw), crt_index(base + 1, sw),
                                       (uint16_t)lrintf(smooth_fraction(px - base) * 1024.0f)};
  }
  for (size_t y = 0; y < dh; y++) {
    float py = ((y + 0.5f) * sh / dh) - 0.5f;
    ptrdiff_t base = (ptrdiff_t)floorf(py);
    s->crt_axis[dw + y] = (struct crt_axis){crt_index(base, sh), crt_index(base + 1, sh),
                                            (uint16_t)lrintf((py - base) * 255.0f)};
  }
}

static uint8_t encode_crt(const struct pocket_display_shader *s, uint32_t linear) {
  if (linear >= 65535)
    return 255;
  return s->crt_out[(linear + 8) >> 4];
}

static void render_crt(const struct pocket_display_shader *s, const uint8_t *src, size_t src_stride, size_t dw,
                       size_t dh) {
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    const struct crt_axis vertical = s->crt_axis[dw + y];
    unsigned distance0 = vertical.fraction, distance1 = 255 - distance0;
    const uint8_t *row0 = src + vertical.first * src_stride;
    const uint8_t *row1 = src + vertical.second * src_stride;
    uint8_t *out = s->pixels + y * dst_stride;
    for (size_t x = 0; x < dw; x++, out += 4) {
      const struct crt_axis horizontal = s->crt_axis[x];
      uint32_t p00 = load_rgba(row0 + horizontal.first * 4);
      uint32_t p10 = load_rgba(row0 + horizontal.second * 4);
      uint32_t p01 = load_rgba(row1 + horizontal.first * 4);
      uint32_t p11 = load_rgba(row1 + horizontal.second * 4);
      uint8_t rgb[3];
      for (unsigned channel = 0; channel < 3; channel++) {
        unsigned shift = 24 - channel * 8;
        int32_t a = s->crt_in[(p00 >> shift) & 0xffu];
        int32_t b = s->crt_in[(p10 >> shift) & 0xffu];
        int32_t c = s->crt_in[(p01 >> shift) & 0xffu];
        int32_t d = s->crt_in[(p11 >> shift) & 0xffu];
        uint32_t row0 = (uint32_t)(a + (b - a) * horizontal.fraction / 1024);
        uint32_t row1 = (uint32_t)(c + (d - c) * horizontal.fraction / 1024);
        uint32_t linear = ((row0 >> 2) * s->beam[row0 >> 10][distance0] +
                           (row1 >> 2) * s->beam[row1 >> 10][distance1] + 8192) >> 14;
        linear = x % 3 == channel ? (linear * 3 + 1) / 2 : linear * 9 / 10;
        rgb[channel] = encode_crt(s, linear);
      }
      size_t alpha_x = s->map[x], alpha_y = s->map[dw + y];
      out[0] = rgb[0];
      out[1] = rgb[1];
      out[2] = rgb[2];
      out[3] = src[alpha_y * src_stride + alpha_x * 4 + 3];
    }
  }
}

static void render_frame(struct pocket_display_shader *s, const uint8_t *src, size_t src_stride, size_t sw, size_t sh,
                         size_t dw, size_t dh) {
  if (s->config.mode == POCKET_DISPLAY_SHADER_CRT) {
    render_crt(s, src, src_stride, dw, dh);
    return;
  }
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    uint8_t *out = s->pixels + y * dst_stride;
    for (size_t x = 0; x < dw; x++, out += 4) {
      uint32_t p;
      if (s->config.mode == POCKET_DISPLAY_SHADER_EDGE_SMOOTH) {
        size_t ex = s->map[x], ey = s->map[dw + y];
        size_t sx = ex / 2, sy = ey / 2;
        uint32_t e = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy);
        uint32_t b = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy - 1);
        uint32_t d = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx - 1, (ptrdiff_t)sy);
        uint32_t f = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx + 1, (ptrdiff_t)sy);
        uint32_t h = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy + 1);
        if (!(ey & 1))
          p = !(ex & 1) ? (d == b && b != f && d != h ? d : e) : (b == f && b != d && f != h ? f : e);
        else
          p = !(ex & 1) ? (d == h && d != b && h != f ? d : e) : (h == f && d != h && b != f ? f : e);
      } else {
        size_t sx = s->map[x], sy = s->map[dw + y];
        p = load_rgba(src + sy * src_stride + sx * 4);
        if (s->config.mode == POCKET_DISPLAY_SHADER_LCD && (!(s->phase[x] & 3) || !(s->phase[dw + y] & 3)))
          p = grid_dim(s, p);
        else if (s->config.mode == POCKET_DISPLAY_SHADER_SCANLINES && !(s->phase[dw + y] & 1))
          p = dim(p, 1, 2);
      }
      store_rgba(out, p);
    }
  }
}

static bool uses_extended_path(const struct pocket_display_shader *s) {
  return s->config.smoothing != POCKET_DISPLAY_SHADER_SMOOTHING_OFF || s->config.unlit_screen ||
         s->config.mode == POCKET_DISPLAY_SHADER_LCD_PAPER;
}

static bool scaled_size(size_t w, size_t h, unsigned scale, size_t *out_w, size_t *out_h) {
  if (w > SIZE_MAX / scale || h > SIZE_MAX / scale)
    return false;
  *out_w = w * scale;
  *out_h = h * scale;
  size_t stride, bytes;
  return frame_layout(*out_w, *out_h, &stride, &bytes);
}

static bool whole_size(size_t sw, size_t sh, size_t dw, size_t dh, size_t *out_w, size_t *out_h) {
  size_t kx = dw / sw, ky = dh / sh;
  if (!kx)
    kx = 1;
  if (!ky)
    ky = 1;
  if (sw > SIZE_MAX / kx || sh > SIZE_MAX / ky)
    return false;
  *out_w = sw * kx;
  *out_h = sh * ky;
  size_t stride, bytes;
  return frame_layout(*out_w, *out_h, &stride, &bytes);
}

static uint8_t *reserve_work(struct pocket_display_shader *s, unsigned index, size_t w, size_t h) {
  size_t stride, bytes;
  if (!frame_layout(w, h, &stride, &bytes))
    return NULL;
  uint8_t *work = grow(s->work[index], &s->work_capacity[index], bytes);
  if (work)
    s->work[index] = work;
  return work;
}

static uint8_t rgba_channel(uint32_t p, unsigned channel) {
  return (uint8_t)(p >> (24 - channel * 8));
}

struct zrgb {
  float r, g, b;
};

static uint8_t sample_alpha(const uint8_t *src, size_t stride, size_t w, size_t h, float u, float v) {
  ptrdiff_t nx = (ptrdiff_t)floorf(u * w), ny = (ptrdiff_t)floorf(v * h);
  return fetch(src, stride, w, h, nx, ny) & 0xffu;
}

static struct zrgb sample_linear_rgb(const uint8_t *src, size_t stride, size_t w, size_t h, float u,
                                     float v) {
  float px = u * w - 0.5f, py = v * h - 0.5f;
  float bx = floorf(px), by = floorf(py);
  ptrdiff_t x0 = (ptrdiff_t)bx, y0 = (ptrdiff_t)by;
  float fx = px - bx, fy = py - by;
  uint32_t p00 = fetch(src, stride, w, h, x0, y0);
  uint32_t p10 = fetch(src, stride, w, h, x0 + 1, y0);
  uint32_t p01 = fetch(src, stride, w, h, x0, y0 + 1);
  uint32_t p11 = fetch(src, stride, w, h, x0 + 1, y0 + 1);
  float rgb[3];
  for (unsigned c = 0; c < 3; c++) {
    float a = rgba_channel(p00, c) / 255.0f, b = rgba_channel(p10, c) / 255.0f;
    float d = rgba_channel(p01, c) / 255.0f, e = rgba_channel(p11, c) / 255.0f;
    float row0 = a + (b - a) * fx, row1 = d + (e - d) * fx;
    rgb[c] = row0 + (row1 - row0) * fy;
  }
  return (struct zrgb){rgb[0], rgb[1], rgb[2]};
}

static uint32_t sample_linear(const uint8_t *src, size_t stride, size_t w, size_t h, float u, float v) {
  struct zrgb c = sample_linear_rgb(src, stride, w, h, u, v);
  uint8_t alpha = sample_alpha(src, stride, w, h, u, v);
  uint8_t rgb[3] = {(uint8_t)lrintf(clamp01(c.r) * 255.0f), (uint8_t)lrintf(clamp01(c.g) * 255.0f),
                    (uint8_t)lrintf(clamp01(c.b) * 255.0f)};
  return (uint32_t)rgb[0] << 24 | (uint32_t)rgb[1] << 16 | (uint32_t)rgb[2] << 8 | alpha;
}

static struct zrgb sample_game_rgb(const uint8_t *src, size_t stride, size_t w, size_t h, float u, float v,
                                   bool picture) {
  if (picture)
    return sample_linear_rgb(src, stride, w, h, u, v);
  ptrdiff_t x = (ptrdiff_t)floorf(u * w + 0.005f);
  ptrdiff_t y = (ptrdiff_t)floorf(v * h + 0.005f);
  uint32_t p = fetch(src, stride, w, h, x, y);
  return (struct zrgb){rgba_channel(p, 0) / 255.0f, rgba_channel(p, 1) / 255.0f,
                       rgba_channel(p, 2) / 255.0f};
}

static void resample_picture(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                             size_t sw, size_t sh) {
  size_t dst_stride = dw * 4;
  if (dw == sw && dh == sh) {
    for (size_t y = 0; y < dh; y++)
      memcpy(dst + y * dst_stride, src + y * src_stride, dst_stride);
    return;
  }
  for (size_t y = 0; y < dh; y++) {
    float v = (y + 0.5f) / dh;
    for (size_t x = 0; x < dw; x++)
      store_rgba(dst + y * dst_stride + x * 4, sample_linear(src, src_stride, sw, sh, (x + 0.5f) / dw, v));
  }
}

/* Themaister's sharp-bilinear.cg, public domain. libretro/common-shaders commit
 * 9c0d839a19651dffc9898da7673574a20fb39415, interpolation/shaders/sharp-bilinear.cg. */
static uint32_t sample_sharp_rgba(const uint8_t *src, size_t stride, size_t w, size_t h, float u, float v) {
  float px = u * w - 0.5f, py = v * h - 0.5f;
  float bx = floorf(px), by = floorf(py);
  ptrdiff_t x0 = (ptrdiff_t)bx, y0 = (ptrdiff_t)by;
  float fx = px - bx, fy = py - by;
  uint32_t p00 = fetch(src, stride, w, h, x0, y0);
  uint32_t p10 = fetch(src, stride, w, h, x0 + 1, y0);
  uint32_t p01 = fetch(src, stride, w, h, x0, y0 + 1);
  uint32_t p11 = fetch(src, stride, w, h, x0 + 1, y0 + 1);
  uint8_t channels[4];
  for (unsigned c = 0; c < 4; c++) {
    float a = rgba_channel(p00, c) / 255.0f, b = rgba_channel(p10, c) / 255.0f;
    float d = rgba_channel(p01, c) / 255.0f, e = rgba_channel(p11, c) / 255.0f;
    float row0 = a + (b - a) * fx, row1 = d + (e - d) * fx;
    channels[c] = (uint8_t)lrintf(clamp01(row0 + (row1 - row0) * fy) * 255.0f);
  }
  return (uint32_t)channels[0] << 24 | (uint32_t)channels[1] << 16 | (uint32_t)channels[2] << 8 | channels[3];
}

static void render_sharp_bilinear(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                                  size_t sw, size_t sh) {
  size_t dst_stride = dw * 4;
  float scale_x = (float)(dw / sw ? dw / sw : 1), scale_y = (float)(dh / sh ? dh / sh : 1);
  float range_x = 0.5f - 0.5f / scale_x, range_y = 0.5f - 0.5f / scale_y;
  for (size_t y = 0; y < dh; y++) {
    float texel_y = (y + 0.5f) / dh * sh;
    float base_y = floorf(texel_y), s_y = texel_y - base_y;
    float center_y = s_y - 0.5f;
    float clamped_y = fmaxf(-range_y, fminf(range_y, center_y));
    float fy = (center_y - clamped_y) * scale_y + 0.5f;
    for (size_t x = 0; x < dw; x++) {
      float texel_x = (x + 0.5f) / dw * sw;
      float base_x = floorf(texel_x), s_x = texel_x - base_x;
      float center_x = s_x - 0.5f;
      float clamped_x = fmaxf(-range_x, fminf(range_x, center_x));
      float fx = (center_x - clamped_x) * scale_x + 0.5f;
      uint32_t p = sample_sharp_rgba(src, src_stride, sw, sh, (base_x + fx) / sw, (base_y + fy) / sh);
      store_rgba(dst + y * dst_stride + x * 4, p);
    }
  }
}

/* AMD FidelityFX CAS 1.20190610, Copyright (c) 2017-2019 Advanced Micro Devices, Inc., MIT.
 * GPUOpen-Effects/FidelityFX-CAS commit 9fabcc9a2c45f958aff55ddfda337e74ef894b7f,
 * ffx-cas/ffx_cas.h: CasSetup(sharpness=0) and the default no-scaling CasFilter path.
 * Bilinear scaling happens first; CasInput/CasOutput use AMD's gamma-2.0 UNORM conversion. */
static struct zrgb zfetch(const uint8_t *src, size_t stride, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y);
static void zstore(uint8_t *out, struct zrgb c, uint32_t alpha);

static struct zrgb cas_fetch(const uint8_t *src, size_t stride, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y) {
  struct zrgb c = zfetch(src, stride, w, h, x, y);
  c.r *= c.r;
  c.g *= c.g;
  c.b *= c.b;
  return c;
}

static bool render_cas(struct pocket_display_shader *s, uint8_t *dst, size_t dw, size_t dh, const uint8_t *src,
                       size_t src_stride, size_t sw, size_t sh) {
  uint8_t *scaled = reserve_work(s, 1, dw, dh);
  if (!scaled)
    return false;
  resample_picture(scaled, dw, dh, src, src_stride, sw, sh);
  size_t stride = dw * 4;
  for (size_t y = 0; y < dh; y++)
    for (size_t x = 0; x < dw; x++) {
      ptrdiff_t px = (ptrdiff_t)x, py = (ptrdiff_t)y;
      struct zrgb b = cas_fetch(scaled, stride, dw, dh, px, py - 1);
      struct zrgb d = cas_fetch(scaled, stride, dw, dh, px - 1, py);
      struct zrgb e = cas_fetch(scaled, stride, dw, dh, px, py);
      struct zrgb f = cas_fetch(scaled, stride, dw, dh, px + 1, py);
      struct zrgb h = cas_fetch(scaled, stride, dw, dh, px, py + 1);
      float mn = fminf(fminf(fminf(d.g, e.g), f.g), fminf(b.g, h.g));
      float mx = fmaxf(fmaxf(fmaxf(d.g, e.g), f.g), fmaxf(b.g, h.g));
      float weight = mx > 0 ? -sqrtf(clamp01(fminf(mn, 1.0f - mx) / mx)) / 8.0f : 0.0f;
      float rcp_weight = 1.0f / (1.0f + 4.0f * weight);
      struct zrgb result = {
          sqrtf(clamp01((b.r * weight + d.r * weight + f.r * weight + h.r * weight + e.r) * rcp_weight)),
          sqrtf(clamp01((b.g * weight + d.g * weight + f.g * weight + h.g * weight + e.g) * rcp_weight)),
          sqrtf(clamp01((b.b * weight + d.b * weight + f.b * weight + h.b * weight + e.b) * rcp_weight))};
      uint32_t alpha = fetch(scaled, stride, dw, dh, px, py) & 0xffu;
      zstore(dst + y * stride + x * 4, result, alpha);
    }
  return true;
}

static void render_scale2x(uint8_t *dst, const uint8_t *src, size_t src_stride, size_t sw, size_t sh) {
  size_t dw = sw * 2, dh = sh * 2, dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    size_t sy = y / 2;
    for (size_t x = 0; x < dw; x++) {
      size_t sx = x / 2;
      uint32_t e = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy);
      uint32_t b = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy - 1);
      uint32_t d = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx - 1, (ptrdiff_t)sy);
      uint32_t f = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx + 1, (ptrdiff_t)sy);
      uint32_t h = fetch(src, src_stride, sw, sh, (ptrdiff_t)sx, (ptrdiff_t)sy + 1);
      uint32_t p;
      if (!(y & 1))
        p = !(x & 1) ? (d == b && b != f && d != h ? d : e) : (b == f && b != d && f != h ? f : e);
      else
        p = !(x & 1) ? (d == h && d != b && h != f ? d : e) : (h == f && d != h && b != f ? f : e);
      store_rgba(dst + y * dst_stride + x * 4, p);
    }
  }
}

static struct zrgb zfetch(const uint8_t *src, size_t stride, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y) {
  uint32_t p = fetch(src, stride, w, h, x, y);
  return (struct zrgb){rgba_channel(p, 0) / 255.0f, rgba_channel(p, 1) / 255.0f,
                       rgba_channel(p, 2) / 255.0f};
}

static bool zsame(struct zrgb a, struct zrgb b) {
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

static float zdist(struct zrgb a, struct zrgb b) {
  const float wr = 0.2627f, wg = 0.6780f, wb = 0.0593f;
  float dr = a.r - b.r, dg = a.g - b.g, db = a.b - b.b;
  float y = dr * wr + dg * wg + db * wb;
  float cb = (0.5f / (1.0f - wb)) * (db - y);
  float cr = (0.5f / (1.0f - wr)) * (dr - y);
  return sqrtf(y * y + cb * cb + cr * cr);
}

static bool zequal(struct zrgb a, struct zrgb b) {
  return zdist(a, b) < 30.0f / 255.0f;
}

static struct zrgb zmix(struct zrgb a, struct zrgb b, float t) {
  return (struct zrgb){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

static float smoothstep(float edge0, float edge1, float x) {
  float t = clamp01((x - edge0) / (edge1 - edge0));
  return t * t * (3.0f - 2.0f * t);
}

static float zleft_ratio(float px, float py, float ox, float oy, float dx, float dy, float sx, float sy) {
  float p0x = px - ox, p0y = py - oy;
  float projection = (p0x * dx + p0y * dy) / (dx * dx + dy * dy);
  float vx = p0x - dx * projection, vy = p0y - dy * projection;
  float side = p0x * -dy + p0y * dx;
  side = side < 0 ? -1.0f : side > 0 ? 1.0f : 0.0f;
  float distance = side * sqrtf(vx * sx * vx * sx + vy * sy * vy * sy);
  return smoothstep(-sqrtf(2.0f) / 2.0f, sqrtf(2.0f) / 2.0f, distance);
}

static void zstore(uint8_t *out, struct zrgb c, uint32_t alpha) {
  out[0] = (uint8_t)lrintf(clamp01(c.r) * 255.0f);
  out[1] = (uint8_t)lrintf(clamp01(c.g) * 255.0f);
  out[2] = (uint8_t)lrintf(clamp01(c.b) * 255.0f);
  out[3] = (uint8_t)alpha;
}

static void render_xbrz(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                        size_t sw, size_t sh) {
  const float sqrt2 = sqrtf(2.0f);
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float qy = (y + 0.5f) / dh * 1.0001f * sh;
    float fy = floorf(qy), py = qy - fy - 0.5f;
    ptrdiff_t ey = (ptrdiff_t)fy;
    for (size_t x = 0; x < dw; x++) {
      float qx = (x + 0.5f) / dw * 1.0001f * sw;
      float fx = floorf(qx), px = qx - fx - 0.5f;
      ptrdiff_t ex = (ptrdiff_t)fx;
#define ZP(ox, oy) zfetch(src, src_stride, sw, sh, ex + (ox), ey + (oy))
      struct zrgb a = ZP(-1, -1), b = ZP(0, -1), c = ZP(1, -1);
      struct zrgb d = ZP(-1, 0), e = ZP(0, 0), f = ZP(1, 0);
      struct zrgb g = ZP(-1, 1), h = ZP(0, 1), i = ZP(1, 1);
      enum { BLEND_NONE, BLEND_NORMAL, BLEND_DOMINANT } blend[4] = {BLEND_NONE, BLEND_NONE, BLEND_NONE,
                                                                    BLEND_NONE};
      if (!((zsame(e, f) && zsame(h, i)) || (zsame(e, h) && zsame(f, i)))) {
        float dist_hf = zdist(g, e) + zdist(e, c) + zdist(ZP(0, 2), i) + zdist(i, ZP(2, 0)) +
                        4.0f * zdist(h, f);
        float dist_ei = zdist(d, h) + zdist(h, ZP(1, 2)) + zdist(b, f) + zdist(f, ZP(2, 1)) +
                        4.0f * zdist(e, i);
        bool dominant = 3.6f * dist_hf < dist_ei;
        blend[2] = dist_hf < dist_ei && !zsame(e, f) && !zsame(e, h)
                       ? (dominant ? BLEND_DOMINANT : BLEND_NORMAL)
                       : BLEND_NONE;
      }
      if (!((zsame(d, e) && zsame(g, h)) || (zsame(d, g) && zsame(e, h)))) {
        float dist_ge = zdist(ZP(-2, 1), d) + zdist(d, b) + zdist(ZP(-1, 2), h) + zdist(h, f) +
                        4.0f * zdist(g, e);
        float dist_dh = zdist(ZP(-2, 0), g) + zdist(g, ZP(0, 2)) + zdist(a, e) + zdist(e, i) +
                        4.0f * zdist(d, h);
        bool dominant = 3.6f * dist_dh < dist_ge;
        blend[3] = dist_ge > dist_dh && !zsame(e, d) && !zsame(e, h)
                       ? (dominant ? BLEND_DOMINANT : BLEND_NORMAL)
                       : BLEND_NONE;
      }
      if (!((zsame(b, c) && zsame(e, f)) || (zsame(b, e) && zsame(c, f)))) {
        float dist_ec = zdist(d, b) + zdist(b, ZP(1, -2)) + zdist(h, f) + zdist(f, ZP(2, -1)) +
                        4.0f * zdist(e, c);
        float dist_bf = zdist(a, e) + zdist(e, i) + zdist(ZP(0, -2), c) + zdist(c, ZP(2, 0)) +
                        4.0f * zdist(b, f);
        bool dominant = 3.6f * dist_bf < dist_ec;
        blend[1] = dist_ec > dist_bf && !zsame(e, b) && !zsame(e, f)
                       ? (dominant ? BLEND_DOMINANT : BLEND_NORMAL)
                       : BLEND_NONE;
      }
      if (!((zsame(a, b) && zsame(d, e)) || (zsame(a, d) && zsame(b, e)))) {
        float dist_db = zdist(ZP(-2, 0), a) + zdist(a, ZP(0, -2)) + zdist(g, e) + zdist(e, c) +
                        4.0f * zdist(d, b);
        float dist_ae = zdist(ZP(-2, -1), d) + zdist(d, h) + zdist(ZP(-1, -2), b) + zdist(b, f) +
                        4.0f * zdist(a, e);
        bool dominant = 3.6f * dist_db < dist_ae;
        blend[0] = dist_db < dist_ae && !zsame(e, d) && !zsame(e, b)
                       ? (dominant ? BLEND_DOMINANT : BLEND_NORMAL)
                       : BLEND_NONE;
      }
      struct zrgb res = e;
      float sx = dw / (float)sw, sy = dh / (float)sh;
      if (blend[2] != BLEND_NONE) {
        float dist_fg = zdist(f, g), dist_hc = zdist(h, c);
        bool line = blend[2] == BLEND_DOMINANT ||
                    !((blend[1] != BLEND_NONE && !zequal(e, g)) ||
                      (blend[3] != BLEND_NONE && !zequal(e, c)) ||
                      (zequal(g, h) && zequal(h, i) && zequal(i, f) && zequal(f, c) && !zequal(e, i)));
        float ox = 0.0f, oy = 1.0f / sqrt2, dx = 1.0f, dy = -1.0f;
        if (line) {
          bool shallow = 2.2f * dist_fg <= dist_hc && !zsame(e, g) && !zsame(d, g);
          bool steep = 2.2f * dist_hc <= dist_fg && !zsame(e, c) && !zsame(b, c);
          oy = shallow ? 0.25f : 0.5f;
          dx += shallow ? 1.0f : 0.0f;
          dy -= steep ? 1.0f : 0.0f;
        }
        struct zrgb pixel = zmix(h, f, zdist(e, h) >= zdist(e, f));
        res = zmix(res, pixel, zleft_ratio(px, py, ox, oy, dx, dy, sx, sy));
      }
      if (blend[3] != BLEND_NONE) {
        float dist_ha = zdist(h, a), dist_di = zdist(d, i);
        bool line = blend[3] == BLEND_DOMINANT ||
                    !((blend[2] != BLEND_NONE && !zequal(e, a)) ||
                      (blend[0] != BLEND_NONE && !zequal(e, i)) ||
                      (zequal(a, d) && zequal(d, g) && zequal(g, h) && zequal(h, i) && !zequal(e, g)));
        float ox = -1.0f / sqrt2, oy = 0.0f, dx = 1.0f, dy = 1.0f;
        if (line) {
          bool shallow = 2.2f * dist_ha <= dist_di && !zsame(e, a) && !zsame(b, a);
          bool steep = 2.2f * dist_di <= dist_ha && !zsame(e, i) && !zsame(f, i);
          ox = shallow ? -0.25f : -0.5f;
          dy += shallow ? 1.0f : 0.0f;
          dx += steep ? 1.0f : 0.0f;
        }
        struct zrgb pixel = zmix(h, d, zdist(e, h) >= zdist(e, d));
        res = zmix(res, pixel, zleft_ratio(px, py, ox, oy, dx, dy, sx, sy));
      }
      if (blend[1] != BLEND_NONE) {
        float dist_bi = zdist(b, i), dist_fa = zdist(f, a);
        bool line = blend[1] == BLEND_DOMINANT ||
                    !((blend[0] != BLEND_NONE && !zequal(e, i)) ||
                      (blend[2] != BLEND_NONE && !zequal(e, a)) ||
                      (zequal(i, f) && zequal(f, c) && zequal(c, b) && zequal(b, a) && !zequal(e, c)));
        float ox = 1.0f / sqrt2, oy = 0.0f, dx = -1.0f, dy = -1.0f;
        if (line) {
          bool shallow = 2.2f * dist_bi <= dist_fa && !zsame(e, i) && !zsame(h, i);
          bool steep = 2.2f * dist_fa <= dist_bi && !zsame(e, a) && !zsame(d, a);
          ox = shallow ? 0.25f : 0.5f;
          dy -= shallow ? 1.0f : 0.0f;
          dx -= steep ? 1.0f : 0.0f;
        }
        struct zrgb pixel = zmix(f, b, zdist(e, f) >= zdist(e, b));
        res = zmix(res, pixel, zleft_ratio(px, py, ox, oy, dx, dy, sx, sy));
      }
      if (blend[0] != BLEND_NONE) {
        float dist_dc = zdist(d, c), dist_bg = zdist(b, g);
        bool line = blend[0] == BLEND_DOMINANT ||
                    !((blend[3] != BLEND_NONE && !zequal(e, c)) ||
                      (blend[1] != BLEND_NONE && !zequal(e, g)) ||
                      (zequal(c, b) && zequal(b, a) && zequal(a, d) && zequal(d, g) && !zequal(e, a)));
        float ox = 0.0f, oy = -1.0f / sqrt2, dx = -1.0f, dy = 1.0f;
        if (line) {
          bool shallow = 2.2f * dist_dc <= dist_bg && !zsame(e, c) && !zsame(f, c);
          bool steep = 2.2f * dist_bg <= dist_dc && !zsame(e, g) && !zsame(h, g);
          oy = shallow ? -0.25f : -0.5f;
          dx -= shallow ? 1.0f : 0.0f;
          dy += steep ? 1.0f : 0.0f;
        }
        struct zrgb pixel = zmix(d, b, zdist(e, d) >= zdist(e, b));
        res = zmix(res, pixel, zleft_ratio(px, py, ox, oy, dx, dy, sx, sy));
      }
      uint32_t alpha = fetch(src, src_stride, sw, sh, ex, ey) & 0xffu;
      zstore(dst + y * dst_stride + x * 4, res, alpha);
#undef ZP
    }
  }
}

struct vec4 {
  float v[4];
};

static struct vec4 v4(float x, float y, float z, float w) {
  return (struct vec4){{x, y, z, w}};
}

static struct vec4 v4splat(float x) {
  return v4(x, x, x, x);
}

static struct vec4 v4diff(struct vec4 a, struct vec4 b) {
  struct vec4 r;
  for (unsigned i = 0; i < 4; i++)
    r.v[i] = a.v[i] != b.v[i];
  return r;
}

static struct vec4 v4mul(struct vec4 a, struct vec4 b) {
  struct vec4 r;
  for (unsigned i = 0; i < 4; i++)
    r.v[i] = a.v[i] * b.v[i];
  return r;
}

static float xluma(struct zrgb c) {
  return c.r * 14.352f + c.g * 28.176f + c.b * 5.472f;
}

static float xcdf(struct zrgb a, struct zrgb b) {
  return fabsf(a.r - b.r) + fabsf(a.g - b.g) + fabsf(a.b - b.b);
}

static void render_xbr(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                       size_t sw, size_t sh) {
  static const float ao[4] = {1, -1, -1, 1}, bo[4] = {1, 1, -1, -1};
  static const float co[4] = {1.5f, 0.5f, -0.5f, 0.5f};
  static const float ax[4] = {1, -1, -1, 1}, bx[4] = {0.5f, 2, -0.5f, -2};
  static const float cx[4] = {1, 1, -0.5f, 0};
  static const float ay[4] = {1, -1, -1, 1}, by[4] = {2, 0.5f, -2, -0.5f};
  static const float cy[4] = {2, 0, -1, 0.5f};
  static const float delta[4] = {1.0f / 3, 1.0f / 3, 1.0f / 3, 1.0f / 3};
  static const float delta_l[4] = {1.0f / 6, 1.0f / 3, 1.0f / 6, 1.0f / 3};
  static const float delta_u[4] = {1.0f / 3, 1.0f / 6, 1.0f / 3, 1.0f / 6};
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float qy = (y + 0.5f) / dh * sh;
    float base_y = floorf(qy), fpy = qy - base_y;
    ptrdiff_t ey = (ptrdiff_t)base_y;
    for (size_t x = 0; x < dw; x++) {
      float qx = (x + 0.5f) / dw * sw * 1.00000001f;
      float base_x = floorf(qx), fpx = qx - base_x;
      ptrdiff_t ex = (ptrdiff_t)base_x;
#define XP(ox, oy) zfetch(src, src_stride, sw, sh, ex + (ox), ey + (oy))
      struct zrgb a1 = XP(-1, -2), b1 = XP(0, -2), c1 = XP(1, -2);
      struct zrgb a = XP(-1, -1), b = XP(0, -1), c = XP(1, -1);
      struct zrgb d = XP(-1, 0), e = XP(0, 0), f = XP(1, 0);
      struct zrgb g = XP(-1, 1), h = XP(0, 1), i = XP(1, 1);
      struct zrgb g5 = XP(-1, 2), h5c = XP(0, 2), i5c = XP(1, 2);
      struct zrgb a0 = XP(-2, -1), d0 = XP(-2, 0), g0 = XP(-2, 1);
      struct zrgb c4 = XP(2, -1), f4c = XP(2, 0), i4c = XP(2, 1);
      struct vec4 bv = v4(xluma(b), xluma(d), xluma(h), xluma(f));
      struct vec4 cv = v4(xluma(c), xluma(a), xluma(g), xluma(i));
      struct vec4 ev = v4splat(xluma(e));
      struct vec4 dv = v4(bv.v[1], bv.v[2], bv.v[3], bv.v[0]);
      struct vec4 fv = v4(bv.v[3], bv.v[0], bv.v[1], bv.v[2]);
      struct vec4 gv = v4(cv.v[2], cv.v[3], cv.v[0], cv.v[1]);
      struct vec4 hv = v4(bv.v[2], bv.v[3], bv.v[0], bv.v[1]);
      struct vec4 iv = v4(cv.v[3], cv.v[0], cv.v[1], cv.v[2]);
      struct vec4 i4 = v4(xluma(i4c), xluma(c1), xluma(a0), xluma(g5));
      struct vec4 i5 = v4(xluma(i5c), xluma(c4), xluma(a1), xluma(g0));
      struct vec4 h5 = v4(xluma(h5c), xluma(f4c), xluma(b1), xluma(d0));
      struct vec4 f4 = v4(h5.v[1], h5.v[2], h5.v[3], h5.v[0]);
      struct vec4 fxv, fx_l, fx_u;
      for (unsigned lane = 0; lane < 4; lane++) {
        fxv.v[lane] = ao[lane] * fpy + bo[lane] * fpx;
        fx_l.v[lane] = ax[lane] * fpy + bx[lane] * fpx;
        fx_u.v[lane] = ay[lane] * fpy + by[lane] * fpx;
      }
      struct vec4 irlv0 = v4mul(v4diff(ev, fv), v4diff(ev, hv));
      struct vec4 irlv1;
      for (unsigned lane = 0; lane < 4; lane++) {
        float ef = ev.v[lane] != fv.v[lane], eh = ev.v[lane] != hv.v[lane];
        float term = (fabsf(fv.v[lane] - bv.v[lane]) > 15.0f) *
                         (fabsf(fv.v[lane] - cv.v[lane]) > 15.0f) +
                     (fabsf(hv.v[lane] - dv.v[lane]) > 15.0f) *
                         (fabsf(hv.v[lane] - gv.v[lane]) > 15.0f) +
                     (fabsf(ev.v[lane] - iv.v[lane]) <= 15.0f) *
                         ((fabsf(fv.v[lane] - f4.v[lane]) > 15.0f) *
                              (fabsf(fv.v[lane] - i4.v[lane]) > 15.0f) +
                          (fabsf(hv.v[lane] - h5.v[lane]) > 15.0f) *
                              (fabsf(hv.v[lane] - i5.v[lane]) > 15.0f)) +
                     (fabsf(ev.v[lane] - gv.v[lane]) <= 15.0f) +
                     (fabsf(ev.v[lane] - cv.v[lane]) <= 15.0f);
        irlv1.v[lane] = ef * eh * term;
      }
      struct vec4 irlv2l = v4mul(v4diff(ev, gv), v4diff(dv, gv));
      struct vec4 irlv2u = v4mul(v4diff(ev, cv), v4diff(bv, cv));
      struct vec4 fx45i, fx45, fx30, fx60;
      for (unsigned lane = 0; lane < 4; lane++) {
        fx45i.v[lane] = clamp01((fxv.v[lane] + delta[lane] - co[lane] - 0.25f) / (2.0f * delta[lane]));
        fx45.v[lane] = clamp01((fxv.v[lane] + delta[lane] - co[lane]) / (2.0f * delta[lane]));
        fx30.v[lane] = clamp01((fx_l.v[lane] + delta_l[lane] - cx[lane]) / (2.0f * delta_l[lane]));
        fx60.v[lane] = clamp01((fx_u.v[lane] + delta_u[lane] - cy[lane]) / (2.0f * delta_u[lane]));
      }
      struct vec4 wd1, wd2, edri, edr, edr_l, edr_u, pxv, maximos;
      for (unsigned lane = 0; lane < 4; lane++) {
        wd1.v[lane] = fabsf(ev.v[lane] - cv.v[lane]) + fabsf(ev.v[lane] - gv.v[lane]) +
                      fabsf(iv.v[lane] - h5.v[lane]) + fabsf(iv.v[lane] - f4.v[lane]) +
                      4.0f * fabsf(hv.v[lane] - fv.v[lane]);
        wd2.v[lane] = fabsf(hv.v[lane] - dv.v[lane]) + fabsf(hv.v[lane] - i5.v[lane]) +
                      fabsf(fv.v[lane] - i4.v[lane]) + fabsf(fv.v[lane] - bv.v[lane]) +
                      4.0f * fabsf(ev.v[lane] - iv.v[lane]);
        edri.v[lane] = (wd2.v[lane] >= wd1.v[lane]) * irlv0.v[lane];
        edr.v[lane] = (wd2.v[lane] >= wd1.v[lane] + 0.1f) * (irlv1.v[lane] >= 0.5f);
        edr_l.v[lane] = (fabsf(hv.v[lane] - cv.v[lane]) >= 2.0f * fabsf(fv.v[lane] - gv.v[lane])) *
                        irlv2l.v[lane] * edr.v[lane];
        edr_u.v[lane] = (fabsf(fv.v[lane] - gv.v[lane]) >= 2.0f * fabsf(hv.v[lane] - cv.v[lane])) *
                        irlv2u.v[lane] * edr.v[lane];
        fx45.v[lane] *= edr.v[lane];
        fx30.v[lane] *= edr_l.v[lane];
        fx60.v[lane] *= edr_u.v[lane];
        fx45i.v[lane] *= edri.v[lane];
        pxv.v[lane] = fabsf(ev.v[lane] - hv.v[lane]) >= fabsf(ev.v[lane] - fv.v[lane]);
        float m0 = fx30.v[lane] > fx60.v[lane] ? fx30.v[lane] : fx60.v[lane];
        float m1 = fx45.v[lane] > fx45i.v[lane] ? fx45.v[lane] : fx45i.v[lane];
        maximos.v[lane] = m0 > m1 ? m0 : m1;
      }
      struct zrgb res1 = e, res2 = e;
      res1 = zmix(res1, zmix(h, f, pxv.v[0]), maximos.v[0]);
      res1 = zmix(res1, zmix(b, d, pxv.v[2]), maximos.v[2]);
      res2 = zmix(res2, zmix(f, b, pxv.v[1]), maximos.v[1]);
      res2 = zmix(res2, zmix(d, h, pxv.v[3]), maximos.v[3]);
      struct zrgb res = zmix(res1, res2, xcdf(e, res2) >= xcdf(e, res1));
      uint32_t alpha = fetch(src, src_stride, sw, sh, ex, ey) & 0xffu;
      zstore(dst + y * dst_stride + x * 4, res, alpha);
#undef XP
    }
  }
}

static float half_round(float value) {
  if (value == 0)
    return value;
  float magnitude = fabsf(value), step;
  if (magnitude < 0x1p-14f) {
    step = 0x1p-24f;
  } else {
    int exponent;
    (void)frexpf(magnitude, &exponent);
    step = ldexpf(1.0f, exponent - 11);
  }
  return copysignf(nearbyintf(magnitude / step) * step, value);
}

static struct vec4 fx_fetch(const float *data, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y) {
  x = x < 0 ? 0 : x >= (ptrdiff_t)w ? (ptrdiff_t)w - 1 : x;
  y = y < 0 ? 0 : y >= (ptrdiff_t)h ? (ptrdiff_t)h - 1 : y;
  const float *p = data + ((size_t)y * w + (size_t)x) * 4;
  return v4(p[0], p[1], p[2], p[3]);
}

static void fx_store(float *data, size_t w, size_t x, size_t y, struct vec4 value, bool half) {
  float *p = data + (y * w + x) * 4;
  for (unsigned i = 0; i < 4; i++)
    p[i] = half ? half_round(value.v[i]) : value.v[i];
}

static float fx_dist(struct zrgb a, struct zrgb b) {
  float r = 0.5f * (a.r + b.r);
  float dr = a.r - b.r, dg = a.g - b.g, db = a.b - b.b;
  return sqrtf((2.0f + r) * dr * dr + 4.0f * dg * dg + (3.0f - r) * db * db) / 3.0f;
}

static void scalefx_metrics(float *metrics, const uint8_t *src, size_t stride, size_t w, size_t h) {
  for (size_t y = 0; y < h; y++)
    for (size_t x = 0; x < w; x++) {
      struct zrgb a = zfetch(src, stride, w, h, (ptrdiff_t)x - 1, (ptrdiff_t)y - 1);
      struct zrgb b = zfetch(src, stride, w, h, (ptrdiff_t)x, (ptrdiff_t)y - 1);
      struct zrgb c = zfetch(src, stride, w, h, (ptrdiff_t)x + 1, (ptrdiff_t)y - 1);
      struct zrgb e = zfetch(src, stride, w, h, (ptrdiff_t)x, (ptrdiff_t)y);
      struct zrgb f = zfetch(src, stride, w, h, (ptrdiff_t)x + 1, (ptrdiff_t)y);
      fx_store(metrics, w, x, y, v4(fx_dist(e, a), fx_dist(e, b), fx_dist(e, c), fx_dist(e, f)), true);
    }
}

static float fx_strength(float d, float ax, float ay, float bx, float by) {
  float diff = ax - ay;
  float weight1 = fmaxf(0.5f - d, 0.0f) / 0.5f;
  float direction = fminf(ax, bx) + ax > fminf(ay, by) + ay ? diff : -diff;
  float weight2 = clamp01(1.0f - d + direction);
  return weight1 * weight2 * ax * ay;
}

static void scalefx_strengths(float *strengths, const float *metrics, size_t w, size_t h) {
  for (size_t y = 0; y < h; y++)
    for (size_t x = 0; x < w; x++) {
      ptrdiff_t px = (ptrdiff_t)x, py = (ptrdiff_t)y;
      struct vec4 a = fx_fetch(metrics, w, h, px - 1, py - 1);
      struct vec4 b = fx_fetch(metrics, w, h, px, py - 1);
      struct vec4 d = fx_fetch(metrics, w, h, px - 1, py);
      struct vec4 e = fx_fetch(metrics, w, h, px, py);
      struct vec4 f = fx_fetch(metrics, w, h, px + 1, py);
      struct vec4 g = fx_fetch(metrics, w, h, px - 1, py + 1);
      struct vec4 hh = fx_fetch(metrics, w, h, px, py + 1);
      struct vec4 i = fx_fetch(metrics, w, h, px + 1, py + 1);
      struct vec4 r = v4(fx_strength(d.v[2], d.v[3], e.v[1], a.v[3], d.v[1]),
                         fx_strength(f.v[0], e.v[3], e.v[1], b.v[3], f.v[1]),
                         fx_strength(hh.v[2], e.v[3], hh.v[1], hh.v[3], i.v[1]),
                         fx_strength(hh.v[0], d.v[3], hh.v[1], g.v[3], g.v[1]));
      fx_store(strengths, w, x, y, r, true);
    }
}

static bool fx_clear(float crnx, float crny, float ax, float ay, float bx, float by) {
  return crnx >= fmaxf(fminf(ax, ay), fminf(bx, by)) &&
         crny >= fmaxf(fminf(ax, by), fminf(bx, ay));
}

static struct vec4 fx_majority(struct vec4 dominance) {
  struct vec4 result;
  for (unsigned lane = 0; lane < 4; lane++) {
    float *d = dominance.v;
    bool first = d[(lane + 1) & 3] <= 0 && d[(lane + 3) & 3] <= 0;
    bool second = d[lane] + d[(lane + 2) & 3] > d[(lane + 1) & 3] + d[(lane + 3) & 3];
    result.v[lane] = fminf((d[lane] > 0) * (first + second), 1.0f);
  }
  return result;
}

static struct vec4 fx_inject(struct vec4 junction, struct vec4 strength) {
  struct vec4 result;
  for (unsigned lane = 0; lane < 4; lane++) {
    unsigned next = (lane + 1) & 3, opposite = (lane + 2) & 3, previous = (lane + 3) & 3;
    float value = junction.v[opposite] +
                  (1.0f - junction.v[next]) * (1.0f - junction.v[previous]) *
                      (strength.v[opposite] > 0) *
                      (junction.v[lane] +
                       (strength.v[lane] + strength.v[opposite] >
                        strength.v[next] + strength.v[previous]));
    result.v[lane] = fminf(value, 1.0f);
  }
  return result;
}

static void scalefx_junctions(uint8_t *output, const float *strengths, const float *metrics, size_t w,
                              size_t h) {
  for (size_t y = 0; y < h; y++)
    for (size_t x = 0; x < w; x++) {
      ptrdiff_t px = (ptrdiff_t)x, py = (ptrdiff_t)y;
      struct vec4 a = fx_fetch(metrics, w, h, px - 1, py - 1);
      struct vec4 b = fx_fetch(metrics, w, h, px, py - 1);
      struct vec4 d = fx_fetch(metrics, w, h, px - 1, py);
      struct vec4 e = fx_fetch(metrics, w, h, px, py);
      struct vec4 f = fx_fetch(metrics, w, h, px + 1, py);
      struct vec4 g = fx_fetch(metrics, w, h, px - 1, py + 1);
      struct vec4 hh = fx_fetch(metrics, w, h, px, py + 1);
      struct vec4 i = fx_fetch(metrics, w, h, px + 1, py + 1);
      struct vec4 as = fx_fetch(strengths, w, h, px - 1, py - 1);
      struct vec4 bs = fx_fetch(strengths, w, h, px, py - 1);
      struct vec4 cs = fx_fetch(strengths, w, h, px + 1, py - 1);
      struct vec4 ds = fx_fetch(strengths, w, h, px - 1, py);
      struct vec4 es = fx_fetch(strengths, w, h, px, py);
      struct vec4 fs = fx_fetch(strengths, w, h, px + 1, py);
      struct vec4 gs = fx_fetch(strengths, w, h, px - 1, py + 1);
      struct vec4 hs = fx_fetch(strengths, w, h, px, py + 1);
      struct vec4 is = fx_fetch(strengths, w, h, px + 1, py + 1);
      struct vec4 jsx = v4(as.v[2], bs.v[3], es.v[0], ds.v[1]);
      struct vec4 jsy = v4(bs.v[2], cs.v[3], fs.v[0], es.v[1]);
      struct vec4 jsz = v4(es.v[2], fs.v[3], is.v[0], hs.v[1]);
      struct vec4 jsw = v4(ds.v[2], es.v[3], hs.v[0], gs.v[1]);
      struct vec4 jdx = v4(2 * as.v[2] - as.v[1] - as.v[3], 2 * bs.v[3] - bs.v[2] - bs.v[0],
                           2 * es.v[0] - es.v[3] - es.v[1], 2 * ds.v[1] - ds.v[0] - ds.v[2]);
      struct vec4 jdy = v4(2 * bs.v[2] - bs.v[1] - bs.v[3], 2 * cs.v[3] - cs.v[2] - cs.v[0],
                           2 * fs.v[0] - fs.v[3] - fs.v[1], 2 * es.v[1] - es.v[0] - es.v[2]);
      struct vec4 jdz = v4(2 * es.v[2] - es.v[1] - es.v[3], 2 * fs.v[3] - fs.v[2] - fs.v[0],
                           2 * is.v[0] - is.v[3] - is.v[1], 2 * hs.v[1] - hs.v[0] - hs.v[2]);
      struct vec4 jdw = v4(2 * ds.v[2] - ds.v[1] - ds.v[3], 2 * es.v[3] - es.v[2] - es.v[0],
                           2 * hs.v[0] - hs.v[3] - hs.v[1], 2 * gs.v[1] - gs.v[0] - gs.v[2]);
      struct vec4 jx = fx_majority(jdx), jy = fx_majority(jdy), jz = fx_majority(jdz),
                  jw = fx_majority(jdw);
      struct vec4 rx = fx_inject(jx, jsx), ry = fx_inject(jy, jsy), rz = fx_inject(jz, jsz),
                  rw = fx_inject(jw, jsw);
      struct vec4 r = v4(rx.v[0], ry.v[1], rz.v[2], rw.v[3]);
      float original[4] = {r.v[0], r.v[1], r.v[2], r.v[3]};
      float base[4] = {jx.v[2], jy.v[3], jz.v[0], jw.v[1]};
      bool clr[4] = {fx_clear(d.v[2], e.v[0], d.v[3], e.v[1], a.v[3], d.v[1]),
                     fx_clear(f.v[0], e.v[2], e.v[3], e.v[1], b.v[3], f.v[1]),
                     fx_clear(hh.v[2], i.v[0], e.v[3], hh.v[1], hh.v[3], i.v[1]),
                     fx_clear(hh.v[0], g.v[2], d.v[3], hh.v[1], g.v[3], g.v[1])};
      float hv[4] = {fminf(d.v[3], a.v[3]), fminf(e.v[3], b.v[3]), fminf(e.v[3], hh.v[3]),
                     fminf(d.v[3], g.v[3])};
      float vv[4] = {fminf(e.v[1], d.v[1]), fminf(e.v[1], f.v[1]), fminf(hh.v[1], i.v[1]),
                     fminf(hh.v[1], g.v[1])};
      float ha[4] = {d.v[3], e.v[3], e.v[3], d.v[3]}, va[4] = {e.v[1], e.v[1], hh.v[1], hh.v[1]};
      uint8_t *out = output + (y * w + x) * 4;
      for (unsigned lane = 0; lane < 4; lane++) {
        r.v[lane] = fminf(original[lane] *
                              (base[lane] + 1.0f - original[(lane + 3) & 3] * original[(lane + 1) & 3]),
                          1.0f);
        bool horizontal = hv[lane] < vv[lane] && clr[lane];
        bool vertical = vv[lane] < hv[lane] && clr[lane];
        bool orientation = vv[lane] + va[lane] < hv[lane] + ha[lane];
        unsigned packed = (unsigned)r.v[lane] + 2 * horizontal + 4 * vertical + 8 * orientation;
        out[lane] = (uint8_t)(packed * 17);
      }
    }
}

struct bits4 {
  bool x, y, z, w;
};

struct bits2 {
  bool x, y;
};

struct scale_tags {
  struct bits4 corner, horizontal, vertical, orientation;
};

static struct bits4 fx_decode_bits(const uint8_t *p, float multiplier, float bias) {
  struct bits4 bits;
  for (unsigned lane = 0; lane < 4; lane++) {
    float value = p[lane] / 255.0f;
    bool bit = floorf(fmodf(value * multiplier + bias, 2.0f)) != 0;
    if (lane == 0)
      bits.x = bit;
    else if (lane == 1)
      bits.y = bit;
    else if (lane == 2)
      bits.z = bit;
    else
      bits.w = bit;
  }
  return bits;
}

static struct scale_tags fx_tag_fetch(const uint8_t *data, size_t w, size_t h, ptrdiff_t x, ptrdiff_t y) {
  x = x < 0 ? 0 : x >= (ptrdiff_t)w ? (ptrdiff_t)w - 1 : x;
  y = y < 0 ? 0 : y >= (ptrdiff_t)h ? (ptrdiff_t)h - 1 : y;
  const uint8_t *p = data + ((size_t)y * w + (size_t)x) * 4;
  return (struct scale_tags){fx_decode_bits(p, 15.0f, 0.5f), fx_decode_bits(p, 7.5f, 0.25f),
                             fx_decode_bits(p, 3.75f, 0.125f), fx_decode_bits(p, 1.875f, 0.0625f)};
}

static bool any4(bool a, bool b, bool c, bool d) {
  return a || b || c || d;
}

static void scalefx_tags(uint8_t *output, const uint8_t *junctions, size_t w, size_t h) {
  for (size_t y = 0; y < h; y++)
    for (size_t x = 0; x < w; x++) {
      ptrdiff_t px = (ptrdiff_t)x, py = (ptrdiff_t)y;
      struct scale_tags e = fx_tag_fetch(junctions, w, h, px, py);
      struct scale_tags d = fx_tag_fetch(junctions, w, h, px - 1, py);
      struct scale_tags d0 = fx_tag_fetch(junctions, w, h, px - 2, py);
      struct scale_tags d1 = fx_tag_fetch(junctions, w, h, px - 3, py);
      struct scale_tags f = fx_tag_fetch(junctions, w, h, px + 1, py);
      struct scale_tags f0 = fx_tag_fetch(junctions, w, h, px + 2, py);
      struct scale_tags f1 = fx_tag_fetch(junctions, w, h, px + 3, py);
      struct scale_tags b = fx_tag_fetch(junctions, w, h, px, py - 1);
      struct scale_tags b0 = fx_tag_fetch(junctions, w, h, px, py - 2);
      struct scale_tags b1 = fx_tag_fetch(junctions, w, h, px, py - 3);
      struct scale_tags hh = fx_tag_fetch(junctions, w, h, px, py + 1);
      struct scale_tags h0 = fx_tag_fetch(junctions, w, h, px, py + 2);
      struct scale_tags h1 = fx_tag_fetch(junctions, w, h, px, py + 3);
      bool lvl1x = e.corner.x, lvl1y = e.corner.y, lvl1z = e.corner.z, lvl1w = e.corner.w;
      struct bits2 lvl2x = {(e.corner.x && e.horizontal.y) && d.corner.z,
                            (e.corner.y && e.horizontal.x) && f.corner.w};
      struct bits2 lvl2y = {(e.corner.y && e.vertical.z) && b.corner.w,
                            (e.corner.z && e.vertical.y) && hh.corner.x};
      struct bits2 lvl2z = {(e.corner.w && e.horizontal.z) && d.corner.y,
                            (e.corner.z && e.horizontal.w) && f.corner.x};
      struct bits2 lvl2w = {(e.corner.x && e.vertical.w) && b.corner.z,
                            (e.corner.w && e.vertical.x) && hh.corner.y};
      struct bits2 lvl3x = {lvl2x.y && (d.horizontal.y && d.horizontal.x) && f.horizontal.z,
                            lvl2w.y && (b.vertical.w && b.vertical.x) && hh.vertical.z};
      struct bits2 lvl3y = {lvl2x.x && (f.horizontal.x && f.horizontal.y) && d.horizontal.w,
                            lvl2y.y && (b.vertical.z && b.vertical.y) && hh.vertical.w};
      struct bits2 lvl3z = {lvl2z.x && (f.horizontal.w && f.horizontal.z) && d.horizontal.x,
                            lvl2y.x && (hh.vertical.y && hh.vertical.z) && b.vertical.x};
      struct bits2 lvl3w = {lvl2z.y && (d.horizontal.z && d.horizontal.w) && f.horizontal.y,
                            lvl2w.x && (hh.vertical.x && hh.vertical.w) && b.vertical.y};
      struct bits2 lvl4x = {
          (d.corner.x && d.horizontal.y && e.horizontal.x && e.horizontal.y && f.horizontal.x &&
           f.horizontal.y) &&
              (d0.corner.z && d0.horizontal.w),
          (b.corner.x && b.vertical.w && e.vertical.x && e.vertical.w && hh.vertical.x && hh.vertical.w) &&
              (b0.corner.z && b0.vertical.y)};
      struct bits2 lvl4y = {
          (f.corner.y && f.horizontal.x && e.horizontal.y && e.horizontal.x && d.horizontal.y &&
           d.horizontal.x) &&
              (f0.corner.w && f0.horizontal.z),
          (b.corner.y && b.vertical.z && e.vertical.y && e.vertical.z && hh.vertical.y && hh.vertical.z) &&
              (b0.corner.w && b0.vertical.x)};
      struct bits2 lvl4z = {
          (f.corner.z && f.horizontal.w && e.horizontal.z && e.horizontal.w && d.horizontal.z &&
           d.horizontal.w) &&
              (f0.corner.x && f0.horizontal.y),
          (hh.corner.z && hh.vertical.y && e.vertical.z && e.vertical.y && b.vertical.z && b.vertical.y) &&
              (h0.corner.x && h0.vertical.w)};
      struct bits2 lvl4w = {
          (d.corner.w && d.horizontal.z && e.horizontal.w && e.horizontal.z && f.horizontal.w &&
           f.horizontal.z) &&
              (d0.corner.y && d0.horizontal.x),
          (hh.corner.w && hh.vertical.x && e.vertical.w && e.vertical.x && b.vertical.w && b.vertical.x) &&
              (h0.corner.y && h0.vertical.z)};
      struct bits2 lvl5x = {lvl4x.x && (f0.horizontal.x && f0.horizontal.y) &&
                                (d1.horizontal.z && d1.horizontal.w),
                            lvl4y.x && (d0.horizontal.y && d0.horizontal.x) &&
                                (f1.horizontal.w && f1.horizontal.z)};
      struct bits2 lvl5y = {lvl4y.y && (h0.vertical.y && h0.vertical.z) && (b1.vertical.w && b1.vertical.x),
                            lvl4z.y && (b0.vertical.z && b0.vertical.y) && (h1.vertical.x && h1.vertical.w)};
      struct bits2 lvl5z = {lvl4w.x && (f0.horizontal.w && f0.horizontal.z) &&
                                (d1.horizontal.y && d1.horizontal.x),
                            lvl4z.x && (d0.horizontal.z && d0.horizontal.w) &&
                                (f1.horizontal.x && f1.horizontal.y)};
      struct bits2 lvl5w = {lvl4x.y && (h0.vertical.x && h0.vertical.w) && (b1.vertical.z && b1.vertical.y),
                            lvl4w.y && (b0.vertical.w && b0.vertical.x) && (h1.vertical.y && h1.vertical.z)};
      struct bits2 lvl6x = {lvl5x.y && (d1.horizontal.y && d1.horizontal.x),
                            lvl5w.y && (b1.vertical.w && b1.vertical.x)};
      struct bits2 lvl6y = {lvl5x.x && (f1.horizontal.x && f1.horizontal.y),
                            lvl5y.y && (b1.vertical.z && b1.vertical.y)};
      struct bits2 lvl6z = {lvl5z.x && (f1.horizontal.w && f1.horizontal.z),
                            lvl5y.x && (h1.vertical.y && h1.vertical.z)};
      struct bits2 lvl6w = {lvl5z.y && (d1.horizontal.z && d1.horizontal.w),
                            lvl5w.x && (h1.vertical.x && h1.vertical.w)};
      unsigned crn[4], mid[4];
      crn[0] = any4(lvl1x && e.orientation.x, lvl3x.x && e.orientation.y, lvl4x.x && d.orientation.x,
                    lvl6x.x && f.orientation.y)
                   ? 5
                   : any4(lvl1x, lvl3x.y && !e.orientation.w, lvl4x.y && !b.orientation.x,
                          lvl6x.y && !hh.orientation.w)
                         ? 1
                         : lvl3x.x ? 3
                                   : lvl3x.y ? 7
                                             : lvl4x.x ? 2
                                                       : lvl4x.y ? 6 : lvl6x.x ? 4 : lvl6x.y ? 8 : 0;
      crn[1] = any4(lvl1y && e.orientation.y, lvl3y.x && e.orientation.x, lvl4y.x && f.orientation.y,
                    lvl6y.x && d.orientation.x)
                   ? 5
                   : any4(lvl1y, lvl3y.y && !e.orientation.z, lvl4y.y && !b.orientation.y,
                          lvl6y.y && !hh.orientation.z)
                         ? 3
                         : lvl3y.x ? 1
                                   : lvl3y.y ? 7
                                             : lvl4y.x ? 4
                                                       : lvl4y.y ? 6 : lvl6y.x ? 2 : lvl6y.y ? 8 : 0;
      crn[2] = any4(lvl1z && e.orientation.z, lvl3z.x && e.orientation.w, lvl4z.x && f.orientation.z,
                    lvl6z.x && d.orientation.w)
                   ? 7
                   : any4(lvl1z, lvl3z.y && !e.orientation.y, lvl4z.y && !hh.orientation.z,
                          lvl6z.y && !b.orientation.y)
                         ? 3
                         : lvl3z.x ? 1
                                   : lvl3z.y ? 5
                                             : lvl4z.x ? 4
                                                       : lvl4z.y ? 8 : lvl6z.x ? 2 : lvl6z.y ? 6 : 0;
      crn[3] = any4(lvl1w && e.orientation.w, lvl3w.x && e.orientation.z, lvl4w.x && d.orientation.w,
                    lvl6w.x && f.orientation.z)
                   ? 7
                   : any4(lvl1w, lvl3w.y && !e.orientation.x, lvl4w.y && !hh.orientation.w,
                          lvl6w.y && !b.orientation.x)
                         ? 1
                         : lvl3w.x ? 3
                                   : lvl3w.y ? 5
                                             : lvl4w.x ? 2
                                                       : lvl4w.y ? 8 : lvl6w.x ? 4 : lvl6w.y ? 6 : 0;
      mid[0] = any4(lvl2x.x && e.orientation.x, lvl2x.y && e.orientation.y, lvl5x.x && d.orientation.x,
                    lvl5x.y && f.orientation.y)
                   ? 5
                   : lvl2x.x ? 1
                             : lvl2x.y ? 3
                                       : lvl5x.x ? 2
                                                 : lvl5x.y ? 4
                                                           : (e.corner.x && d.corner.z && e.corner.y &&
                                                              f.corner.w)
                                                                 ? (e.orientation.x ? e.orientation.y ? 5 : 3 : 1)
                                                                 : 0;
      mid[1] = any4(lvl2y.x && !e.orientation.y, lvl2y.y && !e.orientation.z,
                    lvl5y.x && !b.orientation.y, lvl5y.y && !hh.orientation.z)
                   ? 3
                   : lvl2y.x ? 5
                             : lvl2y.y ? 7
                                       : lvl5y.x ? 6
                                                 : lvl5y.y ? 8
                                                           : (e.corner.y && b.corner.w && e.corner.z &&
                                                              hh.corner.x)
                                                                 ? (!e.orientation.y ? !e.orientation.z ? 3 : 7 : 5)
                                                                 : 0;
      mid[2] = any4(lvl2z.x && e.orientation.w, lvl2z.y && e.orientation.z, lvl5z.x && d.orientation.w,
                    lvl5z.y && f.orientation.z)
                   ? 7
                   : lvl2z.x ? 1
                             : lvl2z.y ? 3
                                       : lvl5z.x ? 2
                                                 : lvl5z.y ? 4
                                                           : (e.corner.z && f.corner.x && e.corner.w &&
                                                              d.corner.y)
                                                                 ? (e.orientation.z ? e.orientation.w ? 7 : 1 : 3)
                                                                 : 0;
      mid[3] = any4(lvl2w.x && !e.orientation.x, lvl2w.y && !e.orientation.w,
                    lvl5w.x && !b.orientation.x, lvl5w.y && !hh.orientation.w)
                   ? 1
                   : lvl2w.x ? 5
                             : lvl2w.y ? 7
                                       : lvl5w.x ? 6
                                                 : lvl5w.y ? 8
                                                           : (e.corner.w && hh.corner.y && e.corner.x &&
                                                              b.corner.z)
                                                                 ? (!e.orientation.w ? !e.orientation.x ? 1 : 5 : 7)
                                                                 : 0;
      uint8_t *out = output + (y * w + x) * 4;
      for (unsigned lane = 0; lane < 4; lane++)
        out[lane] = (uint8_t)lrintf((crn[lane] + 9.0f * mid[lane]) * 255.0f / 80.0f);
    }
}

static unsigned fx_decode_tag(uint8_t value, float multiplier, float bias) {
  return (unsigned)floorf(fmodf(value / 255.0f * multiplier + bias, 9.0f));
}

static void scalefx_subpixels(uint8_t *output, const uint8_t *tags, const uint8_t *src, size_t src_stride,
                              size_t w, size_t h) {
  static const int offsets[9][2] = {{0, 0}, {-1, 0}, {-2, 0}, {1, 0}, {2, 0},
                                    {0, -1}, {0, -2}, {0, 1}, {0, 2}};
  size_t dst_stride = w * 3 * 4;
  for (size_t y = 0; y < h; y++)
    for (size_t x = 0; x < w; x++) {
      const uint8_t *tag = tags + (y * w + x) * 4;
      unsigned crn[4], mid[4];
      for (unsigned lane = 0; lane < 4; lane++) {
        crn[lane] = fx_decode_tag(tag[lane], 80.0f, 0.5f);
        mid[lane] = fx_decode_tag(tag[lane], 8.888888f, 0.055555f);
      }
      unsigned subpixels[9] = {crn[0], mid[0], crn[1], mid[3], 0, mid[1], crn[3], mid[2], crn[2]};
      for (unsigned sy = 0; sy < 3; sy++)
        for (unsigned sx = 0; sx < 3; sx++) {
          unsigned sp = subpixels[sy * 3 + sx];
          uint32_t p = fetch(src, src_stride, w, h, (ptrdiff_t)x + offsets[sp][0],
                             (ptrdiff_t)y + offsets[sp][1]);
          store_rgba(output + (y * 3 + sy) * dst_stride + (x * 3 + sx) * 4, p);
        }
    }
}

static bool render_scalefx(struct pocket_display_shader *s, uint8_t *output, const uint8_t *src,
                           size_t src_stride, size_t w, size_t h) {
  size_t src_row, src_bytes;
  if (!frame_layout(w, h, &src_row, &src_bytes) || src_bytes > SIZE_MAX / 4)
    return false;
  size_t float_bytes = src_bytes * 4;
  float *metrics = grow(s->fx_metric, &s->fx_metric_capacity, float_bytes);
  if (!metrics)
    return false;
  s->fx_metric = metrics;
  float *strengths = grow(s->fx_strength, &s->fx_strength_capacity, float_bytes);
  if (!strengths)
    return false;
  s->fx_strength = strengths;
  uint8_t *junctions = grow(s->fx_junction, &s->fx_junction_capacity, src_bytes);
  if (!junctions)
    return false;
  s->fx_junction = junctions;
  uint8_t *tags = grow(s->fx_tags, &s->fx_tags_capacity, src_bytes);
  if (!tags)
    return false;
  s->fx_tags = tags;
  scalefx_metrics(metrics, src, src_stride, w, h);
  scalefx_strengths(strengths, metrics, w, h);
  scalefx_junctions(junctions, strengths, metrics, w, h);
  scalefx_tags(tags, junctions, w, h);
  scalefx_subpixels(output, tags, src, src_stride, w, h);
  return true;
}

/* HQ3X: Copyright (C) 2003 Maxim Stepin, Copyright (C) 2010 Cameron Zemek,
 * Copyright (C) 2011 Francois Gannaz, LGPL-2.1-or-later; see
 * third_party/licenses/hqx-LGPL-2.1.txt. Adapted to packed RGBA with source-center
 * alpha on 2026-11-30. The operation tables below mechanically encode every case
 * and cross-branch in hq3x.c from grom358/hqx commit
 * a1c7d415f4bb7b947c4c2e47faf220b0148f4bac. Each packed row holds nine 5-bit
 * interpolation operations in output order, top-left to bottom-right.
 * Cross maps are indexed by four equal-neighbor flags: left/up, up/right, down/left,
 * and right/down, respectively. */
static const uint64_t hq3x_rows[] = {
  UINT64_C(0x1a9d14612c23), UINT64_C(0x1a9d146124c0), UINT64_C(0x1a9d146124c2),
  UINT64_C(0x1a9d146128c0), UINT64_C(0x1a9d146128c2), UINT64_C(0x1a9c94632c20),
  UINT64_C(0x1a9c94632c21), UINT64_C(0x1a9c946324c0), UINT64_C(0x1a9c946724e4),
  UINT64_C(0x1a9c946324c6), UINT64_C(0x1a9c946328c0), UINT64_C(0x1a9c94612d05),
  UINT64_C(0x1a9c946328c6), UINT64_C(0x199d0c612423), UINT64_C(0x199d0c6124c0),
  UINT64_C(0x199d206130e0), UINT64_C(0x199d0c6124c2), UINT64_C(0x199d14613503),
  UINT64_C(0x199d0c610423), UINT64_C(0x199d0c6118c0), UINT64_C(0x199d0c6118c2),
  UINT64_C(0x199c8c632420), UINT64_C(0x199c8c632421), UINT64_C(0x199c8c6318c6),
  UINT64_C(0x199c8c6718c4), UINT64_C(0x199ca06330c6), UINT64_C(0x199ca06730c4),
  UINT64_C(0x199c8c6324c6), UINT64_C(0x199c8c6724e4), UINT64_C(0x199c8c630420),
  UINT64_C(0x199c8c630421), UINT64_C(0x199c8c6318c0), UINT64_C(0x199ca06330e0),
  UINT64_C(0x1a9cd4632c20), UINT64_C(0x1a9cd4632c21), UINT64_C(0x1a9cd46324c0),
  UINT64_C(0x1a9d1467a425), UINT64_C(0x1a9cd46324c6), UINT64_C(0x1a9cd46328c0),
  UINT64_C(0x1a9cd46328c3), UINT64_C(0x1a9cd46328c6), UINT64_C(0x199ccc632420),
  UINT64_C(0x199ccc632421), UINT64_C(0x199ccc6324c0), UINT64_C(0x199ccc6324c3),
  UINT64_C(0x199ccc632cc0), UINT64_C(0x199ccc632cc3), UINT64_C(0x199ccc6324c6),
  UINT64_C(0x199ccc6724e4), UINT64_C(0x199ccc632cc6), UINT64_C(0x199ccc672ce4),
  UINT64_C(0x199ccc630420), UINT64_C(0x199ccc630421), UINT64_C(0x199ccc6318c0),
  UINT64_C(0x199ce06330e0), UINT64_C(0x199ccc6318c6), UINT64_C(0x199ccc6318c3),
  UINT64_C(0x199ce06330c6), UINT64_C(0x199ce06330c3), UINT64_C(0x193494612c23),
  UINT64_C(0x1934946124c0), UINT64_C(0x1934946124c2), UINT64_C(0x1934946128c0),
  UINT64_C(0x1934946128c2), UINT64_C(0x193494632c20), UINT64_C(0x19bd54672c20),
  UINT64_C(0x193494632c21), UINT64_C(0x199d9467ac23), UINT64_C(0x1931946324c6),
  UINT64_C(0x1931946324e4), UINT64_C(0x19bd546324c6), UINT64_C(0x19bd546324e4),
  UINT64_C(0x1934946324c6), UINT64_C(0x1934946724e4), UINT64_C(0x1934946328c0),
  UINT64_C(0x1934946328c3), UINT64_C(0x1935146328c0), UINT64_C(0x1935146328c3),
  UINT64_C(0x1934946328c6), UINT64_C(0x1934946728e4), UINT64_C(0x1935146328c6),
  UINT64_C(0x1935146728e4), UINT64_C(0x19348c612423), UINT64_C(0x1bbca0612423),
  UINT64_C(0x06348c6118c0), UINT64_C(0x06348c6130e0), UINT64_C(0x1bbc8c6118c0),
  UINT64_C(0x1bbc8c6130e0), UINT64_C(0x19348c6124c2), UINT64_C(0x19348c612cc2),
  UINT64_C(0x1a348c6124c2), UINT64_C(0x1a348c612cc2), UINT64_C(0x19348c610423),
  UINT64_C(0x1c9ca2612c23), UINT64_C(0x19348c6118c0), UINT64_C(0x1934a06130e0),
  UINT64_C(0x19348c6118c2), UINT64_C(0x1934a06130e2), UINT64_C(0x1a348c6118c2),
  UINT64_C(0x1a34a06130e2), UINT64_C(0x06318c632420), UINT64_C(0x06354c672420),
  UINT64_C(0x1b31a0632420), UINT64_C(0x1b3560672420), UINT64_C(0x19348c632421),
  UINT64_C(0x19350c632421), UINT64_C(0x1a348c632421), UINT64_C(0x1a350c632421),
  UINT64_C(0x19348c6324c0), UINT64_C(0x19348c6324c3), UINT64_C(0x19348c632cc0),
  UINT64_C(0x19348c632cc3), UINT64_C(0x19350c6324c0), UINT64_C(0x19350c6324c3),
  UINT64_C(0x19350c632cc0), UINT64_C(0x19350c632cc3), UINT64_C(0x1a348c6324c0),
  UINT64_C(0x1a348c6324c3), UINT64_C(0x1a348c632cc0), UINT64_C(0x1a348c632cc3),
  UINT64_C(0x1a350c6324c0), UINT64_C(0x1a350c6324c3), UINT64_C(0x1a350c632cc0),
  UINT64_C(0x1a350c632cc3), UINT64_C(0x19348c6324c6), UINT64_C(0x19348c6724e4),
  UINT64_C(0x19348c632cc6), UINT64_C(0x19348c672ce4), UINT64_C(0x19350c6324c6),
  UINT64_C(0x19350c6724e4), UINT64_C(0x19350c632cc6), UINT64_C(0x19350c672ce4),
  UINT64_C(0x1a348c6324c6), UINT64_C(0x1a348c6724e4), UINT64_C(0x1a348c632cc6),
  UINT64_C(0x1a348c672ce4), UINT64_C(0x1a350c6324c6), UINT64_C(0x1a350c6724e4),
  UINT64_C(0x1a350c632cc6), UINT64_C(0x1a350c672ce4), UINT64_C(0x19348c630420),
  UINT64_C(0x19350c630420), UINT64_C(0x1a348c630420), UINT64_C(0x1a350c630420),
  UINT64_C(0x19348c630421), UINT64_C(0x19350c630421), UINT64_C(0x1a348c630421),
  UINT64_C(0x1a350c630421), UINT64_C(0x19348c6318c0), UINT64_C(0x19348c6318c3),
  UINT64_C(0x1934a06330e0), UINT64_C(0x1934a06330e3), UINT64_C(0x19350c6318c0),
  UINT64_C(0x19350c6318c3), UINT64_C(0x1935206330e0), UINT64_C(0x1935206330e3),
  UINT64_C(0x1a348c6318c0), UINT64_C(0x1a348c6318c3), UINT64_C(0x1a34a06330e0),
  UINT64_C(0x1a34a06330e3), UINT64_C(0x1a350c6318c0), UINT64_C(0x1a350c6318c3),
  UINT64_C(0x1a35206330e0), UINT64_C(0x1a35206330e3), UINT64_C(0x19348c6318c6),
  UINT64_C(0x19348c6718c4), UINT64_C(0x1934a06330c6), UINT64_C(0x1934a06730c4),
  UINT64_C(0x193094612c23), UINT64_C(0x1930946124c0), UINT64_C(0x1930946124c2),
  UINT64_C(0x1930946128c0), UINT64_C(0x1930946128c2), UINT64_C(0x193194632c20),
  UINT64_C(0x193194632c21), UINT64_C(0x1931946324c0), UINT64_C(0x19bd546724c0),
  UINT64_C(0x1931946328c0), UINT64_C(0x19bd546728c0), UINT64_C(0x1931946328c6),
  UINT64_C(0x1931946328c3), UINT64_C(0x19bd546328c6), UINT64_C(0x19bd546328c3),
  UINT64_C(0x19308c612423), UINT64_C(0x1cc514612423), UINT64_C(0x19308c6124c0),
  UINT64_C(0x19308c612cc0), UINT64_C(0x1a308c6124c0), UINT64_C(0x1a308c612cc0),
  UINT64_C(0x19308c6124c2), UINT64_C(0x19308c612cc2), UINT64_C(0x1a308c6124c2),
  UINT64_C(0x1a308c612cc2), UINT64_C(0x19308c610423), UINT64_C(0x1a308c610423),
  UINT64_C(0x19308c6118c0), UINT64_C(0x1930a06130e0), UINT64_C(0x19308c6118c2),
  UINT64_C(0x193094613503), UINT64_C(0x19318c632420), UINT64_C(0x19bd4c672420),
  UINT64_C(0x19318c632421), UINT64_C(0x19bd4c672421), UINT64_C(0x1a318c632421),
  UINT64_C(0x1abd4c672421), UINT64_C(0x19318c6324c0), UINT64_C(0x19318c6324c3),
  UINT64_C(0x19318c632cc0), UINT64_C(0x19318c632cc3), UINT64_C(0x19bd4c6724c0),
  UINT64_C(0x19bd4c6724c3), UINT64_C(0x19bd4c672cc0), UINT64_C(0x19bd4c672cc3),
  UINT64_C(0x1a318c6324c0), UINT64_C(0x1a318c6324c3), UINT64_C(0x1a318c632cc0),
  UINT64_C(0x1a318c632cc3), UINT64_C(0x1abd4c6724c0), UINT64_C(0x1abd4c6724c3),
  UINT64_C(0x1abd4c672cc0), UINT64_C(0x1abd4c672cc3), UINT64_C(0x19318c6324c6),
  UINT64_C(0x19318c6324e4), UINT64_C(0x19bd4c6324c6), UINT64_C(0x19bd4c6324e4),
  UINT64_C(0x19318c630420), UINT64_C(0x19bd4c670420), UINT64_C(0x19318c630421),
  UINT64_C(0x199d8c678423), UINT64_C(0x19318c6318c0), UINT64_C(0x1931a06330e0),
  UINT64_C(0x19bd4c6718c0), UINT64_C(0x19bd606730e0), UINT64_C(0x19318c6318c6),
  UINT64_C(0x19318c6718e3), UINT64_C(0x1931a06330c6), UINT64_C(0x1931a06730e3),
  UINT64_C(0x19bd4c6318c6), UINT64_C(0x19bd4c6718e3), UINT64_C(0x19bd606330c6),
  UINT64_C(0x19bd606730e3), UINT64_C(0x139d0c612423), UINT64_C(0x139d0c6124c0),
  UINT64_C(0x1a9d22613420), UINT64_C(0x139d0c6124c2), UINT64_C(0x139d0c612cc2),
  UINT64_C(0x139d0c610423), UINT64_C(0x139d0c6118c0), UINT64_C(0x139d0c6118c2),
  UINT64_C(0x139c8c632420), UINT64_C(0x139c8c632421), UINT64_C(0x139c8c6324c0),
  UINT64_C(0x139c8c6324c3), UINT64_C(0x139c8c632cc0), UINT64_C(0x139c8c632cc3),
  UINT64_C(0x139c8c6324c6), UINT64_C(0x139c8c6724e4), UINT64_C(0x139c8c630420),
  UINT64_C(0x139c8c630421), UINT64_C(0x139c8c6318c0), UINT64_C(0x139c8c6318c3),
  UINT64_C(0x139ca06330e0), UINT64_C(0x139ca06330e3), UINT64_C(0x139c8c6318c6),
  UINT64_C(0x139c8c6718c4), UINT64_C(0x139c8c632cc6), UINT64_C(0x139c8c672cc4),
  UINT64_C(0x139ccc632420), UINT64_C(0x139ccc632421), UINT64_C(0x139ccc6324c0),
  UINT64_C(0x139ccc6324c3), UINT64_C(0x139ccc632cc0), UINT64_C(0x139ccc632cc3),
  UINT64_C(0x139ccc6324c6), UINT64_C(0x139d0c67a425), UINT64_C(0x139ccc630420),
  UINT64_C(0x139ccc630421), UINT64_C(0x139ccc6318c0), UINT64_C(0x1a9ce2633420),
  UINT64_C(0x139ccc6318c6), UINT64_C(0x139ccc6318c3), UINT64_C(0x139ccc632cc6),
  UINT64_C(0x0a3494612c23), UINT64_C(0x0a34946124c0), UINT64_C(0x0a34946124c2),
  UINT64_C(0x0a34946128c0), UINT64_C(0x0a34946128c2), UINT64_C(0x0a3494632c20),
  UINT64_C(0x1ac594612c20), UINT64_C(0x0a3494632c21), UINT64_C(0x0a3514632c21),
  UINT64_C(0x0a34946324c0), UINT64_C(0x0a34946324c3), UINT64_C(0x0a35146324c0),
  UINT64_C(0x0a35146324c3), UINT64_C(0x0a34946324c6), UINT64_C(0x0a34946724e4),
  UINT64_C(0x0a34946328c0), UINT64_C(0x0a34946328c3), UINT64_C(0x0a35146328c0),
  UINT64_C(0x0a35146328c3), UINT64_C(0x0a34946328c6), UINT64_C(0x0a3494612d05),
  UINT64_C(0x06348c612423), UINT64_C(0x06348c6124c0), UINT64_C(0x1bbca06124c0),
  UINT64_C(0x06348c6124c2), UINT64_C(0x1bbca06124c2), UINT64_C(0x06348c610423),
  UINT64_C(0x06348c6118c2), UINT64_C(0x06348c612cc2), UINT64_C(0x1bbc8c6118c2),
  UINT64_C(0x1bbc8c612cc2), UINT64_C(0x06348c632420), UINT64_C(0x1bbca0632420),
  UINT64_C(0x06348c632421), UINT64_C(0x1bbca0632421), UINT64_C(0x06348c6324c0),
  UINT64_C(0x06348c6324c3), UINT64_C(0x06348c632cc0), UINT64_C(0x06348c632cc3),
  UINT64_C(0x06350c6324c0), UINT64_C(0x06350c6324c3), UINT64_C(0x06350c632cc0),
  UINT64_C(0x06350c632cc3), UINT64_C(0x1bbca06324c0), UINT64_C(0x1bbca06324c3),
  UINT64_C(0x1bbca0632cc0), UINT64_C(0x1bbca0632cc3), UINT64_C(0x1bbd206324c0),
  UINT64_C(0x1bbd206324c3), UINT64_C(0x1bbd20632cc0), UINT64_C(0x1bbd20632cc3),
  UINT64_C(0x06348c6324c6), UINT64_C(0x06348c6724e4), UINT64_C(0x1bbca06324c6),
  UINT64_C(0x1bbca06724e4), UINT64_C(0x06348c630420), UINT64_C(0x06350c630420),
  UINT64_C(0x1bbca0630420), UINT64_C(0x1bbd20630420), UINT64_C(0x06348c630421),
  UINT64_C(0x1c9ca2632c21), UINT64_C(0x06348c6318c0), UINT64_C(0x06348c6330e0),
  UINT64_C(0x1bbc8c6318c0), UINT64_C(0x1bbc8c6330e0), UINT64_C(0x06348c6318c6),
  UINT64_C(0x06348c6718c4), UINT64_C(0x0634a0632ce6), UINT64_C(0x0634a0672ce4),
  UINT64_C(0x1bbc8c6318c6), UINT64_C(0x1bbc8c6718c4), UINT64_C(0x1bbca0632ce6),
  UINT64_C(0x1bbca0672ce4), UINT64_C(0x0a3094612c23), UINT64_C(0x0a30946124c0),
  UINT64_C(0x0a30946124c2), UINT64_C(0x0a30946128c0), UINT64_C(0x0a30946128c2),
  UINT64_C(0x0a3194632c20), UINT64_C(0x0a3194632c21), UINT64_C(0x0a31946324c0),
  UINT64_C(0x0a31946324c3), UINT64_C(0x0abd546724c0), UINT64_C(0x0abd546724c3),
  UINT64_C(0x0a31946324c6), UINT64_C(0x0a31946324e4), UINT64_C(0x0a35146324c6),
  UINT64_C(0x0a35146324e4), UINT64_C(0x0a31946328c0), UINT64_C(0x1ac5946128c0),
  UINT64_C(0x0a31946328c6), UINT64_C(0x0a31946328c3), UINT64_C(0x0a35146328c6),
  UINT64_C(0x06308c612423), UINT64_C(0x06308c6124c0), UINT64_C(0x06308c612cc0),
  UINT64_C(0x1bb8a06124c0), UINT64_C(0x1bb8a0612cc0), UINT64_C(0x06308c6124c2),
  UINT64_C(0x1cc5146124c2), UINT64_C(0x06308c610423), UINT64_C(0x06308c6118c0),
  UINT64_C(0x06308c6130e0), UINT64_C(0x1a308c6118c0), UINT64_C(0x1a308c6130e0),
  UINT64_C(0x06308c6118c2), UINT64_C(0x06308c612cc2), UINT64_C(0x1a308c6118c2),
  UINT64_C(0x06318c632421), UINT64_C(0x06350c632421), UINT64_C(0x1b31a0632421),
  UINT64_C(0x1b3520632421), UINT64_C(0x06318c6324c0), UINT64_C(0x06354c6724c0),
  UINT64_C(0x1b31a06324c0), UINT64_C(0x1b35606724c0), UINT64_C(0x06318c6324c6),
  UINT64_C(0x06318c6324e4), UINT64_C(0x06bd0c6724c6), UINT64_C(0x06bd0c6724e4),
  UINT64_C(0x1b31a06324c6), UINT64_C(0x1b31a06324e4), UINT64_C(0x1bbd206724c6),
  UINT64_C(0x1bbd206724e4), UINT64_C(0x06318c630420), UINT64_C(0x06354c670420),
  UINT64_C(0x1a318c630420), UINT64_C(0x1a354c670420), UINT64_C(0x06318c630421),
  UINT64_C(0x06350c630421), UINT64_C(0x1a318c630421), UINT64_C(0x06318c6318c0),
  UINT64_C(0x06318c6330e0), UINT64_C(0x06354c6718c0), UINT64_C(0x06354c6730e0),
  UINT64_C(0x1ab9a06318c0), UINT64_C(0x1ab9a06330e0), UINT64_C(0x1abd606718c0),
  UINT64_C(0x1abd606730e0), UINT64_C(0x06318c6318c6), UINT64_C(0x06318c6318c3),
  UINT64_C(0x06318c632cc6), UINT64_C(0x06318c632cc3), UINT64_C(0x06350c6318c6),
  UINT64_C(0x06350c6318c3), UINT64_C(0x06350c632cc6), UINT64_C(0x1a318c6318c6),
  UINT64_C(0x1a318c6318c3), UINT64_C(0x1a318c632cc6), UINT64_C(0x1a350c6318c6),
};

static const uint16_t hq3x_cross_maps[157][16] = {
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
  {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2},
  {3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3},
  {4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4},
  {5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5},
  {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6},
  {7, 8, 7, 8, 7, 8, 7, 8, 7, 8, 7, 8, 7, 8, 7, 8},
  {9, 8, 9, 8, 9, 8, 9, 8, 9, 8, 9, 8, 9, 8, 9, 8},
  {10, 11, 10, 11, 10, 11, 10, 11, 10, 11, 10, 11, 10, 11, 10, 11},
  {12, 11, 12, 11, 12, 11, 12, 11, 12, 11, 12, 11, 12, 11, 12, 11},
  {13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13},
  {14, 14, 15, 15, 14, 14, 15, 15, 14, 14, 15, 15, 14, 14, 15, 15},
  {16, 16, 17, 17, 16, 16, 17, 17, 16, 16, 17, 17, 16, 16, 17, 17},
  {18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18},
  {19, 19, 15, 15, 19, 19, 15, 15, 19, 19, 15, 15, 19, 19, 15, 15},
  {20, 20, 17, 17, 20, 20, 17, 17, 20, 20, 17, 17, 20, 20, 17, 17},
  {21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21},
  {22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22},
  {23, 24, 25, 26, 23, 24, 25, 26, 23, 24, 25, 26, 23, 24, 25, 26},
  {27, 28, 27, 28, 27, 28, 27, 28, 27, 28, 27, 28, 27, 28, 27, 28},
  {29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29},
  {30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
  {31, 31, 32, 32, 31, 31, 32, 32, 31, 31, 32, 32, 31, 31, 32, 32},
  {33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33},
  {34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34, 34},
  {35, 36, 35, 36, 35, 36, 35, 36, 35, 36, 35, 36, 35, 36, 35, 36},
  {37, 36, 37, 36, 37, 36, 37, 36, 37, 36, 37, 36, 37, 36, 37, 36},
  {38, 39, 38, 39, 38, 39, 38, 39, 38, 39, 38, 39, 38, 39, 38, 39},
  {40, 39, 40, 39, 40, 39, 40, 39, 40, 39, 40, 39, 40, 39, 40, 39},
  {41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41, 41},
  {42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42},
  {43, 44, 45, 46, 43, 44, 45, 46, 43, 44, 45, 46, 43, 44, 45, 46},
  {47, 48, 49, 50, 47, 48, 49, 50, 47, 48, 49, 50, 47, 48, 49, 50},
  {51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51, 51},
  {52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52},
  {53, 53, 54, 54, 53, 53, 54, 54, 53, 53, 54, 54, 53, 53, 54, 54},
  {55, 56, 57, 58, 55, 56, 57, 58, 55, 56, 57, 58, 55, 56, 57, 58},
  {59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59, 59},
  {60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60},
  {61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61},
  {62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 62},
  {63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63},
  {64, 64, 64, 64, 65, 65, 65, 65, 64, 64, 64, 64, 65, 65, 65, 65},
  {66, 66, 66, 66, 67, 67, 67, 67, 66, 66, 66, 66, 67, 67, 67, 67},
  {68, 69, 68, 69, 70, 71, 70, 71, 68, 69, 68, 69, 70, 71, 70, 71},
  {72, 73, 72, 73, 72, 73, 72, 73, 72, 73, 72, 73, 72, 73, 72, 73},
  {74, 75, 74, 75, 76, 77, 76, 77, 74, 75, 74, 75, 76, 77, 76, 77},
  {78, 79, 78, 79, 80, 81, 80, 81, 78, 79, 78, 79, 80, 81, 80, 81},
  {82, 82, 82, 82, 82, 82, 82, 82, 83, 83, 83, 83, 83, 83, 83, 83},
  {84, 84, 85, 85, 84, 84, 85, 85, 86, 86, 87, 87, 86, 86, 87, 87},
  {88, 88, 89, 89, 88, 88, 89, 89, 90, 90, 91, 91, 90, 90, 91, 91},
  {92, 92, 92, 92, 92, 92, 92, 92, 93, 93, 93, 93, 93, 93, 93, 93},
  {94, 94, 95, 95, 94, 94, 95, 95, 94, 94, 95, 95, 94, 94, 95, 95},
  {96, 96, 97, 97, 96, 96, 97, 97, 98, 98, 99, 99, 98, 98, 99, 99},
  {100, 100, 100, 100, 101, 101, 101, 101, 102, 102, 102, 102, 103, 103, 103, 103},
  {104, 104, 104, 104, 105, 105, 105, 105, 106, 106, 106, 106, 107, 107, 107, 107},
  {108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123},
  {124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139},
  {140, 140, 140, 140, 141, 141, 141, 141, 142, 142, 142, 142, 143, 143, 143, 143},
  {144, 144, 144, 144, 145, 145, 145, 145, 146, 146, 146, 146, 147, 147, 147, 147},
  {148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161, 162, 163},
  {164, 165, 166, 167, 164, 165, 166, 167, 164, 165, 166, 167, 164, 165, 166, 167},
  {168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168, 168},
  {169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169, 169},
  {170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170, 170},
  {171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171, 171},
  {172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172, 172},
  {173, 173, 173, 173, 65, 65, 65, 65, 173, 173, 173, 173, 65, 65, 65, 65},
  {174, 174, 174, 174, 67, 67, 67, 67, 174, 174, 174, 174, 67, 67, 67, 67},
  {175, 175, 175, 175, 176, 176, 176, 176, 175, 175, 175, 175, 176, 176, 176, 176},
  {177, 177, 177, 177, 178, 178, 178, 178, 177, 177, 177, 177, 178, 178, 178, 178},
  {179, 180, 179, 180, 181, 182, 181, 182, 179, 180, 179, 180, 181, 182, 181, 182},
  {183, 183, 183, 183, 183, 183, 183, 183, 184, 184, 184, 184, 184, 184, 184, 184},
  {185, 185, 186, 186, 185, 185, 186, 186, 187, 187, 188, 188, 187, 187, 188, 188},
  {189, 189, 190, 190, 189, 189, 190, 190, 191, 191, 192, 192, 191, 191, 192, 192},
  {193, 193, 193, 193, 193, 193, 193, 193, 194, 194, 194, 194, 194, 194, 194, 194},
  {195, 195, 196, 196, 195, 195, 196, 196, 195, 195, 196, 196, 195, 195, 196, 196},
  {197, 197, 198, 198, 197, 197, 198, 198, 197, 197, 198, 198, 197, 197, 198, 198},
  {199, 199, 199, 199, 200, 200, 200, 200, 199, 199, 199, 199, 200, 200, 200, 200},
  {201, 201, 201, 201, 202, 202, 202, 202, 203, 203, 203, 203, 204, 204, 204, 204},
  {205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220},
  {221, 222, 221, 222, 223, 224, 223, 224, 221, 222, 221, 222, 223, 224, 223, 224},
  {225, 225, 225, 225, 226, 226, 226, 226, 225, 225, 225, 225, 226, 226, 226, 226},
  {227, 227, 227, 227, 228, 228, 228, 228, 227, 227, 227, 227, 228, 228, 228, 228},
  {229, 229, 230, 230, 231, 231, 232, 232, 229, 229, 230, 230, 231, 231, 232, 232},
  {233, 234, 235, 236, 237, 238, 239, 240, 233, 234, 235, 236, 237, 238, 239, 240},
  {241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241},
  {242, 242, 243, 243, 242, 242, 243, 243, 242, 242, 243, 243, 242, 242, 243, 243},
  {244, 244, 245, 245, 244, 244, 245, 245, 244, 244, 245, 245, 244, 244, 245, 245},
  {246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246, 246},
  {247, 247, 243, 243, 247, 247, 243, 243, 247, 247, 243, 243, 247, 247, 243, 243},
  {248, 248, 245, 245, 248, 248, 245, 245, 248, 248, 245, 245, 248, 248, 245, 245},
  {249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249, 249},
  {250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250},
  {251, 252, 253, 254, 251, 252, 253, 254, 251, 252, 253, 254, 251, 252, 253, 254},
  {255, 256, 255, 256, 255, 256, 255, 256, 255, 256, 255, 256, 255, 256, 255, 256},
  {257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257, 257},
  {258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258, 258},
  {259, 260, 261, 262, 259, 260, 261, 262, 259, 260, 261, 262, 259, 260, 261, 262},
  {263, 264, 265, 266, 263, 264, 265, 266, 263, 264, 265, 266, 263, 264, 265, 266},
  {267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267, 267},
  {268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268, 268},
  {269, 270, 271, 272, 269, 270, 271, 272, 269, 270, 271, 272, 269, 270, 271, 272},
  {273, 274, 273, 274, 273, 274, 273, 274, 273, 274, 273, 274, 273, 274, 273, 274},
  {275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275, 275},
  {276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276, 276},
  {277, 277, 278, 278, 277, 277, 278, 278, 277, 277, 278, 278, 277, 277, 278, 278},
  {279, 280, 281, 272, 279, 280, 281, 272, 279, 280, 281, 272, 279, 280, 281, 272},
  {282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282, 282},
  {283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283, 283},
  {284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284, 284},
  {285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285, 285},
  {286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286, 286},
  {287, 287, 287, 287, 288, 288, 288, 288, 287, 287, 287, 287, 288, 288, 288, 288},
  {289, 289, 289, 289, 290, 290, 290, 290, 289, 289, 289, 289, 290, 290, 290, 290},
  {291, 292, 291, 292, 293, 294, 293, 294, 291, 292, 291, 292, 293, 294, 293, 294},
  {295, 296, 295, 296, 295, 296, 295, 296, 295, 296, 295, 296, 295, 296, 295, 296},
  {297, 298, 297, 298, 299, 300, 299, 300, 297, 298, 297, 298, 299, 300, 299, 300},
  {301, 302, 301, 302, 301, 302, 301, 302, 301, 302, 301, 302, 301, 302, 301, 302},
  {303, 303, 303, 303, 303, 303, 303, 303, 83, 83, 83, 83, 83, 83, 83, 83},
  {304, 304, 304, 304, 304, 304, 304, 304, 305, 305, 305, 305, 305, 305, 305, 305},
  {306, 306, 306, 306, 306, 306, 306, 306, 307, 307, 307, 307, 307, 307, 307, 307},
  {308, 308, 308, 308, 308, 308, 308, 308, 93, 93, 93, 93, 93, 93, 93, 93},
  {309, 309, 310, 310, 309, 309, 310, 310, 311, 311, 312, 312, 311, 311, 312, 312},
  {313, 313, 313, 313, 313, 313, 313, 313, 314, 314, 314, 314, 314, 314, 314, 314},
  {315, 315, 315, 315, 315, 315, 315, 315, 316, 316, 316, 316, 316, 316, 316, 316},
  {317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 327, 328, 329, 330, 331, 332},
  {333, 334, 333, 334, 333, 334, 333, 334, 335, 336, 335, 336, 335, 336, 335, 336},
  {337, 337, 337, 337, 338, 338, 338, 338, 339, 339, 339, 339, 340, 340, 340, 340},
  {341, 341, 341, 341, 341, 341, 341, 341, 342, 342, 342, 342, 342, 342, 342, 342},
  {343, 343, 344, 344, 343, 343, 344, 344, 345, 345, 346, 346, 345, 345, 346, 346},
  {347, 348, 349, 350, 347, 348, 349, 350, 351, 352, 353, 354, 351, 352, 353, 354},
  {355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355, 355},
  {356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356, 356},
  {357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357, 357},
  {358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358, 358},
  {359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359, 359},
  {360, 360, 360, 360, 288, 288, 288, 288, 360, 360, 360, 360, 288, 288, 288, 288},
  {361, 361, 361, 361, 290, 290, 290, 290, 361, 361, 361, 361, 290, 290, 290, 290},
  {362, 363, 362, 363, 364, 365, 364, 365, 362, 363, 362, 363, 364, 365, 364, 365},
  {366, 367, 366, 367, 368, 369, 368, 369, 366, 367, 366, 367, 368, 369, 368, 369},
  {370, 370, 370, 370, 371, 371, 371, 371, 370, 370, 370, 370, 371, 371, 371, 371},
  {372, 373, 372, 373, 374, 300, 374, 300, 372, 373, 372, 373, 374, 300, 374, 300},
  {375, 375, 375, 375, 375, 375, 375, 375, 184, 184, 184, 184, 184, 184, 184, 184},
  {376, 376, 377, 377, 376, 376, 377, 377, 378, 378, 379, 379, 378, 378, 379, 379},
  {380, 380, 380, 380, 380, 380, 380, 380, 381, 381, 381, 381, 381, 381, 381, 381},
  {382, 382, 382, 382, 382, 382, 382, 382, 194, 194, 194, 194, 194, 194, 194, 194},
  {383, 383, 384, 384, 383, 383, 384, 384, 385, 385, 386, 386, 385, 385, 386, 386},
  {387, 387, 388, 388, 387, 387, 388, 388, 389, 389, 192, 192, 389, 389, 192, 192},
  {390, 390, 390, 390, 391, 391, 391, 391, 392, 392, 392, 392, 393, 393, 393, 393},
  {394, 394, 394, 394, 395, 395, 395, 395, 396, 396, 396, 396, 397, 397, 397, 397},
  {398, 399, 398, 399, 400, 401, 400, 401, 402, 403, 402, 403, 404, 405, 404, 405},
  {406, 406, 406, 406, 407, 407, 407, 407, 408, 408, 408, 408, 409, 409, 409, 409},
  {410, 410, 410, 410, 411, 411, 411, 411, 412, 412, 412, 412, 147, 147, 147, 147},
  {413, 413, 414, 414, 415, 415, 416, 416, 417, 417, 418, 418, 419, 419, 420, 420},
  {421, 422, 423, 424, 425, 426, 427, 324, 428, 429, 430, 216, 431, 161, 138, 123},
};

static const uint8_t hq3x_pattern_maps[256] = {
    0,   0,   1,   2,   0,   0,   3,   4,    5,   6,   7,   8,   5,   6,   9,  10,
   11,  11,  12,  13,  14,  14,  15,  16,   17,  18,  19,  20,  21,  22,  23,  19,
    0,   0,   1,   2,   0,   0,   3,   4,   24,  25,  26,  27,  24,  25,  28,  29,
   11,  11,  12,  13,  14,  14,  15,  16,   30,  31,  32,  33,  34,  35,  36,  37,
   38,  38,  39,  40,  38,  38,  41,  42,   43,  44,  45,  46,  43,  44,  47,  48,
   49,  49,  50,  51,  52,  52,  53,  54,   55,  56,  57,  58,  59,  60,  61,  62,
   63,  63,  64,  65,  63,  63,  66,  67,   68,  69,  70,  45,  68,  69,  71,  72,
   73,  73,  74,  75,  76,  76,  77,  78,   79,  80,  81,  82,  83,  84,  85,  86,
    0,   0,   1,   2,   0,   0,   3,   4,    5,   6,   7,   8,   5,   6,   9,  10,
   87,  87,  88,  89,  90,  90,  91,  92,   93,  94,  95,  96,  97,  98,  99, 100,
    0,   0,   1,   2,   0,   0,   3,   4,   24,  25,  26,  27,  24,  25,  28,  29,
   87,  87,  88,  89,  90,  90,  91,  92,  101, 102, 103, 104, 105, 106, 107, 108,
  109, 109, 110, 111, 109, 109, 112, 113,  114, 115, 116, 117, 114, 115, 118, 119,
  120, 120, 121, 122, 123, 123,  50, 124,  125, 126, 127, 128, 129, 130, 131, 132,
  133, 133, 134, 135, 133, 133, 136, 137,  138, 139, 140, 141, 138, 139, 142, 143,
  144, 144, 145, 146, 147, 147, 148, 149,   55, 150, 151, 152, 153, 154, 155, 156,
};

struct hq3x_recipe {
  uint8_t a, b, c, wa, wb, wc, shift;
};

static const struct hq3x_recipe hq3x_recipes[] = {
    {5, 1, 5, 3, 1, 0, 2}, {5, 2, 5, 3, 1, 0, 2}, {5, 4, 5, 3, 1, 0, 2},
    {5, 4, 2, 2, 1, 1, 2}, {5, 4, 2, 2, 7, 7, 4}, {4, 2, 5, 1, 1, 0, 1},
    {5, 5, 5, 1, 0, 0, 0}, {5, 2, 5, 7, 1, 0, 3}, {2, 5, 5, 3, 1, 0, 2},
    {5, 3, 5, 3, 1, 0, 2}, {5, 6, 5, 3, 1, 0, 2}, {5, 2, 6, 2, 1, 1, 2},
    {5, 2, 6, 2, 7, 7, 4}, {2, 6, 5, 1, 1, 0, 1}, {5, 4, 5, 7, 1, 0, 3},
    {4, 5, 5, 3, 1, 0, 2}, {5, 6, 5, 7, 1, 0, 3}, {6, 5, 5, 3, 1, 0, 2},
    {5, 7, 5, 3, 1, 0, 2}, {5, 8, 5, 3, 1, 0, 2}, {5, 8, 4, 2, 1, 1, 2},
    {5, 8, 4, 2, 7, 7, 4}, {8, 4, 5, 1, 1, 0, 1}, {5, 8, 5, 7, 1, 0, 3},
    {8, 5, 5, 3, 1, 0, 2}, {5, 9, 5, 3, 1, 0, 2}, {5, 6, 8, 2, 1, 1, 2},
    {5, 6, 8, 2, 7, 7, 4}, {6, 8, 5, 1, 1, 0, 1},
};

static uint32_t hq3x_yuv(uint32_t p) {
  uint32_t r = p >> 24, g = (p >> 16) & 0xffu, b = (p >> 8) & 0xffu;
  uint32_t y = (uint32_t)(0.299 * r + 0.587 * g + 0.114 * b);
  uint32_t u = (uint32_t)(-0.169 * r - 0.331 * g + 0.5 * b) + 128;
  uint32_t v = (uint32_t)(0.5 * r - 0.419 * g - 0.081 * b) + 128;
  return y << 16 | u << 8 | v;
}

static bool hq3x_yuv_diff(uint32_t a, uint32_t b) {
  return abs((int)(a & 0xff0000u) - (int)(b & 0xff0000u)) > 0x300000 ||
         abs((int)(a & 0xff00u) - (int)(b & 0xff00u)) > 0x700 ||
         abs((int)(a & 0xffu) - (int)(b & 0xffu)) > 6;
}

static bool hq3x_diff(const uint32_t *w, const uint32_t *yuv, unsigned a, unsigned b) {
  return w[a] != w[b] && hq3x_yuv_diff(yuv[a], yuv[b]);
}

static uint32_t hq3x_interpolate(unsigned op, const uint32_t *w) {
  const struct hq3x_recipe r = hq3x_recipes[op];
  uint32_t result = w[5] & 0xffu;
  for (unsigned channel = 0; channel < 3; channel++) {
    unsigned shift = 24 - channel * 8;
    uint32_t sum = ((w[r.a] >> shift) & 0xffu) * r.wa + ((w[r.b] >> shift) & 0xffu) * r.wb +
                   ((w[r.c] >> shift) & 0xffu) * r.wc;
    result |= (sum >> r.shift) << shift;
  }
  return result;
}

static void render_hq3x(uint8_t *dst, const uint8_t *src, size_t src_stride, size_t sw, size_t sh) {
  size_t dst_stride = sw * 3 * 4;
  for (size_t y = 0; y < sh; y++)
    for (size_t x = 0; x < sw; x++) {
      ptrdiff_t px = (ptrdiff_t)x, py = (ptrdiff_t)y;
      uint32_t w[10], yuv[10];
      w[1] = fetch(src, src_stride, sw, sh, px - 1, py - 1);
      w[2] = fetch(src, src_stride, sw, sh, px, py - 1);
      w[3] = fetch(src, src_stride, sw, sh, px + 1, py - 1);
      w[4] = fetch(src, src_stride, sw, sh, px - 1, py);
      w[5] = fetch(src, src_stride, sw, sh, px, py);
      w[6] = fetch(src, src_stride, sw, sh, px + 1, py);
      w[7] = fetch(src, src_stride, sw, sh, px - 1, py + 1);
      w[8] = fetch(src, src_stride, sw, sh, px, py + 1);
      w[9] = fetch(src, src_stride, sw, sh, px + 1, py + 1);
      for (unsigned i = 1; i <= 9; i++)
        yuv[i] = hq3x_yuv(w[i]);
      unsigned pattern = 0, flag = 1;
      for (unsigned i = 1; i <= 9; i++) {
        if (i == 5)
          continue;
        if (hq3x_diff(w, yuv, 5, i))
          pattern |= flag;
        flag <<= 1;
      }
      unsigned same = (!hq3x_diff(w, yuv, 4, 2)) | (!hq3x_diff(w, yuv, 2, 6) << 1) |
                      (!hq3x_diff(w, yuv, 8, 4) << 2) | (!hq3x_diff(w, yuv, 6, 8) << 3);
      uint16_t row_index = hq3x_cross_maps[hq3x_pattern_maps[pattern]][same];
      uint64_t row = hq3x_rows[row_index];
      for (unsigned sub = 0; sub < 9; sub++) {
        unsigned op = (row >> (sub * 5)) & 31u;
        uint32_t p = hq3x_interpolate(op, w);
        store_rgba(dst + (y * 3 + sub / 3) * dst_stride + (x * 3 + sub % 3) * 4, p);
      }
    }
}

static uint8_t sample_game_alpha(const uint8_t *src, size_t stride, size_t w, size_t h, float u, float v,
                                 bool picture) {
  if (picture)
    return sample_alpha(src, stride, w, h, u, v);
  ptrdiff_t x = (ptrdiff_t)floorf(u * w + 0.005f), y = (ptrdiff_t)floorf(v * h + 0.005f);
  return fetch(src, stride, w, h, x, y) & 0xffu;
}

static float paper_fract(float x) {
  return x - floorf(x);
}

static float paper_hash(float x, float y) {
  x = paper_fract(x * 0.1031f);
  y = paper_fract(y * 0.1030f);
  float dot = x * (y + 33.33f) + y * (x + 33.33f);
  x += dot;
  y += dot;
  return paper_fract((x + y) * x);
}

static float paper_noise(float x, float y) {
  float ix = floorf(x), iy = floorf(y);
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3.0f - 2.0f * fx);
  fy = fy * fy * (3.0f - 2.0f * fy);
  float top = paper_hash(ix, iy) + (paper_hash(ix + 1, iy) - paper_hash(ix, iy)) * fx;
  float bottom = paper_hash(ix, iy + 1) + (paper_hash(ix + 1, iy + 1) - paper_hash(ix, iy + 1)) * fx;
  return top + (bottom - top) * fy;
}

static struct zrgb paper_surface(float x, float y) {
  float n = 0.2f * paper_noise(x / 90.0f, y / 90.0f) + 0.3f * paper_noise(x / 22.0f, y / 22.0f) +
            0.3f * paper_noise(x / 5.0f, y / 5.0f) + 0.2f * paper_hash(x, y);
  float fibre = fmaxf(smoothstep(0.7f, 0.95f, paper_noise(x / 2.0f + 17.0f, y / 14.0f + 17.0f)),
                      smoothstep(0.7f, 0.95f, paper_noise(x / 14.0f + 51.0f, y / 2.0f + 51.0f)));
  float level = 0.88f + 0.12f * n - 0.025f * fibre;
  return (struct zrgb){0.98f * level, 0.96f * level, 0.90f * level};
}

static float luma709(struct zrgb c) {
  return c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f;
}

static void render_lcd_paper(struct pocket_display_shader *s, uint8_t *dst, size_t dw, size_t dh,
                             const uint8_t *src, size_t src_stride, size_t iw, size_t ih, size_t sw,
                             size_t sh, bool picture) {
  float grid_x, grid_y;
  if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_SOFT) {
    grid_x = 0.3f;
    grid_y = 0.0f;
  } else if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_STRONG) {
    grid_x = 0.6f;
    grid_y = 1.0f;
  } else {
    grid_x = 0.45f;
    grid_y = 0.5f;
  }
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float v = (y + 0.5f) / dh;
    float pos_y = v * sh;
    for (size_t x = 0; x < dw; x++) {
      float u = (x + 0.5f) / dw;
      float pos_x = u * sw;
      float dx = fabsf(paper_fract(pos_x) - 0.5f), dy = fabsf(paper_fract(pos_y) - 0.5f);
      float x2 = fmaxf(dx, dy);
      x2 *= x2;
      float w = 48.0f * (x2 * x2 - 8.0f / 3.0f * x2 * x2 * x2);
      struct zrgb c = sample_game_rgb(src, src_stride, iw, ih, u, v, picture);
      float luma = luma709(c);
      c = zmix(c, (struct zrgb){luma, luma, luma}, 0.15f);
      float curve = w * w + (w - w * w) * grid_y;
      float amount = grid_x * clamp01(curve * 0.85f);
      c.r *= 1.0f - amount;
      c.g *= 1.0f - amount;
      c.b *= 1.0f - amount;
      struct zrgb paper = paper_surface(x + 0.5f, dh - y - 0.5f);
      luma = luma709(c);
      c.r += (paper.r * c.r - c.r) * luma;
      c.g += (paper.g * c.g - c.g) * luma;
      c.b += (paper.b * c.b - c.b) * luma;
      uint8_t alpha = sample_game_alpha(src, src_stride, iw, ih, u, v, picture);
      zstore(dst + y * dst_stride + x * 4, c, alpha);
    }
  }
}

static float unlit_through(const uint8_t *src, size_t stride, size_t iw, size_t ih, size_t sw, size_t sh,
                           float x, float y) {
  struct zrgb c = sample_linear_rgb(src, stride, iw, ih, x / sw, y / sh);
  return powf(c.r, 2.2f) * 0.2126f + powf(c.g, 2.2f) * 0.7152f + powf(c.b, 2.2f) * 0.0722f;
}

static void render_unlit(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                         size_t iw, size_t ih, size_t sw, size_t sh, bool picture) {
  const float backing[3] = {0.82f, 0.84f, 0.77f};
  float backing_linear[3];
  for (unsigned c = 0; c < 3; c++)
    backing_linear[c] = powf(backing[c], 2.2f);
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float v = (y + 0.5f) / dh;
    float pos_y = v * sh - 0.8f;
    for (size_t x = 0; x < dw; x++) {
      float u = (x + 0.5f) / dw;
      float pos_x = u * sw - 0.6f;
      float t = 0.25f *
                (unlit_through(src, src_stride, iw, ih, sw, sh, pos_x - 0.4f, pos_y - 0.4f) +
                 unlit_through(src, src_stride, iw, ih, sw, sh, pos_x + 0.4f, pos_y - 0.4f) +
                 unlit_through(src, src_stride, iw, ih, sw, sh, pos_x - 0.4f, pos_y + 0.4f) +
                 unlit_through(src, src_stride, iw, ih, sw, sh, pos_x + 0.4f, pos_y + 0.4f));
      struct zrgb c = sample_game_rgb(src, src_stride, iw, ih, u, v, picture);
      float channels[3] = {c.r, c.g, c.b};
      for (unsigned channel = 0; channel < 3; channel++) {
        float linear = powf(channels[channel], 2.2f) * backing_linear[channel] * (0.4f + 0.6f * t);
        channels[channel] = powf(linear, 1.0f / 2.2f);
      }
      struct zrgb result = {channels[0], channels[1], channels[2]};
      uint8_t alpha = sample_game_alpha(src, src_stride, iw, ih, u, v, picture);
      zstore(dst + y * dst_stride + x * 4, result, alpha);
    }
  }
}

static void render_grid_picture(struct pocket_display_shader *s, uint8_t *dst, size_t dw, size_t dh,
                                const uint8_t *src, size_t src_stride, size_t iw, size_t ih, size_t sw,
                                size_t sh) {
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float v = (y + 0.5f) / dh;
    unsigned line_phase = map_phase(y, sh, dh, s->config.mode == POCKET_DISPLAY_SHADER_LCD ? 3 : 2);
    for (size_t x = 0; x < dw; x++) {
      float u = (x + 0.5f) / dw;
      struct zrgb c = sample_linear_rgb(src, src_stride, iw, ih, u, v);
      bool darken = false;
      float level = 1.0f;
      if (s->config.mode == POCKET_DISPLAY_SHADER_LCD) {
        unsigned column_phase = map_phase(x, sw, dw, 3);
        darken = !(column_phase & 3) || !(line_phase & 3);
        if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_SOFT)
          level = 0.8f;
        else if (s->config.grid_strength == POCKET_DISPLAY_SHADER_GRID_STRONG)
          level = 0.5f;
        else
          level = 0.65f;
      } else {
        darken = !(line_phase & 1);
        level = 0.5f;
      }
      if (darken) {
        c.r *= level;
        c.g *= level;
        c.b *= level;
      }
      uint8_t alpha = sample_alpha(src, src_stride, iw, ih, u, v);
      zstore(dst + y * dst_stride + x * 4, c, alpha);
    }
  }
}

static void render_crt_picture(uint8_t *dst, size_t dw, size_t dh, const uint8_t *src, size_t src_stride,
                               size_t iw, size_t ih, size_t sh) {
  size_t dst_stride = dw * 4;
  for (size_t y = 0; y < dh; y++) {
    float v = (y + 0.5f) / dh;
    float distance = paper_fract(v * sh) - 0.5f;
    for (size_t x = 0; x < dw; x++) {
      float u = (x + 0.5f) / dw;
      struct zrgb c = sample_linear_rgb(src, src_stride, iw, ih, u, v);
      float channels[3] = {c.r, c.g, c.b};
      for (unsigned channel = 0; channel < 3; channel++) {
        float linear = powf(channels[channel], 2.2f);
        float width = 0.22f + 0.10f * linear;
        float beam = expf(-distance * distance / (2.0f * width * width));
        float masked = linear * beam * (x % 3 == channel ? 1.0f : 0.6f) * 1.5f;
        channels[channel] = powf(clamp01(masked), 1.0f / 2.2f);
      }
      struct zrgb result = {channels[0], channels[1], channels[2]};
      uint8_t alpha = sample_alpha(src, src_stride, iw, ih, u, v);
      zstore(dst + y * dst_stride + x * 4, result, alpha);
    }
  }
}

static enum pocket_display_shader_result
process_extended(struct pocket_display_shader *s, const void *src, size_t sw, size_t sh, size_t src_stride,
                 size_t src_row, size_t src_bytes, size_t dw, size_t dh, size_t dst_stride,
                 size_t dst_bytes, struct pocket_display_shader_frame *out) {
  enum pocket_display_shader_smoothing smoothing = s->config.smoothing;
  if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_OFF && s->config.mode == POCKET_DISPLAY_SHADER_EDGE_SMOOTH)
    smoothing = POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X;
  bool prescaled = s->config.mode == POCKET_DISPLAY_SHADER_LCD ||
                   s->config.mode == POCKET_DISPLAY_SHADER_SCANLINES;
  size_t whole_w = sw, whole_h = sh;
  if ((prescaled || smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBR ||
       smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ) &&
      !whole_size(sw, sh, dw, dh, &whole_w, &whole_h))
    return POCKET_DISPLAY_SHADER_INVALID_ARGUMENT;
  size_t smooth_w = sw, smooth_h = sh;
  bool valid = true;
  if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X)
    valid = scaled_size(sw, sh, 2, &smooth_w, &smooth_h);
  else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBR)
    valid = whole_size(sw, sh, dw, dh, &smooth_w, &smooth_h);
  else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ) {
    smooth_w = prescaled ? whole_w : dw;
    smooth_h = prescaled ? whole_h : dh;
    size_t stride, bytes;
    valid = frame_layout(smooth_w, smooth_h, &stride, &bytes);
  } else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX)
    valid = scaled_size(sw, sh, 3, &smooth_w, &smooth_h) && src_bytes <= SIZE_MAX / 4;
  else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR ||
           smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_CAS) {
    smooth_w = prescaled ? whole_w : dw;
    smooth_h = prescaled ? whole_h : dh;
    size_t stride, bytes;
    valid = frame_layout(smooth_w, smooth_h, &stride, &bytes);
  } else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X)
    valid = scaled_size(sw, sh, 3, &smooth_w, &smooth_h);
  size_t unlit_w = prescaled ? whole_w : dw, unlit_h = prescaled ? whole_h : dh;
  size_t check_stride, check_bytes;
  if (!valid || !frame_layout(unlit_w, unlit_h, &check_stride, &check_bytes) ||
      (prescaled && !frame_layout(whole_w, whole_h, &check_stride, &check_bytes)))
    return POCKET_DISPLAY_SHADER_INVALID_ARGUMENT;

  const uint8_t *input = src;
  size_t iw = sw, ih = sh, input_stride = src_stride;
  if (needs_color(s)) {
    uint8_t *color = grow(s->color, &s->color_capacity, src_bytes);
    if (!color)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    s->color = color;
    colorize(s, input, input_stride, sw, sh);
    input = color;
    input_stride = src_row;
  }
  if (smoothing != POCKET_DISPLAY_SHADER_SMOOTHING_OFF) {
    bool smoothed = false;
    if (s->smoothing_callback && (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ ||
                                  smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX ||
                                  smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR ||
                                  smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_CAS ||
                                  smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X)) {
      struct pocket_display_shader_frame accelerated = {0};
      if (s->smoothing_callback(s->smoothing_context, smoothing, input, sw, sh, input_stride, smooth_w, smooth_h,
                                &accelerated) &&
          accelerated.pixels && accelerated.width == smooth_w && accelerated.height == smooth_h &&
          accelerated.stride == smooth_w * 4) {
        input = accelerated.pixels;
        input_stride = accelerated.stride;
        smoothed = true;
      }
    }
    if (!smoothed) {
      uint8_t *work = reserve_work(s, 0, smooth_w, smooth_h);
      if (!work)
        return POCKET_DISPLAY_SHADER_NO_MEMORY;
      if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X)
        render_scale2x(work, input, input_stride, sw, sh);
      else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBR)
        render_xbr(work, smooth_w, smooth_h, input, input_stride, sw, sh);
      else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ)
        render_xbrz(work, smooth_w, smooth_h, input, input_stride, sw, sh);
      else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX) {
        if (!render_scalefx(s, work, input, input_stride, sw, sh))
          return POCKET_DISPLAY_SHADER_NO_MEMORY;
      } else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR)
        render_sharp_bilinear(work, smooth_w, smooth_h, input, input_stride, sw, sh);
      else if (smoothing == POCKET_DISPLAY_SHADER_SMOOTHING_CAS) {
        if (!render_cas(s, work, smooth_w, smooth_h, input, input_stride, sw, sh))
          return POCKET_DISPLAY_SHADER_NO_MEMORY;
      } else
        render_hq3x(work, input, input_stride, sw, sh);
      input = work;
      input_stride = smooth_w * 4;
    }
    iw = smooth_w;
    ih = smooth_h;
  }
  bool picture = smoothing != POCKET_DISPLAY_SHADER_SMOOTHING_OFF;
  if (s->config.unlit_screen) {
    uint8_t *work = reserve_work(s, 1, unlit_w, unlit_h);
    if (!work)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    render_unlit(work, unlit_w, unlit_h, input, input_stride, iw, ih, sw, sh, picture);
    input = work;
    input_stride = unlit_w * 4;
    iw = unlit_w;
    ih = unlit_h;
    picture = true;
  }
  uint8_t *pixels = grow(s->pixels, &s->pixel_capacity, dst_bytes);
  if (!pixels)
    return POCKET_DISPLAY_SHADER_NO_MEMORY;
  s->pixels = pixels;
  if (prescaled) {
    uint8_t *work = reserve_work(s, 2, whole_w, whole_h);
    if (!work)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    render_grid_picture(s, work, whole_w, whole_h, input, input_stride, iw, ih, sw, sh);
    resample_picture(pixels, dw, dh, work, whole_w * 4, whole_w, whole_h);
  } else if (s->config.mode == POCKET_DISPLAY_SHADER_LCD_PAPER) {
    render_lcd_paper(s, pixels, dw, dh, input, input_stride, iw, ih, sw, sh, picture);
  } else if (s->config.mode == POCKET_DISPLAY_SHADER_CRT) {
    render_crt_picture(pixels, dw, dh, input, input_stride, iw, ih, sh);
  } else {
    resample_picture(pixels, dw, dh, input, input_stride, iw, ih);
  }
  *out = (struct pocket_display_shader_frame){pixels, dw, dh, dst_stride};
  return POCKET_DISPLAY_SHADER_OK;
}

enum pocket_display_shader_result
pocket_display_shader_process(struct pocket_display_shader *s, const void *src, size_t sw, size_t sh,
                              size_t src_stride, size_t dw, size_t dh, struct pocket_display_shader_frame *out) {
  if (out)
    *out = (struct pocket_display_shader_frame){0};
  size_t src_row, src_bytes, dst_stride, dst_bytes;
  if (!s || !src || !out || !frame_layout(sw, sh, &src_row, &src_bytes) ||
      !frame_layout(dw, dh, &dst_stride, &dst_bytes) || src_stride < src_row ||
      (sh > 1 && src_stride > (SIZE_MAX - src_row) / (sh - 1)))
    return POCKET_DISPLAY_SHADER_INVALID_ARGUMENT;
  if (uses_extended_path(s))
    return process_extended(s, src, sw, sh, src_stride, src_row, src_bytes, dw, dh, dst_stride, dst_bytes, out);

  size_t map_count = dw + dh;
  size_t *map = grow(s->map, &s->map_capacity, map_count * sizeof *map);
  if (!map)
    return POCKET_DISPLAY_SHADER_NO_MEMORY;
  s->map = map;
  size_t sample_w = s->config.mode == POCKET_DISPLAY_SHADER_EDGE_SMOOTH ? sw * 2 : sw;
  size_t sample_h = s->config.mode == POCKET_DISPLAY_SHADER_EDGE_SMOOTH ? sh * 2 : sh;
  for (size_t x = 0; x < dw; x++)
    s->map[x] = map_pixel(x, sample_w, dw);
  for (size_t y = 0; y < dh; y++)
    s->map[dw + y] = map_pixel(y, sample_h, dh);

  if (s->config.mode == POCKET_DISPLAY_SHADER_CRT) {
    struct crt_axis *axis = grow(s->crt_axis, &s->crt_capacity, map_count * sizeof *axis);
    if (!axis)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    s->crt_axis = axis;
    prepare_crt_axis(s, sw, sh, dw, dh);
  }

  if (s->config.mode == POCKET_DISPLAY_SHADER_LCD || s->config.mode == POCKET_DISPLAY_SHADER_SCANLINES) {
    uint8_t *phase = grow(s->phase, &s->phase_capacity, map_count);
    if (!phase)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    s->phase = phase;
    unsigned parts = s->config.mode == POCKET_DISPLAY_SHADER_LCD ? 3 : 2;
    for (size_t x = 0; x < dw; x++)
      s->phase[x] = map_phase(x, sw, dw, parts);
    for (size_t y = 0; y < dh; y++)
      s->phase[dw + y] = map_phase(y, sh, dh, parts);
  }

  if (needs_color(s)) {
    uint8_t *color = grow(s->color, &s->color_capacity, src_bytes);
    if (!color)
      return POCKET_DISPLAY_SHADER_NO_MEMORY;
    s->color = color;
    colorize(s, src, src_stride, sw, sh);
    src = s->color;
    src_stride = src_row;
  }

  uint8_t *pixels = grow(s->pixels, &s->pixel_capacity, dst_bytes);
  if (!pixels)
    return POCKET_DISPLAY_SHADER_NO_MEMORY;
  s->pixels = pixels;
  render_frame(s, src, src_stride, sw, sh, dw, dh);
  *out = (struct pocket_display_shader_frame){s->pixels, dw, dh, dst_stride};
  return POCKET_DISPLAY_SHADER_OK;
}

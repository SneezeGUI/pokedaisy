/* GPL-3.0. Portable, output-space display effects over packed RGBA pixels. */
#ifndef POCKET_DISPLAY_SHADER_H
#define POCKET_DISPLAY_SHADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POCKET_DISPLAY_SHADER_MAX_DIMENSION 16384u

enum pocket_display_shader_mode {
  POCKET_DISPLAY_SHADER_NONE = 0,
  POCKET_DISPLAY_SHADER_LCD,
  POCKET_DISPLAY_SHADER_SCANLINES,
  POCKET_DISPLAY_SHADER_CRT,
  POCKET_DISPLAY_SHADER_GBA_COLOR,
  POCKET_DISPLAY_SHADER_EDGE_SMOOTH,
  POCKET_DISPLAY_SHADER_LCD_PAPER
};

enum pocket_display_shader_smoothing {
  POCKET_DISPLAY_SHADER_SMOOTHING_OFF = 0,
  POCKET_DISPLAY_SHADER_SMOOTHING_SCALE2X,
  POCKET_DISPLAY_SHADER_SMOOTHING_XBR,
  POCKET_DISPLAY_SHADER_SMOOTHING_XBRZ,
  POCKET_DISPLAY_SHADER_SMOOTHING_SCALEFX,
  POCKET_DISPLAY_SHADER_SMOOTHING_SHARP_BILINEAR,
  POCKET_DISPLAY_SHADER_SMOOTHING_CAS,
  POCKET_DISPLAY_SHADER_SMOOTHING_HQ3X
};

enum pocket_display_shader_grid_strength {
  /* Zero is MEDIUM so a zero-initialized extended config retains the original LCD appearance. */
  POCKET_DISPLAY_SHADER_GRID_MEDIUM = 0,
  POCKET_DISPLAY_SHADER_GRID_SOFT,
  POCKET_DISPLAY_SHADER_GRID_STRONG
};

/* Kept at its original size for source and ABI compatibility with existing callers. */
struct pocket_display_shader_config {
  enum pocket_display_shader_mode mode;
  /* Apply the GBA colour transform before the selected mode. GBA_COLOR never applies it twice. */
  bool gba_colors;
};

/* Independent passes run in Android order: GBA COLORS -> SMOOTHING -> UNLIT -> FILTER (mode).
 * EDGE_SMOOTH remains the legacy direct Scale2x mode; with any other extended pass enabled it
 * selects Scale2x when smoothing is OFF. GBA_COLOR and EDGE_SMOOTH are not additional filters.
 * XBR renders at the largest per-axis integer source multiple fitting the requested output.
 * XBRZ renders at the requested size, or that integer multiple for a prescaled LCD/scanline filter.
 * ScaleFX executes all five asset passes at a fixed 3x; Scale2x executes its fixed 2x algorithm.
 * SHARP_BILINEAR and CAS render at the requested size, or that integer multiple for a prescaled
 * LCD/scanline filter. Sharp-bilinear uses automatic integer prescale with fractional blends only
 * at source-texel boundaries. CAS bilinearly scales first, then sharpens with AMD's default
 * sharpness and the documented gamma-2.0 UNORM conversion. HQ3X executes its fixed 3x algorithm.
 * Intermediate pictures are linearly resampled only where Android's pass chain does so. */
struct pocket_display_shader_config_ex {
  enum pocket_display_shader_mode mode;
  bool gba_colors;
  enum pocket_display_shader_smoothing smoothing;
  bool unlit_screen;
  enum pocket_display_shader_grid_strength grid_strength;
};

/* pixels are R, G, B, A bytes, top row first. stride is bytes, not pixels. */
struct pocket_display_shader_frame {
  uint8_t *pixels;
  size_t width;
  size_t height;
  size_t stride;
};

enum pocket_display_shader_result {
  POCKET_DISPLAY_SHADER_OK = 0,
  POCKET_DISPLAY_SHADER_INVALID_ARGUMENT,
  POCKET_DISPLAY_SHADER_NO_MEMORY
};

struct pocket_display_shader;

/* Optional acceleration at the smoothing stage. The input has already had GBA colors applied.
 * On success, return true and provide a tightly packed frame owned by the callback until this process call returns.
 * Returning false, or returning an invalid frame, runs the complete existing CPU smoother instead. UNLIT and the
 * selected filter always run afterwards. The callback is never invoked for OFF, Scale2x, or XBR smoothing. */
typedef bool (*pocket_display_shader_smoothing_callback)(
    void *context, enum pocket_display_shader_smoothing smoothing, const void *src, size_t src_width,
    size_t src_height, size_t src_stride, size_t dst_width, size_t dst_height,
    struct pocket_display_shader_frame *out);

struct pocket_display_shader *pocket_display_shader_create(struct pocket_display_shader_config config);
struct pocket_display_shader *
pocket_display_shader_create_ex(struct pocket_display_shader_config_ex config);
void pocket_display_shader_destroy(struct pocket_display_shader *shader);
void pocket_display_shader_set_smoothing_callback(struct pocket_display_shader *shader,
                                                  pocket_display_shader_smoothing_callback callback, void *context);

/* Resize and render into storage owned by shader. The input is read synchronously and never retained.
 * src_stride includes any row padding. Output is tightly packed and has the requested dimensions.
 * On success, out remains valid until the next process call or destroy. On failure, out is zeroed.
 * Input must not overlap shader's current output. Rendering may upscale or downscale.
 * Extended modes reject an intermediate dimension above MAX_DIMENSION before reading input. */
enum pocket_display_shader_result
pocket_display_shader_process(struct pocket_display_shader *shader, const void *src, size_t src_width,
                              size_t src_height, size_t src_stride, size_t dst_width, size_t dst_height,
                              struct pocket_display_shader_frame *out);

#ifdef __cplusplus
}
#endif
#endif

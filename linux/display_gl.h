/* GPL-3.0. Isolated offscreen OpenGL display smoothing with a portable CPU fallback. */
#ifndef POCKET_DISPLAY_GL_H
#define POCKET_DISPLAY_GL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum pocket_display_gl_mode {
  POCKET_DISPLAY_GL_OFF = 0,
  POCKET_DISPLAY_GL_XBRZ,
  POCKET_DISPLAY_GL_SCALEFX,
  POCKET_DISPLAY_GL_SHARP_BILINEAR,
  POCKET_DISPLAY_GL_CAS,
  POCKET_DISPLAY_GL_HQ3X
};

enum pocket_display_gl_result {
  POCKET_DISPLAY_GL_OK_GPU = 0,
  POCKET_DISPLAY_GL_OK_CPU,
  POCKET_DISPLAY_GL_INVALID_ARGUMENT,
  POCKET_DISPLAY_GL_NO_MEMORY,
  POCKET_DISPLAY_GL_GPU_UNAVAILABLE
};

struct pocket_display_gl_frame {
  uint8_t *pixels;
  size_t width;
  size_t height;
  size_t stride;
};

struct pocket_display_gl;

/* Creation retains a usable CPU processor even when OpenGL initialization fails.
 * SDL_INIT_VIDEO must already be initialized by the caller to attempt OpenGL. */
struct pocket_display_gl *pocket_display_gl_create(enum pocket_display_gl_mode mode);
void pocket_display_gl_destroy(struct pocket_display_gl *gl);

/* Retry OpenGL initialization after a runtime failure. No SDL video calls are made for OFF. */
bool pocket_display_gl_retry(struct pocket_display_gl *gl);
bool pocket_display_gl_gpu_ready(const struct pocket_display_gl *gl);
const char *pocket_display_gl_renderer(const struct pocket_display_gl *gl);
const char *pocket_display_gl_last_error(const struct pocket_display_gl *gl);

/* Input and output pixels are R, G, B, A bytes, top row first. The source is read synchronously.
 * XBRZ, sharp-bilinear, and CAS render at the requested output size. ScaleFX and HQ3X run at 3x,
 * then perform the CPU reference's bilinear-RGB/nearest-alpha resample if another size was requested.
 * OK_CPU covers OFF, unavailable OpenGL, unsupported frame sizes, and runtime GL failures.
 * Output is owned by gl and remains valid until the next process call, retry, or destroy.
 * Input must not overlap the current output. */
enum pocket_display_gl_result
pocket_display_gl_process(struct pocket_display_gl *gl, const void *src, size_t src_width,
                          size_t src_height, size_t src_stride, size_t dst_width, size_t dst_height,
                          struct pocket_display_gl_frame *out);

/* GPU-only entry point for display_shader's smoothing callback. It never invokes the CPU processor: unavailable
 * OpenGL, frame limits, and runtime failures return GPU_UNAVAILABLE with a zeroed output. Allocation failure returns
 * NO_MEMORY. This lets the caller run its own complete CPU pipeline without recursive or partial smoothing. */
enum pocket_display_gl_result
pocket_display_gl_process_gpu(struct pocket_display_gl *gl, const void *src, size_t src_width,
                              size_t src_height, size_t src_stride, size_t dst_width, size_t dst_height,
                              struct pocket_display_gl_frame *out);

#ifdef POCKET_DISPLAY_GL_TEST
/* Deterministically selects the no-deletion cleanup branch; this does not simulate a GPU reset itself. */
void pocket_display_gl_test_simulate_context_loss(struct pocket_display_gl *gl);
void pocket_display_gl_test_fail_next_window_creation(void);
void pocket_display_gl_test_fail_next_draw(void);
#endif

#ifdef __cplusplus
}
#endif
#endif

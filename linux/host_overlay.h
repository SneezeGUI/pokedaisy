/* SDL-independent procedural game borders over packed RGBA pixels. */
#ifndef POCKET_HOST_OVERLAY_H
#define POCKET_HOST_OVERLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PD_HOST_OVERLAY_MAX_DIMENSION 16384u

enum pd_host_overlay_mode {
  PD_HOST_OVERLAY_OFF = 0,
  PD_HOST_OVERLAY_DAISY,
  PD_HOST_OVERLAY_BEZEL
};

struct pd_host_overlay_rect {
  size_t x, y, width, height;
};

/* pixels are straight-alpha R, G, B, A bytes, top row first. stride is bytes, including any row padding. */
struct pd_host_overlay_frame {
  uint8_t *pixels;
  size_t width, height, stride;
};

/* Centre the largest rounded, aspect-preserving source rectangle that fits the destination. */
bool pd_host_overlay_viewport(size_t source_width, size_t source_height, size_t destination_width,
                              size_t destination_height, struct pd_host_overlay_rect *out);

/* Composite in place, leaving the viewport, row padding and all memory outside the frame untouched. OFF is a no-op.
 * Every dimension is bounded; invalid modes, rectangles, strides and overflow-prone layouts are rejected. */
bool pd_host_overlay_composite(enum pd_host_overlay_mode mode, const struct pd_host_overlay_frame *destination,
                               struct pd_host_overlay_rect viewport);

#ifdef __cplusplus
}
#endif
#endif

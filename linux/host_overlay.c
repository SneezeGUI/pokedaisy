#include "host_overlay.h"

struct overlay_color {
  uint8_t r, g, b, a;
};

static bool valid_dimension(size_t value) { return value > 0 && value <= PD_HOST_OVERLAY_MAX_DIMENSION; }

static size_t rounded_ratio(size_t numerator, size_t denominator) {
  size_t value = (numerator + denominator / 2) / denominator;
  return value ? value : 1;
}

bool pd_host_overlay_viewport(size_t source_width, size_t source_height, size_t destination_width,
                              size_t destination_height, struct pd_host_overlay_rect *out) {
  if (!out)
    return false;
  *out = (struct pd_host_overlay_rect){0};
  if (!valid_dimension(source_width) || !valid_dimension(source_height) || !valid_dimension(destination_width) ||
      !valid_dimension(destination_height))
    return false;
  if (destination_width * source_height <= destination_height * source_width) {
    out->width = destination_width;
    out->height = rounded_ratio(source_height * destination_width, source_width);
    if (out->height > destination_height)
      out->height = destination_height;
  } else {
    out->height = destination_height;
    out->width = rounded_ratio(source_width * destination_height, source_height);
    if (out->width > destination_width)
      out->width = destination_width;
  }
  out->x = (destination_width - out->width) / 2;
  out->y = (destination_height - out->height) / 2;
  return true;
}

static bool valid_frame(const struct pd_host_overlay_frame *frame) {
  if (!frame || !frame->pixels || !valid_dimension(frame->width) || !valid_dimension(frame->height))
    return false;
  size_t row_bytes = frame->width * 4u;
  if (frame->stride < row_bytes)
    return false;
  return frame->height == 1 || frame->stride <= (SIZE_MAX - row_bytes) / (frame->height - 1);
}

static bool valid_viewport(const struct pd_host_overlay_frame *frame, struct pd_host_overlay_rect viewport) {
  if (!viewport.width || !viewport.height || viewport.x > frame->width || viewport.y > frame->height)
    return false;
  return viewport.width <= frame->width - viewport.x && viewport.height <= frame->height - viewport.y;
}

static size_t border_distance(size_t x, size_t y, struct pd_host_overlay_rect viewport) {
  size_t dx = 0, dy = 0;
  if (x < viewport.x)
    dx = viewport.x - x;
  else if (x >= viewport.x + viewport.width)
    dx = x - (viewport.x + viewport.width) + 1;
  if (y < viewport.y)
    dy = viewport.y - y;
  else if (y >= viewport.y + viewport.height)
    dy = y - (viewport.y + viewport.height) + 1;
  return dx > dy ? dx : dy;
}

static struct overlay_color bezel_pixel(size_t x, size_t y, const struct pd_host_overlay_frame *frame,
                                        struct pd_host_overlay_rect viewport) {
  size_t shortest = frame->width < frame->height ? frame->width : frame->height;
  size_t line = shortest / 270u;
  if (!line)
    line = 1;
  size_t distance = border_distance(x, y, viewport);
  if (distance <= line)
    return (struct overlay_color){202, 164, 94, 255};
  if (distance <= line * 2u)
    return (struct overlay_color){57, 66, 74, 245};
  if ((x + y * 3u) % 32u == 0)
    return (struct overlay_color){25, 32, 43, 224};
  return (struct overlay_color){18, 24, 34, 224};
}

static int absolute(int value) { return value < 0 ? -value : value; }

static bool inside_ellipse(int x, int y, int radius_x, int radius_y) {
  return x * x * radius_y * radius_y + y * y * radius_x * radius_x <=
         radius_x * radius_x * radius_y * radius_y;
}

static struct overlay_color daisy_pixel(size_t x, size_t y, const struct pd_host_overlay_frame *frame) {
  size_t shortest = frame->width < frame->height ? frame->width : frame->height;
  int cell = (int)(shortest / 5u);
  if (cell < 24)
    cell = 24;
  if (cell > 180)
    cell = 180;
  int local_x = (int)(x % (size_t)cell), local_y = (int)(y % (size_t)cell);
  int centre = cell / 2, dx = local_x - centre, dy = local_y - centre;
  int radius = cell / 4;
  struct overlay_color color = (struct overlay_color){22, 44, 41, 248};
  if (((x / 6u + y / 6u) & 1u) != 0)
    color = (struct overlay_color){26, 49, 45, 248};

  if (dy > radius / 3) {
    int stem_x = dy / (radius * 3);
    int stem_half_width = radius / 8;
    if (stem_half_width < 1)
      stem_half_width = 1;
    if (absolute(dx - stem_x) <= stem_half_width)
      color = (struct overlay_color){83, 133, 83, 250};
    int leaf_y = radius + radius / 3;
    int leaf_radius_x = radius / 2, leaf_radius_y = radius / 4;
    if (leaf_radius_y < 1)
      leaf_radius_y = 1;
    if (inside_ellipse(dx - radius / 2, dy - leaf_y, leaf_radius_x, leaf_radius_y) ||
        inside_ellipse(dx + radius / 2, dy - leaf_y, leaf_radius_x, leaf_radius_y))
      color = (struct overlay_color){102, 151, 91, 250};
  }

  static const signed char directions[8][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0},
                                                {1, -1}, {1, 1}, {-1, 1}, {-1, -1}};
  int orbit = radius * 3 / 5;
  int petal_radius = radius * 2 / 5;
  if (petal_radius < 1)
    petal_radius = 1;
  for (size_t i = 0; i < sizeof directions / sizeof directions[0]; i++) {
    int offset_x = directions[i][0], offset_y = directions[i][1];
    if (i >= 4) {
      offset_x = offset_x * orbit * 3 / 4;
      offset_y = offset_y * orbit * 3 / 4;
    } else {
      offset_x *= orbit;
      offset_y *= orbit;
    }
    if (inside_ellipse(dx - offset_x, dy - offset_y, petal_radius, petal_radius))
      color = (struct overlay_color){244, 238, 211, 255};
  }
  int centre_radius = radius / 3;
  if (centre_radius < 1)
    centre_radius = 1;
  if (inside_ellipse(dx, dy, centre_radius, centre_radius))
    color = (struct overlay_color){238, 181, 69, 255};
  return color;
}

static unsigned blend_channel(unsigned source, unsigned destination, unsigned source_alpha,
                              unsigned destination_alpha, unsigned output_alpha) {
  unsigned numerator = source * source_alpha * 255u + destination * destination_alpha * (255u - source_alpha);
  return (numerator + output_alpha / 2u) / output_alpha;
}

static void composite_pixel(uint8_t *destination, struct overlay_color source) {
  if (!source.a)
    return;
  if (source.a == 255) {
    destination[0] = source.r;
    destination[1] = source.g;
    destination[2] = source.b;
    destination[3] = 255;
    return;
  }
  unsigned output_alpha = (unsigned)source.a * 255u + (unsigned)destination[3] * (255u - source.a);
  destination[0] = (uint8_t)blend_channel(source.r, destination[0], source.a, destination[3], output_alpha);
  destination[1] = (uint8_t)blend_channel(source.g, destination[1], source.a, destination[3], output_alpha);
  destination[2] = (uint8_t)blend_channel(source.b, destination[2], source.a, destination[3], output_alpha);
  destination[3] = (uint8_t)((output_alpha + 127u) / 255u);
}

static void composite_span(enum pd_host_overlay_mode mode, const struct pd_host_overlay_frame *frame,
                           struct pd_host_overlay_rect viewport, size_t y, size_t begin, size_t end) {
  uint8_t *row = frame->pixels + y * frame->stride;
  for (size_t x = begin; x < end; x++) {
    struct overlay_color color = mode == PD_HOST_OVERLAY_DAISY ? daisy_pixel(x, y, frame)
                                                               : bezel_pixel(x, y, frame, viewport);
    composite_pixel(row + x * 4u, color);
  }
}

bool pd_host_overlay_composite(enum pd_host_overlay_mode mode, const struct pd_host_overlay_frame *destination,
                               struct pd_host_overlay_rect viewport) {
  if (mode < PD_HOST_OVERLAY_OFF || mode > PD_HOST_OVERLAY_BEZEL || !valid_frame(destination) ||
      !valid_viewport(destination, viewport))
    return false;
  if (mode == PD_HOST_OVERLAY_OFF)
    return true;
  size_t viewport_bottom = viewport.y + viewport.height;
  size_t viewport_right = viewport.x + viewport.width;
  for (size_t y = 0; y < viewport.y; y++)
    composite_span(mode, destination, viewport, y, 0, destination->width);
  for (size_t y = viewport.y; y < viewport_bottom; y++) {
    composite_span(mode, destination, viewport, y, 0, viewport.x);
    composite_span(mode, destination, viewport, y, viewport_right, destination->width);
  }
  for (size_t y = viewport_bottom; y < destination->height; y++)
    composite_span(mode, destination, viewport, y, 0, destination->width);
  return true;
}

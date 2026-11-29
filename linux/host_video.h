/* SDL-independent video layout, playback pacing and performance policy for the Linux host. */
#ifndef POCKET_HOST_VIDEO_H
#define POCKET_HOST_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PD_VIDEO_NS_PER_SECOND UINT64_C(1000000000)
#define PD_VIDEO_METRICS_WINDOW_NS (2 * PD_VIDEO_NS_PER_SECOND)
#define PD_VIDEO_MAX_FF_BATCH 64u
#define PD_VIDEO_VSYNC_PROBE_FRAMES 120u
#define PD_VIDEO_DEFAULT_OUTPUT_PRESET 1u

enum pd_video_scale_mode {
  PD_VIDEO_SCALE_FIT = 0,
  PD_VIDEO_SCALE_ORIGINAL,
  PD_VIDEO_SCALE_INTEGER,
  PD_VIDEO_SCALE_STRETCH
};

enum pd_video_scale_quality {
  PD_VIDEO_SCALE_QUALITY_NEAREST = 0,
  PD_VIDEO_SCALE_QUALITY_LINEAR
};

struct pd_video_rect {
  int x, y, w, h;
};

/* FIT preserves aspect at any scale. ORIGINAL is centred at 1:1 and may crop. INTEGER uses the largest whole scale;
 * when the source is larger than the output it falls back to FIT rather than cropping. STRETCH fills the output. */
bool pd_video_destination(int source_w, int source_h, int output_w, int output_h, enum pd_video_scale_mode mode,
                          struct pd_video_rect *out);
/* Values accepted by SDL_HINT_RENDER_SCALE_QUALITY, without requiring SDL at compile time. */
const char *pd_video_scale_quality_name(enum pd_video_scale_quality quality);

struct pd_video_output_preset {
  const char *id;
  const char *label;
  unsigned width, height, refresh_hz;
};

/* Immutable data; the default remains the preferred 1920x1080 at 60 Hz preset. */
const struct pd_video_output_preset *pd_video_output_presets(size_t *count);
const struct pd_video_output_preset *pd_video_default_output(void);

enum pd_video_game_speed_index {
  PD_VIDEO_GAME_0_25X = 0,
  PD_VIDEO_GAME_0_5X,
  PD_VIDEO_GAME_1X,
  PD_VIDEO_GAME_1_5X,
  PD_VIDEO_GAME_2X,
  PD_VIDEO_GAME_3X,
  PD_VIDEO_GAME_4X,
  PD_VIDEO_GAME_SPEED_COUNT
};

enum pd_video_ff_speed_index {
  PD_VIDEO_FF_1_5X = 0,
  PD_VIDEO_FF_2X,
  PD_VIDEO_FF_3X,
  PD_VIDEO_FF_4X,
  PD_VIDEO_FF_5X,
  PD_VIDEO_FF_6X,
  PD_VIDEO_FF_8X,
  PD_VIDEO_FF_10X,
  PD_VIDEO_FF_MAX,
  PD_VIDEO_FF_SPEED_COUNT
};

struct pd_video_speed_option {
  const char *label;
  unsigned numerator, denominator;
  bool unlimited;
};

const struct pd_video_speed_option *pd_video_game_speeds(size_t *count);
const struct pd_video_speed_option *pd_video_ff_speeds(size_t *count);
/* Zero denotes an invalid or unlimited option. */
double pd_video_multiplier(const struct pd_video_speed_option *option);
double pd_video_target_fps(double core_fps, double multiplier);
uint64_t pd_video_fps_period_ns(double fps);

/* Exact fractional batching: 3/2 alternates 1, 2, 1, 2 core runs. remainder is caller-owned and starts at zero. */
unsigned pd_video_next_batch(const struct pd_video_speed_option *option, unsigned *remainder);
/* MAX has no speed cap; cap only bounds one presentation's batch. Unknown core cost starts conservatively at two. */
unsigned pd_video_max_ff_batch(double core_fps, uint64_t core_cost_ns, uint64_t other_work_ns, unsigned cap);

enum pd_video_pacing_mode {
  PD_VIDEO_PACING_TIMER = 0,
  PD_VIDEO_PACING_VSYNC
};

struct pd_video_pacing_choice {
  enum pd_video_pacing_mode mode;
  double display_hz;
  double frame_hz;
  unsigned refreshes_per_frame;
};

/* display_hz must come from the display containing the window, not a preset or display zero. A 58-62 Hz core can use
 * a 58-62 Hz display directly. Higher refreshes need a near-integer multiple of at least two; everything else timers. */
struct pd_video_pacing_choice pd_video_select_pacing(double core_fps, double display_hz, bool vsync_available);

struct pd_video_frame_plan {
  unsigned emulated_frames;
  unsigned presented_frames;
  unsigned refreshes_per_present;
  uint64_t period_ns;
  uint64_t deadline_ns;
  uint64_t sleep_ns;
  bool unlimited;
};

struct pd_video_frame_sample {
  uint64_t elapsed_ns;
  uint64_t intentional_sleep_ns;
  uint64_t core_work_ns;
  uint64_t present_work_ns;
  unsigned emulated_frames;
  unsigned presented_frames;
};

struct pd_video_metrics {
  uint64_t elapsed_ns;
  uint64_t work_ns;
  uint64_t intentional_sleep_ns;
  uint64_t core_work_ns;
  uint64_t present_work_ns;
  uint64_t worst_work_ns;
  uint64_t emulated_frames;
  uint64_t presented_frames;
  uint64_t samples;
  uint64_t late_frames;
  double emulated_fps;
  double presented_fps;
  double average_work_ms;
  double average_core_work_ms;
  double average_present_work_ms;
  double worst_work_ms;
};

/* Caller-owned state; no mutable global or hidden clock. Treat fields as read-only and use the functions below. */
struct pd_host_video {
  double core_fps;
  double display_hz;
  bool vsync_available;
  bool vsync_failed;
  bool paused;
  bool fast_forward;
  size_t game_speed;
  size_t ff_speed;
  struct pd_video_pacing_choice pacing;
  uint64_t next_deadline_ns;
  unsigned ff_remainder;
  uint64_t last_core_cost_ns;
  uint64_t last_present_cost_ns;
  uint64_t probe_interval_sum_ns;
  unsigned probe_frames;
  struct pd_video_metrics metrics;
};

bool pd_host_video_init(struct pd_host_video *video, double core_fps, double display_hz, bool vsync_available,
                        uint64_t now_ns);
/* Core AV changes and display changes rebase the next deadline instead of carrying a period from the old timing. */
bool pd_host_video_set_core_fps(struct pd_host_video *video, double core_fps, uint64_t now_ns);
void pd_host_video_set_display(struct pd_host_video *video, double display_hz, bool vsync_available,
                               uint64_t now_ns);
bool pd_host_video_set_game_speed(struct pd_host_video *video, size_t index, uint64_t now_ns);
bool pd_host_video_set_ff_speed(struct pd_host_video *video, size_t index, uint64_t now_ns);
void pd_host_video_set_fast_forward(struct pd_host_video *video, bool enabled, uint64_t now_ns);
void pd_host_video_set_paused(struct pd_host_video *video, bool paused, uint64_t now_ns);
/* Renderer policy, independent of its current switch state: AUTO uses vsync for 1x and capped FF, not faster game speeds
 * or MAX. The host separately tracks renderer support and applies changes only between emulation/presentation cycles. */
bool pd_host_video_vsync_wanted(const struct pd_host_video *video);

/* Call before each cycle and perform sleep_ns outside the module. Normal speed changes alter cycle frequency; capped FF
 * instead batches core runs at the base presentation rate. MAX and vsync never request an additional timer sleep. */
struct pd_video_frame_plan pd_host_video_plan(struct pd_host_video *video, uint64_t now_ns);
/* Record actual work after the cycle. elapsed_ns includes timer and present pacing waits in intentional_sleep_ns; work
 * and lateness subtract them. Metrics cover tumbling two-second windows, with the first sample after a full window
 * starting the next one. Paused calls are ignored. FF core_work_ns is the whole batch's cost; the latest core/present
 * costs survive window boundaries and feed the next MAX batch estimate. */
void pd_host_video_record(struct pd_host_video *video, const struct pd_video_frame_sample *sample);
struct pd_video_metrics pd_host_video_metrics_snapshot(const struct pd_host_video *video);
void pd_host_video_metrics_reset(struct pd_host_video *video);
/* Detect a renderer that claims vsync but does not wait. Returns true on the sample that switches to timer pacing. */
bool pd_host_video_note_present_interval(struct pd_host_video *video, uint64_t interval_ns, uint64_t now_ns);

#ifdef __cplusplus
}
#endif
#endif

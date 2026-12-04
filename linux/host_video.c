#include "host_video.h"

#include <limits.h>
#include <string.h>

#define PD_VIDEO_MAX_FPS 1000000000.0
#define PD_VIDEO_MAX_CATCHUP_NS UINT64_C(100000000)

static const struct pd_video_output_preset outputPresets[] = {
    {"720p60", "1280 x 720 @ 60 Hz", 1280, 720, 60},
    {"1080p60", "1920 x 1080 @ 60 Hz", 1920, 1080, 60},
    {"1440p60", "2560 x 1440 @ 60 Hz", 2560, 1440, 60},
    {"2160p60", "3840 x 2160 @ 60 Hz", 3840, 2160, 60},
};

static const struct pd_video_speed_option gameSpeeds[PD_VIDEO_GAME_SPEED_COUNT] = {
    {"0.25x", 1, 4, false}, {"0.5x", 1, 2, false}, {"1x", 1, 1, false}, {"1.5x", 3, 2, false},
    {"2x", 2, 1, false},    {"3x", 3, 1, false},   {"4x", 4, 1, false},
};

static const struct pd_video_speed_option ffSpeeds[PD_VIDEO_FF_SPEED_COUNT] = {
    {"1.5x", 3, 2, false}, {"2x", 2, 1, false}, {"3x", 3, 1, false}, {"4x", 4, 1, false}, {"5x", 5, 1, false},
    {"6x", 6, 1, false},   {"8x", 8, 1, false}, {"10x", 10, 1, false}, {"MAX", 0, 0, true},
};

static bool valid_fps(double fps) { return fps > 0.0 && fps <= PD_VIDEO_MAX_FPS; }

static int rounded_ratio(int64_t numerator, int64_t denominator) {
  int64_t value = (numerator + denominator / 2) / denominator;
  if (value < 1)
    return 1;
  return value > INT_MAX ? INT_MAX : (int)value;
}

bool pd_video_destination(int source_w, int source_h, int output_w, int output_h, enum pd_video_scale_mode mode,
                          struct pd_video_rect *out) {
  if (!out)
    return false;
  *out = (struct pd_video_rect){0};
  if (source_w <= 0 || source_h <= 0 || output_w <= 0 || output_h <= 0 || mode < PD_VIDEO_SCALE_FIT ||
      mode > PD_VIDEO_SCALE_STRETCH)
    return false;
  if (mode == PD_VIDEO_SCALE_STRETCH) {
    *out = (struct pd_video_rect){0, 0, output_w, output_h};
    return true;
  }
  if (mode == PD_VIDEO_SCALE_ORIGINAL) {
    *out = (struct pd_video_rect){(output_w - source_w) / 2, (output_h - source_h) / 2, source_w, source_h};
    return true;
  }
  if (mode == PD_VIDEO_SCALE_INTEGER) {
    int sx = output_w / source_w, sy = output_h / source_h;
    int scale = sx < sy ? sx : sy;
    if (scale >= 1) {
      int w = source_w * scale, h = source_h * scale;
      *out = (struct pd_video_rect){(output_w - w) / 2, (output_h - h) / 2, w, h};
      return true;
    }
  }
  if ((int64_t)output_w * source_h <= (int64_t)output_h * source_w) {
    out->w = output_w;
    out->h = rounded_ratio((int64_t)source_h * output_w, source_w);
    if (out->h > output_h)
      out->h = output_h;
  } else {
    out->h = output_h;
    out->w = rounded_ratio((int64_t)source_w * output_h, source_h);
    if (out->w > output_w)
      out->w = output_w;
  }
  out->x = (output_w - out->w) / 2;
  out->y = (output_h - out->h) / 2;
  return true;
}

const char *pd_video_scale_quality_name(enum pd_video_scale_quality quality) {
  if (quality == PD_VIDEO_SCALE_QUALITY_NEAREST)
    return "nearest";
  if (quality == PD_VIDEO_SCALE_QUALITY_LINEAR)
    return "linear";
  return NULL;
}

const struct pd_video_output_preset *pd_video_output_presets(size_t *count) {
  if (count)
    *count = sizeof outputPresets / sizeof outputPresets[0];
  return outputPresets;
}

const struct pd_video_output_preset *pd_video_default_output(void) {
  return &outputPresets[PD_VIDEO_DEFAULT_OUTPUT_PRESET];
}

const struct pd_video_speed_option *pd_video_game_speeds(size_t *count) {
  if (count)
    *count = PD_VIDEO_GAME_SPEED_COUNT;
  return gameSpeeds;
}

const struct pd_video_speed_option *pd_video_ff_speeds(size_t *count) {
  if (count)
    *count = PD_VIDEO_FF_SPEED_COUNT;
  return ffSpeeds;
}

double pd_video_multiplier(const struct pd_video_speed_option *option) {
  if (!option || option->unlimited || !option->denominator)
    return 0.0;
  return option->numerator / (double)option->denominator;
}

double pd_video_target_fps(double core_fps, double multiplier) {
  double target = core_fps * multiplier;
  return valid_fps(core_fps) && multiplier > 0.0 && valid_fps(target) ? target : 0.0;
}

uint64_t pd_video_fps_period_ns(double fps) {
  if (!valid_fps(fps))
    return 0;
  double period = PD_VIDEO_NS_PER_SECOND / fps;
  return period >= 1.0 && period <= (double)UINT64_MAX ? (uint64_t)(period + 0.5) : 0;
}

unsigned pd_video_next_batch(const struct pd_video_speed_option *option, unsigned *remainder) {
  if (!option || !remainder || option->unlimited || !option->denominator)
    return 0;
  unsigned accumulated = *remainder + option->numerator;
  *remainder = accumulated % option->denominator;
  return accumulated / option->denominator;
}

unsigned pd_video_max_ff_batch(double core_fps, uint64_t core_cost_ns, uint64_t other_work_ns, unsigned cap) {
  uint64_t budget = pd_video_fps_period_ns(core_fps);
  if (!budget || !cap)
    return 0;
  if (!core_cost_ns)
    return cap < 2 ? cap : 2;
  uint64_t available = budget > other_work_ns ? budget - other_work_ns : 0;
  uint64_t runs = available / core_cost_ns;
  if (runs < 1)
    return 1;
  return runs > cap ? cap : (unsigned)runs;
}

struct pd_video_pacing_choice pd_video_select_pacing(double core_fps, double display_hz, bool vsync_available) {
  struct pd_video_pacing_choice choice = {PD_VIDEO_PACING_TIMER, valid_fps(display_hz) ? display_hz : 0.0,
                                         core_fps, 0};
  if (!valid_fps(core_fps) || !valid_fps(display_hz) || !vsync_available || core_fps < 58.0 || core_fps > 62.0)
    return choice;
  if (display_hz >= 58.0 && display_hz <= 62.0) {
    choice.mode = PD_VIDEO_PACING_VSYNC;
    choice.frame_hz = display_hz;
    choice.refreshes_per_frame = 1;
    return choice;
  }
  if (display_hz <= 62.0)
    return choice;
  double ratio = display_hz / core_fps;
  unsigned nearest = (unsigned)(ratio + 0.5);
  if (nearest < 2)
    return choice;
  double difference = ratio - nearest;
  if (difference < 0.0)
    difference = -difference;
  if (difference > nearest * 0.01)
    return choice;
  choice.mode = PD_VIDEO_PACING_VSYNC;
  choice.frame_hz = display_hz / nearest;
  choice.refreshes_per_frame = nearest;
  return choice;
}

static uint64_t add_saturated(uint64_t a, uint64_t b) { return UINT64_MAX - a < b ? UINT64_MAX : a + b; }

static double state_frame_hz(const struct pd_host_video *video) {
  if (video->pacing.mode == PD_VIDEO_PACING_VSYNC)
    return video->pacing.frame_hz;
  if (video->fast_forward)
    return video->core_fps;
  const struct pd_video_speed_option *speed = &gameSpeeds[video->game_speed];
  return pd_video_target_fps(video->core_fps, pd_video_multiplier(speed));
}

static void reconfigure(struct pd_host_video *video, uint64_t now_ns) {
  bool presentation_at_base_rate = video->fast_forward ? video->ff_speed != PD_VIDEO_FF_MAX
                                                       : video->game_speed == PD_VIDEO_GAME_1X;
  video->pacing = pd_video_select_pacing(video->core_fps, video->display_hz,
                                         video->vsync_available && !video->vsync_failed && presentation_at_base_rate);
  video->next_deadline_ns = now_ns;
  video->probe_interval_sum_ns = 0;
  video->probe_frames = 0;
}

bool pd_host_video_init(struct pd_host_video *video, double core_fps, double display_hz, bool vsync_available,
                        uint64_t now_ns) {
  if (!video)
    return false;
  memset(video, 0, sizeof *video);
  if (!pd_video_fps_period_ns(core_fps))
    return false;
  video->core_fps = core_fps;
  video->display_hz = valid_fps(display_hz) ? display_hz : 0.0;
  video->vsync_available = vsync_available;
  video->game_speed = PD_VIDEO_GAME_1X;
  video->ff_speed = PD_VIDEO_FF_2X;
  reconfigure(video, now_ns);
  return true;
}

bool pd_host_video_set_core_fps(struct pd_host_video *video, double core_fps, uint64_t now_ns) {
  if (!video || !pd_video_fps_period_ns(core_fps) ||
      !pd_video_fps_period_ns(pd_video_target_fps(core_fps, pd_video_multiplier(&gameSpeeds[video->game_speed]))))
    return false;
  video->core_fps = core_fps;
  reconfigure(video, now_ns);
  return true;
}

void pd_host_video_set_display(struct pd_host_video *video, double display_hz, bool vsync_available,
                               uint64_t now_ns) {
  if (!video)
    return;
  video->display_hz = valid_fps(display_hz) ? display_hz : 0.0;
  video->vsync_available = vsync_available;
  video->vsync_failed = false;
  reconfigure(video, now_ns);
}

bool pd_host_video_set_game_speed(struct pd_host_video *video, size_t index, uint64_t now_ns) {
  if (!video || index >= PD_VIDEO_GAME_SPEED_COUNT ||
      !pd_video_fps_period_ns(pd_video_target_fps(video->core_fps, pd_video_multiplier(&gameSpeeds[index]))))
    return false;
  if (video->game_speed == index)
    return true;
  video->game_speed = index;
  reconfigure(video, now_ns);
  return true;
}

bool pd_host_video_set_ff_speed(struct pd_host_video *video, size_t index, uint64_t now_ns) {
  if (!video || index >= PD_VIDEO_FF_SPEED_COUNT)
    return false;
  if (video->ff_speed == index)
    return true;
  video->ff_speed = index;
  video->ff_remainder = 0;
  reconfigure(video, now_ns);
  return true;
}

void pd_host_video_set_fast_forward(struct pd_host_video *video, bool enabled, uint64_t now_ns) {
  if (!video || video->fast_forward == enabled)
    return;
  video->fast_forward = enabled;
  video->ff_remainder = 0;
  reconfigure(video, now_ns);
}

void pd_host_video_set_paused(struct pd_host_video *video, bool paused, uint64_t now_ns) {
  if (!video || video->paused == paused)
    return;
  video->paused = paused;
  video->next_deadline_ns = now_ns;
  video->probe_interval_sum_ns = 0;
  video->probe_frames = 0;
}

bool pd_host_video_vsync_wanted(const struct pd_host_video *video) {
  if (!video)
    return false;
  return video->fast_forward ? video->ff_speed != PD_VIDEO_FF_MAX : video->game_speed == PD_VIDEO_GAME_1X;
}

struct pd_video_frame_plan pd_host_video_plan(struct pd_host_video *video, uint64_t now_ns) {
  struct pd_video_frame_plan plan = {0};
  if (!video || video->paused)
    return plan;
  plan.presented_frames = 1;
  plan.refreshes_per_present = video->pacing.refreshes_per_frame;
  plan.unlimited = video->fast_forward && video->ff_speed == PD_VIDEO_FF_MAX;
  if (!video->fast_forward)
    plan.emulated_frames = 1;
  else if (plan.unlimited)
    plan.emulated_frames = pd_video_max_ff_batch(video->core_fps, video->last_core_cost_ns,
                                                 video->last_present_cost_ns, PD_VIDEO_MAX_FF_BATCH);
  else
    plan.emulated_frames = pd_video_next_batch(&ffSpeeds[video->ff_speed], &video->ff_remainder);
  if (!plan.unlimited)
    plan.period_ns = pd_video_fps_period_ns(state_frame_hz(video));
  if (video->pacing.mode == PD_VIDEO_PACING_VSYNC || !plan.period_ns) {
    video->next_deadline_ns = now_ns;
    return plan;
  }
  uint64_t deadline = video->next_deadline_ns;
  if (now_ns >= deadline && now_ns - deadline > PD_VIDEO_MAX_CATCHUP_NS)
    deadline = now_ns;
  plan.deadline_ns = deadline;
  if (now_ns < deadline)
    plan.sleep_ns = deadline - now_ns;
  video->next_deadline_ns = UINT64_MAX - deadline < plan.period_ns ? UINT64_MAX : deadline + plan.period_ns;
  return plan;
}

static void update_derived_metrics(struct pd_video_metrics *metrics) {
  if (metrics->elapsed_ns) {
    metrics->emulated_fps = (double)metrics->emulated_frames * PD_VIDEO_NS_PER_SECOND / metrics->elapsed_ns;
    metrics->presented_fps = (double)metrics->presented_frames * PD_VIDEO_NS_PER_SECOND / metrics->elapsed_ns;
  } else {
    metrics->emulated_fps = 0.0;
    metrics->presented_fps = 0.0;
  }
  double divisor = metrics->samples ? (double)metrics->samples * 1000000.0 : 1.0;
  metrics->average_work_ms = metrics->samples ? metrics->work_ns / divisor : 0.0;
  metrics->average_core_work_ms = metrics->samples ? metrics->core_work_ns / divisor : 0.0;
  metrics->average_present_work_ms = metrics->samples ? metrics->present_work_ns / divisor : 0.0;
  metrics->worst_work_ms = metrics->worst_work_ns / 1000000.0;
}

void pd_host_video_record(struct pd_host_video *video, const struct pd_video_frame_sample *sample) {
  if (!video || !sample || video->paused)
    return;
  struct pd_video_metrics *metrics = &video->metrics;
  if (metrics->elapsed_ns >= PD_VIDEO_METRICS_WINDOW_NS)
    memset(metrics, 0, sizeof *metrics);
  uint64_t sleep_ns = sample->intentional_sleep_ns > sample->elapsed_ns ? sample->elapsed_ns
                                                                        : sample->intentional_sleep_ns;
  uint64_t work_ns = sample->elapsed_ns - sleep_ns;
  metrics->elapsed_ns = add_saturated(metrics->elapsed_ns, sample->elapsed_ns);
  metrics->work_ns = add_saturated(metrics->work_ns, work_ns);
  metrics->intentional_sleep_ns = add_saturated(metrics->intentional_sleep_ns, sleep_ns);
  metrics->core_work_ns = add_saturated(metrics->core_work_ns, sample->core_work_ns);
  metrics->present_work_ns = add_saturated(metrics->present_work_ns, sample->present_work_ns);
  metrics->emulated_frames = add_saturated(metrics->emulated_frames, sample->emulated_frames);
  metrics->presented_frames = add_saturated(metrics->presented_frames, sample->presented_frames);
  metrics->samples = add_saturated(metrics->samples, 1);
  if (work_ns > metrics->worst_work_ns)
    metrics->worst_work_ns = work_ns;
  uint64_t budget = pd_video_fps_period_ns(video->fast_forward ? video->core_fps : state_frame_hz(video));
  if (budget && work_ns > budget)
    metrics->late_frames = add_saturated(metrics->late_frames, 1);
  if (sample->emulated_frames)
    video->last_core_cost_ns = sample->core_work_ns / sample->emulated_frames;
  video->last_present_cost_ns = sample->present_work_ns;
  update_derived_metrics(metrics);
}

struct pd_video_metrics pd_host_video_metrics_snapshot(const struct pd_host_video *video) {
  struct pd_video_metrics empty = {0};
  return video ? video->metrics : empty;
}

void pd_host_video_metrics_reset(struct pd_host_video *video) {
  if (!video)
    return;
  memset(&video->metrics, 0, sizeof video->metrics);
  video->last_core_cost_ns = 0;
  video->last_present_cost_ns = 0;
}

bool pd_host_video_note_present_interval(struct pd_host_video *video, uint64_t interval_ns, uint64_t now_ns) {
  if (!video || video->paused || video->pacing.mode != PD_VIDEO_PACING_VSYNC)
    return false;
  video->probe_interval_sum_ns = add_saturated(video->probe_interval_sum_ns, interval_ns);
  if (++video->probe_frames < PD_VIDEO_VSYNC_PROBE_FRAMES)
    return false;
  uint64_t average = video->probe_interval_sum_ns / video->probe_frames;
  uint64_t expected = pd_video_fps_period_ns(video->pacing.frame_hz);
  video->probe_interval_sum_ns = 0;
  video->probe_frames = 0;
  if (!expected || average >= expected - expected / 4)
    return false;
  video->vsync_failed = true;
  video->pacing.mode = PD_VIDEO_PACING_TIMER;
  video->pacing.refreshes_per_frame = 0;
  video->pacing.frame_hz = video->fast_forward
                               ? video->core_fps
                               : pd_video_target_fps(video->core_fps,
                                                     pd_video_multiplier(&gameSpeeds[video->game_speed]));
  video->next_deadline_ns = now_ns;
  return true;
}

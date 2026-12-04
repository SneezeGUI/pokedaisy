/* Deterministic host video policy tests; no SDL, renderer, emulator or wall clock required. */
#include "host_video.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool close_enough(double a, double b, double tolerance) {
  double difference = a - b;
  if (difference < 0)
    difference = -difference;
  return difference <= tolerance;
}

static void expect_rect(int sw, int sh, int ow, int oh, enum pd_video_scale_mode mode, int x, int y, int w, int h) {
  struct pd_video_rect rect;
  assert(pd_video_destination(sw, sh, ow, oh, mode, &rect));
  assert(rect.x == x && rect.y == y && rect.w == w && rect.h == h);
}

static void test_destinations(void) {
  expect_rect(240, 160, 1920, 1080, PD_VIDEO_SCALE_FIT, 150, 0, 1620, 1080);
  expect_rect(240, 160, 1920, 1080, PD_VIDEO_SCALE_ORIGINAL, 840, 460, 240, 160);
  expect_rect(240, 160, 1920, 1080, PD_VIDEO_SCALE_INTEGER, 240, 60, 1440, 960);
  expect_rect(240, 160, 1920, 1080, PD_VIDEO_SCALE_STRETCH, 0, 0, 1920, 1080);
  expect_rect(160, 144, 1920, 1080, PD_VIDEO_SCALE_FIT, 360, 0, 1200, 1080);
  expect_rect(160, 144, 1920, 1080, PD_VIDEO_SCALE_INTEGER, 400, 36, 1120, 1008);
  expect_rect(3, 2, 10, 10, PD_VIDEO_SCALE_FIT, 0, 1, 10, 7);
  expect_rect(240, 160, 100, 100, PD_VIDEO_SCALE_ORIGINAL, -70, -30, 240, 160);
  expect_rect(240, 160, 100, 100, PD_VIDEO_SCALE_INTEGER, 0, 16, 100, 67);
  expect_rect(1, 1000, 10, 10, PD_VIDEO_SCALE_FIT, 4, 0, 1, 10);

  struct pd_video_rect rect = {1, 2, 3, 4};
  assert(!pd_video_destination(0, 160, 100, 100, PD_VIDEO_SCALE_FIT, &rect));
  assert(!rect.x && !rect.y && !rect.w && !rect.h);
  assert(!pd_video_destination(240, 160, 100, 100, (enum pd_video_scale_mode)99, &rect));
  assert(!pd_video_destination(240, 160, 100, 100, PD_VIDEO_SCALE_FIT, NULL));
  assert(!strcmp(pd_video_scale_quality_name(PD_VIDEO_SCALE_QUALITY_NEAREST), "nearest"));
  assert(!strcmp(pd_video_scale_quality_name(PD_VIDEO_SCALE_QUALITY_LINEAR), "linear"));
  assert(!pd_video_scale_quality_name((enum pd_video_scale_quality)9));
  puts("PASS FIT, ORIGINAL, INTEGER, STRETCH, rounding, cropping and scale quality");
}

static void test_presets_and_speeds(void) {
  size_t count = 0;
  const struct pd_video_output_preset *outputs = pd_video_output_presets(&count);
  assert(outputs && count == 4);
  assert(!strcmp(outputs[0].id, "720p60"));
  assert(!strcmp(outputs[3].id, "2160p60"));
  const struct pd_video_output_preset *preferred = pd_video_default_output();
  assert(preferred == &outputs[PD_VIDEO_DEFAULT_OUTPUT_PRESET]);
  assert(preferred->width == 1920 && preferred->height == 1080 && preferred->refresh_hz == 60);

  static const double gameExpected[PD_VIDEO_GAME_SPEED_COUNT] = {0.25, 0.5, 1, 1.5, 2, 3, 4};
  const struct pd_video_speed_option *games = pd_video_game_speeds(&count);
  assert(games && count == PD_VIDEO_GAME_SPEED_COUNT);
  for (size_t i = 0; i < count; i++) {
    assert(!games[i].unlimited);
    assert(close_enough(pd_video_multiplier(&games[i]), gameExpected[i], 0.000001));
    assert(close_enough(pd_video_target_fps(60, gameExpected[i]), 60 * gameExpected[i], 0.000001));
  }
  assert(pd_video_fps_period_ns(pd_video_target_fps(60, gameExpected[PD_VIDEO_GAME_0_25X])) == 66666667);
  assert(pd_video_fps_period_ns(pd_video_target_fps(60, gameExpected[PD_VIDEO_GAME_1_5X])) == 11111111);
  assert(pd_video_fps_period_ns(pd_video_target_fps(60, gameExpected[PD_VIDEO_GAME_4X])) == 4166667);

  static const double ffExpected[PD_VIDEO_FF_MAX] = {1.5, 2, 3, 4, 5, 6, 8, 10};
  const struct pd_video_speed_option *ff = pd_video_ff_speeds(&count);
  assert(ff && count == PD_VIDEO_FF_SPEED_COUNT);
  for (size_t i = 0; i < PD_VIDEO_FF_MAX; i++) {
    assert(!ff[i].unlimited);
    assert(close_enough(pd_video_multiplier(&ff[i]), ffExpected[i], 0.000001));
  }
  assert(ff[PD_VIDEO_FF_MAX].unlimited && !strcmp(ff[PD_VIDEO_FF_MAX].label, "MAX"));
  assert(pd_video_multiplier(&ff[PD_VIDEO_FF_MAX]) == 0.0);
  assert(pd_video_target_fps(60, pd_video_multiplier(&ff[PD_VIDEO_FF_MAX])) == 0.0);
  assert(pd_video_multiplier(NULL) == 0.0);
  assert(pd_video_target_fps(0, 1) == 0.0);
  assert(pd_video_target_fps(60, -1) == 0.0);
  assert(pd_video_fps_period_ns(0) == 0);
  assert(pd_video_fps_period_ns(-60) == 0);
  puts("PASS 1080p60 default, output data, all game/FF speeds and frame periods");
}

static void test_ff_batches(void) {
  const struct pd_video_speed_option *ff = pd_video_ff_speeds(NULL);
  unsigned remainder = 0;
  assert(pd_video_next_batch(&ff[PD_VIDEO_FF_1_5X], &remainder) == 1);
  assert(remainder == 1);
  assert(pd_video_next_batch(&ff[PD_VIDEO_FF_1_5X], &remainder) == 2);
  assert(remainder == 0);
  unsigned total = 0;
  for (unsigned i = 0; i < 20; i++)
    total += pd_video_next_batch(&ff[PD_VIDEO_FF_1_5X], &remainder);
  assert(total == 30);
  remainder = 0;
  for (size_t i = PD_VIDEO_FF_2X; i < PD_VIDEO_FF_MAX; i++) {
    assert(ff[i].denominator == 1);
    assert(pd_video_next_batch(&ff[i], &remainder) == ff[i].numerator);
    assert(remainder == 0);
  }
  assert(pd_video_next_batch(&ff[PD_VIDEO_FF_MAX], &remainder) == 0);
  assert(pd_video_next_batch(&ff[PD_VIDEO_FF_2X], NULL) == 0);

  assert(pd_video_max_ff_batch(60, 2000000, 4000000, 64) == 6);
  assert(pd_video_max_ff_batch(60, 2000000, 4000000, 4) == 4);
  assert(pd_video_max_ff_batch(60, 20000000, 0, 64) == 1);
  assert(pd_video_max_ff_batch(60, 0, 0, 64) == 2);
  assert(pd_video_max_ff_batch(60, 0, 0, 1) == 1);
  assert(pd_video_max_ff_batch(60, 1000, 0, 0) == 0);
  assert(pd_video_max_ff_batch(0, 1000, 0, 64) == 0);
  assert(pd_video_max_ff_batch(60, 1000000, 0, 64) == 16);
  assert(pd_video_max_ff_batch(60, 1000000, 8000000, 64) == 8);
  assert(pd_video_max_ff_batch(60, 1000000, 16000000, 64) == 1);
  puts("PASS exact 1.5x and integer FF batches; MAX includes filter/present work and stays bounded");
}

static void expect_pacing(double core, double display, bool available, enum pd_video_pacing_mode mode,
                          unsigned divisor) {
  struct pd_video_pacing_choice choice = pd_video_select_pacing(core, display, available);
  assert(choice.mode == mode);
  assert(choice.refreshes_per_frame == divisor);
  if (mode == PD_VIDEO_PACING_TIMER)
    assert(close_enough(choice.frame_hz, core, 0.000001));
  else
    assert(close_enough(choice.frame_hz, display / divisor, 0.000001));
}

static void test_pacing_selection(void) {
  expect_pacing(60, 60, true, PD_VIDEO_PACING_VSYNC, 1);
  expect_pacing(59.827, 59.94, true, PD_VIDEO_PACING_VSYNC, 1);
  expect_pacing(58, 58, true, PD_VIDEO_PACING_VSYNC, 1);
  expect_pacing(62, 62, true, PD_VIDEO_PACING_VSYNC, 1);
  expect_pacing(57.9, 60, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 57.9, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 120, true, PD_VIDEO_PACING_VSYNC, 2);
  expect_pacing(59.727500569606, 120, true, PD_VIDEO_PACING_VSYNC, 2);
  expect_pacing(59.94, 119.88, true, PD_VIDEO_PACING_VSYNC, 2);
  expect_pacing(60, 180, true, PD_VIDEO_PACING_VSYNC, 3);
  expect_pacing(60, 240, true, PD_VIDEO_PACING_VSYNC, 4);
  expect_pacing(60, 75, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 90, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 144, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 63, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 120, false, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(60, 0, true, PD_VIDEO_PACING_TIMER, 0);
  expect_pacing(50, 60, true, PD_VIDEO_PACING_TIMER, 0);
  assert(pd_video_fps_period_ns(pd_video_select_pacing(60, 120, true).frame_hz) == 16666667);
  puts("PASS 60/120/75 Hz, fractional core rates, near-integer vsync and timer selection");
}

static void test_timing_rebases_and_pause(void) {
  struct pd_host_video video;
  const uint64_t base = UINT64_C(1000000000);
  assert(pd_host_video_init(&video, 60, 120, true, base));
  assert(video.pacing.mode == PD_VIDEO_PACING_VSYNC && video.pacing.refreshes_per_frame == 2);
  struct pd_video_frame_plan plan = pd_host_video_plan(&video, base);
  assert(plan.emulated_frames == 1 && plan.presented_frames == 1);
  assert(plan.refreshes_per_present == 2 && plan.period_ns == 16666667 && !plan.sleep_ns);

  pd_host_video_set_display(&video, 75, true, base);
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  plan = pd_host_video_plan(&video, base);
  assert(plan.period_ns == 16666667 && plan.deadline_ns == base && !plan.sleep_ns);
  plan = pd_host_video_plan(&video, base + 4000000);
  assert(plan.deadline_ns == base + 16666667 && plan.sleep_ns == 12666667);

  pd_host_video_set_paused(&video, true, base + 5000000);
  plan = pd_host_video_plan(&video, base + 900000000);
  assert(!plan.emulated_frames && !plan.presented_frames && !plan.period_ns && !plan.sleep_ns);
  pd_host_video_set_paused(&video, false, base + 900000000);
  plan = pd_host_video_plan(&video, base + 900000000);
  assert(plan.emulated_frames == 1 && !plan.sleep_ns && plan.deadline_ns == base + 900000000);

  assert(pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_1_5X, base * 2));
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  plan = pd_host_video_plan(&video, base * 2);
  assert(plan.period_ns == 11111111 && !plan.sleep_ns);
  plan = pd_host_video_plan(&video, base * 2 + 2000000);
  assert(plan.sleep_ns == 9111111);
  assert(pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_0_25X, base * 2));
  assert(pd_host_video_plan(&video, base * 2).period_ns == 66666667);
  assert(pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_1X, base * 3));

  assert(pd_host_video_set_core_fps(&video, 50, base * 3));
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  assert(pd_host_video_plan(&video, base * 3).period_ns == 20000000);
  pd_host_video_set_display(&video, 120, true, base * 3);
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  assert(pd_host_video_set_core_fps(&video, 60, base * 4));
  assert(video.pacing.mode == PD_VIDEO_PACING_VSYNC && video.pacing.refreshes_per_frame == 2);
  assert(pd_host_video_plan(&video, base * 4).period_ns == 16666667);

  assert(!pd_host_video_set_core_fps(&video, 0, base * 4));
  assert(video.core_fps == 60);
  assert(!pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_SPEED_COUNT, base * 4));
  assert(!pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_SPEED_COUNT, base * 4));
  assert(!pd_host_video_init(NULL, 60, 60, true, 0));
  assert(!pd_host_video_init(&video, 0, 60, true, 0));
  puts("PASS timer deadlines, fractional speeds, pause/resume and dynamic AV/display rebasing");
}

static void test_state_ff_batches_and_max(void) {
  struct pd_host_video video;
  assert(pd_host_video_init(&video, 60, 60, true, 100));
  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_1_5X, 100));
  pd_host_video_set_fast_forward(&video, true, 100);
  assert(video.pacing.mode == PD_VIDEO_PACING_VSYNC);
  static const unsigned expected[] = {1, 2, 1, 2};
  unsigned total = 0;
  for (size_t i = 0; i < 4; i++) {
    struct pd_video_frame_plan plan = pd_host_video_plan(&video, 100);
    if (i == 0) {
      pd_host_video_set_fast_forward(&video, true, 999999);
      assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_1_5X, 999999));
    }
    assert(plan.emulated_frames == expected[i] && plan.presented_frames == 1);
    assert(plan.period_ns == 16666667 && !plan.unlimited);
    total += plan.emulated_frames;
  }
  assert(total == 6);
  assert(pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_4X, 200));
  assert(pd_host_video_plan(&video, 200).period_ns == 16666667);

  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_MAX, 200));
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  struct pd_video_frame_plan plan = pd_host_video_plan(&video, 200);
  assert(plan.unlimited && plan.emulated_frames == 2 && !plan.period_ns && !plan.sleep_ns);
  struct pd_video_frame_sample sample = {10000000, 0, 4000000, 3000000, plan.emulated_frames, 1};
  pd_host_video_record(&video, &sample);
  plan = pd_host_video_plan(&video, 10000200);
  assert(plan.unlimited && plan.emulated_frames == 6 && !plan.sleep_ns);

  pd_host_video_set_display(&video, 75, true, 20000000);
  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_4X, 20000000));
  plan = pd_host_video_plan(&video, 20000000);
  assert(plan.emulated_frames == 4 && plan.period_ns == 16666667 && !plan.sleep_ns);
  plan = pd_host_video_plan(&video, 25000000);
  assert(plan.emulated_frames == 4 && plan.sleep_ns == 11666667);
  pd_host_video_set_fast_forward(&video, false, 30000000);
  plan = pd_host_video_plan(&video, 30000000);
  assert(plan.emulated_frames == 1 && plan.period_ns == 4166667);
  puts("PASS stateful fractional FF, capped FF timing, MAX work estimates and normal-speed restore");
}

static void test_renderer_policy_and_run_counts(void) {
  assert(!pd_host_video_vsync_wanted(NULL));
  static const size_t speeds[] = {PD_VIDEO_GAME_1_5X, PD_VIDEO_GAME_2X, PD_VIDEO_GAME_3X, PD_VIDEO_GAME_4X};
  static const unsigned presentations[] = {90, 120, 180, 240};
  for (size_t i = 0; i < sizeof speeds / sizeof speeds[0]; i++) {
    struct pd_host_video video;
    assert(pd_host_video_init(&video, 60, 60, true, 0));
    assert(pd_host_video_set_game_speed(&video, speeds[i], 0));
    assert(!pd_host_video_vsync_wanted(&video) && video.pacing.mode == PD_VIDEO_PACING_TIMER);
    uint64_t now = 0;
    unsigned runs = 0;
    for (unsigned frame = 0; frame < presentations[i]; frame++) {
      struct pd_video_frame_plan plan = pd_host_video_plan(&video, now);
      assert(plan.emulated_frames == 1 && plan.presented_frames == 1);
      assert(!plan.refreshes_per_present && !plan.sleep_ns && plan.period_ns);
      runs += plan.emulated_frames;
      now += plan.period_ns;
    }
    assert(runs == presentations[i]);
    assert(pd_host_video_vsync_wanted(&video) == false);
  }

  struct pd_host_video video;
  assert(pd_host_video_init(&video, 60, 60, true, 0));
  assert(pd_host_video_vsync_wanted(&video));
  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_1_5X, 0));
  pd_host_video_set_fast_forward(&video, true, 0);
  assert(pd_host_video_vsync_wanted(&video) && video.pacing.mode == PD_VIDEO_PACING_VSYNC);
  uint64_t now = 0;
  unsigned runs = 0;
  for (unsigned frame = 0; frame < 60; frame++) {
    struct pd_video_frame_plan plan = pd_host_video_plan(&video, now);
    assert(plan.presented_frames == 1 && plan.refreshes_per_present == 1 && !plan.sleep_ns);
    runs += plan.emulated_frames;
    now += plan.period_ns;
  }
  assert(runs == 90);

  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_MAX, now));
  assert(!pd_host_video_vsync_wanted(&video));
  now = 0;
  runs = 0;
  unsigned presented = 0;
  while (now < PD_VIDEO_NS_PER_SECOND) {
    struct pd_video_frame_plan plan = pd_host_video_plan(&video, now);
    assert(plan.unlimited && plan.emulated_frames && !plan.period_ns && !plan.sleep_ns);
    assert(presented++ < 100);
    runs += plan.emulated_frames;
    uint64_t elapsed = plan.emulated_frames * UINT64_C(1000000) + UINT64_C(4000000);
    struct pd_video_frame_sample sample = {elapsed, 0, plan.emulated_frames * UINT64_C(1000000),
                                           UINT64_C(4000000), plan.emulated_frames, 1};
    pd_host_video_record(&video, &sample);
    now += elapsed;
  }
  assert(presented == 64);
  assert(runs == 758);
  pd_host_video_set_fast_forward(&video, false, now);
  assert(pd_host_video_set_game_speed(&video, PD_VIDEO_GAME_1X, now));
  assert(pd_host_video_vsync_wanted(&video));
  puts("PASS AUTO renderer policy and fake-clock 1.5-4x, capped-FF and MAX run counts with filter cost");
}

static void test_vsync_fallback(void) {
  struct pd_host_video video;
  assert(pd_host_video_init(&video, 60, 60, true, 0));
  for (unsigned i = 0; i < PD_VIDEO_VSYNC_PROBE_FRAMES; i++)
    assert(!pd_host_video_note_present_interval(&video, 16666667, i));
  bool fell_back = false;
  for (unsigned i = 0; i < PD_VIDEO_VSYNC_PROBE_FRAMES; i++) {
    bool changed = pd_host_video_note_present_interval(&video, 1000000, 999999);
    assert(!changed || i + 1 == PD_VIDEO_VSYNC_PROBE_FRAMES);
    fell_back |= changed;
  }
  assert(fell_back && video.vsync_failed && video.pacing.mode == PD_VIDEO_PACING_TIMER);
  struct pd_video_frame_plan plan = pd_host_video_plan(&video, 999999);
  assert(!plan.sleep_ns && plan.period_ns == 16666667);
  plan = pd_host_video_plan(&video, 1999999);
  assert(plan.sleep_ns == 15666667);
  pd_host_video_set_fast_forward(&video, true, 3000000);
  assert(video.pacing.mode == PD_VIDEO_PACING_TIMER);
  pd_host_video_set_display(&video, 60, true, 4000000);
  assert(!video.vsync_failed && video.pacing.mode == PD_VIDEO_PACING_VSYNC);
  puts("PASS 120-present non-waiting-vsync detection, timer fallback and explicit display retry");
}

static void test_metrics(void) {
  struct pd_host_video video;
  assert(pd_host_video_init(&video, 60, 75, true, 0));
  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_4X, 0));
  pd_host_video_set_fast_forward(&video, true, 0);
  struct pd_video_frame_sample first = {16666667, 10000000, 8000000, 1000000, 4, 1};
  pd_host_video_record(&video, &first);
  struct pd_video_metrics metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.emulated_frames == 4 && metrics.presented_frames == 1 && metrics.samples == 1);
  assert(metrics.work_ns == 6666667 && metrics.intentional_sleep_ns == 10000000);
  assert(metrics.late_frames == 0 && metrics.worst_work_ns == 6666667);
  assert(close_enough(metrics.emulated_fps, 240, 0.0001));
  assert(close_enough(metrics.presented_fps, 60, 0.0001));
  assert(close_enough(metrics.average_work_ms, 6.666667, 0.000001));
  assert(close_enough(metrics.average_core_work_ms, 8, 0.000001));
  assert(close_enough(metrics.average_present_work_ms, 1, 0.000001));

  struct pd_video_frame_sample second = {20000000, 3000000, 8000000, 2000000, 4, 1};
  pd_host_video_record(&video, &second);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.elapsed_ns == 36666667 && metrics.work_ns == 23666667);
  assert(metrics.emulated_frames == 8 && metrics.presented_frames == 2 && metrics.samples == 2);
  assert(metrics.late_frames == 1 && metrics.worst_work_ns == 17000000);
  assert(close_enough(metrics.emulated_fps, 218.181816, 0.0001));
  assert(close_enough(metrics.presented_fps, 54.545454, 0.0001));
  assert(close_enough(metrics.average_work_ms, 11.8333335, 0.000001));
  assert(close_enough(metrics.average_core_work_ms, 8, 0.000001));
  assert(close_enough(metrics.average_present_work_ms, 1.5, 0.000001));
  assert(close_enough(metrics.worst_work_ms, 17, 0.000001));

  struct pd_video_frame_sample slept = {30000000, 20000000, 2000000, 1000000, 1, 1};
  pd_host_video_record(&video, &slept);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.work_ns == 33666667 && metrics.late_frames == 1);
  pd_host_video_set_paused(&video, true, 40000000);
  struct pd_video_frame_sample paused = {900000000, 0, 900000000, 0, 100, 100};
  pd_host_video_record(&video, &paused);
  struct pd_video_metrics after_pause = pd_host_video_metrics_snapshot(&video);
  assert(after_pause.elapsed_ns == metrics.elapsed_ns && after_pause.emulated_frames == metrics.emulated_frames);
  assert(after_pause.work_ns == metrics.work_ns && after_pause.late_frames == metrics.late_frames);
  pd_host_video_metrics_reset(&video);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(!metrics.elapsed_ns && !metrics.work_ns && !metrics.samples && !metrics.late_frames);
  assert(!metrics.emulated_fps && !metrics.average_work_ms && !video.last_core_cost_ns);
  puts("PASS separate emulated/presented FPS, active work, late frames, pause exclusion and reset");
}

static void test_metrics_window_recovers_and_resets(void) {
  struct pd_host_video video;
  assert(pd_host_video_init(&video, 60, 60, true, 0));
  struct pd_video_frame_sample slow = {20000000, 0, 18000000, 2000000, 1, 1};
  for (unsigned i = 0; i < 100; i++)
    pd_host_video_record(&video, &slow);
  struct pd_video_metrics metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.elapsed_ns == PD_VIDEO_METRICS_WINDOW_NS && metrics.samples == 100);
  assert(metrics.emulated_frames == 100 && metrics.presented_frames == 100 && metrics.late_frames == 100);
  assert(close_enough(metrics.emulated_fps, 50, 0.0001));
  assert(close_enough(metrics.presented_fps, 50, 0.0001));
  assert(close_enough(metrics.average_work_ms, 20, 0.000001));

  struct pd_video_frame_sample fast = {16666667, 14666667, 1000000, 1000000, 1, 1};
  pd_host_video_record(&video, &fast);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.elapsed_ns == fast.elapsed_ns && metrics.samples == 1);
  assert(metrics.emulated_frames == 1 && metrics.presented_frames == 1 && !metrics.late_frames);
  assert(metrics.work_ns == 2000000 && metrics.intentional_sleep_ns == fast.intentional_sleep_ns);
  assert(metrics.worst_work_ns == 2000000);
  assert(close_enough(metrics.emulated_fps, 60, 0.0001));
  assert(close_enough(metrics.presented_fps, 60, 0.0001));
  assert(close_enough(metrics.average_work_ms, 2, 0.000001));
  assert(close_enough(metrics.average_core_work_ms, 1, 0.000001));
  assert(close_enough(metrics.average_present_work_ms, 1, 0.000001));
  assert(video.last_core_cost_ns == 1000000 && video.last_present_cost_ns == 1000000);

  for (unsigned i = 1; i < 120; i++)
    pd_host_video_record(&video, &fast);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.elapsed_ns == PD_VIDEO_METRICS_WINDOW_NS + 40 && metrics.samples == 120);
  pd_host_video_record(&video, &fast);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(metrics.elapsed_ns == fast.elapsed_ns && metrics.samples == 1);
  assert(metrics.emulated_frames == 1 && metrics.presented_frames == 1 && !metrics.late_frames);
  assert(metrics.work_ns == 2000000 && metrics.worst_work_ns == 2000000);
  pd_host_video_metrics_reset(&video);
  metrics = pd_host_video_metrics_snapshot(&video);
  assert(!metrics.elapsed_ns && !metrics.samples && !metrics.work_ns && !metrics.worst_work_ns);
  assert(!video.last_core_cost_ns && !video.last_present_cost_ns);
  puts("PASS two-second metrics forget 50 FPS/20 ms history, report 60 FPS/2 ms and reset at boundaries");
}

int main(void) {
  test_destinations();
  test_presets_and_speeds();
  test_ff_batches();
  test_pacing_selection();
  test_timing_rebases_and_pause();
  test_state_ff_batches_and_max();
  test_renderer_policy_and_run_counts();
  test_vsync_fallback();
  test_metrics();
  test_metrics_window_recovers_and_resets();
  puts("All host video policy tests passed");
  return 0;
}

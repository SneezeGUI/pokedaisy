#define main pokedaisy_program_main
#include "main.c"
#undef main

#include <assert.h>
#include <math.h>

static Uint32 fakeQueuedBytes;
static size_t fakeCapturedFrames;
static int16_t fakeCaptured[OUT_RATE][2];
static bool fakeQueueOverflow;
static bool fakeVsync;
static int fakeVsyncResult;
static int fakeVsyncCalls;
static int fakeVsyncValue = -1;
static int fakeDisplayIndex;
static SDL_Rect fakeDisplayBounds;
static uint64_t fakeNow;
static uint64_t fakePresentWaitNs;
static unsigned fakePresentCalls;
static SDL_JoystickID fakeControllerId;
static int fakeControllerCloseCalls;

SDL_Joystick *SDL_GameControllerGetJoystick(SDL_GameController *gamecontroller) {
  (void)gamecontroller;
  return (SDL_Joystick *)1;
}

SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick *joystick) {
  (void)joystick;
  return fakeControllerId;
}

void SDL_GameControllerClose(SDL_GameController *gamecontroller) {
  (void)gamecontroller;
  fakeControllerCloseCalls++;
}

int SDL_NumJoysticks(void) { return 0; }
SDL_bool SDL_IsGameController(int index) {
  (void)index;
  return SDL_FALSE;
}
SDL_JoystickGUID SDL_JoystickGetDeviceGUID(int index) {
  (void)index;
  SDL_JoystickGUID guid = {{0}};
  return guid;
}
void SDL_JoystickGetGUIDString(SDL_JoystickGUID guid, char *text, int size) {
  (void)guid;
  if (size > 0)
    text[0] = 0;
}
const char *SDL_JoystickNameForIndex(int index) {
  (void)index;
  return "fake";
}
SDL_GameController *SDL_GameControllerOpen(int index) {
  (void)index;
  return NULL;
}
const char *SDL_GameControllerName(SDL_GameController *gamecontroller) {
  (void)gamecontroller;
  return "fake";
}

Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID device) {
  (void)device;
  return fakeQueuedBytes;
}

int SDL_QueueAudio(SDL_AudioDeviceID device, const void *data, Uint32 bytes) {
  (void)device;
  if (fakeQueuedBytes + bytes > OUT_RATE * 4 / 5 || bytes % 4) {
    fakeQueueOverflow = true;
    return -1;
  }
  size_t frames = bytes / 4;
  if (fakeCapturedFrames + frames > OUT_RATE) {
    fakeQueueOverflow = true;
    return -1;
  }
  memcpy(fakeCaptured[fakeCapturedFrames], data, bytes);
  fakeCapturedFrames += frames;
  fakeQueuedBytes += bytes;
  return 0;
}

int SDL_RenderSetVSync(SDL_Renderer *renderer, int vsync) {
  (void)renderer;
  fakeVsyncCalls++;
  fakeVsyncValue = vsync;
  if (fakeVsyncResult)
    return fakeVsyncResult;
  fakeVsync = vsync != 0;
  return 0;
}

int SDL_GetRendererInfo(SDL_Renderer *renderer, SDL_RendererInfo *info) {
  (void)renderer;
  memset(info, 0, sizeof *info);
  info->name = "fake";
  info->flags = fakeVsync ? SDL_RENDERER_PRESENTVSYNC : 0;
  return 0;
}

int SDL_GetWindowDisplayIndex(SDL_Window *window) {
  (void)window;
  return fakeDisplayIndex;
}

int SDL_GetDisplayBounds(int display, SDL_Rect *bounds) {
  if (display != fakeDisplayIndex)
    return -1;
  *bounds = fakeDisplayBounds;
  return 0;
}

int SDL_GetCurrentDisplayMode(int display, SDL_DisplayMode *mode) {
  (void)display;
  memset(mode, 0, sizeof *mode);
  mode->w = fakeDisplayBounds.w;
  mode->h = fakeDisplayBounds.h;
  mode->refresh_rate = 60;
  return 0;
}

int SDL_GetDesktopDisplayMode(int display, SDL_DisplayMode *mode) {
  return SDL_GetCurrentDisplayMode(display, mode);
}

void SDL_RenderPresent(SDL_Renderer *renderer) {
  (void)renderer;
  fakeNow += fakePresentWaitNs;
  fakePresentCalls++;
}

Uint64 SDL_GetPerformanceCounter(void) { return fakeNow; }
Uint64 SDL_GetPerformanceFrequency(void) { return PD_VIDEO_NS_PER_SECOND; }
Uint32 SDL_GetTicks(void) { return (Uint32)(fakeNow / 1000000); }
const char *SDL_GetError(void) { return "fake renderer rejection"; }

static void reset_audio(unsigned numerator, unsigned denominator) {
  fakeQueuedBytes = 0;
  fakeCapturedFrames = 0;
  fakeQueueOverflow = false;
  memset(fakeCaptured, 0, sizeof fakeCaptured);
  audio = 1;
  muted = false;
  srcRate = OUT_RATE;
  rateTrim = 1;
  resamplePos = 0;
  prevL = prevR = 0;
  audioRateNumerator = audioRateDenominator = 1;
  audioRatePhase = 0;
  audio_rate_set(numerator, denominator);
}

static void test_fractional_audio(void) {
  static int16_t samples[48][2];
  for (int i = 0; i < 48; i++) {
    samples[i][0] = (int16_t)(1000 + i);
    samples[i][1] = (int16_t)(-1000 - i);
  }
  static const unsigned batches[] = {1, 2, 1, 2};
  static const unsigned expectedPerRun[] = {5, 6, 5, 5, 6, 5};
  reset_audio(3, 2);
  size_t input = 0;
  unsigned run = 0;
  for (size_t batch = 0; batch < 4; batch++) {
    audio_rate_set(3, 2);
    for (unsigned i = 0; i < batches[batch]; i++, run++) {
      size_t before = fakeCapturedFrames;
      assert(audio_batch(samples[input], 8) == 8);
      input += 8;
      assert(fakeCapturedFrames - before == expectedPerRun[run]);
    }
  }
  assert(input == 48 && fakeCapturedFrames == 32 && !fakeQueueOverflow);
  size_t retained[32], retainedCount = 0;
  for (size_t i = 0; i < 48; i++)
    if (i % 3 != 1)
      retained[retainedCount++] = i;
  assert(retainedCount == 32);
  assert(fakeCaptured[0][0] == 0);
  for (size_t i = 1; i < retainedCount; i++) {
    assert(fakeCaptured[i][0] == samples[retained[i - 1]][0]);
    assert(fakeCaptured[i][1] == samples[retained[i - 1]][1]);
  }

  reset_audio(3, 2);
  assert(audio_batch(samples[0], 48) == 48);
  size_t referenceFrames = fakeCapturedFrames;
  static int16_t reference[48][2];
  memcpy(reference, fakeCaptured, sizeof reference);
  reset_audio(3, 2);
  input = 0;
  for (size_t batch = 0; batch < 4; batch++) {
    audio_rate_set(3, 2);
    for (unsigned i = 0; i < batches[batch]; i++, input += 8)
      audio_batch(samples[input], 8);
  }
  assert(fakeCapturedFrames == referenceFrames);
  assert(!memcmp(reference, fakeCaptured, referenceFrames * sizeof reference[0]));

  reset_audio(3, 2);
  static int16_t sine[48][2], sineReference[48][2];
  for (int i = 0; i < 48; i++) {
    sine[i][0] = (int16_t)(sin(i * 0.17) * 12000);
    sine[i][1] = (int16_t)(cos(i * 0.17) * 12000);
  }
  audio_batch(sine[0], 48);
  referenceFrames = fakeCapturedFrames;
  memcpy(sineReference, fakeCaptured, referenceFrames * sizeof sineReference[0]);
  reset_audio(3, 2);
  input = 0;
  for (size_t batch = 0; batch < 4; batch++) {
    audio_rate_set(3, 2);
    for (unsigned i = 0; i < batches[batch]; i++, input += 8)
      audio_batch(sine[input], 8);
  }
  assert(fakeCapturedFrames == referenceFrames);
  assert(!memcmp(sineReference, fakeCaptured, referenceFrames * sizeof sineReference[0]));
  puts("PASS rational 1.5x tagged/sine audio is identical across 1,2,1,2 batches");
}

static void test_audio_queue_bound(void) {
  reset_audio(1, 1);
  static int16_t samples[OUT_RATE][2];
  for (int i = 0; i < OUT_RATE; i++)
    samples[i][0] = samples[i][1] = (int16_t)i;
  audio_batch(samples[0], OUT_RATE);
  assert(!fakeQueueOverflow);
  assert(fakeQueuedBytes == OUT_RATE * 4 / 5);
  assert(fakeCapturedFrames == OUT_RATE / 5);
  puts("PASS audio queue never exceeds 200 ms, including a one-second input batch");
}

static void test_modal_input(void) {
  pd_pad_defaults(&padMap, false);
  swapFace = false;
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_A) == PD_HOST_TEXT_CANCEL);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_B) == PD_HOST_TEXT_ACCEPT);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_START) == PD_HOST_TEXT_ACCEPT);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_BACK) == PD_HOST_TEXT_CANCEL);
  pd_pad_bind(&padMap, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PD_ACT_A);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) == PD_HOST_TEXT_ACCEPT);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_B) < 0);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_A) == PD_HOST_TEXT_CANCEL);
  pd_pad_bind(&padMap, SDL_CONTROLLER_BUTTON_B, PD_ACT_A);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_B) == PD_HOST_TEXT_ACCEPT);
  pd_pad_defaults(&padMap, false);
  swapFace = true;
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_A) == PD_HOST_TEXT_ACCEPT);
  assert(text_controller_key(SDL_CONTROLLER_BUTTON_B) == PD_HOST_TEXT_CANCEL);
  swapFace = false;

  held = pressed = UINT64_MAX;
  padHeld = UINT_MAX;
  fromStick = true;
  memset(repeatAt, 7, sizeof repeatAt);
  pointerHeld = pointerDown = true;
  pointerPulse = 2;
  wheelSteps = 4;
  libraryClick = true;
  libraryWheel = 3;
  lastKey = 5;
  lastPadControl = 6;
  inputReset = false;
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, 24000);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, -23000);
  modal_input_reset();
  assert(!held && !pressed && !padHeld && !fromStick);
  assert(!rightStick.x && !rightStick.y);
  for (size_t i = 0; i < NKEYS; i++)
    assert(!repeatAt[i]);
  assert(!pointerHeld && !pointerDown && !pointerPulse && !wheelSteps);
  assert(!libraryClick && !libraryWheel && !lastKey && lastPadControl == -1 && inputReset);
  puts("PASS configured/swapped modal A-B mappings and entry/exit latch/analog reset");
}

static void test_right_stick_input(void) {
  pd_right_stick_clear(&rightStick);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, 32767);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, -32768);
  assert(rightStick.x == 32767 && rightStick.y == -32767);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_LEFTX, 12345);
  assert(rightStick.x == 32767 && rightStick.y == -32767);

  lookCore = true;
  hostSet.lookAround = true;
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 32767);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y) == -32767);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X) == 0);
  assert(input_state(1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 0);

  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, -32768);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, 32767);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == -32767);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y) == 32767);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, 40000);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, -40000);
  assert(rightStick.x == 32767 && rightStick.y == -32767);

  held = pressed = padHeld = 0;
  fromStick = false;
  stick_dir(SRIGHT, RIGHT, true);
  gameKeys = joypad((unsigned)held);
  hostSet.lookAround = false;
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 0);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y) == 0);
  assert(input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT) == 1);
  assert(gameKeys == joypad((unsigned)held));
  stick_dir(SRIGHT, RIGHT, false);
  assert(!(held & (1ull << RIGHT)));

  hostSet.lookAround = true;
  lookCore = false;
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 0);
  assert(input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y) == 0);
  lookCore = true;
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, 0);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, 0);
  assert(!rightStick.x && !rightStick.y);

  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTX, 22000);
  pd_right_stick_axis(&rightStick, SDL_CONTROLLER_AXIS_RIGHTY, -21000);
  controller = (SDL_GameController *)1;
  fakeControllerId = 37;
  fakeControllerCloseCalls = 0;
  held = padHeld = UINT_MAX;
  controller_removed(fakeControllerId);
  assert(!controller && fakeControllerCloseCalls == 1);
  assert(!held && !padHeld && !rightStick.x && !rightStick.y);
  inputReset = false;
  lookCore = false;
  gameKeys = 0;
  puts("PASS right-stick normalization, release/modal/hotplug clears, OFF/DS zeros and digital preservation");
}

static void test_display_bounds(void) {
  window = (SDL_Window *)1;
  fakeDisplayIndex = 2;
  fakeDisplayBounds = (SDL_Rect){0, 0, 1280, 720};
  int width = 1920, height = 1080;
  host_window_size_to_display(&width, &height);
  assert(width == 1280 && height == 720);
  width = 500;
  height = 320;
  host_window_size_to_display(&width, &height);
  assert(width == 500 && height == 320);
  fakeDisplayBounds = (SDL_Rect){0, 0, 1920, 1080};
  width = 1920;
  height = 1080;
  host_window_size_to_display(&width, &height);
  assert(width == 1920 && height == 1080);
  fakeDisplayBounds = (SDL_Rect){0, 0, 0, 0};
  width = 1920;
  height = 1080;
  host_window_size_to_display(&width, &height);
  assert(width == 1920 && height == 1080);
  puts("PASS initial/windowed dimensions clamp to small displays and preserve 1080p60");
}

static void test_present_timing_metrics(void) {
  struct pd_host_video video;
  fakeNow = UINT64_C(1000000000);
  fakePresentWaitNs = 0;
  fakePresentCalls = 0;
  renderer = (SDL_Renderer *)1;
  assert(pd_host_video_init(&video, 60, 120, true, fakeNow));

  uint64_t frameStart = fakeNow;
  fakeNow += 2000000;
  uint64_t presentStart = fakeNow;
  fakeNow += 4000000;
  fakePresentWaitNs = 10000000;
  uint64_t firstWaitNs = 0;
  uint64_t firstWorkNs = present_finish(presentStart, &firstWaitNs);
  assert(firstWorkNs == 4000000 && firstWaitNs == 10000000);

  presentStart = fakeNow;
  fakeNow += 3000000;
  fakePresentWaitNs = 6000000;
  uint64_t secondWaitNs = 0;
  uint64_t secondWorkNs = present_finish(presentStart, &secondWaitNs);
  assert(secondWorkNs == 3000000 && secondWaitNs == 6000000);
  assert(fakePresentCalls == 2);

  uint64_t presentWorkNs = firstWorkNs + secondWorkNs;
  uint64_t intentionalWaitNs = firstWaitNs + secondWaitNs;
  uint64_t elapsedNs = video_elapsed_ns(frameStart, fakeNow);
  uint64_t activeNs = elapsedNs > intentionalWaitNs ? elapsedNs - intentionalWaitNs : 0;
  struct pd_video_frame_sample sample = {elapsedNs,
                                         intentionalWaitNs,
                                         2000000,
                                         activeNs > 2000000 ? activeNs - 2000000 : presentWorkNs,
                                         1,
                                         1};
  pd_host_video_record(&video, &sample);
  struct pd_video_metrics metrics = pd_host_video_metrics_snapshot(&video);
  assert(elapsedNs == 25000000 && intentionalWaitNs == 16000000 && activeNs == 9000000);
  assert(metrics.work_ns == 9000000 && metrics.intentional_sleep_ns == 16000000);
  assert(metrics.present_work_ns == 7000000 && metrics.average_work_ms == 9);
  assert(metrics.presented_frames == 1 && metrics.samples == 1);
  assert(video.last_present_cost_ns == 7000000);

  assert(pd_host_video_set_ff_speed(&video, PD_VIDEO_FF_MAX, fakeNow));
  pd_host_video_set_fast_forward(&video, true, fakeNow);
  struct pd_video_frame_plan plan = pd_host_video_plan(&video, fakeNow);
  assert(plan.unlimited && plan.emulated_frames == 4);
  struct pd_video_frame_sample unblocked = {10000000, 0, 4000000, 3000000, 2, 1};
  pd_host_video_record(&video, &unblocked);
  plan = pd_host_video_plan(&video, fakeNow);
  assert(plan.unlimited && plan.emulated_frames == 6);
  renderer = NULL;
  fakePresentWaitNs = 0;
  puts("PASS repeated-present work/wait split, blocking exclusion and unblocked MAX work estimates");
}

static void test_renderer_vsync_policy(void) {
  window = (SDL_Window *)1;
  renderer = (SDL_Renderer *)1;
  fakeDisplayIndex = 0;
  fakeDisplayBounds = (SDL_Rect){0, 0, 1920, 1080};
  hostSet.vsyncOff = false;
  unsetenv("POCKET_NO_VSYNC");
  rendererVsyncCapable = true;
  fakeVsync = true;
  rendererVsync = true;
  fakeVsyncResult = 0;
  fakeVsyncCalls = 0;
  screenDisplay = 0;
  screenHz = 60;
  assert(pd_host_video_init(&hostVideo, 60, 60, true, 0));
  hostVideoReady = true;

  static const size_t speeds[] = {PD_VIDEO_GAME_1_5X, PD_VIDEO_GAME_2X, PD_VIDEO_GAME_3X, PD_VIDEO_GAME_4X};
  for (size_t i = 0; i < sizeof speeds / sizeof speeds[0]; i++) {
    fakeVsync = rendererVsync = true;
    fakeVsyncResult = 0;
    pacingVsyncRequest = -1;
    assert(pd_host_video_set_game_speed(&hostVideo, speeds[i], fakeNow));
    int before = fakeVsyncCalls;
    pacing_vsync_follow();
    assert(fakeVsyncCalls == before + 1 && fakeVsyncValue == 0 && !fakeVsync);
    assert(!rendererVsync && hostVideo.pacing.mode == PD_VIDEO_PACING_TIMER);
  }

  assert(pd_host_video_set_game_speed(&hostVideo, PD_VIDEO_GAME_1X, fakeNow));
  pacingVsyncRequest = -1;
  int before = fakeVsyncCalls;
  pacing_vsync_follow();
  assert(fakeVsyncCalls == before + 1 && fakeVsyncValue == 1 && fakeVsync && rendererVsync);
  assert(hostVideo.pacing.mode == PD_VIDEO_PACING_VSYNC);

  assert(pd_host_video_set_ff_speed(&hostVideo, PD_VIDEO_FF_1_5X, fakeNow));
  pd_host_video_set_fast_forward(&hostVideo, true, fakeNow);
  pacingVsyncRequest = -1;
  before = fakeVsyncCalls;
  pacing_vsync_follow();
  assert(fakeVsyncCalls == before && fakeVsync);
  assert(pd_host_video_set_ff_speed(&hostVideo, PD_VIDEO_FF_MAX, fakeNow));
  pacingVsyncRequest = -1;
  pacing_vsync_follow();
  assert(fakeVsyncCalls == before + 1 && fakeVsyncValue == 0 && !fakeVsync);

  pd_host_video_set_fast_forward(&hostVideo, false, fakeNow);
  assert(pd_host_video_set_game_speed(&hostVideo, PD_VIDEO_GAME_4X, fakeNow));
  fakeVsync = rendererVsync = true;
  fakeVsyncResult = -1;
  pacingVsyncRequest = -1;
  before = fakeVsyncCalls;
  pacing_vsync_follow();
  assert(fakeVsyncCalls == before + 1 && fakeVsync && !hostSet.vsyncOff);
  assert(strstr(message, "may be capped"));
  pacing_vsync_follow();
  assert(fakeVsyncCalls == before + 1);
  hostVideoReady = false;
  renderer = NULL;
  window = NULL;
  puts("PASS fake-renderer AUTO transitions, 1x/capped-FF preservation and failure notice");
}

int main(void) {
  test_fractional_audio();
  test_audio_queue_bound();
  test_modal_input();
  test_right_stick_input();
  test_display_bounds();
  test_present_timing_metrics();
  test_renderer_vsync_policy();
  puts("All focused main host tests passed");
  return 0;
}

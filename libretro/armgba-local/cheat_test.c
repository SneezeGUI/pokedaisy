/* Direct libretro checks over an original diagnostic GBA image. */
#define _GNU_SOURCE
#include "libretro.h"

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
#define SYM(n) static __typeof__(&n) n##_

SYM(retro_set_environment);
SYM(retro_set_video_refresh);
SYM(retro_set_audio_sample);
SYM(retro_set_audio_sample_batch);
SYM(retro_set_input_poll);
SYM(retro_set_input_state);
SYM(retro_init);
SYM(retro_deinit);
SYM(retro_load_game);
SYM(retro_unload_game);
SYM(retro_run);
SYM(retro_get_memory_data);
SYM(retro_get_memory_size);
SYM(retro_cheat_reset);
SYM(retro_cheat_set);
SYM(retro_serialize_size);
SYM(retro_serialize);
SYM(retro_unserialize);

static const char *saveDir;
static uint8_t *romView;
static size_t romViewSize;
static uint8_t *ram;
static size_t ramSize;
static uint8_t *iwram;
static const uint8_t *inputRom;
static uint8_t *inputCopy;
static size_t inputSize;

static bool env(unsigned cmd, void *data) {
  if (cmd == RETRO_ENVIRONMENT_SET_MEMORY_MAPS) {
    const struct retro_memory_map *map = data;
    for (unsigned i = 0; i < map->num_descriptors; ++i) {
      const struct retro_memory_descriptor *d = &map->descriptors[i];
      if (d->start == 0x08000000 && d->ptr) {
        romView = (uint8_t *)d->ptr + d->offset;
        romViewSize = d->len;
      }
      if (d->start == 0x03000000 && d->ptr)
        iwram = (uint8_t *)d->ptr + d->offset;
    }
    return true;
  }
  switch (cmd) {
  case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
    return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
  case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
  case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    *(const char **)data = saveDir;
    return true;
  case RETRO_ENVIRONMENT_GET_LANGUAGE:
    *(unsigned *)data = RETRO_LANGUAGE_ENGLISH;
    return true;
  case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
    *(unsigned *)data = 2;
    return true;
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
  case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK:
  case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
  case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
    return true;
  case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
    *(bool *)data = false;
    return true;
  case RETRO_ENVIRONMENT_GET_VARIABLE:
    return false;
  default:
    return false;
  }
}

static void video(const void *data, unsigned width, unsigned height, size_t pitch) {
  (void)data;
  (void)width;
  (void)height;
  (void)pitch;
}

static void audio_one(int16_t left, int16_t right) {
  (void)left;
  (void)right;
}

static size_t audio_batch(const int16_t *data, size_t frames) {
  (void)data;
  return frames;
}

static void input_poll(void) {
}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id) {
  (void)port;
  (void)device;
  (void)index;
  (void)id;
  return 0;
}

static uint16_t get16(size_t offset) {
  uint16_t value;
  memcpy(&value, ram + offset, sizeof value);
  return value;
}

static void set16(size_t offset, uint16_t value) {
  memcpy(ram + offset, &value, sizeof value);
}

static uint32_t get32(size_t offset) {
  uint32_t value;
  memcpy(&value, ram + offset, sizeof value);
  return value;
}

static void set32(size_t offset, uint32_t value) {
  memcpy(ram + offset, &value, sizeof value);
}

static void frames(int count) {
  for (int i = 0; i < count; ++i)
    retro_run_();
}

static bool input_unchanged(void) {
  return inputSize && !memcmp(inputRom, inputCopy, inputSize);
}

static bool file_unchanged(const char *path) {
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  uint8_t *bytes = malloc(inputSize);
  bool same = bytes && fread(bytes, 1, inputSize, file) == inputSize && !memcmp(bytes, inputCopy, inputSize);
  same = same && fgetc(file) == EOF;
  fclose(file);
  free(bytes);
  return same;
}

static bool read_input(const char *path) {
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  bool ok = fseek(file, 0, SEEK_END) == 0;
  long length = ok ? ftell(file) : -1;
  if (length <= 0 || (unsigned long)length > 0x2000000ul) {
    fclose(file);
    return false;
  }
  inputSize = (size_t)length;
  rewind(file);
  inputCopy = malloc(inputSize);
  uint8_t *bytes = malloc(inputSize);
  ok = bytes && inputCopy && fread(bytes, 1, inputSize, file) == inputSize;
  fclose(file);
  if (ok)
    memcpy(inputCopy, bytes, inputSize);
  free(bytes);
  if (!ok) {
    free(inputCopy);
    inputCopy = NULL;
    return false;
  }
  return true;
}

int main(int argc, char **argv) {
  CHECK(argc == 4);
  const char *corePath = argv[1];
  const char *romPath = argv[2];
  saveDir = argv[3];
  CHECK((mkdir(saveDir, 0700) == 0 || errno == EEXIST) && read_input(romPath));
  uint8_t *rom = malloc(inputSize);
  CHECK(rom);
  memcpy(rom, inputCopy, inputSize);
  inputRom = rom;

  void *so = dlopen(corePath, RTLD_NOW | RTLD_LOCAL);
  if (!so)
    fprintf(stderr, "%s\n", dlerror());
  CHECK(so);
#define LOAD(n) do { n##_ = dlsym(so, #n); CHECK(n##_); } while (0)
  LOAD(retro_set_environment);
  LOAD(retro_set_video_refresh);
  LOAD(retro_set_audio_sample);
  LOAD(retro_set_audio_sample_batch);
  LOAD(retro_set_input_poll);
  LOAD(retro_set_input_state);
  LOAD(retro_init);
  LOAD(retro_deinit);
  LOAD(retro_load_game);
  LOAD(retro_unload_game);
  LOAD(retro_run);
  LOAD(retro_get_memory_data);
  LOAD(retro_get_memory_size);
  LOAD(retro_cheat_reset);
  LOAD(retro_cheat_set);
  LOAD(retro_serialize_size);
  LOAD(retro_serialize);
  LOAD(retro_unserialize);
#undef LOAD

  retro_set_environment_(env);
  retro_init_();
  retro_set_video_refresh_(video);
  retro_set_audio_sample_(audio_one);
  retro_set_audio_sample_batch_(audio_batch);
  retro_set_input_poll_(input_poll);
  retro_set_input_state_(input_state);
  struct retro_game_info game = {romPath, rom, inputSize, NULL};
  CHECK(retro_load_game_(&game));
  ram = retro_get_memory_data_(RETRO_MEMORY_SYSTEM_RAM);
  ramSize = retro_get_memory_size_(RETRO_MEMORY_SYSTEM_RAM);
  CHECK(ram && ramSize >= 0x300C && iwram && romView && romViewSize >= 0xA2);
  frames(2);

  /* Raw PARv3 byte, halfword and word stores, installed out of index order. */
  retro_cheat_reset_();
  retro_cheat_set_(2, true, "04203008 12345678");
  retro_cheat_set_(0, true, "00203004 000000A5");
  retro_cheat_set_(1, true, "02203006 0000C33C");
  frames(1);
  CHECK(ram[0x3004] == 0xA5 && get16(0x3006) == 0xC33C && get32(0x3008) == 0x12345678);

  retro_cheat_set_(1, false, NULL);
  ram[0x3004] = 0x11;
  set16(0x3006, 0x2222);
  set32(0x3008, 0x33333333);
  frames(1);
  CHECK(ram[0x3004] == 0xA5 && get16(0x3006) == 0x2222 && get32(0x3008) == 0x12345678);

  retro_cheat_set_(0, true, "00203004 0000005A");
  frames(1);
  CHECK(ram[0x3004] == 0x5A && get16(0x3006) == 0x2222 && get32(0x3008) == 0x12345678);
  retro_cheat_set_(2, false, NULL);
  set32(0x3008, 0x44444444);
  frames(1);
  CHECK(get32(0x3008) == 0x44444444 && ram[0x3004] == 0x5A);

  retro_cheat_reset_();
  ram[0x3004] = 0x66;
  set16(0x3006, 0x5555);
  set32(0x3008, 0x77777777);
  frames(1);
  CHECK(ram[0x3004] == 0x66 && get16(0x3006) == 0x5555 && get32(0x3008) == 0x77777777);

  /* Same-line pairs must all reach the engine, including two 8+8 operations. */
  retro_cheat_set_(0, true, "00203004 000000A5 04203008 12345678");
  frames(1);
  CHECK(ram[0x3004] == 0xA5 && get32(0x3008) == 0x12345678);
  retro_cheat_reset_();
  ram[0x3004] = 0x66;
  set32(0x3008, 0x77777777);
  frames(1);
  CHECK(ram[0x3004] == 0x66 && get32(0x3008) == 0x77777777);

  /* UINT_MAX must return before armGBA's index + 1 allocation or any retained-state change. */
  retro_cheat_set_(0, true, "32003000 005A");
  retro_cheat_set_(1, true, "00203004 000000A5");
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3004] == 0xA5);
  size_t guardStateSize = retro_serialize_size_();
  uint8_t *guardBefore = malloc(guardStateSize);
  uint8_t *guardAfter = malloc(guardStateSize);
  CHECK(guardBefore && guardAfter && guardStateSize);
  CHECK(retro_serialize_(guardBefore, guardStateSize));
  retro_cheat_set_(UINT_MAX, true, "32003000 0066");
  CHECK(retro_serialize_(guardAfter, guardStateSize));
  CHECK(!memcmp(guardBefore, guardAfter, guardStateSize));
  free(guardBefore);
  free(guardAfter);
  ram[0x3000] = 0x11;
  ram[0x3004] = 0x12;
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3004] == 0xA5);
  retro_cheat_reset_();

  /* The known CodeBreaker vector targets EWRAM 02003000. */
  retro_cheat_set_(0, true, "32003000 005A 32003001 00A5");
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3001] == 0xA5);
  retro_cheat_set_(0, true, "32003000 0066 ZZZZZZZZ ZZZZ");
  ram[0x3000] = 0x11;
  ram[0x3001] = 0x12;
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3001] == 0xA5);
  retro_cheat_set_(0, true, "32003000 00A5");
  ram[0x3001] = 0x33;
  frames(1);
  CHECK(ram[0x3000] == 0xA5 && ram[0x3001] == 0x33);
  retro_cheat_set_(0, false, NULL);
  ram[0x3000] = 0x33;
  ram[0x3001] = 0x44;
  frames(1);
  CHECK(ram[0x3000] == 0x33 && ram[0x3001] == 0x44);
  retro_cheat_set_(0, true, "32003000 005A+32003001 00A5\n32003002 003C");
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3001] == 0xA5 && ram[0x3002] == 0x3C);
  retro_cheat_reset_();

  /* A raw GameShark patch changes only the core's private ROM copy and reverses on every removal path. */
  const uint8_t original0 = romView[0xA0], original1 = romView[0xA1];
  retro_cheat_set_(3, true, "60000050 00000077");
  CHECK(romView[0xA0] == original0 && romView[0xA1] == original1);
  frames(1);
  CHECK(romView[0xA0] == 0x77 && romView[0xA1] == 0x00 && input_unchanged());
  retro_cheat_set_(3, false, NULL);
  CHECK(romView[0xA0] == original0 && romView[0xA1] == original1 && input_unchanged());
  retro_cheat_set_(3, true, "60000050 00000077");
  frames(1);
  retro_cheat_set_(3, true, "60000050 000000A5");
  CHECK(romView[0xA0] == original0 && romView[0xA1] == original1);
  frames(1);
  CHECK(romView[0xA0] == 0xA5 && romView[0xA1] == 0x00 && input_unchanged());
  retro_cheat_reset_();
  CHECK(romView[0xA0] == original0 && romView[0xA1] == original1);

  /* States carry RAM, not cheat configuration. Codes still enabled are applied after loading. */
  retro_cheat_set_(0, true, "32003000 005A");
  retro_cheat_set_(1, true, "60000050 00000077");
  frames(1);
  CHECK(ram[0x3000] == 0x5A && romView[0xA0] == 0x77 && romView[0xA1] == 0x00);
  size_t stateSize = retro_serialize_size_();
  uint8_t *state = malloc(stateSize);
  CHECK(state && stateSize && retro_serialize_(state, stateSize));
  ram[0x3000] = 0x44;
  CHECK(retro_unserialize_(state, stateSize));
  CHECK(ram[0x3000] == 0x5A && romView[0xA0] == 0x77 && romView[0xA1] == 0x00);
  ram[0x3000] = 0x33;
  frames(1);
  CHECK(ram[0x3000] == 0x5A);

  retro_cheat_reset_();
  ram[0x3000] = 0x66;
  frames(1);
  CHECK(ram[0x3000] == 0x66 && romView[0xA0] == original0 && romView[0xA1] == original1);
  CHECK(retro_unserialize_(state, stateSize));
  frames(1);
  CHECK(ram[0x3000] == 0x5A && romView[0xA0] == original0 && romView[0xA1] == original1);

  /* Unload/reload forgets codes; an old state restores RAM without resurrecting them. */
  retro_cheat_set_(0, true, "32003000 00A5");
  retro_cheat_set_(1, true, "60000050 00000077");
  frames(1);
  CHECK(ram[0x3000] == 0xA5 && romView[0xA0] == 0x77);
  retro_unload_game_();
  romView = NULL;
  ram = NULL;
  iwram = NULL;
  CHECK(retro_load_game_(&game));
  ram = retro_get_memory_data_(RETRO_MEMORY_SYSTEM_RAM);
  ramSize = retro_get_memory_size_(RETRO_MEMORY_SYSTEM_RAM);
  CHECK(ram && ramSize >= 0x300C && iwram && romView && romViewSize >= 0xA2);
  ram[0x3000] = 0x11;
  frames(1);
  CHECK(ram[0x3000] == 0x11 && romView[0xA0] == original0 && romView[0xA1] == original1);
  CHECK(retro_unserialize_(state, stateSize));
  frames(1);
  CHECK(ram[0x3000] == 0x5A && romView[0xA0] == original0 && romView[0xA1] == original1);
  retro_cheat_set_(0, true, "32003000 00A5");
  frames(1);
  CHECK(ram[0x3000] == 0xA5 && input_unchanged());

  /* Explicit encrypted/raw directives keep independent decoder contexts across indices. The PARv3
   * encrypted lines are mGBA's doPARv3Assign plaintext vectors; GSAv1 includes a ROM patch. */
  retro_cheat_reset_();
  ram[0x3000] = 0x11;
  ram[0x3001] = 0x12;
  ram[0x3002] = 0x13;
  set32(0x3008, 0x14141414);
  memset(iwram, 0x11, 8);
  retro_cheat_set_(0, true, "!GSAv1\r\n8A6F7662 8669B6A2\r\n3A4C4626 D383C362");
  retro_cheat_set_(1, true, "!PARv3\n7277AF36 43B4F64C\n927B03C9 0F6C7CD4\n8A626942 FE753231");
  retro_cheat_set_(2, true, "!GSAv1\nF3D6B901 510954C4");
  retro_cheat_set_(3, true, "!GSAv1 raw\n02003002 0000006C");
  retro_cheat_set_(4, true, "!PARv3 raw\n04203008 12345678");
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3001] == 0xA5 && ram[0x3002] == 0x6C);
  CHECK(iwram[0] == 0x78 && iwram[1] == 0x11 && iwram[2] == 0x78 && iwram[3] == 0x56);
  CHECK(iwram[4] == 0x78 && iwram[5] == 0x56 && iwram[6] == 0x34 && iwram[7] == 0x12);
  CHECK(get32(0x3008) == 0x12345678 && romView[0xA0] == 0x77 && romView[0xA1] == 0x00);

  /* A bad replacement must leave every old context and the active ROM patch untouched. */
  retro_cheat_set_(0, true, "!GSAv1\n8A6F7662 8669B6A2\nZZZZZZZZ ZZZZZZZZ");
  ram[0x3000] = 0x21;
  ram[0x3001] = 0x22;
  ram[0x3002] = 0x23;
  frames(1);
  CHECK(ram[0x3000] == 0x5A && ram[0x3001] == 0xA5 && ram[0x3002] == 0x6C);
  CHECK(get32(0x3008) == 0x12345678 && romView[0xA0] == 0x77 && romView[0xA1] == 0x00);

  retro_cheat_set_(0, false, NULL);
  retro_cheat_set_(1, false, NULL);
  retro_cheat_set_(3, false, NULL);
  ram[0x3000] = 0x31;
  ram[0x3001] = 0x32;
  ram[0x3002] = 0x33;
  memset(iwram, 0x44, 8);
  set32(0x3008, 0x55555555);
  frames(1);
  CHECK(ram[0x3000] == 0x31 && ram[0x3001] == 0x32 && ram[0x3002] == 0x33);
  CHECK(iwram[0] == 0x44 && iwram[2] == 0x44 && iwram[4] == 0x44 && iwram[7] == 0x44);
  CHECK(get32(0x3008) == 0x12345678 && romView[0xA0] == 0x77 && romView[0xA1] == 0x00);

  retro_cheat_set_(2, false, NULL);
  CHECK(romView[0xA0] == original0 && romView[0xA1] == original1);
  retro_cheat_set_(4, false, NULL);
  set32(0x3008, 0x66666666);
  frames(1);
  CHECK(get32(0x3008) == 0x66666666 && romView[0xA0] == original0 && romView[0xA1] == original1);

  retro_cheat_reset_();
  retro_unload_game_();
  retro_deinit_();
  CHECK(input_unchanged() && file_unchanged(romPath));
  free(state);
  dlclose(so);
  free(rom);
  free(inputCopy);
  puts("armGBA cheat tests passed");
  return 0;
}

/* A bare libretro frontend for testing pokedaisy_gbc_libretro on the desktop: scripted buttons, option values, frame dumps.
 *   pd_lr_host CORE ROM SAVEDIR [-o key=value]... [-p FRAME:BUTTON[:HOLD]]... [-d FRAME:FILE.ppm]... [-n FRAMES] [-R FRAME: unload and load again after it] [-s SAVE.srm]
 *   [-w FRAME:OFFSET:HEX] [-r FRAME:OFFSET:N] (system RAM poke / peek) [-m FRAME:RAM-BINARY] [-b FRAME:ADDRESS:N] (memory-map peek)
 *   [-c FRAME:INDEX:ENABLED:CODE] [-C FRAME] [-S FRAME:STATE] [-L FRAME:STATE] (set/reset cheats, save/load a state)
 *   [-a FRAME:X:Y[:HOLD]] (right-stick signed 16-bit values; PD_ANALOG_LOG=1 logs analog queries)
 * BUTTON: a b select start right left up down r l x y l2 r2 l3. -r: write the frontend's view of the last frame size. CODE '-' is NULL. */
#define _GNU_SOURCE
#include "libretro.h"
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *names[] = {"b", "y", "select", "start", "up", "down", "left", "right", "a", "x", "l", "r", "l2", "r2", "l3", "r3"};
static struct { const char *k, *v; } opts[64];
static int nopts;
static struct { int frame, button, hold; } presses[256];
static int npress;
static struct { int frame, hold, x, y; } analogs[64];
static int nanalog;
/* -w FRAME:OFFSET:HEX - bytes written into the core's system RAM after that frame (a Game Boy core: Color WRAM, C000
 * at 0 and bank N's D000 at N * 0x1000), or read: -r FRAME:OFFSET:N prints N bytes. */
static struct { int frame; long off; char *hex; int n; } pokes[64];
static int npoke;
static struct { int frame; const char *file; } dumps[64];
static int ndump;
static struct { int frame; const char *file, *iwram; } images[8];
static int nimage;
static struct { int frame; unsigned index; bool enabled; const char *code; } cheatSets[64];
static int ncheatSet, cheatResets[64], ncheatReset;
static struct { int frame; const char *file; bool load; } states[16];
static int nstate;
static struct { int frame; unsigned long address; int n; } peeks[128];
static int npeek;
static int frame, lastW, lastH;
static uint16_t shot[1024 * 768];
static const char *saveDir;

static unsigned char *gbWram, *gbaWram, *gbaIwram; // the memory map's GB / GBA working RAM: -w / -r / -m go there
static struct retro_memory_descriptor memoryMap[32];
static unsigned memoryMapCount;
static bool env(unsigned cmd, void *data) {
  if (cmd == RETRO_ENVIRONMENT_SET_MEMORY_MAPS) {
    const struct retro_memory_map *mm = data;
    memoryMapCount = mm->num_descriptors < 32 ? mm->num_descriptors : 32;
    memcpy(memoryMap, mm->descriptors, memoryMapCount * sizeof *memoryMap);
    gbWram = gbaWram = gbaIwram = NULL;
    for (unsigned i = 0; i < mm->num_descriptors; i++) {
      if (mm->descriptors[i].start == 0xC000 && mm->descriptors[i].ptr)
        gbWram = (unsigned char *)mm->descriptors[i].ptr + mm->descriptors[i].offset;
      if (mm->descriptors[i].start == 0x02000000 && mm->descriptors[i].ptr)
        gbaWram = (unsigned char *)mm->descriptors[i].ptr + mm->descriptors[i].offset;
      if (mm->descriptors[i].start == 0x03000000 && mm->descriptors[i].ptr)
        gbaIwram = (unsigned char *)mm->descriptors[i].ptr + mm->descriptors[i].offset;
    }
  }
  switch (cmd) {
  case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(int *)data == RETRO_PIXEL_FORMAT_RGB565;
  case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
  case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = saveDir; return true;
  case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned *)data = 2; return true;
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: return true;
  case RETRO_ENVIRONMENT_GET_VARIABLE: {
    struct retro_variable *v = data;
    for (int i = 0; i < nopts; i++)
      if (!strcmp(opts[i].k, v->key)) { v->value = opts[i].v; return true; }
    return false;
  }
  case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
  case RETRO_ENVIRONMENT_GET_THROTTLE_STATE: {   // PD_FF=1: the frontend says it is fast-forwarding, PD_RW=1: rewinding
    struct retro_throttle_state *t = data;
    t->mode = getenv("PD_RW") ? RETRO_THROTTLE_REWINDING : getenv("PD_FF") ? RETRO_THROTTLE_FAST_FORWARD : RETRO_THROTTLE_VSYNC;
    t->rate = 0;
    return true;
  }
  case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
  default: return false;
  }
}
static void video(const void *d, unsigned w, unsigned h, size_t pitch) {
  lastW = (int)w; lastH = (int)h;
  for (unsigned y = 0; y < h; y++) memcpy(shot + y * w, (const char *)d + y * pitch, w * 2);
}
static void audio_one(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio(const int16_t *d, size_t n) { (void)d; return n; }
static void poll(void) {}
/* -t FRAME:FX:FY[:HOLD] - a finger at (FX, FY), 0..1 of the picture, from FRAME for HOLD frames (default 3): the libretro
 * pointer, as the RG Rotate's diatom passes its panel. */
static struct { int frame, hold; double fx, fy; } touches[64];
static int ntouch;
static int16_t input(unsigned port, unsigned dev, unsigned idx, unsigned id) {
  if (!port && dev == RETRO_DEVICE_ANALOG) {
    int value = 0;
    if (idx == RETRO_DEVICE_INDEX_ANALOG_RIGHT && (id == RETRO_DEVICE_ID_ANALOG_X || id == RETRO_DEVICE_ID_ANALOG_Y)) {
      for (int i = 0; i < nanalog; i++)
        if (frame >= analogs[i].frame && frame < analogs[i].frame + analogs[i].hold)
          value = id == RETRO_DEVICE_ID_ANALOG_X ? analogs[i].x : analogs[i].y;
    }
    if (getenv("PD_ANALOG_LOG"))
      fprintf(stderr, "analog %d %u %u %d\n", frame, idx, id, value);
    return (int16_t)value;
  }
  if (!port && dev == RETRO_DEVICE_POINTER) {
    for (int i = 0; i < ntouch; i++)
      if (frame >= touches[i].frame && frame < touches[i].frame + touches[i].hold) {
        if (id == RETRO_DEVICE_ID_POINTER_PRESSED || id == RETRO_DEVICE_ID_POINTER_COUNT) return 1;
        if (id == RETRO_DEVICE_ID_POINTER_X) return (int16_t)((touches[i].fx * 2 - 1) * 0x7fff);
        if (id == RETRO_DEVICE_ID_POINTER_Y) return (int16_t)((touches[i].fy * 2 - 1) * 0x7fff);
      }
    return 0;
  }
  if (port || dev != RETRO_DEVICE_JOYPAD) return 0;
  int16_t m = 0;
  for (int i = 0; i < npress; i++)
    if (frame >= presses[i].frame && frame < presses[i].frame + presses[i].hold) m |= 1 << presses[i].button;
  return id == RETRO_DEVICE_ID_JOYPAD_MASK ? m : (m >> id) & 1;
}
static unsigned char *mapped_byte(unsigned long address) {
  for (unsigned i = 0; i < memoryMapCount; i++) {
    const struct retro_memory_descriptor *m = &memoryMap[i];
    if (m->ptr && address >= m->start && address - m->start < m->len)
      return (unsigned char *)m->ptr + m->offset + (address - m->start);
  }
  return NULL;
}
static void peek_memory(int at, unsigned long address, int n) {
  fprintf(stderr, "mem %d @0x%lx:", at, address);
  for (int i = 0; i < n; i++) {
    unsigned char *p = mapped_byte(address + (unsigned long)i);
    if (p) fprintf(stderr, " %02x", *p); else fprintf(stderr, " ??");
  }
  fprintf(stderr, "\n");
}
static void write_ppm(const char *f) {
  FILE *o = fopen(f, "wb");
  if (!o) return;
  fprintf(o, "P6\n%d %d\n255\n", lastW, lastH);
  for (int i = 0; i < lastW * lastH; i++) {
    uint16_t p = shot[i];
    unsigned r = p >> 11 & 31, g = p >> 5 & 63, b = p & 31;
    fputc(r << 3 | r >> 2, o); fputc(g << 2 | g >> 4, o); fputc(b << 3 | b >> 2, o);
  }
  fclose(o);
}
int main(int argc, char **argv) {
  if (argc < 4) return 2;
  saveDir = argv[3];
  int frames = 300, reload = 0;
  const char *savefile = NULL;
  for (int i = 4; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-o")) { char *e = strchr(argv[i + 1], '='); *e = 0; opts[nopts].k = argv[i + 1]; opts[nopts++].v = e + 1; }
    else if (!strcmp(argv[i], "-p")) {
      int f, h = 3; char b[16];
      if (sscanf(argv[i + 1], "%d:%15[a-z0-9]:%d", &f, b, &h) < 2) return 2;
      int k = -1;
      for (int j = 0; j < 16; j++) if (!strcmp(names[j], b)) k = j;
      if (k < 0) return 2;
      presses[npress].frame = f; presses[npress].button = k; presses[npress++].hold = h;
    } else if (!strcmp(argv[i], "-a")) {
      int hold = 3;
      if (nanalog >= 64 || sscanf(argv[i + 1], "%d:%d:%d:%d", &analogs[nanalog].frame, &analogs[nanalog].x,
                                  &analogs[nanalog].y, &hold) < 3) return 2;
      analogs[nanalog++].hold = hold;
    } else if (!strcmp(argv[i], "-d")) { char *c = strchr(argv[i + 1], ':'); *c = 0; dumps[ndump].frame = atoi(argv[i + 1]); dumps[ndump++].file = c + 1; }
    else if (!strcmp(argv[i], "-m")) {
      char *a = argv[i + 1], *c = strchr(a, ':'), *c2 = c ? strchr(c + 1, ':') : NULL;
      if (!c) return 2;
      *c = 0;
      images[nimage].frame = atoi(a);
      images[nimage].file = c + 1;
      if (c2) { *c2 = 0; images[nimage].iwram = c2 + 1; }
      nimage++;
    }
    else if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "-r")) {
      char *a = argv[i + 1], *c1 = strchr(a, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
      if (!c2) return 2;
      *c1 = *c2 = 0;
      pokes[npoke].frame = atoi(a);
      pokes[npoke].off = strtol(c1 + 1, NULL, 0);
      if (argv[i][1] == 'w') pokes[npoke].hex = c2 + 1; else pokes[npoke].n = atoi(c2 + 1);
      npoke++;
    }
    else if (!strcmp(argv[i], "-t")) {
      int hold = 3;
      if (sscanf(argv[i + 1], "%d:%lf:%lf:%d", &touches[ntouch].frame, &touches[ntouch].fx, &touches[ntouch].fy, &hold) < 3) return 2;
      touches[ntouch++].hold = hold;
    }
    else if (!strcmp(argv[i], "-c")) {
      char *a = argv[i + 1], *c1 = strchr(a, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL, *c3 = c2 ? strchr(c2 + 1, ':') : NULL;
      if (!c3 || ncheatSet >= 64) return 2;
      *c1 = *c2 = *c3 = 0;
      cheatSets[ncheatSet].frame = atoi(a);
      cheatSets[ncheatSet].index = (unsigned)strtoul(c1 + 1, NULL, 0);
      cheatSets[ncheatSet].enabled = atoi(c2 + 1) != 0;
      cheatSets[ncheatSet++].code = !strcmp(c3 + 1, "-") ? NULL : c3 + 1;
    }
    else if (!strcmp(argv[i], "-C")) {
      if (ncheatReset >= 64) return 2;
      cheatResets[ncheatReset++] = atoi(argv[i + 1]);
    }
    else if (!strcmp(argv[i], "-S") || !strcmp(argv[i], "-L")) {
      char *a = argv[i + 1], *c = strchr(a, ':');
      if (!c || nstate >= 16) return 2;
      *c = 0;
      states[nstate].frame = atoi(a);
      states[nstate].file = c + 1;
      states[nstate++].load = argv[i][1] == 'L';
    }
    else if (!strcmp(argv[i], "-b")) {
      char *a = argv[i + 1], *c1 = strchr(a, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
      if (!c2 || npeek >= 128) return 2;
      *c1 = *c2 = 0;
      peeks[npeek].frame = atoi(a);
      peeks[npeek].address = strtoul(c1 + 1, NULL, 0);
      peeks[npeek++].n = atoi(c2 + 1);
    }
    else if (!strcmp(argv[i], "-n")) frames = atoi(argv[i + 1]);
    else if (!strcmp(argv[i], "-R")) reload = atoi(argv[i + 1]);
    else if (!strcmp(argv[i], "-s")) savefile = argv[i + 1];
  }
  void *so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!so) { fprintf(stderr, "%s\n", dlerror()); return 1; }
#define SYM(n) __typeof__(&n) n##_ = dlsym(so, #n)
  SYM(retro_set_environment); SYM(retro_set_video_refresh); SYM(retro_set_audio_sample); SYM(retro_set_audio_sample_batch);
  SYM(retro_set_input_poll); SYM(retro_set_input_state); SYM(retro_init); SYM(retro_load_game); SYM(retro_run);
  SYM(retro_get_system_av_info); SYM(retro_get_memory_data); SYM(retro_get_memory_size); SYM(retro_unload_game); SYM(retro_deinit);
  SYM(retro_cheat_reset); SYM(retro_cheat_set); SYM(retro_serialize_size); SYM(retro_serialize); SYM(retro_unserialize);
  retro_set_environment_(env); retro_init_();
  retro_set_video_refresh_(video); retro_set_audio_sample_(audio_one); retro_set_audio_sample_batch_(audio);
  retro_set_input_poll_(poll); retro_set_input_state_(input);
  if (ncheatSet || ncheatReset) {
    retro_cheat_reset_();
    retro_cheat_set_(0, false, NULL);
  }
  FILE *f = fopen(argv[2], "rb");
  if (!f) return 1;
  fseek(f, 0, SEEK_END); long len = ftell(f); rewind(f);
  void *rom = malloc(len);
  if (fread(rom, 1, len, f) != (size_t)len) return 1;
  fclose(f);
  struct retro_game_info gi = {argv[2], rom, (size_t)len, NULL};
  if (!retro_load_game_(&gi)) { fprintf(stderr, "load failed\n"); return 1; }
  if (savefile) { // the frontend's half of a battery save: the file into the core's save memory
    void *m = retro_get_memory_data_(RETRO_MEMORY_SAVE_RAM);
    size_t n = retro_get_memory_size_(RETRO_MEMORY_SAVE_RAM);
    FILE *sf = fopen(savefile, "rb");
    if (m && sf) { size_t got = fread(m, 1, n, sf); fprintf(stderr, "save: %zu of %zu bytes\n", got, n); }
    if (sf) fclose(sf);
  }
  struct retro_system_av_info av;
  retro_get_system_av_info_(&av);
  fprintf(stderr, "av %ux%u fps %.2f\n", av.geometry.base_width, av.geometry.base_height, av.timing.fps);
  for (frame = 0; frame < frames; frame++) {
    retro_run_();
    for (int i = 0; i < nimage; i++) if (images[i].frame == frame) {
      unsigned char *m = retro_get_memory_data_(RETRO_MEMORY_SYSTEM_RAM);
      size_t size = retro_get_memory_size_(RETRO_MEMORY_SYSTEM_RAM);
      if (gbaWram) { m = gbaWram; size = 0x40000; }
      FILE *in = fopen(images[i].file, "rb");
      if (m && in) { size_t got = fread(m, 1, size, in); fprintf(stderr, "RAM image: %zu of %zu bytes\n", got, size); }
      if (in) fclose(in);
      if (images[i].iwram && gbaIwram) {
        in = fopen(images[i].iwram, "rb");
        if (in) { size_t got = fread(gbaIwram, 1, 0x8000, in); fprintf(stderr, "IRAM image: %zu of 32768 bytes\n", got); fclose(in); }
      }
    }
    for (int i = 0; i < ndump; i++) if (dumps[i].frame == frame) write_ppm(dumps[i].file);
    for (int i = 0; i < npoke; i++) {
      if (pokes[i].frame != frame) continue;
      unsigned char *m = retro_get_memory_data_(RETRO_MEMORY_SYSTEM_RAM);
      size_t sz = retro_get_memory_size_(RETRO_MEMORY_SYSTEM_RAM);
      if (!m && gbWram) { m = gbWram; sz = 0x8000; }
      if (!m && gbaWram) { m = gbaWram; sz = 0x40000; }
      if (!m) { fprintf(stderr, "no system RAM\n"); continue; }
      if (pokes[i].hex) {
        for (size_t k = 0; pokes[i].hex[2 * k] && pokes[i].hex[2 * k + 1]; k++) {
          char b[3] = {pokes[i].hex[2 * k], pokes[i].hex[2 * k + 1], 0};
          if ((size_t)pokes[i].off + k < sz) m[pokes[i].off + k] = (unsigned char)strtol(b, NULL, 16);
        }
      } else {
        fprintf(stderr, "ram %d @0x%lx:", frame, pokes[i].off);
        for (int k = 0; k < pokes[i].n && (size_t)pokes[i].off + k < sz; k++) fprintf(stderr, " %02x", m[pokes[i].off + k]);
        fprintf(stderr, "\n");
      }
    }
    for (int i = 0; i < ncheatSet; i++) if (cheatSets[i].frame == frame)
      retro_cheat_set_(cheatSets[i].index, cheatSets[i].enabled, cheatSets[i].code);
    for (int i = 0; i < ncheatReset; i++) if (cheatResets[i] == frame)
      retro_cheat_reset_();
    for (int i = 0; i < nstate; i++) {
      if (states[i].frame != frame) continue;
      FILE *sf = fopen(states[i].file, states[i].load ? "rb" : "wb");
      if (!sf) { fprintf(stderr, "state open failed: %s\n", states[i].file); return 1; }
      if (states[i].load) {
        fseek(sf, 0, SEEK_END); long n = ftell(sf); rewind(sf);
        void *state = n > 0 ? malloc((size_t)n) : NULL;
        bool ok = state && fread(state, 1, (size_t)n, sf) == (size_t)n;
        if (ok) ok = retro_unserialize_(state, (size_t)n);
        free(state);
        if (!ok) { fclose(sf); fprintf(stderr, "state load failed: %s\n", states[i].file); return 1; }
      } else {
        size_t n = retro_serialize_size_();
        void *state = n ? malloc(n) : NULL;
        bool ok = state && retro_serialize_(state, n) && fwrite(state, 1, n, sf) == n;
        free(state);
        if (!ok) { fclose(sf); fprintf(stderr, "state save failed: %s\n", states[i].file); return 1; }
      }
      fclose(sf);
    }
    for (int i = 0; i < npeek; i++) if (peeks[i].frame == frame)
      peek_memory(frame, peeks[i].address, peeks[i].n);
    if (reload && frame == reload) { // unload and load the same game again in this process, as the resident frontend does
      retro_unload_game_();
      if (!retro_load_game_(&gi)) { fprintf(stderr, "reload failed\n"); return 1; }
    }
  }
  retro_unload_game_();
  if (ncheatSet || ncheatReset) {
    retro_cheat_reset_();
    retro_cheat_set_(0, false, NULL);
  }
  retro_deinit_();
  free(rom);
  return 0;
}

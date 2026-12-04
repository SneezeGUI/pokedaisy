/* Indexed libretro cheats over mGBA's cheat device. GPL-3.0, see ../NOTICE. */
#include "pd_cheats.h"

#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mgba/core/cheats.h>
#include <mgba/core/core.h>
#include <mgba/internal/gb/cheats.h>
#include <mgba/internal/gba/cheats.h>
#include "gba/cheats/gameshark.h"

static bool hex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool hex_n(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (!hex(s[i]))
      return false;
  return true;
}

static bool game_genie(const char *s, size_t n) {
  if (n != 7 && n != 11)
    return false;
  if (s[3] != '-' || (n == 11 && s[7] != '-'))
    return false;
  for (size_t i = 0; i < n; i++)
    if (i != 3 && i != 7 && !hex(s[i]))
      return false;
  return true;
}

static bool add_gb_token(struct mCheatSet *set, const char *s, size_t n) {
  if (n == 8 && hex_n(s, n))
    return mCheatAddLine(set, s, GB_CHEAT_GAMESHARK);
  if (game_genie(s, n))
    return mCheatAddLine(set, s, GB_CHEAT_GAME_GENIE);
  if (n == 7 && s[4] == ':' && hex_n(s, 4) && hex_n(s + 5, 2)) {
    char address[5] = {s[0], s[1], s[2], s[3], 0};
    char value[3] = {s[5], s[6], 0};
    unsigned a = (unsigned)strtoul(address, NULL, 16);
    unsigned v = (unsigned)strtoul(value, NULL, 16);
    char shark[9];
    snprintf(shark, sizeof shark, "01%02X%02X%02X", v & 0xFF, a & 0xFF, (a >> 8) & 0xFF);
    return mCheatAddLine(set, shark, GB_CHEAT_GAMESHARK);
  }
  return false;
}

static bool add_gb_code(struct mCheatSet *set, char *code) {
  char *p = code;
  while (*p) {
    while (*p && (isspace((unsigned char)*p) || *p == '+'))
      *p++ = 0;
    if (!*p)
      break;
    char *token = p;
    while (*p && !isspace((unsigned char)*p) && *p != '+')
      p++;
    size_t n = (size_t)(p - token);
    char saved = *p;
    *p = 0;
    bool ok = add_gb_token(set, token, n);
    *p = saved;
    if (!ok)
      return false;
  }
  return true;
}

static bool gba_directive(struct mCheatSet *set, char **code, int *type) {
  if ((*code)[0] != '!')
    return true;
  char *end = strchr(*code, '\n');
  if (!end)
    return false;
  size_t length = (size_t)(end - *code);
  if (length && (*code)[length - 1] == '\r')
    length--;
  static const struct {
    const char *text;
    enum GBACheatGameSharkVersion version;
    enum GBACheatType type;
  } directives[] = {
      {"!GSAv1", GBA_GS_GSAV1, GBA_CHEAT_GAMESHARK},
      {"!GSAv1 raw", GBA_GS_GSAV1_RAW, GBA_CHEAT_GAMESHARK},
      {"!PARv3", GBA_GS_PARV3, GBA_CHEAT_PRO_ACTION_REPLAY},
      {"!PARv3 raw", GBA_GS_PARV3_RAW, GBA_CHEAT_PRO_ACTION_REPLAY},
  };
  for (size_t i = 0; i < sizeof directives / sizeof *directives; i++) {
    if (strlen(directives[i].text) != length || memcmp(*code, directives[i].text, length))
      continue;
    GBACheatSetGameSharkVersion((struct GBACheatSet *)set, directives[i].version);
    *type = directives[i].type;
    *code = end + 1;
    return true;
  }
  return false;
}

static bool add_gba_code(struct mCheatSet *set, char *code) {
  int type = GBA_CHEAT_AUTODETECT;
  if (!gba_directive(set, &code, &type))
    return false;
  static const char separators[] = "+ \t\r\n\v\f";
  char *save = NULL;
  for (char *token = strtok_r(code, separators, &save); token; token = strtok_r(NULL, separators, &save)) {
    size_t n = strlen(token);
    char normalized[18];
    const char *line = token;
    if ((n == 12 || n == 16) && hex_n(token, n)) {
      memcpy(normalized, token, 8);
      normalized[8] = ' ';
      memcpy(normalized + 9, token + 8, n - 8);
      normalized[n + 1] = 0;
      line = normalized;
    } else if (n == 8 && hex_n(token, n)) {
      char *value = strtok_r(NULL, separators, &save);
      size_t size = value ? strlen(value) : 0;
      if (!value || (size != 4 && size != 8) || !hex_n(value, size))
        return false;
      memcpy(normalized, token, 8);
      normalized[8] = ' ';
      memcpy(normalized + 9, value, size);
      normalized[size + 9] = 0;
      line = normalized;
    }
    if (!mCheatAddLine(set, line, type))
      return false;
  }
  return true;
}

static void clear_device(struct mCore *core) {
  if (!core || !core->cheatDevice)
    return;
  struct mCheatDevice *device = core->cheatDevice(core);
  if (!device)
    return;
  while (mCheatSetsSize(&device->cheats)) {
    struct mCheatSet *set = *mCheatSetsGetPointer(&device->cheats, 0);
    set->enabled = false;
    mCheatRefresh(device, set);
    mCheatRemoveSet(device, set);
    mCheatSetDeinit(set);
  }
}

void pd_cheats_refresh(struct mCore *core) {
  if (!core || !core->cheatDevice)
    return;
  struct mCheatDevice *device = core->cheatDevice(core);
  if (!device)
    return;
  for (size_t i = 0; i < mCheatSetsSize(&device->cheats); i++) {
    struct mCheatSet *set = *mCheatSetsGetPointer(&device->cheats, i);
    mCheatRefresh(device, set);
  }
}

static bool apply(struct pd_cheats *cheats, struct mCore *core) {
  if (!core || !core->cheatDevice || !core->platform)
    return false;
  struct mCheatDevice *device = core->cheatDevice(core);
  if (!device || !device->createSet)
    return false;

  bool gb = core->platform(core) == mPLATFORM_GB;
  struct mCheatSet **replacement = cheats->count ? calloc(cheats->count, sizeof *replacement) : NULL;
  if (cheats->count && !replacement)
    return false;
  size_t replacementCount = 0;
  for (size_t i = 0; i < cheats->count; i++) {
    if (!cheats->entries[i].enabled || !cheats->entries[i].code || !*cheats->entries[i].code)
      continue;
    struct mCheatSet *set = device->createSet(device, NULL);
    if (!set)
      goto fail;
    replacement[replacementCount++] = set;
    char *code = strdup(cheats->entries[i].code);
    if (!code)
      goto fail;
    bool ok = gb ? add_gb_code(set, code) : add_gba_code(set, code);
    free(code);
    if (!ok)
      goto fail;
  }

  clear_device(core);
  for (size_t i = 0; i < replacementCount; i++) {
    mCheatAddSet(device, replacement[i]);
    mCheatRefresh(device, replacement[i]);
  }
  free(replacement);
  return true;

fail:
  for (size_t i = 0; i < replacementCount; i++)
    mCheatSetDeinit(replacement[i]);
  free(replacement);
  return false;
}

bool pd_cheats_set(struct pd_cheats *cheats, struct mCore *core, unsigned index, bool enabled, const char *code) {
  if (!cheats || !core || index == UINT_MAX)
    return false;
  size_t count = (size_t)index + 1;
  if (!count || count > SIZE_MAX / sizeof *cheats->entries)
    return false;
  char *copy = code ? strdup(code) : NULL;
  if (code && !copy)
    return false;

  struct pd_cheats updated = {cheats->entries, cheats->count};
  bool grew = count > cheats->count;
  if (grew) {
    updated.entries = malloc(count * sizeof *updated.entries);
    if (!updated.entries) {
      free(copy);
      return false;
    }
    if (cheats->count)
      memcpy(updated.entries, cheats->entries, cheats->count * sizeof *updated.entries);
    memset(updated.entries + cheats->count, 0, (count - cheats->count) * sizeof *updated.entries);
    updated.count = count;
  }

  char *old = updated.entries[index].code;
  bool oldEnabled = updated.entries[index].enabled;
  updated.entries[index].code = copy;
  updated.entries[index].enabled = enabled;
  if (!apply(&updated, core)) {
    updated.entries[index].code = old;
    updated.entries[index].enabled = oldEnabled;
    if (grew)
      free(updated.entries);
    free(copy);
    return false;
  }
  if (grew) {
    free(cheats->entries);
    cheats->entries = updated.entries;
    cheats->count = updated.count;
  }
  free(old);
  return true;
}

void pd_cheats_reset(struct pd_cheats *cheats, struct mCore *core) {
  if (!cheats)
    return;
  clear_device(core);
  for (size_t i = 0; i < cheats->count; i++)
    free(cheats->entries[i].code);
  free(cheats->entries);
  cheats->entries = NULL;
  cheats->count = 0;
}

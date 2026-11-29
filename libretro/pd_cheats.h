/* Indexed libretro cheats over mGBA's cheat device. GPL-3.0, see ../NOTICE. */
#ifndef PD_CHEATS_H
#define PD_CHEATS_H

#include <stdbool.h>
#include <stddef.h>

struct mCore;

struct pd_cheat_entry {
  char *code;
  bool enabled;
};

struct pd_cheats {
  struct pd_cheat_entry *entries;
  size_t count;
};

bool pd_cheats_set(struct pd_cheats *cheats, struct mCore *core, unsigned index, bool enabled, const char *code);
void pd_cheats_reset(struct pd_cheats *cheats, struct mCore *core);
void pd_cheats_refresh(struct mCore *core);

#endif

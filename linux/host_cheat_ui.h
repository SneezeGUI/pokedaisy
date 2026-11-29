#ifndef POCKET_HOST_CHEAT_UI_H
#define POCKET_HOST_CHEAT_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "host_cheats.h"
#include "pd_canvas.h"
#include "pd_menu.h"

typedef bool (*pd_host_cheat_edit_text)(void *ctx, const char *hint, const char *initial, int max, bool multiline,
                                        char *out, size_t outLen);

enum pd_host_cheat_platform {
  PD_HOST_CHEAT_GB,
  PD_HOST_CHEAT_GBA,
  PD_HOST_CHEAT_DS,
};

struct pd_host_cheat_ui;

struct pd_host_cheat_ui_host {
  enum pd_host_cheat_platform platform;
  bool masterEnabled;
  pd_host_cheat_edit_text editText;
  void *editCtx;
  bool (*saveMaster)(void *ctx, bool enabled);
  void (*changed)(void *ctx);
  void (*notice)(void *ctx, const char *text);
  void *ctx;
};

/* The ROM is streamed for its CRC before the Android-compatible store is loaded. */
struct pd_host_cheat_ui *pd_host_cheat_ui_open(const char *dataDir, const char *romPath, const char *title,
                                               const struct pd_host_cheat_ui_host *host);
void pd_host_cheat_ui_close(struct pd_host_cheat_ui *ui);
/* True only when B or BACK / CLOSE closes the root cheat list. */
bool pd_host_cheat_ui_keys(struct pd_host_cheat_ui *ui, unsigned down);
void pd_host_cheat_ui_pointer(struct pd_host_cheat_ui *ui, int x, int y, bool click, int wheel);
/* Returns and clears a BACK / CLOSE request made by pointer input. */
bool pd_host_cheat_ui_take_close_request(struct pd_host_cheat_ui *ui);
void pd_host_cheat_ui_draw(struct pd_host_cheat_ui *ui, struct pd_canvas *canvas);
struct pd_menu *pd_host_cheat_ui_menu(struct pd_host_cheat_ui *ui);
const struct pd_cheat_list *pd_host_cheat_ui_list(const struct pd_host_cheat_ui *ui);
uint32_t pd_host_cheat_ui_crc(const struct pd_host_cheat_ui *ui);

/* Strict syntax validation only; it does not prove that a runtime engine accepts a code. */
bool pd_host_cheat_gba_validator(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                                 char *detectedDirective, bool *lineValid);
bool pd_host_cheat_gb_validator(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                                char *detectedDirective, bool *lineValid);

typedef void (*pd_host_cheat_reset_fn)(void *ctx);
typedef void (*pd_host_cheat_set_fn)(void *ctx, unsigned index, bool enabled, const char *code);
/* Resets first, then submits multiline code at stable sparse list indices.
 * A nonempty GBA directive is emitted as !DIRECTIVE\n before its bare code lines. */
bool pd_host_cheat_core_apply(const struct pd_cheat_list *list, void *ctx, pd_host_cheat_reset_fn reset,
                              pd_host_cheat_set_fn set, size_t *applied);

#endif

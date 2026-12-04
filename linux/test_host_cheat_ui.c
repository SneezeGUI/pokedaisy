#include "host_cheat_ui.h"

#include "host_state.h"
#include "library.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void pd_menu_init(struct pd_menu *m, const char *title, const char *const *items, int count) {
  memset(m, 0, sizeof *m);
  m->title = title;
  m->items = items;
  m->count = count;
  m->pressed = -1;
}
void pd_menu_draw(struct pd_menu *m, struct pd_canvas *c) {
  (void)m;
  (void)c;
}
void pd_menu_move(struct pd_menu *m, int delta) {
  if (m->count)
    m->selected = (m->selected + delta + m->count) % m->count;
}
int pd_menu_touch(struct pd_menu *m, int x, int y, bool down) {
  (void)m;
  (void)x;
  (void)y;
  (void)down;
  return -1;
}

struct harness {
  bool master, allowMasterSave;
  unsigned changed;
  const char *name, *code;
  bool sawMultiline;
  int nameMax;
  size_t nameOutLen;
  char notice[512];
};

static size_t utf8_characters(const char *text) {
  size_t count = 0;
  for (const unsigned char *p = (const unsigned char *)text; *p; p++)
    count += (*p & 0xC0) != 0x80;
  return count;
}

static bool edit_text(void *ctx, const char *hint, const char *initial, int max, bool multiline, char *out,
                      size_t outLen) {
  (void)initial;
  struct harness *h = ctx;
  bool name = strstr(hint, "NAME") != NULL;
  const char *text = name ? h->name : h->code;
  if (name) {
    h->nameMax = max;
    h->nameOutLen = outLen;
  }
  if (!text || utf8_characters(text) > (size_t)max || strlen(text) >= outLen)
    return false;
  h->sawMultiline |= multiline;
  strcpy(out, text);
  return true;
}
static bool save_master(void *ctx, bool enabled) {
  struct harness *h = ctx;
  if (!h->allowMasterSave)
    return false;
  h->master = enabled;
  return true;
}
static void changed(void *ctx) { ((struct harness *)ctx)->changed++; }
static void notice(void *ctx, const char *text) { snprintf(((struct harness *)ctx)->notice, 512, "%s", text); }

static struct pd_host_cheat_ui_host make_host(struct harness *h, enum pd_host_cheat_platform platform) {
  h->allowMasterSave = true;
  return (struct pd_host_cheat_ui_host){.platform = platform,
                                       .masterEnabled = h->master,
                                       .editText = edit_text,
                                       .editCtx = h,
                                       .saveMaster = save_master,
                                       .changed = changed,
                                       .notice = notice,
                                       .ctx = h};
}

static void make_path(char *out, size_t size, const char *dir, const char *name) {
  int n = snprintf(out, size, "%s/%s", dir, name);
  assert(n > 0 && (size_t)n < size);
}
static void write_file(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  assert(f);
  size_t n = strlen(text);
  assert(fwrite(text, 1, n, f) == n);
  assert(!fclose(f));
}
static void make_rom(const char *dir) {
  char path[PATH_MAX];
  make_path(path, sizeof path, dir, "game.gba");
  write_file(path, "original ROM bytes with a longer suffix for streaming CRC");
}
static void rom_path(const char *dir, char *out, size_t size) { make_path(out, size, dir, "game.gba"); }

static void choose(struct pd_host_cheat_ui *ui, int row) {
  struct pd_menu *menu = pd_host_cheat_ui_menu(ui);
  assert(menu && row >= 0 && row < menu->count);
  menu->selected = row;
  assert(!pd_host_cheat_ui_keys(ui, LIB_A));
}
static bool click_row(struct pd_host_cheat_ui *ui, int row) {
  struct pd_canvas canvas = {.w = 320, .h = 240};
  pd_host_cheat_ui_draw(ui, &canvas);
  struct pd_menu *menu = pd_host_cheat_ui_menu(ui);
  assert(menu && row >= 0 && row < menu->count);
  pd_host_cheat_ui_pointer(ui, 20, 49 + row * 18, true, 0);
  return pd_host_cheat_ui_take_close_request(ui);
}
static void add_current(struct pd_host_cheat_ui *ui, struct harness *h, const char *name, const char *code,
                        bool gameshark) {
  h->name = name;
  h->code = code;
  choose(ui, 1);
  choose(ui, 0);
  if (gameshark) {
    pd_host_cheat_ui_menu(ui)->selected = 1;
    assert(!pd_host_cheat_ui_keys(ui, LIB_RIGHT));
  }
  bool gba = pd_host_cheat_ui_menu(ui)->count == 5;
  choose(ui, gba ? 2 : 1);
  choose(ui, gba ? 3 : 2);
}
static void test_gba_menu_and_failure(void) {
  char dir[] = "/tmp/pd-cheat-ui-gba-XXXXXX";
  assert(mkdtemp(dir));
  make_rom(dir);
  char rom[PATH_MAX];
  rom_path(dir, rom, sizeof rom);
  struct harness h = {.name = "Money", .code = "12345678 9ABCDEF0"};
  struct pd_host_cheat_ui_host host = make_host(&h, PD_HOST_CHEAT_GBA);
  struct pd_host_cheat_ui *ui = pd_host_cheat_ui_open(dir, rom, "game", &host);
  assert(ui && !pd_host_cheat_ui_list(ui)->masterEnabled && !pd_host_cheat_ui_list(ui)->count);
  add_current(ui, &h, "Money", "12345678 9ABCDEF0", true);
  const struct pd_cheat_list *list = pd_host_cheat_ui_list(ui);
  assert(list->count == 1 && list->cheats[0].enabled && !strcmp(list->cheats[0].directive, "GSAv1"));
  assert(h.sawMultiline && h.changed == 1 && strstr(h.notice, "engine compatibility unverified"));

  struct pd_cheat_list stored;
  pd_cheats_init(&stored);
  assert(pd_cheats_load(dir, pd_host_cheat_ui_crc(ui), &stored));
  assert(stored.count == 1 && stored.cheats[0].enabled && !stored.masterEnabled);
  pd_cheats_free(&stored);

  choose(ui, 0);
  assert(h.master && pd_host_cheat_ui_list(ui)->masterEnabled && h.changed == 2);
  choose(ui, 3);
  assert(!pd_host_cheat_ui_list(ui)->cheats[0].enabled && h.changed == 3);

  assert(!pd_host_cheat_ui_keys(ui, LIB_X));
  choose(ui, 0);
  assert(pd_host_cheat_ui_list(ui)->count == 1);
  assert(!pd_host_cheat_ui_keys(ui, LIB_X));
  choose(ui, 1);
  assert(!pd_host_cheat_ui_list(ui)->count && h.changed == 4);

  add_current(ui, &h, "Bad", "02000000 00000001\nNOT A CODE", false);
  assert(!pd_host_cheat_ui_list(ui)->count && h.changed == 4 && strstr(h.notice, "nothing added"));
  choose(ui, 4);

  choose(ui, 0);
  assert(!pd_host_cheat_ui_list(ui)->masterEnabled && !h.master);
  h.allowMasterSave = false;
  unsigned changes = h.changed;
  choose(ui, 0);
  assert(!pd_host_cheat_ui_list(ui)->masterEnabled && !h.master && h.changed == changes);
  assert(strstr(h.notice, "save failed"));

  char cheatsPath[PATH_MAX];
  make_path(cheatsPath, sizeof cheatsPath, dir, "cheats");
  assert(!rmdir(cheatsPath));
  write_file(cheatsPath, "not a directory");
  add_current(ui, &h, "Cannot save", "02000000 00000001", false);
  assert(!pd_host_cheat_ui_list(ui)->count && h.changed == changes && strstr(h.notice, "unchanged"));

  pd_host_cheat_ui_close(ui);
  assert(!unlink(cheatsPath));
  assert(!unlink(rom));
  assert(!rmdir(dir));
}

static void test_ds_add_import_and_persistence(void) {
  char dir[] = "/tmp/pd-cheat-ui-ds-XXXXXX";
  assert(mkdtemp(dir));
  make_rom(dir);
  char rom[PATH_MAX];
  rom_path(dir, rom, sizeof rom);
  struct harness h = {0};
  struct pd_host_cheat_ui_host host = make_host(&h, PD_HOST_CHEAT_DS);
  struct pd_host_cheat_ui *ui = pd_host_cheat_ui_open(dir, rom, "game", &host);
  assert(ui);
  add_current(ui, &h, "DS", "94000130 FCFF0000\n02000000 000003E7", false);
  assert(pd_host_cheat_ui_list(ui)->count == 1 && h.sawMultiline);
  add_current(ui, &h, "GBA not DS", "82025838 FFFF", false);
  assert(pd_host_cheat_ui_list(ui)->count == 1 && strstr(h.notice, "nothing added"));
  choose(ui, 3);

  char cheatsDir[PATH_MAX], importDir[PATH_MAX], importFile[PATH_MAX];
  make_path(cheatsDir, sizeof cheatsDir, dir, "cheats");
  make_path(importDir, sizeof importDir, dir, "cheats/import");
  assert(!mkdir(cheatsDir, 0700) || access(cheatsDir, F_OK) == 0);
  assert(!mkdir(importDir, 0700));
  make_path(importFile, sizeof importFile, importDir, "sample.cht");
  write_file(importFile,
             "cheats = 2\ncheat0_desc = \"Imported\"\ncheat0_code = \"02000004 0000002A\"\n"
             "cheat0_enable = true\ncheat1_desc = \"Bad\"\ncheat1_code = \"1234\"\n");
  choose(ui, 2);
  choose(ui, 0);
  const struct pd_cheat_list *list = pd_host_cheat_ui_list(ui);
  assert(list->count == 2 && !list->cheats[1].enabled && !strcmp(list->cheats[1].name, "Imported"));
  assert(strstr(h.notice, "1 added OFF") && strstr(h.notice, "1 bad cheat"));

  uint32_t crc = pd_host_cheat_ui_crc(ui);
  pd_host_cheat_ui_close(ui);
  struct pd_cheat_list stored;
  pd_cheats_init(&stored);
  assert(pd_cheats_load(dir, crc, &stored));
  assert(stored.count == 2 && !stored.cheats[1].enabled && !stored.masterEnabled);
  pd_cheats_free(&stored);

  assert(!unlink(importFile));
  assert(!rmdir(importDir));
  char store[PATH_MAX];
  assert(pd_cheats_store_path(dir, crc, store, sizeof store));
  assert(!unlink(store));
  assert(!rmdir(cheatsDir));
  assert(!unlink(rom));
  assert(!rmdir(dir));
}

static void test_utf8_name_storage(void) {
  char dir[] = "/tmp/pd-cheat-ui-utf8-XXXXXX";
  assert(mkdtemp(dir));
  make_rom(dir);
  char rom[PATH_MAX];
  rom_path(dir, rom, sizeof rom);
  char name[48 * 2 + 1];
  for (size_t i = 0; i < 48; i++)
    memcpy(name + i * 2, "\xC3\xA9", 2);
  name[sizeof name - 1] = 0;
  struct harness h = {0};
  struct pd_host_cheat_ui_host host = make_host(&h, PD_HOST_CHEAT_GBA);
  struct pd_host_cheat_ui *ui = pd_host_cheat_ui_open(dir, rom, "game", &host);
  assert(ui);
  add_current(ui, &h, name, "02000000 00000001", false);
  const struct pd_cheat_list *list = pd_host_cheat_ui_list(ui);
  assert(h.nameMax == 95 && h.nameOutLen == 95 * 4 + 1);
  assert(list->count == 1 && utf8_characters(list->cheats[0].name) == 48);
  assert(strlen(list->cheats[0].name) == sizeof name - 1 && !strcmp(list->cheats[0].name, name));
  uint32_t crc = pd_host_cheat_ui_crc(ui);
  pd_host_cheat_ui_close(ui);

  struct pd_cheat_list stored;
  pd_cheats_init(&stored);
  assert(pd_cheats_load(dir, crc, &stored));
  assert(stored.count == 1 && !strcmp(stored.cheats[0].name, name));
  pd_cheats_free(&stored);
  char store[PATH_MAX], cheatsDir[PATH_MAX];
  assert(pd_cheats_store_path(dir, crc, store, sizeof store));
  make_path(cheatsDir, sizeof cheatsDir, dir, "cheats");
  assert(!unlink(store));
  assert(!rmdir(cheatsDir));
  assert(!unlink(rom));
  assert(!rmdir(dir));
}

static void test_pointer_open_back_and_close(void) {
  char dir[] = "/tmp/pd-cheat-ui-pointer-open-XXXXXX";
  assert(mkdtemp(dir));
  make_rom(dir);
  char rom[PATH_MAX];
  rom_path(dir, rom, sizeof rom);
  struct harness h = {0};
  struct pd_host_cheat_ui_host host = make_host(&h, PD_HOST_CHEAT_GBA);
  struct pd_host_cheat_ui *ui = pd_host_cheat_ui_open(dir, rom, "game", &host);
  assert(ui);
  struct pd_menu *menu = pd_host_cheat_ui_menu(ui);
  assert(menu->count == 5 && !strcmp(menu->items[3], "REMOVE MODE") && !strcmp(menu->items[4], "BACK / CLOSE"));
  for (int x = 320 - 11; x < 320 - 7; x++) {
    pd_host_cheat_ui_pointer(ui, x, 49 + 18, true, 0);
    assert(!strncmp(menu->title, "CHEATS", 6) && !pd_host_cheat_ui_take_close_request(ui));
  }
  assert(!click_row(ui, 3) && strstr(h.notice, "No cheats"));
  assert(!click_row(ui, 1));
  assert(strstr(pd_host_cheat_ui_menu(ui)->title, "ADD GBA CHEAT"));
  assert(!click_row(ui, 4));
  assert(pd_host_cheat_ui_menu(ui)->count == 5);
  assert(pd_host_cheat_ui_keys(ui, LIB_B));
  pd_host_cheat_ui_menu(ui)->selected = 4;
  assert(pd_host_cheat_ui_keys(ui, LIB_A));
  assert(click_row(ui, 4));
  assert(!pd_host_cheat_ui_take_close_request(ui));
  pd_host_cheat_ui_close(ui);
  assert(!unlink(rom));
  assert(!rmdir(dir));
}

static void test_pointer_remove_cancel_confirm(void) {
  char dir[] = "/tmp/pd-cheat-ui-pointer-remove-XXXXXX";
  assert(mkdtemp(dir));
  make_rom(dir);
  char rom[PATH_MAX];
  rom_path(dir, rom, sizeof rom);
  struct harness h = {0};
  struct pd_host_cheat_ui_host host = make_host(&h, PD_HOST_CHEAT_GBA);
  struct pd_host_cheat_ui *ui = pd_host_cheat_ui_open(dir, rom, "game", &host);
  assert(ui);
  add_current(ui, &h, "Pointer", "02000000 00000001", false);
  assert(pd_host_cheat_ui_list(ui)->count == 1 && h.changed == 1);
  assert(!click_row(ui, 4));
  assert(strstr(pd_host_cheat_ui_menu(ui)->title, "SELECT CHEAT TO REMOVE"));
  assert(!click_row(ui, 3));
  assert(strstr(pd_host_cheat_ui_menu(ui)->title, "REMOVE Pointer?"));
  assert(!click_row(ui, 0));
  assert(pd_host_cheat_ui_list(ui)->count == 1 && h.changed == 1);
  assert(strstr(pd_host_cheat_ui_menu(ui)->title, "SELECT CHEAT TO REMOVE"));
  assert(!click_row(ui, 3));
  assert(!click_row(ui, 1));
  assert(!pd_host_cheat_ui_list(ui)->count && h.changed == 2);
  assert(strstr(h.notice, "removal saved"));
  assert(click_row(ui, 4));
  pd_host_cheat_ui_close(ui);
  char cheatsDir[PATH_MAX];
  make_path(cheatsDir, sizeof cheatsDir, dir, "cheats");
  assert(!rmdir(cheatsDir));
  assert(!unlink(rom));
  assert(!rmdir(dir));
}

struct core_log {
  unsigned resets, sets;
  unsigned index[8];
  bool enabled[8];
  char code[8][256];
};
static void core_reset(void *ctx) { ((struct core_log *)ctx)->resets++; }
static void core_set(void *ctx, unsigned index, bool enabled, const char *code) {
  struct core_log *log = ctx;
  assert(log->sets < 8);
  log->index[log->sets] = index;
  log->enabled[log->sets] = enabled;
  snprintf(log->code[log->sets], 256, "%s", code);
  log->sets++;
}

static void test_validation_and_core_contract(void) {
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  size_t bad = 0;
  assert(!pd_cheats_add_typed(&list, "bad GS", "32003000 005A", false, PD_CHEAT_GAMESHARK,
                              pd_host_cheat_gba_validator, NULL, &bad));
  assert(!list.count && bad == 1);
  assert(pd_cheats_add_typed(&list, "CB", "32003000 005A", false, PD_CHEAT_CODEBREAKER,
                             pd_host_cheat_gba_validator, NULL, &bad));
  assert(pd_cheats_add_typed(&list, "GS", "12345678 9ABCDEF0\n02003000 00000001", false, PD_CHEAT_GAMESHARK,
                             pd_host_cheat_gba_validator, NULL, &bad));
  assert(pd_cheats_add_typed(&list, "VBA", "02003000:5A", false, PD_CHEAT_AUTO, pd_host_cheat_gba_validator,
                             NULL, &bad));
  assert(list.count == 3);
  pd_cheats_set_enabled(&list, 1, false);
  list.masterEnabled = true;

  struct core_log log = {0};
  size_t applied = 99;
  assert(pd_host_cheat_core_apply(&list, &log, core_reset, core_set, &applied));
  assert(log.resets == 1 && log.sets == 2 && applied == 2);
  assert(log.index[0] == 0 && log.index[1] == 2 && log.enabled[0] && log.enabled[1]);
  assert(!strcmp(log.code[0], "32003000 005A"));
  assert(!strcmp(log.code[1], "02003000:5A"));
  assert(!strstr(log.code[0], "!reset") && !strstr(log.code[0], "# CB"));
  list.masterEnabled = false;
  assert(pd_host_cheat_core_apply(&list, &log, core_reset, core_set, &applied));
  assert(log.resets == 2 && log.sets == 2 && !applied);
  pd_cheats_free(&list);

  pd_cheats_init(&list);
  assert(pd_cheats_add_typed(&list, "shark", "01AABBCC", false, PD_CHEAT_AUTO, pd_host_cheat_gb_validator,
                             NULL, &bad));
  assert(pd_cheats_add_typed(&list, "genie", "01A-2BC-3DE", false, PD_CHEAT_AUTO, pd_host_cheat_gb_validator,
                             NULL, &bad));
  assert(pd_cheats_add_typed(&list, "vba", "A000:5A", false, PD_CHEAT_AUTO, pd_host_cheat_gb_validator,
                             NULL, &bad));
  assert(list.count == 3);
  assert(!pd_cheats_add_typed(&list, "not GB", "02000000 00000001", false, PD_CHEAT_AUTO,
                              pd_host_cheat_gb_validator, NULL, &bad));
  assert(list.count == 3);
  pd_cheats_free(&list);
}

static void test_core_directives(void) {
  const char text[] = "!GSAv1\n"
                      "# GS\n"
                      "12345678 9ABCDEF0\n"
                      "0FEDCBA9 87654321\n"
                      "!GSAv1 raw\n"
                      "# GS raw\n"
                      "22345678 9ABCDEF0\n"
                      "!PARv3\n"
                      "# PAR\n"
                      "32345678 9ABCDEF0\n"
                      "!PARv3 raw\n"
                      "# PAR raw\n"
                      "42345678 9ABCDEF0\n"
                      "!reset\n"
                      "# Plain\n"
                      "32003000 005A\n"
                      "!GSAv1\n"
                      "!disabled\n"
                      "# Disabled\n"
                      "52345678 9ABCDEF0\n";
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  assert(pd_cheats_parse(text, sizeof text - 1, "fallback", &list));
  assert(list.count == 6);
  list.masterEnabled = true;
  struct core_log log = {0};
  size_t applied = 0;
  assert(pd_host_cheat_core_apply(&list, &log, core_reset, core_set, &applied));
  assert(log.resets == 1 && log.sets == 5 && applied == 5);
  const char *expected[] = {"!GSAv1\n12345678 9ABCDEF0\n0FEDCBA9 87654321",
                            "!GSAv1 raw\n22345678 9ABCDEF0",
                            "!PARv3\n32345678 9ABCDEF0",
                            "!PARv3 raw\n42345678 9ABCDEF0",
                            "32003000 005A"};
  for (size_t i = 0; i < 5; i++) {
    assert(log.index[i] == i && log.enabled[i]);
    assert(!strcmp(log.code[i], expected[i]));
    assert(!strstr(log.code[i], "!reset") && !strstr(log.code[i], "# "));
  }
  pd_cheats_free(&list);

  struct pd_cheat invalid = {.name = "invalid", .lines = (char *[]){"12345678 9ABCDEF0"}, .lineCount = 1, .enabled = true};
  memset(invalid.directive, 'X', sizeof invalid.directive);
  struct pd_cheat_list bad = {.cheats = &invalid, .count = 1, .masterEnabled = true};
  memset(&log, 0, sizeof log);
  applied = 99;
  assert(!pd_host_cheat_core_apply(&bad, &log, core_reset, core_set, &applied));
  assert(log.resets == 2 && !log.sets && !applied);
}

static void test_gb_gba_import_and_core_apply(void) {
  const char gbText[] = "cheats = 2\n"
                        "cheat0_desc = \"Two writes\"\n"
                        "cheat0_code = \"01AABBCC+01DDEEFF\"\n"
                        "cheat0_enable = true\n"
                        "cheat1_desc = \"Two patches\"\n"
                        "cheat1_code = \"01A-2BC-3DE+001-122\"\n"
                        "cheat1_enable = true\n";
  struct pd_cheat_list gb;
  pd_cheats_init(&gb);
  struct pd_cheat_import_result result;
  assert(pd_cheats_import_text(&gb, gbText, sizeof gbText - 1, "GB", false, pd_host_cheat_gb_validator, NULL, &result));
  assert(result.added == 2 && !result.badCheats && !result.badLines && gb.count == 2);
  const char *writes[] = {"01AABBCC", "01DDEEFF"};
  const char *patches[] = {"01A-2BC-3DE", "001-122"};
  assert(gb.cheats[0].lineCount == 2 && gb.cheats[1].lineCount == 2);
  for (size_t i = 0; i < 2; i++) {
    assert(!strcmp(gb.cheats[0].lines[i], writes[i]));
    assert(!strcmp(gb.cheats[1].lines[i], patches[i]));
    assert(!gb.cheats[i].directive[0] && !gb.cheats[i].enabled);
    assert(pd_cheats_set_enabled(&gb, i, true));
  }
  gb.masterEnabled = true;
  struct core_log log = {0};
  size_t applied = 0;
  assert(pd_host_cheat_core_apply(&gb, &log, core_reset, core_set, &applied));
  assert(log.sets == 2 && applied == 2);
  assert(!strcmp(log.code[0], "01AABBCC\n01DDEEFF"));
  assert(!strcmp(log.code[1], "01A-2BC-3DE\n001-122"));
  assert(log.code[0][0] != '!' && log.code[1][0] != '!');
  pd_cheats_free(&gb);

  const char gbaText[] = "cheats = 1\n"
                         "cheat0_desc = \"Two pairs\"\n"
                         "cheat0_code = \"02000000+000003E7+04203008+12345678\"\n"
                         "cheat0_enable = true\n";
  struct pd_cheat_list gba;
  pd_cheats_init(&gba);
  assert(pd_cheats_import_text(&gba, gbaText, sizeof gbaText - 1, "GBA", false, pd_host_cheat_gba_validator, NULL,
                               &result));
  assert(result.added == 1 && gba.count == 1 && gba.cheats[0].lineCount == 2);
  assert(!strcmp(gba.cheats[0].lines[0], "02000000 000003E7"));
  assert(!strcmp(gba.cheats[0].lines[1], "04203008 12345678"));
  assert(pd_cheats_set_enabled(&gba, 0, true));
  gba.masterEnabled = true;
  memset(&log, 0, sizeof log);
  assert(pd_host_cheat_core_apply(&gba, &log, core_reset, core_set, &applied));
  assert(log.sets == 1 && applied == 1);
  assert(!strcmp(log.code[0], "02000000 000003E7\n04203008 12345678"));
  pd_cheats_free(&gba);

  struct pd_cheat_list ds;
  pd_cheats_init(&ds);
  size_t bad = 0;
  assert(pd_cheats_add_typed(&ds, "DS", "02000000 000003E7+02000004 0000002B", true, PD_CHEAT_AUTO, NULL, NULL,
                             &bad));
  ds.masterEnabled = true;
  memset(&log, 0, sizeof log);
  assert(pd_host_cheat_core_apply(&ds, &log, core_reset, core_set, &applied));
  assert(log.sets == 1 && applied == 1 && !ds.cheats[0].directive[0]);
  assert(!strcmp(log.code[0], "02000000 000003E7\n02000004 0000002B") && log.code[0][0] != '!');
  pd_cheats_free(&ds);
}

int main(void) {
  test_validation_and_core_contract();
  test_core_directives();
  test_gb_gba_import_and_core_apply();
  test_gba_menu_and_failure();
  test_ds_add_import_and_persistence();
  test_utf8_name_storage();
  test_pointer_open_back_and_close();
  test_pointer_remove_cancel_confirm();
  puts("PASS cheat menu transactions, pointer controls, UTF-8 names, imports and exact core directive contract");
  return 0;
}

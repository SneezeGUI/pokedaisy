#include "host_cheat_ui.h"

#include "library.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PD_CHEAT_ROW_SIZE 512
#define PD_CHEAT_IMPORT_ROWS 128
#define PD_CHEAT_NAME_MAX 95
#define PD_CHEAT_NAME_BYTES (PD_CHEAT_NAME_MAX * 4)

enum ui_page { UI_LIST, UI_ADD, UI_IMPORT, UI_REMOVE };

struct pd_host_cheat_ui {
  struct pd_host_cheat_ui_host host;
  struct pd_cheat_list list;
  struct pd_menu menu;
  enum ui_page page;
  char *dataDir;
  uint32_t crc;
  char *rows;
  const char **items;
  size_t rowCount;
  char title[160];
  bool rowsDirty;
  int canvasW, canvasH;
  struct pd_cheat_file_list imports;
  size_t removeIndex;
  bool removeMode;
  bool closeRequested;
  enum pd_cheat_type addType;
  char addName[PD_CHEAT_NAME_BYTES + 1];
  char *addCode;
};

static char *copy_string(const char *s) {
  size_t n = strlen(s) + 1;
  char *copy = malloc(n);
  if (copy)
    memcpy(copy, s, n);
  return copy;
}

static void report(struct pd_host_cheat_ui *ui, const char *text) {
  if (ui->host.notice)
    ui->host.notice(ui->host.ctx, text);
  else
    fprintf(stderr, "Cheats: %s\n", text);
}

static void rows_free(struct pd_host_cheat_ui *ui) {
  free(ui->rows);
  free(ui->items);
  ui->rows = NULL;
  ui->items = NULL;
  ui->rowCount = 0;
  ui->menu.items = NULL;
  ui->menu.count = 0;
}

static bool rebuild_rows(struct pd_host_cheat_ui *ui) {
  if (!ui->rowsDirty)
    return true;
  size_t count = 0;
  if (ui->page == UI_LIST) {
    if (ui->list.count > SIZE_MAX - 5)
      return false;
    count = ui->list.count + 5;
  } else if (ui->page == UI_ADD)
    count = ui->host.platform == PD_HOST_CHEAT_GBA ? 5 : 4;
  else if (ui->page == UI_IMPORT)
    count = ui->imports.count + 2;
  else
    count = 2;
  if (!count || count > INT_MAX || count > SIZE_MAX / PD_CHEAT_ROW_SIZE)
    return false;
  char *rows = calloc(count, PD_CHEAT_ROW_SIZE);
  const char **items = malloc(count * sizeof *items);
  if (!rows || !items) {
    free(rows);
    free(items);
    return false;
  }
  size_t selected = (size_t)ui->menu.selected;
  if (ui->page == UI_LIST) {
    snprintf(rows, PD_CHEAT_ROW_SIZE, "MASTER CHEATS  %s", ui->list.masterEnabled ? "ON" : "OFF");
    snprintf(rows + PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "ADD CHEAT");
    snprintf(rows + 2 * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "IMPORT FROM DATA/cheats/import");
    for (size_t i = 0; i < ui->list.count; i++) {
      const struct pd_cheat *cheat = &ui->list.cheats[i];
      snprintf(rows + (i + 3) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "[%s] %s%s%s", cheat->enabled ? "ON " : "OFF",
               cheat->name ? cheat->name : "CHEAT", cheat->directive[0] ? "  " : "",
               cheat->directive[0] ? cheat->directive : "");
    }
    snprintf(rows + (ui->list.count + 3) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "%s",
             ui->removeMode ? "CANCEL REMOVE MODE" : "REMOVE MODE");
    snprintf(rows + (ui->list.count + 4) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "BACK / CLOSE");
    snprintf(ui->title, sizeof ui->title, "%s  %08X", ui->removeMode ? "SELECT CHEAT TO REMOVE" : "CHEATS", ui->crc);
  } else if (ui->page == UI_ADD) {
    size_t codeLines = 0;
    if (ui->addCode)
      for (const char *p = ui->addCode; *p; p++)
        codeLines += *p == '\n';
    if (ui->addCode && *ui->addCode)
      codeLines++;
    snprintf(rows, PD_CHEAT_ROW_SIZE, "NAME  %s", ui->addName[0] ? ui->addName : "(EDIT)");
    size_t codeRow = 1;
    if (ui->host.platform == PD_HOST_CHEAT_GBA) {
      snprintf(rows + PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "TYPE  %s", pd_cheat_type_label(ui->addType));
      codeRow = 2;
    }
    snprintf(rows + codeRow * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "CODE  %s",
             codeLines ? "MULTILINE READY" : "(EDIT)");
    snprintf(rows + (codeRow + 1) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "VALIDATE AND SAVE");
    snprintf(rows + (codeRow + 2) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "CANCEL");
    const char *kind = ui->host.platform == PD_HOST_CHEAT_DS ? "DS" : ui->host.platform == PD_HOST_CHEAT_GB ? "GB" : "GBA";
    snprintf(ui->title, sizeof ui->title, "ADD %s CHEAT%s", kind,
             ui->host.platform == PD_HOST_CHEAT_GBA ? " (SYNTAX ONLY)" : "");
  } else if (ui->page == UI_IMPORT) {
    if (!ui->imports.count)
      snprintf(rows, PD_CHEAT_ROW_SIZE, "NO .CHT OR .CHEATS FILES");
    for (size_t i = 0; i < ui->imports.count; i++) {
      const char *name = strrchr(ui->imports.paths[i], '/');
#ifdef _WIN32
      const char *back = strrchr(ui->imports.paths[i], '\\');
      if (back && (!name || back > name))
        name = back;
#endif
      name = name ? name + 1 : ui->imports.paths[i];
      snprintf(rows + i * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "%s", name);
    }
    snprintf(rows + (count - 2) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "%s",
             ui->imports.truncated ? "MORE FILES NOT SHOWN" : "REFRESH");
    snprintf(rows + (count - 1) * PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "BACK");
    snprintf(ui->title, sizeof ui->title, "IMPORT CHEATS (START OFF)");
  } else {
    snprintf(rows, PD_CHEAT_ROW_SIZE, "CANCEL");
    snprintf(rows + PD_CHEAT_ROW_SIZE, PD_CHEAT_ROW_SIZE, "REMOVE PERMANENTLY");
    const char *name = ui->removeIndex < ui->list.count ? ui->list.cheats[ui->removeIndex].name : "CHEAT";
    snprintf(ui->title, sizeof ui->title, "REMOVE %.100s?", name ? name : "CHEAT");
  }
  for (size_t i = 0; i < count; i++)
    items[i] = rows + i * PD_CHEAT_ROW_SIZE;
  rows_free(ui);
  ui->rows = rows;
  ui->items = items;
  ui->rowCount = count;
  ui->menu.title = ui->title;
  ui->menu.items = ui->items;
  ui->menu.count = (int)count;
  ui->menu.selected = selected < count ? (int)selected : (int)count - 1;
  if (ui->menu.scroll > ui->menu.selected)
    ui->menu.scroll = ui->menu.selected;
  ui->rowsDirty = false;
  return true;
}

static void dirty(struct pd_host_cheat_ui *ui) { ui->rowsDirty = true; }

static void set_page(struct pd_host_cheat_ui *ui, enum ui_page page, int selected) {
  ui->page = page;
  ui->menu.selected = selected;
  ui->menu.scroll = 0;
  dirty(ui);
  rebuild_rows(ui);
}

static pd_cheat_validator validator_for(const struct pd_host_cheat_ui *ui) {
  if (ui->host.platform == PD_HOST_CHEAT_DS)
    return NULL;
  return ui->host.platform == PD_HOST_CHEAT_GB ? pd_host_cheat_gb_validator : pd_host_cheat_gba_validator;
}

static bool install_candidate(struct pd_host_cheat_ui *ui, struct pd_cheat_list *candidate) {
  if (!pd_cheats_save(ui->dataDir, ui->crc, candidate)) {
    pd_cheats_free(candidate);
    report(ui, "Cheat save failed; list and running codes unchanged");
    return false;
  }
  pd_cheats_free(&ui->list);
  ui->list = *candidate;
  memset(candidate, 0, sizeof *candidate);
  if (ui->host.changed)
    ui->host.changed(ui->host.ctx);
  dirty(ui);
  return true;
}

static bool copy_list(struct pd_host_cheat_ui *ui, struct pd_cheat_list *candidate) {
  pd_cheats_init(candidate);
  if (pd_cheats_copy(candidate, &ui->list))
    return true;
  report(ui, "Out of memory; cheat list unchanged");
  return false;
}

static void toggle_master(struct pd_host_cheat_ui *ui) {
  bool enabled = !ui->list.masterEnabled;
  if (!ui->host.saveMaster(ui->host.ctx, enabled)) {
    report(ui, "Master switch save failed; running codes unchanged");
    return;
  }
  ui->list.masterEnabled = enabled;
  if (ui->host.changed)
    ui->host.changed(ui->host.ctx);
  dirty(ui);
  report(ui, enabled ? "Cheat master ON saved" : "Cheat master OFF saved; core codes cleared");
}

static void toggle_cheat(struct pd_host_cheat_ui *ui, size_t index) {
  if (index >= ui->list.count)
    return;
  struct pd_cheat_list candidate;
  if (!copy_list(ui, &candidate))
    return;
  bool enabled = !candidate.cheats[index].enabled;
  pd_cheats_set_enabled(&candidate, index, enabled);
  if (!install_candidate(ui, &candidate))
    return;
  char text[160];
  snprintf(text, sizeof text, "Cheat %zu %s saved", index + 1, enabled ? "ON" : "OFF");
  report(ui, text);
}

static void begin_add(struct pd_host_cheat_ui *ui) {
  if (!ui->addCode) {
    ui->addCode = malloc((size_t)PD_CHEAT_IMPORT_MAX + 1);
    if (!ui->addCode) {
      report(ui, "Out of memory; couldn't open cheat editor");
      return;
    }
  }
  ui->addName[0] = 0;
  ui->addCode[0] = 0;
  ui->addType = PD_CHEAT_AUTO;
  set_page(ui, UI_ADD, 0);
}

static void edit_name(struct pd_host_cheat_ui *ui) {
  if (!ui->host.editText) {
    report(ui, "Keyboard text input isn't available");
    return;
  }
  char text[PD_CHEAT_NAME_BYTES + 1];
  snprintf(text, sizeof text, "%s", ui->addName);
  if (ui->host.editText(ui->host.editCtx, "CHEAT NAME", text, PD_CHEAT_NAME_MAX, false, text, sizeof text)) {
    snprintf(ui->addName, sizeof ui->addName, "%s", text);
    dirty(ui);
  }
}

static void edit_code(struct pd_host_cheat_ui *ui) {
  if (!ui->host.editText || !ui->addCode) {
    report(ui, "Keyboard text input isn't available");
    return;
  }
  char *text = malloc((size_t)PD_CHEAT_IMPORT_MAX + 1);
  if (!text) {
    report(ui, "Out of memory; code unchanged");
    return;
  }
  snprintf(text, (size_t)PD_CHEAT_IMPORT_MAX + 1, "%s", ui->addCode);
  const char *hint = ui->host.platform == PD_HOST_CHEAT_DS ? "DS CODE: ENTER=NEW LINE, CTRL+ENTER=OK"
                                                           : "CODE: ENTER=NEW LINE, CTRL+ENTER=OK";
  bool accepted = ui->host.editText(ui->host.editCtx, hint, text, PD_CHEAT_IMPORT_MAX, true, text,
                                    (size_t)PD_CHEAT_IMPORT_MAX + 1);
  if (accepted) {
    snprintf(ui->addCode, (size_t)PD_CHEAT_IMPORT_MAX + 1, "%s", text);
    dirty(ui);
  }
  free(text);
}

static void save_added(struct pd_host_cheat_ui *ui) {
  if (!ui->addCode || !*ui->addCode) {
    report(ui, "Enter a code first");
    return;
  }
  struct pd_cheat_list candidate;
  if (!copy_list(ui, &candidate))
    return;
  size_t badLines = 0;
  bool ds = ui->host.platform == PD_HOST_CHEAT_DS;
  enum pd_cheat_type type = ds ? PD_CHEAT_AUTO : ui->addType;
  if (!pd_cheats_add_typed(&candidate, ui->addName, ui->addCode, ds, type, validator_for(ui), NULL, &badLines)) {
    pd_cheats_free(&candidate);
    char text[160];
    snprintf(text, sizeof text, badLines ? "Invalid code: %zu bad line%s; nothing added"
                                         : "Invalid or empty code; nothing added",
             badLines, badLines == 1 ? "" : "s");
    report(ui, text);
    return;
  }
  size_t added = candidate.count - 1;
  if (!install_candidate(ui, &candidate))
    return;
  set_page(ui, UI_LIST, (int)(added + 3));
  report(ui, ui->host.platform == PD_HOST_CHEAT_GBA ? "Cheat saved; strict syntax checked, engine compatibility unverified"
                                                    : "Cheat validated and saved");
}

static void open_import(struct pd_host_cheat_ui *ui) {
  pd_cheats_file_list_free(&ui->imports);
  if (!pd_cheats_discover_imports(ui->dataDir, PD_CHEAT_IMPORT_ROWS, &ui->imports)) {
    report(ui, "Couldn't read DATA/cheats/import");
    return;
  }
  set_page(ui, UI_IMPORT, 0);
}

static void import_selected(struct pd_host_cheat_ui *ui, size_t index) {
  if (index >= ui->imports.count)
    return;
  struct pd_cheat_import_result result;
  bool ds = ui->host.platform == PD_HOST_CHEAT_DS;
  if (!pd_cheats_import_file(&ui->list, ui->dataDir, ui->crc, ui->imports.paths[index], ds, validator_for(ui), NULL,
                             &result)) {
    report(ui, "Import or save failed; cheat list unchanged");
    return;
  }
  if (result.added && ui->host.changed)
    ui->host.changed(ui->host.ctx);
  dirty(ui);
  char text[256];
  snprintf(text, sizeof text, "Import: %zu added OFF, %zu duplicate%s, %zu bad cheat%s", result.added, result.duplicates,
           result.duplicates == 1 ? "" : "s", result.badCheats, result.badCheats == 1 ? "" : "s");
  set_page(ui, UI_LIST, ui->list.count >= result.added && result.added ? (int)(ui->list.count - result.added + 3) : 2);
  report(ui, text);
}

static void remove_confirmed(struct pd_host_cheat_ui *ui) {
  if (ui->removeIndex >= ui->list.count) {
    set_page(ui, UI_LIST, 0);
    return;
  }
  size_t index = ui->removeIndex;
  struct pd_cheat_list candidate;
  if (!copy_list(ui, &candidate))
    return;
  pd_cheats_remove(&candidate, index);
  if (!install_candidate(ui, &candidate))
    return;
  int selected = (int)(index + 3);
  if ((size_t)selected >= ui->list.count + 3)
    selected--;
  ui->removeMode = false;
  set_page(ui, UI_LIST, selected);
  report(ui, "Cheat removal saved; core codes refreshed");
}

static bool activate(struct pd_host_cheat_ui *ui) {
  int selected = ui->menu.selected;
  if (ui->page == UI_LIST) {
    if (selected == 0)
      toggle_master(ui);
    else if (selected == 1)
      begin_add(ui);
    else if (selected == 2)
      open_import(ui);
    else if ((size_t)selected == ui->list.count + 3) {
      if (!ui->list.count)
        report(ui, "No cheats to remove");
      else {
        ui->removeMode = !ui->removeMode;
        dirty(ui);
      }
    } else if ((size_t)selected == ui->list.count + 4)
      return true;
    else if (selected >= 3) {
      if (ui->removeMode) {
        ui->removeIndex = (size_t)(selected - 3);
        set_page(ui, UI_REMOVE, 0);
      } else
        toggle_cheat(ui, (size_t)(selected - 3));
    }
  } else if (ui->page == UI_ADD) {
    int codeRow = ui->host.platform == PD_HOST_CHEAT_GBA ? 2 : 1;
    if (selected == 0)
      edit_name(ui);
    else if (ui->host.platform == PD_HOST_CHEAT_GBA && selected == 1) {
      size_t at = 0;
      while (at < PD_CHEAT_TYPE_COUNT && pd_cheat_type_choice(at) != ui->addType)
        at++;
      ui->addType = pd_cheat_type_choice((at + 1) % PD_CHEAT_TYPE_COUNT);
      dirty(ui);
    } else if (selected == codeRow)
      edit_code(ui);
    else if (selected == codeRow + 1)
      save_added(ui);
    else
      set_page(ui, UI_LIST, 1);
  } else if (ui->page == UI_IMPORT) {
    if (selected < (int)ui->imports.count)
      import_selected(ui, (size_t)selected);
    else if (selected == (int)ui->rowCount - 2)
      open_import(ui);
    else
      set_page(ui, UI_LIST, 2);
  } else if (selected == 1)
    remove_confirmed(ui);
  else
    set_page(ui, UI_LIST, (int)(ui->removeIndex + 3));
  return false;
}

static bool back(struct pd_host_cheat_ui *ui) {
  if (ui->page == UI_LIST) {
    if (ui->removeMode) {
      ui->removeMode = false;
      dirty(ui);
      return false;
    }
    return true;
  }
  if (ui->page == UI_REMOVE)
    set_page(ui, UI_LIST, (int)(ui->removeIndex + 3));
  else
    set_page(ui, UI_LIST, ui->page == UI_IMPORT ? 2 : 1);
  return false;
}

bool pd_host_cheat_ui_keys(struct pd_host_cheat_ui *ui, unsigned down) {
  if (!ui || !down || !rebuild_rows(ui))
    return false;
  if (down & LIB_B)
    return back(ui);
  if (down & LIB_UP)
    pd_menu_move(&ui->menu, -1);
  if (down & LIB_DOWN)
    pd_menu_move(&ui->menu, 1);
  if (ui->page == UI_ADD && ui->host.platform == PD_HOST_CHEAT_GBA && ui->menu.selected == 1 &&
      (down & (LIB_LEFT | LIB_RIGHT))) {
    size_t at = 0;
    while (at < PD_CHEAT_TYPE_COUNT && pd_cheat_type_choice(at) != ui->addType)
      at++;
    int dir = down & LIB_RIGHT ? 1 : -1;
    ui->addType = pd_cheat_type_choice((size_t)((int)at + dir + PD_CHEAT_TYPE_COUNT) % PD_CHEAT_TYPE_COUNT);
    dirty(ui);
  } else if (ui->page == UI_LIST && !ui->removeMode && (down & (LIB_LEFT | LIB_RIGHT))) {
    if (ui->menu.selected == 0)
      toggle_master(ui);
    else if (ui->menu.selected >= 3 && (size_t)ui->menu.selected < ui->list.count + 3)
      toggle_cheat(ui, (size_t)(ui->menu.selected - 3));
  }
  if ((down & LIB_X) && ui->page == UI_LIST && ui->menu.selected >= 3 &&
      (size_t)ui->menu.selected < ui->list.count + 3) {
    ui->removeIndex = (size_t)(ui->menu.selected - 3);
    set_page(ui, UI_REMOVE, 0);
  }
  if ((down & LIB_Y) && ui->page == UI_LIST)
    begin_add(ui);
  if (down & LIB_A)
    return activate(ui);
  return false;
}

struct pd_menu *pd_host_cheat_ui_menu(struct pd_host_cheat_ui *ui) {
  if (!ui)
    return NULL;
  rebuild_rows(ui);
  ui->menu.overlay = true;
  return &ui->menu;
}

void pd_host_cheat_ui_draw(struct pd_host_cheat_ui *ui, struct pd_canvas *canvas) {
  if (!ui || !canvas || !rebuild_rows(ui))
    return;
  ui->canvasW = canvas->w;
  ui->canvasH = canvas->h;
  ui->menu.overlay = false;
  pd_menu_draw(&ui->menu, canvas);
}

void pd_host_cheat_ui_pointer(struct pd_host_cheat_ui *ui, int x, int y, bool click, int wheel) {
  if (!ui)
    return;
  if (wheel) {
    int steps = wheel > 0 ? wheel : -wheel;
    if (steps > 20)
      steps = 20;
    for (int i = 0; i < steps; i++)
      pd_host_cheat_ui_keys(ui, wheel > 0 ? LIB_UP : LIB_DOWN);
    return;
  }
  if (!click || !rebuild_rows(ui))
    return;
  int w = ui->canvasW > 0 ? ui->canvasW : 320, h = ui->canvasH > 0 ? ui->canvasH : 240;
  int rows = (h - 54) / 18;
  if (rows < 1 || x < 11 || x >= w - 11 || y < 41)
    return;
  int row = ui->menu.scroll + (y - 41) / 18;
  if ((y - 41) / 18 >= rows || row < 0 || row >= ui->menu.count)
    return;
  ui->menu.selected = row;
  if (activate(ui))
    ui->closeRequested = true;
}

bool pd_host_cheat_ui_take_close_request(struct pd_host_cheat_ui *ui) {
  if (!ui)
    return false;
  bool requested = ui->closeRequested;
  ui->closeRequested = false;
  return requested;
}

static bool hex_n(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (!isxdigit((unsigned char)s[i]))
      return false;
  return true;
}

static bool pair_line(const char *line, size_t valueDigits) {
  size_t n = strlen(line);
  return n == 9 + valueDigits && line[8] == ' ' && hex_n(line, 8) && hex_n(line + 9, valueDigits);
}

static bool colon_line(const char *line) {
  size_t n = strlen(line);
  if (n < 11 || line[8] != ':' || !hex_n(line, 8))
    return false;
  size_t value = n - 9;
  return (value == 2 || value == 4 || value == 8) && hex_n(line + 9, value);
}

bool pd_host_cheat_gba_validator(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                                 char *detectedDirective, bool *lineValid) {
  (void)context;
  if (!cheat || !detectedDirective || !lineValid || !pd_cheat_type_label(type))
    return false;
  const char *directive = cheat->directive;
  bool directed = directive && (!strcmp(directive, "GSAv1") || !strcmp(directive, "GSAv1 raw") ||
                                !strcmp(directive, "PARv3") || !strcmp(directive, "PARv3 raw"));
  for (size_t i = 0; i < cheat->lineCount; i++) {
    const char *line = cheat->lines[i];
    if (type == PD_CHEAT_CODEBREAKER)
      lineValid[i] = pair_line(line, 4) || colon_line(line);
    else if (type == PD_CHEAT_GAMESHARK || type == PD_CHEAT_ACTION_REPLAY || directed)
      lineValid[i] = pair_line(line, 8);
    else
      lineValid[i] = pair_line(line, 4) || pair_line(line, 8) || colon_line(line);
  }
  detectedDirective[0] = 0;
  if (directed)
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "%s", directive);
  else if (type == PD_CHEAT_GAMESHARK)
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "GSAv1");
  else if (type == PD_CHEAT_ACTION_REPLAY)
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "PARv3");
  return true;
}

static bool game_genie(const char *line) {
  size_t n = strlen(line);
  if ((n != 7 && n != 11) || line[3] != '-' || (n == 11 && line[7] != '-'))
    return false;
  for (size_t i = 0; i < n; i++)
    if (i != 3 && i != 7 && !isxdigit((unsigned char)line[i]))
      return false;
  return true;
}

bool pd_host_cheat_gb_validator(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                                char *detectedDirective, bool *lineValid) {
  (void)context;
  if (!cheat || !detectedDirective || !lineValid || type != PD_CHEAT_AUTO)
    return false;
  for (size_t i = 0; i < cheat->lineCount; i++) {
    const char *line = cheat->lines[i];
    size_t n = strlen(line);
    lineValid[i] = (n == 8 && hex_n(line, 8)) ||
                   (n == 7 && line[4] == ':' && hex_n(line, 4) && hex_n(line + 5, 2)) || game_genie(line);
  }
  detectedDirective[0] = 0;
  return true;
}

struct pd_host_cheat_ui *pd_host_cheat_ui_open(const char *dataDir, const char *romPath, const char *title,
                                               const struct pd_host_cheat_ui_host *host) {
  (void)title;
  if (!dataDir || !romPath || !host || !host->saveMaster || host->platform < PD_HOST_CHEAT_GB ||
      host->platform > PD_HOST_CHEAT_DS)
    return NULL;
  struct pd_host_cheat_ui *ui = calloc(1, sizeof *ui);
  if (!ui)
    return NULL;
  ui->host = *host;
  pd_cheats_init(&ui->list);
  ui->list.masterEnabled = host->masterEnabled;
  ui->dataDir = copy_string(dataDir);
  if (!ui->dataDir || !pd_cheats_file_crc32(romPath, &ui->crc) ||
      !pd_cheats_load(ui->dataDir, ui->crc, &ui->list)) {
    if (host->notice)
      host->notice(host->ctx, "Couldn't identify the ROM or load its cheat store");
    pd_host_cheat_ui_close(ui);
    return NULL;
  }
  pd_menu_init(&ui->menu, "CHEATS", NULL, 0);
  ui->menu.overlay = true;
  ui->rowsDirty = true;
  rebuild_rows(ui);
  fprintf(stderr, "Cheats: ROM CRC %08x, %zu stored entries, master %s\n", ui->crc, ui->list.count,
          ui->list.masterEnabled ? "ON" : "OFF");
  if (ui->host.platform == PD_HOST_CHEAT_GBA)
    fprintf(stderr, "Cheats: GBA input uses strict syntax validation, not an armGBA scratch parser\n");
  return ui;
}

void pd_host_cheat_ui_close(struct pd_host_cheat_ui *ui) {
  if (!ui)
    return;
  pd_cheats_file_list_free(&ui->imports);
  pd_cheats_free(&ui->list);
  rows_free(ui);
  free(ui->addCode);
  free(ui->dataDir);
  free(ui);
}

const struct pd_cheat_list *pd_host_cheat_ui_list(const struct pd_host_cheat_ui *ui) { return ui ? &ui->list : NULL; }
uint32_t pd_host_cheat_ui_crc(const struct pd_host_cheat_ui *ui) { return ui ? ui->crc : 0; }

bool pd_host_cheat_core_apply(const struct pd_cheat_list *list, void *ctx, pd_host_cheat_reset_fn reset,
                              pd_host_cheat_set_fn set, size_t *applied) {
  if (applied)
    *applied = 0;
  if (!reset || !set)
    return false;
  reset(ctx);
  if (!list || !list->masterEnabled)
    return true;
  for (size_t i = 0; i < list->count; i++) {
    const struct pd_cheat *cheat = &list->cheats[i];
    if (!cheat->enabled)
      continue;
    if (i > UINT_MAX || cheat->lineCount > SIZE_MAX - 1)
      goto fail;
    const char *directiveEnd = memchr(cheat->directive, '\0', sizeof cheat->directive);
    if (cheat->directive[0] && !directiveEnd)
      goto fail;
    size_t directiveSize = directiveEnd ? (size_t)(directiveEnd - cheat->directive) : 0;
    size_t size = 1;
    if (directiveSize) {
      if (directiveSize > SIZE_MAX - size - 2)
        goto fail;
      size += directiveSize + 2;
    }
    for (size_t j = 0; j < cheat->lineCount; j++) {
      if (!cheat->lines[j])
        goto fail;
      size_t n = strlen(cheat->lines[j]);
      if ((j != 0 && size == SIZE_MAX) || n > SIZE_MAX - size - (j != 0))
        goto fail;
      size += n + (j != 0);
    }
    char *code = malloc(size);
    if (!code)
      goto fail;
    size_t at = 0;
    if (directiveSize) {
      code[at++] = '!';
      memcpy(code + at, cheat->directive, directiveSize);
      at += directiveSize;
      code[at++] = '\n';
    }
    for (size_t j = 0; j < cheat->lineCount; j++) {
      if (j)
        code[at++] = '\n';
      size_t n = strlen(cheat->lines[j]);
      memcpy(code + at, cheat->lines[j], n);
      at += n;
    }
    code[at] = 0;
    set(ctx, (unsigned)i, true, code);
    free(code);
    if (applied)
      (*applied)++;
  }
  return true;
fail:
  reset(ctx);
  if (applied)
    *applied = 0;
  return false;
}

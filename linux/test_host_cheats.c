#include "host_cheats.h"

#include "host_state.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failRename;

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to) {
  if (failRename && strstr(from, ".cheats.tmp.")) {
    failRename--;
    errno = EIO;
    return -1;
  }
  return __real_rename(from, to);
}

static void make_path(char *out, size_t size, const char *dir, const char *name) {
  int n = snprintf(out, size, "%s/%s", dir, name);
  assert(n > 0 && (size_t)n < size);
}

static void write_file(const char *path, const void *data, size_t size) {
  FILE *file = fopen(path, "wb");
  assert(file);
  assert(fwrite(data, 1, size, file) == size);
  assert(!fclose(file));
}

static char *read_file(const char *path, size_t *size) {
  char *data = (char *)pd_state_read_file(path, size, PD_STATE_FILE_MAX);
  if (data) {
    char *terminated = realloc(data, *size + 1);
    assert(terminated);
    data = terminated;
    data[*size] = '\0';
  }
  return data;
}

static void expect_file(const char *path, const char *expected) {
  size_t size;
  char *data = read_file(path, &size);
  assert(data && size == strlen(expected) && !memcmp(data, expected, size));
  free(data);
}

static void remove_tree(const char *path) {
  DIR *dir = opendir(path);
  if (!dir) {
    unlink(path);
    return;
  }
  for (struct dirent *entry; (entry = readdir(dir));) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
      continue;
    char child[PATH_MAX];
    make_path(child, sizeof child, path, entry->d_name);
    struct stat st;
    assert(!lstat(child, &st));
    if (S_ISDIR(st.st_mode))
      remove_tree(child);
    else
      assert(!unlink(child));
  }
  assert(!closedir(dir));
  assert(!rmdir(path));
}

static void expect_no_temp(const char *dataDir) {
  char dir[PATH_MAX];
  make_path(dir, sizeof dir, dataDir, "cheats");
  DIR *scan = opendir(dir);
  for (struct dirent *entry; scan && (entry = readdir(scan));)
    assert(!strstr(entry->d_name, ".tmp."));
  if (scan)
    closedir(scan);
}

static bool gba_validator(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                          char *detectedDirective, bool *lineValid) {
  enum pd_cheat_type *lastType = context;
  if (lastType)
    *lastType = type;
  if (cheat->directive[0])
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "%s", cheat->directive);
  else if (type == PD_CHEAT_GAMESHARK)
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "GSAv1");
  else if (type == PD_CHEAT_ACTION_REPLAY)
    snprintf(detectedDirective, PD_CHEAT_DIRECTIVE_MAX, "PARv3");
  for (size_t i = 0; i < cheat->lineCount; i++)
    lineValid[i] = !strstr(cheat->lines[i], "BAD") && !strstr(cheat->lines[i], "NOTHEX") && strcmp(cheat->lines[i], "REJECT");
  return true;
}

static void add_typed(struct pd_cheat_list *list, const char *name, const char *code) {
  size_t bad = 99;
  assert(pd_cheats_add_typed(list, name, code, false, PD_CHEAT_AUTO, gba_validator, NULL, &bad));
  assert(!bad);
}

static void expect_lines(const struct pd_cheat *cheat, const char *const *expected, size_t count) {
  assert(cheat->lineCount == count);
  for (size_t i = 0; i < count; i++)
    assert(!strcmp(cheat->lines[i], expected[i]));
}

static void expect_normalized(const char *raw, const char *const *expected, size_t count) {
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  assert(pd_cheats_parse(raw, strlen(raw), "Money", &list));
  assert(!list.masterEnabled);
  if (!count)
    assert(!list.count);
  else {
    assert(list.count == 1);
    assert(!strcmp(list.cheats[0].name, "Money"));
    expect_lines(&list.cheats[0], expected, count);
  }
  pd_cheats_free(&list);
}

static void test_libretro(void) {
  const char text[] =
      "cheats = 3\r\n\r\n"
      "cheat0_desc = \"Infinite Money\"\r\n"
      "cheat0_code = \"82025838+FFFF+82025840 0001\"\r\n"
      "cheat0_enable = \"true\"\r\n"
      "cheat0_address = \"0\"\r\n\r\n"
      "cheat1_desc = \"Master Code\"\r\n"
      "cheat1_code = \"000014D1 000A+1003DBB8 0007\"\r\n"
      "cheat1_enable = false\r\n\r\n"
      "cheat2_desc = \"No code\"\r\n";
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  assert(pd_cheats_parse(text, sizeof text - 1, "fallback", &list));
  assert(list.count == 2);
  assert(!strcmp(list.cheats[0].name, "Infinite Money") && list.cheats[0].enabled);
  const char *money[] = {"82025838 FFFF", "82025840 0001"};
  expect_lines(&list.cheats[0], money, 2);
  assert(!strcmp(list.cheats[1].name, "Master Code") && !list.cheats[1].enabled);
  const char *master[] = {"000014D1 000A", "1003DBB8 0007"};
  expect_lines(&list.cheats[1], master, 2);
  assert(!list.cheats[0].directive[0] && !list.cheats[1].directive[0]);
  pd_cheats_free(&list);
}

static void test_mgba_and_bare_lists(void) {
  const char text[] = "!GSAv1\n"
                      "# Walk through walls\n"
                      "12345678 9ABCDEF0\n"
                      "!disabled\n"
                      "# Second\n"
                      "0FEDCBA9 87654321\n"
                      "!reset\n"
                      "# Plain\n"
                      "82025838 FFFF\n";
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  assert(pd_cheats_parse(text, sizeof text - 1, "fallback", &list));
  assert(list.count == 3);
  assert(!strcmp(list.cheats[0].name, "Walk through walls") && list.cheats[0].enabled);
  assert(!strcmp(list.cheats[0].directive, "GSAv1"));
  assert(!strcmp(list.cheats[1].name, "Second") && !list.cheats[1].enabled);
  assert(!strcmp(list.cheats[1].directive, "GSAv1"));
  assert(!strcmp(list.cheats[2].name, "Plain") && list.cheats[2].enabled);
  assert(!list.cheats[2].directive[0]);
  pd_cheats_free(&list);

  const char *bare[] = {"82025838 FFFF", "82025840:01"};
  expect_normalized("82025838 FFFF\n82025840:01\n", bare, 2);
  const char *one[] = {"82025838 FFFF"};
  expect_normalized("82025838 ffff", one, 1);
  const char *joined[] = {"82025838 FFFF", "12345678 9ABCDEF0"};
  expect_normalized("82025838FFFF\n123456789abcdef0", joined, 2);
  const char *plus[] = {"12345678 9ABCDEF0", "0FEDCBA9 87654321"};
  expect_normalized("12345678 9ABCDEF0+0FEDCBA9 87654321", plus, 2);
  const char *gbaPlus[] = {"02000000 000003E7", "04203008 12345678"};
  expect_normalized("02000000+000003e7+04203008+12345678", gbaPlus, 2);
  const char *gbPlus[] = {"01AABBCC", "01DDEEFF"};
  expect_normalized("01AABBCC+01DDEEFF", gbPlus, 2);
  const char *genies[] = {"01A-2BC-3DE", "001-122"};
  expect_normalized("01A-2BC-3DE+001-122", genies, 2);
  const char *colon[] = {"02025838:FF"};
  expect_normalized("  02025838:ff  ", colon, 1);
  const char *bad[] = {"1234 NOTHEX", "82025838 FFFF"};
  expect_normalized("1234 NOTHEX\n82025838 FFFF", bad, 2);
  const char *pairs[] = {"82025838 FFFF", "82025840 0001"};
  expect_normalized("82025838 FFFF 82025840 0001", pairs, 2);
  expect_normalized(" \n + ", NULL, 0);
}

static void test_write_round_trip_and_master(void) {
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  add_typed(&list, "A", "82025838 ffff");
  add_typed(&list, "B\nC", "123456789abcdef0+0FEDCBA9 87654321");
  add_typed(&list, "D", "3203F004 00AB");
  snprintf(list.cheats[1].directive, PD_CHEAT_DIRECTIVE_MAX, "PARv3 raw");
  list.cheats[1].enabled = false;
  list.cheats[2].enabled = false;
  list.masterEnabled = true;
  char *written = pd_cheats_write(&list);
  assert(written);
  const char *expected = "!reset\n# A\n82025838 FFFF\n"
                         "!reset\n!disabled\n!PARv3 raw\n# B C\n12345678 9ABCDEF0\n0FEDCBA9 87654321\n"
                         "!reset\n!disabled\n# D\n3203F004 00AB\n";
  assert(!strcmp(written, expected));

  struct pd_cheat_list back;
  pd_cheats_init(&back);
  assert(pd_cheats_parse(written, strlen(written), "x", &back));
  assert(back.count == 3 && !back.masterEnabled);
  assert(!strcmp(back.cheats[1].name, "B C") && !back.cheats[1].enabled);
  assert(!strcmp(back.cheats[1].directive, "PARv3 raw"));
  free(written);

  char *core = pd_cheats_core_text(&list);
  assert(core && !strcmp(core, "!reset\n# A\n82025838 FFFF\n"));
  free(core);
  list.masterEnabled = false;
  core = pd_cheats_core_text(&list);
  assert(core && !*core);
  free(core);
  list.masterEnabled = true;
  list.cheats[0].enabled = false;
  core = pd_cheats_core_text(&list);
  assert(core && !*core);
  free(core);
  pd_cheats_free(&back);
  pd_cheats_free(&list);
}

static void test_types_and_typed_codes(void) {
  const enum pd_cheat_type order[] = {PD_CHEAT_AUTO, PD_CHEAT_GAMESHARK, PD_CHEAT_ACTION_REPLAY, PD_CHEAT_CODEBREAKER};
  const char *labels[] = {"AUTO", "GAMESHARK", "ACTION REPLAY", "CODEBREAKER"};
  for (size_t i = 0; i < PD_CHEAT_TYPE_COUNT; i++) {
    assert(pd_cheat_type_choice(i) == order[i]);
    assert(!strcmp(pd_cheat_type_label(order[i]), labels[i]));
  }
  assert(PD_CHEAT_AUTO == 0 && PD_CHEAT_CODEBREAKER == 1 && PD_CHEAT_GAMESHARK == 2 && PD_CHEAT_ACTION_REPLAY == 3);
  assert(pd_cheat_type_choice(PD_CHEAT_TYPE_COUNT) == PD_CHEAT_TYPE_COUNT);
  assert(!pd_cheat_type_label(PD_CHEAT_TYPE_COUNT));

  struct pd_cheat_list list;
  pd_cheats_init(&list);
  enum pd_cheat_type lastType = PD_CHEAT_AUTO;
  size_t bad = 0;
  assert(pd_cheats_add_typed(&list, "  ", "123456789abcdef0", false, PD_CHEAT_GAMESHARK, gba_validator,
                             &lastType, &bad));
  assert(list.count == 1 && list.cheats[0].enabled && !strcmp(list.cheats[0].name, "CHEAT 1"));
  assert(!strcmp(list.cheats[0].lines[0], "12345678 9ABCDEF0"));
  assert(!strcmp(list.cheats[0].directive, "GSAv1") && lastType == PD_CHEAT_GAMESHARK);
  struct pd_cheat_list copy;
  pd_cheats_init(&copy);
  assert(pd_cheats_copy(&copy, &list));
  assert(copy.count == 1 && !strcmp(copy.cheats[0].name, "CHEAT 1"));
  copy.cheats[0].name[0] = 'c';
  assert(!strcmp(list.cheats[0].name, "CHEAT 1"));
  pd_cheats_free(&copy);
  assert(!pd_cheats_add_typed(&list, "bad", "1234 NOTHEX", false, PD_CHEAT_AUTO, gba_validator, NULL, &bad));
  assert(bad == 1 && list.count == 1);
  assert(!pd_cheats_add_typed(&list, "none", " + ", false, PD_CHEAT_AUTO, gba_validator, NULL, &bad));
  assert(!bad && list.count == 1);
  assert(!pd_cheats_add_typed(&list, "no parser", "82025838 FFFF", false, PD_CHEAT_AUTO, NULL, NULL, &bad));
  assert(bad == 1 && list.count == 1);

  struct pd_cheat_list ds;
  pd_cheats_init(&ds);
  assert(pd_cheats_add_typed(&ds, "MONEY", "94000130 fcff0000\n02000000000003e7 d2000000 00000000", true,
                             PD_CHEAT_AUTO, NULL, NULL, &bad));
  const char *lines[] = {"94000130 FCFF0000", "02000000 000003E7", "D2000000 00000000"};
  assert(ds.count == 1 && ds.cheats[0].enabled && !ds.cheats[0].directive[0]);
  expect_lines(&ds.cheats[0], lines, 3);
  assert(!pd_cheats_add_typed(&ds, "GBA", "82025838 FFFF", true, PD_CHEAT_AUTO, NULL, NULL, &bad));
  assert(bad == 1 && ds.count == 1);

  struct pd_cheat strict = {.name = "strict", .lines = (char *[]){"94000130 fcff0000"}, .lineCount = 1};
  assert(!pd_cheats_validate(&strict, PD_CHEAT_AUTO, true, NULL, NULL, &bad) && bad == 1);
  strict.lines[0] = "94000130  FCFF0000";
  assert(!pd_cheats_validate(&strict, PD_CHEAT_AUTO, true, NULL, NULL, &bad) && bad == 1);
  pd_cheats_free(&ds);
  pd_cheats_free(&list);
}

static void test_store_and_write_failure(void) {
  char dir[] = "/tmp/pd-linux-cheats-store-XXXXXX";
  assert(mkdtemp(dir));
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  list.masterEnabled = true;
  add_typed(&list, "Money", "82025838 FFFF");
  add_typed(&list, "Off", "1003DBB8 0007");
  list.cheats[1].enabled = false;

  char path[PATH_MAX], expectedPath[PATH_MAX];
  assert(pd_cheats_store_path(dir, 0xDEADBEEF, path, sizeof path));
  snprintf(expectedPath, sizeof expectedPath, "%s/cheats/deadbeef.cheats", dir);
  assert(!strcmp(path, expectedPath));
  struct pd_cheat_list missing;
  pd_cheats_init(&missing);
  assert(pd_cheats_load(dir, 0xDEADBEEF, &missing) && !missing.count && !missing.masterEnabled);
  pd_cheats_free(&missing);

  assert(pd_cheats_save(dir, 0xDEADBEEF, &list));
  const char *stored = "!reset\n# Money\n82025838 FFFF\n!reset\n!disabled\n# Off\n1003DBB8 0007\n";
  expect_file(path, stored);
  struct pd_cheat_list loaded;
  pd_cheats_init(&loaded);
  assert(pd_cheats_load(dir, 0xDEADBEEF, &loaded));
  assert(loaded.count == 2 && !loaded.masterEnabled);
  assert(loaded.cheats[0].enabled && !loaded.cheats[1].enabled);
  char *core = pd_cheats_core_text(&loaded);
  assert(core && !*core);
  free(core);
  loaded.masterEnabled = true;
  core = pd_cheats_core_text(&loaded);
  assert(core && !strcmp(core, "!reset\n# Money\n82025838 FFFF\n"));
  free(core);
  pd_cheats_free(&loaded);

  list.cheats[0].enabled = false;
  failRename = 1;
  assert(!pd_cheats_save(dir, 0xDEADBEEF, &list));
  assert(!failRename);
  expect_file(path, stored);
  expect_no_temp(dir);

  struct pd_cheat_list empty;
  pd_cheats_init(&empty);
  assert(pd_cheats_save(dir, 0xDEADBEEF, &empty));
  assert(!pd_state_exists(path));
  pd_cheats_free(&empty);
  pd_cheats_free(&list);
  remove_tree(dir);
}

static void test_ds_import(void) {
  const char cht[] = "cheats = 2\n"
                     "cheat0_desc = \"MONEY\"\n"
                     "cheat0_code = \"02000000 000003E7\"\n"
                     "cheat0_enable = true\n"
                     "cheat1_desc = \"GBA\"\n"
                     "cheat1_code = \"82025838 FFFF\"\n"
                     "cheat1_enable = true\n";
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  list.masterEnabled = true;
  struct pd_cheat_import_result result;
  assert(pd_cheats_import_text(&list, cht, sizeof cht - 1, "X", true, NULL, NULL, &result));
  assert(result.added == 1 && result.badCheats == 1 && result.badLines == 1 && !result.duplicates);
  assert(list.count == 1 && !strcmp(list.cheats[0].name, "MONEY") && !list.cheats[0].enabled);
  char *core = pd_cheats_core_text(&list);
  assert(core && !*core);
  free(core);
  assert(pd_cheats_set_enabled(&list, 0, true));
  core = pd_cheats_core_text(&list);
  assert(core && strstr(core, "MONEY") && !strstr(core, "GBA"));
  free(core);

  assert(pd_cheats_import_text(&list, cht, sizeof cht - 1, "X", true, NULL, NULL, &result));
  assert(!result.added && result.badCheats == 1 && result.badLines == 1 && result.duplicates == 1);
  assert(list.count == 1 && list.cheats[0].enabled);
  assert(!pd_cheats_set_enabled(&list, 1, true));
  assert(!pd_cheats_remove(&list, 1));
  assert(pd_cheats_remove(&list, 0) && !list.count);
  pd_cheats_free(&list);
}

static void test_gba_import_accounting(void) {
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  list.masterEnabled = true;
  add_typed(&list, "Money", "82025838 FFFF");
  const char cht[] = "cheats = 5\n"
                     "cheat0_desc = \"Money\"\n"
                     "cheat0_code = \"82025838+FFFF\"\n"
                     "cheat0_enable = true\n"
                     "cheat1_desc = \"New\"\n"
                     "cheat1_code = \"02000000 000003E7\"\n"
                     "cheat1_enable = true\n"
                     "cheat2_desc = \"New\"\n"
                     "cheat2_code = \"02000000 000003E7\"\n"
                     "cheat3_desc = \"Broken\"\n"
                     "cheat3_code = \"BAD CODE\"\n"
                     "cheat4_desc = \"No code\"\n";
  struct pd_cheat_import_result result;
  assert(pd_cheats_import_text(&list, cht, sizeof cht - 1, "X", false, gba_validator, NULL, &result));
  assert(result.added == 1 && result.badCheats == 1 && result.badLines == 1 && result.duplicates == 2);
  assert(list.count == 2 && list.cheats[0].enabled && !list.cheats[1].enabled && list.masterEnabled);

  const char broken[] = "# Broken\n82025838 FFFF\nBAD LINE\n";
  assert(pd_cheats_import_text(&list, broken, sizeof broken - 1, "X", false, gba_validator, NULL, &result));
  assert(!result.added && result.badCheats == 1 && result.badLines == 1 && !result.duplicates);
  assert(list.count == 2);

  const char directive[] = "!GSAv1 raw\n# Encrypted\n12345678 9ABCDEF0\n";
  assert(pd_cheats_import_text(&list, directive, sizeof directive - 1, "X", false, gba_validator, NULL, &result));
  assert(result.added == 1 && list.count == 3);
  assert(!list.cheats[2].enabled && !strcmp(list.cheats[2].directive, "GSAv1 raw"));

  struct pd_cheat_list noParser;
  pd_cheats_init(&noParser);
  const char valid[] = "02000000 000003E7\n";
  assert(pd_cheats_import_text(&noParser, valid, sizeof valid - 1, "X", false, NULL, NULL, &result));
  assert(!result.added && result.badCheats == 1 && result.badLines == 1 && !noParser.count);
  pd_cheats_free(&noParser);
  pd_cheats_free(&list);
}

static void test_persistent_import_and_rollback(void) {
  char dir[] = "/tmp/pd-linux-cheats-import-XXXXXX";
  assert(mkdtemp(dir));
  char importDir[PATH_MAX];
  make_path(importDir, sizeof importDir, dir, "cheats/import");
  char cheatsDir[PATH_MAX];
  make_path(cheatsDir, sizeof cheatsDir, dir, "cheats");
  assert(!mkdir(cheatsDir, 0700));
  assert(!mkdir(importDir, 0700));
  const uint32_t crc = 0xAABBCCDD;
  struct pd_cheat_list list;
  pd_cheats_init(&list);
  list.masterEnabled = true;
  add_typed(&list, "Old", "1003DBB8 0007");
  assert(pd_cheats_save(dir, crc, &list));

  char bomFile[PATH_MAX];
  make_path(bomFile, sizeof bomFile, importDir, "Bom Money.cheats");
  const char bom[] = "\xEF\xBB\xBF" "02000000 000003e7\r\n";
  write_file(bomFile, bom, sizeof bom - 1);
  struct pd_cheat_import_result result;
  assert(pd_cheats_import_file(&list, dir, crc, bomFile, false, gba_validator, NULL, &result));
  assert(result.added == 1 && list.count == 2);
  assert(!strcmp(list.cheats[1].name, "Bom Money") && !list.cheats[1].enabled);
  assert(!strcmp(list.cheats[1].lines[0], "02000000 000003E7"));

  char store[PATH_MAX];
  assert(pd_cheats_store_path(dir, crc, store, sizeof store));
  struct pd_cheat_list loaded;
  pd_cheats_init(&loaded);
  assert(pd_cheats_load(dir, crc, &loaded));
  assert(loaded.count == 2 && !loaded.masterEnabled && !loaded.cheats[1].enabled);
  pd_cheats_free(&loaded);

  size_t paddedSize = (size_t)PD_CHEAT_IMPORT_MAX + 1;
  char *padded = malloc(paddedSize);
  assert(padded);
  memset(padded, ' ', paddedSize);
  const char huge[] = "# Huge\n02000000 00000003\n";
  memcpy(padded, huge, sizeof huge - 1);
  char hugeFile[PATH_MAX];
  make_path(hugeFile, sizeof hugeFile, importDir, "huge.cheats");
  write_file(hugeFile, padded, PD_CHEAT_IMPORT_MAX);
  assert(pd_cheats_import_file(&list, dir, crc, hugeFile, false, gba_validator, NULL, &result));
  assert(result.added == 1 && list.count == 3 && !list.cheats[2].enabled);

  char *before = pd_cheats_write(&list);
  size_t storedSize;
  char *storedBefore = read_file(store, &storedSize);
  assert(before && storedBefore);
  const char tooBig[] = "# Too Big\n02000000 00000004\n";
  memcpy(padded, tooBig, sizeof tooBig - 1);
  memset(padded + sizeof tooBig - 1, ' ', paddedSize - (sizeof tooBig - 1));
  char overFile[PATH_MAX];
  make_path(overFile, sizeof overFile, importDir, "over.cheats");
  write_file(overFile, padded, paddedSize);
  assert(!pd_cheats_import_file(&list, dir, crc, overFile, false, gba_validator, NULL, &result));
  assert(!result.added && !result.badCheats && !result.badLines && !result.duplicates);
  char *after = pd_cheats_write(&list);
  assert(after && !strcmp(before, after));
  expect_file(store, storedBefore);
  free(after);

  char invalidFile[PATH_MAX];
  make_path(invalidFile, sizeof invalidFile, importDir, "invalid.cht");
  const char invalid[] = "cheats = 1\ncheat2147483648_code = \"02000000 00000005\"\n";
  write_file(invalidFile, invalid, sizeof invalid - 1);
  assert(!pd_cheats_import_file(&list, dir, crc, invalidFile, false, gba_validator, NULL, &result));
  after = pd_cheats_write(&list);
  assert(after && !strcmp(before, after));
  expect_file(store, storedBefore);
  free(after);

  char emptyFile[PATH_MAX];
  make_path(emptyFile, sizeof emptyFile, importDir, "empty.cht");
  write_file(emptyFile, "", 0);
  assert(!pd_cheats_import_file(&list, dir, crc, emptyFile, false, gba_validator, NULL, &result));

  char failFile[PATH_MAX];
  make_path(failFile, sizeof failFile, importDir, "fail.cht");
  const char fail[] = "cheats = 1\ncheat0_desc = \"Fail\"\ncheat0_code = \"02000000 00000006\"\n";
  write_file(failFile, fail, sizeof fail - 1);
  failRename = 1;
  assert(!pd_cheats_import_file(&list, dir, crc, failFile, false, gba_validator, NULL, &result));
  assert(!failRename && !result.added);
  after = pd_cheats_write(&list);
  assert(after && !strcmp(before, after));
  expect_file(store, storedBefore);
  expect_no_temp(dir);
  free(after);

  free(storedBefore);
  free(before);
  free(padded);
  pd_cheats_free(&list);
  remove_tree(dir);
}

static void test_crc_rename_and_isolation(void) {
  assert(pd_cheats_crc32(0, "123456789", 9) == 0xCBF43926);
  uint32_t chunked = pd_cheats_crc32(0, "123", 3);
  chunked = pd_cheats_crc32(chunked, "456", 3);
  chunked = pd_cheats_crc32(chunked, "789", 3);
  assert(chunked == 0xCBF43926);

  char dir[] = "/tmp/pd-linux-cheats-crc-XXXXXX";
  assert(mkdtemp(dir));
  size_t size = 70001;
  unsigned char *rom = malloc(size);
  assert(rom);
  for (size_t i = 0; i < size; i++)
    rom[i] = (unsigned char)(i * 37 + i / 251);
  char first[PATH_MAX], second[PATH_MAX], renamed[PATH_MAX], other[PATH_MAX], empty[PATH_MAX];
  make_path(first, sizeof first, dir, "first.gba");
  make_path(second, sizeof second, dir, "second.gba");
  make_path(renamed, sizeof renamed, dir, "renamed.gba");
  make_path(other, sizeof other, dir, "other.gba");
  make_path(empty, sizeof empty, dir, "empty.gba");
  write_file(first, rom, size);
  write_file(second, rom, size);
  write_file(empty, "", 0);

  uint32_t expected = pd_cheats_crc32(0, rom, 1);
  expected = pd_cheats_crc32(expected, rom + 1, 4096);
  expected = pd_cheats_crc32(expected, rom + 4097, size - 4097);
  uint32_t firstCrc, secondCrc, otherCrc, emptyCrc;
  assert(pd_cheats_file_crc32(first, &firstCrc) && firstCrc == expected);
  assert(!rename(second, renamed));
  assert(pd_cheats_file_crc32(renamed, &secondCrc) && secondCrc == firstCrc);
  rom[size - 1] ^= 0x80;
  write_file(other, rom, size);
  assert(pd_cheats_file_crc32(other, &otherCrc) && otherCrc != firstCrc);
  assert(pd_cheats_file_crc32(empty, &emptyCrc) && !emptyCrc);

  char firstStore[PATH_MAX], renamedStore[PATH_MAX], otherStore[PATH_MAX], expectedStore[PATH_MAX];
  assert(pd_cheats_store_path(dir, firstCrc, firstStore, sizeof firstStore));
  assert(pd_cheats_store_path(dir, secondCrc, renamedStore, sizeof renamedStore));
  assert(pd_cheats_store_path(dir, otherCrc, otherStore, sizeof otherStore));
  assert(!strcmp(firstStore, renamedStore) && strcmp(firstStore, otherStore));
  snprintf(expectedStore, sizeof expectedStore, "%s/cheats/%08x.cheats", dir, firstCrc);
  assert(!strcmp(firstStore, expectedStore));

  struct pd_cheat_list list;
  pd_cheats_init(&list);
  add_typed(&list, "First", "02000000 00000001");
  assert(pd_cheats_save(dir, firstCrc, &list));
  char *firstText = pd_cheats_write(&list);
  struct pd_cheat_list afterRename;
  pd_cheats_init(&afterRename);
  assert(pd_cheats_load(dir, secondCrc, &afterRename));
  assert(afterRename.count == 1 && !strcmp(afterRename.cheats[0].name, "First"));
  pd_cheats_free(&afterRename);

  struct pd_cheat_list isolated;
  pd_cheats_init(&isolated);
  assert(pd_cheats_load(dir, otherCrc, &isolated) && !isolated.count);
  add_typed(&isolated, "Other", "02000000 00000002");
  assert(pd_cheats_save(dir, otherCrc, &isolated));
  expect_file(firstStore, firstText);
  struct pd_cheat_list otherLoaded;
  pd_cheats_init(&otherLoaded);
  assert(pd_cheats_load(dir, otherCrc, &otherLoaded));
  assert(otherLoaded.count == 1 && !strcmp(otherLoaded.cheats[0].name, "Other"));
  pd_cheats_free(&otherLoaded);
  pd_cheats_free(&isolated);
  pd_cheats_free(&list);
  free(firstText);
  free(rom);
  remove_tree(dir);
}

static void test_discovery(void) {
  char dir[] = "/tmp/pd-linux-cheats-discovery-XXXXXX";
  assert(mkdtemp(dir));
  struct pd_cheat_file_list files;
  assert(pd_cheats_discover_imports(dir, 4, &files));
  assert(!files.count && !files.truncated);
  pd_cheats_file_list_free(&files);

  char cheats[PATH_MAX], imports[PATH_MAX];
  make_path(cheats, sizeof cheats, dir, "cheats");
  make_path(imports, sizeof imports, dir, "cheats/import");
  assert(!mkdir(cheats, 0700));
  assert(!mkdir(imports, 0700));
  const char *names[] = {"c.cheats", "a.cht", "b.CHEATS", "notes.txt"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    char path[PATH_MAX];
    make_path(path, sizeof path, imports, names[i]);
    write_file(path, "x", 1);
  }
  char directory[PATH_MAX];
  make_path(directory, sizeof directory, imports, "skip.cht");
  assert(!mkdir(directory, 0700));

  assert(pd_cheats_discover_imports(dir, 2, &files));
  assert(files.count == 2 && files.truncated);
  assert(strstr(files.paths[0], "/a.cht") && strstr(files.paths[1], "/b.CHEATS"));
  pd_cheats_file_list_free(&files);
  assert(pd_cheats_discover_imports(dir, 8, &files));
  assert(files.count == 3 && !files.truncated);
  assert(strstr(files.paths[0], "/a.cht") && strstr(files.paths[1], "/b.CHEATS") && strstr(files.paths[2], "/c.cheats"));
  pd_cheats_file_list_free(&files);
  assert(pd_cheats_discover_imports(dir, 0, &files));
  assert(!files.count && files.truncated);
  pd_cheats_file_list_free(&files);
  remove_tree(dir);
}

int main(void) {
  test_libretro();
  test_mgba_and_bare_lists();
  test_write_round_trip_and_master();
  test_types_and_typed_codes();
  puts("PASS Android .cht/.cheats/bare-list vectors, directives, master switch and typed/DS validation");

  test_store_and_write_failure();
  test_ds_import();
  test_gba_import_accounting();
  test_persistent_import_and_rollback();
  puts("PASS CRC storage, imported-OFF accounting, 1 MiB cap, atomic write and import rollback");

  test_crc_rename_and_isolation();
  test_discovery();
  puts("PASS whole-file streaming CRC32, ROM rename/isolation and bounded sorted discovery");
}

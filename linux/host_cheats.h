/* Host-independent cheat identity, parsing, validation and per-ROM storage. */
#ifndef POCKET_HOST_CHEATS_H
#define POCKET_HOST_CHEATS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PD_CHEAT_IMPORT_MAX (1u << 20)
#define PD_CHEAT_DIRECTIVE_MAX 16

/* Values match mGBA's GBACheatType. Use pd_cheat_type_choice for UI order. */
enum pd_cheat_type {
  PD_CHEAT_AUTO = 0,
  PD_CHEAT_CODEBREAKER = 1,
  PD_CHEAT_GAMESHARK = 2,
  PD_CHEAT_ACTION_REPLAY = 3,
  PD_CHEAT_TYPE_COUNT = 4
};

struct pd_cheat {
  char *name;
  char **lines;
  size_t lineCount;
  char directive[PD_CHEAT_DIRECTIVE_MAX];
  bool enabled;
};

struct pd_cheat_list {
  struct pd_cheat *cheats;
  size_t count;
  /* A UI/session setting, not part of the .cheats file. Zero-initialization is OFF. */
  bool masterEnabled;
};

struct pd_cheat_import_result {
  size_t added;
  size_t badCheats;
  size_t badLines;
  size_t duplicates;
};

struct pd_cheat_file_list {
  char **paths;
  size_t count;
  bool truncated;
};

/* Returns false when no parser is available. lineValid has lineCount entries,
 * initially false. detectedDirective is a PD_CHEAT_DIRECTIVE_MAX-byte buffer. */
typedef bool (*pd_cheat_validator)(void *context, const struct pd_cheat *cheat, enum pd_cheat_type type,
                                   char *detectedDirective, bool *lineValid);

/* Initialize every pd_cheat_list before its first use and free it afterward.
 * Functions replacing one leave it unchanged on failure. */
void pd_cheats_init(struct pd_cheat_list *list);
void pd_cheats_free(struct pd_cheat_list *list);
bool pd_cheats_copy(struct pd_cheat_list *dst, const struct pd_cheat_list *src);

enum pd_cheat_type pd_cheat_type_choice(size_t index);
const char *pd_cheat_type_label(enum pd_cheat_type type);

/* Parses mGBA .cheats, RetroArch .cht, or a bare list. The parsed master is OFF. */
bool pd_cheats_parse(const char *text, size_t size, const char *fallbackName, struct pd_cheat_list *out);
/* All cheats and their individual flags, in standalone mGBA format.
 * The caller frees the returned string. */
char *pd_cheats_write(const struct pd_cheat_list *list);
/* Empty when the master is OFF; otherwise only individually enabled cheats.
 * The caller frees the returned string. */
char *pd_cheats_core_text(const struct pd_cheat_list *list);

/* Validation is all-lines-or-nothing. DS accepts exactly two uppercase 8-digit
 * hexadecimal words separated by one space and needs no callback. */
bool pd_cheats_validate(struct pd_cheat *cheat, enum pd_cheat_type type, bool ds, pd_cheat_validator validator,
                        void *context, size_t *badLines);
/* A typed/pasted code is enabled after validation; failure does not change list. */
bool pd_cheats_add_typed(struct pd_cheat_list *list, const char *name, const char *rawCode, bool ds,
                         enum pd_cheat_type type, pd_cheat_validator validator, void *context, size_t *badLines);
bool pd_cheats_set_enabled(struct pd_cheat_list *list, size_t index, bool enabled);
bool pd_cheats_remove(struct pd_cheat_list *list, size_t index);

/* Incremental standard CRC32: start with crc=0 and pass each whole-file chunk. */
uint32_t pd_cheats_crc32(uint32_t crc, const void *data, size_t size);
bool pd_cheats_file_crc32(const char *path, uint32_t *crc);
/* DATA/cheats/<eight lowercase CRC digits>.cheats */
bool pd_cheats_store_path(const char *dataDir, uint32_t crc, char *out, size_t size);

/* Load replaces an initialized list transactionally and preserves its current
 * master setting. Saving publishes atomically; an empty list removes the file. */
bool pd_cheats_load(const char *dataDir, uint32_t crc, struct pd_cheat_list *list);
bool pd_cheats_save(const char *dataDir, uint32_t crc, const struct pd_cheat_list *list);

/* Imports are OFF, de-duplicated by name + normalized lines, and capped at 1 MiB.
 * Bad cheats are omitted and counted. False means unreadable/oversized input or
 * another hard failure; list is unchanged on every false return. */
bool pd_cheats_import_text(struct pd_cheat_list *list, const char *text, size_t size, const char *fallbackName, bool ds,
                           pd_cheat_validator validator, void *context, struct pd_cheat_import_result *result);
/* Reads, merges and atomically saves before replacing the in-memory list. */
bool pd_cheats_import_file(struct pd_cheat_list *list, const char *dataDir, uint32_t crc, const char *importPath, bool ds,
                           pd_cheat_validator validator, void *context, struct pd_cheat_import_result *result);

/* Sorted full paths for regular .cht/.cheats files in DATA/cheats/import.
 * At most limit paths are retained; truncated reports additional matches.
 * Zero-initialize or free out before calling; free the result after use. */
bool pd_cheats_discover_imports(const char *dataDir, size_t limit, struct pd_cheat_file_list *out);
void pd_cheats_file_list_free(struct pd_cheat_file_list *files);

#endif

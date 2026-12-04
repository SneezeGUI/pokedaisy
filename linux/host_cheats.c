#include "host_cheats.h"

#include "host_state.h"
#include "pd_fs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

struct pd_span {
  const char *data;
  size_t size;
};

struct pd_code_lines {
  char **items;
  size_t count;
  size_t capacity;
};

struct pd_text {
  char *data;
  size_t size;
  size_t capacity;
};

static char *copy_range(const char *s, size_t size) {
  if (size == SIZE_MAX)
    return NULL;
  char *out = malloc(size + 1);
  if (!out)
    return NULL;
  memcpy(out, s, size);
  out[size] = '\0';
  return out;
}

static char *copy_string(const char *s) { return copy_range(s, strlen(s)); }

static struct pd_span trimmed(const char *s, size_t size) {
  while (size && isspace((unsigned char)*s)) {
    s++;
    size--;
  }
  while (size && isspace((unsigned char)s[size - 1]))
    size--;
  return (struct pd_span){s, size};
}

static bool span_blank(struct pd_span s) { return trimmed(s.data, s.size).size == 0; }

static bool span_equal(struct pd_span s, const char *literal) {
  size_t n = strlen(literal);
  return s.size == n && !memcmp(s.data, literal, n);
}

static bool span_equal_fold(struct pd_span s, const char *literal) {
  size_t n = strlen(literal);
  return s.size == n && !strncasecmp(s.data, literal, n);
}

static bool hex_string(const char *s, size_t size) {
  if (!size)
    return false;
  for (size_t i = 0; i < size; i++)
    if (!isxdigit((unsigned char)s[i]))
      return false;
  return true;
}

static bool game_genie_code(struct pd_span code) {
  if ((code.size != 7 && code.size != 11) || code.data[3] != '-' || (code.size == 11 && code.data[7] != '-'))
    return false;
  for (size_t i = 0; i < code.size; i++)
    if (i != 3 && i != 7 && !isxdigit((unsigned char)code.data[i]))
      return false;
  return true;
}

static bool gb_gameshark_code(struct pd_span code) {
  return code.size == 8 && code.data[0] == '0' && code.data[1] == '1' && hex_string(code.data, code.size);
}

static void uppercase(char *s) {
  for (; *s; s++)
    *s = (char)toupper((unsigned char)*s);
}

static void cheat_free(struct pd_cheat *cheat) {
  for (size_t i = 0; i < cheat->lineCount; i++)
    free(cheat->lines[i]);
  free(cheat->lines);
  free(cheat->name);
  memset(cheat, 0, sizeof *cheat);
}

void pd_cheats_init(struct pd_cheat_list *list) {
  if (list)
    memset(list, 0, sizeof *list);
}

void pd_cheats_free(struct pd_cheat_list *list) {
  if (!list)
    return;
  for (size_t i = 0; i < list->count; i++)
    cheat_free(&list->cheats[i]);
  free(list->cheats);
  memset(list, 0, sizeof *list);
}

static bool grow_array(void **items, size_t *capacity, size_t needed, size_t itemSize) {
  if (needed <= *capacity)
    return true;
  size_t cap = *capacity ? *capacity : 4;
  while (cap < needed) {
    if (cap > SIZE_MAX / 2) {
      cap = needed;
      break;
    }
    cap *= 2;
  }
  if (cap > SIZE_MAX / itemSize)
    return false;
  void *grown = realloc(*items, cap * itemSize);
  if (!grown)
    return false;
  *items = grown;
  *capacity = cap;
  return true;
}

static bool append_cheat(struct pd_cheat_list *list, size_t *capacity, struct pd_cheat *cheat) {
  if (list->count == SIZE_MAX || !grow_array((void **)&list->cheats, capacity, list->count + 1, sizeof *list->cheats))
    return false;
  list->cheats[list->count++] = *cheat;
  memset(cheat, 0, sizeof *cheat);
  return true;
}

static bool append_line(struct pd_code_lines *lines, char *line) {
  if (lines->count == SIZE_MAX || !grow_array((void **)&lines->items, &lines->capacity, lines->count + 1, sizeof *lines->items))
    return false;
  lines->items[lines->count++] = line;
  return true;
}

static void code_lines_free(struct pd_code_lines *lines) {
  for (size_t i = 0; i < lines->count; i++)
    free(lines->items[i]);
  free(lines->items);
  memset(lines, 0, sizeof *lines);
}

static bool clone_cheat(struct pd_cheat *dst, const struct pd_cheat *src) {
  memset(dst, 0, sizeof *dst);
  dst->name = copy_string(src->name ? src->name : "");
  if (!dst->name)
    return false;
  dst->enabled = src->enabled;
  memcpy(dst->directive, src->directive, sizeof dst->directive);
  dst->directive[sizeof dst->directive - 1] = '\0';
  if (src->lineCount) {
    if (src->lineCount > SIZE_MAX / sizeof *dst->lines)
      goto fail;
    dst->lines = calloc(src->lineCount, sizeof *dst->lines);
    if (!dst->lines)
      goto fail;
  }
  for (; dst->lineCount < src->lineCount; dst->lineCount++) {
    dst->lines[dst->lineCount] = copy_string(src->lines[dst->lineCount]);
    if (!dst->lines[dst->lineCount])
      goto fail;
  }
  return true;
fail:
  cheat_free(dst);
  return false;
}

static bool clone_list(struct pd_cheat_list *dst, const struct pd_cheat_list *src) {
  memset(dst, 0, sizeof *dst);
  dst->masterEnabled = src->masterEnabled;
  if (src->count) {
    if (src->count > SIZE_MAX / sizeof *dst->cheats)
      return false;
    dst->cheats = calloc(src->count, sizeof *dst->cheats);
    if (!dst->cheats)
      return false;
  }
  for (; dst->count < src->count; dst->count++)
    if (!clone_cheat(&dst->cheats[dst->count], &src->cheats[dst->count])) {
      pd_cheats_free(dst);
      return false;
    }
  return true;
}

bool pd_cheats_copy(struct pd_cheat_list *dst, const struct pd_cheat_list *src) {
  if (!dst || !src)
    return false;
  if (dst == src)
    return true;
  struct pd_cheat_list copy;
  if (!clone_list(&copy, src))
    return false;
  pd_cheats_free(dst);
  *dst = copy;
  return true;
}

enum pd_cheat_type pd_cheat_type_choice(size_t index) {
  static const enum pd_cheat_type choices[] = {
      PD_CHEAT_AUTO, PD_CHEAT_GAMESHARK, PD_CHEAT_ACTION_REPLAY, PD_CHEAT_CODEBREAKER,
  };
  return index < sizeof choices / sizeof *choices ? choices[index] : PD_CHEAT_TYPE_COUNT;
}

const char *pd_cheat_type_label(enum pd_cheat_type type) {
  switch (type) {
  case PD_CHEAT_AUTO:
    return "AUTO";
  case PD_CHEAT_GAMESHARK:
    return "GAMESHARK";
  case PD_CHEAT_ACTION_REPLAY:
    return "ACTION REPLAY";
  case PD_CHEAT_CODEBREAKER:
    return "CODEBREAKER";
  default:
    return NULL;
  }
}

static bool text_reserve(struct pd_text *text, size_t extra) {
  if (extra > SIZE_MAX - text->size - 1)
    return false;
  size_t needed = text->size + extra + 1;
  if (!grow_array((void **)&text->data, &text->capacity, needed, 1))
    return false;
  return true;
}

static bool text_append_n(struct pd_text *text, const char *s, size_t size) {
  if (!text_reserve(text, size))
    return false;
  memcpy(text->data + text->size, s, size);
  text->size += size;
  text->data[text->size] = '\0';
  return true;
}

static bool text_append(struct pd_text *text, const char *s) { return text_append_n(text, s, strlen(s)); }

static char *text_take(struct pd_text *text) {
  if (!text->data) {
    text->data = copy_string("");
    if (!text->data)
      return NULL;
  }
  char *out = text->data;
  memset(text, 0, sizeof *text);
  return out;
}

static bool next_line(const char *text, size_t size, size_t *offset, struct pd_span *line) {
  if (*offset >= size)
    return false;
  size_t start = *offset, end = start;
  while (end < size && text[end] != '\n' && text[end] != '\r')
    end++;
  *line = (struct pd_span){text + start, end - start};
  if (end < size && text[end] == '\r' && end + 1 < size && text[end + 1] == '\n')
    end++;
  *offset = end < size ? end + 1 : size;
  return true;
}

static bool normalize_code(const char *raw, size_t rawSize, struct pd_code_lines *out) {
  memset(out, 0, sizeof *out);
  struct pd_span *tokens = NULL;
  size_t count = 0, capacity = 0;
  bool valid = true;
  size_t at = 0;
  while (at < rawSize) {
    while (at < rawSize && (raw[at] == '+' || isspace((unsigned char)raw[at])))
      at++;
    size_t start = at;
    while (at < rawSize && raw[at] != '+' && !isspace((unsigned char)raw[at]))
      at++;
    if (at == start)
      continue;
    struct pd_span token = {raw + start, at - start};
    if (!memchr(token.data, ':', token.size) && !game_genie_code(token) && !hex_string(token.data, token.size))
      valid = false;
    if (count == SIZE_MAX || !grow_array((void **)&tokens, &capacity, count + 1, sizeof *tokens))
      goto fail;
    tokens[count++] = token;
  }
  if (!count) {
    free(tokens);
    return true;
  }
  if (!valid) {
    struct pd_span line = trimmed(raw, rawSize);
    char *copy = copy_range(line.data, line.size);
    free(tokens);
    if (!copy || !append_line(out, copy)) {
      free(copy);
      goto fail;
    }
    return true;
  }
  for (size_t i = 0; i < count;) {
    struct pd_span token = tokens[i], next = {0};
    if (i + 1 < count)
      next = tokens[i + 1];
    char *line = NULL;
    if (memchr(token.data, ':', token.size) || game_genie_code(token) ||
        (gb_gameshark_code(token) && (!next.data || gb_gameshark_code(next)))) {
      /* A run of standard 01-prefixed GB GameShark codes is not a GBA address/value pair. */
      line = copy_range(token.data, token.size);
      i++;
    } else if (token.size == 12 || token.size == 16) {
      line = malloc(token.size + 2);
      if (line) {
        memcpy(line, token.data, 8);
        line[8] = ' ';
        memcpy(line + 9, token.data + 8, token.size - 8);
        line[token.size + 1] = '\0';
      }
      i++;
    } else if (token.size == 8 && next.data && hex_string(next.data, next.size) && (next.size == 4 || next.size == 8)) {
      line = malloc(next.size + 10);
      if (line) {
        memcpy(line, token.data, 8);
        line[8] = ' ';
        memcpy(line + 9, next.data, next.size);
        line[next.size + 9] = '\0';
      }
      i += 2;
    } else {
      line = copy_range(token.data, token.size);
      i++;
    }
    if (!line)
      goto fail;
    uppercase(line);
    if (!append_line(out, line)) {
      free(line);
      goto fail;
    }
  }
  free(tokens);
  return true;
fail:
  free(tokens);
  code_lines_free(out);
  return false;
}

static bool normalize_text(const char *raw, struct pd_code_lines *out) {
  memset(out, 0, sizeof *out);
  size_t size = strlen(raw), offset = 0;
  struct pd_span line;
  while (next_line(raw, size, &offset, &line)) {
    struct pd_code_lines normalized;
    if (!normalize_code(line.data, line.size, &normalized))
      goto fail;
    for (size_t i = 0; i < normalized.count; i++) {
      char *owned = normalized.items[i];
      if (!append_line(out, owned)) {
        for (size_t j = i; j < normalized.count; j++)
          free(normalized.items[j]);
        free(normalized.items);
        goto fail;
      }
      normalized.items[i] = NULL;
    }
    free(normalized.items);
  }
  return true;
fail:
  code_lines_free(out);
  return false;
}

static bool known_directive(struct pd_span directive) {
  static const char *const directives[] = {"GSAv1", "GSAv1 raw", "PARv3", "PARv3 raw"};
  for (size_t i = 0; i < sizeof directives / sizeof *directives; i++)
    if (span_equal(directive, directives[i]))
      return true;
  return false;
}

static bool close_mgba_cheat(struct pd_cheat_list *out, size_t *capacity, char **name, struct pd_code_lines *code,
                             const char directive[PD_CHEAT_DIRECTIVE_MAX], bool enabled, bool *open,
                             const char *fallbackName) {
  if (!*open)
    return true;
  if (code->count) {
    if (!*name || span_blank((struct pd_span){*name, strlen(*name)})) {
      free(*name);
      *name = copy_string(fallbackName);
      if (!*name)
        return false;
    }
    struct pd_cheat cheat = {.name = *name,
                             .lines = code->items,
                             .lineCount = code->count,
                             .enabled = enabled};
    memcpy(cheat.directive, directive, sizeof cheat.directive);
    *name = NULL;
    memset(code, 0, sizeof *code);
    if (!append_cheat(out, capacity, &cheat)) {
      cheat_free(&cheat);
      return false;
    }
  }
  free(*name);
  *name = NULL;
  code_lines_free(code);
  *open = false;
  return true;
}

static bool parse_mgba(const char *text, size_t size, const char *fallbackName, struct pd_cheat_list *out) {
  memset(out, 0, sizeof *out);
  size_t capacity = 0, offset = 0;
  char *name = NULL;
  struct pd_code_lines code = {0};
  char directive[PD_CHEAT_DIRECTIVE_MAX] = {0}, setDirective[PD_CHEAT_DIRECTIVE_MAX] = {0};
  bool enabled = true, nextDisabled = false, open = false;
  struct pd_span raw;
  while (next_line(text, size, &offset, &raw)) {
    struct pd_span line = trimmed(raw.data, raw.size);
    if (!line.size)
      continue;
    if (line.data[0] == '#') {
      if (!close_mgba_cheat(out, &capacity, &name, &code, setDirective, enabled, &open, fallbackName))
        goto fail;
      struct pd_span title = trimmed(line.data + 1, line.size - 1);
      name = copy_range(title.data, title.size);
      if (!name)
        goto fail;
      enabled = !nextDisabled;
      nextDisabled = false;
      snprintf(setDirective, sizeof setDirective, "%s", directive);
      open = true;
      continue;
    }
    if (line.data[0] == '!') {
      struct pd_span d = trimmed(line.data + 1, line.size - 1);
      if (span_equal(d, "disabled"))
        nextDisabled = true;
      else if (span_equal(d, "reset"))
        directive[0] = '\0';
      else if (known_directive(d))
        snprintf(directive, sizeof directive, "%.*s", (int)d.size, d.data);
      continue;
    }
    if (!open) {
      enabled = !nextDisabled;
      nextDisabled = false;
      snprintf(setDirective, sizeof setDirective, "%s", directive);
      open = true;
    }
    struct pd_code_lines normalized;
    if (!normalize_code(line.data, line.size, &normalized))
      goto fail;
    for (size_t i = 0; i < normalized.count; i++) {
      char *owned = normalized.items[i];
      if (!append_line(&code, owned)) {
        for (size_t j = i; j < normalized.count; j++)
          free(normalized.items[j]);
        free(normalized.items);
        goto fail;
      }
    }
    free(normalized.items);
  }
  if (!close_mgba_cheat(out, &capacity, &name, &code, setDirective, enabled, &open, fallbackName))
    goto fail;
  return true;
fail:
  free(name);
  code_lines_free(&code);
  pd_cheats_free(out);
  return false;
}

enum pd_retro_field { PD_RETRO_DESC, PD_RETRO_CODE, PD_RETRO_ENABLE };

struct pd_retro_assignment {
  size_t index;
  size_t order;
  enum pd_retro_field field;
  char *value;
};

static int retro_order(const void *a, const void *b) {
  const struct pd_retro_assignment *aa = a, *bb = b;
  if (aa->index != bb->index)
    return aa->index < bb->index ? -1 : 1;
  if (aa->order != bb->order)
    return aa->order < bb->order ? -1 : 1;
  return 0;
}

static bool retro_assignment_line(struct pd_span line, size_t order, struct pd_retro_assignment *out, bool *matched) {
  *matched = false;
  memset(out, 0, sizeof *out);
  if (line.size < 6 || strncasecmp(line.data, "cheat", 5))
    return true;
  size_t at = 5;
  if (at >= line.size || !isdigit((unsigned char)line.data[at]))
    return true;
  size_t index = 0;
  while (at < line.size && isdigit((unsigned char)line.data[at])) {
    unsigned digit = (unsigned)(line.data[at] - '0');
    if (index > ((size_t)INT_MAX - digit) / 10)
      return false;
    index = index * 10 + digit;
    at++;
  }
  if (at >= line.size || line.data[at++] != '_')
    return true;
  size_t keyStart = at;
  while (at < line.size && (line.data[at] == '_' || isalnum((unsigned char)line.data[at])))
    at++;
  if (at == keyStart)
    return true;
  struct pd_span key = {line.data + keyStart, at - keyStart};
  while (at < line.size && isspace((unsigned char)line.data[at]))
    at++;
  if (at >= line.size || line.data[at++] != '=')
    return true;
  while (at < line.size && isspace((unsigned char)line.data[at]))
    at++;
  enum pd_retro_field field;
  if (span_equal_fold(key, "desc"))
    field = PD_RETRO_DESC;
  else if (span_equal_fold(key, "code"))
    field = PD_RETRO_CODE;
  else if (span_equal_fold(key, "enable"))
    field = PD_RETRO_ENABLE;
  else
    return true;
  struct pd_span value = {line.data + at, line.size - at};
  if (value.size >= 2 && value.data[0] == '"' && value.data[value.size - 1] == '"') {
    value.data++;
    value.size -= 2;
  }
  out->value = copy_range(value.data, value.size);
  if (!out->value)
    return false;
  out->index = index;
  out->order = order;
  out->field = field;
  *matched = true;
  return true;
}

static char *retro_name(const char *desc, size_t index) {
  if (desc && !span_blank((struct pd_span){desc, strlen(desc)}))
    return copy_string(desc);
  char number[32];
  snprintf(number, sizeof number, "%zu", index + 1);
  size_t size = strlen(number) + 6;
  char *name = malloc(size + 1);
  if (name)
    snprintf(name, size + 1, "CHEAT %s", number);
  return name;
}

static bool parse_libretro(const char *text, size_t size, struct pd_cheat_list *out) {
  memset(out, 0, sizeof *out);
  struct pd_retro_assignment *assignments = NULL;
  size_t count = 0, capacity = 0, offset = 0, order = 0;
  struct pd_span raw;
  while (next_line(text, size, &offset, &raw)) {
    struct pd_span line = trimmed(raw.data, raw.size);
    struct pd_retro_assignment assignment;
    bool matched;
    if (!retro_assignment_line(line, order++, &assignment, &matched))
      goto fail;
    if (!matched)
      continue;
    if (count == SIZE_MAX || !grow_array((void **)&assignments, &capacity, count + 1, sizeof *assignments)) {
      free(assignment.value);
      goto fail;
    }
    assignments[count++] = assignment;
  }
  if (count > 1)
    qsort(assignments, count, sizeof *assignments, retro_order);
  size_t listCapacity = 0, at = 0;
  while (at < count) {
    size_t index = assignments[at].index;
    char *desc = NULL, *code = NULL;
    bool enabled = false;
    while (at < count && assignments[at].index == index) {
      struct pd_retro_assignment *a = &assignments[at++];
      if (a->field == PD_RETRO_DESC) {
        free(desc);
        desc = a->value;
        a->value = NULL;
      } else if (a->field == PD_RETRO_CODE) {
        free(code);
        code = a->value;
        a->value = NULL;
      } else {
        enabled = !strcasecmp(a->value, "true");
        free(a->value);
        a->value = NULL;
      }
    }
    if (code) {
      struct pd_code_lines normalized;
      if (!normalize_text(code, &normalized)) {
        free(desc);
        free(code);
        goto fail;
      }
      if (normalized.count) {
        struct pd_cheat cheat = {.name = retro_name(desc, index),
                                 .lines = normalized.items,
                                 .lineCount = normalized.count,
                                 .enabled = enabled};
        if (!cheat.name || !append_cheat(out, &listCapacity, &cheat)) {
          cheat_free(&cheat);
          free(desc);
          free(code);
          goto fail;
        }
        memset(&normalized, 0, sizeof normalized);
      }
      code_lines_free(&normalized);
    }
    free(desc);
    free(code);
  }
  free(assignments);
  return true;
fail:
  for (size_t i = 0; i < count; i++)
    free(assignments[i].value);
  free(assignments);
  pd_cheats_free(out);
  return false;
}

static bool libretro_document(const char *text, size_t size) {
  size_t offset = 0;
  struct pd_span raw;
  while (next_line(text, size, &offset, &raw)) {
    struct pd_span line = trimmed(raw.data, raw.size);
    if (line.size < 6 || strncasecmp(line.data, "cheats", 6))
      continue;
    size_t at = 6;
    while (at < line.size && isspace((unsigned char)line.data[at]))
      at++;
    if (at < line.size && line.data[at] == '=')
      return true;
  }
  return false;
}

static bool parse_document(const char *text, size_t size, const char *fallbackName, struct pd_cheat_list *out) {
  if (size >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) {
    text += 3;
    size -= 3;
  }
  if (!fallbackName)
    fallbackName = "CHEAT";
  return libretro_document(text, size) ? parse_libretro(text, size, out) : parse_mgba(text, size, fallbackName, out);
}

bool pd_cheats_parse(const char *text, size_t size, const char *fallbackName, struct pd_cheat_list *out) {
  if (!out || (!text && size))
    return false;
  struct pd_cheat_list parsed;
  if (!parse_document(text ? text : "", size, fallbackName, &parsed))
    return false;
  pd_cheats_free(out);
  *out = parsed;
  return true;
}

static char *serialize_cheats(const struct pd_cheat_list *list, bool enabledOnly, bool honorMaster) {
  if (!list || (honorMaster && !list->masterEnabled))
    return copy_string("");
  struct pd_text text = {0};
  for (size_t i = 0; i < list->count; i++) {
    const struct pd_cheat *cheat = &list->cheats[i];
    if (enabledOnly && !cheat->enabled)
      continue;
    if (!text_append(&text, "!reset\n") || (!cheat->enabled && !text_append(&text, "!disabled\n")))
      goto fail;
    if (cheat->directive[0] && (!text_append(&text, "!") || !text_append(&text, cheat->directive) ||
                                !text_append(&text, "\n")))
      goto fail;
    const char *name = cheat->name ? cheat->name : "";
    struct pd_span title = trimmed(name, strlen(name));
    if (!text_append(&text, "# "))
      goto fail;
    for (size_t j = 0; j < title.size; j++) {
      char c = title.data[j] == '\n' || title.data[j] == '\r' ? ' ' : title.data[j];
      if (!text_append_n(&text, &c, 1))
        goto fail;
    }
    if (!text_append(&text, "\n"))
      goto fail;
    for (size_t j = 0; j < cheat->lineCount; j++)
      if (!text_append(&text, cheat->lines[j]) || !text_append(&text, "\n"))
        goto fail;
  }
  return text_take(&text);
fail:
  free(text.data);
  return NULL;
}

char *pd_cheats_write(const struct pd_cheat_list *list) {
  return list ? serialize_cheats(list, false, false) : NULL;
}

char *pd_cheats_core_text(const struct pd_cheat_list *list) {
  return list ? serialize_cheats(list, true, true) : NULL;
}

enum pd_check_status { PD_CHECK_INVALID, PD_CHECK_VALID, PD_CHECK_ERROR };

static bool ds_line_valid(const char *line) {
  if (strlen(line) != 17 || line[8] != ' ')
    return false;
  for (size_t i = 0; i < 17; i++) {
    if (i == 8)
      continue;
    if (!((line[i] >= '0' && line[i] <= '9') || (line[i] >= 'A' && line[i] <= 'F')))
      return false;
  }
  return true;
}

static enum pd_check_status check_cheat(struct pd_cheat *cheat, enum pd_cheat_type type, bool ds,
                                        pd_cheat_validator validator, void *context, size_t *badLines) {
  if (badLines)
    *badLines = 0;
  if (!cheat || !pd_cheat_type_label(type))
    return PD_CHECK_ERROR;
  if (!cheat->lineCount)
    return PD_CHECK_INVALID;
  if (ds) {
    size_t bad = 0;
    for (size_t i = 0; i < cheat->lineCount; i++)
      bad += !ds_line_valid(cheat->lines[i]);
    if (badLines)
      *badLines = bad;
    if (bad)
      return PD_CHECK_INVALID;
    cheat->directive[0] = '\0';
    return PD_CHECK_VALID;
  }
  if (!validator) {
    if (badLines)
      *badLines = cheat->lineCount;
    return PD_CHECK_INVALID;
  }
  bool *lineValid = calloc(cheat->lineCount, sizeof *lineValid);
  if (!lineValid)
    return PD_CHECK_ERROR;
  char detected[PD_CHEAT_DIRECTIVE_MAX] = {0};
  bool parsed = validator(context, cheat, type, detected, lineValid);
  size_t bad = cheat->lineCount;
  if (parsed) {
    bad = 0;
    for (size_t i = 0; i < cheat->lineCount; i++)
      bad += !lineValid[i];
  }
  free(lineValid);
  if (badLines)
    *badLines = bad;
  if (!parsed || bad)
    return PD_CHECK_INVALID;
  if (!memchr(detected, '\0', sizeof detected))
    return PD_CHECK_ERROR;
  snprintf(cheat->directive, sizeof cheat->directive, "%s", detected);
  return PD_CHECK_VALID;
}

bool pd_cheats_validate(struct pd_cheat *cheat, enum pd_cheat_type type, bool ds, pd_cheat_validator validator,
                        void *context, size_t *badLines) {
  return check_cheat(cheat, type, ds, validator, context, badLines) == PD_CHECK_VALID;
}

bool pd_cheats_add_typed(struct pd_cheat_list *list, const char *name, const char *rawCode, bool ds,
                         enum pd_cheat_type type, pd_cheat_validator validator, void *context, size_t *badLines) {
  if (badLines)
    *badLines = 0;
  if (!list || !rawCode || !pd_cheat_type_label(type))
    return false;
  struct pd_code_lines lines;
  if (!normalize_text(rawCode, &lines))
    return false;
  struct pd_cheat cheat = {.lines = lines.items, .lineCount = lines.count, .enabled = true};
  struct pd_span title = trimmed(name ? name : "", name ? strlen(name) : 0);
  if (title.size)
    cheat.name = copy_range(title.data, title.size);
  else {
    char fallback[64];
    snprintf(fallback, sizeof fallback, "CHEAT %zu", list->count + 1);
    cheat.name = copy_string(fallback);
  }
  if (!cheat.name) {
    cheat_free(&cheat);
    return false;
  }
  enum pd_check_status checked = check_cheat(&cheat, type, ds, validator, context, badLines);
  if (checked != PD_CHECK_VALID) {
    cheat_free(&cheat);
    return false;
  }
  size_t capacity = list->count;
  if (!append_cheat(list, &capacity, &cheat)) {
    cheat_free(&cheat);
    return false;
  }
  return true;
}

bool pd_cheats_set_enabled(struct pd_cheat_list *list, size_t index, bool enabled) {
  if (!list || index >= list->count)
    return false;
  list->cheats[index].enabled = enabled;
  return true;
}

bool pd_cheats_remove(struct pd_cheat_list *list, size_t index) {
  if (!list || index >= list->count)
    return false;
  cheat_free(&list->cheats[index]);
  if (index + 1 < list->count)
    memmove(&list->cheats[index], &list->cheats[index + 1], (list->count - index - 1) * sizeof *list->cheats);
  list->count--;
  memset(&list->cheats[list->count], 0, sizeof *list->cheats);
  return true;
}

uint32_t pd_cheats_crc32(uint32_t crc, const void *data, size_t size) {
  static const uint32_t table[16] = {
      0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
      0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
  };
  const unsigned char *bytes = data;
  crc = ~crc;
  for (size_t i = 0; i < size; i++) {
    crc ^= bytes[i];
    crc = (crc >> 4) ^ table[crc & 15];
    crc = (crc >> 4) ^ table[crc & 15];
  }
  return ~crc;
}

bool pd_cheats_file_crc32(const char *path, uint32_t *crc) {
  if (!path || !crc)
    return false;
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  unsigned char buffer[65536];
  uint32_t value = pd_cheats_crc32(0, NULL, 0);
  bool ok = true;
  for (;;) {
    size_t got = fread(buffer, 1, sizeof buffer, file);
    if (got)
      value = pd_cheats_crc32(value, buffer, got);
    if (got != sizeof buffer) {
      if (ferror(file))
        ok = false;
      break;
    }
  }
  if (fclose(file) != 0)
    ok = false;
  if (ok)
    *crc = value;
  return ok;
}

bool pd_cheats_store_path(const char *dataDir, uint32_t crc, char *out, size_t size) {
  if (!dataDir || !*dataDir || !out)
    return false;
  int n = snprintf(out, size, "%s/cheats/%08x.cheats", dataDir, crc);
  return n >= 0 && (size_t)n < size;
}

static bool directory_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool make_directory(const char *path) {
  if (directory_exists(path))
    return true;
  if (pd_mkdir(path) != 0 && errno != EEXIST)
    return false;
  return directory_exists(path);
}

static bool make_store_dir(const char *dataDir) {
  if (!make_directory(dataDir))
    return false;
  size_t size = strlen(dataDir) + sizeof "/cheats";
  char *dir = malloc(size);
  if (!dir)
    return false;
  snprintf(dir, size, "%s/cheats", dataDir);
  bool ok = make_directory(dir);
  free(dir);
  return ok;
}

bool pd_cheats_load(const char *dataDir, uint32_t crc, struct pd_cheat_list *list) {
  if (!list)
    return false;
  char path[PATH_MAX];
  if (!pd_cheats_store_path(dataDir, crc, path, sizeof path))
    return false;
  size_t size = 0;
  errno = 0;
  unsigned char *bytes = pd_state_read_file(path, &size, PD_STATE_FILE_MAX);
  if (!bytes) {
    if (errno != ENOENT)
      return false;
    struct pd_cheat_list empty = {.masterEnabled = list->masterEnabled};
    pd_cheats_free(list);
    *list = empty;
    return true;
  }
  char *text = malloc(size + 1);
  if (!text) {
    free(bytes);
    return false;
  }
  memcpy(text, bytes, size);
  text[size] = '\0';
  free(bytes);
  struct pd_cheat_list loaded;
  bool ok = parse_document(text, size, "CHEAT", &loaded);
  free(text);
  if (!ok)
    return false;
  loaded.masterEnabled = list->masterEnabled;
  pd_cheats_free(list);
  *list = loaded;
  return true;
}

bool pd_cheats_save(const char *dataDir, uint32_t crc, const struct pd_cheat_list *list) {
  if (!list)
    return false;
  char path[PATH_MAX];
  if (!pd_cheats_store_path(dataDir, crc, path, sizeof path))
    return false;
  if (!list->count)
    return pd_state_remove_file(path);
  if (!make_store_dir(dataDir))
    return false;
  char *text = pd_cheats_write(list);
  if (!text)
    return false;
  bool ok = pd_state_write_file(path, text, strlen(text), true);
  free(text);
  return ok;
}

static bool same_cheat(const struct pd_cheat *a, const struct pd_cheat *b) {
  if (strcmp(a->name, b->name) || a->lineCount != b->lineCount)
    return false;
  for (size_t i = 0; i < a->lineCount; i++)
    if (strcmp(a->lines[i], b->lines[i]))
      return false;
  return true;
}

static bool merge_import(const struct pd_cheat_list *base, const char *text, size_t size, const char *fallbackName,
                         bool ds, pd_cheat_validator validator, void *context, struct pd_cheat_list *out,
                         struct pd_cheat_import_result *result) {
  memset(out, 0, sizeof *out);
  struct pd_cheat_import_result counts = {0};
  if (!clone_list(out, base))
    return false;
  struct pd_cheat_list parsed;
  if (!parse_document(text, size, fallbackName, &parsed)) {
    pd_cheats_free(out);
    return false;
  }
  size_t capacity = out->count;
  for (size_t i = 0; i < parsed.count; i++) {
    struct pd_cheat *cheat = &parsed.cheats[i];
    size_t bad = 0;
    enum pd_check_status checked = check_cheat(cheat, PD_CHEAT_AUTO, ds, validator, context, &bad);
    if (checked == PD_CHECK_ERROR)
      goto fail;
    if (checked == PD_CHECK_INVALID) {
      counts.badCheats++;
      counts.badLines += bad;
      continue;
    }
    bool duplicate = false;
    for (size_t j = 0; j < out->count; j++)
      if (same_cheat(&out->cheats[j], cheat)) {
        duplicate = true;
        break;
      }
    if (duplicate) {
      counts.duplicates++;
      continue;
    }
    cheat->enabled = false;
    if (!append_cheat(out, &capacity, cheat))
      goto fail;
    counts.added++;
  }
  pd_cheats_free(&parsed);
  *result = counts;
  return true;
fail:
  pd_cheats_free(&parsed);
  pd_cheats_free(out);
  return false;
}

bool pd_cheats_import_text(struct pd_cheat_list *list, const char *text, size_t size, const char *fallbackName, bool ds,
                           pd_cheat_validator validator, void *context, struct pd_cheat_import_result *result) {
  struct pd_cheat_import_result counts = {0};
  if (result)
    *result = counts;
  if (!list || (!text && size) || size > PD_CHEAT_IMPORT_MAX)
    return false;
  struct pd_cheat_list merged;
  if (!merge_import(list, text ? text : "", size, fallbackName, ds, validator, context, &merged, &counts))
    return false;
  pd_cheats_free(list);
  *list = merged;
  if (result)
    *result = counts;
  return true;
}

static unsigned char *read_import(const char *path, size_t *size) {
  *size = 0;
  FILE *file = fopen(path, "rb");
  if (!file)
    return NULL;
  unsigned char *data = malloc((size_t)PD_CHEAT_IMPORT_MAX + 2);
  if (!data) {
    fclose(file);
    return NULL;
  }
  bool ok = true;
  while (*size <= PD_CHEAT_IMPORT_MAX) {
    size_t left = (size_t)PD_CHEAT_IMPORT_MAX + 1 - *size;
    size_t want = left < 8192 ? left : 8192;
    size_t got = fread(data + *size, 1, want, file);
    *size += got;
    if (got != want) {
      if (ferror(file))
        ok = false;
      break;
    }
  }
  if (fclose(file) != 0)
    ok = false;
  if (!ok || !*size || *size > PD_CHEAT_IMPORT_MAX) {
    free(data);
    *size = 0;
    return NULL;
  }
  data[*size] = '\0';
  return data;
}

static char *import_fallback_name(const char *path) {
  const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\');
  if (back && (!slash || back > slash))
    slash = back;
  const char *name = slash ? slash + 1 : path;
  const char *dot = strrchr(name, '.');
  size_t size = dot ? (size_t)(dot - name) : strlen(name);
  return size ? copy_range(name, size) : copy_string("CHEAT");
}

bool pd_cheats_import_file(struct pd_cheat_list *list, const char *dataDir, uint32_t crc, const char *importPath, bool ds,
                           pd_cheat_validator validator, void *context, struct pd_cheat_import_result *result) {
  struct pd_cheat_import_result counts = {0};
  if (result)
    *result = counts;
  if (!list || !importPath)
    return false;
  size_t size;
  unsigned char *text = read_import(importPath, &size);
  if (!text)
    return false;
  char *fallback = import_fallback_name(importPath);
  if (!fallback) {
    free(text);
    return false;
  }
  struct pd_cheat_list merged;
  bool ok = merge_import(list, (const char *)text, size, fallback, ds, validator, context, &merged, &counts);
  free(fallback);
  free(text);
  if (!ok)
    return false;
  if (counts.added && !pd_cheats_save(dataDir, crc, &merged)) {
    pd_cheats_free(&merged);
    return false;
  }
  pd_cheats_free(list);
  *list = merged;
  if (result)
    *result = counts;
  return true;
}

static char *join_path(const char *dir, const char *name) {
  int n = snprintf(NULL, 0, "%s/%s", dir, name);
  if (n < 0)
    return NULL;
  char *path = malloc((size_t)n + 1);
  if (path)
    snprintf(path, (size_t)n + 1, "%s/%s", dir, name);
  return path;
}

static bool import_extension(const char *name) {
  const char *dot = strrchr(name, '.');
  return dot && (!strcasecmp(dot, ".cht") || !strcasecmp(dot, ".cheats"));
}

void pd_cheats_file_list_free(struct pd_cheat_file_list *files) {
  if (!files)
    return;
  for (size_t i = 0; i < files->count; i++)
    free(files->paths[i]);
  free(files->paths);
  memset(files, 0, sizeof *files);
}

bool pd_cheats_discover_imports(const char *dataDir, size_t limit, struct pd_cheat_file_list *out) {
  if (!out || !dataDir)
    return false;
  memset(out, 0, sizeof *out);
  char *dir = join_path(dataDir, "cheats/import");
  if (!dir)
    return false;
  DIR *scan = opendir(dir);
  free(dir);
  if (!scan)
    return errno == ENOENT;
  size_t capacity = 0;
  bool ok = true;
  struct dirent *entry;
  while ((entry = readdir(scan))) {
    if (!import_extension(entry->d_name))
      continue;
    char *path = join_path(dataDir, "cheats/import");
    char *full = path ? join_path(path, entry->d_name) : NULL;
    free(path);
    if (!full) {
      ok = false;
      break;
    }
    struct stat st;
    if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
      free(full);
      continue;
    }
    if (!limit) {
      out->truncated = true;
      free(full);
      continue;
    }
    size_t at = 0;
    while (at < out->count && strcmp(out->paths[at], full) < 0)
      at++;
    if (out->count == limit) {
      out->truncated = true;
      if (at == out->count) {
        free(full);
        continue;
      }
      free(out->paths[out->count - 1]);
      out->count--;
    }
    if (!grow_array((void **)&out->paths, &capacity, out->count + 1, sizeof *out->paths)) {
      free(full);
      ok = false;
      break;
    }
    if (at < out->count)
      memmove(&out->paths[at + 1], &out->paths[at], (out->count - at) * sizeof *out->paths);
    out->paths[at] = full;
    out->count++;
  }
  if (closedir(scan) != 0)
    ok = false;
  if (!ok) {
    pd_cheats_file_list_free(out);
    return false;
  }
  return true;
}

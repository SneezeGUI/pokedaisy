#ifndef POCKET_HOST_TEXT_H
#define POCKET_HOST_TEXT_H

#include <stdbool.h>
#include <stddef.h>

#define PD_HOST_TEXT_MAX (1u << 20)

enum pd_host_text_key {
  PD_HOST_TEXT_ACCEPT,
  PD_HOST_TEXT_CANCEL,
  PD_HOST_TEXT_NEWLINE,
  PD_HOST_TEXT_BACKSPACE,
  PD_HOST_TEXT_CLEAR,
};

struct pd_host_text {
  bool active, accepted, multiline;
  size_t maxCharacters;
  char *hint;
  char *text;
};

void pd_host_text_init(struct pd_host_text *prompt);
void pd_host_text_free(struct pd_host_text *prompt);
bool pd_host_text_begin(struct pd_host_text *prompt, const char *hint, const char *initial, int maxCharacters,
                        bool multiline);
bool pd_host_text_insert(struct pd_host_text *prompt, const char *utf8);
bool pd_host_text_key(struct pd_host_text *prompt, enum pd_host_text_key key);
bool pd_host_text_copy(const struct pd_host_text *prompt, char *out, size_t outLen);
size_t pd_host_text_characters(const char *utf8);
/* A bounded suffix for drawing an append-only editor without hiding its cursor. */
const char *pd_host_text_tail(const struct pd_host_text *prompt, size_t maxBytes, unsigned maxLines);

#endif

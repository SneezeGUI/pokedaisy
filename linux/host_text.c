#include "host_text.h"

#include <stdlib.h>
#include <string.h>

static char *copy_string(const char *s) {
  size_t n = strlen(s) + 1;
  char *copy = malloc(n);
  if (copy)
    memcpy(copy, s, n);
  return copy;
}

void pd_host_text_init(struct pd_host_text *prompt) {
  if (prompt)
    memset(prompt, 0, sizeof *prompt);
}

void pd_host_text_free(struct pd_host_text *prompt) {
  if (!prompt)
    return;
  free(prompt->hint);
  free(prompt->text);
  memset(prompt, 0, sizeof *prompt);
}

size_t pd_host_text_characters(const char *utf8) {
  size_t count = 0;
  if (utf8)
    for (const unsigned char *p = (const unsigned char *)utf8; *p; p++)
      count += (*p & 0xC0) != 0x80;
  return count;
}

bool pd_host_text_begin(struct pd_host_text *prompt, const char *hint, const char *initial, int maxCharacters,
                        bool multiline) {
  if (!prompt || !initial || maxCharacters < 1 || (size_t)maxCharacters > PD_HOST_TEXT_MAX ||
      strlen(initial) > PD_HOST_TEXT_MAX)
    return false;
  struct pd_host_text next;
  pd_host_text_init(&next);
  next.active = true;
  next.multiline = multiline;
  next.maxCharacters = (size_t)maxCharacters;
  next.hint = copy_string(hint ? hint : "TEXT");
  next.text = copy_string("");
  if (!next.hint || !next.text || !pd_host_text_insert(&next, initial)) {
    pd_host_text_free(&next);
    return false;
  }
  pd_host_text_free(prompt);
  *prompt = next;
  return true;
}

bool pd_host_text_insert(struct pd_host_text *prompt, const char *utf8) {
  if (!prompt || !prompt->active || !prompt->text || !utf8)
    return false;
  size_t inputSize = strlen(utf8);
  char *converted = malloc(inputSize + 1);
  if (!converted)
    return false;
  size_t used = 0;
  for (size_t i = 0; i < inputSize; i++) {
    unsigned char c = (unsigned char)utf8[i];
    if (c == '\r' || c == '\n') {
      if (c == '\r' && i + 1 < inputSize && utf8[i + 1] == '\n')
        i++;
      converted[used++] = prompt->multiline ? '\n' : ' ';
    } else if (c == '\t')
      converted[used++] = ' ';
    else if (c >= 0x20 || c >= 0x80)
      converted[used++] = (char)c;
  }
  converted[used] = 0;
  size_t oldSize = strlen(prompt->text);
  size_t characters = pd_host_text_characters(prompt->text) + pd_host_text_characters(converted);
  if (characters > prompt->maxCharacters || used > PD_HOST_TEXT_MAX - oldSize) {
    free(converted);
    return false;
  }
  char *grown = realloc(prompt->text, oldSize + used + 1);
  if (!grown) {
    free(converted);
    return false;
  }
  prompt->text = grown;
  memcpy(prompt->text + oldSize, converted, used + 1);
  free(converted);
  return true;
}

bool pd_host_text_key(struct pd_host_text *prompt, enum pd_host_text_key key) {
  if (!prompt || !prompt->active || !prompt->text)
    return false;
  if (key == PD_HOST_TEXT_ACCEPT) {
    prompt->accepted = prompt->text[0] != 0;
    prompt->active = false;
    return prompt->accepted;
  }
  if (key == PD_HOST_TEXT_CANCEL) {
    prompt->accepted = false;
    prompt->active = false;
    return true;
  }
  if (key == PD_HOST_TEXT_NEWLINE)
    return prompt->multiline && pd_host_text_insert(prompt, "\n");
  if (key == PD_HOST_TEXT_CLEAR) {
    prompt->text[0] = 0;
    return true;
  }
  if (key == PD_HOST_TEXT_BACKSPACE) {
    size_t n = strlen(prompt->text);
    if (n) {
      n--;
      while (n && (((unsigned char)prompt->text[n] & 0xC0) == 0x80))
        n--;
      prompt->text[n] = 0;
    }
    return true;
  }
  return false;
}

bool pd_host_text_copy(const struct pd_host_text *prompt, char *out, size_t outLen) {
  if (!prompt || !prompt->text || !out || !outLen)
    return false;
  size_t n = strlen(prompt->text);
  if (n >= outLen)
    return false;
  memcpy(out, prompt->text, n + 1);
  return true;
}

const char *pd_host_text_tail(const struct pd_host_text *prompt, size_t maxBytes, unsigned maxLines) {
  static const char empty[] = "";
  if (!prompt || !prompt->text)
    return empty;
  const char *start = prompt->text, *end = prompt->text + strlen(prompt->text);
  if (maxLines) {
    unsigned lines = 1;
    for (const char *p = end; p > start;) {
      --p;
      if (*p == '\n') {
        if (lines == maxLines) {
          start = p + 1;
          break;
        }
        lines++;
      }
    }
  }
  if ((size_t)(end - start) > maxBytes) {
    start = end - maxBytes;
    while (start < end && (((unsigned char)*start & 0xC0) == 0x80))
      start++;
  }
  return start;
}

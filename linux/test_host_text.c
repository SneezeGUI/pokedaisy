#include "host_text.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_long_and_bounded(void) {
  struct pd_host_text prompt;
  pd_host_text_init(&prompt);
  size_t size = 5000;
  char *path = malloc(size + 1);
  assert(path);
  for (size_t i = 0; i < size; i++)
    path[i] = (char)('a' + i % 26);
  path[size] = 0;
  assert(pd_host_text_begin(&prompt, "A much longer hint than the old fixed prompt", path, 5000, false));
  char *out = malloc(size + 1);
  assert(out);
  assert(pd_host_text_copy(&prompt, out, size + 1));
  assert(!strcmp(path, out));
  assert(!pd_host_text_copy(&prompt, out, size));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_ACCEPT));
  assert(!prompt.active && prompt.accepted);

  assert(pd_host_text_begin(&prompt, "LIMIT", "ab", 4, false));
  assert(pd_host_text_insert(&prompt, "cd"));
  assert(!pd_host_text_insert(&prompt, "e"));
  assert(!strcmp(prompt.text, "abcd"));
  assert(!pd_host_text_begin(&prompt, "BAD", "too many", 2, false));
  assert(!strcmp(prompt.text, "abcd"));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_ACCEPT));
  free(out);
  free(path);
  pd_host_text_free(&prompt);
}

static void test_utf8_and_controls(void) {
  struct pd_host_text prompt;
  pd_host_text_init(&prompt);
  assert(pd_host_text_begin(&prompt, "UTF8", "A\xC3\xA9\xF0\x9F\x99\x82", 8, false));
  assert(pd_host_text_characters(prompt.text) == 3);
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_BACKSPACE));
  assert(!strcmp(prompt.text, "A\xC3\xA9"));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_BACKSPACE));
  assert(!strcmp(prompt.text, "A"));
  assert(pd_host_text_insert(&prompt, "B\r\nC\tD\x01"));
  assert(!strcmp(prompt.text, "AB C D"));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_CLEAR));
  assert(!*prompt.text);
  assert(!pd_host_text_key(&prompt, PD_HOST_TEXT_ACCEPT));
  assert(!prompt.active && !prompt.accepted);

  char accents[48 * 2 + 1], copied[95 * 4 + 1];
  for (size_t i = 0; i < 48; i++)
    memcpy(accents + i * 2, "\xC3\xA9", 2);
  accents[sizeof accents - 1] = 0;
  assert(pd_host_text_begin(&prompt, "CHEAT NAME", accents, 95, false));
  assert(pd_host_text_characters(prompt.text) == 48 && strlen(prompt.text) == 96);
  assert(!pd_host_text_copy(&prompt, copied, 96));
  assert(pd_host_text_copy(&prompt, copied, sizeof copied) && !strcmp(copied, accents));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_ACCEPT));
  pd_host_text_free(&prompt);
}

static void test_multiline_and_tail(void) {
  struct pd_host_text prompt;
  pd_host_text_init(&prompt);
  assert(pd_host_text_begin(&prompt, "CODE", "02003000 0000005A", 1000, true));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_NEWLINE));
  assert(pd_host_text_insert(&prompt, "32003001 00A5\r\n02003002 12345678"));
  const char expected[] = "02003000 0000005A\n32003001 00A5\n02003002 12345678";
  assert(!strcmp(prompt.text, expected));
  assert(!strcmp(pd_host_text_tail(&prompt, 100, 2), "32003001 00A5\n02003002 12345678"));
  const char *tail = pd_host_text_tail(&prompt, 5, 0);
  assert(strlen(tail) <= 5 && !strcmp(tail, "45678"));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_ACCEPT));
  char out[128];
  assert(pd_host_text_copy(&prompt, out, sizeof out) && !strcmp(out, expected));

  assert(pd_host_text_begin(&prompt, "CODE", "one\ntwo\nthree", 100, true));
  assert(!strcmp(pd_host_text_tail(&prompt, 100, 2), "two\nthree"));
  assert(pd_host_text_key(&prompt, PD_HOST_TEXT_CANCEL));
  assert(!prompt.active && !prompt.accepted);
  pd_host_text_free(&prompt);
}

int main(void) {
  test_long_and_bounded();
  test_utf8_and_controls();
  test_multiline_and_tail();
  puts("PASS dynamic long text, transactional limits, UTF-8 editing and multiline accept/cancel");
  return 0;
}

#ifndef JUNIPER_COMMON_H
#define JUNIPER_COMMON_H

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

/* One diagnostic shared by Juniper and Oksa.  `message` is heap owned. */
typedef struct {
    unsigned line;
    char *message;
} JunErr;

void jerr_set(JunErr *err, unsigned line, const char *fmt, ...);
void jerr_clear(JunErr *err);

void *jalloc(size_t size);
void *jrealloc(void *pointer, size_t size);
char *jstrdup(const char *text);
char *jstrndup(const char *text, size_t len);

/* Growable byte buffer.  It always keeps a trailing NUL after `len`. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_append_n(StrBuf *sb, const char *data, size_t len);
void sb_append(StrBuf *sb, const char *text);
void sb_append_char(StrBuf *sb, char ch);
void sb_appendf(StrBuf *sb, const char *fmt, ...);
char *sb_detach(StrBuf *sb, size_t *len_out);

/* UTF-8 helpers.  Decoding an invalid byte yields U+FFFD and advances one. */
size_t utf8_decode(const char *text, size_t len, size_t at, unsigned *cp);
void utf8_encode(StrBuf *sb, unsigned cp);
size_t utf8_count(const char *text, size_t len);
size_t utf8_prev(const char *text, size_t at);
size_t utf8_prefix_chars(const char *text, size_t len, size_t chars);
int utf8_valid(const char *text, size_t len);
int utf8_ident_start(unsigned cp);
int utf8_ident_continue(unsigned cp);

char *jread_file_text(const char *path, size_t *len_out, char **error_out);
int jfile_exists(const char *path);

#endif

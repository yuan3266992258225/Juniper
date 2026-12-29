#include "common.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void *jalloc(size_t size) {
    void *pointer = malloc(size == 0 ? 1 : size);
    if (!pointer) {
        fputs("Juniper: out of memory\n", stderr);
        exit(70);
    }
    return pointer;
}

void *jrealloc(void *pointer, size_t size) {
    void *next = realloc(pointer, size == 0 ? 1 : size);
    if (!next) {
        fputs("Juniper: out of memory\n", stderr);
        exit(70);
    }
    return next;
}

char *jstrdup(const char *text) {
    return jstrndup(text, strlen(text));
}

char *jstrndup(const char *text, size_t len) {
    char *copy = jalloc(len + 1);
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

void jerr_set(JunErr *err, unsigned line, const char *fmt, ...) {
    va_list args;
    va_list copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    free(err->message);
    err->message = jalloc((size_t)(needed > 0 ? needed : 0) + 1);
    if (needed > 0) {
        vsnprintf(err->message, (size_t)needed + 1, fmt, args);
    } else {
        err->message[0] = '\0';
    }
    err->line = line;
    va_end(args);
}

void jerr_clear(JunErr *err) {
    free(err->message);
    err->message = NULL;
    err->line = 0;
}

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_reserve(StrBuf *sb, size_t extra) {
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) {
        return;
    }
    size_t cap = sb->cap ? sb->cap : 64;
    while (cap < needed) {
        cap *= 2;
    }
    sb->data = jrealloc(sb->data, cap);
    sb->cap = cap;
}

void sb_append_n(StrBuf *sb, const char *data, size_t len) {
    if (len == 0) {
        sb_reserve(sb, 0);
        if (sb->data) sb->data[sb->len] = '\0';
        return;
    }
    sb_reserve(sb, len);
    memcpy(sb->data + sb->len, data, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *text) {
    sb_append_n(sb, text, strlen(text));
}

void sb_append_char(StrBuf *sb, char ch) {
    sb_append_n(sb, &ch, 1);
}

void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list args;
    va_list copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed > 0) {
        sb_reserve(sb, (size_t)needed);
        vsnprintf(sb->data + sb->len, (size_t)needed + 1, fmt, args);
        sb->len += (size_t)needed;
    }
    va_end(args);
}

char *sb_detach(StrBuf *sb, size_t *len_out) {
    if (!sb->data) {
        sb_reserve(sb, 0);
        sb->data[0] = '\0';
    }
    char *data = sb->data;
    if (len_out) *len_out = sb->len;
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    return data;
}

static int is_cont(unsigned char byte) { return (byte & 0xC0) == 0x80; }

size_t utf8_decode(const char *text, size_t len, size_t at, unsigned *cp) {
    const unsigned char *bytes = (const unsigned char *)text;
    unsigned char first = at < len ? bytes[at] : 0;
    if (first < 0x80) {
        *cp = first;
        return 1;
    }
    size_t need = 0;
    unsigned value = 0;
    if ((first & 0xE0) == 0xC0) {
        need = 2;
        value = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        need = 3;
        value = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
        need = 4;
        value = first & 0x07;
    } else {
        *cp = 0xFFFD;
        return 1;
    }
    if (at + need > len) {
        *cp = 0xFFFD;
        return 1;
    }
    for (size_t i = 1; i < need; i++) {
        if (!is_cont(bytes[at + i])) {
            *cp = 0xFFFD;
            return 1;
        }
        value = (value << 6) | (bytes[at + i] & 0x3F);
    }
    if ((need == 2 && value < 0x80) || (need == 3 && value < 0x800) ||
        (need == 4 && value < 0x10000) || value > 0x10FFFF ||
        (value >= 0xD800 && value <= 0xDFFF)) {
        *cp = 0xFFFD;
        return 1;
    }
    *cp = value;
    return need;
}

void utf8_encode(StrBuf *sb, unsigned cp) {
    if (cp < 0x80) {
        sb_append_char(sb, (char)cp);
    } else if (cp < 0x800) {
        char out[2] = {(char)(0xC0 | (cp >> 6)), (char)(0x80 | (cp & 0x3F))};
        sb_append_n(sb, out, 2);
    } else if (cp < 0x10000) {
        char out[3] = {(char)(0xE0 | (cp >> 12)),
                       (char)(0x80 | ((cp >> 6) & 0x3F)),
                       (char)(0x80 | (cp & 0x3F))};
        sb_append_n(sb, out, 3);
    } else {
        char out[4] = {(char)(0xF0 | (cp >> 18)),
                       (char)(0x80 | ((cp >> 12) & 0x3F)),
                       (char)(0x80 | ((cp >> 6) & 0x3F)),
                       (char)(0x80 | (cp & 0x3F))};
        sb_append_n(sb, out, 4);
    }
}

size_t utf8_count(const char *text, size_t len) {
    size_t count = 0;
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        at += utf8_decode(text, len, at, &cp);
        count++;
    }
    return count;
}

size_t utf8_prev(const char *text, size_t at) {
    if (at == 0) return 0;
    at--;
    while (at > 0 && (((unsigned char)text[at]) & 0xC0) == 0x80) {
        at--;
    }
    return at;
}

size_t utf8_prefix_chars(const char *text, size_t len, size_t chars) {
    size_t at = 0;
    size_t seen = 0;
    while (at < len && seen < chars) {
        unsigned cp;
        at += utf8_decode(text, len, at, &cp);
        seen++;
    }
    return at;
}

int utf8_valid(const char *text, size_t len) {
    size_t at = 0;
    const unsigned char *bytes = (const unsigned char *)text;
    while (at < len) {
        unsigned char first = bytes[at];
        size_t need;
        unsigned cp;
        if (first < 0x80) {
            at++;
            continue;
        } else if ((first & 0xE0) == 0xC0) {
            need = 2;
            cp = first & 0x1F;
        } else if ((first & 0xF0) == 0xE0) {
            need = 3;
            cp = first & 0x0F;
        } else if ((first & 0xF8) == 0xF0) {
            need = 4;
            cp = first & 0x07;
        } else {
            return 0;
        }
        if (at + need > len) return 0;
        for (size_t i = 1; i < need; i++) {
            if (!is_cont(bytes[at + i])) return 0;
            cp = (cp << 6) | (bytes[at + i] & 0x3F);
        }
        if ((need == 2 && cp < 0x80) || (need == 3 && cp < 0x800) ||
            (need == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            return 0;
        }
        at += need;
    }
    return 1;
}

static int is_space_cp(unsigned cp) {
    return cp == 0x20 || cp == 0x09 || cp == 0x0A || cp == 0x0D ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0xA0 || cp == 0x1680 ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000 || cp == 0x85;
}

static int is_combining(unsigned cp) {
    return (cp >= 0x0300 && cp <= 0x036F) ||
           (cp >= 0x1AB0 && cp <= 0x1AFF) ||
           (cp >= 0x1DC0 && cp <= 0x1DFF) ||
           (cp >= 0x20D0 && cp <= 0x20FF) ||
           (cp >= 0xFE20 && cp <= 0xFE2F) ||
           (cp >= 0x1F3FB && cp <= 0x1F3FF);
}

/*
 * The lexer is deliberately friendly to Finnish and other Unicode letters.
 * ASCII uses the precise ranges; for non-ASCII we accept letters/marks and
 * reject whitespace and the punctuation/symbol blocks that commonly appear
 * next to identifiers.  Combining marks are continuation characters only.
 */
int utf8_ident_start(unsigned cp) {
    if (cp == '_') return 1;
    if (cp < 0x80) {
        return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    }
    if (is_space_cp(cp) || is_combining(cp) || cp == 0xFEFF || cp == 0xB7) return 0;
    if (cp >= 0x2000 && cp <= 0x2BFF) return 0; /* punctuation and arrows */
    if (cp >= 0x3000 && cp <= 0x303F) return 0; /* CJK punctuation */
    if (cp >= 0xFE10 && cp <= 0xFE6F) return 0;
    if (cp >= 0xFF00 && cp <= 0xFF20) return 0;
    if (cp >= 0x1F000 && cp <= 0x1FAFF) return 0; /* emoji and pictographs */
    return 1;
}

int utf8_ident_continue(unsigned cp) {
    if (cp == '_' || (cp >= '0' && cp <= '9')) return 1;
    if (is_combining(cp)) return 1;
    return utf8_ident_start(cp);
}

int jfile_exists(const char *path) {
    struct stat info;
    return stat(path, &info) == 0;
}

char *jread_file_text(const char *path, size_t *len_out, char **error_out) {
    if (error_out) *error_out = NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (error_out) {
            StrBuf message;
            sb_init(&message);
            sb_appendf(&message, "%s (os error %d)", strerror(errno), errno);
            *error_out = sb_detach(&message, NULL);
        }
        return NULL;
    }
    struct stat info;
    if (fstat(fd, &info) != 0) {
        int saved = errno;
        close(fd);
        if (error_out) {
            StrBuf message;
            sb_init(&message);
            sb_appendf(&message, "%s (os error %d)", strerror(saved), saved);
            *error_out = sb_detach(&message, NULL);
        }
        return NULL;
    }
    if (S_ISDIR(info.st_mode)) {
        close(fd);
        if (error_out) {
            StrBuf message;
            sb_init(&message);
            sb_appendf(&message, "%s (os error %d)", strerror(EISDIR), EISDIR);
            *error_out = sb_detach(&message, NULL);
        }
        return NULL;
    }
    StrBuf data;
    sb_init(&data);
    char chunk[8192];
    for (;;) {
        ssize_t got = read(fd, chunk, sizeof chunk);
        if (got < 0) {
            int saved = errno;
            close(fd);
            sb_free(&data);
            if (error_out) {
                StrBuf message;
                sb_init(&message);
                sb_appendf(&message, "%s (os error %d)", strerror(saved), saved);
                *error_out = sb_detach(&message, NULL);
            }
            return NULL;
        }
        if (got == 0) break;
        sb_append_n(&data, chunk, (size_t)got);
    }
    close(fd);
    if (!utf8_valid(data.data ? data.data : "", data.len)) {
        sb_free(&data);
        if (error_out) *error_out = jstrdup("stream did not contain valid UTF-8");
        return NULL;
    }
    return sb_detach(&data, len_out);
}

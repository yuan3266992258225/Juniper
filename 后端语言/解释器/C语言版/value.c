#include "value.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

Value *value_null(void) {
    Value *v = jalloc(sizeof *v);
    memset(v, 0, sizeof *v);
    v->type = VAL_NULL;
    return v;
}

Value *value_bool(int boolean) {
    Value *v = jalloc(sizeof *v);
    memset(v, 0, sizeof *v);
    v->type = VAL_BOOL;
    v->u.boolean = boolean ? 1 : 0;
    return v;
}

Value *value_num(double number) {
    Value *v = jalloc(sizeof *v);
    memset(v, 0, sizeof *v);
    v->type = VAL_NUM;
    v->u.number = number;
    return v;
}

Value *value_strn(const char *text, size_t len) {
    Value *v = jalloc(sizeof *v);
    memset(v, 0, sizeof *v);
    v->type = VAL_STR;
    v->u.string.data = jstrndup(text ? text : "", len);
    v->u.string.len = len;
    return v;
}

Value *value_str(const char *text) { return value_strn(text, strlen(text)); }

Value *value_take(char *data, size_t len) {
    Value *v = jalloc(sizeof *v);
    memset(v, 0, sizeof *v);
    v->type = VAL_STR;
    v->u.string.data = data;
    v->u.string.len = len;
    return v;
}

Value *value_copy(const Value *value) {
    if (!value) return NULL;
    switch (value->type) {
        case VAL_NULL: return value_null();
        case VAL_BOOL: return value_bool(value->u.boolean);
        case VAL_NUM: return value_num(value->u.number);
        case VAL_STR: return value_strn(value->u.string.data, value->u.string.len);
        case VAL_ARR: {
            Value *copy = value_null();
            copy->type = VAL_ARR;
            for (size_t i = 0; i < value->u.array.len; i++) {
                value_array_push(copy, value_copy(value->u.array.items[i]));
            }
            return copy;
        }
        case VAL_OBJ: {
            Value *copy = value_null();
            copy->type = VAL_OBJ;
            for (size_t i = 0; i < value->u.object.len; i++) {
                ObjEntry *entry = &value->u.object.entries[i];
                value_object_set_n(copy, entry->key, entry->key_len,
                                   value_copy(entry->value));
            }
            return copy;
        }
    }
    return value_null();
}

void value_free(Value *value) {
    if (!value) return;
    switch (value->type) {
        case VAL_STR:
            free(value->u.string.data);
            break;
        case VAL_ARR:
            for (size_t i = 0; i < value->u.array.len; i++) {
                value_free(value->u.array.items[i]);
            }
            free(value->u.array.items);
            break;
        case VAL_OBJ:
            for (size_t i = 0; i < value->u.object.len; i++) {
                free(value->u.object.entries[i].key);
                value_free(value->u.object.entries[i].value);
            }
            free(value->u.object.entries);
            break;
        default:
            break;
    }
    free(value);
}

void value_array_push(Value *array, Value *item) {
    if (!array || array->type != VAL_ARR) {
        value_free(item);
        return;
    }
    if (array->u.array.len == array->u.array.cap) {
        size_t cap = array->u.array.cap ? array->u.array.cap * 2 : 8;
        array->u.array.items =
            jrealloc(array->u.array.items, cap * sizeof(Value *));
        array->u.array.cap = cap;
    }
    array->u.array.items[array->u.array.len++] = item;
}

void value_object_set_n(Value *object, const char *key, size_t key_len,
                        Value *value) {
    if (!object || object->type != VAL_OBJ) {
        value_free(value);
        return;
    }
    for (size_t i = 0; i < object->u.object.len; i++) {
        ObjEntry *entry = &object->u.object.entries[i];
        if (entry->key_len == key_len && memcmp(entry->key, key, key_len) == 0) {
            value_free(entry->value);
            entry->value = value;
            return;
        }
    }
    if (object->u.object.len == object->u.object.cap) {
        size_t cap = object->u.object.cap ? object->u.object.cap * 2 : 8;
        object->u.object.entries =
            jrealloc(object->u.object.entries, cap * sizeof(ObjEntry));
        object->u.object.cap = cap;
    }
    ObjEntry *entry = &object->u.object.entries[object->u.object.len++];
    entry->key = jstrndup(key, key_len);
    entry->key_len = key_len;
    entry->value = value;
}

void value_object_set(Value *object, const char *key, Value *value) {
    value_object_set_n(object, key, strlen(key), value);
}

Value *value_object_get_n(const Value *object, const char *key, size_t key_len) {
    if (!object || object->type != VAL_OBJ) return NULL;
    for (size_t i = object->u.object.len; i > 0; i--) {
        ObjEntry *entry = &object->u.object.entries[i - 1];
        if (entry->key_len == key_len && memcmp(entry->key, key, key_len) == 0) {
            return entry->value;
        }
    }
    return NULL;
}

Value *value_object_get(const Value *object, const char *key) {
    return value_object_get_n(object, key, strlen(key));
}

const char *value_type_name(const Value *value) {
    switch (value->type) {
        case VAL_NULL: return "null";
        case VAL_BOOL: return "boolean";
        case VAL_NUM: return "number";
        case VAL_STR: return "string";
        case VAL_ARR: return "array";
        case VAL_OBJ: return "object";
    }
    return "unknown";
}

int value_equal(const Value *a, const Value *b) {
    if (a->type != b->type) return 0;
    switch (a->type) {
        case VAL_NULL: return 1;
        case VAL_BOOL: return (a->u.boolean != 0) == (b->u.boolean != 0);
        case VAL_NUM: return a->u.number == b->u.number;
        case VAL_STR:
            return a->u.string.len == b->u.string.len &&
                   memcmp(a->u.string.data, b->u.string.data,
                          a->u.string.len) == 0;
        case VAL_ARR:
            if (a->u.array.len != b->u.array.len) return 0;
            for (size_t i = 0; i < a->u.array.len; i++) {
                if (!value_equal(a->u.array.items[i], b->u.array.items[i]))
                    return 0;
            }
            return 1;
        case VAL_OBJ:
            if (a->u.object.len != b->u.object.len) return 0;
            for (size_t i = 0; i < a->u.object.len; i++) {
                ObjEntry *ea = &a->u.object.entries[i];
                ObjEntry *eb = &b->u.object.entries[i];
                if (ea->key_len != eb->key_len ||
                    memcmp(ea->key, eb->key, ea->key_len) != 0 ||
                    !value_equal(ea->value, eb->value))
                    return 0;
            }
            return 1;
    }
    return 0;
}

/*
 * Render a double in Juniper's display style: shortest round-tripping digits,
 * always plain decimal notation (never an exponent), and no trailing ".0".
 */
void value_format_number(double number, StrBuf *out) {
    if (isnan(number)) {
        sb_append(out, "NaN");
        return;
    }
    if (isinf(number)) {
        sb_append(out, signbit(number) ? "-inf" : "inf");
        return;
    }
    if (number == 0.0) {
        /* Juniper's formatter normalises both signed zeroes to "0". */
        sb_append(out, "0");
        return;
    }
    char shortest[64];
    shortest[0] = '\0';
    for (int precision = 1; precision <= 17; precision++) {
        char candidate[64];
        snprintf(candidate, sizeof candidate, "%.*g", precision, number);
        char *end = NULL;
        double parsed = strtod(candidate, &end);
        if (end && *end == '\0' && parsed == number) {
            strcpy(shortest, candidate);
            break;
        }
    }
    if (shortest[0] == '\0') {
        snprintf(shortest, sizeof shortest, "%.17g", number);
    }
    const char *cursor = shortest;
    const char *sign = "";
    if (*cursor == '-') {
        sign = "-";
        cursor++;
    }
    StrBuf digits;
    sb_init(&digits);
    long decpos = 0;
    int after_dot = 0;
    int exponent = 0;
    int exponent_sign = 1;
    for (; *cursor; cursor++) {
        char ch = *cursor;
        if (ch >= '0' && ch <= '9') {
            sb_append_char(&digits, ch);
            if (!after_dot) decpos++;
        } else if (ch == '.') {
            after_dot = 1;
        } else if (ch == 'e' || ch == 'E') {
            cursor++;
            if (*cursor == '+' || *cursor == '-') {
                exponent_sign = *cursor == '-' ? -1 : 1;
                cursor++;
            }
            while (*cursor >= '0' && *cursor <= '9') {
                exponent = exponent * 10 + (*cursor - '0');
                cursor++;
            }
            break;
        }
    }
    decpos += exponent_sign * exponent;
    size_t first = 0;
    while (first < digits.len && digits.data[first] == '0') {
        first++;
        decpos--;
    }
    size_t last = digits.len;
    while (last > first + 1 && digits.data[last - 1] == '0') {
        last--;
    }
    const char *number_digits = digits.data ? digits.data + first : "";
    size_t n = last > first ? last - first : 1;
    sb_append(out, sign);
    if (decpos <= 0) {
        sb_append(out, "0.");
        for (long i = 0; i < -decpos; i++) sb_append_char(out, '0');
        sb_append_n(out, number_digits, n);
    } else if ((size_t)decpos >= n) {
        sb_append_n(out, number_digits, n);
        for (long i = 0; i < decpos - (long)n; i++) sb_append_char(out, '0');
    } else {
        sb_append_n(out, number_digits, (size_t)decpos);
        sb_append_char(out, '.');
        sb_append_n(out, number_digits + decpos, n - (size_t)decpos);
    }
    sb_free(&digits);
}

void value_quote_json(StrBuf *out, const char *text, size_t len) {
    sb_append_char(out, '"');
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(text, len, at, &cp);
        switch (cp) {
            case '"': sb_append(out, "\\\""); break;
            case '\\': sb_append(out, "\\\\"); break;
            case '\n': sb_append(out, "\\n"); break;
            case '\r': sb_append(out, "\\r"); break;
            case '\t': sb_append(out, "\\t"); break;
            case '\b': sb_append(out, "\\b"); break;
            case '\f': sb_append(out, "\\f"); break;
            default:
                if (cp < 0x20) {
                    sb_appendf(out, "\\u%04x", cp);
                } else {
                    sb_append_n(out, text + at, used);
                }
                break;
        }
        at += used;
    }
    sb_append_char(out, '"');
}

static void write_compact(const Value *value, StrBuf *out) {
    switch (value->type) {
        case VAL_NULL: sb_append(out, "null"); break;
        case VAL_BOOL: sb_append(out, value->u.boolean ? "true" : "false"); break;
        case VAL_NUM: value_format_number(value->u.number, out); break;
        case VAL_STR:
            value_quote_json(out, value->u.string.data, value->u.string.len);
            break;
        case VAL_ARR:
            sb_append_char(out, '[');
            for (size_t i = 0; i < value->u.array.len; i++) {
                if (i) sb_append_char(out, ',');
                write_compact(value->u.array.items[i], out);
            }
            sb_append_char(out, ']');
            break;
        case VAL_OBJ:
            sb_append_char(out, '{');
            for (size_t i = 0; i < value->u.object.len; i++) {
                ObjEntry *entry = &value->u.object.entries[i];
                if (i) sb_append_char(out, ',');
                value_quote_json(out, entry->key, entry->key_len);
                sb_append_char(out, ':');
                write_compact(entry->value, out);
            }
            sb_append_char(out, '}');
            break;
    }
}

static void indent(int level, StrBuf *out) {
    for (int i = 0; i < level; i++) sb_append(out, "  ");
}

static void write_pretty(const Value *value, int level, StrBuf *out) {
    if (value->type == VAL_ARR) {
        if (value->u.array.len == 0) {
            sb_append(out, "[]");
            return;
        }
        sb_append(out, "[\n");
        for (size_t i = 0; i < value->u.array.len; i++) {
            indent(level + 1, out);
            write_pretty(value->u.array.items[i], level + 1, out);
            if (i + 1 < value->u.array.len) sb_append_char(out, ',');
            sb_append_char(out, '\n');
        }
        indent(level, out);
        sb_append_char(out, ']');
        return;
    }
    if (value->type == VAL_OBJ) {
        if (value->u.object.len == 0) {
            sb_append(out, "{}");
            return;
        }
        sb_append(out, "{\n");
        for (size_t i = 0; i < value->u.object.len; i++) {
            ObjEntry *entry = &value->u.object.entries[i];
            indent(level + 1, out);
            value_quote_json(out, entry->key, entry->key_len);
            sb_append(out, ": ");
            write_pretty(entry->value, level + 1, out);
            if (i + 1 < value->u.object.len) sb_append_char(out, ',');
            sb_append_char(out, '\n');
        }
        indent(level, out);
        sb_append_char(out, '}');
        return;
    }
    write_compact(value, out);
}

void value_write_compact(const Value *value, StrBuf *out) {
    write_compact(value, out);
}

void value_write_pretty(const Value *value, int level, StrBuf *out) {
    write_pretty(value, level, out);
}

char *value_to_compact(const Value *value) {
    StrBuf out;
    sb_init(&out);
    write_compact(value, &out);
    return sb_detach(&out, NULL);
}

char *value_to_pretty(const Value *value) {
    StrBuf out;
    sb_init(&out);
    write_pretty(value, 0, &out);
    return sb_detach(&out, NULL);
}

/* ------------------------------------------------------------------ JSON */

typedef struct {
    const char *text;
    size_t len;
    size_t at;
    char *error;
} JsonParser;

static int json_fail(JsonParser *parser, const char *fmt, ...) {
    if (parser->error) return 0;
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    parser->error = jalloc((size_t)(needed > 0 ? needed : 0) + 1);
    if (needed > 0) vsnprintf(parser->error, (size_t)needed + 1, fmt, args);
    else parser->error[0] = '\0';
    va_end(args);
    return 0;
}

static void json_skip_ws(JsonParser *parser) {
    while (parser->at < parser->len) {
        char ch = parser->text[parser->at];
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r')
            parser->at++;
        else
            break;
    }
}

static Value *json_value(JsonParser *parser);

static Value *json_string(JsonParser *parser) {
    parser->at++; /* opening quote */
    StrBuf out;
    sb_init(&out);
    while (parser->at < parser->len) {
        unsigned char ch = (unsigned char)parser->text[parser->at];
        if (ch == '"') {
            parser->at++;
            size_t length = 0;
            char *data = sb_detach(&out, &length);
            return value_take(data, length);
        }
        if (ch == '\\') {
            parser->at++;
            if (parser->at >= parser->len) {
                sb_free(&out);
                json_fail(parser, "unterminated string");
                return NULL;
            }
            char escape = parser->text[parser->at++];
            switch (escape) {
                case '"': sb_append_char(&out, '"'); break;
                case '\\': sb_append_char(&out, '\\'); break;
                case '/': sb_append_char(&out, '/'); break;
                case 'n': sb_append_char(&out, '\n'); break;
                case 't': sb_append_char(&out, '\t'); break;
                case 'r': sb_append_char(&out, '\r'); break;
                case 'b': sb_append_char(&out, '\b'); break;
                case 'f': sb_append_char(&out, '\f'); break;
                case 'u': {
                    if (parser->at + 4 > parser->len) {
                        sb_free(&out);
                        json_fail(parser, "unterminated unicode escape");
                        return NULL;
                    }
                    char hex[5];
                    for (int i = 0; i < 4; i++)
                        hex[i] = parser->text[parser->at + (size_t)i];
                    hex[4] = '\0';
                    parser->at += 4;
                    int ok = 1;
                    unsigned code = 0;
                    for (int i = 0; i < 4; i++) {
                        char c = hex[i];
                        int digit;
                        if (c >= '0' && c <= '9') digit = c - '0';
                        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
                        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
                        else {
                            ok = 0;
                            break;
                        }
                        code = code * 16 + (unsigned)digit;
                    }
                    if (!ok) {
                        sb_free(&out);
                        json_fail(parser, "invalid unicode escape `\\u%s`", hex);
                        return NULL;
                    }
                    if (code >= 0xD800 && code <= 0xDFFF) code = 0xFFFD;
                    utf8_encode(&out, code);
                    break;
                }
                default:
                    sb_free(&out);
                    json_fail(parser, "invalid escape `\\%c`", escape);
                    return NULL;
            }
            continue;
        }
        /* Copy raw bytes, including newlines and non-ASCII sequences. */
        sb_append_char(&out, (char)ch);
        parser->at++;
    }
    sb_free(&out);
    json_fail(parser, "unterminated string");
    return NULL;
}

static int json_literal(JsonParser *parser, const char *word) {
    size_t length = strlen(word);
    if (parser->at + length <= parser->len &&
        memcmp(parser->text + parser->at, word, length) == 0) {
        parser->at += length;
        return 1;
    }
    json_fail(parser, "invalid literal, expected `%s`", word);
    return 0;
}

static Value *json_number(JsonParser *parser) {
    size_t start = parser->at;
    if (parser->at < parser->len && parser->text[parser->at] == '-')
        parser->at++;
    while (parser->at < parser->len && parser->text[parser->at] >= '0' &&
           parser->text[parser->at] <= '9')
        parser->at++;
    if (parser->at < parser->len && parser->text[parser->at] == '.') {
        parser->at++;
        while (parser->at < parser->len && parser->text[parser->at] >= '0' &&
               parser->text[parser->at] <= '9')
            parser->at++;
    }
    if (parser->at < parser->len &&
        (parser->text[parser->at] == 'e' || parser->text[parser->at] == 'E')) {
        parser->at++;
        if (parser->at < parser->len &&
            (parser->text[parser->at] == '+' || parser->text[parser->at] == '-'))
            parser->at++;
        while (parser->at < parser->len && parser->text[parser->at] >= '0' &&
               parser->text[parser->at] <= '9')
            parser->at++;
    }
    size_t raw_len = parser->at - start;
    char *raw = jstrndup(parser->text + start, raw_len);
    char *end = NULL;
    double number = strtod(raw, &end);
    int valid = raw_len > 0 && end && *end == '\0' && end != raw;
    if (!valid) {
        json_fail(parser, "invalid JSON number `%s`", raw);
        free(raw);
        return NULL;
    }
    free(raw);
    return value_num(number);
}

static Value *json_object(JsonParser *parser) {
    parser->at++;
    Value *object = value_null();
    object->type = VAL_OBJ;
    json_skip_ws(parser);
    if (parser->at < parser->len && parser->text[parser->at] == '}') {
        parser->at++;
        return object;
    }
    for (;;) {
        json_skip_ws(parser);
        if (parser->at >= parser->len || parser->text[parser->at] != '"') {
            json_fail(parser, "expected a string key at offset %zu", parser->at);
            value_free(object);
            return NULL;
        }
        size_t key_start = parser->at;
        Value *key_value = json_string(parser);
        if (!key_value) {
            value_free(object);
            return NULL;
        }
        (void)key_start;
        json_skip_ws(parser);
        if (parser->at >= parser->len || parser->text[parser->at] != ':') {
            json_fail(parser, "expected `:` after key at offset %zu", parser->at + 1);
            value_free(key_value);
            value_free(object);
            return NULL;
        }
        parser->at++;
        Value *item = json_value(parser);
        if (!item) {
            value_free(key_value);
            value_free(object);
            return NULL;
        }
        value_object_set_n(object, key_value->u.string.data,
                           key_value->u.string.len, item);
        value_free(key_value);
        json_skip_ws(parser);
        if (parser->at >= parser->len) {
            json_fail(parser, "expected `,` or `}` at offset %zu", parser->at + 1);
            value_free(object);
            return NULL;
        }
        char next = parser->text[parser->at++];
        if (next == ',') continue;
        if (next == '}') return object;
        json_fail(parser, "expected `,` or `}` at offset %zu", parser->at);
        value_free(object);
        return NULL;
    }
}

static Value *json_array(JsonParser *parser) {
    parser->at++;
    Value *array = value_null();
    array->type = VAL_ARR;
    json_skip_ws(parser);
    if (parser->at < parser->len && parser->text[parser->at] == ']') {
        parser->at++;
        return array;
    }
    for (;;) {
        Value *item = json_value(parser);
        if (!item) {
            value_free(array);
            return NULL;
        }
        value_array_push(array, item);
        json_skip_ws(parser);
        if (parser->at >= parser->len) {
            json_fail(parser, "expected `,` or `]` at offset %zu", parser->at + 1);
            value_free(array);
            return NULL;
        }
        char next = parser->text[parser->at++];
        if (next == ',') continue;
        if (next == ']') return array;
        json_fail(parser, "expected `,` or `]` at offset %zu", parser->at);
        value_free(array);
        return NULL;
    }
}

static Value *json_value(JsonParser *parser) {
    json_skip_ws(parser);
    if (parser->at >= parser->len) {
        json_fail(parser, "unexpected end of JSON input");
        return NULL;
    }
    char ch = parser->text[parser->at];
    if (ch == '{') return json_object(parser);
    if (ch == '[') return json_array(parser);
    if (ch == '"') return json_string(parser);
    if (ch == 't') {
        return json_literal(parser, "true") ? value_bool(1) : NULL;
    }
    if (ch == 'f') {
        return json_literal(parser, "false") ? value_bool(0) : NULL;
    }
    if (ch == 'n') {
        return json_literal(parser, "null") ? value_null() : NULL;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) return json_number(parser);
    unsigned cp;
    size_t used = utf8_decode(parser->text, parser->len, parser->at, &cp);
    StrBuf glyph;
    sb_init(&glyph);
    sb_append_n(&glyph, parser->text + parser->at, used);
    json_fail(parser, "unexpected character `%s` at offset %zu", glyph.data, parser->at);
    sb_free(&glyph);
    return NULL;
}

Value *value_parse_json(const char *text, size_t len, char **error_out) {
    if (error_out) *error_out = NULL;
    JsonParser parser = {text, len, 0, NULL};
    json_skip_ws(&parser);
    Value *value = json_value(&parser);
    if (!value) {
        if (error_out) {
            *error_out = parser.error ? parser.error : jstrdup("invalid JSON");
        } else {
            free(parser.error);
        }
        return NULL;
    }
    json_skip_ws(&parser);
    if (parser.at != parser.len) {
        value_free(value);
        if (error_out)
            json_fail(&parser, "trailing data at offset %zu", parser.at);
        if (error_out) {
            *error_out = parser.error;
        } else {
            free(parser.error);
        }
        return NULL;
    }
    free(parser.error);
    return value;
}

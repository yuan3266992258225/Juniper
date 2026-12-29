#ifndef JUNIPER_VALUE_H
#define JUNIPER_VALUE_H

#include "common.h"

typedef enum {
    VAL_NULL,
    VAL_BOOL,
    VAL_NUM,
    VAL_STR,
    VAL_ARR,
    VAL_OBJ
} ValueType;

typedef struct Value Value;

typedef struct {
    char *key;
    size_t key_len;
    Value *value;
} ObjEntry;

struct Value {
    ValueType type;
    union {
        int boolean;
        double number;
        struct {
            char *data;
            size_t len;
        } string;
        struct {
            Value **items;
            size_t len;
            size_t cap;
        } array;
        struct {
            ObjEntry *entries;
            size_t len;
            size_t cap;
        } object;
    } u;
};

Value *value_null(void);
Value *value_bool(int boolean);
Value *value_num(double number);
Value *value_str(const char *text);
Value *value_strn(const char *text, size_t len);
Value *value_take(char *data, size_t len);
Value *value_copy(const Value *value);
void value_free(Value *value);

void value_array_push(Value *array, Value *item);
void value_object_set_n(Value *object, const char *key, size_t key_len, Value *value);
void value_object_set(Value *object, const char *key, Value *value);
Value *value_object_get(const Value *object, const char *key);
Value *value_object_get_n(const Value *object, const char *key, size_t key_len);

const char *value_type_name(const Value *value);
int value_equal(const Value *left, const Value *right);
void value_write_compact(const Value *value, StrBuf *out);
void value_write_pretty(const Value *value, int level, StrBuf *out);
char *value_to_compact(const Value *value);
char *value_to_pretty(const Value *value);
void value_format_number(double number, StrBuf *out);
void value_quote_json(StrBuf *out, const char *text, size_t len);

/* Returns NULL and fills *error_out (heap owned) on invalid JSON. */
Value *value_parse_json(const char *text, size_t len, char **error_out);

#endif

#include "backend.h"
#include "frontend.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CALL_DEPTH 500
#define MAX_LOOP_ITERATIONS 1000000

typedef struct {
    char *name;
    Value *value;
} Binding;

typedef struct {
    Binding *items;
    size_t len;
    size_t cap;
} Scope;

typedef struct {
    char *name;
    Stmt *stmt;
} FnEntry;

typedef struct {
    Scope *scopes;
    size_t nscopes;
    size_t scopes_cap;
    FnEntry *functions;
    size_t nfunctions;
    size_t functions_cap;
    StrBuf out;
    Value *last;
    unsigned fn_depth;
    JunErr *err;
} Interpreter;

typedef enum { FLOW_NORMAL, FLOW_RETURN, FLOW_ERROR } FlowKind;

typedef struct {
    FlowKind kind;
    Value *value;
} Flow;

static Flow flow_normal(void) {
    Flow flow = {FLOW_NORMAL, NULL};
    return flow;
}

static Flow flow_return(Value *value) {
    Flow flow = {FLOW_RETURN, value};
    return flow;
}

static Flow flow_error(void) {
    Flow flow = {FLOW_ERROR, NULL};
    return flow;
}

static void scope_free(Scope *scope) {
    for (size_t i = 0; i < scope->len; i++) {
        free(scope->items[i].name);
        value_free(scope->items[i].value);
    }
    free(scope->items);
    scope->items = NULL;
    scope->len = scope->cap = 0;
}

static void interpreter_init(Interpreter *it, JunErr *err) {
    memset(it, 0, sizeof *it);
    it->err = err;
    sb_init(&it->out);
    it->scopes = jalloc(sizeof(Scope));
    memset(it->scopes, 0, sizeof(Scope));
    it->nscopes = 1;
    it->scopes_cap = 1;
    it->last = NULL;
}

static void interpreter_free(Interpreter *it) {
    sb_free(&it->out);
    value_free(it->last);
    for (size_t i = 0; i < it->nscopes; i++) scope_free(&it->scopes[i]);
    free(it->scopes);
    for (size_t i = 0; i < it->nfunctions; i++)
        free(it->functions[i].name);
    free(it->functions);
    memset(it, 0, sizeof *it);
}

static int runtime_fail(Interpreter *it, unsigned line, const char *fmt, ...) {
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    char *message = jalloc((size_t)(needed > 0 ? needed : 0) + 1);
    if (needed > 0)
        vsnprintf(message, (size_t)needed + 1, fmt, args);
    else
        message[0] = '\0';
    free(it->err->message);
    it->err->message = message;
    it->err->line = line;
    va_end(args);
    return 0;
}

static Value *scope_lookup(Scope *scope, const char *name) {
    for (size_t i = scope->len; i > 0; i--) {
        if (strcmp(scope->items[i - 1].name, name) == 0)
            return scope->items[i - 1].value;
    }
    return NULL;
}

static Value *lookup(Interpreter *it, const char *name) {
    for (size_t i = it->nscopes; i > 0; i--) {
        Value *value = scope_lookup(&it->scopes[i - 1], name);
        if (value) return value;
    }
    return NULL;
}

static void scope_define(Scope *scope, const char *name, Value *value) {
    for (size_t i = 0; i < scope->len; i++) {
        if (strcmp(scope->items[i].name, name) == 0) {
            value_free(scope->items[i].value);
            scope->items[i].value = value;
            return;
        }
    }
    if (scope->len == scope->cap) {
        size_t cap = scope->cap ? scope->cap * 2 : 8;
        scope->items = jrealloc(scope->items, cap * sizeof(Binding));
        scope->cap = cap;
    }
    scope->items[scope->len].name = jstrdup(name);
    scope->items[scope->len].value = value;
    scope->len++;
}

static void define(Interpreter *it, const char *name, Value *value) {
    scope_define(&it->scopes[it->nscopes - 1], name, value);
}

static void assign(Interpreter *it, const char *name, Value *value) {
    for (size_t i = it->nscopes; i > 0; i--) {
        Scope *scope = &it->scopes[i - 1];
        for (size_t j = 0; j < scope->len; j++) {
            if (strcmp(scope->items[j].name, name) == 0) {
                value_free(scope->items[j].value);
                scope->items[j].value = value;
                return;
            }
        }
    }
    define(it, name, value);
}

static Stmt *function_lookup(Interpreter *it, const char *name) {
    for (size_t i = it->nfunctions; i > 0; i--) {
        if (strcmp(it->functions[i - 1].name, name) == 0)
            return it->functions[i - 1].stmt;
    }
    return NULL;
}

static void function_register(Interpreter *it, Stmt *stmt) {
    const char *name = stmt->u.fn.name;
    for (size_t i = 0; i < it->nfunctions; i++) {
        if (strcmp(it->functions[i].name, name) == 0) {
            it->functions[i].stmt = stmt;
            return;
        }
    }
    if (it->nfunctions == it->functions_cap) {
        size_t cap = it->functions_cap ? it->functions_cap * 2 : 8;
        it->functions =
            jrealloc(it->functions, cap * sizeof(FnEntry));
        it->functions_cap = cap;
    }
    it->functions[it->nfunctions].name = jstrdup(name);
    it->functions[it->nfunctions].stmt = stmt;
    it->nfunctions++;
}

static Value *eval(Interpreter *it, Expr *expr, Value *cur);
static Flow exec_block(Interpreter *it, Stmt **items, size_t len);

static int64_t number_to_i64(double number) {
    if (isnan(number)) return 0;
    if (number >= 9223372036854775808.0) return INT64_MAX;
    if (number <= -9223372036854775808.0) return INT64_MIN;
    return (int64_t)number;
}

static int type_error(Interpreter *it, unsigned line, const char *context,
                      const Value *value) {
    return runtime_fail(it, line, "type mismatch: %s, got %s", context,
                        value_type_name(value));
}

static Value *binary_values(Interpreter *it, BinOp op, Value *left,
                            Value *right, unsigned line) {
    if (op == BIN_EQ || op == BIN_NE) {
        int equal = value_equal(left, right);
        return value_bool(op == BIN_EQ ? equal : !equal);
    }
    if (op == BIN_ADD) {
        if (left->type == VAL_NUM && right->type == VAL_NUM)
            return value_num(left->u.number + right->u.number);
        if (left->type == VAL_STR && right->type == VAL_STR) {
            StrBuf joined;
            sb_init(&joined);
            sb_append_n(&joined, left->u.string.data, left->u.string.len);
            sb_append_n(&joined, right->u.string.data, right->u.string.len);
            size_t length = 0;
            char *data = sb_detach(&joined, &length);
            return value_take(data, length);
        }
        runtime_fail(it, line, "type mismatch: cannot add %s and %s",
                     value_type_name(left), value_type_name(right));
        return NULL;
    }
    if (op == BIN_SUB || op == BIN_MUL || op == BIN_DIV || op == BIN_MOD) {
        if (left->type != VAL_NUM || right->type != VAL_NUM) {
            runtime_fail(it, line,
                         "type mismatch: arithmetic expects numbers, got %s and %s",
                         value_type_name(left), value_type_name(right));
            return NULL;
        }
        double x = left->u.number;
        double y = right->u.number;
        if (op == BIN_SUB) return value_num(x - y);
        if (op == BIN_MUL) return value_num(x * y);
        if (op == BIN_DIV) {
            if (y == 0.0) {
                runtime_fail(it, line, "division by zero");
                return NULL;
            }
            return value_num(x / y);
        }
        if (y == 0.0) {
            runtime_fail(it, line, "division by zero (modulo)");
            return NULL;
        }
        return value_num(fmod(x, y));
    }
    if (op == BIN_LT || op == BIN_LE || op == BIN_GT || op == BIN_GE) {
        if (left->type == VAL_NUM && right->type == VAL_NUM) {
            double x = left->u.number, y = right->u.number;
            int result = op == BIN_LT ? x < y
                       : op == BIN_LE ? x <= y
                       : op == BIN_GT ? x > y
                                      : x >= y;
            return value_bool(result);
        }
        if (left->type == VAL_STR && right->type == VAL_STR) {
            size_t a_len = left->u.string.len, b_len = right->u.string.len;
            size_t common = a_len < b_len ? a_len : b_len;
            int cmp = memcmp(left->u.string.data, right->u.string.data, common);
            if (cmp == 0) {
                if (a_len < b_len) cmp = -1;
                else if (a_len > b_len) cmp = 1;
            }
            int result = op == BIN_LT ? cmp < 0
                       : op == BIN_LE ? cmp <= 0
                       : op == BIN_GT ? cmp > 0
                                      : cmp >= 0;
            return value_bool(result);
        }
        runtime_fail(it, line, "type mismatch: cannot compare %s and %s",
                     value_type_name(left), value_type_name(right));
        return NULL;
    }
    runtime_fail(it, line, "internal operator error");
    return NULL;
}

static unsigned number_array(Interpreter *it, const char *name, Value *value,
                             unsigned line) {
    if (value->type != VAL_ARR) {
        runtime_fail(it, line, "type mismatch: %s expects an array, got %s", name,
                     value_type_name(value));
        return 0;
    }
    for (size_t i = 0; i < value->u.array.len; i++) {
        if (value->u.array.items[i]->type != VAL_NUM) {
            runtime_fail(
                it, line,
                "type mismatch: %s expects an array of numbers, found %s", name,
                value_type_name(value->u.array.items[i]));
            return 0;
        }
    }
    return 1;
}

static int arity(Interpreter *it, const char *name, size_t got, size_t expected,
                 unsigned line) {
    if (got == expected) return 1;
    runtime_fail(it, line, "function `%s` expects %zu argument(s), got %zu",
                 name, expected, got);
    return 0;
}

static int bytes_contains(const char *haystack, size_t hay_len,
                          const char *needle, size_t needle_len) {
    if (needle_len == 0) return 1;
    if (needle_len > hay_len) return 0;
    for (size_t i = 0; i + needle_len <= hay_len; i++) {
        if (memcmp(haystack + i, needle, needle_len) == 0) return 1;
    }
    return 0;
}

static Value *call_builtin(Interpreter *it, const char *name, Value **values,
                           size_t nvalues, unsigned line) {
    if (strcmp(name, "pituus") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        Value *value = values[0];
        if (value->type == VAL_ARR) return value_num((double)value->u.array.len);
        if (value->type == VAL_OBJ) return value_num((double)value->u.object.len);
        if (value->type == VAL_STR)
            return value_num((double)utf8_count(value->u.string.data,
                                                 value->u.string.len));
        type_error(it, line, "pituus expects an array, object or string", value);
        return NULL;
    }
    if (strcmp(name, "teksti") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        if (values[0]->type == VAL_STR)
            return value_strn(values[0]->u.string.data, values[0]->u.string.len);
        StrBuf out;
        sb_init(&out);
        value_write_compact(values[0], &out);
        size_t length = 0;
        char *data = sb_detach(&out, &length);
        return value_take(data, length);
    }
    if (strcmp(name, "tyyppi") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        return value_str(value_type_name(values[0]));
    }
    if (strcmp(name, "avaimet") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        Value *object = values[0];
        if (object->type != VAL_OBJ) {
            type_error(it, line, "avaimet expects an object", object);
            return NULL;
        }
        Value *array = value_null();
        array->type = VAL_ARR;
        for (size_t i = 0; i < object->u.object.len; i++) {
            ObjEntry *entry = &object->u.object.entries[i];
            value_array_push(array,
                             value_strn(entry->key, entry->key_len));
        }
        return array;
    }
    if (strcmp(name, "arvot") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        Value *object = values[0];
        if (object->type != VAL_OBJ) {
            type_error(it, line, "arvot expects an object", object);
            return NULL;
        }
        Value *array = value_null();
        array->type = VAL_ARR;
        for (size_t i = 0; i < object->u.object.len; i++) {
            value_array_push(array,
                             value_copy(object->u.object.entries[i].value));
        }
        return array;
    }
    if (strcmp(name, "sisältää") == 0) {
        if (!arity(it, name, nvalues, 2, line)) return NULL;
        Value *subject = values[0];
        Value *needle = values[1];
        if (subject->type == VAL_ARR) {
            for (size_t i = 0; i < subject->u.array.len; i++) {
                if (value_equal(subject->u.array.items[i], needle))
                    return value_bool(1);
            }
            return value_bool(0);
        }
        if (subject->type == VAL_STR && needle->type == VAL_STR) {
            return value_bool(bytes_contains(
                subject->u.string.data, subject->u.string.len,
                needle->u.string.data, needle->u.string.len));
        }
        if (subject->type == VAL_OBJ && needle->type == VAL_STR) {
            return value_bool(value_object_get_n(subject, needle->u.string.data,
                                                 needle->u.string.len) != NULL);
        }
        if (subject->type == VAL_STR) {
            runtime_fail(
                it, line,
                "type mismatch: sisältää on a string expects a string, got %s",
                value_type_name(needle));
            return NULL;
        }
        runtime_fail(it, line,
                     "type mismatch: sisältää is not defined for %s",
                     value_type_name(subject));
        return NULL;
    }
    if (strcmp(name, "lue_tiedosto") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        if (values[0]->type != VAL_STR) {
            type_error(it, line, "lue_tiedosto expects a path string", values[0]);
            return NULL;
        }
        char *path = jstrndup(values[0]->u.string.data, values[0]->u.string.len);
        size_t length = 0;
        char *error = NULL;
        char *data = jread_file_text(path, &length, &error);
        if (!data) {
            runtime_fail(it, line, "cannot read file `%s`: %s", path,
                         error ? error : "unknown error");
            free(error);
            free(path);
            return NULL;
        }
        free(error);
        free(path);
        return value_take(data, length);
    }
    if (strcmp(name, "jäsennä") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        if (values[0]->type != VAL_STR) {
            type_error(it, line, "jäsennä expects a string", values[0]);
            return NULL;
        }
        char *error = NULL;
        Value *parsed = value_parse_json(values[0]->u.string.data,
                                         values[0]->u.string.len, &error);
        if (!parsed) {
            runtime_fail(it, line, "invalid JSON: %s",
                         error ? error : "invalid JSON");
            free(error);
            return NULL;
        }
        free(error);
        return parsed;
    }
    if (strcmp(name, "summa") == 0 || strcmp(name, "keskiarvo") == 0 ||
        strcmp(name, "pienin") == 0 || strcmp(name, "suurin") == 0) {
        if (!arity(it, name, nvalues, 1, line)) return NULL;
        if (!number_array(it, name, values[0], line)) return NULL;
        Value *array = values[0];
        if (strcmp(name, "summa") == 0) {
            double sum = 0.0;
            for (size_t i = 0; i < array->u.array.len; i++)
                sum += array->u.array.items[i]->u.number;
            return value_num(sum);
        }
        if (array->u.array.len == 0) {
            runtime_fail(it, line, "%s of an empty array", name);
            return NULL;
        }
        if (strcmp(name, "keskiarvo") == 0) {
            double sum = 0.0;
            for (size_t i = 0; i < array->u.array.len; i++)
                sum += array->u.array.items[i]->u.number;
            return value_num(sum / (double)array->u.array.len);
        }
        int want_small = strcmp(name, "pienin") == 0;
        double best = array->u.array.items[0]->u.number;
        for (size_t i = 1; i < array->u.array.len; i++) {
            double item = array->u.array.items[i]->u.number;
            if (want_small ? item < best : item > best) best = item;
        }
        return value_num(best);
    }
    runtime_fail(it, line, "unknown function `%s`", name);
    return NULL;
}

static Value *eval(Interpreter *it, Expr *expr, Value *cur) {
    switch (expr->kind) {
        case EX_NULL:
            return value_null();
        case EX_BOOL:
            return value_bool(expr->u.boolean);
        case EX_NUM:
            return value_num(expr->u.number);
        case EX_STR:
            return value_strn(expr->u.string.data, expr->u.string.len);
        case EX_ARRAY: {
            Value *array = value_null();
            array->type = VAL_ARR;
            for (size_t i = 0; i < expr->u.list.len; i++) {
                Value *item = eval(it, expr->u.list.items[i], cur);
                if (!item) {
                    value_free(array);
                    return NULL;
                }
                value_array_push(array, item);
            }
            return array;
        }
        case EX_OBJECT: {
            Value *object = value_null();
            object->type = VAL_OBJ;
            for (size_t i = 0; i < expr->u.object.len; i++) {
                Field *field = &expr->u.object.fields[i];
                Value *item = eval(it, field->value, cur);
                if (!item) {
                    value_free(object);
                    return NULL;
                }
                value_object_set_n(object, field->key, field->key_len, item);
            }
            return object;
        }
        case EX_IDENT: {
            const char *name = expr->u.ident.name;
            if (strcmp(name, "se") == 0) {
                if (cur) return value_copy(cur);
                runtime_fail(
                    it, expr->line,
                    "`se` is only available inside missä/valitse/kartta");
                return NULL;
            }
            if (cur && cur->type == VAL_OBJ) {
                Value *field = value_object_get_n(cur, name, expr->u.ident.len);
                if (field) return value_copy(field);
            }
            Value *value = lookup(it, name);
            if (value) return value_copy(value);
            runtime_fail(it, expr->line, "unknown name `%s`", name);
            return NULL;
        }
        case EX_FIELD: {
            Value *target = eval(it, expr->u.field.base, cur);
            if (!target) return NULL;
            const char *key = expr->u.field.key;
            size_t key_len = expr->u.field.key_len;
            if (target->type == VAL_OBJ) {
                Value *value = value_object_get_n(target, key, key_len);
                if (value) {
                    Value *copy = value_copy(value);
                    value_free(target);
                    return copy;
                }
                runtime_fail(it, expr->line, "path not found: `%s`", key);
                value_free(target);
                return NULL;
            }
            if (target->type == VAL_ARR) {
                Value *out = value_null();
                out->type = VAL_ARR;
                for (size_t i = 0; i < target->u.array.len; i++) {
                    Value *item = target->u.array.items[i];
                    if (item->type != VAL_OBJ) {
                        runtime_fail(
                            it, expr->line,
                            "type mismatch: cannot read field `%s` from %s (element %zu)",
                            key, value_type_name(item), i);
                        value_free(out);
                        value_free(target);
                        return NULL;
                    }
                    Value *value = value_object_get_n(item, key, key_len);
                    if (!value) {
                        runtime_fail(it, expr->line,
                                     "path not found: `%s` (element %zu)", key,
                                     i);
                        value_free(out);
                        value_free(target);
                        return NULL;
                    }
                    value_array_push(out, value_copy(value));
                }
                value_free(target);
                return out;
            }
            runtime_fail(it, expr->line,
                         "type mismatch: cannot read field `%s` from %s", key,
                         value_type_name(target));
            value_free(target);
            return NULL;
        }
        case EX_INDEX: {
            Value *target = eval(it, expr->u.index.base, cur);
            if (!target) return NULL;
            Value *index = eval(it, expr->u.index.index, cur);
            if (!index) {
                value_free(target);
                return NULL;
            }
            if (target->type == VAL_ARR) {
                if (index->type != VAL_NUM) {
                    runtime_fail(
                        it, expr->line,
                        "type mismatch: array index must be a number, got %s",
                        value_type_name(index));
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                double n = index->u.number;
                if (!isfinite(n) || trunc(n) != n) {
                    runtime_fail(
                        it, expr->line,
                        "type mismatch: array index must be an integer");
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                int64_t idx = number_to_i64(n);
                if (idx < 0 || (uint64_t)idx >= target->u.array.len) {
                    runtime_fail(it, expr->line,
                                 "index %lld out of range for array of length %zu",
                                 (long long)idx, target->u.array.len);
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                Value *result =
                    value_copy(target->u.array.items[(size_t)idx]);
                value_free(index);
                value_free(target);
                return result;
            }
            if (target->type == VAL_OBJ) {
                if (index->type != VAL_STR) {
                    runtime_fail(it, expr->line,
                                 "type mismatch: object key must be a string, got %s",
                                 value_type_name(index));
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                Value *result =
                    value_object_get_n(target, index->u.string.data,
                                       index->u.string.len);
                if (!result) {
                    runtime_fail(it, expr->line, "path not found: `%s`",
                                 index->u.string.data);
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                Value *copy = value_copy(result);
                value_free(index);
                value_free(target);
                return copy;
            }
            if (target->type == VAL_STR) {
                if (index->type != VAL_NUM) {
                    runtime_fail(
                        it, expr->line,
                        "type mismatch: string index must be a number, got %s",
                        value_type_name(index));
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                double n = index->u.number;
                if (!isfinite(n) || trunc(n) != n) {
                    runtime_fail(
                        it, expr->line,
                        "type mismatch: string index must be an integer");
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                int64_t idx = number_to_i64(n);
                size_t count = utf8_count(target->u.string.data,
                                          target->u.string.len);
                if (idx < 0 || (uint64_t)idx >= count) {
                    runtime_fail(
                        it, expr->line,
                        "index %lld out of range for string of length %zu",
                        (long long)idx, count);
                    value_free(index);
                    value_free(target);
                    return NULL;
                }
                size_t at = 0;
                for (int64_t i = 0; i < idx; i++) {
                    unsigned cp;
                    at += utf8_decode(target->u.string.data,
                                      target->u.string.len, at, &cp);
                }
                unsigned cp;
                size_t used = utf8_decode(target->u.string.data,
                                          target->u.string.len, at, &cp);
                Value *result =
                    value_strn(target->u.string.data + at, used);
                value_free(index);
                value_free(target);
                return result;
            }
            runtime_fail(it, expr->line, "type mismatch: cannot index %s",
                         value_type_name(target));
            value_free(index);
            value_free(target);
            return NULL;
        }
        case EX_SPREAD: {
            Value *target = eval(it, expr->u.spread.base, cur);
            if (!target) return NULL;
            if (target->type == VAL_ARR) {
                Value *out = value_null();
                out->type = VAL_ARR;
                for (size_t i = 0; i < target->u.array.len; i++) {
                    Value *item = target->u.array.items[i];
                    if (item->type == VAL_ARR) {
                        for (size_t j = 0; j < item->u.array.len; j++)
                            value_array_push(out,
                                             value_copy(item->u.array.items[j]));
                    } else {
                        value_array_push(out, value_copy(item));
                    }
                }
                value_free(target);
                return out;
            }
            if (target->type == VAL_OBJ) {
                Value *out = value_null();
                out->type = VAL_ARR;
                for (size_t i = 0; i < target->u.object.len; i++)
                    value_array_push(
                        out, value_copy(target->u.object.entries[i].value));
                value_free(target);
                return out;
            }
            runtime_fail(it, expr->line, "type mismatch: cannot spread %s",
                         value_type_name(target));
            value_free(target);
            return NULL;
        }
        case EX_WHERE: {
            Value *target = eval(it, expr->u.where.base, cur);
            if (!target) return NULL;
            if (target->type != VAL_ARR) {
                runtime_fail(it, expr->line, "missä requires an array, got %s",
                             value_type_name(target));
                value_free(target);
                return NULL;
            }
            Value *kept = value_null();
            kept->type = VAL_ARR;
            for (size_t i = 0; i < target->u.array.len; i++) {
                Value *item = target->u.array.items[i];
                Value *cond =
                    eval(it, expr->u.where.cond, item);
                if (!cond) {
                    value_free(kept);
                    value_free(target);
                    return NULL;
                }
                if (cond->type != VAL_BOOL) {
                    runtime_fail(
                        it, expr->u.where.cond->line,
                        "missä condition must be a boolean, got %s",
                        value_type_name(cond));
                    value_free(cond);
                    value_free(kept);
                    value_free(target);
                    return NULL;
                }
                if (cond->u.boolean)
                    value_array_push(kept, value_copy(item));
                value_free(cond);
            }
            value_free(target);
            return kept;
        }
        case EX_SELECT: {
            Value *target = eval(it, expr->u.select.base, cur);
            if (!target) return NULL;
            if (target->type != VAL_ARR) {
                runtime_fail(it, expr->line,
                             "valitse requires an array, got %s",
                             value_type_name(target));
                value_free(target);
                return NULL;
            }
            Value *out = value_null();
            out->type = VAL_ARR;
            for (size_t i = 0; i < target->u.array.len; i++) {
                Value *item = target->u.array.items[i];
                Value *object = value_null();
                object->type = VAL_OBJ;
                for (size_t j = 0; j < expr->u.select.len; j++) {
                    Field *field = &expr->u.select.fields[j];
                    Value *value = eval(it, field->value, item);
                    if (!value) {
                        value_free(object);
                        value_free(out);
                        value_free(target);
                        return NULL;
                    }
                    value_object_set_n(object, field->key, field->key_len,
                                       value);
                }
                value_array_push(out, object);
            }
            value_free(target);
            return out;
        }
        case EX_MAP: {
            Value *target = eval(it, expr->u.map.base, cur);
            if (!target) return NULL;
            if (target->type != VAL_ARR) {
                runtime_fail(it, expr->line, "kartta requires an array, got %s",
                             value_type_name(target));
                value_free(target);
                return NULL;
            }
            Value *out = value_null();
            out->type = VAL_ARR;
            for (size_t i = 0; i < target->u.array.len; i++) {
                Value *item = eval(it, expr->u.map.body,
                                   target->u.array.items[i]);
                if (!item) {
                    value_free(out);
                    value_free(target);
                    return NULL;
                }
                value_array_push(out, item);
            }
            value_free(target);
            return out;
        }
        case EX_UNARY: {
            Value *value = eval(it, expr->u.unary.inner, cur);
            if (!value) return NULL;
            if (expr->u.unary.op == UN_NOT) {
                if (value->type != VAL_BOOL) {
                    type_error(it, expr->line, "`!` expects a boolean", value);
                    value_free(value);
                    return NULL;
                }
                Value *result = value_bool(!value->u.boolean);
                value_free(value);
                return result;
            }
            if (value->type != VAL_NUM) {
                type_error(it, expr->line, "unary `-` expects a number", value);
                value_free(value);
                return NULL;
            }
            Value *result = value_num(-value->u.number);
            value_free(value);
            return result;
        }
        case EX_BINARY: {
            BinOp op = expr->u.binary.op;
            if (op == BIN_AND || op == BIN_OR) {
                Value *left = eval(it, expr->u.binary.left, cur);
                if (!left) return NULL;
                if (left->type != VAL_BOOL) {
                    type_error(it, expr->line,
                               op == BIN_AND
                                   ? "`&&` expects a boolean on the left"
                                   : "`||` expects a boolean on the left",
                               left);
                    value_free(left);
                    return NULL;
                }
                if (op == BIN_AND && !left->u.boolean) {
                    value_free(left);
                    return value_bool(0);
                }
                if (op == BIN_OR && left->u.boolean) {
                    value_free(left);
                    return value_bool(1);
                }
                value_free(left);
                Value *right = eval(it, expr->u.binary.right, cur);
                if (!right) return NULL;
                if (right->type != VAL_BOOL) {
                    type_error(it, expr->line,
                               op == BIN_AND
                                   ? "`&&` expects a boolean on the right"
                                   : "`||` expects a boolean on the right",
                               right);
                    value_free(right);
                    return NULL;
                }
                Value *result = value_bool(right->u.boolean);
                value_free(right);
                return result;
            }
            Value *left = eval(it, expr->u.binary.left, cur);
            if (!left) return NULL;
            Value *right = eval(it, expr->u.binary.right, cur);
            if (!right) {
                value_free(left);
                return NULL;
            }
            Value *result =
                binary_values(it, op, left, right, expr->line);
            value_free(left);
            value_free(right);
            return result;
        }
        case EX_IF: {
            Value *cond = eval(it, expr->u.if_expr.cond, cur);
            if (!cond) return NULL;
            if (cond->type != VAL_BOOL) {
                runtime_fail(it, expr->u.if_expr.cond->line,
                             "jos condition must be a boolean, got %s",
                             value_type_name(cond));
                value_free(cond);
                return NULL;
            }
            int chosen = cond->u.boolean;
            value_free(cond);
            return eval(it, chosen ? expr->u.if_expr.then_expr
                                   : expr->u.if_expr.else_expr,
                        cur);
        }
        case EX_CALL: {
            size_t nargs = expr->u.call.nargs;
            Value **values =
                nargs ? jalloc(nargs * sizeof(Value *)) : NULL;
            size_t evaluated = 0;
            for (; evaluated < nargs; evaluated++) {
                values[evaluated] =
                    eval(it, expr->u.call.args[evaluated], cur);
                if (!values[evaluated]) break;
            }
            if (evaluated != nargs) {
                for (size_t i = 0; i < evaluated; i++) value_free(values[i]);
                free(values);
                return NULL;
            }
            Stmt *function = function_lookup(it, expr->u.call.name);
            if (function) {
                size_t expected = function->u.fn.nparams;
                if (nargs != expected) {
                    runtime_fail(
                        it, expr->line,
                        "funktio `%s` expects %zu argument(s), got %zu",
                        expr->u.call.name, expected, nargs);
                    for (size_t i = 0; i < nargs; i++) value_free(values[i]);
                    free(values);
                    return NULL;
                }
                if (it->fn_depth >= MAX_CALL_DEPTH) {
                    runtime_fail(
                        it, expr->line,
                        "recursion depth exceeded %d while calling `%s`",
                        MAX_CALL_DEPTH, expr->u.call.name);
                    for (size_t i = 0; i < nargs; i++) value_free(values[i]);
                    free(values);
                    return NULL;
                }
                Scope frame;
                memset(&frame, 0, sizeof frame);
                for (size_t i = 0; i < nargs; i++) {
                    scope_define(&frame, function->u.fn.params[i], values[i]);
                }
                free(values);
                if (it->nscopes == it->scopes_cap) {
                    size_t cap = it->scopes_cap ? it->scopes_cap * 2 : 8;
                    it->scopes = jrealloc(it->scopes, cap * sizeof(Scope));
                    it->scopes_cap = cap;
                }
                it->scopes[it->nscopes++] = frame;
                it->fn_depth++;
                Flow outcome =
                    exec_block(it, function->u.fn.body, function->u.fn.len);
                it->fn_depth--;
                it->nscopes--;
                scope_free(&it->scopes[it->nscopes]);
                if (outcome.kind == FLOW_ERROR) return NULL;
                if (outcome.kind == FLOW_RETURN) return outcome.value;
                return value_null();
            }
            Value *result = call_builtin(it, expr->u.call.name, values, nargs,
                                         expr->line);
            for (size_t i = 0; i < nargs; i++) value_free(values[i]);
            free(values);
            return result;
        }
    }
    runtime_fail(it, expr->line, "internal expression error");
    return NULL;
}

static Flow exec_block(Interpreter *it, Stmt **items, size_t len) {
    for (size_t i = 0; i < len; i++) {
        Stmt *stmt = items[i];
        switch (stmt->kind) {
            case ST_LET: {
                Value *value = eval(it, stmt->u.binding.value, NULL);
                if (!value) return flow_error();
                define(it, stmt->u.binding.name, value);
                break;
            }
            case ST_SET: {
                Value *value = eval(it, stmt->u.binding.value, NULL);
                if (!value) return flow_error();
                assign(it, stmt->u.binding.name, value);
                break;
            }
            case ST_SHOW:
            case ST_PRINT: {
                Value *value = eval(it, stmt->u.output.value, NULL);
                if (!value) return flow_error();
                if (stmt->kind == ST_SHOW) {
                    value_write_pretty(value, 0, &it->out);
                } else if (value->type == VAL_STR) {
                    sb_append_n(&it->out, value->u.string.data,
                                value->u.string.len);
                } else {
                    value_write_compact(value, &it->out);
                }
                sb_append_char(&it->out, '\n');
                value_free(it->last);
                it->last = value;
                break;
            }
            case ST_IF: {
                Value *cond = eval(it, stmt->u.ifs.cond, NULL);
                if (!cond) return flow_error();
                if (cond->type != VAL_BOOL) {
                    runtime_fail(it, stmt->u.ifs.cond->line,
                                 "jos condition must be a boolean, got %s",
                                 value_type_name(cond));
                    value_free(cond);
                    return flow_error();
                }
                int chosen = cond->u.boolean;
                value_free(cond);
                Flow flow = chosen
                    ? exec_block(it, stmt->u.ifs.then_items,
                                 stmt->u.ifs.then_len)
                    : exec_block(it, stmt->u.ifs.else_items,
                                 stmt->u.ifs.else_len);
                if (flow.kind != FLOW_NORMAL) return flow;
                break;
            }
            case ST_WHILE: {
                size_t iterations = 0;
                for (;;) {
                    Value *cond = eval(it, stmt->u.while_loop.cond, NULL);
                    if (!cond) return flow_error();
                    if (cond->type != VAL_BOOL) {
                        runtime_fail(
                            it, stmt->u.while_loop.cond->line,
                            "kun condition must be a boolean, got %s",
                            value_type_name(cond));
                        value_free(cond);
                        return flow_error();
                    }
                    int keep = cond->u.boolean;
                    value_free(cond);
                    if (!keep) break;
                    iterations++;
                    if (iterations > MAX_LOOP_ITERATIONS) {
                        runtime_fail(
                            it, stmt->u.while_loop.cond->line,
                            "kun loop exceeded %d iterations (possible infinite loop)",
                            MAX_LOOP_ITERATIONS);
                        return flow_error();
                    }
                    Flow flow = exec_block(it, stmt->u.while_loop.body,
                                           stmt->u.while_loop.len);
                    if (flow.kind != FLOW_NORMAL) return flow;
                }
                break;
            }
            case ST_FN:
                function_register(it, stmt);
                break;
            case ST_RETURN: {
                if (it->fn_depth == 0) {
                    runtime_fail(it, stmt->line, "`palauta` outside funktio");
                    return flow_error();
                }
                if (stmt->u.ret.value) {
                    Value *value = eval(it, stmt->u.ret.value, NULL);
                    if (!value) return flow_error();
                    return flow_return(value);
                }
                return flow_return(value_null());
            }
            case ST_EVALUATE: {
                Value *value = eval(it, stmt->u.output.value, NULL);
                if (!value) return flow_error();
                value_free(value);
                break;
            }
        }
    }
    return flow_normal();
}

void run_report_free(RunReport *report) {
    if (!report) return;
    free(report->output);
    value_free(report->last);
    memset(report, 0, sizeof *report);
}

int juniper_run_source(const char *source, size_t len, RunReport *report,
                       JunErr *err) {
    memset(report, 0, sizeof *report);
    Program *program = frontend_parse(source, len, err);
    if (!program) return 0;
    Interpreter it;
    interpreter_init(&it, err);
    Flow outcome = exec_block(&it, program->items, program->len);
    if (outcome.kind == FLOW_ERROR) {
        interpreter_free(&it);
        program_free(program);
        return 0;
    }
    if (outcome.kind == FLOW_RETURN) {
        /* A grammar-valid "palauta" is rejected at runtime when fn_depth == 0,
         * so this can only be reached defensively. */
        value_free(outcome.value);
        runtime_fail(&it, 1, "`palauta` outside funktio");
        interpreter_free(&it);
        program_free(program);
        return 0;
    }
    report->output = sb_detach(&it.out, &report->output_len);
    report->last = it.last;
    it.last = NULL;
    report->statements = program->len;
    interpreter_free(&it);
    program_free(program);
    return 1;
}

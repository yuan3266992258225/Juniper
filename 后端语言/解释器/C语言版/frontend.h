#ifndef JUNIPER_FRONTEND_H
#define JUNIPER_FRONTEND_H

#include "common.h"

typedef struct Expr Expr;
typedef struct Stmt Stmt;

typedef struct {
    char *key;
    size_t key_len;
    Expr *value;
} Field;

typedef enum {
    EX_NULL,
    EX_BOOL,
    EX_NUM,
    EX_STR,
    EX_ARRAY,
    EX_OBJECT,
    EX_IDENT,
    EX_FIELD,
    EX_INDEX,
    EX_SPREAD,
    EX_WHERE,
    EX_SELECT,
    EX_MAP,
    EX_UNARY,
    EX_BINARY,
    EX_IF,
    EX_CALL
} ExprKind;

typedef enum { UN_NOT, UN_NEG } UnOp;
typedef enum {
    BIN_ADD, BIN_SUB, BIN_MUL, BIN_DIV, BIN_MOD,
    BIN_EQ, BIN_NE, BIN_LT, BIN_LE, BIN_GT, BIN_GE,
    BIN_AND, BIN_OR
} BinOp;

struct Expr {
    ExprKind kind;
    unsigned line;
    union {
        int boolean;
        double number;
        struct {
            char *data;
            size_t len;
        } string;
        struct {
            Expr **items;
            size_t len;
        } list;
        struct {
            Field *fields;
            size_t len;
        } object;
        struct {
            char *name;
            size_t len;
        } ident;
        struct {
            Expr *base;
            char *key;
            size_t key_len;
        } field;
        struct {
            Expr *base;
            Expr *index;
        } index;
        struct {
            Expr *base;
        } spread;
        struct {
            Expr *base;
            Expr *cond;
        } where;
        struct {
            Expr *base;
            Field *fields;
            size_t len;
        } select;
        struct {
            Expr *base;
            Expr *body;
        } map;
        struct {
            UnOp op;
            Expr *inner;
        } unary;
        struct {
            BinOp op;
            Expr *left;
            Expr *right;
        } binary;
        struct {
            Expr *cond;
            Expr *then_expr;
            Expr *else_expr;
        } if_expr;
        struct {
            char *name;
            Expr **args;
            size_t nargs;
        } call;
    } u;
};

typedef enum {
    ST_LET,
    ST_SET,
    ST_SHOW,
    ST_PRINT,
    ST_IF,
    ST_WHILE,
    ST_FN,
    ST_RETURN,
    ST_EVALUATE
} StmtKind;

struct Stmt {
    StmtKind kind;
    unsigned line;
    union {
        struct {
            char *name;
            Expr *value;
        } binding;
        struct {
            Expr *value;
        } output;
        struct {
            Expr *cond;
            Stmt **then_items;
            size_t then_len;
            Stmt **else_items;
            size_t else_len;
        } ifs;
        struct {
            Expr *cond;
            Stmt **body;
            size_t len;
        } while_loop;
        struct {
            char *name;
            char **params;
            size_t nparams;
            Stmt **body;
            size_t len;
        } fn;
        struct {
            Expr *value;
        } ret;
    } u;
};

typedef struct {
    Stmt **items;
    size_t len;
} Program;

/* Returns NULL and fills err on failure. */
Program *frontend_parse(const char *source, size_t len, JunErr *err);
void program_free(Program *program);

#endif

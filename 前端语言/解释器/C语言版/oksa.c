#include "oksa.h"
#include "embedded.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    OK_IDENT, OK_TEXT, OK_NUM, OK_PCT, OK_COLOR, OK_AT, OK_EQ,
    OK_PLUS, OK_MINUS, OK_STAR, OK_SLASH, OK_LPAREN, OK_RPAREN,
    OK_LBRACKET, OK_RBRACKET, OK_LBRACE, OK_RBRACE, OK_TIMES, OK_EOF
} OksaTokKind;

typedef struct {
    OksaTokKind kind;
    unsigned line;
    char *text;
    double number;
} OToken;

typedef struct {
    OToken *items;
    size_t len;
    size_t cap;
} OTokens;

static void otokens_push(OTokens *tokens, OToken token) {
    if (tokens->len == tokens->cap) {
        size_t cap = tokens->cap ? tokens->cap * 2 : 32;
        tokens->items = jrealloc(tokens->items, cap * sizeof(OToken));
        tokens->cap = cap;
    }
    tokens->items[tokens->len++] = token;
}

static void otokens_free(OTokens *tokens) {
    for (size_t i = 0; i < tokens->len; i++) free(tokens->items[i].text);
    free(tokens->items);
    tokens->items = NULL;
    tokens->len = tokens->cap = 0;
}

static const char *oks_tok_desc(const OToken *token) {
    switch (token->kind) {
        case OK_IDENT: return NULL; /* caller formats identifier `name` */
        case OK_TEXT: return "string";
        case OK_NUM: return "number";
        case OK_PCT: return "percentage";
        case OK_COLOR: return "colour";
        case OK_AT: return "`@`";
        case OK_EQ: return "`=`";
        case OK_PLUS: return "`+`";
        case OK_MINUS: return "`-`";
        case OK_STAR: return "`*`";
        case OK_SLASH: return "`/`";
        case OK_LPAREN: return "`(`";
        case OK_RPAREN: return "`)`";
        case OK_LBRACKET: return "`[`";
        case OK_RBRACKET: return "`]`";
        case OK_LBRACE: return "`{`";
        case OK_RBRACE: return "`}`";
        case OK_TIMES: return "`×`";
        case OK_EOF: return "end of source";
    }
    return "?";
}

static char *oks_describe(const OToken *token) {
    if (token->kind == OK_IDENT) {
        StrBuf out;
        sb_init(&out);
        sb_appendf(&out, "identifier `%s`", token->text);
        return sb_detach(&out, NULL);
    }
    return jstrdup(oks_tok_desc(token));
}

static size_t oks_decode_at(const char *source, size_t len, size_t at,
                            unsigned *cp) {
    return utf8_decode(source, len, at, cp);
}

static size_t oks_peek_offset(const char *source, size_t len, size_t at,
                              size_t offset, unsigned *cp) {
    for (size_t i = 0; i <= offset; i++) {
        if (at >= len) {
            *cp = 0;
            return 0;
        }
        size_t used = oks_decode_at(source, len, at, cp);
        if (i == offset) return used;
        at += used;
    }
    return 0;
}

static int oks_is_space(unsigned cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' ||
           cp == '\v' || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0xFEFF;
}

static int oks_is_hex(unsigned cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'f') ||
           (cp >= 'A' && cp <= 'F');
}

/* Oksa identifiers are Unicode letters, decimal digits and `_`; combining
 * marks are not continuation characters in this lexer. */
static int oks_ident_continue(unsigned cp) {
    return cp == '_' || (cp >= '0' && cp <= '9') || utf8_ident_start(cp);
}

typedef struct {
    const char *source;
    size_t len;
    size_t at;
    unsigned line;
    JunErr *err;
} OksaLexer;

static unsigned oks_bump(OksaLexer *lexer) {
    if (lexer->at >= lexer->len) return 0;
    unsigned cp;
    size_t used = oks_decode_at(lexer->source, lexer->len, lexer->at, &cp);
    lexer->at += used;
    if (cp == '\n') lexer->line++;
    return cp;
}

static int oks_unexpected(OksaLexer *lexer, unsigned line, unsigned cp) {
    StrBuf glyph;
    sb_init(&glyph);
    utf8_encode(&glyph, cp);
    jerr_set(lexer->err, line, "unexpected character `%s`", glyph.data);
    sb_free(&glyph);
    return 0;
}

static int oks_take_hex4(OksaLexer *lexer, unsigned line, unsigned *value) {
    unsigned result = 0;
    for (int i = 0; i < 4; i++) {
        unsigned cp;
        size_t used = oks_peek_offset(lexer->source, lexer->len, lexer->at, 0,
                                      &cp);
        if (!used || !oks_is_hex(cp)) {
            jerr_set(lexer->err, line,
                     "`\\u` escape needs four hexadecimal digits");
            return 0;
        }
        oks_bump(lexer);
        int digit = cp <= '9' ? (int)(cp - '0')
                  : cp <= 'F' ? (int)(cp - 'A' + 10)
                              : (int)(cp - 'a' + 10);
        result = result * 16 + (unsigned)digit;
    }
    *value = result;
    return 1;
}

static int oks_read_text(OksaLexer *lexer, unsigned line, char **out) {
    lexer->at++; /* opening quote */
    StrBuf text;
    sb_init(&text);
    for (;;) {
        unsigned cp;
        size_t used = oks_peek_offset(lexer->source, lexer->len, lexer->at, 0,
                                      &cp);
        if (!used) {
            jerr_set(lexer->err, line, "unterminated string literal");
            sb_free(&text);
            return 0;
        }
        oks_bump(lexer);
        if (cp == '"') {
            size_t length = 0;
            *out = sb_detach(&text, &length);
            (void)length;
            return 1;
        }
        if (cp != '\\') {
            utf8_encode(&text, cp);
            continue;
        }
        if (lexer->at >= lexer->len) {
            jerr_set(lexer->err, line, "unterminated string escape");
            sb_free(&text);
            return 0;
        }
        unsigned escaped = oks_bump(lexer);
        switch (escaped) {
            case '"': sb_append_char(&text, '"'); break;
            case '\\': sb_append_char(&text, '\\'); break;
            case '/': sb_append_char(&text, '/'); break;
            case 'n': sb_append_char(&text, '\n'); break;
            case 't': sb_append_char(&text, '\t'); break;
            case 'r': sb_append_char(&text, '\r'); break;
            case 'b': sb_append_char(&text, '\b'); break;
            case 'f': sb_append_char(&text, '\f'); break;
            case 'u': {
                unsigned first = 0;
                if (!oks_take_hex4(lexer, line, &first)) {
                    sb_free(&text);
                    return 0;
                }
                unsigned scalar = first;
                if (first >= 0xD800 && first <= 0xDBFF) {
                    unsigned next;
                    size_t u1 = oks_peek_offset(lexer->source, lexer->len,
                                                lexer->at, 0, &next);
                    if (!u1 || next != '\\') {
                        jerr_set(
                            lexer->err, line,
                            "high surrogate must be followed by `\\u` and a low surrogate");
                        sb_free(&text);
                        return 0;
                    }
                    oks_bump(lexer);
                    size_t u2 = oks_peek_offset(lexer->source, lexer->len,
                                                lexer->at, 0, &next);
                    if (!u2 || next != 'u') {
                        jerr_set(
                            lexer->err, line,
                            "high surrogate must be followed by `\\u` and a low surrogate");
                        sb_free(&text);
                        return 0;
                    }
                    oks_bump(lexer);
                    unsigned second = 0;
                    if (!oks_take_hex4(lexer, line, &second)) {
                        sb_free(&text);
                        return 0;
                    }
                    if (!(second >= 0xDC00 && second <= 0xDFFF)) {
                        jerr_set(lexer->err, line,
                                 "invalid low surrogate in string");
                        sb_free(&text);
                        return 0;
                    }
                    scalar = 0x10000 + ((first - 0xD800) << 10) +
                             (second - 0xDC00);
                } else if (scalar >= 0xD800 && scalar <= 0xDFFF) {
                    jerr_set(lexer->err, line,
                             "invalid Unicode scalar in string");
                    sb_free(&text);
                    return 0;
                }
                if (scalar > 0x10FFFF) {
                    jerr_set(lexer->err, line,
                             "invalid Unicode scalar in string");
                    sb_free(&text);
                    return 0;
                }
                utf8_encode(&text, scalar);
                break;
            }
            default: {
                StrBuf glyph;
                sb_init(&glyph);
                utf8_encode(&glyph, escaped);
                jerr_set(lexer->err, line, "unknown string escape `\\%s`",
                         glyph.data);
                sb_free(&glyph);
                sb_free(&text);
                return 0;
            }
        }
    }
}

static int oks_read_number(OksaLexer *lexer, unsigned line, OToken *token) {
    StrBuf raw;
    sb_init(&raw);
    for (;;) {
        unsigned cp;
        size_t used = oks_peek_offset(lexer->source, lexer->len, lexer->at, 0,
                                      &cp);
        if (!used || cp < '0' || cp > '9') break;
        sb_append_char(&raw, (char)oks_bump(lexer));
    }
    unsigned dot;
    size_t u1 = oks_peek_offset(lexer->source, lexer->len, lexer->at, 0, &dot);
    unsigned after;
    size_t u2 = oks_peek_offset(lexer->source, lexer->len, lexer->at, 1,
                                &after);
    if (u1 && dot == '.' && u2 && after >= '0' && after <= '9') {
        oks_bump(lexer);
        sb_append_char(&raw, '.');
        for (;;) {
            unsigned cp;
            size_t used = oks_peek_offset(lexer->source, lexer->len,
                                          lexer->at, 0, &cp);
            if (!used || cp < '0' || cp > '9') break;
            sb_append_char(&raw, (char)oks_bump(lexer));
        }
    }
    char *end = NULL;
    double number = strtod(raw.data, &end);
    if (!end || *end != '\0' || end == raw.data) {
        jerr_set(lexer->err, line, "invalid number `%s`", raw.data);
        sb_free(&raw);
        return 0;
    }
    unsigned pct;
    size_t up = oks_peek_offset(lexer->source, lexer->len, lexer->at, 0, &pct);
    token->number = number;
    token->line = line;
    if (up && pct == '%') {
        oks_bump(lexer);
        token->kind = OK_PCT;
    } else {
        token->kind = OK_NUM;
    }
    sb_free(&raw);
    return 1;
}

static int oks_color_length(const char *source, size_t len, size_t at) {
    int hex = 0;
    while (hex < 6) {
        unsigned cp;
        size_t used = oks_peek_offset(source, len, at, (size_t)(1 + hex), &cp);
        if (!used || !oks_is_hex(cp)) break;
        hex++;
    }
    if (hex != 6) return 0;
    unsigned following;
    size_t used = oks_peek_offset(source, len, at, 7, &following);
    if (used && oks_ident_continue(following)) {
        return 0;
    }
    return 1;
}

static int oks_lex(const char *source, size_t len, OTokens *tokens,
                   JunErr *err) {
    OksaLexer lexer = {source, len, 0, 1, err};
    for (;;) {
        for (;;) {
            unsigned cp;
            size_t used = oks_peek_offset(source, len, lexer.at, 0, &cp);
            if (!used) break;
            if (oks_is_space(cp) || cp == ',' || cp == ';') {
                oks_bump(&lexer);
                continue;
            }
            break;
        }
        unsigned line = lexer.line;
        unsigned cp;
        size_t used = oks_peek_offset(source, len, lexer.at, 0, &cp);
        if (!used) {
            otokens_push(tokens, (OToken){OK_EOF, line, NULL, 0});
            break;
        }
        OToken token = {OK_EOF, line, NULL, 0};
        if (cp == '#') {
            if (oks_color_length(source, len, lexer.at)) {
                oks_bump(&lexer); /* # */
                StrBuf hex;
                sb_init(&hex);
                for (int i = 0; i < 6; i++) {
                    unsigned digit = oks_bump(&lexer);
                    sb_append_char(&hex, (char)digit);
                }
                token.kind = OK_COLOR;
                token.text = sb_detach(&hex, NULL);
                otokens_push(tokens, token);
            } else {
                while (lexer.at < len) {
                    unsigned next;
                    oks_peek_offset(source, len, lexer.at, 0, &next);
                    if (next == '\n') break;
                    oks_bump(&lexer);
                }
            }
            continue;
        }
        if (cp == '"') {
            token.kind = OK_TEXT;
            if (!oks_read_text(&lexer, line, &token.text)) return 0;
        } else if (cp >= '0' && cp <= '9') {
            if (!oks_read_number(&lexer, line, &token)) return 0;
        } else if (cp == '@') {
            oks_bump(&lexer);
            token.kind = OK_AT;
        } else if (cp == '=') {
            oks_bump(&lexer);
            token.kind = OK_EQ;
        } else if (cp == '+') {
            oks_bump(&lexer);
            token.kind = OK_PLUS;
        } else if (cp == '-') {
            oks_bump(&lexer);
            token.kind = OK_MINUS;
        } else if (cp == '*') {
            oks_bump(&lexer);
            token.kind = OK_STAR;
        } else if (cp == '/') {
            oks_bump(&lexer);
            token.kind = OK_SLASH;
        } else if (cp == '(') {
            oks_bump(&lexer);
            token.kind = OK_LPAREN;
        } else if (cp == ')') {
            oks_bump(&lexer);
            token.kind = OK_RPAREN;
        } else if (cp == '[') {
            oks_bump(&lexer);
            token.kind = OK_LBRACKET;
        } else if (cp == ']') {
            oks_bump(&lexer);
            token.kind = OK_RBRACKET;
        } else if (cp == '{') {
            oks_bump(&lexer);
            token.kind = OK_LBRACE;
        } else if (cp == '}') {
            oks_bump(&lexer);
            token.kind = OK_RBRACE;
        } else if (cp == 0xD7) {
            oks_bump(&lexer);
            token.kind = OK_TIMES;
        } else if (utf8_ident_start(cp) || cp == '_') {
            size_t start = lexer.at;
            while (lexer.at < len) {
                unsigned next;
                size_t next_used;
                oks_peek_offset(source, len, lexer.at, 0, &next);
                next_used = utf8_decode(source, len, lexer.at, &next);
                if (!oks_ident_continue(next)) break;
                lexer.at += next_used;
            }
            token.kind = OK_IDENT;
            token.text = jstrndup(source + start, lexer.at - start);
        } else {
            return oks_unexpected(&lexer, line, cp);
        }
        otokens_push(tokens, token);
    }
    return 1;
}

/* ------------------------------------------------------------------ AST */

typedef enum { OE_NUM, OE_PCT, OE_TEXT, OE_COLOR, OE_REF, OE_NAME, OE_NEG, OE_BIN } OExprKind;
typedef enum { OB_ADD, OB_SUB, OB_MUL, OB_DIV } OBinOp;

typedef struct OExpr {
    OExprKind kind;
    unsigned line;
    double number;
    char *text;
    OBinOp op;
    struct OExpr *left;
    struct OExpr *right;
} OExpr;

typedef struct {
    char *name;
    OExpr *value;
    unsigned line;
} OAttr;

typedef struct OLayer {
    char *kind;
    unsigned line;
    OExpr *rect[4];
    OAttr *attrs;
    size_t nattrs;
    struct OLayer **children;
    size_t nchildren;
} OLayer;

typedef enum { OI_BIND, OI_PALETTE, OI_THREAD } OItemKind;

typedef struct {
    OItemKind kind;
    unsigned line;
    char *name;
    OExpr *value;
    OAttr *attrs;
    size_t nattrs;
    OLayer *layer;
} OItem;

typedef struct {
    char *name;
    double width;
    double height;
    OAttr *root_attrs;
    size_t nroot;
    OItem *items;
    size_t nitems;
} OProgram;

static OExpr *oexpr_new(OExprKind kind, unsigned line) {
    OExpr *expr = jalloc(sizeof *expr);
    memset(expr, 0, sizeof *expr);
    expr->kind = kind;
    expr->line = line;
    return expr;
}

static void oexpr_free(OExpr *expr) {
    if (!expr) return;
    free(expr->text);
    oexpr_free(expr->left);
    oexpr_free(expr->right);
    free(expr);
}

static void oattrs_free(OAttr *attrs, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free(attrs[i].name);
        oexpr_free(attrs[i].value);
    }
    free(attrs);
}

static void olayer_free(OLayer *layer) {
    if (!layer) return;
    free(layer->kind);
    for (int i = 0; i < 4; i++) oexpr_free(layer->rect[i]);
    oattrs_free(layer->attrs, layer->nattrs);
    for (size_t i = 0; i < layer->nchildren; i++)
        olayer_free(layer->children[i]);
    free(layer->children);
    free(layer);
}

static void oprogram_free(OProgram *program) {
    if (!program) return;
    free(program->name);
    oattrs_free(program->root_attrs, program->nroot);
    for (size_t i = 0; i < program->nitems; i++) {
        OItem *item = &program->items[i];
        if (item->kind == OI_BIND) {
            free(item->name);
            oexpr_free(item->value);
        } else if (item->kind == OI_PALETTE) {
            oattrs_free(item->attrs, item->nattrs);
        } else {
            olayer_free(item->layer);
        }
    }
    free(program->items);
    free(program);
}

/* --------------------------------------------------------------- parser */

typedef struct {
    OToken *items;
    size_t len;
    size_t at;
    JunErr *err;
} OksaParser;

static OToken *op_peek(OksaParser *parser) {
    return &parser->items[parser->at < parser->len ? parser->at
                                                   : parser->len - 1];
}

static OToken op_advance(OksaParser *parser) {
    OToken token = *op_peek(parser);
    if (parser->at < parser->len) parser->at++;
    return token;
}

static int op_fail_token(OksaParser *parser, const OToken *token,
                         const char *expected) {
    char *found = oks_describe(token);
    jerr_set(parser->err, token->line, "expected %s, found %s", expected,
             found);
    free(found);
    return 0;
}

static int op_expect_simple(OksaParser *parser, OksaTokKind wanted,
                            const char *label) {
    OToken token = op_advance(parser);
    if (token.kind == wanted) return 1;
    return op_fail_token(parser, &token, label);
}

static int op_expect_ident(OksaParser *parser, const char *label, char **name,
                           unsigned *line_out) {
    OToken token = op_advance(parser);
    if (line_out) *line_out = token.line;
    if (token.kind == OK_IDENT) {
        if (name) *name = jstrdup(token.text);
        return 1;
    }
    return op_fail_token(parser, &token, label);
}

static int op_expect_keyword(OksaParser *parser, const char *keyword,
                             unsigned *line_out) {
    unsigned line = op_peek(parser)->line;
    OToken token = op_advance(parser);
    if (token.kind != OK_IDENT) {
        if (line_out) *line_out = line;
        char *found = oks_describe(&token);
        StrBuf label;
        sb_init(&label);
        sb_appendf(&label, "`%s`", keyword);
        jerr_set(parser->err, token.line, "expected %s, found %s", label.data,
                 found);
        sb_free(&label);
        free(found);
        return 0;
    }
    if (strcmp(token.text, keyword) != 0) {
        jerr_set(parser->err, line,
                 "expected `%s`, found identifier `%s`", keyword, token.text);
        return 0;
    }
    if (line_out) *line_out = line;
    return 1;
}

static int op_expect_text(OksaParser *parser, const char *label, char **out) {
    OToken token = op_advance(parser);
    if (token.kind != OK_TEXT) return op_fail_token(parser, &token, label);
    *out = jstrdup(token.text);
    return 1;
}

static int op_expect_number(OksaParser *parser, const char *label,
                            double *out) {
    OToken token = op_advance(parser);
    if (token.kind != OK_NUM) return op_fail_token(parser, &token, label);
    *out = token.number;
    return 1;
}

static OExpr *op_parse_expr(OksaParser *parser);

static int op_parse_attrs(OksaParser *parser, OAttr **attrs, size_t *count) {
    if (!op_expect_simple(parser, OK_LBRACKET, "`[` before attributes"))
        return 0;
    while (op_peek(parser)->kind != OK_RBRACKET) {
        char *name = NULL;
        unsigned line = 0;
        if (!op_expect_ident(parser, "an attribute name", &name, &line))
            return 0;
        if (!op_expect_simple(parser, OK_EQ, "`=` after an attribute name")) {
            free(name);
            return 0;
        }
        OExpr *value = op_parse_expr(parser);
        if (!value) {
            free(name);
            return 0;
        }
        *attrs = jrealloc(*attrs, (*count + 1) * sizeof(OAttr));
        (*attrs)[*count] = (OAttr){name, value, line};
        (*count)++;
    }
    if (!op_expect_simple(parser, OK_RBRACKET, "`]` after attributes"))
        return 0;
    return 1;
}

static OLayer *op_parse_layer(OksaParser *parser) {
    char *kind = NULL;
    unsigned line = 0;
    if (!op_expect_ident(parser, "a layer kind after `säie`", &kind, &line))
        return NULL;
    if (!op_expect_simple(parser, OK_LPAREN,
                          "`(` before the four region values")) {
        free(kind);
        return NULL;
    }
    OLayer *layer = jalloc(sizeof *layer);
    memset(layer, 0, sizeof *layer);
    layer->kind = kind;
    layer->line = line;
    for (int i = 0; i < 4; i++) {
        layer->rect[i] = op_parse_expr(parser);
        if (!layer->rect[i]) {
            olayer_free(layer);
            return NULL;
        }
    }
    if (!op_expect_simple(parser, OK_RPAREN,
                          "`)` after the four region values")) {
        olayer_free(layer);
        return NULL;
    }
    if (!op_parse_attrs(parser, &layer->attrs, &layer->nattrs)) {
        olayer_free(layer);
        return NULL;
    }
    if (op_peek(parser)->kind == OK_LBRACE) {
        op_advance(parser);
        while (op_peek(parser)->kind != OK_RBRACE) {
            unsigned child_line = 0;
            if (!op_expect_keyword(parser, "säie", &child_line)) {
                olayer_free(layer);
                return NULL;
            }
            (void)child_line;
            OLayer *child = op_parse_layer(parser);
            if (!child) {
                olayer_free(layer);
                return NULL;
            }
            layer->children =
                jrealloc(layer->children,
                         (layer->nchildren + 1) * sizeof(OLayer *));
            layer->children[layer->nchildren++] = child;
        }
        if (!op_expect_simple(parser, OK_RBRACE,
                              "`}` after child layers")) {
            olayer_free(layer);
            return NULL;
        }
    }
    return layer;
}

static int op_parse_items(OksaParser *parser, OItem **items, size_t *count) {
    while (op_peek(parser)->kind != OK_RBRACE) {
        char *word = NULL;
        unsigned line = 0;
        if (!op_expect_ident(parser, "`värit`, `anna` or `säie`", &word,
                             &line))
            return 0;
        if (strcmp(word, "värit") == 0) {
            free(word);
            if (!op_expect_simple(parser, OK_LBRACE,
                                  "`{` after `värit`"))
                return 0;
            OItem item;
            memset(&item, 0, sizeof item);
            item.kind = OI_PALETTE;
            item.line = line;
            while (op_peek(parser)->kind != OK_RBRACE) {
                char *name = NULL;
                unsigned name_line = 0;
                if (!op_expect_ident(parser, "a colour name in `värit`",
                                     &name, &name_line)) {
                    oattrs_free(item.attrs, item.nattrs);
                    return 0;
                }
                if (!op_expect_simple(parser, OK_EQ,
                                      "`=` after a colour name")) {
                    free(name);
                    oattrs_free(item.attrs, item.nattrs);
                    return 0;
                }
                OExpr *value = op_parse_expr(parser);
                if (!value) {
                    free(name);
                    oattrs_free(item.attrs, item.nattrs);
                    return 0;
                }
                item.attrs = jrealloc(item.attrs, (item.nattrs + 1) *
                                                      sizeof(OAttr));
                item.attrs[item.nattrs++] =
                    (OAttr){name, value, name_line};
            }
            if (!op_expect_simple(parser, OK_RBRACE,
                                  "`}` after the palette")) {
                oattrs_free(item.attrs, item.nattrs);
                return 0;
            }
            *items = jrealloc(*items, (*count + 1) * sizeof(OItem));
            (*items)[(*count)++] = item;
        } else if (strcmp(word, "anna") == 0) {
            free(word);
            char *name = NULL;
            unsigned name_line = 0;
            if (!op_expect_ident(parser,
                                 "a binding name after `anna`", &name,
                                 &name_line))
                return 0;
            if (!op_expect_simple(parser, OK_EQ,
                                  "`=` after a binding name")) {
                free(name);
                return 0;
            }
            OExpr *value = op_parse_expr(parser);
            if (!value) {
                free(name);
                return 0;
            }
            *items = jrealloc(*items, (*count + 1) * sizeof(OItem));
            OItem *item = &(*items)[(*count)++];
            memset(item, 0, sizeof *item);
            item->kind = OI_BIND;
            item->line = line;
            item->name = name;
            item->value = value;
        } else if (strcmp(word, "säie") == 0) {
            free(word);
            OLayer *layer = op_parse_layer(parser);
            if (!layer) return 0;
            *items = jrealloc(*items, (*count + 1) * sizeof(OItem));
            OItem *item = &(*items)[(*count)++];
            memset(item, 0, sizeof *item);
            item->kind = OI_THREAD;
            item->line = line;
            item->layer = layer;
        } else {
            jerr_set(parser->err, line,
                     "expected `värit`, `anna` or `säie`, found `%s`", word);
            free(word);
            return 0;
        }
    }
    return 1;
}

static OExpr *op_parse_primary(OksaParser *parser) {
    OToken token = op_advance(parser);
    unsigned line = token.line;
    switch (token.kind) {
        case OK_NUM: {
            OExpr *expr = oexpr_new(OE_NUM, line);
            expr->number = token.number;
            return expr;
        }
        case OK_PCT: {
            OExpr *expr = oexpr_new(OE_PCT, line);
            expr->number = token.number;
            return expr;
        }
        case OK_TEXT: {
            OExpr *expr = oexpr_new(OE_TEXT, line);
            expr->text = jstrdup(token.text);
            return expr;
        }
        case OK_COLOR: {
            OExpr *expr = oexpr_new(OE_COLOR, line);
            expr->text = jstrdup(token.text);
            return expr;
        }
        case OK_AT: {
            char *name = NULL;
            if (!op_expect_ident(parser,
                                 "a palette reference after `@`", &name,
                                 NULL))
                return NULL;
            OExpr *expr = oexpr_new(OE_REF, line);
            expr->text = name;
            return expr;
        }
        case OK_IDENT: {
            OExpr *expr = oexpr_new(OE_NAME, line);
            expr->text = jstrdup(token.text);
            return expr;
        }
        case OK_LPAREN: {
            OExpr *inner = op_parse_expr(parser);
            if (!inner) return NULL;
            if (!op_expect_simple(parser, OK_RPAREN,
                                  "`)` after an expression")) {
                oexpr_free(inner);
                return NULL;
            }
            return inner;
        }
        default: {
            char *found = oks_describe(&token);
            jerr_set(parser->err, line, "expected a value, found %s", found);
            free(found);
            return NULL;
        }
    }
}

static OExpr *op_parse_unary(OksaParser *parser) {
    OToken token = *op_peek(parser);
    if (token.kind == OK_PLUS) {
        op_advance(parser);
        return op_parse_unary(parser);
    }
    if (token.kind == OK_MINUS) {
        op_advance(parser);
        OExpr *inner = op_parse_unary(parser);
        if (!inner) return NULL;
        OExpr *expr = oexpr_new(OE_NEG, token.line);
        expr->left = inner;
        return expr;
    }
    return op_parse_primary(parser);
}

static OExpr *o_binary(OBinOp op, OExpr *left, OExpr *right) {
    OExpr *expr = oexpr_new(OE_BIN, left->line);
    expr->op = op;
    expr->left = left;
    expr->right = right;
    return expr;
}

static OExpr *op_parse_product(OksaParser *parser) {
    OExpr *left = op_parse_unary(parser);
    if (!left) return NULL;
    for (;;) {
        OBinOp op;
        if (op_peek(parser)->kind == OK_STAR) op = OB_MUL;
        else if (op_peek(parser)->kind == OK_SLASH) op = OB_DIV;
        else break;
        op_advance(parser);
        OExpr *right = op_parse_unary(parser);
        if (!right) {
            oexpr_free(left);
            return NULL;
        }
        left = o_binary(op, left, right);
    }
    return left;
}

static OExpr *op_parse_sum(OksaParser *parser) {
    OExpr *left = op_parse_product(parser);
    if (!left) return NULL;
    for (;;) {
        OBinOp op;
        if (op_peek(parser)->kind == OK_PLUS) op = OB_ADD;
        else if (op_peek(parser)->kind == OK_MINUS) op = OB_SUB;
        else break;
        op_advance(parser);
        OExpr *right = op_parse_product(parser);
        if (!right) {
            oexpr_free(left);
            return NULL;
        }
        left = o_binary(op, left, right);
    }
    return left;
}

static OExpr *op_parse_expr(OksaParser *parser) { return op_parse_sum(parser); }

static OProgram *op_parse(OksaParser *parser) {
    unsigned line = 0;
    if (!op_expect_keyword(parser, "kudos", &line)) return NULL;
    char *name = NULL;
    double width = 0;
    double height = 0;
    OAttr *root_attrs = NULL;
    size_t nroot = 0;
    OItem *items = NULL;
    size_t nitems = 0;
    if (!op_expect_text(parser, "a screen name after `kudos`", &name))
        return NULL;
    if (!op_expect_number(parser, "screen width", &width)) {
        free(name);
        return NULL;
    }
    if (!op_expect_simple(parser, OK_TIMES,
                          "`×` between width and height")) {
        free(name);
        return NULL;
    }
    if (!op_expect_number(parser, "screen height", &height)) {
        free(name);
        return NULL;
    }
    if (!op_parse_attrs(parser, &root_attrs, &nroot)) {
        free(name);
        return NULL;
    }
    if (!op_expect_simple(parser, OK_LBRACE,
                          "`{` before the screen body")) {
        free(name);
        oattrs_free(root_attrs, nroot);
        return NULL;
    }
    if (!op_parse_items(parser, &items, &nitems)) {
        free(name);
        oattrs_free(root_attrs, nroot);
        for (size_t i = 0; i < nitems; i++) {
            if (items[i].kind == OI_BIND) {
                free(items[i].name);
                oexpr_free(items[i].value);
            } else if (items[i].kind == OI_PALETTE) {
                oattrs_free(items[i].attrs, items[i].nattrs);
            } else {
                olayer_free(items[i].layer);
            }
        }
        free(items);
        return NULL;
    }
    if (!op_expect_simple(parser, OK_RBRACE,
                          "`}` after the screen body")) {
        free(name);
        oattrs_free(root_attrs, nroot);
        for (size_t i = 0; i < nitems; i++) {
            if (items[i].kind == OI_BIND) {
                free(items[i].name);
                oexpr_free(items[i].value);
            } else if (items[i].kind == OI_PALETTE) {
                oattrs_free(items[i].attrs, items[i].nattrs);
            } else {
                olayer_free(items[i].layer);
            }
        }
        free(items);
        return NULL;
    }
    OToken eof = op_advance(parser);
    if (eof.kind != OK_EOF) {
        char *found = oks_describe(&eof);
        jerr_set(parser->err, eof.line,
                 "expected end of source, found %s in screen `%s` (line %u)",
                 found, name, line);
        free(found);
        free(name);
        oattrs_free(root_attrs, nroot);
        for (size_t i = 0; i < nitems; i++) {
            if (items[i].kind == OI_BIND) {
                free(items[i].name);
                oexpr_free(items[i].value);
            } else if (items[i].kind == OI_PALETTE) {
                oattrs_free(items[i].attrs, items[i].nattrs);
            } else {
                olayer_free(items[i].layer);
            }
        }
        free(items);
        return NULL;
    }
    OProgram *program = jalloc(sizeof *program);
    program->name = name;
    program->width = width;
    program->height = height;
    program->root_attrs = root_attrs;
    program->nroot = nroot;
    program->items = items;
    program->nitems = nitems;
    return program;
}

/* -------------------------------------------------------------- evaluator */

typedef enum { OV_NUMBER, OV_PERCENT, OV_TEXT, OV_COLOR, OV_REF, OV_WORD } OValKind;

typedef struct {
    OValKind kind;
    double number;
    char *text;
} OVal;

typedef struct {
    char *name;
    OVal value;
} OBinding;

typedef struct {
    OBinding *items;
    size_t len;
    size_t cap;
} OEnv;

static const char *oval_kind(const OVal *value) {
    switch (value->kind) {
        case OV_NUMBER: return "number";
        case OV_PERCENT: return "percentage";
        case OV_TEXT: return "string";
        case OV_COLOR: return "colour";
        case OV_REF: return "palette reference";
        case OV_WORD: return "word";
    }
    return "?";
}

static OVal oval_number(double number) {
    OVal value;
    memset(&value, 0, sizeof value);
    value.kind = OV_NUMBER;
    value.number = number;
    return value;
}

static OVal oval_percent(double number) {
    OVal value = oval_number(number);
    value.kind = OV_PERCENT;
    return value;
}

static OVal oval_text(OValKind kind, const char *text) {
    OVal value;
    memset(&value, 0, sizeof value);
    value.kind = kind;
    value.text = jstrdup(text);
    return value;
}

static OVal oval_copy(const OVal *value) {
    OVal copy = *value;
    if (value->text) copy.text = jstrdup(value->text);
    return copy;
}

static void oval_free(OVal *value) {
    free(value->text);
    value->text = NULL;
}

static void oenv_define(OEnv *env, const char *name, OVal value) {
    for (size_t i = 0; i < env->len; i++) {
        if (strcmp(env->items[i].name, name) == 0) {
            oval_free(&env->items[i].value);
            env->items[i].value = value;
            return;
        }
    }
    if (env->len == env->cap) {
        size_t cap = env->cap ? env->cap * 2 : 8;
        env->items = jrealloc(env->items, cap * sizeof(OBinding));
        env->cap = cap;
    }
    env->items[env->len].name = jstrdup(name);
    env->items[env->len].value = value;
    env->len++;
}

static OVal *oenv_lookup(OEnv *env, const char *name) {
    for (size_t i = env->len; i > 0; i--) {
        if (strcmp(env->items[i - 1].name, name) == 0)
            return &env->items[i - 1].value;
    }
    return NULL;
}

static void oenv_free(OEnv *env) {
    for (size_t i = 0; i < env->len; i++) {
        free(env->items[i].name);
        oval_free(&env->items[i].value);
    }
    free(env->items);
    env->items = NULL;
    env->len = env->cap = 0;
}

static int o_eval(OExpr *expr, OEnv *env, OVal *out, JunErr *err);

static int o_binary_eval(OBinOp op, OVal left, OVal right, unsigned line,
                         OVal *out, JunErr *err) {
    int ok = 0;
    if (op == OB_ADD) {
        if (left.kind == OV_NUMBER && right.kind == OV_NUMBER) {
            *out = oval_number(left.number + right.number);
            ok = 1;
        } else if (left.kind == OV_PERCENT && right.kind == OV_PERCENT) {
            *out = oval_percent(left.number + right.number);
            ok = 1;
        } else if (left.kind == OV_TEXT && right.kind == OV_TEXT) {
            StrBuf joined;
            sb_init(&joined);
            sb_append(&joined, left.text);
            sb_append(&joined, right.text);
            out->kind = OV_TEXT;
            out->number = 0;
            out->text = sb_detach(&joined, NULL);
            ok = 1;
        } else {
            jerr_set(err, line, "cannot add %s and %s", oval_kind(&left),
                     oval_kind(&right));
        }
    } else if (op == OB_SUB) {
        if (left.kind == OV_NUMBER && right.kind == OV_NUMBER) {
            *out = oval_number(left.number - right.number);
            ok = 1;
        } else if (left.kind == OV_PERCENT && right.kind == OV_PERCENT) {
            *out = oval_percent(left.number - right.number);
            ok = 1;
        } else {
            jerr_set(err, line, "cannot subtract %s and %s", oval_kind(&left),
                     oval_kind(&right));
        }
    } else if (op == OB_MUL) {
        if (left.kind == OV_NUMBER && right.kind == OV_NUMBER) {
            *out = oval_number(left.number * right.number);
            ok = 1;
        } else if (left.kind == OV_PERCENT && right.kind == OV_NUMBER) {
            *out = oval_percent(left.number * right.number);
            ok = 1;
        } else if (left.kind == OV_NUMBER && right.kind == OV_PERCENT) {
            *out = oval_percent(left.number * right.number);
            ok = 1;
        } else {
            jerr_set(err, line, "cannot multiply %s and %s", oval_kind(&left),
                     oval_kind(&right));
        }
    } else {
        if (left.kind == OV_NUMBER && right.kind == OV_NUMBER) {
            if (right.number == 0.0) {
                jerr_set(err, line, "division by zero");
            } else {
                *out = oval_number(left.number / right.number);
                ok = 1;
            }
        } else if (left.kind == OV_PERCENT && right.kind == OV_NUMBER) {
            if (right.number == 0.0) {
                jerr_set(err, line, "division by zero");
            } else {
                *out = oval_percent(left.number / right.number);
                ok = 1;
            }
        } else if (left.kind == OV_PERCENT && right.kind == OV_PERCENT) {
            if (right.number == 0.0) {
                jerr_set(err, line, "division by zero");
            } else {
                *out = oval_number(left.number / right.number);
                ok = 1;
            }
        } else {
            jerr_set(err, line, "cannot divide %s by %s", oval_kind(&left),
                     oval_kind(&right));
        }
    }
    oval_free(&left);
    oval_free(&right);
    return ok;
}

static int o_eval(OExpr *expr, OEnv *env, OVal *out, JunErr *err) {
    switch (expr->kind) {
        case OE_NUM:
            *out = oval_number(expr->number);
            return 1;
        case OE_PCT:
            *out = oval_percent(expr->number);
            return 1;
        case OE_TEXT:
            *out = oval_text(OV_TEXT, expr->text);
            return 1;
        case OE_COLOR:
            *out = oval_text(OV_COLOR, expr->text);
            return 1;
        case OE_REF:
            *out = oval_text(OV_REF, expr->text);
            return 1;
        case OE_NAME: {
            OVal *found = oenv_lookup(env, expr->text);
            if (found) *out = oval_copy(found);
            else *out = oval_text(OV_WORD, expr->text);
            return 1;
        }
        case OE_NEG: {
            OVal inner;
            if (!o_eval(expr->left, env, &inner, err)) return 0;
            if (inner.kind == OV_NUMBER) {
                *out = oval_number(-inner.number);
                oval_free(&inner);
                return 1;
            }
            if (inner.kind == OV_PERCENT) {
                *out = oval_percent(-inner.number);
                oval_free(&inner);
                return 1;
            }
            jerr_set(err, expr->left->line, "cannot negate a %s",
                     oval_kind(&inner));
            oval_free(&inner);
            return 0;
        }
        case OE_BIN: {
            OVal left, right;
            if (!o_eval(expr->left, env, &left, err)) return 0;
            if (!o_eval(expr->right, env, &right, err)) {
                oval_free(&left);
                return 0;
            }
            return o_binary_eval(expr->op, left, right, expr->line, out, err);
        }
    }
    jerr_set(err, expr->line, "internal Oksa expression error");
    return 0;
}

static void oval_to_prop(OVal *value, Prop *prop) {
    switch (value->kind) {
        case OV_NUMBER: prop->type = PROP_NUMBER; prop->number = value->number; break;
        case OV_PERCENT: prop->type = PROP_PERCENT; prop->number = value->number; break;
        case OV_TEXT: prop->type = PROP_STRING; prop->text = jstrdup(value->text); break;
        case OV_COLOR: prop->type = PROP_COLOR; prop->text = jstrdup(value->text); break;
        case OV_REF: prop->type = PROP_COLOR_REF; prop->text = jstrdup(value->text); break;
        case OV_WORD: prop->type = PROP_WORD; prop->text = jstrdup(value->text); break;
    }
}

static int prop_coordinate(OVal *value, unsigned line, Prop *prop, JunErr *err) {
    if (value->kind != OV_NUMBER && value->kind != OV_PERCENT) {
        jerr_set(err, line,
                 "a region needs a number or percentage, got %s",
                 oval_kind(value));
        return 0;
    }
    oval_to_prop(value, prop);
    return 1;
}

static int scene_add_prop(SceneNode *node, char *key, Prop prop) {
    node->props = jrealloc(node->props, (node->nprops + 1) * sizeof(Prop));
    node->props[node->nprops] = prop;
    node->props[node->nprops].key = key;
    node->nprops++;
    return 1;
}

static int scene_has_prop(const SceneNode *node, const char *key) {
    for (size_t i = 0; i < node->nprops; i++) {
        if (strcmp(node->props[i].key, key) == 0) return 1;
    }
    return 0;
}

static SceneNode *o_eval_layer(OLayer *layer, OEnv *env, JunErr *err) {
    static const char *names[4] = {"sarake", "rivi", "leveys", "korkeus"};
    SceneNode *node = jalloc(sizeof *node);
    memset(node, 0, sizeof *node);
    node->kind = jstrdup(layer->kind);
    for (int i = 0; i < 4; i++) {
        OVal value;
        if (!o_eval(layer->rect[i], env, &value, err)) {
            scene_free(node);
            return NULL;
        }
        Prop prop;
        memset(&prop, 0, sizeof prop);
        if (!prop_coordinate(&value, layer->rect[i]->line, &prop, err)) {
            oval_free(&value);
            scene_free(node);
            return NULL;
        }
        oval_free(&value);
        scene_add_prop(node, jstrdup(names[i]), prop);
    }
    for (size_t i = 0; i < layer->nattrs; i++) {
        OAttr *attr = &layer->attrs[i];
        OVal value;
        if (!o_eval(attr->value, env, &value, err)) {
            scene_free(node);
            return NULL;
        }
        if (scene_has_prop(node, attr->name)) {
            jerr_set(err, attr->line,
                     "duplicate attribute `%s` on a `%s` layer (line %u)",
                     attr->name, layer->kind, layer->line);
            oval_free(&value);
            scene_free(node);
            return NULL;
        }
        Prop prop;
        memset(&prop, 0, sizeof prop);
        oval_to_prop(&value, &prop);
        oval_free(&value);
        scene_add_prop(node, jstrdup(attr->name), prop);
    }
    for (size_t i = 0; i < layer->nchildren; i++) {
        SceneNode *child = o_eval_layer(layer->children[i], env, err);
        if (!child) {
            scene_free(node);
            return NULL;
        }
        node->children =
            jrealloc(node->children,
                     (node->nchildren + 1) * sizeof(SceneNode *));
        node->children[node->nchildren++] = child;
    }
    return node;
}

static int o_evaluate_program(OProgram *program, double width, double height,
                              SceneNode **out, JunErr *err) {
    OEnv env;
    memset(&env, 0, sizeof env);
    oenv_define(&env, "leveys", oval_number(width));
    oenv_define(&env, "korkeus", oval_number(height));
    SceneNode **layers = NULL;
    size_t nlayers = 0;
    char **palette_names = NULL;
    char **palette_hex = NULL;
    size_t npalette = 0;
    for (size_t i = 0; i < program->nitems; i++) {
        OItem *item = &program->items[i];
        if (item->kind == OI_BIND) {
            OVal value;
            if (!o_eval(item->value, &env, &value, err)) {
                StrBuf message;
                sb_init(&message);
                sb_appendf(&message, "in binding `%s` on line %u: %s",
                           item->name, item->line,
                           err->message ? err->message : "evaluation failed");
                free(err->message);
                err->message = sb_detach(&message, NULL);
                goto fail;
            }
            oenv_define(&env, item->name, value);
        } else if (item->kind == OI_PALETTE) {
            for (size_t j = 0; j < item->nattrs; j++) {
                OAttr *entry = &item->attrs[j];
                OVal value;
                if (!o_eval(entry->value, &env, &value, err)) goto fail;
                if (value.kind != OV_COLOR) {
                    jerr_set(err, entry->line,
                             "palette entry `%s` needs a #rrggbb colour, got %s",
                             entry->name, oval_kind(&value));
                    oval_free(&value);
                    goto fail;
                }
                int duplicate = 0;
                for (size_t k = 0; k < npalette; k++) {
                    if (strcmp(palette_names[k], entry->name) == 0) {
                        duplicate = 1;
                        break;
                    }
                }
                if (duplicate) {
                    jerr_set(err, entry->line,
                             "palette colour `%s` is declared twice",
                             entry->name);
                    oval_free(&value);
                    goto fail;
                }
                palette_names = jrealloc(
                    palette_names, (npalette + 1) * sizeof(char *));
                palette_hex = jrealloc(palette_hex,
                                       (npalette + 1) * sizeof(char *));
                palette_names[npalette] = jstrdup(entry->name);
                palette_hex[npalette] = jstrdup(value.text);
                npalette++;
                oval_free(&value);
            }
        } else {
            SceneNode *layer = o_eval_layer(item->layer, &env, err);
            if (!layer) goto fail;
            layers =
                jrealloc(layers, (nlayers + 1) * sizeof(SceneNode *));
            layers[nlayers++] = layer;
        }
    }

    SceneNode *root = jalloc(sizeof *root);
    memset(root, 0, sizeof *root);
    root->kind = jstrdup("ruutu");
    {
        Prop prop;
        memset(&prop, 0, sizeof prop);
        prop.type = PROP_STRING;
        prop.text = jstrdup(program->name);
        scene_add_prop(root, jstrdup("nimi"), prop);
        memset(&prop, 0, sizeof prop);
        prop.type = PROP_NUMBER;
        prop.number = width;
        scene_add_prop(root, jstrdup("leveys"), prop);
        memset(&prop, 0, sizeof prop);
        prop.type = PROP_NUMBER;
        prop.number = height;
        scene_add_prop(root, jstrdup("korkeus"), prop);
    }
    for (size_t i = 0; i < program->nroot; i++) {
        OAttr *attr = &program->root_attrs[i];
        OVal value;
        if (!o_eval(attr->value, &env, &value, err)) {
            scene_free(root);
            goto fail;
        }
        if (scene_has_prop(root, attr->name)) {
            jerr_set(err, attr->line, "duplicate screen attribute `%s`",
                     attr->name);
            oval_free(&value);
            scene_free(root);
            goto fail;
        }
        Prop prop;
        memset(&prop, 0, sizeof prop);
        oval_to_prop(&value, &prop);
        oval_free(&value);
        scene_add_prop(root, jstrdup(attr->name), prop);
    }
    if (npalette > 0) {
        SceneNode *palette = jalloc(sizeof *palette);
        memset(palette, 0, sizeof *palette);
        palette->kind = jstrdup("paletti");
        for (size_t i = 0; i < npalette; i++) {
            Prop prop;
            memset(&prop, 0, sizeof prop);
            prop.type = PROP_COLOR;
            prop.text = jstrdup(palette_hex[i]);
            scene_add_prop(palette, jstrdup(palette_names[i]), prop);
        }
        root->children =
            jrealloc(root->children, sizeof(SceneNode *));
        root->children[root->nchildren++] = palette;
    }
    for (size_t i = 0; i < nlayers; i++) {
        root->children =
            jrealloc(root->children,
                     (root->nchildren + 1) * sizeof(SceneNode *));
        root->children[root->nchildren++] = layers[i];
    }
    free(layers);
    for (size_t i = 0; i < npalette; i++) {
        free(palette_names[i]);
        free(palette_hex[i]);
    }
    free(palette_names);
    free(palette_hex);
    oenv_free(&env);
    *out = root;
    return 1;

fail:
    for (size_t i = 0; i < nlayers; i++) scene_free(layers[i]);
    free(layers);
    for (size_t i = 0; i < npalette; i++) {
        free(palette_names[i]);
        free(palette_hex[i]);
    }
    free(palette_names);
    free(palette_hex);
    oenv_free(&env);
    return 0;
}

void scene_free(SceneNode *node) {
    if (!node) return;
    free(node->kind);
    for (size_t i = 0; i < node->nprops; i++) {
        free(node->props[i].key);
        free(node->props[i].text);
    }
    free(node->props);
    for (size_t i = 0; i < node->nchildren; i++)
        scene_free(node->children[i]);
    free(node->children);
    free(node);
}

Prop *scene_prop_ptr(SceneNode *node, const char *key) {
    if (!node) return NULL;
    for (size_t i = 0; i < node->nprops; i++) {
        if (strcmp(node->props[i].key, key) == 0) return &node->props[i];
    }
    return NULL;
}

int oksa_evaluate(const char *source, size_t len, int sized, double width,
                  double height, SceneNode **out, JunErr *err) {
    OTokens tokens = {NULL, 0, 0};
    if (!oks_lex(source, len, &tokens, err)) {
        otokens_free(&tokens);
        return 0;
    }
    OksaParser parser = {tokens.items, tokens.len, 0, err};
    OProgram *program = op_parse(&parser);
    otokens_free(&tokens);
    if (!program) return 0;
    double w = sized ? width : program->width;
    double h = sized ? height : program->height;
    int ok = o_evaluate_program(program, w, h, out, err);
    oprogram_free(program);
    return ok;
}

static size_t count_components(const SceneNode *node, int skip_palette) {
    size_t total = 0;
    for (size_t i = 0; i < node->nchildren; i++) {
        const SceneNode *child = node->children[i];
        if (skip_palette && strcmp(child->kind, "paletti") == 0) continue;
        total += 1 + count_components(child, 0);
    }
    return total;
}

void oksa_describe_scene(const SceneNode *root, StrBuf *out) {
    size_t palette = 0;
    Prop *name = NULL;
    for (size_t i = 0; i < root->nchildren; i++) {
        if (strcmp(root->children[i]->kind, "paletti") == 0) {
            palette = root->children[i]->nprops;
            break;
        }
    }
    size_t layers = count_components(root, 1);
    Prop *width = NULL, *height = NULL;
    for (size_t i = 0; i < root->nprops; i++) {
        Prop *prop = &root->props[i];
        if (strcmp(prop->key, "nimi") == 0 && prop->type == PROP_STRING) name = prop;
        if (strcmp(prop->key, "leveys") == 0 && prop->type == PROP_NUMBER) width = prop;
        if (strcmp(prop->key, "korkeus") == 0 && prop->type == PROP_NUMBER) height = prop;
    }
    double w = width ? width->number : 0.0;
    double h = height ? height->number : 0.0;
    const char *screen = name && name->text ? name->text : "(unnamed)";
    sb_appendf(out, "Oksa front end OK · %zu layers · %zu palette colours · ", layers,
               palette);
    if (w == floor(w)) sb_appendf(out, "%.0f", w); else sb_appendf(out, "%g", w);
    sb_append(out, "×");
    if (h == floor(h)) sb_appendf(out, "%.0f", h); else sb_appendf(out, "%g", h);
    sb_appendf(out, " px\nscreen: %s · graphical pixels · Oksa checks its own lexer, parser and evaluator", screen);
}

static int oksa_check_path(const char *path) {
    const char *source = EMBEDDED_OKSA;
    size_t len = strlen(source);
    char *allocated = NULL;
    if (path) {
        char *error = NULL;
        size_t read_len = 0;
        allocated = jread_file_text(path, &read_len, &error);
        if (!allocated) {
            fprintf(stderr, "Juniper: cannot read Oksa source `%s`: %s\n", path,
                    error ? error : "unknown error");
            free(error);
            return 1;
        }
        source = allocated;
        len = read_len;
    }
    JunErr err = {0, NULL};
    SceneNode *root = NULL;
    int ok = oksa_evaluate(source, len, 0, 0, 0, &root, &err);
    free(allocated);
    if (!ok) {
        fprintf(stderr, "Oksa error [line %u]: %s\n", err.line,
                err.message ? err.message : "unknown error");
        jerr_clear(&err);
        return 1;
    }
    StrBuf out;
    sb_init(&out);
    oksa_describe_scene(root, &out);
    fwrite(out.data, 1, out.len, stdout);
    fputc('\n', stdout);
    sb_free(&out);
    scene_free(root);
    return 0;
}

int oksa_command(int argc, char **argv) {
    if (argc == 0) return oksa_check_path(NULL);
    if (strcmp(argv[0], "check") == 0) {
        if (argc == 1) return oksa_check_path(NULL);
        if (argc == 2) return oksa_check_path(argv[1]);
        fprintf(stderr,
                "Juniper: `oksa check` accepts at most one source file\n");
        return 2;
    }
    if (strcmp(argv[0], "--help") == 0 || strcmp(argv[0], "-h") == 0) {
        puts("Oksa — independent graphical-frontend language for Juniper Grove");
        puts("usage: juniper oksa check [FILE]");
        puts("  no FILE     check the interface embedded in the binary");
        puts("  FILE        check an alternate .oksa program");
        puts("The checked program must name a screen and produce a graphical layer tree.");
        return 0;
    }
    fprintf(stderr,
            "Juniper: unknown oksa command `%s` (try `juniper oksa --help`)\n",
            argv[0]);
    return 2;
}

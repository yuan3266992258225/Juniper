#include "frontend.h"
#include "value.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    TK_IDENT, TK_NUM, TK_STR,
    TK_LET, TK_SET, TK_SHOW, TK_PRINT, TK_WHERE, TK_SELECT, TK_MAP,
    TK_IF, TK_THEN, TK_ELSE, TK_WHILE, TK_FN, TK_RETURN,
    TK_TRUE, TK_FALSE, TK_NULL,
    TK_LBRACE, TK_RBRACE, TK_LBRACKET, TK_RBRACKET,
    TK_LPAREN, TK_RPAREN, TK_COMMA, TK_COLON, TK_DOT, TK_SEMI,
    TK_ASSIGN, TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
    TK_EQEQ, TK_NOTEQ, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_ANDAND, TK_OROR, TK_BANG,
    TK_EOF
} TokKind;

typedef struct {
    TokKind kind;
    unsigned line;
    double number;
    char *text;
    size_t len;
} Token;

typedef struct {
    Token *items;
    size_t len;
    size_t cap;
} Tokens;

typedef struct {
    const char *source;
    size_t len;
    size_t at;
    unsigned line;
} Lexer;

static int is_ascii_space(unsigned cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' ||
           cp == '\v';
}

static int is_unicode_space(unsigned cp) {
    if (is_ascii_space(cp)) return 1;
    return cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

static int lex_peek(Lexer *lexer, unsigned *cp, size_t *used) {
    if (lexer->at >= lexer->len) {
        if (cp) *cp = 0;
        if (used) *used = 0;
        return 0;
    }
    size_t take = utf8_decode(lexer->source, lexer->len, lexer->at, cp);
    if (used) *used = take;
    return 1;
}

static int lex_peek_offset(Lexer *lexer, size_t char_offset, unsigned *cp) {
    size_t at = lexer->at;
    for (size_t i = 0; i <= char_offset; i++) {
        if (at >= lexer->len) {
            *cp = 0;
            return 0;
        }
        size_t used = utf8_decode(lexer->source, lexer->len, at, cp);
        if (i == char_offset) return 1;
        at += used;
    }
    return 0;
}

static unsigned lex_bump(Lexer *lexer) {
    unsigned cp;
    if (!lex_peek(lexer, &cp, NULL)) return 0;
    size_t used = utf8_decode(lexer->source, lexer->len, lexer->at, &cp);
    lexer->at += used;
    if (cp == '\n') lexer->line++;
    return cp;
}

static void tokens_push(Tokens *tokens, Token token) {
    if (tokens->len == tokens->cap) {
        size_t cap = tokens->cap ? tokens->cap * 2 : 32;
        tokens->items = jrealloc(tokens->items, cap * sizeof(Token));
        tokens->cap = cap;
    }
    tokens->items[tokens->len++] = token;
}

static void tokens_free(Tokens *tokens) {
    for (size_t i = 0; i < tokens->len; i++) {
        free(tokens->items[i].text);
    }
    free(tokens->items);
    tokens->items = NULL;
    tokens->len = tokens->cap = 0;
}

static unsigned read_hex4(Lexer *lexer, unsigned line, JunErr *err, int *ok) {
    unsigned value = 0;
    StrBuf raw;
    sb_init(&raw);
    for (int i = 0; i < 4; i++) {
        if (lexer->at >= lexer->len) {
            sb_free(&raw);
            jerr_set(err, line, "unterminated string literal");
            *ok = 0;
            return 0;
        }
        unsigned cp = lex_bump(lexer);
        int digit = -1;
        if (cp >= '0' && cp <= '9') digit = (int)(cp - '0');
        else if (cp >= 'a' && cp <= 'f') digit = (int)(cp - 'a' + 10);
        else if (cp >= 'A' && cp <= 'F') digit = (int)(cp - 'A' + 10);
        if (digit < 0) {
            utf8_encode(&raw, cp);
            /* Consume the remaining characters before reporting the escape. */
            for (int j = i + 1; j < 4 && lexer->at < lexer->len; j++)
                utf8_encode(&raw, lex_bump(lexer));
            jerr_set(err, line, "invalid unicode escape `\\u%s`", raw.data);
            sb_free(&raw);
            *ok = 0;
            return 0;
        }
        utf8_encode(&raw, cp);
        value = value * 16 + (unsigned)digit;
    }
    sb_free(&raw);
    *ok = 1;
    return value;
}

static TokKind keyword_kind(const char *word) {
    if (strcmp(word, "anna") == 0) return TK_LET;
    if (strcmp(word, "aseta") == 0) return TK_SET;
    if (strcmp(word, "näytä") == 0) return TK_SHOW;
    if (strcmp(word, "tulosta") == 0) return TK_PRINT;
    if (strcmp(word, "missä") == 0) return TK_WHERE;
    if (strcmp(word, "valitse") == 0) return TK_SELECT;
    if (strcmp(word, "kartta") == 0) return TK_MAP;
    if (strcmp(word, "jos") == 0) return TK_IF;
    if (strcmp(word, "niin") == 0) return TK_THEN;
    if (strcmp(word, "muuten") == 0) return TK_ELSE;
    if (strcmp(word, "kun") == 0) return TK_WHILE;
    if (strcmp(word, "funktio") == 0) return TK_FN;
    if (strcmp(word, "palauta") == 0) return TK_RETURN;
    if (strcmp(word, "tosi") == 0) return TK_TRUE;
    if (strcmp(word, "epätosi") == 0) return TK_FALSE;
    if (strcmp(word, "tyhjä") == 0) return TK_NULL;
    return TK_IDENT;
}

static int lex_tokens(const char *source, size_t len, Tokens *out, JunErr *err) {
    Lexer lexer = {source, len, 0, 1};
    for (;;) {
        for (;;) {
            unsigned cp;
            size_t used;
            if (!lex_peek(&lexer, &cp, &used)) break;
            if (is_unicode_space(cp)) {
                lex_bump(&lexer);
                continue;
            }
            if (cp == '#') {
                while (lexer.at < lexer.len) {
                    unsigned next;
                    lex_peek(&lexer, &next, NULL);
                    if (next == '\n') break;
                    lex_bump(&lexer);
                }
                continue;
            }
            if (cp == '/') {
                unsigned following;
                if (lex_peek_offset(&lexer, 1, &following) &&
                    following == '/') {
                    while (lexer.at < lexer.len) {
                        unsigned next;
                        lex_peek(&lexer, &next, NULL);
                        if (next == '\n') break;
                        lex_bump(&lexer);
                    }
                    continue;
                }
                if (lex_peek_offset(&lexer, 1, &following) &&
                    following == '*') {
                    lex_bump(&lexer);
                    lex_bump(&lexer);
                    int closed = 0;
                    while (lexer.at < lexer.len) {
                        unsigned next = lex_bump(&lexer);
                        if (next == '*') {
                            unsigned after;
                            if (lex_peek(&lexer, &after, NULL) &&
                                after == '/') {
                                lex_bump(&lexer);
                                closed = 1;
                                break;
                            }
                        }
                    }
                    if (!closed) {
                        jerr_set(err, lexer.line,
                                 "unterminated block comment");
                        return 0;
                    }
                    continue;
                }
            }
            break;
        }

        unsigned line = lexer.line;
        unsigned cp;
        size_t used;
        if (!lex_peek(&lexer, &cp, &used)) {
            Token eof = {TK_EOF, line, 0, NULL, 0};
            tokens_push(out, eof);
            break;
        }
        if (utf8_ident_start(cp)) {
            size_t start = lexer.at;
            while (lexer.at < lexer.len) {
                unsigned next;
                size_t next_used;
                lex_peek(&lexer, &next, &next_used);
                if (!utf8_ident_continue(next)) break;
                lexer.at += next_used;
            }
            size_t word_len = lexer.at - start;
            char *word = jstrndup(source + start, word_len);
            TokKind kind = keyword_kind(word);
            Token token = {kind, line, 0, NULL, 0};
            if (kind == TK_IDENT) {
                token.text = word;
                token.len = word_len;
            } else {
                free(word);
            }
            tokens_push(out, token);
        } else if (cp >= '0' && cp <= '9') {
            StrBuf raw;
            sb_init(&raw);
            while (lexer.at < lexer.len) {
                unsigned next;
                lex_peek(&lexer, &next, NULL);
                if (next < '0' || next > '9') break;
                sb_append_char(&raw, (char)lex_bump(&lexer));
            }
            unsigned dot;
            if (lex_peek(&lexer, &dot, NULL) && dot == '.' &&
                lex_peek_offset(&lexer, 1, &dot) && dot >= '0' && dot <= '9') {
                sb_append_char(&raw, (char)lex_bump(&lexer));
                while (lexer.at < lexer.len) {
                    unsigned next;
                    lex_peek(&lexer, &next, NULL);
                    if (next < '0' || next > '9') break;
                    sb_append_char(&raw, (char)lex_bump(&lexer));
                }
            }
            unsigned exponent;
            if (lex_peek(&lexer, &exponent, NULL) &&
                (exponent == 'e' || exponent == 'E')) {
                sb_append_char(&raw, (char)lex_bump(&lexer));
                unsigned sign;
                if (lex_peek(&lexer, &sign, NULL) &&
                    (sign == '+' || sign == '-'))
                    sb_append_char(&raw, (char)lex_bump(&lexer));
                int digits = 0;
                while (lexer.at < lexer.len) {
                    unsigned next;
                    lex_peek(&lexer, &next, NULL);
                    if (next < '0' || next > '9') break;
                    sb_append_char(&raw, (char)lex_bump(&lexer));
                    digits++;
                }
                if (digits == 0) {
                    jerr_set(err, line, "invalid number exponent");
                    sb_free(&raw);
                    return 0;
                }
            }
            char *end = NULL;
            errno = 0;
            double number = strtod(raw.data, &end);
            if (!end || *end != '\0' || end == raw.data) {
                jerr_set(err, line, "invalid number `%s`", raw.data);
                sb_free(&raw);
                return 0;
            }
            Token token = {TK_NUM, line, number, NULL, 0};
            tokens_push(out, token);
            sb_free(&raw);
        } else if (cp == '"') {
            lex_bump(&lexer);
            StrBuf text;
            sb_init(&text);
            int closed = 0;
            while (lexer.at < lexer.len) {
                unsigned ch = lex_bump(&lexer);
                if (ch == '"') {
                    closed = 1;
                    break;
                }
                if (ch == '\n') {
                    jerr_set(err, line, "unterminated string literal");
                    sb_free(&text);
                    return 0;
                }
                if (ch != '\\') {
                    utf8_encode(&text, ch);
                    continue;
                }
                if (lexer.at >= lexer.len) {
                    jerr_set(err, lexer.line, "unterminated string literal");
                    sb_free(&text);
                    return 0;
                }
                unsigned escape = lex_bump(&lexer);
                if (escape == '\n') {
                    jerr_set(err, line, "invalid string escape `\\\n`");
                    sb_free(&text);
                    return 0;
                }
                switch (escape) {
                    case 'n': sb_append_char(&text, '\n'); break;
                    case 't': sb_append_char(&text, '\t'); break;
                    case 'r': sb_append_char(&text, '\r'); break;
                    case 'b': sb_append_char(&text, '\b'); break;
                    case 'f': sb_append_char(&text, '\f'); break;
                    case '"': sb_append_char(&text, '"'); break;
                    case '\\': sb_append_char(&text, '\\'); break;
                    case '/': sb_append_char(&text, '/'); break;
                    case 'u': {
                        int ok = 0;
                        unsigned first = read_hex4(&lexer, line, err, &ok);
                        if (!ok) {
                            sb_free(&text);
                            return 0;
                        }
                        unsigned scalar = first;
                        unsigned look;
                        if (first >= 0xD800 && first <= 0xDBFF) {
                            if (lex_peek(&lexer, &look, NULL) && look == '\\' &&
                                lex_peek_offset(&lexer, 1, &look) &&
                                look == 'u') {
                                lex_bump(&lexer);
                                lex_bump(&lexer);
                                unsigned second = read_hex4(&lexer, line, err, &ok);
                                if (!ok) {
                                    sb_free(&text);
                                    return 0;
                                }
                                if (second >= 0xDC00 && second <= 0xDFFF) {
                                    scalar = 0x10000 +
                                             ((first - 0xD800) << 10) +
                                             (second - 0xDC00);
                                } else {
                                    scalar = 0xFFFD;
                                }
                            } else {
                                scalar = 0xFFFD;
                            }
                        } else if (scalar >= 0xDC00 && scalar <= 0xDFFF) {
                            scalar = 0xFFFD;
                        }
                        if (scalar > 0x10FFFF) scalar = 0xFFFD;
                        utf8_encode(&text, scalar);
                        break;
                    }
                    default:
                        jerr_set(err, line, "invalid string escape `\\%c`",
                                 (int)escape);
                        sb_free(&text);
                        return 0;
                }
            }
            if (!closed) {
                jerr_set(err, lexer.line, "unterminated string literal");
                sb_free(&text);
                return 0;
            }
            size_t text_len = 0;
            char *data = sb_detach(&text, &text_len);
            Token token = {TK_STR, line, 0, data, text_len};
            tokens_push(out, token);
        } else {
            lex_bump(&lexer);
            TokKind kind;
            switch (cp) {
                case '{': kind = TK_LBRACE; break;
                case '}': kind = TK_RBRACE; break;
                case '[': kind = TK_LBRACKET; break;
                case ']': kind = TK_RBRACKET; break;
                case '(': kind = TK_LPAREN; break;
                case ')': kind = TK_RPAREN; break;
                case ',': kind = TK_COMMA; break;
                case ':': kind = TK_COLON; break;
                case '.': kind = TK_DOT; break;
                case ';': kind = TK_SEMI; break;
                case '+': kind = TK_PLUS; break;
                case '-': kind = TK_MINUS; break;
                case '*': kind = TK_STAR; break;
                case '/': kind = TK_SLASH; break;
                case '%': kind = TK_PERCENT; break;
                case '=': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '=') {
                        lex_bump(&lexer);
                        kind = TK_EQEQ;
                    } else {
                        kind = TK_ASSIGN;
                    }
                    break;
                }
                case '!': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '=') {
                        lex_bump(&lexer);
                        kind = TK_NOTEQ;
                    } else {
                        kind = TK_BANG;
                    }
                    break;
                }
                case '<': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '=') {
                        lex_bump(&lexer);
                        kind = TK_LE;
                    } else {
                        kind = TK_LT;
                    }
                    break;
                }
                case '>': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '=') {
                        lex_bump(&lexer);
                        kind = TK_GE;
                    } else {
                        kind = TK_GT;
                    }
                    break;
                }
                case '&': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '&') {
                        lex_bump(&lexer);
                        kind = TK_ANDAND;
                    } else {
                        jerr_set(err, line,
                                 "unexpected character `&` (use `&&` for and)");
                        return 0;
                    }
                    break;
                }
                case '|': {
                    unsigned next;
                    if (lex_peek(&lexer, &next, NULL) && next == '|') {
                        lex_bump(&lexer);
                        kind = TK_OROR;
                    } else {
                        jerr_set(err, line,
                                 "unexpected character `|` (use `||` for or)");
                        return 0;
                    }
                    break;
                }
                default: {
                    StrBuf glyph;
                    sb_init(&glyph);
                    utf8_encode(&glyph, cp);
                    jerr_set(err, line, "unexpected character `%s`", glyph.data);
                    sb_free(&glyph);
                    return 0;
                }
            }
            Token token = {kind, line, 0, NULL, 0};
            tokens_push(out, token);
        }
    }
    return 1;
}

/* ------------------------------------------------------------- AST memory */

static void expr_free(Expr *expr);

static void fields_free(Field *fields, size_t count) {
    if (!fields) return;
    for (size_t i = 0; i < count; i++) {
        free(fields[i].key);
        expr_free(fields[i].value);
    }
    free(fields);
}

static void stmt_free(Stmt *stmt);

static void stmt_list_free(Stmt **items, size_t count) {
    if (!items) return;
    for (size_t i = 0; i < count; i++) stmt_free(items[i]);
    free(items);
}

static void expr_free(Expr *expr) {
    if (!expr) return;
    switch (expr->kind) {
        case EX_STR:
            free(expr->u.string.data);
            break;
        case EX_ARRAY:
        case EX_CALL:
            if (expr->kind == EX_ARRAY) {
                for (size_t i = 0; i < expr->u.list.len; i++)
                    expr_free(expr->u.list.items[i]);
                free(expr->u.list.items);
            } else {
                for (size_t i = 0; i < expr->u.call.nargs; i++)
                    expr_free(expr->u.call.args[i]);
                free(expr->u.call.args);
                free(expr->u.call.name);
            }
            break;
        case EX_OBJECT:
            fields_free(expr->u.object.fields, expr->u.object.len);
            break;
        case EX_IDENT:
            free(expr->u.ident.name);
            break;
        case EX_FIELD:
            expr_free(expr->u.field.base);
            free(expr->u.field.key);
            break;
        case EX_INDEX:
            expr_free(expr->u.index.base);
            expr_free(expr->u.index.index);
            break;
        case EX_SPREAD:
            expr_free(expr->u.spread.base);
            break;
        case EX_WHERE:
            expr_free(expr->u.where.base);
            expr_free(expr->u.where.cond);
            break;
        case EX_SELECT:
            expr_free(expr->u.select.base);
            fields_free(expr->u.select.fields, expr->u.select.len);
            break;
        case EX_MAP:
            expr_free(expr->u.map.base);
            expr_free(expr->u.map.body);
            break;
        case EX_UNARY:
            expr_free(expr->u.unary.inner);
            break;
        case EX_BINARY:
            expr_free(expr->u.binary.left);
            expr_free(expr->u.binary.right);
            break;
        case EX_IF:
            expr_free(expr->u.if_expr.cond);
            expr_free(expr->u.if_expr.then_expr);
            expr_free(expr->u.if_expr.else_expr);
            break;
        default:
            break;
    }
    free(expr);
}

static void stmt_free(Stmt *stmt) {
    if (!stmt) return;
    switch (stmt->kind) {
        case ST_LET:
        case ST_SET:
            free(stmt->u.binding.name);
            expr_free(stmt->u.binding.value);
            break;
        case ST_SHOW:
        case ST_PRINT:
        case ST_EVALUATE:
            expr_free(stmt->u.output.value);
            break;
        case ST_IF:
            expr_free(stmt->u.ifs.cond);
            stmt_list_free(stmt->u.ifs.then_items, stmt->u.ifs.then_len);
            stmt_list_free(stmt->u.ifs.else_items, stmt->u.ifs.else_len);
            break;
        case ST_WHILE:
            expr_free(stmt->u.while_loop.cond);
            stmt_list_free(stmt->u.while_loop.body, stmt->u.while_loop.len);
            break;
        case ST_FN:
            free(stmt->u.fn.name);
            for (size_t i = 0; i < stmt->u.fn.nparams; i++)
                free(stmt->u.fn.params[i]);
            free(stmt->u.fn.params);
            stmt_list_free(stmt->u.fn.body, stmt->u.fn.len);
            break;
        case ST_RETURN:
            expr_free(stmt->u.ret.value);
            break;
    }
    free(stmt);
}

void program_free(Program *program) {
    if (!program) return;
    stmt_list_free(program->items, program->len);
    free(program);
}

static Expr *expr_new(ExprKind kind, unsigned line) {
    Expr *expr = jalloc(sizeof *expr);
    memset(expr, 0, sizeof *expr);
    expr->kind = kind;
    expr->line = line;
    return expr;
}

static Stmt *stmt_new(StmtKind kind, unsigned line) {
    Stmt *stmt = jalloc(sizeof *stmt);
    memset(stmt, 0, sizeof *stmt);
    stmt->kind = kind;
    stmt->line = line;
    return stmt;
}

/* ----------------------------------------------------------------- parser */

typedef struct {
    Token *items;
    size_t len;
    size_t at;
    JunErr *err;
    int failed;
} Parser;

static Token *peek(Parser *parser) {
    if (parser->len == 0) return NULL;
    return &parser->items[parser->at < parser->len ? parser->at
                                                   : parser->len - 1];
}

static unsigned parse_line(Parser *parser) { return peek(parser)->line; }

static int at(Parser *parser, TokKind kind) { return peek(parser)->kind == kind; }

static Token advance(Parser *parser) {
    Token token = *peek(parser);
    if (parser->at + 1 < parser->len) parser->at++;
    return token;
}

static int eat(Parser *parser, TokKind kind) {
    if (at(parser, kind)) {
        advance(parser);
        return 1;
    }
    return 0;
}

static const char *token_text(TokKind kind) {
    switch (kind) {
        case TK_LET: return "anna";
        case TK_SET: return "aseta";
        case TK_SHOW: return "näytä";
        case TK_PRINT: return "tulosta";
        case TK_WHERE: return "missä";
        case TK_SELECT: return "valitse";
        case TK_MAP: return "kartta";
        case TK_IF: return "jos";
        case TK_THEN: return "niin";
        case TK_ELSE: return "muuten";
        case TK_WHILE: return "kun";
        case TK_FN: return "funktio";
        case TK_RETURN: return "palauta";
        case TK_TRUE: return "tosi";
        case TK_FALSE: return "epätosi";
        case TK_NULL: return "tyhjä";
        case TK_LBRACE: return "{";
        case TK_RBRACE: return "}";
        case TK_LBRACKET: return "[";
        case TK_RBRACKET: return "]";
        case TK_LPAREN: return "(";
        case TK_RPAREN: return ")";
        case TK_COMMA: return ",";
        case TK_COLON: return ":";
        case TK_DOT: return ".";
        case TK_SEMI: return ";";
        case TK_ASSIGN: return "=";
        case TK_PLUS: return "+";
        case TK_MINUS: return "-";
        case TK_STAR: return "*";
        case TK_SLASH: return "/";
        case TK_PERCENT: return "%";
        case TK_EQEQ: return "==";
        case TK_NOTEQ: return "!=";
        case TK_LT: return "<";
        case TK_LE: return "<=";
        case TK_GT: return ">";
        case TK_GE: return ">=";
        case TK_ANDAND: return "&&";
        case TK_OROR: return "||";
        case TK_BANG: return "!";
        default: return "";
    }
}

static char *describe(Parser *parser) {
    Token *token = peek(parser);
    StrBuf out;
    sb_init(&out);
    if (token->kind == TK_IDENT) {
        sb_appendf(&out, "`%s`", token->text);
    } else if (token->kind == TK_NUM) {
        sb_append(&out, "number `");
        value_format_number(token->number, &out);
        sb_append_char(&out, '`');
    } else if (token->kind == TK_STR) {
        sb_append(&out, "string");
    } else if (token->kind == TK_EOF) {
        sb_append(&out, "end of input");
    } else {
        sb_appendf(&out, "`%s`", token_text(token->kind));
    }
    return sb_detach(&out, NULL);
}

static int fail(Parser *parser, unsigned line, const char *fmt, ...) {
    if (parser->failed) return 0;
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    char *message = jalloc((size_t)(needed > 0 ? needed : 0) + 1);
    if (needed > 0) vsnprintf(message, (size_t)needed + 1, fmt, args);
    else message[0] = '\0';
    va_end(args);
    free(parser->err->message);
    parser->err->line = line;
    parser->err->message = message;
    parser->failed = 1;
    return 0;
}

static int expect(Parser *parser, TokKind kind, const char *what) {
    if (at(parser, kind)) {
        advance(parser);
        return 1;
    }
    char *found = describe(parser);
    int ok = fail(parser, parse_line(parser), "expected %s, found %s", what,
                  found);
    free(found);
    return ok;
}

static int expect_name(Parser *parser, const char *keyword, char **name,
                       size_t *name_len) {
    unsigned line = parse_line(parser);
    Token token = advance(parser);
    if (token.kind != TK_IDENT) {
        Parser saved = *parser;
        saved.at = parser->at - 1;
        char *found = describe(&saved);
        int ok = fail(parser, line, "expected a name after `%s`, found %s",
                      keyword, found);
        free(found);
        return ok;
    }
    *name = jstrndup(token.text, token.len);
    if (name_len) *name_len = token.len;
    return 1;
}

static Expr *parse_expr(Parser *parser);
static Expr *parse_or(Parser *parser);
static int parse_block(Parser *parser, Stmt ***items, size_t *len);
static Stmt *parse_stmt_forward(Parser *parser);

static void list_push_expr(Expr ***items, size_t *len, Expr *expr) {
    *items = jrealloc(*items, (*len + 1) * sizeof(Expr *));
    (*items)[(*len)++] = expr;
}

static void list_push_field(Field **fields, size_t *len, Field field) {
    *fields = jrealloc(*fields, (*len + 1) * sizeof(Field));
    (*fields)[(*len)++] = field;
}

static void list_push_stmt(Stmt ***items, size_t *len, Stmt *stmt) {
    *items = jrealloc(*items, (*len + 1) * sizeof(Stmt *));
    (*items)[(*len)++] = stmt;
}

static int parse_fields(Parser *parser, Field **fields, size_t *len) {
    if (eat(parser, TK_RBRACE)) return 1;
    for (;;) {
        unsigned line = parse_line(parser);
        Token key = advance(parser);
        if (key.kind != TK_STR && key.kind != TK_IDENT) {
            Parser saved = *parser;
            saved.at = parser->at - 1;
            char *found = describe(&saved);
            int ok = fail(parser, line, "expected a field name, found %s", found);
            free(found);
            return ok;
        }
        char *key_text;
        size_t key_len;
        if (key.kind == TK_STR) {
            key_text = jstrndup(key.text, key.len);
            key_len = key.len;
        } else {
            key_text = jstrndup(key.text, key.len);
            key_len = key.len;
        }
        if (!expect(parser, TK_COLON, "`:` after the field name")) {
            free(key_text);
            return 0;
        }
        Expr *value = parse_expr(parser);
        if (!value) {
            free(key_text);
            return 0;
        }
        list_push_field(fields, len,
                        (Field){key_text, key_len, value});
        if (eat(parser, TK_COMMA)) {
            if (eat(parser, TK_RBRACE)) break;
            continue;
        }
        if (!expect(parser, TK_RBRACE, "`}` after the valitse fields")) return 0;
        break;
    }
    return 1;
}

static Expr *parse_primary(Parser *parser) {
    unsigned line = parse_line(parser);
    Token token = advance(parser);
    switch (token.kind) {
        case TK_NUM: {
            Expr *expr = expr_new(EX_NUM, line);
            expr->u.number = token.number;
            return expr;
        }
        case TK_STR: {
            Expr *expr = expr_new(EX_STR, line);
            expr->u.string.data = jstrndup(token.text, token.len);
            expr->u.string.len = token.len;
            return expr;
        }
        case TK_TRUE:
        case TK_FALSE: {
            Expr *expr = expr_new(EX_BOOL, line);
            expr->u.boolean = token.kind == TK_TRUE;
            return expr;
        }
        case TK_NULL:
            return expr_new(EX_NULL, line);
        case TK_IDENT: {
            char *name = jstrndup(token.text, token.len);
            size_t name_len = token.len;
            if (eat(parser, TK_LPAREN)) {
                Expr *expr = expr_new(EX_CALL, line);
                expr->u.call.name = name;
                if (!eat(parser, TK_RPAREN)) {
                    for (;;) {
                        Expr *arg = parse_expr(parser);
                        if (!arg) return expr;
                        list_push_expr(&expr->u.call.args, &expr->u.call.nargs,
                                       arg);
                        if (eat(parser, TK_COMMA)) continue;
                        if (!expect(parser, TK_RPAREN,
                                    "`)` after the arguments"))
                            return expr;
                        break;
                    }
                }
                return expr;
            }
            Expr *expr = expr_new(EX_IDENT, line);
            expr->u.ident.name = name;
            expr->u.ident.len = name_len;
            return expr;
        }
        case TK_LBRACE: {
            Expr *expr = expr_new(EX_OBJECT, line);
            if (!eat(parser, TK_RBRACE)) {
                for (;;) {
                    unsigned key_line = parse_line(parser);
                    Token key = advance(parser);
                    if (key.kind != TK_STR && key.kind != TK_IDENT) {
                        Parser saved = *parser;
                        saved.at = parser->at - 1;
                        char *found = describe(&saved);
                        fail(parser, key_line,
                             "expected an object key, found %s", found);
                        free(found);
                        return expr;
                    }
                    char *key_text = jstrndup(key.text, key.len);
                    size_t key_len = key.len;
                    if (!expect(parser, TK_COLON,
                                "`:` after the object key")) {
                        free(key_text);
                        return expr;
                    }
                    Expr *value = parse_expr(parser);
                    if (!value) {
                        free(key_text);
                        return expr;
                    }
                    list_push_field(&expr->u.object.fields, &expr->u.object.len,
                                    (Field){key_text, key_len, value});
                    if (eat(parser, TK_COMMA)) {
                        if (eat(parser, TK_RBRACE)) break;
                        continue;
                    }
                    if (!expect(parser, TK_RBRACE,
                                "`}` after the object entries"))
                        return expr;
                    break;
                }
            }
            return expr;
        }
        case TK_LBRACKET: {
            Expr *expr = expr_new(EX_ARRAY, line);
            if (!eat(parser, TK_RBRACKET)) {
                for (;;) {
                    Expr *item = parse_expr(parser);
                    if (!item) return expr;
                    list_push_expr(&expr->u.list.items, &expr->u.list.len, item);
                    if (eat(parser, TK_COMMA)) continue;
                    if (!expect(parser, TK_RBRACKET,
                                "`]` after the array items"))
                        return expr;
                    break;
                }
            }
            return expr;
        }
        case TK_LPAREN: {
            Expr *inner = parse_expr(parser);
            if (!inner) return NULL;
            if (!expect(parser, TK_RPAREN, "`)`")) {
                expr_free(inner);
                return NULL;
            }
            return inner;
        }
        case TK_IF: {
            Expr *cond = parse_or(parser);
            if (!cond) return NULL;
            if (!expect(parser, TK_THEN, "`niin`")) {
                expr_free(cond);
                return NULL;
            }
            Expr *then_expr = parse_expr(parser);
            if (!then_expr) {
                expr_free(cond);
                return NULL;
            }
            if (!expect(parser, TK_ELSE, "`muuten`")) {
                expr_free(cond);
                expr_free(then_expr);
                return NULL;
            }
            Expr *else_expr = parse_expr(parser);
            if (!else_expr) {
                expr_free(cond);
                expr_free(then_expr);
                return NULL;
            }
            Expr *expr = expr_new(EX_IF, line);
            expr->u.if_expr.cond = cond;
            expr->u.if_expr.then_expr = then_expr;
            expr->u.if_expr.else_expr = else_expr;
            return expr;
        }
        default: {
            Parser saved = *parser;
            saved.at = parser->at - 1;
            char *found = describe(&saved);
            fail(parser, line, "unexpected %s where an expression was expected",
                 found);
            free(found);
            return NULL;
        }
    }
}

static Expr *parse_postfix(Parser *parser) {
    Expr *expr = parse_primary(parser);
    if (!expr) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        if (eat(parser, TK_DOT)) {
            Token key = advance(parser);
            if (key.kind != TK_IDENT) {
                Parser saved = *parser;
                saved.at = parser->at - 1;
                char *found = describe(&saved);
                fail(parser, line, "expected a field name after `.`, found %s",
                     found);
                free(found);
                expr_free(expr);
                return NULL;
            }
            Expr *field = expr_new(EX_FIELD, line);
            field->u.field.base = expr;
            field->u.field.key = jstrndup(key.text, key.len);
            field->u.field.key_len = key.len;
            expr = field;
        } else if (eat(parser, TK_LBRACKET)) {
            if (eat(parser, TK_STAR)) {
                if (!expect(parser, TK_RBRACKET, "`]` after `*`")) {
                    expr_free(expr);
                    return NULL;
                }
                Expr *spread = expr_new(EX_SPREAD, line);
                spread->u.spread.base = expr;
                expr = spread;
            } else {
                Expr *index = parse_or(parser);
                if (!index) {
                    expr_free(expr);
                    return NULL;
                }
                if (!expect(parser, TK_RBRACKET, "`]` after the index")) {
                    expr_free(index);
                    expr_free(expr);
                    return NULL;
                }
                Expr *indexed = expr_new(EX_INDEX, line);
                indexed->u.index.base = expr;
                indexed->u.index.index = index;
                expr = indexed;
            }
        } else {
            break;
        }
    }
    return expr;
}

static Expr *parse_unary(Parser *parser) {
    unsigned line = parse_line(parser);
    if (eat(parser, TK_BANG) || eat(parser, TK_MINUS)) {
        int negate = parser->items[parser->at - 1].kind == TK_MINUS;
        Expr *inner = parse_unary(parser);
        if (!inner) return NULL;
        Expr *expr = expr_new(EX_UNARY, line);
        expr->u.unary.op = negate ? UN_NEG : UN_NOT;
        expr->u.unary.inner = inner;
        return expr;
    }
    return parse_postfix(parser);
}

static Expr *binary(BinOp op, Expr *left, Expr *right, unsigned line) {
    Expr *expr = expr_new(EX_BINARY, line);
    expr->u.binary.op = op;
    expr->u.binary.left = left;
    expr->u.binary.right = right;
    return expr;
}

static Expr *parse_multiplicative(Parser *parser) {
    Expr *left = parse_unary(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        BinOp op;
        if (at(parser, TK_STAR)) op = BIN_MUL;
        else if (at(parser, TK_SLASH)) op = BIN_DIV;
        else if (at(parser, TK_PERCENT)) op = BIN_MOD;
        else break;
        advance(parser);
        Expr *right = parse_unary(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(op, left, right, line);
    }
    return left;
}

static Expr *parse_additive(Parser *parser) {
    Expr *left = parse_multiplicative(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        BinOp op;
        if (at(parser, TK_PLUS)) op = BIN_ADD;
        else if (at(parser, TK_MINUS)) op = BIN_SUB;
        else break;
        advance(parser);
        Expr *right = parse_multiplicative(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(op, left, right, line);
    }
    return left;
}

static Expr *parse_comparison(Parser *parser) {
    Expr *left = parse_additive(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        BinOp op;
        if (at(parser, TK_LT)) op = BIN_LT;
        else if (at(parser, TK_LE)) op = BIN_LE;
        else if (at(parser, TK_GT)) op = BIN_GT;
        else if (at(parser, TK_GE)) op = BIN_GE;
        else break;
        advance(parser);
        Expr *right = parse_additive(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(op, left, right, line);
    }
    return left;
}

static Expr *parse_equality(Parser *parser) {
    Expr *left = parse_comparison(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        BinOp op;
        if (at(parser, TK_EQEQ)) op = BIN_EQ;
        else if (at(parser, TK_NOTEQ)) op = BIN_NE;
        else break;
        advance(parser);
        Expr *right = parse_comparison(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(op, left, right, line);
    }
    return left;
}

static Expr *parse_and(Parser *parser) {
    Expr *left = parse_equality(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        if (!eat(parser, TK_ANDAND)) break;
        Expr *right = parse_equality(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(BIN_AND, left, right, line);
    }
    return left;
}

static Expr *parse_or(Parser *parser) {
    Expr *left = parse_and(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        if (!eat(parser, TK_OROR)) break;
        Expr *right = parse_and(parser);
        if (!right) {
            expr_free(left);
            return NULL;
        }
        left = binary(BIN_OR, left, right, line);
    }
    return left;
}

static Expr *parse_expr(Parser *parser) {
    Expr *left = parse_or(parser);
    if (!left) return NULL;
    for (;;) {
        unsigned line = parse_line(parser);
        if (at(parser, TK_WHERE)) {
            advance(parser);
            Expr *cond = parse_or(parser);
            if (!cond) {
                expr_free(left);
                return NULL;
            }
            Expr *where = expr_new(EX_WHERE, line);
            where->u.where.base = left;
            where->u.where.cond = cond;
            left = where;
        } else if (at(parser, TK_SELECT)) {
            advance(parser);
            if (!expect(parser, TK_LBRACE, "`{` after `valitse`")) {
                expr_free(left);
                return NULL;
            }
            Expr *select = expr_new(EX_SELECT, line);
            select->u.select.base = left;
            if (!parse_fields(parser, &select->u.select.fields,
                              &select->u.select.len)) {
                expr_free(select);
                return NULL;
            }
            left = select;
        } else if (at(parser, TK_MAP)) {
            advance(parser);
            Expr *body = parse_or(parser);
            if (!body) {
                expr_free(left);
                return NULL;
            }
            Expr *map = expr_new(EX_MAP, line);
            map->u.map.base = left;
            map->u.map.body = body;
            left = map;
        } else {
            break;
        }
    }
    return left;
}

static int parse_block(Parser *parser, Stmt ***items, size_t *len) {
    if (!expect(parser, TK_LBRACE, "`{` to open a block")) return 0;
    for (;;) {
        if (at(parser, TK_RBRACE)) {
            advance(parser);
            return 1;
        }
        if (at(parser, TK_EOF)) {
            fail(parser, parse_line(parser),
                 "unexpected end of input inside a block (missing `}`)");
            return 0;
        }
        if (eat(parser, TK_SEMI)) continue;
        Stmt *stmt = parse_stmt_forward(parser);
        if (!stmt || parser->failed) {
            stmt_free(stmt);
            return 0;
        }
        list_push_stmt(items, len, stmt);
        eat(parser, TK_SEMI);
    }
}

static int parse_if_stmt(Parser *parser, unsigned line, Stmt **out) {
    Expr *cond = parse_or(parser);
    if (!cond) return 0;
    if (at(parser, TK_LBRACE)) {
        Stmt **then_items = NULL;
        size_t then_len = 0;
        if (!parse_block(parser, &then_items, &then_len)) {
            expr_free(cond);
            stmt_list_free(then_items, then_len);
            return 0;
        }
        Stmt **else_items = NULL;
        size_t else_len = 0;
        if (eat(parser, TK_ELSE)) {
            if (at(parser, TK_IF)) {
                unsigned nested_line = parse_line(parser);
                advance(parser);
                Stmt *nested = NULL;
                if (!parse_if_stmt(parser, nested_line, &nested)) {
                    expr_free(cond);
                    stmt_list_free(then_items, then_len);
                    return 0;
                }
                list_push_stmt(&else_items, &else_len, nested);
            } else if (!parse_block(parser, &else_items, &else_len)) {
                expr_free(cond);
                stmt_list_free(then_items, then_len);
                return 0;
            }
        }
        Stmt *stmt = stmt_new(ST_IF, line);
        stmt->u.ifs.cond = cond;
        stmt->u.ifs.then_items = then_items;
        stmt->u.ifs.then_len = then_len;
        stmt->u.ifs.else_items = else_items;
        stmt->u.ifs.else_len = else_len;
        *out = stmt;
        return 1;
    }
    if (!expect(parser, TK_THEN, "`niin` or `{` after the jos condition")) {
        expr_free(cond);
        return 0;
    }
    Expr *then_expr = parse_expr(parser);
    if (!then_expr) {
        expr_free(cond);
        return 0;
    }
    if (!expect(parser, TK_ELSE, "`muuten` after the niin branch")) {
        expr_free(cond);
        expr_free(then_expr);
        return 0;
    }
    Expr *else_expr = parse_expr(parser);
    if (!else_expr) {
        expr_free(cond);
        expr_free(then_expr);
        return 0;
    }
    Expr *if_expr = expr_new(EX_IF, line);
    if_expr->u.if_expr.cond = cond;
    if_expr->u.if_expr.then_expr = then_expr;
    if_expr->u.if_expr.else_expr = else_expr;
    Stmt *stmt = stmt_new(ST_EVALUATE, line);
    stmt->u.output.value = if_expr;
    *out = stmt;
    return 1;
}

static Stmt *parse_stmt_forward(Parser *parser) {
    unsigned line = parse_line(parser);
    Token *token = peek(parser);
    switch (token->kind) {
        case TK_LET:
        case TK_SET: {
            int is_let = token->kind == TK_LET;
            advance(parser);
            char *name = NULL;
            size_t name_len = 0;
            if (!expect_name(parser, is_let ? "anna" : "aseta", &name,
                             &name_len))
                return NULL;
            (void)name_len;
            if (!expect(parser, TK_ASSIGN,
                        is_let ? "`=` after the anna name"
                               : "`=` after the aseta name")) {
                free(name);
                return NULL;
            }
            Expr *value = parse_expr(parser);
            if (!value) {
                free(name);
                return NULL;
            }
            Stmt *stmt = stmt_new(is_let ? ST_LET : ST_SET, line);
            stmt->u.binding.name = name;
            stmt->u.binding.value = value;
            return stmt;
        }
        case TK_SHOW:
        case TK_PRINT: {
            int is_show = token->kind == TK_SHOW;
            advance(parser);
            Expr *value = parse_expr(parser);
            if (!value) return NULL;
            Stmt *stmt = stmt_new(is_show ? ST_SHOW : ST_PRINT, line);
            stmt->u.output.value = value;
            return stmt;
        }
        case TK_IF: {
            advance(parser);
            Stmt *stmt = NULL;
            if (!parse_if_stmt(parser, line, &stmt)) return NULL;
            return stmt;
        }
        case TK_WHILE: {
            advance(parser);
            Expr *cond = parse_or(parser);
            if (!cond) return NULL;
            Stmt **body = NULL;
            size_t body_len = 0;
            if (!parse_block(parser, &body, &body_len)) {
                expr_free(cond);
                stmt_list_free(body, body_len);
                return NULL;
            }
            Stmt *stmt = stmt_new(ST_WHILE, line);
            stmt->u.while_loop.cond = cond;
            stmt->u.while_loop.body = body;
            stmt->u.while_loop.len = body_len;
            return stmt;
        }
        case TK_FN: {
            advance(parser);
            char *name = NULL;
            size_t name_len = 0;
            if (!expect_name(parser, "funktio", &name, &name_len)) return NULL;
            (void)name_len;
            if (!expect(parser, TK_LPAREN, "`(` after the funktio name")) {
                free(name);
                return NULL;
            }
            char **params = NULL;
            size_t nparams = 0;
            if (!eat(parser, TK_RPAREN)) {
                for (;;) {
                    unsigned param_line = parse_line(parser);
                    Token param = advance(parser);
                    if (param.kind != TK_IDENT) {
                        Parser saved = *parser;
                        saved.at = parser->at - 1;
                        char *found = describe(&saved);
                        fail(parser, param_line,
                             "expected a parameter name, found %s", found);
                        free(found);
                        free(name);
                        for (size_t i = 0; i < nparams; i++) free(params[i]);
                        free(params);
                        return NULL;
                    }
                    params = jrealloc(params, (nparams + 1) * sizeof(char *));
                    params[nparams++] = jstrndup(param.text, param.len);
                    if (eat(parser, TK_COMMA)) continue;
                    if (!expect(parser, TK_RPAREN,
                                "`)` after the parameters")) {
                        free(name);
                        for (size_t i = 0; i < nparams; i++) free(params[i]);
                        free(params);
                        return NULL;
                    }
                    break;
                }
            }
            Stmt **body = NULL;
            size_t body_len = 0;
            if (!parse_block(parser, &body, &body_len)) {
                free(name);
                for (size_t i = 0; i < nparams; i++) free(params[i]);
                free(params);
                stmt_list_free(body, body_len);
                return NULL;
            }
            Stmt *stmt = stmt_new(ST_FN, line);
            stmt->u.fn.name = name;
            stmt->u.fn.params = params;
            stmt->u.fn.nparams = nparams;
            stmt->u.fn.body = body;
            stmt->u.fn.len = body_len;
            return stmt;
        }
        case TK_RETURN: {
            advance(parser);
            Expr *value = NULL;
            if (!at(parser, TK_SEMI) && !at(parser, TK_RBRACE) &&
                !at(parser, TK_EOF)) {
                value = parse_expr(parser);
                if (!value) return NULL;
            }
            Stmt *stmt = stmt_new(ST_RETURN, line);
            stmt->u.ret.value = value;
            return stmt;
        }
        default: {
            char *found = describe(parser);
            fail(parser, line,
                 "expected `anna`, `aseta`, `näytä`, `tulosta`, `jos`, `kun`, "
                 "`funktio` or `palauta`, found %s",
                 found);
            free(found);
            return NULL;
        }
    }
}

static Program *parse_program(Tokens *tokens, JunErr *err) {
    Parser parser = {tokens->items, tokens->len, 0, err, 0};
    Program *program = jalloc(sizeof *program);
    program->items = NULL;
    program->len = 0;
    for (;;) {
        if (at(&parser, TK_EOF)) break;
        if (eat(&parser, TK_SEMI)) continue;
        Stmt *stmt = parse_stmt_forward(&parser);
        if (!stmt || parser.failed) {
            stmt_free(stmt);
            program_free(program);
            return NULL;
        }
        list_push_stmt(&program->items, &program->len, stmt);
        eat(&parser, TK_SEMI);
    }
    return program;
}

Program *frontend_parse(const char *source, size_t len, JunErr *err) {
    Tokens tokens = {NULL, 0, 0};
    if (!lex_tokens(source, len, &tokens, err)) {
        tokens_free(&tokens);
        return NULL;
    }
    Program *program = parse_program(&tokens, err);
    tokens_free(&tokens);
    return program;
}

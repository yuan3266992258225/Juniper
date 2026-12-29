#include "gfx.h"
#include "ui.h"
#include "embedded.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BROWSER_W 1020
#define BROWSER_H 700

typedef enum { MODE_NORMAL, MODE_EDIT, MODE_HELP } BrowserMode;

typedef struct {
    double desk[3];
    double ink[3];
    double charcoal[3];
    double muted[3];
    double cream[3];
    double cream_soft[3];
    double paper[3];
    double sage[3];
    double sage_deep[3];
    double sage_pale[3];
    double line[3];
    double berry[3];
    double console_ink[3];
    double console_dim[3];
    double console_line[3];
} Colors;

typedef struct {
    double x, y, w, h;
} Rect;

typedef struct {
    char *text;
} TextLine;

typedef struct {
    UiCatalog catalog;
    UiState state;
    SceneNode *scene;
    StrBuf input;
    StrBuf edit;
    BrowserMode mode;
    int quit;
} BrowserSession;

static int cp_is_space(unsigned cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' ||
           cp == '\v' || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

static size_t text_line_count(const char *text, size_t len) {
    if (len == 0) return 0;
    size_t count = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') count++;
    }
    if (text[len - 1] != '\n') count++;
    return count;
}

static size_t c_line_count(const char *text) {
    return text ? text_line_count(text, strlen(text)) : 0;
}

static size_t split_lines(const char *text, size_t len, TextLine **out) {
    *out = NULL;
    if (len == 0) return 0;
    TextLine *lines = NULL;
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || text[i] == '\n') {
            if (i == len && start == len) break;
            size_t end = i;
            if (end > start && text[end - 1] == '\r') end--;
            lines = jrealloc(lines, (count + 1) * sizeof(TextLine));
            lines[count++].text = jstrndup(text + start, end - start);
            start = i + 1;
            if (i == len) break;
        }
    }
    *out = lines;
    return count;
}

static void free_lines(TextLine *lines, size_t count) {
    for (size_t i = 0; i < count; i++) free(lines[i].text);
    free(lines);
}

static int parse_hex_tone(const char *hex, double rgb[3]) {
    if (!hex) return 0;
    if (*hex == '#') hex++;
    if (strlen(hex) != 6) return 0;
    for (int i = 0; i < 6; i++) {
        if (!isxdigit((unsigned char)hex[i])) return 0;
    }
    char part[3] = {0};
    for (int i = 0; i < 3; i++) {
        part[0] = hex[i * 2];
        part[1] = hex[i * 2 + 1];
        rgb[i] = (double)strtoul(part, NULL, 16) / 255.0;
    }
    return 1;
}

static SceneNode *scene_palette(SceneNode *scene) {
    for (size_t i = 0; i < scene->nchildren; i++) {
        if (strcmp(scene->children[i]->kind, "paletti") == 0)
            return scene->children[i];
    }
    return NULL;
}

static void ui_color(SceneNode *scene, const char *name, double rgb[3]) {
    SceneNode *palette = scene_palette(scene);
    if (palette) {
        for (size_t i = 0; i < palette->nprops; i++) {
            Prop *prop = &palette->props[i];
            if (strcmp(prop->key, name) == 0 && prop->type == PROP_COLOR &&
                parse_hex_tone(prop->text, rgb)) {
                return;
            }
        }
    }
    rgb[0] = rgb[1] = rgb[2] = 0.0;
}

static void load_colors(SceneNode *scene, Colors *c) {
    ui_color(scene, "työpöytä", c->desk);
    ui_color(scene, "muste", c->ink);
    ui_color(scene, "hiili", c->charcoal);
    ui_color(scene, "hillitty", c->muted);
    ui_color(scene, "kerma", c->cream);
    ui_color(scene, "kermaPehmeä", c->cream_soft);
    ui_color(scene, "paperi", c->paper);
    ui_color(scene, "salvia", c->sage);
    ui_color(scene, "salviaTumma", c->sage_deep);
    ui_color(scene, "salviaKalpea", c->sage_pale);
    ui_color(scene, "viiva", c->line);
    ui_color(scene, "marja", c->berry);
    ui_color(scene, "konsoliMuste", c->console_ink);
    ui_color(scene, "konsoliPehmeä", c->console_dim);
    ui_color(scene, "konsoliViiva", c->console_line);
}

static Prop *node_prop(SceneNode *node, const char *key) {
    return scene_prop_ptr(node, key);
}

static Prop *node_string_prop(SceneNode *node, const char *key) {
    Prop *prop = node_prop(node, key);
    if (prop && (prop->type == PROP_STRING || prop->type == PROP_WORD))
        return prop;
    return NULL;
}

static int node_number(SceneNode *node, const char *key, double *out) {
    Prop *prop = node_prop(node, key);
    if (prop && prop->type == PROP_NUMBER) {
        *out = prop->number;
        return 1;
    }
    return 0;
}

static double scene_dimension(SceneNode *node, const char *key, double base,
                              double fallback) {
    Prop *prop = node_prop(node, key);
    if (!prop) return fallback;
    if (prop->type == PROP_NUMBER) return prop->number;
    if (prop->type == PROP_PERCENT) return base * prop->number / 100.0;
    return fallback;
}

static Rect scene_rect(SceneNode *node, Rect parent) {
    Rect rect;
    rect.x = parent.x + scene_dimension(node, "sarake", parent.w, 0.0);
    rect.y = parent.y + scene_dimension(node, "rivi", parent.h, 0.0);
    rect.w = scene_dimension(node, "leveys", parent.w, parent.w);
    rect.h = scene_dimension(node, "korkeus", parent.h, 0.0);
    return rect;
}

static int scene_color(SceneNode *scene, SceneNode *node, const char *key,
                       double rgb[3]) {
    Prop *prop = node_prop(node, key);
    if (!prop) return 0;
    if (prop->type == PROP_COLOR) return parse_hex_tone(prop->text, rgb);
    if (prop->type == PROP_COLOR_REF) {
        ui_color(scene, prop->text ? prop->text : "", rgb);
        return 1;
    }
    return 0;
}

static char *clip_text(const Canvas *canvas, double size, const char *text,
                       double max_width) {
    if (canvas_text_width(canvas, size, text) <= max_width)
        return jstrdup(text);
    size_t len = strlen(text);
    size_t cut = len;
    while (cut > 0) {
        cut = utf8_prev(text, cut);
        StrBuf candidate;
        sb_init(&candidate);
        sb_append_n(&candidate, text, cut);
        sb_append(&candidate, "…");
        if (canvas_text_width(canvas, size, candidate.data) <= max_width)
            return sb_detach(&candidate, NULL);
        sb_free(&candidate);
    }
    return jstrdup("");
}

static void draw_panel(Canvas *canvas, Rect rect, const char *title,
                       const double fill[3], const double border[3],
                       const double accent[3]) {
    canvas_rounded(canvas, rect.x, rect.y, rect.w, rect.h, 10.0, fill, border);
    canvas_text_bold(canvas, rect.x + 16.0, rect.y + 13.0, 11.5, accent,
                     title);
    canvas_line(canvas, rect.x + 14.0, rect.y + 33.0, rect.x + rect.w - 14.0,
                rect.y + 33.0, border);
}

typedef enum {
    CODE_SPACE,
    CODE_COMMENT,
    CODE_STRING,
    CODE_KEYWORD,
    CODE_BUILTIN,
    CODE_NUMBER,
    CODE_PLAIN
} CodeTokKind;

static const char *const CODE_KEYWORDS[] = {
    "anna", "aseta", "näytä", "tulosta", "missä", "valitse", "kartta",
    "jos", "niin", "muuten", "kun", "funktio", "palauta", "tosi",
    "epätosi", "tyhjä", "se"};
static const char *const CODE_BUILTINS[] = {
    "pituus", "teksti", "tyyppi", "avaimet", "arvot", "sisältää", "jäsennä",
    "lue_tiedosto", "summa", "keskiarvo", "pienin", "suurin"};

static int in_string_list(const char *word, const char *const *items,
                          size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(word, items[i]) == 0) return 1;
    }
    return 0;
}

static void draw_code_line(Canvas *canvas, double x, double y, double max_w,
                           const char *line, const Colors *c) {
    if (!line) return;
    double limit = x + max_w;
    size_t len = strlen(line);
    size_t skip = 0;
    while (skip < len) {
        unsigned cp;
        size_t used = utf8_decode(line, len, skip, &cp);
        if (!cp_is_space(cp)) break;
        skip += used;
    }
    if (skip < len && line[skip] == '#') {
        canvas_text_fit(canvas, x, y, 11.5, c->sage, line, max_w);
        return;
    }
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(line, len, at, &cp);
        size_t start = at;
        CodeTokKind kind;
        if (cp == '#') {
            at = len;
            kind = CODE_COMMENT;
        } else if (cp_is_space(cp)) {
            while (at < len) {
                size_t take = utf8_decode(line, len, at, &cp);
                if (!cp_is_space(cp)) break;
                at += take;
            }
            kind = CODE_SPACE;
        } else if (cp == '"') {
            at += used;
            while (at < len) {
                size_t take = utf8_decode(line, len, at, &cp);
                at += take;
                if (cp == '\\' && at < len) {
                    at += utf8_decode(line, len, at, &cp);
                    continue;
                }
                if (cp == '"') break;
            }
            kind = CODE_STRING;
        } else if (utf8_ident_start(cp) || cp == '_') {
            while (at < len) {
                size_t take = utf8_decode(line, len, at, &cp);
                if (!(utf8_ident_continue(cp) || cp == '_')) break;
                at += take;
            }
            kind = CODE_PLAIN;
            char *word = jstrndup(line + start, at - start);
            if (in_string_list(word, CODE_KEYWORDS,
                               sizeof CODE_KEYWORDS / sizeof CODE_KEYWORDS[0]))
                kind = CODE_KEYWORD;
            else if (in_string_list(word, CODE_BUILTINS,
                                    sizeof CODE_BUILTINS /
                                        sizeof CODE_BUILTINS[0]))
                kind = CODE_BUILTIN;
            free(word);
        } else if (cp >= '0' && cp <= '9') {
            while (at < len) {
                size_t take = utf8_decode(line, len, at, &cp);
                if (!((cp >= '0' && cp <= '9') || cp == '.')) break;
                at += take;
            }
            kind = CODE_NUMBER;
        } else {
            at += used;
            kind = CODE_PLAIN;
        }
        const double *color = c->ink;
        switch (kind) {
            case CODE_COMMENT: color = c->sage; break;
            case CODE_STRING: color = c->berry; break;
            case CODE_KEYWORD: color = c->sage_deep; break;
            case CODE_BUILTIN: color = c->berry; break;
            case CODE_NUMBER: color = c->muted; break;
            default: color = c->ink; break;
        }
        char *text = jstrndup(line + start, at - start);
        double width = canvas_text_width(canvas, 11.5, text);
        if (x + width > limit) {
            canvas_text_fit(canvas, x, y, 11.5, color, text, limit - x);
            free(text);
            return;
        }
        if (kind != CODE_SPACE) canvas_text(canvas, x, y, 11.5, color, text);
        x += width;
        free(text);
    }
}

static void draw_source(Canvas *canvas, const Colors *c,
                        const UiCatalog *catalog, const UiState *state,
                        Rect rect) {
    size_t stored = c_line_count(state->source);
    StrBuf title;
    sb_init(&title);
    if (state->selected >= 0 &&
        (size_t)state->selected < catalog->count) {
        sb_appendf(&title, "Lähde · %s · %zu riviä",
                   catalog->items[state->selected].name, stored);
    } else {
        sb_appendf(&title, "Lähde · oma · %zu riviä", stored);
    }
    draw_panel(canvas, rect, title.data, c->paper, c->line, c->sage_deep);
    sb_free(&title);

    TextLine *lines = NULL;
    size_t count = split_lines(state->source, strlen(state->source), &lines);
    double row = 17.0;
    double top = rect.y + 41.0;
    int rows = (int)floor((rect.h - 50.0) / row);
    if (rows < 1) rows = 1;
    size_t digits = 2;
    size_t value = count;
    size_t natural = 1;
    while (value >= 10) {
        natural++;
        value /= 10;
    }
    if (natural > digits) digits = natural;
    double gutter = rect.x + 18.0 + (double)digits * 7.0 + 10.0;
    double code_x = gutter + 10.0;
    double max_w = rect.x + rect.w - code_x - 14.0;
    if (count == 0) {
        canvas_text(canvas, code_x, top, 12.0, c->muted,
                    "(tyhjä lähde — kirjoita `muokkaa`)");
        free_lines(lines, count);
        return;
    }
    size_t shown = count < (size_t)rows
                       ? count
                       : (size_t)rows - (count > (size_t)rows ? 1 : 0);
    for (size_t index = 0; index < shown; index++) {
        double y = top + (double)index * row;
        StrBuf number;
        sb_init(&number);
        sb_appendf(&number, "%*zu", (int)digits, index + 1);
        canvas_text(canvas, rect.x + 18.0, y, 10.5, c->muted, number.data);
        sb_free(&number);
        canvas_line(canvas, gutter, y - 2.0, gutter, y + 12.0, c->line);
        draw_code_line(canvas, code_x, y, max_w, lines[index].text, c);
    }
    if (shown < count) {
        StrBuf more;
        sb_init(&more);
        sb_appendf(&more, "… %zu riviä", count);
        canvas_text_fit(canvas, rect.x + 18.0, rect.y + rect.h - 18.0, 10.5,
                        c->muted, more.data, rect.w - 36.0);
        sb_free(&more);
    }
    free_lines(lines, count);
}

static void draw_output(Canvas *canvas, const Colors *c, const UiState *state,
                        Rect rect) {
    StrBuf title;
    sb_init(&title);
    sb_appendf(&title, "Tuloste · %s",
               state->error ? "virhe" : state->status);
    draw_panel(canvas, rect, title.data, c->charcoal, c->console_line,
               c->console_dim);
    sb_free(&title);
    double row = 16.0;
    double top = rect.y + 42.0;
    int rows = (int)floor((rect.h - 50.0) / row);
    if (rows < 1) rows = 1;
    double width = rect.w - 36.0;
    const double *color = state->error ? c->berry : c->console_ink;
    TextLine *lines = NULL;
    size_t count = split_lines(state->output, strlen(state->output), &lines);
    if (count == 0) {
        canvas_text_fit(canvas, rect.x + 18.0, top, 12.0, c->console_dim,
                        "// Aja `suorita` nähdäksesi tulosteen.", width);
        free_lines(lines, count);
        return;
    }
    size_t shown = count < (size_t)rows ? count : (size_t)rows;
    for (size_t index = 0; index < shown; index++) {
        canvas_text_fit(canvas, rect.x + 18.0, top + (double)index * row, 12.0,
                        color, lines[index].text, width);
    }
    if (count > (size_t)rows) {
        StrBuf more;
        sb_init(&more);
        sb_appendf(&more, "… %zu riviä", count);
        canvas_text_fit(canvas, rect.x + 18.0, rect.y + rect.h - 17.0, 10.5,
                        c->console_dim, more.data, width);
        sb_free(&more);
    }
    free_lines(lines, count);
}

static void draw_examples(Canvas *canvas, const Colors *c,
                          const UiCatalog *catalog, const UiState *state,
                          Rect rect) {
    StrBuf title;
    sb_init(&title);
    sb_appendf(&title, "Esimerkit · %zu", catalog->count);
    draw_panel(canvas, rect, title.data, c->cream_soft, c->line, c->sage_deep);
    sb_free(&title);
    int columns = rect.w >= 320.0 ? 3 : 2;
    double cell_w = (rect.w - 28.0) / (double)columns;
    double cell_h = 18.0;
    double top = rect.y + 36.0;
    double reserve = 15.0;
    int rows = (int)floor((rect.h - 39.0 - reserve) / cell_h);
    if (rows < 1) rows = 1;
    size_t per_page = (size_t)columns * (size_t)rows;
    for (size_t index = 0; index < catalog->count && index < per_page;
         index++) {
        int column = (int)(index % (size_t)columns);
        int row = (int)(index / (size_t)columns);
        double x = rect.x + 13.0 + (double)column * cell_w;
        double y = top + (double)row * cell_h;
        double w = cell_w - 7.0;
        int active = state->selected == (int)index;
        if (active) {
            canvas_rounded(canvas, x - 4.0, y - 3.0, w + 5.0, cell_h - 1.0, 5.0,
                           c->sage, NULL);
        }
        const double *fg = active ? c->paper : c->ink;
        const double *dim = active ? c->sage_pale : c->muted;
        UiExample *example = &catalog->items[index];
        double number_w = canvas_text_width(canvas, 10.0, example->id) + 7.0;
        char *name = clip_text(canvas, 10.0, example->name, w - number_w);
        canvas_text(canvas, x, y, 10.0, dim, example->id);
        canvas_text(canvas, x + number_w, y, 10.0, fg, name);
        free(name);
        if (w > 150.0) {
            StrBuf count_text;
            sb_init(&count_text);
            sb_appendf(&count_text, "%zu r", c_line_count(example->source));
            double count_w = canvas_text_width(canvas, 8.5, count_text.data);
            canvas_text(canvas, x + w - count_w, y + 1.0, 8.5, dim,
                        count_text.data);
            sb_free(&count_text);
        }
    }
    const char *blurb = "oma lähde · muokkaa avaa editorin";
    if (state->selected >= 0 && (size_t)state->selected < catalog->count)
        blurb = catalog->items[state->selected].blurb;
    canvas_text_fit(canvas, rect.x + 14.0, rect.y + rect.h - 16.0, 9.0,
                    c->muted, blurb, rect.w - 28.0);
}

typedef struct {
    const char *label;
    const char *items[16];
    size_t count;
} ChipGroupLocal;

static void draw_chips(Canvas *canvas, const Colors *c, Rect rect) {
    draw_panel(canvas, rect, "Sanasto · syntaksi", c->cream_soft, c->line,
               c->sage_deep);
    ChipGroupLocal groups[4] = {
        {"Komennot",
         {"suorita", "esimerkki N", "tyhjennä", "apua", "muokkaa", "lopeta"},
         6},
        {"Kyselyt", {"missä", "valitse", "kartta", "[*]", "se"}, 5},
        {"Sisäänrakennetut",
         {"pituus", "teksti", "tyyppi", "avaimet", "arvot", "sisältää",
          "jäsennä", "lue_tiedosto", "summa", "keskiarvo", "pienin", "suurin"},
         12},
        {"Sanat",
         {"anna", "aseta", "näytä", "tulosta", "jos", "niin", "muuten",
          "kun", "funktio", "palauta", "tosi", "epätosi", "tyhjä"},
         13},
    };
    int split = 2;
    double gap = 10.0;
    double column_w = (rect.w - 28.0 - gap) / 2.0;
    for (int column = 0; column < 2; column++) {
        double x0 = rect.x + 14.0 + (double)column * (column_w + gap);
        double limit = rect.y + rect.h - 7.0;
        double y = rect.y + 41.0;
        int first = column == 0 ? 0 : split;
        int last = column == 0 ? split : 4;
        for (int group = first; group < last; group++) {
            if (y + 15.0 > limit) break;
            canvas_text(canvas, x0, y, 9.0, c->berry, groups[group].label);
            y += 13.0;
            double x = x0;
            int row_open = 0, stopped = 0;
            for (size_t i = 0; i < groups[group].count; i++) {
                const char *item = groups[group].items[i];
                double chip_w = canvas_text_width(canvas, 9.0, item) + 12.0;
                if (x + chip_w > x0 + column_w) {
                    y += 15.0;
                    x = x0;
                    row_open = 0;
                    if (y + 13.0 > limit) {
                        stopped = 1;
                        break;
                    }
                }
                canvas_rounded(canvas, x, y - 2.0, chip_w, 14.0, 4.0,
                               c->sage_pale, NULL);
                canvas_text(canvas, x + 6.0, y, 9.0, c->ink, item);
                x += chip_w + 5.0;
                row_open = 1;
            }
            if (row_open) y += 17.0;
            y += 5.0;
            if (stopped) break;
        }
    }
}

static void draw_command_line(Canvas *canvas, const Colors *c,
                              const SceneNode *node, Rect rect,
                              const char *input, BrowserMode mode) {
    Prop *prompt_prop = node_string_prop((SceneNode *)node, "teksti");
    const char *prompt = prompt_prop && prompt_prop->text ? prompt_prop->text
                                                          : "juniper>";
    double prompt_w = canvas_text_width(canvas, 12.5, prompt);
    canvas_rounded(canvas, rect.x, rect.y, rect.w, rect.h, 9.0, c->paper,
                   c->line);
    canvas_text_bold(canvas, rect.x + 12.0, rect.y + 7.0, 12.5, c->sage_deep,
                     prompt);
    double text_x = rect.x + 12.0 + prompt_w + 10.0;
    double text_max = rect.x + rect.w - text_x - 12.0;
    if (mode == MODE_NORMAL) {
        canvas_text_fit(canvas, text_x, rect.y + 7.0, 12.5, c->ink, input,
                        text_max);
        double caret_x = text_x + canvas_text_width(canvas, 12.5, input) + 1.0;
        canvas_fill(canvas, caret_x, rect.y + 6.0, 1.5, 16.0, c->sage);
    } else if (mode == MODE_HELP) {
        canvas_text_fit(canvas, text_x, rect.y + 7.0, 12.5, c->muted,
                        "(ohje auki · Esc sulkee)", text_max);
    } else {
        canvas_text_fit(canvas, text_x, rect.y + 7.0, 12.5, c->muted,
                        "(muokkaustila · Esc tallentaa)", text_max);
    }
}

static void draw_status_bar(Canvas *canvas, const Colors *c,
                            const UiCatalog *catalog, const SceneNode *node,
                            Rect rect, const UiState *state) {
    canvas_fill(canvas, rect.x, rect.y, rect.w, rect.h, c->sage_deep);
    Prop *foot_prop = node_string_prop((SceneNode *)node, "teksti");
    const char *foot = foot_prop && foot_prop->text ? foot_prop->text : UI_FOOT;
    canvas_text(canvas, rect.x + 16.0, rect.y + 6.5, 10.5, c->cream, foot);
    double foot_w = canvas_text_width(canvas, 10.5, foot);
    const char *example = "oma lähde";
    if (state->selected >= 0 && (size_t)state->selected < catalog->count)
        example = catalog->items[state->selected].name;
    StrBuf center;
    sb_init(&center);
    sb_appendf(&center, "%s · %zu riviä · %s", state->status,
               c_line_count(state->source), example);
    canvas_text_fit(canvas, rect.x + foot_w + 32.0, rect.y + 6.5, 10.5,
                    c->cream, center.data, rect.w * 0.40);
    sb_free(&center);
    const char *message = state->message;
    if (!message || !*message) {
        Prop *hint = node_string_prop((SceneNode *)node, "vihje");
        message = hint && hint->text ? hint->text : UI_HINT;
    }
    double message_w = canvas_text_width(canvas, 10.5, message) + 2.0;
    if (message_w > rect.w * 0.36) message_w = rect.w * 0.36;
    canvas_text_fit(canvas, rect.x + rect.w - message_w - 16.0, rect.y + 6.5,
                    10.5, c->sage_pale, message, message_w);
}

static void draw_help(Canvas *canvas, const Colors *c) {
    static const char *const labels[] = {
        "suorita", "esimerkki N", "tyhjennä", "apua", "muokkaa", "lopeta",
        "anna / aseta", "näytä / tulosta", "missä / valitse / kartta",
        "funktio / palauta", "jos / kun", "Ctrl-Q"};
    static const char *const texts[] = {
        "ajaa nykyisen lähteen ja päivittää Tulosteen",
        "lataa esimerkin 1–6 ja ajaa sen",
        "tyhjentää lähteen, tulosteen ja valinnan",
        "avaa tämän ohjeen",
        "monirivinen lähde-editori, Esc tallentaa",
        "sulkee selaimen",
        "sido tai päivitä muuttuja",
        "kirjoita arvo Tuloste-paneeliin",
        "suodata, projisoi ja muunna taulukoita",
        "nimeä funktio ja palauta arvo",
        "haarautuminen ja silmukka",
        "sulkee ikkunan (myös sulkemisnappi)"};
    double w = (double)canvas->w, h = (double)canvas->h;
    canvas_fill(canvas, 0.0, 0.0, w, h, c->desk);
    double edge = fmax(w * 0.16, 60.0);
    Rect r = {edge, 70.0, w - 2.0 * edge, h - 140.0};
    canvas_rounded(canvas, r.x, r.y, r.w, r.h, 14.0, c->cream_soft, c->line);
    canvas_text_bold(canvas, r.x + 24.0, r.y + 18.0, 15.0, c->sage_deep,
                     "Apua · Juniper Grove");
    canvas_line(canvas, r.x + 20.0, r.y + 48.0, r.x + r.w - 20.0, r.y + 48.0,
                c->line);
    canvas_text_fit(canvas, r.x + 24.0, r.y + 54.0, 10.5, c->muted,
                    "Kirjoita komento alariville ja paina Enter. Esc sulkee tämän ohjeen.",
                    r.w - 48.0);
    double y = r.y + 82.0;
    size_t entries = sizeof(labels) / sizeof(labels[0]);
    for (size_t i = 0; i < entries; i++) {
        if (y > r.y + r.h - 34.0) break;
        double label_w = 132.0;
        canvas_rounded(canvas, r.x + 24.0, y - 3.0, label_w, 22.0, 6.0,
                       c->sage_pale, NULL);
        char *label = clip_text(canvas, 11.0, labels[i], label_w - 20.0);
        canvas_text(canvas, r.x + 34.0, y + 1.0, 11.0, c->sage_deep, label);
        free(label);
        canvas_text_fit(canvas, r.x + 24.0 + label_w + 14.0, y + 1.0, 11.5,
                        c->ink, texts[i], r.w - label_w - 76.0);
        y += 29.0;
    }
    canvas_text_fit(canvas, r.x + 24.0, r.y + r.h - 26.0, 10.5, c->muted,
                    "Esc / Enter = sulje · Ctrl-Q = poistu · `muokkaa` avaa lähde-editorin",
                    r.w - 48.0);
}

static void draw_editor(Canvas *canvas, const Colors *c, const char *edit) {
    double w = (double)canvas->w, h = (double)canvas->h;
    canvas_fill(canvas, 0.0, 0.0, w, h, c->desk);
    Rect r = {70.0, 80.0, w - 140.0, h - 160.0};
    canvas_rounded(canvas, r.x, r.y, r.w, r.h, 12.0, c->paper, c->line);
    canvas_text_bold(canvas, r.x + 20.0, r.y + 16.0, 14.0, c->sage_deep,
                     "Muokkaustila · Esc tallentaa ja ajaa");
    canvas_line(canvas, r.x + 16.0, r.y + 44.0, r.x + r.w - 16.0, r.y + 44.0,
                c->line);
    TextLine *lines = NULL;
    size_t count = split_lines(edit, strlen(edit), &lines);
    double y = r.y + 56.0;
    for (size_t i = 0; i < count; i++) {
        if (y > r.y + r.h - 22.0) break;
        StrBuf number;
        sb_init(&number);
        sb_appendf(&number, "%3zu", i + 1);
        canvas_text(canvas, r.x + 20.0, y, 10.5, c->muted, number.data);
        sb_free(&number);
        draw_code_line(canvas, r.x + 56.0, y, r.w - 80.0, lines[i].text,
                       c);
        y += 17.0;
    }
    free_lines(lines, count);
    canvas_text_fit(canvas, r.x + 20.0, r.y + r.h - 24.0, 10.5, c->muted,
                    "Enter = uusi rivi · Backspace = poista · Esc = tallenna ja aja",
                    r.w - 40.0);
}

static void paint_scene_node(Canvas *canvas, SceneNode *scene, const Colors *c,
                             SceneNode *node, Rect parent,
                             const UiCatalog *catalog, const UiState *state,
                             const char *input, BrowserMode mode) {
    Rect rect = scene_rect(node, parent);
    if (strcmp(node->kind, "pinta") == 0) {
        double radius = 0.0;
        node_number(node, "pyöristys", &radius);
        double fill[3], stroke[3];
        int has_fill = scene_color(scene, node, "tausta", fill);
        int has_stroke = scene_color(scene, node, "reunaväri", stroke);
        canvas_rounded(canvas, rect.x, rect.y, rect.w, rect.h, radius,
                       has_fill ? fill : NULL, has_stroke ? stroke : NULL);
    } else if (strcmp(node->kind, "teksti") == 0) {
        Prop *text_prop = node_string_prop(node, "teksti");
        const char *text = text_prop && text_prop->text ? text_prop->text : "";
        double size = 12.0;
        node_number(node, "koko", &size);
        double color[3];
        if (!scene_color(scene, node, "väri", color)) memcpy(color, c->ink, sizeof color);
        Prop *bold_prop = node_string_prop(node, "lihavoitu");
        int bold = bold_prop && bold_prop->text && strcmp(bold_prop->text, "tosi") == 0;
        double width = canvas_text_width(canvas, size, text);
        double x = rect.x;
        Prop *align = node_string_prop(node, "tasaus");
        if (align && align->text && strcmp(align->text, "oikea") == 0)
            x = rect.x + rect.w - width;
        else if (align && align->text && strcmp(align->text, "keskitetty") == 0)
            x = rect.x + (rect.w - width) / 2.0;
        if (width > rect.w)
            canvas_text_fit(canvas, x, rect.y, size, color, text, rect.w);
        else if (bold)
            canvas_text_bold(canvas, x, rect.y, size, color, text);
        else
            canvas_text(canvas, x, rect.y, size, color, text);
    } else if (strcmp(node->kind, "palkki") == 0) {
        Prop *labels_prop = node_string_prop(node, "teksti");
        const char *labels =
            labels_prop && labels_prop->text ? labels_prop->text : "";
        double x = rect.x;
        const char *cursor = labels;
        int index = 0;
        while (1) {
            const char *bar = strchr(cursor, '|');
            size_t label_len = bar ? (size_t)(bar - cursor) : strlen(cursor);
            char *label = jstrndup(cursor, label_len);
            double button_w = canvas_text_width(canvas, 12.0, label) + 40.0;
            if (button_w < 80.0) button_w = 80.0;
            if (x + button_w > rect.x + rect.w) {
                free(label);
                break;
            }
            int hot = index == 0 && !state->error;
            const double *fill = hot ? c->sage_deep : c->charcoal;
            const double *border = hot ? c->sage : c->console_line;
            const double *fg = hot ? c->paper : c->muted;
            canvas_rounded(canvas, x, rect.y, button_w, rect.h, 8.0, fill,
                           border);
            canvas_text(canvas, x + 12.0, rect.y + 7.0, 12.0, fg, label);
            free(label);
            if (index == 0) {
                const double *dot = state->error ? c->berry : c->console_dim;
                canvas_rounded(canvas, x + button_w - 17.0, rect.y + 12.0, 7.0,
                               7.0, 3.5, dot, NULL);
            }
            x += button_w + 8.0;
            if (!bar) break;
            cursor = bar + 1;
            index++;
        }
    } else if (strcmp(node->kind, "tilasto") == 0) {
        StrBuf legend;
        sb_init(&legend);
        sb_appendf(&legend, "%zu esimerkkiä · %zu riviä", catalog->count,
                   c_line_count(state->source));
        double width = canvas_text_width(canvas, 10.5, legend.data);
        canvas_text(canvas, rect.x + rect.w - width, rect.y, 10.5, c->muted,
                    legend.data);
        sb_free(&legend);
    } else if (strcmp(node->kind, "koodi") == 0) {
        draw_source(canvas, c, catalog, state, rect);
    } else if (strcmp(node->kind, "tuloste") == 0) {
        draw_output(canvas, c, state, rect);
    } else if (strcmp(node->kind, "esimerkit") == 0) {
        draw_examples(canvas, c, catalog, state, rect);
    } else if (strcmp(node->kind, "ohjeet") == 0) {
        draw_chips(canvas, c, rect);
    } else if (strcmp(node->kind, "komento") == 0) {
        draw_command_line(canvas, c, node, rect, input, mode);
    } else if (strcmp(node->kind, "tila") == 0) {
        draw_status_bar(canvas, c, catalog, node, rect, state);
    }
    for (size_t i = 0; i < node->nchildren; i++) {
        paint_scene_node(canvas, scene, c, node->children[i], rect, catalog,
                         state, input, mode);
    }
}

static void paint(Canvas *canvas, SceneNode *scene, const UiCatalog *catalog,
                  const UiState *state, const char *input, BrowserMode mode,
                  const char *edit) {
    Colors c;
    load_colors(scene, &c);
    double background[3];
    if (!scene_color(scene, scene, "tausta", background))
        memcpy(background, c.desk, sizeof background);
    canvas_fill(canvas, 0.0, 0.0, (double)canvas->w, (double)canvas->h,
                background);
    Rect screen = {0.0, 0.0, (double)canvas->w, (double)canvas->h};
    for (size_t i = 0; i < scene->nchildren; i++) {
        SceneNode *node = scene->children[i];
        if (strcmp(node->kind, "paletti") == 0) continue;
        paint_scene_node(canvas, scene, &c, node, screen, catalog, state,
                         input, mode);
    }
    if (mode == MODE_HELP) draw_help(canvas, &c);
    if (mode == MODE_EDIT) draw_editor(canvas, &c, edit);
}

/* -------------------------------------------------------------- commands */

static void sb_pop(StrBuf *sb) {
    if (sb->len == 0) return;
    sb->len = utf8_prev(sb->data, sb->len);
    sb->data[sb->len] = '\0';
}

static size_t skip_space(const char *text, size_t at) {
    size_t len = strlen(text);
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(text, len, at, &cp);
        if (!cp_is_space(cp)) break;
        at += used;
    }
    return at;
}

static size_t trim_space_right(const char *text, size_t at) {
    size_t len = strlen(text);
    while (at > 0) {
        size_t prev = utf8_prev(text, at);
        unsigned cp;
        utf8_decode(text, len, prev, &cp);
        if (!cp_is_space(cp)) break;
        at = prev;
    }
    return at;
}

static char *trimmed_copy(const char *text) {
    size_t start = skip_space(text, 0);
    size_t end = trim_space_right(text, strlen(text));
    if (end < start) return jstrdup("");
    return jstrndup(text + start, end - start);
}

static int parse_size_token(const char *text, size_t *value) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (errno || !end || *end != '\0' || text[0] == '-') return 0;
    *value = (size_t)parsed;
    return 1;
}

static int first_token(const char *rest, char **token) {
    size_t start = skip_space(rest, 0);
    size_t len = strlen(rest);
    if (start >= len) return 0;
    size_t end = start;
    while (end < len) {
        unsigned cp;
        size_t used = utf8_decode(rest, len, end, &cp);
        if (cp_is_space(cp)) break;
        end += used;
    }
    *token = jstrndup(rest + start, end - start);
    return 1;
}

static void execute_command(const char *command, BrowserSession *session) {
    size_t len = strlen(command);
    size_t name_end = 0;
    while (name_end < len) {
        unsigned cp;
        size_t used = utf8_decode(command, len, name_end, &cp);
        if (cp_is_space(cp)) break;
        name_end += used;
    }
    char *name = jstrndup(command, name_end);
    const char *rest_raw = command + name_end;
    size_t rest_start = skip_space(rest_raw, 0);
    size_t rest_end = trim_space_right(rest_raw, strlen(rest_raw));
    char *rest = rest_end >= rest_start
                     ? jstrndup(rest_raw + rest_start, rest_end - rest_start)
                     : jstrdup("");
    if (strcmp(name, "") == 0) {
        /* no-op */
    } else if (strcmp(name, "suorita") == 0) {
        ui_state_run(&session->state);
    } else if (strcmp(name, "esimerkki") == 0) {
        char *token = NULL;
        size_t number = 0;
        if (first_token(rest, &token) && parse_size_token(token, &number))
            ui_state_load_example(&session->state, number);
        else {
            StrBuf status;
            sb_init(&status);
            sb_appendf(&status, "esimerkki 1–%zu", session->catalog.count);
            free(session->state.status);
            session->state.status = sb_detach(&status, NULL);
        }
        free(token);
    } else if (strcmp(name, "tyhjennä") == 0 || strcmp(name, "tyhjenna") == 0) {
        ui_state_clear(&session->state);
    } else if (strcmp(name, "apua") == 0 || strcmp(name, "?") == 0) {
        session->mode = MODE_HELP;
    } else if (strcmp(name, "muokkaa") == 0) {
        sb_free(&session->edit);
        sb_init(&session->edit);
        sb_append(&session->edit, session->state.source);
        session->mode = MODE_EDIT;
    } else if (strcmp(name, "lopeta") == 0 || strcmp(name, "poistu") == 0) {
        session->quit = 1;
    } else if (strncmp(name, "esimerkki", 9) == 0 &&
               (name[9] == '\0' || cp_is_space((unsigned char)name[9]))) {
        /* Prefix fallback for command words such as `esimerkki3`; only
         * reachable in unusual whitespace arrangements. */
        char *token = NULL;
        size_t number = 0;
        if (first_token(rest, &token) && parse_size_token(token, &number))
            ui_state_load_example(&session->state, number);
        else {
            StrBuf status;
            sb_init(&status);
            sb_appendf(&status, "esimerkki 1–%zu", session->catalog.count);
            free(session->state.status);
            session->state.status = sb_detach(&status, NULL);
        }
        free(token);
    } else {
        ui_state_unknown(&session->state, name);
    }
    free(rest);
    free(name);
}

static void handle_key(const GfxKey *key, BrowserSession *session) {
    switch (session->mode) {
        case MODE_HELP:
            if (key->kind == GFX_KEY_ESCAPE || key->kind == GFX_KEY_ENTER ||
                key->kind == GFX_KEY_QUIT)
                session->mode = MODE_NORMAL;
            break;
        case MODE_EDIT:
            if (key->kind == GFX_KEY_ESCAPE) {
                free(session->state.source);
                session->state.source = jstrdup(session->edit.data ? session->edit.data : "");
                session->state.selected = -1;
                free(session->state.output);
                session->state.output = jstrdup("");
                session->state.error = 0;
                ui_state_run(&session->state);
                {
                    StrBuf status;
                    sb_init(&status);
                    sb_appendf(&status, "muokattu · %zu riviä · %s",
                               c_line_count(session->edit.data ? session->edit.data : ""),
                               session->state.status);
                    free(session->state.status);
                    session->state.status = sb_detach(&status, NULL);
                }
                session->mode = MODE_NORMAL;
            } else if (key->kind == GFX_KEY_ENTER) {
                sb_append_char(&session->edit, '\n');
            } else if (key->kind == GFX_KEY_BACKSPACE) {
                sb_pop(&session->edit);
            } else if (key->kind == GFX_KEY_TAB) {
                sb_append(&session->edit, "  ");
            } else if (key->kind == GFX_KEY_CHAR) {
                utf8_encode(&session->edit, key->cp);
            } else if (key->kind == GFX_KEY_QUIT) {
                session->quit = 1;
            }
            break;
        case MODE_NORMAL:
            if (key->kind == GFX_KEY_QUIT) {
                session->quit = 1;
            } else if (key->kind == GFX_KEY_ESCAPE) {
                session->input.len = 0;
                if (session->input.data) session->input.data[0] = '\0';
            } else if (key->kind == GFX_KEY_BACKSPACE) {
                sb_pop(&session->input);
            } else if (key->kind == GFX_KEY_ENTER) {
                char *command = trimmed_copy(session->input.data ? session->input.data : "");
                session->input.len = 0;
                if (session->input.data) session->input.data[0] = '\0';
                execute_command(command, session);
                free(command);
            } else if (key->kind == GFX_KEY_TAB) {
                sb_append(&session->input, "  ");
            } else if (key->kind == GFX_KEY_CHAR) {
                utf8_encode(&session->input, key->cp);
            }
            break;
    }
}

static char *unescape_keys(const char *script) {
    StrBuf out;
    sb_init(&out);
    size_t len = strlen(script);
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(script, len, at, &cp);
        at += used;
        if (cp != '\\') {
            utf8_encode(&out, cp);
            continue;
        }
        if (at >= len) break;
        unsigned esc;
        used = utf8_decode(script, len, at, &esc);
        at += used;
        if (esc == 'n') sb_append_char(&out, '\n');
        else if (esc == 'b') sb_append_char(&out, '\b');
        else if (esc == 't') sb_append_char(&out, '\t');
        else if (esc == 'e') sb_append_char(&out, '\x1b');
        else if (esc == 'u') {
            StrBuf code;
            sb_init(&code);
            if (at < len && script[at] == '{') {
                at++;
                while (at < len) {
                    used = utf8_decode(script, len, at, &esc);
                    at += used;
                    if (esc == '}') break;
                    utf8_encode(&code, esc);
                }
            } else {
                for (int i = 0; i < 4 && at < len; i++) {
                    used = utf8_decode(script, len, at, &esc);
                    at += used;
                    utf8_encode(&code, esc);
                }
            }
            char *end = NULL;
            unsigned long value = code.data ? strtoul(code.data, &end, 16) : 0;
            if (code.data && end && *end == '\0' && code.len > 0 &&
                value <= 0x10FFFF && !(value >= 0xD800 && value <= 0xDFFF))
                utf8_encode(&out, (unsigned)value);
            sb_free(&code);
        } else {
            utf8_encode(&out, esc);
        }
    }
    return sb_detach(&out, NULL);
}

static void feed_keys(const char *script, BrowserSession *session) {
    char *plain = unescape_keys(script);
    size_t len = strlen(plain);
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(plain, len, at, &cp);
        at += used;
        GfxKey key = {GFX_KEY_CHAR, cp};
        if (cp == '\n') key.kind = GFX_KEY_ENTER;
        else if (cp == '\b') key.kind = GFX_KEY_BACKSPACE;
        else if (cp == 0x1b) key.kind = GFX_KEY_ESCAPE;
        else if (cp == '\t') key.kind = GFX_KEY_TAB;
        handle_key(&key, session);
    }
    free(plain);
}

static void browser_help(void) {
    puts("usage: juniper browser [--frontend FILE.oksa] [--width N --height N]");
    puts("       juniper render --out frame.ppm [--frontend FILE.oksa] [--width N --height N] [--example N] [--keys TEXT]");
    puts("  --out PATH     write one self-drawn frame as binary PPM");
    puts("  --frontend FILE.oksa  load another Oksa graphical-frontend source");
    printf("  --width N      canvas width in pixels (default %d)\n", BROWSER_W);
    printf("  --height N     canvas height in pixels (default %d)\n", BROWSER_H);
    printf("  --example N    start on example 1–%zu\n", EMBEDDED_EXAMPLE_COUNT);
    puts("  --keys TEXT    replay keys through the native window, or before a render frame");
    puts("                 (\\n Enter, \\b Backspace, \\e Esc, \\t Tab, \\uXXXX chars)");
    puts("                 JUNIPER_WINDOW_KEYS is the window-only environment equivalent");
}

static int window_handler(void *user, Canvas *canvas, const GfxKey *key) {
    BrowserSession *session = user;
    if (key->kind != GFX_KEY_NONE) handle_key(key, session);
    paint(canvas, session->scene, &session->catalog, &session->state,
          session->input.data ? session->input.data : "",
          session->mode, session->edit.data ? session->edit.data : "");
    return !session->quit;
}

int browser_command(int argc, char **argv) {
    const char *out_path = NULL;
    const char *frontend = NULL;
    const char *keys = NULL;
    int example = -1;
    const char *env_window_keys = getenv("JUNIPER_WINDOW_KEYS");
    size_t width = BROWSER_W, height = BROWSER_H;
    for (int i = 0; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--out") == 0 || strcmp(arg, "-o") == 0) {
            if (++i >= argc) {
                fputs("Juniper: --out needs a path\n", stderr);
                return 2;
            }
            out_path = argv[i];
        } else if (strcmp(arg, "--frontend") == 0) {
            if (++i >= argc) {
                fputs("Juniper: --frontend needs an .oksa file\n", stderr);
                return 2;
            }
            frontend = argv[i];
        } else if (strcmp(arg, "--width") == 0) {
            size_t value = 0;
            if (++i >= argc || !parse_size_token(argv[i], &value) ||
                value < 320) {
                fputs("Juniper: --width needs a number >= 320\n", stderr);
                return 2;
            }
            width = value;
        } else if (strcmp(arg, "--height") == 0) {
            size_t value = 0;
            if (++i >= argc || !parse_size_token(argv[i], &value) ||
                value < 240) {
                fputs("Juniper: --height needs a number >= 240\n", stderr);
                return 2;
            }
            height = value;
        } else if (strcmp(arg, "--keys") == 0 || strcmp(arg, "-k") == 0) {
            if (++i >= argc) {
                fputs("Juniper: --keys needs a string\n", stderr);
                return 2;
            }
            keys = argv[i];
        } else if (strcmp(arg, "--example") == 0 || strcmp(arg, "-e") == 0) {
            size_t value = 0;
            if (++i >= argc || !parse_size_token(argv[i], &value)) {
                fputs("Juniper: --example needs a number\n", stderr);
                return 2;
            }
            example = (int)value;
        } else if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            browser_help();
            return 0;
        } else {
            fprintf(stderr, "Juniper: unknown browser option '%s'\n", arg);
            return 2;
        }
    }

    char *frontend_text = NULL;
    size_t frontend_len = 0;
    const char *source = EMBEDDED_OKSA;
    size_t source_len = strlen(EMBEDDED_OKSA);
    if (frontend) {
        char *read_error = NULL;
        frontend_text =
            jread_file_text(frontend, &frontend_len, &read_error);
        if (!frontend_text) {
            fprintf(stderr, "Juniper: cannot read Oksa source `%s`: %s\n",
                    frontend, read_error ? read_error : "unknown error");
            free(read_error);
            return 1;
        }
        source = frontend_text;
        source_len = frontend_len;
    }
    SceneNode *scene = NULL;
    JunErr err = {0, NULL};
    if (!oksa_evaluate(source, source_len, 1, (double)width, (double)height,
                       &scene, &err)) {
        fprintf(stderr, "Oksa error [line %u]: %s\n", err.line,
                err.message ? err.message : "unknown error");
        jerr_clear(&err);
        free(frontend_text);
        return 1;
    }
    free(frontend_text);

    BrowserSession session;
    memset(&session, 0, sizeof session);
    ui_catalog_init(&session.catalog);
    ui_state_init(&session.state);
    sb_init(&session.input);
    sb_init(&session.edit);
    session.scene = scene;
    session.mode = MODE_NORMAL;
    if (example >= 0) ui_state_load_example(&session.state, (size_t)example);

    int status = 0;
    if (out_path) {
        Canvas canvas;
        if (!canvas_init(&canvas, width, height)) {
            fputs("Juniper: cannot allocate the drawing canvas\n", stderr);
            status = 1;
        } else {
            if (keys) feed_keys(keys, &session);
            paint(&canvas, scene, &session.catalog, &session.state,
                  session.input.data ? session.input.data : "", session.mode,
                  session.edit.data ? session.edit.data : "");
            if (canvas_write_ppm(&canvas, out_path)) {
                printf("wrote %s (%zux%zu)\n", out_path, width, height);
            } else {
                fprintf(stderr, "Juniper: cannot write %s: %s\n", out_path,
                        strerror(errno));
                status = 1;
            }
            canvas_free(&canvas);
        }
    } else {
        StrBuf title;
        sb_init(&title);
        sb_appendf(&title, "Juniper Grove — %s", UI_ADDRESS);
        const char *window_keys = keys ? keys : env_window_keys;
        char *plain_keys = window_keys ? unescape_keys(window_keys) : NULL;
        status = gfx_run_window_with_keys(title.data, width, height,
                                          window_handler, &session,
                                          plain_keys);
        free(plain_keys);
        sb_free(&title);
    }

    scene_free(scene);
    ui_state_free(&session.state);
    ui_catalog_free(&session.catalog);
    sb_free(&session.input);
    sb_free(&session.edit);
    return status;
}

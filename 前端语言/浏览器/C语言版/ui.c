#include "ui.h"
#include "backend.h"
#include "embedded.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim_first_line(const char *source) {
    const char *start = source;
    while (*start == '#') start++;
    const char *end = start;
    while (*end && *end != '\n' && *end != '\r') end++;
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start &&
           (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    return jstrndup(start, (size_t)(end - start));
}

int ui_catalog_init(UiCatalog *catalog) {
    memset(catalog, 0, sizeof *catalog);
    catalog->count = EMBEDDED_EXAMPLE_COUNT;
    catalog->items = jalloc(catalog->count * sizeof(UiExample));
    for (size_t i = 0; i < catalog->count; i++) {
        const char *name = EMBEDDED_EXAMPLES[i].name;
        size_t name_len = strlen(name);
        if (name_len > 4 && strcmp(name + name_len - 4, ".jnp") == 0)
            name_len -= 4;
        char id[32];
        snprintf(id, sizeof id, "%zu", i + 1);
        catalog->items[i].id = jstrdup(id);
        catalog->items[i].name = jstrndup(name, name_len);
        catalog->items[i].blurb =
            trim_first_line(EMBEDDED_EXAMPLES[i].source);
        catalog->items[i].source = EMBEDDED_EXAMPLES[i].source;
    }
    return 1;
}

void ui_catalog_free(UiCatalog *catalog) {
    if (!catalog) return;
    for (size_t i = 0; i < catalog->count; i++) {
        free(catalog->items[i].id);
        free(catalog->items[i].name);
        free(catalog->items[i].blurb);
    }
    free(catalog->items);
    memset(catalog, 0, sizeof *catalog);
}

int ui_document(SceneNode **scene, JunErr *err) {
    const char *source = EMBEDDED_OKSA;
    return oksa_evaluate(source, strlen(source), 0, 0, 0, scene, err);
}

static Prop *prop_num(SceneNode *node, const char *key) {
    Prop *prop = scene_prop_ptr(node, key);
    if (prop && prop->type == PROP_NUMBER) return prop;
    return NULL;
}

static const char *prop_string(SceneNode *node, const char *key) {
    Prop *prop = scene_prop_ptr(node, key);
    if (prop && (prop->type == PROP_STRING || prop->type == PROP_WORD))
        return prop->text;
    return NULL;
}

char *ui_summary(void) {
    SceneNode *document = NULL;
    JunErr err = {0, NULL};
    if (!ui_document(&document, &err)) {
        StrBuf message;
        sb_init(&message);
        sb_append(&message, "Juniper: bundled Oksa interface is invalid: ");
        sb_append(&message, err.message ? err.message : "unknown error");
        sb_append_char(&message, '\n');
        fputs(message.data, stderr);
        sb_free(&message);
        jerr_clear(&err);
        exit(70);
    }
    const char *name = prop_string(document, "nimi");
    if (!name) name = "juniper";
    Prop *width = prop_num(document, "leveys");
    Prop *height = prop_num(document, "korkeus");
    double w = width ? width->number : 1020.0;
    double h = height ? height->number : 700.0;
    size_t palette = 0, layers = 0;
    for (size_t i = 0; i < document->nchildren; i++) {
        SceneNode *child = document->children[i];
        if (strcmp(child->kind, "paletti") == 0) palette = child->nprops;
        else layers++;
    }
    StrBuf out;
    sb_init(&out);
    sb_append(&out, "Juniper Grove · interface summary\n");
    sb_appendf(&out,
               "screen: %s · %g×%g px · Oksa graphical frontend\n", name, w,
               h);
    sb_append(&out,
              "renderer: self-drawn RGBA framebuffer · CoreGraphics / CoreText\n");
    sb_appendf(&out, "palette: %zu colours\n", palette);
    sb_appendf(&out, "layers: %zu\n", layers);
    sb_append(&out, "components:\n");
    for (size_t i = 0; i < document->nchildren; i++) {
        SceneNode *child = document->children[i];
        if (strcmp(child->kind, "paletti") == 0) continue;
        Prop *x = prop_num(child, "sarake");
        Prop *y = prop_num(child, "rivi");
        Prop *cw = prop_num(child, "leveys");
        Prop *ch = prop_num(child, "korkeus");
        sb_appendf(&out, "  %s · %.0f,%.0f · %.0f×%.0f px", child->kind,
                   x ? x->number : 0.0, y ? y->number : 0.0,
                   cw ? cw->number : 0.0, ch ? ch->number : 0.0);
        const char *text = prop_string(child, "teksti");
        if (text && (strcmp(child->kind, "palkki") == 0 ||
                     strcmp(child->kind, "komento") == 0 ||
                     strcmp(child->kind, "tila") == 0)) {
            sb_appendf(&out, " · \"%s\"", text);
        }
        sb_append_char(&out, '\n');
    }
    scene_free(document);
    return sb_detach(&out, NULL);
}

static void replace_text(char **slot, const char *text) {
    free(*slot);
    *slot = jstrdup(text ? text : "");
}

void ui_state_run(UiState *state) {
    RunReport report;
    JunErr err = {0, NULL};
    if (juniper_run_source(state->source, strlen(state->source), &report,
                           &err)) {
        free(state->output);
        state->output = report.output;
        report.output = NULL;
        size_t statements = report.statements;
        run_report_free(&report);
        replace_text(&state->message, "");
        state->error = 0;
        StrBuf status;
        sb_init(&status);
        sb_appendf(&status, "valmis · %zu lausetta", statements);
        replace_text(&state->status, status.data);
        sb_free(&status);
    } else {
        StrBuf output;
        sb_init(&output);
        sb_append(&output, "Juniper error [line ");
        sb_appendf(&output, "%u", err.line);
        sb_append(&output, "]: ");
        sb_append(&output, err.message ? err.message : "unknown error");
        sb_append_char(&output, '\n');
        replace_text(&state->output, output.data);
        sb_free(&output);
        state->error = 1;
        StrBuf status;
        sb_init(&status);
        sb_appendf(&status, "virhe · rivi %u", err.line);
        replace_text(&state->status, status.data);
        sb_free(&status);
        jerr_clear(&err);
    }
    run_report_free(&report);
}

void ui_state_init(UiState *state) {
    memset(state, 0, sizeof *state);
    state->source = jstrdup(EMBEDDED_EXAMPLES[0].source);
    state->selected = 0;
    state->output = jstrdup("");
    state->status = jstrdup("");
    state->message = jstrdup("");
    ui_state_run(state);
    if (!state->error) replace_text(&state->status, "valmis · esimerkki 1");
}

void ui_state_free(UiState *state) {
    if (!state) return;
    free(state->source);
    free(state->output);
    free(state->status);
    free(state->message);
    memset(state, 0, sizeof *state);
}

void ui_state_clear(UiState *state) {
    replace_text(&state->source, "");
    replace_text(&state->output, "");
    state->error = 0;
    state->selected = -1;
    replace_text(&state->status, "tyhjennetty");
    replace_text(&state->message, "lähde ja tuloste tyhjennetty");
}

void ui_state_load_example(UiState *state, size_t number) {
    if (number == 0 || number > EMBEDDED_EXAMPLE_COUNT) {
        StrBuf status;
        sb_init(&status);
        sb_appendf(&status, "esimerkki 1–%zu", EMBEDDED_EXAMPLE_COUNT);
        replace_text(&state->status, status.data);
        sb_free(&status);
        return;
    }
    replace_text(&state->source, EMBEDDED_EXAMPLES[number - 1].source);
    state->selected = (int)(number - 1);
    ui_state_run(state);
    if (!state->error) {
        StrBuf status;
        sb_init(&status);
        sb_appendf(&status, "esimerkki %zu", number);
        replace_text(&state->status, status.data);
        sb_free(&status);
    }
}

void ui_state_unknown(UiState *state, const char *command) {
    size_t len = strlen(command);
    size_t cut = utf8_prefix_chars(command, len, 24);
    char *short_text = jstrndup(command, cut);
    StrBuf status, message;
    sb_init(&status);
    sb_init(&message);
    sb_appendf(&status, "tuntematon: %s", short_text);
    sb_appendf(&message, "tuntematon komento: %s · apua", short_text);
    replace_text(&state->status, status.data);
    replace_text(&state->message, message.data);
    sb_free(&status);
    sb_free(&message);
    free(short_text);
}

const char *ui_example_short_name(const UiCatalog *catalog, size_t index) {
    if (index < catalog->count) return catalog->items[index].name;
    return "oma lähde";
}

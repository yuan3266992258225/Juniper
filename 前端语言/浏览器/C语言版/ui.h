#ifndef JUNIPER_UI_H
#define JUNIPER_UI_H

#include "common.h"
#include "oksa.h"

#define UI_ADDRESS "juniper://lehto/hakemisto.jnp"
#define UI_FOOT "❧ Grove 2.2 · C"
#define UI_HINT "kirjoita komento · apua"

typedef struct {
    char *id;
    char *name;
    char *blurb;
    const char *source;
} UiExample;

typedef struct {
    UiExample *items;
    size_t count;
} UiCatalog;

typedef struct {
    char *source;
    char *output;
    char *status;
    char *message;
    int error;
    int selected; /* -1 means an own source */
} UiState;

int ui_catalog_init(UiCatalog *catalog);
void ui_catalog_free(UiCatalog *catalog);
int ui_document(SceneNode **scene, JunErr *err);
char *ui_summary(void);

void ui_state_init(UiState *state);
void ui_state_free(UiState *state);
void ui_state_run(UiState *state);
void ui_state_clear(UiState *state);
void ui_state_load_example(UiState *state, size_t number);
void ui_state_unknown(UiState *state, const char *command);
const char *ui_example_short_name(const UiCatalog *catalog, size_t index);

#endif

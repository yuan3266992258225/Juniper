#ifndef JUNIPER_OKSA_H
#define JUNIPER_OKSA_H

#include "common.h"

typedef enum {
    PROP_STRING,
    PROP_NUMBER,
    PROP_PERCENT,
    PROP_COLOR,
    PROP_COLOR_REF,
    PROP_WORD
} PropType;

typedef struct {
    char *key;
    PropType type;
    double number;
    char *text;
} Prop;

typedef struct SceneNode {
    char *kind;
    Prop *props;
    size_t nprops;
    struct SceneNode **children;
    size_t nchildren;
} SceneNode;

/* Evaluate Oksa source.  With `sized == 0` the kudos dimensions are used. */
int oksa_evaluate(const char *source, size_t len, int sized, double width,
                  double height, SceneNode **out, JunErr *err);
void scene_free(SceneNode *node);
Prop *scene_prop(SceneNode *node, const char *key);
Prop *scene_prop_ptr(SceneNode *node, const char *key);
void oksa_describe_scene(const SceneNode *root, StrBuf *out);
int oksa_command(int argc, char **argv);

#endif

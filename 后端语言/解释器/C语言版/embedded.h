#ifndef JUNIPER_EMBEDDED_H
#define JUNIPER_EMBEDDED_H

#include <stddef.h>

typedef struct {
    const char *name;
    const char *source;
} EmbeddedExample;

extern const EmbeddedExample EMBEDDED_EXAMPLES[];
extern const size_t EMBEDDED_EXAMPLE_COUNT;
extern const char *const EMBEDDED_OKSA;

#endif

#ifndef JUNIPER_GFX_H
#define JUNIPER_GFX_H

#include <stddef.h>

typedef struct {
    size_t w;
    size_t h;
    unsigned char *buf;
    void *ctx;
    void *space;
} Canvas;

int canvas_init(Canvas *canvas, size_t width, size_t height);
void canvas_free(Canvas *canvas);
void canvas_fill(Canvas *canvas, double x, double y, double w, double h,
                 const double color[3]);
void canvas_stroke(Canvas *canvas, double x, double y, double w, double h,
                   const double color[3]);
void canvas_line(Canvas *canvas, double x1, double y1, double x2, double y2,
                 const double color[3]);
void canvas_rounded(Canvas *canvas, double x, double y, double w, double h,
                    double radius, const double *fill, const double *stroke);
void canvas_text(Canvas *canvas, double x, double y, double size,
                 const double color[3], const char *text);
void canvas_text_bold(Canvas *canvas, double x, double y, double size,
                      const double color[3], const char *text);
double canvas_text_width(const Canvas *canvas, double size, const char *text);
void canvas_text_fit(Canvas *canvas, double x, double y, double size,
                     const double color[3], const char *text, double max_width);
int canvas_write_ppm(const Canvas *canvas, const char *path);

typedef enum {
    GFX_KEY_NONE,
    GFX_KEY_CHAR,
    GFX_KEY_ENTER,
    GFX_KEY_BACKSPACE,
    GFX_KEY_ESCAPE,
    GFX_KEY_QUIT,
    GFX_KEY_TAB
} GfxKeyKind;

typedef struct {
    GfxKeyKind kind;
    unsigned cp;
} GfxKey;

/* Returns non-zero to keep the event loop alive. */
typedef int (*GfxKeyHandler)(void *user, Canvas *canvas, const GfxKey *key);

int gfx_run_window(const char *title, size_t width, size_t height,
                   GfxKeyHandler handler, void *user);
/*
 * Like gfx_run_window, but queues each Unicode scalar of `plain_keys` as a
 * native NSEvent before entering the AppKit loop.  Control characters map to
 * Enter, Backspace, Escape and Tab, matching the --keys command syntax.
 */
int gfx_run_window_with_keys(const char *title, size_t width, size_t height,
                             GfxKeyHandler handler, void *user,
                             const char *plain_keys);

#endif

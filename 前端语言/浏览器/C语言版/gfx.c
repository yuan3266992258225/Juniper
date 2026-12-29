#include "gfx.h"
#include "common.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef void *Id;
typedef void *Sel;

/* AppKit messages are sent through the runtime's ordinary C function-pointer
 * dispatch. */
extern void objc_msgSend(void);

#define MSG0(receiver, selector) \
    ((Id (*)(Id, Sel))objc_msgSend)((Id)(receiver), \
                                    (Sel)sel_registerName(selector))
#define MSG(receiver, selector, type, ...) \
    ((type)objc_msgSend)((Id)(receiver), (Sel)sel_registerName(selector), \
                         __VA_ARGS__)

static Id nsstring(const char *text) {
    Id string = MSG0((Id)objc_getClass("NSString"), "alloc");
    return MSG(string, "initWithUTF8String:", Id (*)(Id, Sel, const char *),
               text);
}

static Id gfx_cls(const char *name) { return (Id)objc_getClass(name); }

static double canvas_y(const Canvas *canvas, double top, double height) {
    return (double)canvas->h - (top + height);
}

int canvas_init(Canvas *canvas, size_t width, size_t height) {
    memset(canvas, 0, sizeof *canvas);
    if (width == 0 || height == 0 ||
        width > (size_t)-1 / 4 / height) {
        return 0;
    }
    canvas->w = width;
    canvas->h = height;
    canvas->buf = calloc(width * height * 4, 1);
    if (!canvas->buf) return 0;
    canvas->space = CGColorSpaceCreateDeviceRGB();
    uint32_t info = 1u | (4u << 12);
    canvas->ctx =
        CGBitmapContextCreate(canvas->buf, width, height, 8, width * 4,
                              canvas->space, info);
    if (!canvas->ctx) {
        free(canvas->buf);
        canvas->buf = NULL;
        CGColorSpaceRelease((CGColorSpaceRef)canvas->space);
        canvas->space = NULL;
        return 0;
    }
    return 1;
}

void canvas_free(Canvas *canvas) {
    if (!canvas) return;
    if (canvas->ctx) CGContextRelease((CGContextRef)canvas->ctx);
    if (canvas->space) CGColorSpaceRelease((CGColorSpaceRef)canvas->space);
    free(canvas->buf);
    memset(canvas, 0, sizeof *canvas);
}

void canvas_fill(Canvas *canvas, double x, double y, double w, double h,
                 const double color[3]) {
    CGContextRef ctx = (CGContextRef)canvas->ctx;
    CGContextSetRGBFillColor(ctx, color[0], color[1], color[2], 1.0);
    CGRect rect = {{x, canvas_y(canvas, y, h)}, {w, h}};
    CGContextFillRect(ctx, rect);
}

void canvas_stroke(Canvas *canvas, double x, double y, double w, double h,
                   const double color[3]) {
    CGContextRef ctx = (CGContextRef)canvas->ctx;
    CGContextSetRGBStrokeColor(ctx, color[0], color[1], color[2], 1.0);
    CGContextSetLineWidth(ctx, 1.0);
    CGRect rect = {{x, canvas_y(canvas, y, h)}, {w, h}};
    CGContextStrokeRect(ctx, rect);
}

void canvas_line(Canvas *canvas, double x1, double y1, double x2, double y2,
                 const double color[3]) {
    CGContextRef ctx = (CGContextRef)canvas->ctx;
    CGContextSetRGBStrokeColor(ctx, color[0], color[1], color[2], 1.0);
    CGContextSetLineWidth(ctx, 1.0);
    CGContextMoveToPoint(ctx, x1, (double)canvas->h - y1);
    CGContextAddLineToPoint(ctx, x2, (double)canvas->h - y2);
    CGContextStrokePath(ctx);
}

void canvas_rounded(Canvas *canvas, double x, double y, double w, double h,
                    double radius, const double *fill, const double *stroke) {
    CGContextRef ctx = (CGContextRef)canvas->ctx;
    CGRect rect = {{x, canvas_y(canvas, y, h)}, {w, h}};
    CGPathRef path =
        CGPathCreateWithRoundedRect(rect, radius, radius, NULL);
    if (fill) {
        CGContextSetRGBFillColor(ctx, fill[0], fill[1], fill[2], 1.0);
        CGContextAddPath(ctx, path);
        CGContextFillPath(ctx);
    }
    if (stroke) {
        CGContextSetRGBStrokeColor(ctx, stroke[0], stroke[1], stroke[2], 1.0);
        CGContextSetLineWidth(ctx, 1.0);
        CGContextAddPath(ctx, path);
        CGContextStrokePath(ctx);
    }
    CGPathRelease(path);
}

static CFStringRef cfstring(const char *text) {
    return CFStringCreateWithBytes(kCFAllocatorDefault, (const UInt8 *)text,
                                   (CFIndex)strlen(text), 0x08000100,
                                   false);
}

static int starts_rtl(const char *text) {
    size_t at = 0, len = strlen(text);
    while (at < len) {
        unsigned cp;
        at += utf8_decode(text, len, at, &cp);
        if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return 0;
        if ((cp >= 0x0590 && cp <= 0x08FF) ||
            (cp >= 0xFB1D && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF))
            return 1;
        if (utf8_ident_start(cp)) return 0;
    }
    return 0;
}

static void canvas_text_font(Canvas *canvas, double x, double y, double size,
                             const double color[3], const char *text,
                             const char *family) {
    if (!text || !*text) return;
    StrBuf shaped;
    sb_init(&shaped);
    if (starts_rtl(text)) sb_append(&shaped, "\xE2\x80\x8F");
    sb_append(&shaped, text);
    CFStringRef font_name = cfstring(family);
    CTFontRef font =
        CTFontCreateWithName(font_name, (CGFloat)size, NULL);
    CFRelease(font_name);
    CGColorRef cg_color =
        CGColorCreateGenericRGB(color[0], color[1], color[2], 1.0);
    const void *keys[2] = {(const void *)kCTFontAttributeName,
                           (const void *)kCTForegroundColorAttributeName};
    const void *values[2] = {(const void *)font, (const void *)cg_color};
    CFDictionaryRef attributes = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFStringRef string = cfstring(shaped.data ? shaped.data : "");
    CFAttributedStringRef attributed =
        CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
    CTLineRef line = CTLineCreateWithAttributedString(attributed);
    CGFloat ascent = CTFontGetAscent(font);
    CGContextRef ctx = (CGContextRef)canvas->ctx;
    CGContextSetTextPosition(ctx, (CGFloat)x,
                             (CGFloat)((double)canvas->h - (y + ascent)));
    CTLineDraw(line, ctx);
    CFRelease(line);
    CFRelease(attributed);
    CFRelease(string);
    CFRelease(attributes);
    CGColorRelease(cg_color);
    CFRelease(font);
    sb_free(&shaped);
}

void canvas_text(Canvas *canvas, double x, double y, double size,
                 const double color[3], const char *text) {
    canvas_text_font(canvas, x, y, size, color, text, "Menlo");
}

void canvas_text_bold(Canvas *canvas, double x, double y, double size,
                      const double color[3], const char *text) {
    canvas_text_font(canvas, x, y, size, color, text, "Menlo-Bold");
}

double canvas_text_width(const Canvas *canvas, double size, const char *text) {
    (void)canvas;
    if (!text || !*text) return 0.0;
    CFStringRef font_name = cfstring("Menlo");
    CTFontRef font = CTFontCreateWithName(font_name, (CGFloat)size, NULL);
    CFRelease(font_name);
    CGColorRef cg_color = CGColorCreateGenericRGB(1.0, 1.0, 1.0, 1.0);
    const void *keys[2] = {(const void *)kCTFontAttributeName,
                           (const void *)kCTForegroundColorAttributeName};
    const void *values[2] = {(const void *)font, (const void *)cg_color};
    CFDictionaryRef attributes = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFStringRef string = cfstring(text);
    CFAttributedStringRef attributed =
        CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
    CTLineRef line = CTLineCreateWithAttributedString(attributed);
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    CFRelease(attributed);
    CFRelease(string);
    CFRelease(attributes);
    CGColorRelease(cg_color);
    CFRelease(font);
    return width;
}

void canvas_text_fit(Canvas *canvas, double x, double y, double size,
                     const double color[3], const char *text, double max_width) {
    if (max_width <= 0.0 || !text) return;
    size_t len = strlen(text);
    if (canvas_text_width(canvas, size, text) <= max_width) {
        canvas_text(canvas, x, y, size, color, text);
        return;
    }
    size_t cut = len;
    char *prefix = jalloc(len + 1);
    while (cut > 0) {
        cut = utf8_prev(text, cut);
        memcpy(prefix, text, cut);
        prefix[cut] = '\0';
        if (canvas_text_width(canvas, size, prefix) <= max_width) {
            canvas_text(canvas, x, y, size, color, prefix);
            break;
        }
    }
    free(prefix);
}

int canvas_write_ppm(const Canvas *canvas, const char *path) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    fprintf(file, "P6\n%zu %zu\n255\n", canvas->w, canvas->h);
    for (size_t i = 0; i < canvas->w * canvas->h; i++) {
        unsigned char rgb[3] = {canvas->buf[i * 4], canvas->buf[i * 4 + 1],
                                canvas->buf[i * 4 + 2]};
        if (fwrite(rgb, 1, 3, file) != 3) {
            fclose(file);
            return 0;
        }
    }
    return fclose(file) == 0;
}

static Id canvas_nsimage(Canvas *canvas) {
    uint32_t info = 1u | (4u << 12);
    CGDataProviderRef provider = CGDataProviderCreateWithData(
        NULL, canvas->buf, canvas->w * canvas->h * 4, NULL);
    CGImageRef cg = CGImageCreate(canvas->w, canvas->h, 8, 32, canvas->w * 4,
                                  (CGColorSpaceRef)canvas->space, info, provider,
                                  NULL, 0, kCGRenderingIntentDefault);
    Id image = MSG0(gfx_cls("NSImage"), "alloc");
    CGSize size = {(CGFloat)canvas->w, (CGFloat)canvas->h};
    Id result = MSG(image, "initWithCGImage:size:",
                    Id (*)(Id, Sel, CGImageRef, CGSize), cg, size);
    CGImageRelease(cg);
    CGDataProviderRelease(provider);
    return result;
}

static int decode_key(Id event, GfxKey *key) {
    unsigned long code = ((unsigned long (*)(Id, Sel))objc_msgSend)(
        event, sel_registerName("keyCode"));
    unsigned long flags = ((unsigned long (*)(Id, Sel))objc_msgSend)(
        event, sel_registerName("modifierFlags"));
    int command = (flags & (1ul << 20)) != 0;
    memset(key, 0, sizeof *key);
    if (code == 36 || code == 76) {
        key->kind = GFX_KEY_ENTER;
        return 1;
    }
    if (code == 51 || code == 117) {
        key->kind = GFX_KEY_BACKSPACE;
        return 1;
    }
    if (code == 53) {
        key->kind = GFX_KEY_ESCAPE;
        return 1;
    }
    if (code == 48) {
        key->kind = GFX_KEY_TAB;
        return 1;
    }
    Id characters = MSG0(event, "characters");
    if (!characters) return 0;
    const char *utf8 = MSG0(characters, "UTF8String");
    if (!utf8) return 0;
    if (command && (utf8[0] == 'q' || utf8[0] == 'Q')) {
        key->kind = GFX_KEY_QUIT;
        return 1;
    }
    size_t len = strlen(utf8);
    if (len == 0) return 0;
    unsigned cp;
    size_t used = utf8_decode(utf8, len, 0, &cp);
    if (used != len) return 0;
    key->kind = GFX_KEY_CHAR;
    key->cp = cp;
    return 1;
}

/*
 * Queue native key-down events for a script.  This is used only when the
 * caller explicitly passes --keys to the window entry point; it does not
 * rely on Accessibility or on any external input injection.
 */
static void gfx_queue_key_script(Id app, Id window, const char *plain_keys) {
    if (!plain_keys || !*plain_keys) return;
    Id event_class = gfx_cls("NSEvent");
    long window_number = ((long (*)(Id, Sel))objc_msgSend)(
        window, sel_registerName("windowNumber"));
    CGPoint location = {0.0, 0.0};
    size_t len = strlen(plain_keys);
    size_t at = 0;
    while (at < len) {
        unsigned cp;
        size_t used = utf8_decode(plain_keys, len, at, &cp);
        at += used;
        unsigned short key_code = 0;
        StrBuf text;
        sb_init(&text);
        switch (cp) {
            case '\n': key_code = 36; sb_append_char(&text, '\r'); break;
            case '\b': key_code = 51; sb_append_char(&text, '\b'); break;
            case 0x1b: key_code = 53; sb_append_char(&text, 0x1b); break;
            case '\t': key_code = 48; sb_append_char(&text, '\t'); break;
            default: utf8_encode(&text, cp); break;
        }
        Id characters = nsstring(text.data ? text.data : "");
        sb_free(&text);
        Id event = MSG(
            event_class,
            "keyEventWithType:location:modifierFlags:timestamp:windowNumber:"
            "context:characters:charactersIgnoringModifiers:isARepeat:keyCode:",
            Id (*)(Id, Sel, unsigned long, CGPoint, unsigned long, double,
                   long, Id, Id, Id, signed char, unsigned short),
            10UL, location, 0UL, 0.0, window_number, NULL, characters,
            characters, 0, key_code);
        if (event) {
            ((void (*)(Id, Sel, Id, int))objc_msgSend)(
                app, sel_registerName("postEvent:atStart:"), event, 0);
        }
        ((void (*)(Id, Sel))objc_msgSend)(characters,
                                          sel_registerName("release"));
    }
}

int gfx_run_window_with_keys(const char *title, size_t width, size_t height,
                             GfxKeyHandler handler, void *user,
                             const char *plain_keys) {
    Canvas canvas;
    if (!canvas_init(&canvas, width, height)) {
        fputs("Juniper: cannot allocate the drawing canvas\n", stderr);
        return 1;
    }
    GfxKey initial = {GFX_KEY_NONE, 0};
    if (!handler(user, &canvas, &initial)) {
        canvas_free(&canvas);
        return 0;
    }
    Id app = MSG0(gfx_cls("NSApplication"), "sharedApplication");
    ((void (*)(Id, Sel, long))objc_msgSend)(app,
                                            sel_registerName("setActivationPolicy:"),
                                            0);
    Id alloc_window = MSG0(gfx_cls("NSWindow"), "alloc");
    CGRect rect = {{80.0, 80.0}, {(CGFloat)width, (CGFloat)height}};
    Id window = MSG(
        alloc_window, "initWithContentRect:styleMask:backing:defer:",
        Id (*)(Id, Sel, CGRect, unsigned long, unsigned long, int), rect, 7, 2,
        0);
    ((void (*)(Id, Sel, Id))objc_msgSend)(
        window, sel_registerName("setTitle:"), nsstring(title));
    Id alloc_image = MSG0(gfx_cls("NSImageView"), "alloc");
    Id image_view =
        MSG(alloc_image, "initWithFrame:", Id (*)(Id, Sel, CGRect), rect);
    ((void (*)(Id, Sel, Id))objc_msgSend)(
        window, sel_registerName("setContentView:"), image_view);
    ((void (*)(Id, Sel, int))objc_msgSend)(window,
                                           sel_registerName("makeKeyAndOrderFront:"),
                                           0);
    ((void (*)(Id, Sel, int))objc_msgSend)(
        app, sel_registerName("activateIgnoringOtherApps:"), 1);
    Id image = canvas_nsimage(&canvas);
    ((void (*)(Id, Sel, Id))objc_msgSend)(image_view,
                                          sel_registerName("setImage:"), image);
    gfx_queue_key_script(app, window, plain_keys);

    int running = 1;
    while (running) {
        Id pool_alloc = MSG0(gfx_cls("NSAutoreleasePool"), "alloc");
        Id pool = MSG0(pool_alloc, "init");
        Id date = MSG0(gfx_cls("NSDate"), "distantPast");
        Id event = MSG(
            app, "nextEventMatchingMask:untilDate:inMode:dequeue:",
            Id (*)(Id, Sel, unsigned long, Id, Id, int), ~0UL, date,
            (Id)kCFRunLoopDefaultMode, 1);
        if (!event) {
            struct timespec pause = {0, 6000000};
            nanosleep(&pause, NULL);
        } else {
            unsigned long type = ((unsigned long (*)(Id, Sel))objc_msgSend)(
                event, sel_registerName("type"));
            if (type == 10) {
                GfxKey key;
                if (decode_key(event, &key)) {
                    running = handler(user, &canvas, &key);
                    Id next = canvas_nsimage(&canvas);
                    ((void (*)(Id, Sel, Id))objc_msgSend)(
                        image_view, sel_registerName("setImage:"), next);
                    ((void (*)(Id, Sel))objc_msgSend)(
                        image, sel_registerName("release"));
                    image = next;
                    ((void (*)(Id, Sel))objc_msgSend)(
                        window, sel_registerName("displayIfNeeded"));
                }
            } else {
                ((void (*)(Id, Sel, Id))objc_msgSend)(
                    app, sel_registerName("sendEvent:"), event);
            }
            if (!((int (*)(Id, Sel))objc_msgSend)(
                    window, sel_registerName("isVisible"))) {
                running = 0;
            }
        }
        ((void (*)(Id, Sel))objc_msgSend)(pool, sel_registerName("drain"));
    }
    ((void (*)(Id, Sel))objc_msgSend)(image, sel_registerName("release"));
    canvas_free(&canvas);
    return 0;
}

int gfx_run_window(const char *title, size_t width, size_t height,
                   GfxKeyHandler handler, void *user) {
    return gfx_run_window_with_keys(title, width, height, handler, user, NULL);
}

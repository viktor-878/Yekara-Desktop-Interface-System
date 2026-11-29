
#ifndef LIBYK_COLOR_H
#define LIBYK_COLOR_H

#include <X11/Xlib.h>
#include <X11/Intrinsic.h>

typedef struct {
    Display *display;
    Visual *visual;
    Colormap colormap;
    int depth;
    int visual_class;

    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;

    int red_shift;
    int green_shift;
    int blue_shift;

    int red_precision;
    int green_precision;
    int blue_precision;
} YkColorContext;

/* Initialize the visual-aware color context. */
int YkColorInit(
    YkColorContext *ctx,
    Display *display,
    Visual *visual,
    Colormap colormap,
    int depth
);

/* Parse an X11 color name or hexadecimal color string. */
int YkColorParse(
    YkColorContext *ctx,
    const char *name,
    XColor *color
);

/* Allocate a color and obtain its X11 pixel value. */
int YkColorAllocate(
    YkColorContext *ctx,
    XColor *color
);

/* Parse and allocate a color in one operation. */
int YkColorParseAllocate(
    YkColorContext *ctx,
    const char *name,
    XColor *color
);

/* Retrieve the actual RGB values of an allocated pixel. */
int YkColorQuery(
    YkColorContext *ctx,
    Pixel pixel,
    XColor *color
);

#endif

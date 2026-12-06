
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "yk/color.h"

/*
 * Decompose a visual channel mask into its bit shift and precision.
 *
 * Returns 1 for a valid contiguous mask, 0 otherwise.
 */
static int YkColorDecomposeMask(
    unsigned long mask,
    int *shift,
    int *precision
) {
    int s = 0;
    int p = 0;

    if (!mask || !shift || !precision)
        return 0;

    while (!(mask & 1UL)) {
        s++;
        mask >>= 1;
    }

    while (mask & 1UL) {
        p++;
        mask >>= 1;
    }

    /* Reject non-contiguous masks. */
    if (mask != 0)
        return 0;

    *shift = s;
    *precision = p;

    return 1;
}

/*
 * Convert a 16-bit XColor channel into the visual's pixel representation.
 */
static unsigned long YkColorPackChannel(
    unsigned short value,
    int shift,
    int precision
) {
    unsigned long component;

    component = (unsigned long)value >> (16 - precision);

    return component << shift;
}

/*
 * Convert a packed channel back into its representable 16-bit value.
 */
static unsigned short YkColorUnpackChannel(
    unsigned long pixel,
    unsigned long mask,
    int shift,
    int precision
) {
    unsigned long component;
    unsigned long maximum;

    component = (pixel & mask) >> shift;
    maximum = (1UL << precision) - 1UL;

    return (unsigned short)(
        (component * 65535UL + maximum / 2UL) / maximum
    );
}

/*
 * Initialize the color context.
 */
int YkColorInit(
    YkColorContext *ctx,
    Display *display,
    Visual *visual,
    Colormap colormap,
    int depth
) {
    if (!ctx || !display || !visual || depth <= 0)
        return 0;

    memset(ctx, 0, sizeof(*ctx));

    ctx->display = display;
    ctx->visual = visual;
    ctx->colormap = colormap;
    ctx->depth = depth;
    ctx->visual_class = visual->class;

    ctx->red_mask = visual->red_mask;
    ctx->green_mask = visual->green_mask;
    ctx->blue_mask = visual->blue_mask;

    /*
     * TrueColor pixels are constructed directly from visual masks.
     */
    if (visual->class == TrueColor) {
        unsigned long combined;

        combined = ctx->red_mask |
                   ctx->green_mask |
                   ctx->blue_mask;

        /* RGB masks must not overlap. */
        if ((ctx->red_mask & ctx->green_mask) ||
            (ctx->red_mask & ctx->blue_mask) ||
            (ctx->green_mask & ctx->blue_mask))
            return 0;

        /* All channel bits must fit inside the visual depth. */
        if (depth < (int)(sizeof(unsigned long) * 8) &&
            (combined >> depth) != 0)
            return 0;

        if (!YkColorDecomposeMask(
                ctx->red_mask,
                &ctx->red_shift,
                &ctx->red_precision))
            return 0;

        if (!YkColorDecomposeMask(
                ctx->green_mask,
                &ctx->green_shift,
                &ctx->green_precision))
            return 0;

        if (!YkColorDecomposeMask(
                ctx->blue_mask,
                &ctx->blue_shift,
                &ctx->blue_precision))
            return 0;

        /*
         * XColor channels are 16-bit.
         * Reject visuals requiring more precision than they can represent.
         */
        if (ctx->red_precision > 16 ||
            ctx->green_precision > 16 ||
            ctx->blue_precision > 16)
            return 0;
    }

    return 1;
}

/*
 * Parse an X11 color specification.
 *
 * Examples:
 *   #CED7E3
 *   LightBlue
 *   rgb:ce/d7/e3
 */
int YkColorParse(
    YkColorContext *ctx,
    const char *name,
    XColor *color
) {
    if (!ctx || !ctx->display || !name || !color)
        return 0;

    memset(color, 0, sizeof(*color));

    return XParseColor(
        ctx->display,
        ctx->colormap,
        name,
        color
    );
}

/*
 * Allocate an X11 color.
 *
 * TrueColor:
 *   Uses FVWM-style visual-mask conversion.
 *
 * Other visual classes:
 *   Delegates allocation to the X server.
 */
int YkColorAllocate(
    YkColorContext *ctx,
    XColor *color
) {
    if (!ctx || !ctx->display || !color)
        return 0;

    if (ctx->visual_class == TrueColor) {
        unsigned long pixel;

        pixel = YkColorPackChannel(
            color->red,
            ctx->red_shift,
            ctx->red_precision
        );

        pixel |= YkColorPackChannel(
            color->green,
            ctx->green_shift,
            ctx->green_precision
        );

        pixel |= YkColorPackChannel(
            color->blue,
            ctx->blue_shift,
            ctx->blue_precision
        );

        color->pixel = pixel;

        /*
         * Reflect the actual quantized RGB values.
         */
        color->red = YkColorUnpackChannel(
            pixel,
            ctx->red_mask,
            ctx->red_shift,
            ctx->red_precision
        );

        color->green = YkColorUnpackChannel(
            pixel,
            ctx->green_mask,
            ctx->green_shift,
            ctx->green_precision
        );

        color->blue = YkColorUnpackChannel(
            pixel,
            ctx->blue_mask,
            ctx->blue_shift,
            ctx->blue_precision
        );

        color->flags = DoRed | DoGreen | DoBlue;

        return 1;
    }

    /*
     * PseudoColor, DirectColor, StaticColor,
     * GrayScale and StaticGray.
     */
    return XAllocColor(
        ctx->display,
        ctx->colormap,
        color
    );
}

/*
 * Convenience function: parse and allocate.
 */
int YkColorParseAllocate(
    YkColorContext *ctx,
    const char *name,
    XColor *color
) {
    if (!YkColorParse(ctx, name, color))
        return 0;

    return YkColorAllocate(ctx, color);
}

/*
 * Query the actual RGB values represented by an X11 pixel.
 *
 * The supplied pixel must belong to the context's visual/colormap.
 */
int YkColorQuery(
    YkColorContext *ctx,
    Pixel pixel,
    XColor *color
) {
    if (!ctx || !ctx->display || !color)
        return 0;

    memset(color, 0, sizeof(*color));

    color->pixel = pixel;

    return XQueryColor(
        ctx->display,
        ctx->colormap,
        color
    );
}

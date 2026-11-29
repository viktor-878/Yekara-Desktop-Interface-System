
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xatom.h>

#include <Xm/XmAll.h>

#include "yk/style.h"
#include "yk/color.h"


/* Ensure the layout tag macro is available for modern OpenMotif matching */
#ifndef _MOTIF_DEFAULT_LOCALE_TAG
#define _MOTIF_DEFAULT_LOCALE_TAG "MOTIF_DEFAULT_LOCALE"
#endif


/* ==========================================================
   Yekara resource system
   ========================================================== */

static Atom YkResourceAtom;


/*
 * Root window used for automatic transient discovery.
 */
static Window YkRootWindow = None;


/*
 * Whether the Create/Map/Configure/Destroy dispatchers have
 * already been installed.
 */
static int YkDispatchersInstalled = 0;


/*
 * Original Xt event dispatchers.
 */
static XtEventDispatchProc YkOldCreateDispatcher = NULL;
static XtEventDispatchProc YkOldMapDispatcher = NULL;
static XtEventDispatchProc YkOldConfigureDispatcher = NULL;
static XtEventDispatchProc YkOldDestroyDispatcher = NULL;


/*
 * Cached global render table built from the current theme.
 */
static XmRenderTable YkGlobalRenderTable = NULL;


/* ==========================================================
   Theme structure
   ========================================================== */

typedef struct {
    Pixel background;
    Pixel foreground;
    Pixel highlight;
    Pixel shadow;

    char font_family[128];

    int font_size;
    int valid;
} YkTheme;


static YkTheme YkCurrentTheme;


/*
 * Active X11 color context.
 *
 * This is initialized from the actual visual, colormap and
 * depth of the application shell.
 */
static YkColorContext YkColors;
static int YkColorsInitialized = 0;


/* ==========================================================
   Known-window set
   ========================================================== */

typedef struct YkKnownWindow {
    Window window;
    struct YkKnownWindow *next;
} YkKnownWindow;


static YkKnownWindow *YkKnownWindows = NULL;


static int YkIsKnownWindow(Window window)
{
    YkKnownWindow *k;

    k = YkKnownWindows;

    while (k) {
        if (k->window == window)
            return 1;

        k = k->next;
    }

    return 0;
}


static void YkAddKnownWindow(Window window)
{
    YkKnownWindow *k;

    if (window == None)
        return;

    if (YkIsKnownWindow(window))
        return;

    k = calloc(1, sizeof(YkKnownWindow));

    if (!k)
        return;

    k->window = window;

    k->next = YkKnownWindows;

    YkKnownWindows = k;
}


static void YkRemoveKnownWindow(Window window)
{
    YkKnownWindow **current;
    YkKnownWindow *dead;

    current = &YkKnownWindows;

    while (*current) {

        if ((*current)->window == window) {
            dead = *current;

            *current = dead->next;

            free(dead);

            return;
        }

        current = &(*current)->next;
    }
}


/* ==========================================================
   Yekara transient/dialog system
   ========================================================== */

typedef struct YkTransientInfo {
    Window window;
    Window parent;

    int width;
    int height;

    struct YkTransientInfo *next;
} YkTransientInfo;


static YkTransientInfo *YkTransients = NULL;


/* ----------------------------------------------------------
   Find registered transient
---------------------------------------------------------- */

static YkTransientInfo *YkFindTransient(Window window)
{
    YkTransientInfo *info;

    info = YkTransients;

    while (info) {
        if (info->window == window)
            return info;

        info = info->next;
    }

    return NULL;
}


/* ----------------------------------------------------------
   Remove registered transient
---------------------------------------------------------- */

static void YkRemoveTransient(Window window)
{
    YkTransientInfo **current;
    YkTransientInfo *dead;

    current = &YkTransients;

    while (*current) {

        if ((*current)->window == window) {
            dead = *current;

            *current = dead->next;

            free(dead);

            YkRemoveKnownWindow(window);

            return;
        }

        current = &(*current)->next;
    }
}


/* ----------------------------------------------------------
   Restore original transient size
---------------------------------------------------------- */

static void YkRestoreTransientSize(
    Display *dpy,
    YkTransientInfo *info)
{
    XWindowAttributes attr;

    if (!dpy || !info)
        return;

    if (!XGetWindowAttributes(
            dpy,
            info->window,
            &attr))
    {
        return;
    }

    if (attr.width == info->width &&
        attr.height == info->height)
    {
        return;
    }

    XResizeWindow(
        dpy,
        info->window,
        info->width,
        info->height
    );
}


/* ----------------------------------------------------------
   Handle ConfigureNotify for a transient
---------------------------------------------------------- */

static void YkHandleTransientConfigure(
    Display *dpy,
    Window window)
{
    YkTransientInfo *info;

    info = YkFindTransient(window);

    if (!info)
        return;

    YkRestoreTransientSize(
        dpy,
        info
    );

    XFlush(dpy);
}


/* ==========================================================
   Color helpers
   ========================================================== */

/*
 * Initialize visual-aware color handling using the actual
 * top-level window attributes.
 */
static int YkInitColorContext(Widget widget)
{
    XWindowAttributes attr;
    Display *dpy;

    if (!widget)
        return 0;

    if (!XtIsRealized(widget))
        return 0;

    dpy = XtDisplay(widget);

    if (!XGetWindowAttributes(
            dpy,
            XtWindow(widget),
            &attr))
    {
        printf(
            "[Yk] failed to obtain window attributes\n"
        );

        return 0;
    }

    if (!YkColorInit(
            &YkColors,
            dpy,
            attr.visual,
            attr.colormap,
            attr.depth))
    {
        printf(
            "[Yk] failed to initialize color context\n"
        );

        return 0;
    }

    YkColorsInitialized = 1;

    printf(
        "[Yk] color context initialized: "
        "depth=%d visual=%d\n",
        attr.depth,
        attr.visual->class
    );

    return 1;
}


/*
 * Query RGB components from an actual X11 pixel.
 */
static void YkQueryRGB(
    Display *dpy,
    Pixel p,
    int *r,
    int *g,
    int *b)
{
    XColor c;

    (void)dpy;

    if (!YkColorsInitialized) {
        *r = 0;
        *g = 0;
        *b = 0;
        return;
    }

    if (!YkColorQuery(
            &YkColors,
            p,
            &c))
    {
        *r = 0;
        *g = 0;
        *b = 0;
        return;
    }

    *r = c.red >> 8;
    *g = c.green >> 8;
    *b = c.blue >> 8;
}


/*
 * Parse and allocate an X11 color.
 */
static Pixel YkAllocColorName(
    Display *dpy,
    const char *name)
{
    XColor color;

    if (!YkColorsInitialized)
        return BlackPixel(dpy, DefaultScreen(dpy));

    if (!YkColorParseAllocate(
            &YkColors,
            name,
            &color))
    {
        printf(
            "[Yk] warning: failed to allocate color '%s'\n",
            name
        );

        /*
         * Attempt a valid black allocation in the same
         * visual and colormap.
         */
        if (YkColorParseAllocate(
                &YkColors,
                "black",
                &color))
        {
            return color.pixel;
        }

        return 0;
    }

    return color.pixel;
}


/*
 * Allocate a color from 8-bit RGB components.
 */
static Pixel YkAllocRGB(
    Display *dpy,
    int r,
    int g,
    int b)
{
    XColor color;

    (void)dpy;

    if (!YkColorsInitialized)
        return 0;

    if (r < 0) r = 0;
    if (r > 255) r = 255;

    if (g < 0) g = 0;
    if (g > 255) g = 255;

    if (b < 0) b = 0;
    if (b > 255) b = 255;

    memset(&color, 0, sizeof(color));

    color.red   = (unsigned short)(r * 257);
    color.green = (unsigned short)(g * 257);
    color.blue  = (unsigned short)(b * 257);

    color.flags =
        DoRed |
        DoGreen |
        DoBlue;

    if (!YkColorAllocate(
            &YkColors,
            &color))
    {
        printf(
            "[Yk] warning: RGB allocation failed\n"
        );

        return 0;
    }

    return color.pixel;
}


/*
 * Calculate highlight and shadow pixels.
 */
static void YkComputeBevels(
    Display *dpy,
    Pixel bg,
    Pixel *hi,
    Pixel *sh)
{
    int r;
    int g;
    int b;

    int hr;
    int hg;
    int hb;

    int sr;
    int sg;
    int sb;

    int brightness;

    YkQueryRGB(
        dpy,
        bg,
        &r,
        &g,
        &b
    );

    brightness =
        (r * 299 +
         g * 587 +
         b * 114) / 10000;

    if (brightness >= 85) {

        hr = r * 0.80;
        hg = g * 0.80;
        hb = b * 0.80;

        sr = r * 0.60;
        sg = g * 0.60;
        sb = b * 0.60;
    }
    else {

        float highlight_strength = 0.59;
        float shadow_strength = 0.4375;

        hr =
            r +
            (255 - r) *
            highlight_strength;

        hg =
            g +
            (255 - g) *
            highlight_strength;

        hb =
            b +
            (255 - b) *
            highlight_strength;

        sr =
            r *
            (1 - shadow_strength);

        sg =
            g *
            (1 - shadow_strength);

        sb =
            b *
            (1 - shadow_strength);
    }

    *hi = YkAllocRGB(
        dpy,
        hr,
        hg,
        hb
    );

    *sh = YkAllocRGB(
        dpy,
        sr,
        sg,
        sb
    );
}


/* ==========================================================
   XRDB loader
   ========================================================== */

static XrmDatabase YkGetResourceDatabase(void)
{
    FILE *fp;

    char buffer[65536] = {0};

    size_t len;

    fp = popen(
        "xrdb -query",
        "r"
    );

    if (!fp) {
        printf(
            "[Yk] failed to execute xrdb\n"
        );

        return NULL;
    }

    len = fread(
        buffer,
        1,
        sizeof(buffer) - 1,
        fp
    );

    buffer[len] = '\0';

    pclose(fp);

    return XrmGetStringDatabase(buffer);
}


/* ==========================================================
   Theme building
   ========================================================== */

static YkTheme YkBuildTheme(Display *dpy)
{
    XrmDatabase db;

    XrmValue value;

    char *type;

    YkTheme t;

    memset(
        &t,
        0,
        sizeof(t)
    );

    db = YkGetResourceDatabase();

    if (!db)
        return t;


    /*
     * Background
     */
    if (XrmGetResource(
            db,
            "*background",
            "*Background",
            &type,
            &value))
    {
        t.background = YkAllocColorName(
            dpy,
            value.addr
        );
    }
    else {
        t.background = YkAllocColorName(
            dpy,
            "white"
        );
    }


    /*
     * Foreground
     */
    if (XrmGetResource(
            db,
            "*foreground",
            "*Foreground",
            &type,
            &value))
    {
        t.foreground = YkAllocColorName(
            dpy,
            value.addr
        );
    }
    else {
        t.foreground = YkAllocColorName(
            dpy,
            "black"
        );
    }


    /*
     * Font
     */
    if (XrmGetResource(
            db,
            "Yekara*Font",
            "Yekara.Font",
            &type,
            &value))
    {
        char name[128] = {0};
        char size_str[32] = {0};

        char *comma;

        comma = strchr(
            value.addr,
            ','
        );

        if (comma) {

            size_t len =
                comma - value.addr;

            if (len < sizeof(name)) {

                strncpy(
                    name,
                    value.addr,
                    len
                );

                name[len] = '\0';

                {
                    int end = (int)len - 1;

                    while (
                        end >= 0 &&
                        (
                            name[end] == ' ' ||
                            name[end] == '\t'
                        ))
                    {
                        name[end] = '\0';
                        end--;
                    }
                }

                strncpy(
                    t.font_family,
                    name,
                    sizeof(t.font_family) - 1
                );

                {
                    char *ptr = comma + 1;

                    while (
                        *ptr == ' ' ||
                        *ptr == '\t')
                    {
                        ptr++;
                    }

                    strncpy(
                        size_str,
                        ptr,
                        sizeof(size_str) - 1
                    );

                    t.font_size = atoi(size_str);

                    if (t.font_size <= 0)
                        t.font_size = 12;
                }
            }
        }
        else {
            printf(
                "[Yk] warning: "
                "Yekara*Font resource '%s' "
                "has no comma-separated size\n",
                value.addr
            );
        }
    }
    else {
        printf(
            "[Yk] note: no Yekara*Font resource "
            "found, font theme will not be applied\n"
        );
    }


    /*
     * Calculate bevel colors using allocated pixels.
     */
    YkComputeBevels(
        dpy,
        t.background,
        &t.highlight,
        &t.shadow
    );


    t.valid = 1;

    XrmDestroyDatabase(db);

    return t;
}


/* ==========================================================
   Apply Color + Font Theme recursively
   ========================================================== */

static void YkApplyColorsRecursive(
    Widget w,
    YkTheme *t,
    XmRenderTable table)
{
    if (!w ||
        !t ||
        !t->valid)
    {
        return;
    }

    XtPointer user_data = NULL;

    XtVaGetValues(
        w,
        XmNuserData,
        &user_data,
        NULL
    );

    if (user_data != YK_SKIP_THEME_FLAG) {

        XtVaSetValues(
            w,

            XmNbackground,
            t->background,

            XmNarmColor,
            t->background,

            XmNforeground,
            t->foreground,

            XmNtopShadowColor,
            t->highlight,

            XmNbottomShadowColor,
            t->shadow,

            NULL
        );
    }


    if (
        table &&
        (
            XtIsSubclass(
                w,
                xmPrimitiveWidgetClass
            ) ||

            XtIsSubclass(
                w,
                xmManagerWidgetClass
            ) ||

            XtIsSubclass(
                w,
                xmLabelGadgetClass
            )
        ))
    {
        XtVaSetValues(
            w,
            XmNrenderTable,
            table,
            NULL
        );

        if (
            XtIsSubclass(
                w,
                xmLabelWidgetClass
            ) ||

            XtIsSubclass(
                w,
                xmLabelGadgetClass
            ))
        {
            XmString current = NULL;

            XtVaGetValues(
                w,
                XmNlabelString,
                &current,
                NULL
            );

            if (current) {

                XtVaSetValues(
                    w,
                    XmNlabelString,
                    current,
                    NULL
                );

                XmStringFree(current);
            }
        }

        else if (
            XtIsSubclass(
                w,
                xmTextWidgetClass
            ) ||

            XtIsSubclass(
                w,
                xmTextFieldWidgetClass
            ))
        {
            XtVaSetValues(
                w,
                XmNtextRenderTable,
                table,
                NULL
            );

            char *current_txt = NULL;

            XtVaGetValues(
                w,
                XmNvalue,
                &current_txt,
                NULL
            );

            if (current_txt) {

                XtVaSetValues(
                    w,
                    XmNvalue,
                    current_txt,
                    NULL
                );

                XtFree(current_txt);
            }
        }

#ifdef YK_DEBUG_RENDERTABLE
        printf(
            "[Yk] visiting %s, isGadget=%d\n",
            XtName(w),
            XmIsGadget(w)
        );
#endif
    }


    if (XtIsComposite(w)) {

        Widget *children;

        Cardinal count;
        Cardinal i;

        XtVaGetValues(
            w,
            XmNchildren,
            &children,
            XmNnumChildren,
            &count,
            NULL
        );

        for (
            i = 0;
            i < count;
            i++)
        {
            YkApplyColorsRecursive(
                children[i],
                t,
                table
            );
        }
    }


    if (
        XtIsSubclass(
            w,
            xmCascadeButtonWidgetClass
        ) ||

        XtIsSubclass(
            w,
            xmCascadeButtonGadgetClass
        ))
    {
        Widget submenu = NULL;

        XtVaGetValues(
            w,
            XmNsubMenuId,
            &submenu,
            NULL
        );

        if (submenu) {

            YkApplyColorsRecursive(
                submenu,
                t,
                table
            );
        }
    }
}


/* ----------------------------------------------------------
   Apply the current theme to a single top-level X window.
---------------------------------------------------------- */

static void YkApplyThemeToWindow(
    Display *dpy,
    Window window)
{
    Widget widget;

    if (!dpy || window == None)
        return;

    if (!YkCurrentTheme.valid)
        return;

    widget = XtWindowToWidget(
        dpy,
        window
    );

    if (!widget)
        return;

    YkApplyColorsRecursive(
        widget,
        &YkCurrentTheme,
        YkGlobalRenderTable
    );

    XmUpdateDisplay(widget);
}


/* ----------------------------------------------------------
   Register an X11 transient
---------------------------------------------------------- */

static void YkRegisterTransient(
    Display *dpy,
    Window window,
    Window parent)
{
    XWindowAttributes attr;

    YkTransientInfo *info;

    if (!dpy ||
        window == None ||
        parent == None)
    {
        return;
    }

    if (window == parent)
        return;

    if (YkFindTransient(window))
        return;

    if (!XGetWindowAttributes(
            dpy,
            window,
            &attr))
    {
        return;
    }

    if (attr.root != YkRootWindow)
        return;

    info = calloc(
        1,
        sizeof(YkTransientInfo)
    );

    if (!info)
        return;

    info->window = window;
    info->parent = parent;

    info->width = attr.width;
    info->height = attr.height;

    info->next = YkTransients;
    YkTransients = info;

    YkAddKnownWindow(window);

    XSelectInput(
        dpy,
        window,
        StructureNotifyMask
    );

    YkApplyThemeToWindow(
        dpy,
        window
    );

    XFlush(dpy);
}


/* ----------------------------------------------------------
   Check WM_TRANSIENT_FOR
---------------------------------------------------------- */

static void YkCheckWindowForTransient(
    Display *dpy,
    Window window)
{
    Atom actual_type;

    int actual_format;

    unsigned long nitems;
    unsigned long bytes_after;

    unsigned char *data;

    Atom transient_atom;

    Window parent;

    if (!dpy || window == None)
        return;

    if (YkIsKnownWindow(window))
        return;

    transient_atom = XInternAtom(
        dpy,
        "WM_TRANSIENT_FOR",
        False
    );

    data = NULL;

    if (XGetWindowProperty(
            dpy,
            window,
            transient_atom,
            0,
            1,
            False,
            XA_WINDOW,
            &actual_type,
            &actual_format,
            &nitems,
            &bytes_after,
            &data) != Success)
    {
        return;
    }

    if (!data)
        return;

    if (actual_type != XA_WINDOW ||
        actual_format != 32 ||
        nitems < 1)
    {
        XFree(data);
        return;
    }

    parent = *(Window *)data;

    XFree(data);

    if (!YkIsKnownWindow(parent))
        return;

    YkRegisterTransient(
        dpy,
        window,
        parent
    );

    YkApplyThemeToWindow(
        dpy,
        window
    );
}


/* ----------------------------------------------------------
   Root CreateNotify observer
---------------------------------------------------------- */

static void YkObserveCreateNotify(XEvent *event)
{
    Display *dpy;

    if (!event ||
        event->type != CreateNotify)
    {
        return;
    }

    if (event->xcreatewindow.parent != YkRootWindow)
        return;

    dpy = event->xcreatewindow.display;

    YkCheckWindowForTransient(
        dpy,
        event->xcreatewindow.window
    );
}


/* ----------------------------------------------------------
   Root MapNotify observer
---------------------------------------------------------- */

static void YkObserveMapNotify(XEvent *event)
{
    Display *dpy;

    if (!event ||
        event->type != MapNotify)
    {
        return;
    }

    dpy = event->xmap.display;

    YkCheckWindowForTransient(
        dpy,
        event->xmap.window
    );
}


/* ----------------------------------------------------------
   CreateNotify Xt dispatcher
---------------------------------------------------------- */

static Boolean YkCreateDispatcher(XEvent *event)
{
    Boolean result = False;

    YkObserveCreateNotify(event);

    if (YkOldCreateDispatcher)
        result = YkOldCreateDispatcher(event);

    return result;
}


/* ----------------------------------------------------------
   MapNotify Xt dispatcher
---------------------------------------------------------- */

static Boolean YkMapDispatcher(XEvent *event)
{
    Boolean result = False;

    if (event && event->type == MapNotify) {

        Window window = event->xmap.window;
        Display *dpy = event->xmap.display;

        YkObserveMapNotify(event);

        if (YkIsKnownWindow(window) &&
            !YkFindTransient(window))
        {
            YkApplyThemeToWindow(
                dpy,
                window
            );
        }
    }

    if (YkOldMapDispatcher)
        result = YkOldMapDispatcher(event);

    return result;
}


/* ----------------------------------------------------------
   ConfigureNotify Xt dispatcher
---------------------------------------------------------- */

static Boolean YkConfigureDispatcher(XEvent *event)
{
    Boolean result = False;

    if (event &&
        event->type == ConfigureNotify)
    {
        YkHandleTransientConfigure(
            event->xconfigure.display,
            event->xconfigure.window
        );
    }

    if (YkOldConfigureDispatcher)
        result = YkOldConfigureDispatcher(event);

    return result;
}


/* ----------------------------------------------------------
   DestroyNotify Xt dispatcher
---------------------------------------------------------- */

static Boolean YkDestroyDispatcher(XEvent *event)
{
    Boolean result = False;

    if (event &&
        event->type == DestroyNotify)
    {
        YkRemoveTransient(
            event->xdestroywindow.window
        );
    }

    if (YkOldDestroyDispatcher)
        result = YkOldDestroyDispatcher(event);

    return result;
}


/* ==========================================================
   Reload resources
   ========================================================== */

void YkReloadResources(Widget winTopLevel)
{
    Display *dpy;

    XmRenderTable global_table = NULL;

    if (!winTopLevel)
        return;

    dpy = XtDisplay(winTopLevel);


    /*
     * Initialize visual-aware color handling before
     * building the theme.
     */
    if (!YkInitColorContext(winTopLevel)) {

        printf(
            "[Yk] resource reload aborted: "
            "color initialization failed\n"
        );

        return;
    }


    YkCurrentTheme = YkBuildTheme(dpy);


    if (YkCurrentTheme.font_family[0] != '\0') {

        Arg args[6];

        int n = 0;

        XtSetArg(
            args[n],
            XmNfontType,
            XmFONT_IS_XFT
        );

        n++;

        XtSetArg(
            args[n],
            XmNfontName,
            YkCurrentTheme.font_family
        );

        n++;

        XtSetArg(
            args[n],
            XmNfontStyle,
            "regular"
        );

        n++;

        XtSetArg(
            args[n],
            XmNfontSize,
            YkCurrentTheme.font_size
        );

        n++;

        XtSetArg(
            args[n],
            XmNrenditionForeground,
            YkCurrentTheme.foreground
        );

        n++;


        XmRendition rendDefault =
            XmRenditionCreate(
                winTopLevel,
                XmFONTLIST_DEFAULT_TAG,
                args,
                n
            );

        XmRendition rendLocale =
            XmRenditionCreate(
                winTopLevel,
                _MOTIF_DEFAULT_LOCALE_TAG,
                args,
                n
            );


        if (rendDefault && rendLocale) {

            XmRendition rends[2] = {
                rendDefault,
                rendLocale
            };

            global_table =
                XmRenderTableAddRenditions(
                    NULL,
                    rends,
                    2,
                    XmMERGE_REPLACE
                );

            XmRenditionFree(rendDefault);
            XmRenditionFree(rendLocale);

            if (!global_table) {
                printf(
                    "[Yk] warning: "
                    "XmRenderTableAddRenditions "
                    "failed\n"
                );
            }
        }
        else {
            printf(
                "[Yk] warning: "
                "XmRenditionCreate failed "
                "for family '%s', size %d\n",
                YkCurrentTheme.font_family,
                YkCurrentTheme.font_size
            );
        }
    }


    YkApplyColorsRecursive(
        winTopLevel,
        &YkCurrentTheme,
        global_table
    );


    /*
     * Cache the render table so newly discovered transients
     * can use it.
     */
    if (YkGlobalRenderTable)
        XmRenderTableFree(YkGlobalRenderTable);

    YkGlobalRenderTable = global_table;


    XmUpdateDisplay(winTopLevel);
}


/* ==========================================================
   Resource IPC handler
   ========================================================== */

void YkPropertyHandler(
    Widget w,
    XtPointer client_data,
    XEvent *event,
    Boolean *cont)
{
    Widget targetWidget;

    (void)client_data;

    *cont = True;

    if (
        event->type == ClientMessage &&
        event->xclient.message_type == YkResourceAtom)
    {
        targetWidget = XtWindowToWidget(
            event->xclient.display,
            event->xclient.window
        );

        YkReloadResources(
            targetWidget ?
                targetWidget :
                w
        );
    }
}


/* ==========================================================
   Resource system initialization
   ========================================================== */

void YkResourceSysInit(Widget winTopLevel)
{
    Display *dpy;

    Window root;

    Window appWindow;

    if (!winTopLevel)
        return;

    dpy = XtDisplay(winTopLevel);


    /*
     * The application shell must be realized because its
     * X window is needed as the WM_TRANSIENT_FOR target.
     */
    if (!XtIsRealized(winTopLevel))
        XtRealizeWidget(winTopLevel);

    appWindow = XtWindow(winTopLevel);

    if (appWindow == None) {

        printf(
            "[Yk] warning: top-level has no X window\n"
        );

        return;
    }

    YkAddKnownWindow(appWindow);


    /*
     * Resource reload atom.
     */
    YkResourceAtom = XInternAtom(
        dpy,
        "_YK_RESOURCE_SYSTEM",
        False
    );


    /*
     * Find root.
     */
    root = DefaultRootWindow(dpy);

    YkRootWindow = root;


    /*
     * Listen for resource reload ClientMessages.
     */
    XtAddEventHandler(
        winTopLevel,
        NoEventMask,
        True,
        YkPropertyHandler,
        NULL
    );


    /*
     * Observe root window hierarchy changes.
     */
    XSelectInput(
        dpy,
        root,
        SubstructureNotifyMask
    );


    /*
     * Install event observers only once.
     */
    if (!YkDispatchersInstalled) {

        YkOldCreateDispatcher =
            XtSetEventDispatcher(
                dpy,
                CreateNotify,
                YkCreateDispatcher
            );

        YkOldMapDispatcher =
            XtSetEventDispatcher(
                dpy,
                MapNotify,
                YkMapDispatcher
            );

        YkOldConfigureDispatcher =
            XtSetEventDispatcher(
                dpy,
                ConfigureNotify,
                YkConfigureDispatcher
            );

        YkOldDestroyDispatcher =
            XtSetEventDispatcher(
                dpy,
                DestroyNotify,
                YkDestroyDispatcher
            );

        YkDispatchersInstalled = 1;
    }

    XFlush(dpy);
}


/* ==========================================================
   Send resource reload event
   ========================================================== */

void YkSendReloadEvent(Display *display)
{
    XClientMessageEvent ev;

    Window root;

    Window root_return;
    Window parent_return;

    Window *children = NULL;

    unsigned int num_children = 0;

    if (!display)
        return;

    memset(
        &ev,
        0,
        sizeof(ev)
    );

    root = DefaultRootWindow(display);

    ev.type = ClientMessage;
    ev.display = display;
    ev.message_type = YkResourceAtom;
    ev.format = 32;


    if (XQueryTree(
            display,
            root,
            &root_return,
            &parent_return,
            &children,
            &num_children))
    {
        unsigned int i;

        for (
            i = 0;
            i < num_children;
            i++)
        {
            ev.window = children[i];

            XSendEvent(
                display,
                children[i],
                False,
                NoEventMask,
                (XEvent *)&ev
            );
        }

        if (children)
            XFree(children);
    }

    XFlush(display);
}

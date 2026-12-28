#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ac::linux_x11 {

// Minimal X11 C ABI types so Linux builds cleanly without libx11-dev / libpng-dev headers!
struct Display;
using XID = unsigned long;
using Window = XID;
using Drawable = XID;
using Colormap = XID;
using Pixmap = XID;
using Cursor = XID;
using Atom = unsigned long;
using VisualID = unsigned long;
using XserverRegion = XID;
using Bool = int;
using Status = int;
using GC = void*;
using Visual = void;

struct XVisualInfo {
    Visual* visual;
    VisualID visualid;
    int screen;
    int depth;
    int c_class;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
    int colormap_size;
    int bits_per_rgb;
};

struct XSetWindowAttributes {
    Pixmap background_pixmap;
    unsigned long background_pixel;
    Pixmap border_pixmap;
    unsigned long border_pixel;
    int bit_gravity;
    int win_gravity;
    int backing_store;
    unsigned long backing_planes;
    unsigned long backing_pixel;
    Bool save_under;
    long event_mask;
    long do_not_propagate_mask;
    Bool override_redirect;
    Colormap colormap;
    Cursor cursor;
};

struct XRectangle {
    short x, y;
    unsigned short width, height;
};

struct XFixesCursorImage {
    short x;
    short y;
    unsigned short width;
    unsigned short height;
    unsigned short xhot;
    unsigned short yhot;
    unsigned long cursor_serial;
    unsigned long* pixels;
};

struct XImage {
    int width, height;
    int xoffset;
    int format;
    char* data;
    int byte_order;
    int bitmap_unit;
    int bitmap_bit_order;
    int bitmap_pad;
    int depth;
    int bytes_per_line;
    int bits_per_pixel;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
    void* obdata;
    struct {
        void* create_image;
        int (*destroy_image)(XImage*);
        void* get_pixel;
        void* put_pixel;
        void* sub_image;
        void* add_pixel;
    } f;
};

struct XColor {
    unsigned long pixel;
    unsigned short red, green, blue;
    char flags;
    char pad;
};

struct XKeyEvent {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window window;
    Window root;
    Window subwindow;
    unsigned long time;
    int x, y;
    int x_root, y_root;
    unsigned int state;
    unsigned int keycode;
    Bool same_screen;
};

struct XErrorEvent {
    int type;
    Display* display;
    XID resourceid;
    unsigned long serial;
    unsigned char error_code;
    unsigned char request_code;
    unsigned char minor_code;
};

struct XButtonEvent {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window window;
    Window root;
    Window subwindow;
    unsigned long time;
    int x, y;
    int x_root, y_root;
    unsigned int state;
    unsigned int button;
    Bool same_screen;
};

struct XMotionEvent {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window window;
    Window root;
    Window subwindow;
    unsigned long time;
    int x, y;
    int x_root, y_root;
    unsigned int state;
    char is_hint;
    Bool same_screen;
};

struct XConfigureEvent {
    int type;
    unsigned long serial;
    Bool send_event;
    Display* display;
    Window event;
    Window window;
    int x, y;
    int width, height;
    int border_width;
    Window above;
    Bool override_redirect;
};

struct XEvent {
    union {
        int type;
        XKeyEvent xkey;
        XButtonEvent xbutton;
        XMotionEvent xmotion;
        XConfigureEvent xconfigure;
        long pad[24];
    };
};

// X11 Constants
constexpr int kTrueColor = 4;
constexpr int kInputOutput = 1;
constexpr int kZPixmap = 2;
constexpr int kAllocNone = 0;
constexpr int kShapeInput = 2;
constexpr int kPropModeReplace = 0;
constexpr Atom kXA_ATOM = 4;
constexpr unsigned long kCWBackPixel = 1UL << 1;
constexpr unsigned long kCWBorderPixel = 1UL << 3;
constexpr unsigned long kCWSaveUnder = 1UL << 10;
constexpr unsigned long kCWOverrideRedirect = 1UL << 9;
constexpr unsigned long kCWColormap = 1UL << 13;
constexpr unsigned long kButton1Mask = 1U << 8;
constexpr unsigned long kButton2Mask = 1U << 9;
constexpr unsigned long kButton3Mask = 1U << 10;
constexpr unsigned int kControlMask = 1U << 2;
constexpr unsigned int kMod1Mask = 1U << 3;
constexpr int kKeyPress = 2;
constexpr int kButtonPress = 4;
constexpr int kButtonRelease = 5;
constexpr int kMotionNotify = 6;
constexpr int kConfigureNotify = 22;
constexpr int kClientMessage = 33;
constexpr long kButtonPressMask = 1L << 2;
constexpr long kButtonReleaseMask = 1L << 3;
constexpr long kPointerMotionMask = 1L << 6;
constexpr long kStructureNotifyMask = 1L << 17;
constexpr int kGrabModeAsync = 1;

struct X11Api {
    void* libX11 = nullptr;
    void* libXfixes = nullptr;
    void* libPng = nullptr;

    Display* (*XOpenDisplay)(const char*) = nullptr;
    int (*XCloseDisplay)(Display*) = nullptr;
    int (*XDefaultScreen)(Display*) = nullptr;
    Window (*XRootWindow)(Display*, int) = nullptr;
    int (*XDisplayWidth)(Display*, int) = nullptr;
    int (*XDisplayHeight)(Display*, int) = nullptr;
    Status (*XMatchVisualInfo)(Display*, int, int, int, XVisualInfo*) = nullptr;
    Colormap (*XCreateColormap)(Display*, Window, Visual*, int) = nullptr;
    int (*XFreeColormap)(Display*, Colormap) = nullptr;
    Window (*XCreateWindow)(Display*, Window, int, int, unsigned int, unsigned int,
                            unsigned int, int, unsigned int, Visual*, unsigned long, XSetWindowAttributes*) = nullptr;
    int (*XDestroyWindow)(Display*, Window) = nullptr;
    int (*XMapWindow)(Display*, Window) = nullptr;
    int (*XUnmapWindow)(Display*, Window) = nullptr;
    int (*XMoveResizeWindow)(Display*, Window, int, int, unsigned int, unsigned int) = nullptr;
    int (*XRaiseWindow)(Display*, Window) = nullptr;
    int (*XFlush)(Display*) = nullptr;
    int (*XSync)(Display*, Bool) = nullptr;
    int (*XPending)(Display*) = nullptr;
    int (*XNextEvent)(Display*, XEvent*) = nullptr;
    GC (*XCreateGC)(Display*, Drawable, unsigned long, void*) = nullptr;
    int (*XFreeGC)(Display*, GC) = nullptr;
    XImage* (*XCreateImage)(Display*, Visual*, unsigned int, int, int, char*,
                            unsigned int, unsigned int, int, int) = nullptr;
    int (*XPutImage)(Display*, Drawable, GC, XImage*, int, int, int, int, unsigned int, unsigned int) = nullptr;
    Bool (*XQueryPointer)(Display*, Window, Window*, Window*, int*, int*, int*, int*, unsigned int*) = nullptr;
    Atom (*XInternAtom)(Display*, const char*, Bool) = nullptr;
    int (*XChangeProperty)(Display*, Window, Atom, Atom, int, int, const unsigned char*, int) = nullptr;
    unsigned char (*XKeysymToKeycode)(Display*, unsigned long) = nullptr;
    int (*XGrabKey)(Display*, int, unsigned int, Window, Bool, int, int) = nullptr;
    int (*XUngrabKey)(Display*, int, unsigned int, Window) = nullptr;
    int (*XSetErrorHandler)(int (*)(Display*, XErrorEvent*)) = nullptr;
    Pixmap (*XCreateBitmapFromData)(Display*, Drawable, const char*, unsigned int, unsigned int) = nullptr;
    int (*XFreePixmap)(Display*, Pixmap) = nullptr;
    Cursor (*XCreatePixmapCursor)(Display*, Pixmap, Pixmap, XColor*, XColor*, unsigned int, unsigned int) = nullptr;
    int (*XFreeCursor)(Display*, Cursor) = nullptr;
    int (*XFree)(void*) = nullptr;
    int (*XDefineCursor)(Display*, Window, Cursor) = nullptr;
    int (*XUndefineCursor)(Display*, Window) = nullptr;
    int (*XStoreName)(Display*, Window, const char*) = nullptr;
    int (*XSelectInput)(Display*, Window, long) = nullptr;
    Status (*XSetWMProtocols)(Display*, Window, Atom*, int) = nullptr;
    Window (*XCreateSimpleWindow)(Display*, Window, int, int, unsigned int, unsigned int,
                                  unsigned int, unsigned long, unsigned long) = nullptr;

    // Xfixes
    XserverRegion (*XFixesCreateRegion)(Display*, XRectangle*, int) = nullptr;
    void (*XFixesDestroyRegion)(Display*, XserverRegion) = nullptr;
    void (*XFixesSetWindowShapeRegion)(Display*, Window, int, int, int, XserverRegion) = nullptr;
    XFixesCursorImage* (*XFixesGetCursorImage)(Display*) = nullptr;

    bool load();
    void unload();
    bool hasCoreX11() const;
    bool hasXfixes() const;
};

bool decodePngWithLibPng(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra);

} // namespace ac::linux_x11

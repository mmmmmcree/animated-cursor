#include "x11_loader.h"

#include <dlfcn.h>
#include <csetjmp>
#include <cstring>
#include <vector>

namespace ac::linux_x11 {

namespace {

template <typename Fn>
void bindSym(void* handle, const char* name, Fn& out) {
    void* sym = dlsym(handle, name);
    std::memcpy(&out, &sym, sizeof(out));
}

} // namespace

bool X11Api::load() {
    libX11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (!libX11) return false;

    bindSym(libX11, "XOpenDisplay", XOpenDisplay);
    bindSym(libX11, "XCloseDisplay", XCloseDisplay);
    bindSym(libX11, "XDefaultScreen", XDefaultScreen);
    bindSym(libX11, "XRootWindow", XRootWindow);
    bindSym(libX11, "XDisplayWidth", XDisplayWidth);
    bindSym(libX11, "XDisplayHeight", XDisplayHeight);
    bindSym(libX11, "XMatchVisualInfo", XMatchVisualInfo);
    bindSym(libX11, "XCreateColormap", XCreateColormap);
    bindSym(libX11, "XFreeColormap", XFreeColormap);
    bindSym(libX11, "XCreateWindow", XCreateWindow);
    bindSym(libX11, "XDestroyWindow", XDestroyWindow);
    bindSym(libX11, "XMapWindow", XMapWindow);
    bindSym(libX11, "XUnmapWindow", XUnmapWindow);
    bindSym(libX11, "XMoveResizeWindow", XMoveResizeWindow);
    bindSym(libX11, "XRaiseWindow", XRaiseWindow);
    bindSym(libX11, "XFlush", XFlush);
    bindSym(libX11, "XSync", XSync);
    bindSym(libX11, "XPending", XPending);
    bindSym(libX11, "XNextEvent", XNextEvent);
    bindSym(libX11, "XCreateGC", XCreateGC);
    bindSym(libX11, "XFreeGC", XFreeGC);
    bindSym(libX11, "XCreateImage", XCreateImage);
    bindSym(libX11, "XPutImage", XPutImage);
    bindSym(libX11, "XQueryPointer", XQueryPointer);
    bindSym(libX11, "XInternAtom", XInternAtom);
    bindSym(libX11, "XChangeProperty", XChangeProperty);
    bindSym(libX11, "XKeysymToKeycode", XKeysymToKeycode);
    bindSym(libX11, "XGrabKey", XGrabKey);
    bindSym(libX11, "XUngrabKey", XUngrabKey);
    bindSym(libX11, "XSetErrorHandler", XSetErrorHandler);
    bindSym(libX11, "XCreateBitmapFromData", XCreateBitmapFromData);
    bindSym(libX11, "XFreePixmap", XFreePixmap);
    bindSym(libX11, "XCreatePixmapCursor", XCreatePixmapCursor);
    bindSym(libX11, "XFreeCursor", XFreeCursor);
    bindSym(libX11, "XFree", XFree);
    bindSym(libX11, "XDefineCursor", XDefineCursor);
    bindSym(libX11, "XUndefineCursor", XUndefineCursor);
    bindSym(libX11, "XStoreName", XStoreName);
    bindSym(libX11, "XSelectInput", XSelectInput);
    bindSym(libX11, "XSetWMProtocols", XSetWMProtocols);
    bindSym(libX11, "XCreateSimpleWindow", XCreateSimpleWindow);

    libXfixes = dlopen("libXfixes.so.3", RTLD_LAZY | RTLD_LOCAL);
    if (libXfixes) {
        bindSym(libXfixes, "XFixesCreateRegion", XFixesCreateRegion);
        bindSym(libXfixes, "XFixesDestroyRegion", XFixesDestroyRegion);
        bindSym(libXfixes, "XFixesSetWindowShapeRegion", XFixesSetWindowShapeRegion);
        bindSym(libXfixes, "XFixesGetCursorImage", XFixesGetCursorImage);
    }

    return hasCoreX11();
}

void X11Api::unload() {
    if (libXfixes) { dlclose(libXfixes); libXfixes = nullptr; }
    if (libX11) { dlclose(libX11); libX11 = nullptr; }
}

bool X11Api::hasCoreX11() const {
    return XOpenDisplay && XCloseDisplay && XDefaultScreen && XRootWindow &&
           XDisplayWidth && XDisplayHeight && XMatchVisualInfo && XCreateColormap &&
           XCreateWindow && XDestroyWindow && XMapWindow && XUnmapWindow &&
           XMoveResizeWindow && XCreateGC && XFreeGC && XCreateImage && XPutImage &&
           XQueryPointer && XFlush && XSync;
}

bool X11Api::hasXfixes() const {
    return XFixesCreateRegion && XFixesDestroyRegion && XFixesSetWindowShapeRegion;
}

bool decodePngWithLibPng(const uint8_t* data, size_t size, int& w, int& h, std::vector<uint8_t>& outPbgra) {
    if (!data || size < 8) return false;
    void* lib = dlopen("libpng16.so.16", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return false;

    using png_structp = void*;
    using png_infop = void*;
    using png_rw_ptr = void (*)(png_structp, uint8_t*, size_t);

    png_structp (*create_read)(const char*, void*, void*, void*) = nullptr;
    png_infop (*create_info)(png_structp) = nullptr;
    void (*destroy_read)(png_structp*, png_infop*, png_infop*) = nullptr;
    void (*set_read_fn)(png_structp, void*, png_rw_ptr) = nullptr;
    void* (*get_io_ptr)(png_structp) = nullptr;
    void (*read_info)(png_structp, png_infop) = nullptr;
    uint32_t (*get_w)(png_structp, png_infop) = nullptr;
    uint32_t (*get_h)(png_structp, png_infop) = nullptr;
    uint8_t (*get_ct)(png_structp, png_infop) = nullptr;
    uint8_t (*get_bd)(png_structp, png_infop) = nullptr;
    void (*set_strip_16)(png_structp) = nullptr;
    void (*set_palette_rgb)(png_structp) = nullptr;
    void (*set_expand_gray)(png_structp) = nullptr;
    void (*set_filler)(png_structp, uint32_t, int) = nullptr;
    void (*set_gray_rgb)(png_structp) = nullptr;
    void (*set_bgr)(png_structp) = nullptr;
    void (*set_tRNS_alpha)(png_structp) = nullptr;
    uint32_t (*get_valid)(png_structp, png_infop, uint32_t) = nullptr;
    void (*read_update)(png_structp, png_infop) = nullptr;
    void (*read_image)(png_structp, uint8_t**) = nullptr;

    bindSym(lib, "png_create_read_struct", create_read);
    bindSym(lib, "png_create_info_struct", create_info);
    bindSym(lib, "png_destroy_read_struct", destroy_read);
    bindSym(lib, "png_set_read_fn", set_read_fn);
    bindSym(lib, "png_get_io_ptr", get_io_ptr);
    bindSym(lib, "png_read_info", read_info);
    bindSym(lib, "png_get_image_width", get_w);
    bindSym(lib, "png_get_image_height", get_h);
    bindSym(lib, "png_get_color_type", get_ct);
    bindSym(lib, "png_get_bit_depth", get_bd);
    bindSym(lib, "png_set_strip_16", set_strip_16);
    bindSym(lib, "png_set_palette_to_rgb", set_palette_rgb);
    bindSym(lib, "png_set_expand_gray_1_2_4_to_8", set_expand_gray);
    bindSym(lib, "png_set_filler", set_filler);
    bindSym(lib, "png_set_gray_to_rgb", set_gray_rgb);
    bindSym(lib, "png_set_bgr", set_bgr);
    bindSym(lib, "png_set_tRNS_to_alpha", set_tRNS_alpha);
    bindSym(lib, "png_get_valid", get_valid);
    bindSym(lib, "png_read_update_info", read_update);
    bindSym(lib, "png_read_image", read_image);

    if (!create_read || !create_info || !destroy_read || !set_read_fn || !get_io_ptr ||
        !read_info || !get_w || !get_h || !get_ct || !get_bd || !read_update || !read_image) {
        dlclose(lib);
        return false;
    }

    struct MemReader {
        const uint8_t* ptr;
        size_t len;
        size_t off;
        void* (*getIo)(void*);
    } reader{data, size, 0, get_io_ptr};

    png_structp png = create_read("1.6.0", nullptr, nullptr, nullptr);
    if (!png) { dlclose(lib); return false; }
    png_infop info = create_info(png);
    if (!info) { destroy_read(&png, nullptr, nullptr); dlclose(lib); return false; }

    auto readCb = [](png_structp ps, uint8_t* out, size_t n) {
        // Use thread-local reader fallback for libpng callback ABI simplicity.
        (void)ps; (void)out; (void)n;
    };
    (void)readCb;
    static thread_local MemReader* tlReader = nullptr;
    tlReader = &reader;
    auto readFn = [](png_structp, uint8_t* out, size_t n) {
        if (!tlReader || tlReader->off + n > tlReader->len) {
            std::memset(out, 0, n);
            return;
        }
        std::memcpy(out, tlReader->ptr + tlReader->off, n);
        tlReader->off += n;
    };

    set_read_fn(png, &reader, readFn);
    read_info(png, info);

    uint32_t iw = get_w(png, info);
    uint32_t ih = get_h(png, info);
    uint8_t bd = get_bd(png, info);
    uint8_t ct = get_ct(png, info);

    if (bd == 16 && set_strip_16) set_strip_16(png);
    if (ct == 3 && set_palette_rgb) set_palette_rgb(png);
    if (ct == 0 && bd < 8 && set_expand_gray) set_expand_gray(png);
    if (get_valid && set_tRNS_alpha && get_valid(png, info, 0x0010u)) set_tRNS_alpha(png);
    if ((ct == 2 || ct == 0 || ct == 3) && set_filler) set_filler(png, 0xFF, 1 /*PNG_FILLER_AFTER*/);
    if ((ct == 0 || ct == 4) && set_gray_rgb) set_gray_rgb(png);
    if (set_bgr) set_bgr(png);
    read_update(png, info);

    w = static_cast<int>(iw);
    h = static_cast<int>(ih);
    outPbgra.resize(static_cast<size_t>(iw) * ih * 4);
    std::vector<uint8_t*> rows(ih);
    for (uint32_t y = 0; y < ih; ++y) rows[y] = outPbgra.data() + static_cast<size_t>(y) * iw * 4;
    read_image(png, rows.data());

    // Premultiply RGB by Alpha
    const size_t pxCount = static_cast<size_t>(iw) * ih;
    for (size_t i = 0; i < pxCount; ++i) {
        uint8_t* p = outPbgra.data() + i * 4;
        uint32_t a = p[3];
        if (a == 0) p[0] = p[1] = p[2] = 0;
        else if (a < 255) {
            p[0] = static_cast<uint8_t>((p[0] * a + 127) / 255);
            p[1] = static_cast<uint8_t>((p[1] * a + 127) / 255);
            p[2] = static_cast<uint8_t>((p[2] * a + 127) / 255);
        }
    }

    tlReader = nullptr;
    destroy_read(&png, &info, nullptr);
    dlclose(lib);
    return true;
}

} // namespace ac::linux_x11

#include "pointer.h"
#include <cstdlib>
#include <dlfcn.h>
namespace gk::rt {
// The few calls we need, found at run time: no build dependency, and no X11 is simply "no".
struct Pointer::X {
    void* lib = nullptr; void* d = nullptr; unsigned long root = 0;
    void* (*open)(const char*) = nullptr; int (*close)(void*) = nullptr; unsigned long (*rootOf)(void*) = nullptr; int (*flush)(void*) = nullptr; int (*sync)(void*, int) = nullptr;
    int (*query)(void*, unsigned long, unsigned long*, unsigned long*, int*, int*, int*, int*, unsigned*) = nullptr; int (*warp)(void*, unsigned long, unsigned long, int, int, unsigned, unsigned, int, int) = nullptr;
    ~X() { if (d && close) close(d); if (lib) dlclose(lib); }
};
Pointer::Pointer() = default; Pointer::~Pointer() = default;
bool Pointer::hold(float& dx, float& dy) {
    dx = dy = 0; if (broken_) return false;
#ifdef __linux__
    if (!x_) {
        x_ = std::make_unique<X>(); X& x = *x_; if (!std::getenv("DISPLAY") || !(x.lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL))) { broken_ = true; return false; }
        auto f = [&](auto& p, const char* n) { p = reinterpret_cast<std::remove_reference_t<decltype(p)>>(dlsym(x.lib, n)); return p != nullptr; };
        if (!f(x.open, "XOpenDisplay") || !f(x.close, "XCloseDisplay") || !f(x.rootOf, "XDefaultRootWindow") || !f(x.flush, "XFlush") || !f(x.sync, "XSync") || !f(x.query, "XQueryPointer") || !f(x.warp, "XWarpPointer") || !(x.d = x.open(nullptr))) { broken_ = true; return false; }
        x.root = x.rootOf(x.d);
    }
    X& x = *x_; unsigned long a, b; int rx = 0, ry = 0, wx, wy; unsigned m; if (!x.query(x.d, x.root, &a, &b, &rx, &ry, &wx, &wy, &m)) return false;
    if (!held_) { held_ = true; cx_ = rx; cy_ = ry; still_ = 0; return true; }
    dx = (float)(rx - cx_); dy = (float)(ry - cy_);
    if (rx != cx_ || ry != cy_) {
        x.warp(x.d, 0, x.root, 0, 0, 0, 0, cx_, cy_); x.sync(x.d, 0); int qx = 0, qy = 0; x.query(x.d, x.root, &a, &b, &qx, &qy, &wx, &wy, &m);
        if (std::abs(qx - cx_) > 60 || std::abs(qy - cy_) > 60) { if (++still_ > 5) { broken_ = true; dx = dy = 0; return false; } } else still_ = 0;      // it won't stay: this is a Wayland session
    }
    return true;
#else
    broken_ = true; return false;
#endif
}
void Pointer::release() { held_ = false; }
}

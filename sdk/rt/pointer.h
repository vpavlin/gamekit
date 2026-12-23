#pragma once
// Looking around with the mouse. A QML view can't hold the pointer in place, so it asks us: while it does,
// we read how far the pointer went and put it back. Works on X11; elsewhere (Wayland, macOS) it says no
// and the view looks around another way.
#include <memory>
namespace gk::rt {
class Pointer {
public:
    Pointer(); ~Pointer();
    bool hold(float& dx, float& dy);     // since the last call, in pixels; false: not possible here
    void release();
private:
    struct X; std::unique_ptr<X> x_; bool held_ = false, broken_ = false; int cx_ = 0, cy_ = 0, still_ = 0;
};
}

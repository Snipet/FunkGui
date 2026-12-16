#pragma once

// Internal to src/desktop/ (not API): the native display BgfxContext pairs with the windows it is given
// (gpu/NativeSurface.h nativeDisplay()), and the hold on a closed window until bgfx has let its view go. Main thread.

#include <functional>

namespace funkgui::desktop::detail
{
    // Linux: the X11 Display* of SDL's connection; else nullptr. Set before a window registers, cleared after the last
    // window was released.
    void setNativeDisplay(void* display);

    // v0.29.0: runs `destroy` (the SDL window's destruction) once BgfxContext no longer holds the view `nwh`
    // (retainRenderView .. releaseRenderView: until bgfx has run the last command that names it, two frames after its
    // release, or at bgfx's shutdown), or at once when it holds it no more.
    void destroyWhenReleased(void* nwh, std::function<void()> destroy);
}

#include "DesktopSurface.h"

#include <funkgui/gpu/NativeSurface.h>

#include <utility>
#include <vector>

// The three functions of gpu/NativeSurface.h that BgfxContext calls, for a build without JUCE (v0.28.0). With JUCE
// they are defined beside the render views (src/gpu/NativeSurface.mm, src/gpu/linux/, src/gpu/win/), which this build
// does not compile; the rest of that header (render views as children of a JUCE peer) is not defined here, and
// nothing in a JUCE-free FunkGui::gpu calls it.
//
// - nativeDisplay(): what bgfx's PlatformData::ndt pairs with the window. Linux: the X11 Display* of SDL's own
//   connection, on which SDL made the windows (HostWindow sets it); nullptr on macOS and Windows, and on Linux before
//   a window is open, where BgfxContext then refuses to start.
// - retainRenderView() and releaseRenderView() (v0.29.0): a count of BgfxContext's holds on each window. BgfxContext
//   holds a view from acquire() until bgfx has run the last command that names it (a window closed while others keep
//   bgfx running has its framebuffer destroyed at bgfx's next frame, not at release()). A closed window's SDL window is
//   destroyed only when its count falls to 0 (destroyWhenReleased), so bgfx never makes or destroys a swap chain on a
//   window that is gone. In v0.28.0 both did nothing: one window, whose release was bgfx's shutdown.

namespace funkgui
{
    namespace
    {
        void* display = nullptr;

        struct Held
        {
            void* nwh = nullptr;
            int holds = 0;
            std::function<void()> destroy;           // set once its window closed
        };

        std::vector<Held>& held()
        {
            static std::vector<Held> list;
            return list;
        }

        Held* find(void* nwh)
        {
            for (Held& h : held())
                if (h.nwh == nwh)
                    return &h;
            return nullptr;
        }
    }

    void desktop::detail::setNativeDisplay(void* d)
    {
        display = d;
    }

    void desktop::detail::destroyWhenReleased(void* nwh, std::function<void()> destroy)
    {
        Held* h = find(nwh);
        if (h == nullptr || h->holds <= 0)
        {
            if (destroy)
                destroy();
            return;
        }
        h->destroy = std::move(destroy);
    }

    void* nativeDisplay()
    {
        return display;
    }

    void retainRenderView(void* nwh)
    {
        if (nwh == nullptr)
            return;
        if (Held* h = find(nwh))
            ++h->holds;
        else
            held().push_back({ nwh, 1, nullptr });
    }

    void releaseRenderView(void* nwh)
    {
        Held* h = find(nwh);
        if (h == nullptr || --h->holds > 0)
            return;
        std::function<void()> destroy = std::move(h->destroy);
        auto& list = held();
        list.erase(list.begin() + (h - list.data()));
        if (destroy)
            destroy();                               // may close SDL's video: nothing here touches SDL after it
    }
}

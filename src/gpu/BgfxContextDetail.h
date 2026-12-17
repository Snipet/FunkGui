#pragma once

// BgfxContext's deferred framebuffer (src/gpu/BgfxContext.cpp, private). On Windows a secondary window that is resized
// loses its framebuffer, and the new one is made kDeferredRebuildFrames bgfx::frame() calls later (Direct3D 11 allows
// one flip-model swap chain per window, and bgfx makes a frame's framebuffers before it destroys that frame's): the
// window is not drawable() meanwhile and BgfxContext::framePending() is true, so its host owes bgfx those frames even
// though it submits nothing (Group::turn, and the event watch inside a system's modal size loop).
//
// setDeferredRebuildForTests(true) makes every other platform take that same path, for a test that drives it where
// there is no Direct3D 11 (fg.desktop.resize on Linux). It changes only what resizeWindow() does with a secondary
// window from then on; off (the default) everything is as before. Main thread, while no frame is in flight.

namespace funkgui::detail
{
    inline constexpr int kDeferredRebuildFrames = 2;

    void setDeferredRebuildForTests(bool on) noexcept;
    bool deferredRebuild() noexcept;                 // always true on Windows
}

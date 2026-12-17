// FUNKGUI_TEST name=fg.desktop.resize.switches timeout=180 gpu=1 links=desktop
//
// fg.desktop.resize.switches (v0.29.0): RESIZE_COALESCE, and the pointer of a Panel its limits clamp
// (src/desktop/HostWindow.cpp, "Live resize"). A View with a box in each corner opens in hidden windows that draw while
// hidden; each burst below asks the window for three sizes without pumping, waits for the display to answer them all,
// then pumps SDL's events once, so the event watch meets the three steps back to back (the second and third delivered
// as a frame ends, as a backlog is after a frame that waited for the display).
//   coalesce.latest_drawn  with RESIZE_COALESCE=1 (read at open()): after the burst and at most five turns of the loop
//                          the frame is the last size, its boxes at its corners (the last step is always drawn)
//   coalesce.coalesced     ... and the watch left at least one queued step undrawn (Diagnostics::resizeCoalesced),
//                          judged only when the display delivered more than one step in that one pump (else a note)
//   default.each_drawn     without the switch (the default) every step of the same burst got its own frame and none
//                          was coalesced
//   clamped.pointer        a window wider than its Panel's maximum (the window's own limit lifted, as a window manager
//                          that ignores it would): the Panel is drawn at physH / logicalH on both axes, and a pointer
//                          over a box in that picture hovers that box
// What it cannot show: whether coalescing helps on a display with vsync (a Mac's or Windows' modal resize loop: the
// owner's test with RESIZE_TRACE=1, whose drawn lines give bgfx::frame()'s time and the queued events). On Linux the
// window is on X11 (Xvfb here); without a display every row is skipped with a note. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/core/Env.h>
#include <funkgui/desktop/App.h>
#include <funkgui/test/Harness.h>

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using uitest::FnView;

namespace
{
    constexpr Col kGround{ 30, 30, 36, 255 };
    constexpr Col kTL{ 220, 40, 40, 255 }, kTR{ 40, 200, 60, 255 }, kBL{ 40, 90, 230, 255 }, kBR{ 230, 200, 40, 255 };
    constexpr Col kTarget{ 90, 90, 90, 255 }, kHover{ 250, 120, 0, 255 };
    constexpr int kInset = 8, kBoxW = 40, kBoxH = 20;

    bool isCol(const uint8_t* p, Col c, int tol = 6)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }

    Element corner(const char* id, Col c, bool right, bool bottom)
    {
        Element e = div().id(id).absolute().w(kBoxW).h(kBoxH).bg(c);
        if (right)
            e.right(kInset);
        else
            e.left(kInset);
        if (bottom)
            e.bottom(kInset);
        else
            e.top(kInset);
        return e;
    }

    Element corners()
    {
        return div().sizeFull().relative().bg(kGround)
            .child(corner("tl", kTL, false, false))
            .child(corner("tr", kTR, true, false))
            .child(corner("bl", kBL, false, true))
            .child(corner("br", kBR, true, true));
    }

    bool showsItsSize(funkgui::desktop::Window& window, std::string& why)
    {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window.sdlWindow(), &pw, &ph);
        std::vector<uint8_t> rgba;
        int cw = 0, ch = 0;
        if (!window.capture(rgba, cw, ch, why))
            return false;
        const auto d = window.diagnostics();
        if (cw != pw || ch != ph || d.physW != pw || d.physH != ph)
        {
            why = "frame " + std::to_string(cw) + "x" + std::to_string(ch) + ", window " + std::to_string(pw) + "x"
                + std::to_string(ph);
            return false;
        }
        const double k = d.scale, W = d.logicalW * k, H = d.logicalH * k;
        const auto px = [&](double x, double y) -> const uint8_t*
        {
            const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
            if (ix < 0 || iy < 0 || ix >= cw || iy >= ch)
                return nullptr;
            return &rgba[(static_cast<size_t>(iy) * static_cast<size_t>(cw) + static_cast<size_t>(ix)) * 4];
        };
        const struct { Col c; double cx, cy, sx, sy; } boxes[] = {
            { kTL, kInset * k, kInset * k, -1, -1 },
            { kTR, W - kInset * k, kInset * k, +1, -1 },
            { kBL, kInset * k, H - kInset * k, -1, +1 },
            { kBR, W - kInset * k, H - kInset * k, +1, +1 },
        };
        for (const auto& b : boxes)
        {
            const uint8_t* in = px(b.cx - b.sx * 1.5, b.cy - b.sy * 1.5);
            const uint8_t* out = px(b.cx + b.sx * 1.5, b.cy + b.sy * 1.5);
            if (in == nullptr || out == nullptr || !isCol(in, b.c) || !isCol(out, kGround))
            {
                why = "a box is not at its corner";
                return false;
            }
        }
        return true;
    }

    // The size events the display delivers for one window, as SDL's event watch sees them.
    struct Seen
    {
        SDL_WindowID id = 0;
        std::set<std::pair<int, int>> sizes;
    };

    bool SDLCALL countSizes(void* user, SDL_Event* e)
    {
        auto& seen = *static_cast<Seen*>(user);
        if (e != nullptr && e->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED && e->window.windowID == seen.id)
            seen.sizes.emplace(e->window.data1, e->window.data2);
        return true;
    }

    struct Burst
    {
        int steps = 0;                               // distinct pixel sizes delivered in the one pump
        uint32_t frames = 0, coalesced = 0;          // resizeFrames, resizeCoalesced during it
        bool latestDrawn = false;
        std::string why;
    };

    // Three sizes asked for at once, one pump of SDL's events, then up to five turns of the loop.
    Burst burst(funkgui::desktop::App& app, funkgui::desktop::Window& w, int baseW, int baseH)
    {
        Burst b;
        SDL_Window* sdl = w.sdlWindow();
        const double density = static_cast<double>(SDL_GetWindowPixelDensity(sdl) > 0.05f ? SDL_GetWindowPixelDensity(sdl)
                                                                                          : 1.0f);
        const double s = w.displayScale();
        Seen seen;
        seen.id = SDL_GetWindowID(sdl);
        SDL_AddEventWatch(countSizes, &seen);
        SDL_SyncWindow(sdl);                         // nothing of the window's opening still pending
        for (int i = 0; i < 4; ++i)
            app.pump();
        const auto before = w.diagnostics();
        for (int i = 1; i <= 3; ++i)
            SDL_SetWindowSize(sdl, static_cast<int>(std::lround((baseW + 37 * i) * s / density)),
                              static_cast<int>(std::lround((baseH + 23 * i) * s / density)));
        SDL_Delay(300);                              // the display answers all three meanwhile
        SDL_PumpEvents();
        const auto after = w.diagnostics();
        SDL_RemoveEventWatch(countSizes, &seen);
        b.steps = static_cast<int>(seen.sizes.size());
        b.frames = after.resizeFrames - before.resizeFrames;
        b.coalesced = after.resizeCoalesced - before.resizeCoalesced;
        for (int turn = 0; turn < 5 && !b.latestDrawn; ++turn)
        {
            app.pump();
            b.why.clear();
            b.latestDrawn = showsItsSize(w, b.why);
        }
        return b;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.resize.switches", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    funkgui::desktop::App app({ .prefsFile = false, .vsync = false, .fixedDt = 1.0f / 60.0f });

    // ---- RESIZE_COALESCE=1, then the default, on the same burst ----------------------------------------------------
    {
        FnView view([](BuildContext&) { return corners(); }, ViewOptions{ 400, 300, 200, 150, true, 1.0f });
        T::setEnv("FUNKGUI_RESIZE_COALESCE", "1");
        // What counts as queued is a time (1 ms by default), and how long a system takes to hand over the next step
        // is the system's: on GitHub's macOS runner the three steps came more than 1 ms apart and none was coalesced.
        // A second makes every step of the burst queued on any machine, so the rule itself is what the rows judge.
        T::setEnv("FUNKGUI_RESIZE_QUEUED_MS", "1000");
        funkgui::envReload();
        funkgui::desktop::Window* w =
            app.open(view, { .title = "coalesce", .themeIndex = 0, .hidden = true, .runHidden = true });
        T::unsetEnv("FUNKGUI_RESIZE_COALESCE");
        T::unsetEnv("FUNKGUI_RESIZE_QUEUED_MS");
        funkgui::envReload();
        P.eq("coalesce.open", w != nullptr, 1);
        if (w == nullptr)
            return P.finish();
        for (int turn = 0; turn < 10 && app.pump(); ++turn)
        {
        }
        const Burst b = burst(app, *w, 400, 300);
        std::printf("NOTE     coalescing: %d steps in one pump, %u drawn by the watch, %u coalesced; %s\n", b.steps,
                    b.frames, b.coalesced, b.latestDrawn ? "the last size drawn" : b.why.c_str());
        P.eq("coalesce.latest_drawn", b.latestDrawn, 1);
        if (b.steps >= 2)
            P.eq("coalesce.coalesced", b.coalesced >= 1 && b.frames < static_cast<uint32_t>(b.steps), 1);
        else
            P.note("coalesce_coalesced", "\"the display delivered one step\"");
        w->close();
        for (int turn = 0; turn < 4 && app.pump(); ++turn)
        {
        }
    }
    {
        FnView view([](BuildContext&) { return corners(); }, ViewOptions{ 400, 300, 200, 150, true, 1.0f });
        funkgui::desktop::Window* w =
            app.open(view, { .title = "default", .themeIndex = 0, .hidden = true, .runHidden = true });
        P.eq("default.open", w != nullptr, 1);
        if (w == nullptr)
            return P.finish();
        for (int turn = 0; turn < 10 && app.pump(); ++turn)
        {
        }
        const Burst b = burst(app, *w, 400, 300);
        std::printf("NOTE     default: %d steps in one pump, %u drawn by the watch, %u coalesced\n", b.steps, b.frames,
                    b.coalesced);
        P.eq("default.each_drawn", b.frames == static_cast<uint32_t>(b.steps) && b.coalesced == 0 && b.latestDrawn, 1);
        w->close();
        for (int turn = 0; turn < 4 && app.pump(); ++turn)
        {
        }
    }

    // ---- a Panel its maximum clamps: the pointer follows the picture -----------------------------------------------
    {
        FnView view([](BuildContext&)
                    {
                        return div().sizeFull().relative().bg(kGround)
                            .child(div().id("target").absolute().left(200).top(40).w(40).h(30).bg(kTarget)
                                       .hover([](Style& st) { st.bg(kHover); }));
                    },
                    ViewOptions{ 300, 200, 200, 150, true, 1.0f });
        funkgui::desktop::Window* w = app.open(view, { .title = "clamped", .themeIndex = 0, .maxWidth = 300,
                                                       .hidden = true, .runHidden = true });
        P.eq("clamped.open", w != nullptr, 1);
        if (w == nullptr)
            return P.finish();
        for (int turn = 0; turn < 10 && app.pump(); ++turn)
        {
        }
        SDL_Window* sdl = w->sdlWindow();
        int ww = 0, wh = 0;
        SDL_GetWindowSize(sdl, &ww, &wh);
        SDL_SetWindowMaximumSize(sdl, 0, 0);         // a window manager that ignores the limit
        SDL_SetWindowSize(sdl, ww * 2, wh);
        for (int i = 0; i < 100; ++i)
        {
            app.pump();
            int nw = 0, nh = 0;
            SDL_GetWindowSize(sdl, &nw, &nh);
            if (nw != ww && w->diagnostics().physW > 0 && nw * 1.0 > ww * 1.5)
                break;
            SDL_Delay(2);
        }
        for (int turn = 0; turn < 4; ++turn)
            app.pump();
        const auto d = w->diagnostics();
        const double density = static_cast<double>(SDL_GetWindowPixelDensity(sdl) > 0.05f ? SDL_GetWindowPixelDensity(sdl)
                                                                                         : 1.0f);
        if (d.logicalW != 300 || d.physW < static_cast<int>(1.5 * 300 * d.scale))
        {
            std::printf("NOTE     the window was not widened past the Panel's maximum (panel %dx%d, drawable %dx%d)\n",
                        d.logicalW, d.logicalH, d.physW, d.physH);
            P.note("clamped_pointer", "\"the display kept the window's maximum\"");
        }
        else
        {
            // The box's centre in the picture (drawn at d.scale on both axes), in window units.
            const float x = static_cast<float>(220.0 * d.scale / density), y = static_cast<float>(55.0 * d.scale / density);
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = SDL_GetWindowID(sdl);
            e.motion.x = x;
            e.motion.y = y;
            SDL_PushEvent(&e);
            for (int turn = 0; turn < 4; ++turn)
                app.pump();
            const Style* st = view.computedStyle("target");
            std::printf("NOTE     clamped: panel %dx%d drawn at %.3f on a %dx%d drawable; pointer at %.1f,%.1f\n",
                        d.logicalW, d.logicalH, d.scale, d.physW, d.physH, static_cast<double>(x),
                        static_cast<double>(y));
            P.eq("clamped.pointer", st != nullptr && st->visual.background.r == kHover.r, 1);
        }
        w->close();
        for (int turn = 0; turn < 4 && app.pump(); ++turn)
        {
        }
    }
    return P.finish();
}

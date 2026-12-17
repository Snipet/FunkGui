// FUNKGUI_TEST name=fg.desktop.resize timeout=180 gpu=1 links=desktop
//
// fg.desktop.resize (v0.29.0): a live resize, scripted. A View whose four corner boxes are anchored to the
// window's four corners (8 logical px in, 40 x 20) and whose ground is one colour opens in a hidden window that draws
// while hidden. The test then resizes the SDL window through a sweep of sizes (odd and even, up and down, by one px and
// by tens), and after each resize pumps only SDL's events (SDL_PumpEvents, not App::pump): the frame for the new size
// is the one SDL's event watch draws from inside the event (src/desktop/HostWindow.cpp, "Live resize"), the path
// macOS's and Windows' modal resize loops take, and capture() reads back that very frame. Spec rows:
//   step.watch_drew        every step got a frame from the event watch for its new size (resizeFrames grew)
//   step.frame_is_window   the frame's size is the window's pixel size at that moment (no frame lagging its size)
//   step.landmarks         each of the four boxes is where the layout puts it for that size: 1 device px inside each
//                          box's outer corner is the box's colour and 1 px outside it the ground (no frame scaled to
//                          another size, none drawn for the previous size)
//   step.dpi_fixed         the frame was drawn at the window's wanted scale (diagnostics().scale equals displayScale())
// The window's resizeFrames and resizeSkipped counts are printed as a note.
// Then a second and a third window open beside the first, and the second (a secondary window: a framebuffer of its
// own, not bgfx's default swap chain) is resized through a shorter sweep, again with SDL's events only and no turn of
// the loop. On Windows (Direct3D 11) a resized secondary window's framebuffer is made two bgfx frames after its old
// one went (gpu/BgfxContext.h drawable()); on Linux the test switches that same deferred path on
// (src/gpu/BgfxContextDetail.h); on macOS the framebuffer is made at once and the rows check that path. When the
// window's size arrives and no frame drew it, the test sends EXPOSED events as a modal size loop's 60 Hz timer does,
// at most kDeferredRebuildFrames + 1 a step:
//   second.watch_drew      every step got a frame for its new size from the event watch
//   second.frame_is_window the frame's size is the window's pixel size
//   second.landmarks       the four boxes at the new size's corners, in the second window's colours
//   second.timer_bounded   no step needed more timer EXPOSED events than the countdown's frames and one to draw
//   second.owed_frames     (Windows and Linux) the event watch ran the frames bgfx owed (pendingFrames grew)
//   others.untouched       the first and third windows kept their size and picture (capture()'s landmarks)
// What it cannot show: the compositor between a resize and the frame's present (Core Animation's or DWM's own scaling
// of the previous picture, which RESIZE_GRAVITY addresses on macOS) is not in a read-back: capture() renders the
// recorded frame again offscreen and never reads the swap chain, so a stale or blank swap chain passes. Vsync is off,
// so a present that lags the window (frames queued behind the display) is not seen either; nor is a real modal loop
// (SDL_PumpEvents and pushed EXPOSED events stand in for it). On Linux the secondary window's deferred path runs on
// Vulkan, so only Windows CI shows that Direct3D 11 accepts the new swap chain after the countdown. On Linux the
// window is on X11 (Xvfb here) at a display scale of 1.5, on macOS and Windows the CI runners' desktops at their own
// scale. On Linux without a display every row is skipped with a note. Spec rows only.

#include "ui_testkit.h"

#include "../../src/gpu/BgfxContextDetail.h"

#include <funkgui/desktop/App.h>
#include <funkgui/test/Harness.h>

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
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
    constexpr int kInset = 8, kBoxW = 40, kBoxH = 20;
    // The second and third windows' grounds (their boxes keep the first's colours).
    constexpr Col kGround2{ 60, 20, 70, 255 }, kGround3{ 20, 70, 60, 255 };

    bool isCol(const uint8_t* p, Col c, int tol = 6)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }

    Element cornersOn(Col ground);

    // Whether `window`'s last frame (capture()) is its pixel size and shows the four boxes at its corners on `ground`.
    bool showsItsSize(funkgui::desktop::Window& window, Col ground, std::string& why)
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
            if (in == nullptr || out == nullptr || !isCol(in, b.c) || !isCol(out, ground))
            {
                why = "a box is not at its corner";
                return false;
            }
        }
        return true;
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

    Element cornersOn(Col ground)
    {
        return div().sizeFull().relative().bg(ground)
            .child(corner("tl", kTL, false, false))
            .child(corner("tr", kTR, true, false))
            .child(corner("bl", kBL, false, true))
            .child(corner("br", kBR, true, true));
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.resize", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
    // A display scale that is not a whole number (X11's scale for SDL; read when SDL's video starts): the window's
    // pixel sizes are then odd and even in turn and the Panel's logical size is rounded, which is where a scale taken
    // as physH / logicalH changed at every step (RESIZE_FIXED_SCALE). macOS and Windows run at their runner's scale.
    SDL_SetHint(SDL_HINT_VIDEO_X11_SCALING_FACTOR, "1.5");
#endif

    FnView view([](BuildContext&)
                {
                    return div().sizeFull().relative().bg(kGround)
                        .child(corner("tl", kTL, false, false))
                        .child(corner("tr", kTR, true, false))
                        .child(corner("bl", kBL, false, true))
                        .child(corner("br", kBR, true, true));
                },
                ViewOptions{ 400, 300, 200, 150, true, 1.0f });
    funkgui::desktop::App app({ .prefsFile = false, .vsync = false, .fixedDt = 1.0f / 60.0f });
    funkgui::desktop::Window* window =
        app.open(view, { .title = "fg.desktop.resize", .themeIndex = 0, .hidden = true, .runHidden = true });
    if (window == nullptr)
        std::printf("NOTE     open failed: %s\n", app.lastError().c_str());
    P.eq("open.ok", window != nullptr, 1);
    if (window == nullptr)
        return P.finish();
    for (int turn = 0; turn < 10 && app.pump(); ++turn)
    {
    }

    SDL_Window* sdl = window->sdlWindow();
    const double density = static_cast<double>(SDL_GetWindowPixelDensity(sdl) > 0.05f ? SDL_GetWindowPixelDensity(sdl)
                                                                                      : 1.0f);
    // Logical sizes: up by one px, odd and even; by tens; down again; both axes.
    std::vector<std::pair<int, int>> sizes;
    for (int i = 1; i <= 6; ++i)
        sizes.emplace_back(400 + i, 300);
    for (int i = 1; i <= 6; ++i)
        sizes.emplace_back(406, 300 + i);
    for (int i = 1; i <= 8; ++i)
        sizes.emplace_back(406 + 23 * i, 306 + 17 * i);
    for (int i = 1; i <= 8; ++i)
        sizes.emplace_back(590 - 29 * i, 442 - 21 * i);
    sizes.emplace_back(203, 151);

    int watchMissing = 0, lagging = 0, misplaced = 0, scaled = 0, steps = 0;
    std::string firstBad;
    const auto bad = [&](const std::string& what)
    {
        if (firstBad.empty())
            firstBad = what;
    };
    const uint32_t skippedBefore = window->diagnostics().resizeSkipped;
    for (const auto& [lw, lh] : sizes)
    {
        ++steps;
        const uint32_t framesBefore = window->diagnostics().resizeFrames;
        const double s = window->displayScale();
        SDL_SetWindowSize(sdl, static_cast<int>(std::lround(lw * s / density)), static_cast<int>(std::lround(lh * s / density)));
        // Only SDL's events: the event watch draws the frame (the top of this file). X11 answers the request some
        // time later; wait for it a bounded while.
        int pw = 0, ph = 0;
        for (int i = 0; i < 200; ++i)
        {
            SDL_PumpEvents();
            if (window->diagnostics().resizeFrames != framesBefore)
                break;
            SDL_Delay(2);
        }
        SDL_GetWindowSizeInPixels(sdl, &pw, &ph);
        const auto d = window->diagnostics();
        const std::string at = std::to_string(lw) + "x" + std::to_string(lh);
        if (d.resizeFrames == framesBefore)
        {
            ++watchMissing;
            bad(at + ": no frame from the event watch");
            continue;
        }
        std::vector<uint8_t> rgba;
        int cw = 0, ch = 0;
        std::string why;
        if (!window->capture(rgba, cw, ch, why))
        {
            ++lagging;
            bad(at + ": no capture: " + why);
            continue;
        }
        if (cw != pw || ch != ph || d.physW != pw || d.physH != ph)
        {
            ++lagging;
            bad(at + ": frame " + std::to_string(cw) + "x" + std::to_string(ch) + ", window " + std::to_string(pw) + "x"
                + std::to_string(ph));
            continue;
        }
        if (std::fabs(d.scale - d.displayScale * d.zoomPercent / 100.0) > 1e-6)
        {
            ++scaled;
            bad(at + ": drawn at " + std::to_string(d.scale));
        }
        // The landmarks, in device px at the frame's scale.
        const double k = d.scale;
        const auto px = [&](double x, double y) -> const uint8_t*
        {
            const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
            if (ix < 0 || iy < 0 || ix >= cw || iy >= ch)
                return nullptr;
            return &rgba[(static_cast<size_t>(iy) * static_cast<size_t>(cw) + static_cast<size_t>(ix)) * 4];
        };
        const double W = d.logicalW * k, H = d.logicalH * k;
        struct Box
        {
            const char* name;
            Col c;
            double cx, cy;                           // the box's outer corner (towards the window's corner), device px
            double sx, sy;                           // the direction outward
        };
        const Box boxes[] = {
            { "tl", kTL, kInset * k, kInset * k, -1, -1 },
            { "tr", kTR, W - kInset * k, kInset * k, +1, -1 },
            { "bl", kBL, kInset * k, H - kInset * k, -1, +1 },
            { "br", kBR, W - kInset * k, H - kInset * k, +1, +1 },
        };
        for (const Box& b : boxes)
        {
            const uint8_t* in = px(b.cx - b.sx * 1.5, b.cy - b.sy * 1.5);
            const uint8_t* out = px(b.cx + b.sx * 1.5, b.cy + b.sy * 1.5);
            if (in == nullptr || out == nullptr || !isCol(in, b.c) || !isCol(out, kGround))
            {
                ++misplaced;
                bad(at + ": box " + b.name + " not at its corner");
            }
        }
        // Between steps the loop runs as an application's would.
        app.pump();
    }
    std::printf("NOTE     %d steps, density %.2f, scale %.2f; first problem: %s\n", steps, density,
                window->displayScale(), firstBad.empty() ? "none" : firstBad.c_str());
    P.eq("step.watch_drew", watchMissing, 0);
    P.eq("step.frame_is_window", lagging, 0);
    P.eq("step.landmarks", misplaced, 0);
    P.eq("step.dpi_fixed", scaled, 0);
    const auto d = window->diagnostics();
    std::printf("NOTE     resizeFrames %u, resizeSkipped %u (before the sweep %u)\n", d.resizeFrames, d.resizeSkipped,
                skippedBefore);

    // ---- a secondary window resized with SDL's events only (the top of this file) ---------------------------------
    FnView view2([](BuildContext&) { return cornersOn(kGround2); }, ViewOptions{ 300, 220, 200, 150, true, 1.0f });
    FnView view3([](BuildContext&) { return cornersOn(kGround3); }, ViewOptions{ 260, 200, 200, 150, true, 1.0f });
    funkgui::desktop::Window* second =
        app.open(view2, { .title = "fg.desktop.resize 2", .themeIndex = 0, .hidden = true, .runHidden = true });
    funkgui::desktop::Window* third =
        app.open(view3, { .title = "fg.desktop.resize 3", .themeIndex = 0, .hidden = true, .runHidden = true });
    P.eq("second.open", second != nullptr && third != nullptr, 1);
    if (second == nullptr || third == nullptr)
    {
        window->close();
        return P.finish();
    }
    for (int turn = 0; turn < 10 && app.pump(); ++turn)
    {
    }
#if !defined(__APPLE__)
    funkgui::detail::setDeferredRebuildForTests(true);   // Windows' path (on Windows it is the only one)
    constexpr bool kDeferred = true;
#else
    constexpr bool kDeferred = false;
#endif
    const auto firstBefore = window->diagnostics(), thirdBefore = third->diagnostics();
    const uint32_t owedBefore = second->diagnostics().pendingFrames;
    SDL_Window* sdl2 = second->sdlWindow();
    const double density2 = static_cast<double>(SDL_GetWindowPixelDensity(sdl2) > 0.05f ? SDL_GetWindowPixelDensity(sdl2)
                                                                                        : 1.0f);
    std::vector<std::pair<int, int>> sizes2;
    for (int i = 1; i <= 4; ++i)
        sizes2.emplace_back(300 + i, 220 + i);
    for (int i = 1; i <= 4; ++i)
        sizes2.emplace_back(304 + 31 * i, 224 + 19 * i);
    for (int i = 1; i <= 4; ++i)
        sizes2.emplace_back(428 - 37 * i, 300 - 23 * i);
    int missing2 = 0, wrong2 = 0, tooManyTimers = 0, maxTimers = 0;
    std::string firstBad2;
    for (const auto& [lw, lh] : sizes2)
    {
        const uint32_t framesBefore = second->diagnostics().resizeFrames;
        int pw0 = 0, ph0 = 0;
        SDL_GetWindowSizeInPixels(sdl2, &pw0, &ph0);
        const double s = second->displayScale();
        SDL_SetWindowSize(sdl2, static_cast<int>(std::lround(lw * s / density2)),
                          static_cast<int>(std::lround(lh * s / density2)));
        int timers = 0;
        for (int i = 0; i < 200; ++i)
        {
            SDL_PumpEvents();
            if (second->diagnostics().resizeFrames != framesBefore)
                break;
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(sdl2, &pw, &ph);
            if ((pw != pw0 || ph != ph0) && timers < 8)
            {
                // The size has arrived and no frame drew it: a modal loop's timer would send EXPOSED now.
                SDL_Event e{};
                e.type = SDL_EVENT_WINDOW_EXPOSED;
                e.window.windowID = SDL_GetWindowID(sdl2);
                SDL_PushEvent(&e);
                ++timers;
                continue;
            }
            SDL_Delay(2);
        }
        const std::string at = std::to_string(lw) + "x" + std::to_string(lh);
        maxTimers = std::max(maxTimers, timers);
        if (timers > funkgui::detail::kDeferredRebuildFrames + 1)
            ++tooManyTimers;
        if (second->diagnostics().resizeFrames == framesBefore)
        {
            ++missing2;
            if (firstBad2.empty())
                firstBad2 = at + ": no frame from the event watch (" + std::to_string(timers) + " timer events)";
            continue;
        }
        std::string why;
        if (!showsItsSize(*second, kGround2, why))
        {
            ++wrong2;
            if (firstBad2.empty())
                firstBad2 = at + ": " + why;
        }
    }
    const auto secondAfter = second->diagnostics();
    std::printf("NOTE     second window: %zu steps, deferred %d, owed frames %u, most timer events a step %d; first "
                "problem: %s\n",
                sizes2.size(), kDeferred ? 1 : 0, secondAfter.pendingFrames - owedBefore, maxTimers,
                firstBad2.empty() ? "none" : firstBad2.c_str());
    P.eq("second.watch_drew", missing2, 0);
    P.eq("second.frame_is_window_and_landmarks", wrong2, 0);
    P.eq("second.timer_bounded", tooManyTimers, 0);
    if (kDeferred)
        P.eq("second.owed_frames", secondAfter.pendingFrames > owedBefore, 1);
    else
        P.note("second_owed_frames", "\"macOS: a secondary framebuffer is made at once\"");
    {
        std::string why1, why3;
        const bool firstOk = showsItsSize(*window, kGround, why1);
        const bool thirdOk = showsItsSize(*third, kGround3, why3);
        const auto a = window->diagnostics(), c = third->diagnostics();
        if (!firstOk || !thirdOk)
            std::printf("NOTE     others: first %s, third %s\n", why1.c_str(), why3.c_str());
        P.eq("others.untouched", firstOk && thirdOk && a.physW == firstBefore.physW && a.physH == firstBefore.physH
                                     && c.physW == thirdBefore.physW && c.physH == thirdBefore.physH,
             1);
    }
#if !defined(__APPLE__)
    funkgui::detail::setDeferredRebuildForTests(false);
#endif
    for (int turn = 0; turn < 4 && app.pump(); ++turn)
    {
    }
    third->close();
    second->close();
    window->close();
    return P.finish();
}

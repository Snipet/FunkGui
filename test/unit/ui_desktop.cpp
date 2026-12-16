// FUNKGUI_TEST name=fg.ui.desktop timeout=300 gpu=1 links=desktop
//
// fg.ui.desktop: a ui::View in a hidden DesktopHost window on the real GPU path (as fg.desktop.host: on Linux only
// with an X display, else every row is skipped with a note). The View opens, builds once and is drawn; synthetic SDL
// clicks reach an element's onClick through the host (a rebuild that changes a colour on screen); an idle View lets
// the host skip frames (needsDraw false); the GPU's capture matches SoftRaster's picture of the same frame (the share
// of pixels that differ by more than 16 in a channel under 2 %), and the clicked box shows its new colour. Spec rows
// only.

#include "ui_testkit.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using uitest::FnView;

namespace
{
    constexpr Col kOff{ 200, 40, 40, 255 }, kOn{ 40, 200, 40, 255 }, kPanel{ 40, 40, 200, 255 };

    bool isCol(const uint8_t* p, Col c, int tol = 3)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.desktop", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    bool on = false;
    int clicks = 0;
    FnView v([&](BuildContext&)
             {
                 return div().sizeFull().p(20).gap(12).bg(kPanel)
                     .child(div().id("toggle").w(120).h(60).rounded(8).bg(on ? kOn : kOff)
                                .onClick([&] { on = !on; ++clicks; }))
                     .child(div().flex().gap(8)
                                .child(div().w(40).h(40).roundedFull().bg(kOn))
                                .child(div().w(40).h(40).border(3, kOff)));
             },
             ViewOptions{ 320, 200, 0, 0, false, 1.0f });
    funkgui::desktop::Options options;
    options.title = "fg.ui.desktop";
    options.themeIndex = 0;
    options.hidden = true;
    options.vsync = false;
    options.fixedDt = 1.0f / 60.0f;
    options.prefsFile = false;
    funkgui::desktop::DesktopHost host(v, options);
    std::string why;
    const bool opened = host.open(why);
    if (!opened)
        std::printf("NOTE     open() failed: %s\n", why.c_str());
    P.eq("open.ok", opened, 1);
    if (!opened)
        return P.finish();
    for (int i = 0; i < 3 && host.pump(); ++i)
        host.nudgeFullRate();
    P.eq("open.built_once", v.builds, 1);
    P.eq("open.idle", v.needsDraw(), 0);

    // a click through SDL, in window coordinates
    {
        SDL_Window* window = host.window();
        const SDL_WindowID id = SDL_GetWindowID(window);
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        const float sx = static_cast<float>(ww) / 320.0f, sy = static_cast<float>(wh) / 200.0f;
        const Rect b = v.bounds("toggle");
        const float x = b.centreX() * sx, y = b.centreY() * sy;
        SDL_Event e{};
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.windowID = id;
        e.motion.x = x;
        e.motion.y = y;
        SDL_PushEvent(&e);
        for (int down = 1; down >= 0; --down)
        {
            SDL_Event bt{};
            bt.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            bt.button.windowID = id;
            bt.button.button = SDL_BUTTON_LEFT;
            bt.button.down = down != 0;
            bt.button.clicks = 1;
            bt.button.x = x;
            bt.button.y = y;
            SDL_PushEvent(&bt);
        }
        for (int i = 0; i < 3 && host.pump(); ++i)
            host.nudgeFullRate();
    }
    P.eq("click.reached", clicks, 1);
    P.eq("click.rebuilt", v.builds, 2);

    // the frame on the GPU against SoftRaster
    std::vector<uint8_t> rgba;
    int cw = 0, ch = 0;
    const bool captured = host.capture(rgba, cw, ch, why);
    if (!captured)
        std::printf("NOTE     capture() failed: %s\n", why.c_str());
    P.eq("capture.ok", captured, 1);
    if (captured && cw > 0 && ch > 0)
    {
        const double sx = static_cast<double>(cw) / 320.0, sy = static_cast<double>(ch) / 200.0;
        const Rect b = v.bounds("toggle");
        const uint8_t* centre = &rgba[(static_cast<size_t>(b.centreY() * sy) * static_cast<size_t>(cw)
                                       + static_cast<size_t>(b.centreX() * sx)) * 4u];
        P.eq("capture.toggled_colour", isCol(centre, kOn), 1);
        const uint8_t* ground = &rgba[(static_cast<size_t>(190 * sy) * static_cast<size_t>(cw)
                                       + static_cast<size_t>(300 * sx)) * 4u];
        P.eq("capture.panel", isCol(ground, kPanel), 1);

        funkgui::Canvas canvas(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = 320;
        info.logicalH = 200;
        info.dpi = static_cast<float>(ch) / 200.0f;
        info.clear = funkgui::Theme::byIndex(0).ground;
        canvas.begin(info);
        v.draw(canvas, funkgui::Theme::byIndex(0));
        const funkgui::Image cpu = funkgui::rasterise(canvas.end(), funkgui::FontService::get().atlas(), 2);
        if (cpu.w == cw && cpu.h == ch)
        {
            size_t off = 0;
            for (size_t i = 0; i < rgba.size(); i += 4u)
                for (size_t k = 0; k < 3u; ++k)
                    if (std::abs(static_cast<int>(rgba[i + k]) - static_cast<int>(cpu.rgba[i + k])) > 16)
                    {
                        ++off;
                        break;
                    }
            const double share = static_cast<double>(off) / static_cast<double>(rgba.size() / 4u);
            std::printf("NOTE     %.4f %% of the pixels differ from SoftRaster's by more than 16\n", share * 100.0);
            P.le("raster.share_off", share, 0.02);
        }
        else
        {
            std::printf("NOTE     SoftRaster's frame is %d x %d, the GPU's %d x %d\n", cpu.w, cpu.h, cw, ch);
            P.eq("raster.same_size", 0, 1);
        }
    }
    host.close();
    return P.finish();
}

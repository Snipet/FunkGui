// FUNKGUI_TEST name=fg.desktop.consumer timeout=120 gpu=1 links=desktop
//
// fg.desktop.consumer (v0.29.0): Window::writePng, the screenshot a first application wanted in one call, as the
// README's "Screenshots of a window" takes it: an App on a pinned clock, a View in a hidden window that draws while
// hidden, pumped, then written. The PNG decodes to the window's device size and shows the View's colours; before the
// first frame and to a folder that does not exist it answers false with a reason. On Linux only with an X display,
// else every row is skipped with a note. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/desktop/App.h>
#include <funkgui/media/Bitmap.h>
#include <funkgui/test/Harness.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using uitest::FnView;

namespace
{
    constexpr Col kGround{ 40, 40, 200, 255 }, kBox{ 200, 40, 40, 255 };

    bool isCol(const uint8_t* p, Col c, int tol = 3)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.consumer", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    FnView view([](BuildContext&)
                {
                    return div().sizeFull().p(20).bg(kGround).child(div().id("box").w(100).h(60).bg(kBox));
                },
                ViewOptions{ 240, 160, 0, 0, false, 1.0f });
    funkgui::desktop::App app({ .prefsFile = false, .vsync = false, .fixedDt = 1.0f / 60.0f });
    funkgui::desktop::Window* window =
        app.open(view, { .title = "fg.desktop.consumer", .themeIndex = 0, .hidden = true, .runHidden = true });
    if (window == nullptr)
        std::printf("NOTE     open failed: %s\n", app.lastError().c_str());
    P.eq("open.ok", window != nullptr, 1);
    if (window == nullptr)
        return P.finish();

    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::current_path(ec) / "desktop-consumer";
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const std::string shot = (dir / "shot.png").string();

    std::string why;
    P.eq("before_frame.false", window->writePng(shot, &why), 0);
    P.eq("before_frame.why", !why.empty(), 1);
    std::printf("NOTE     before the first frame: %s\n", why.c_str());

    for (int turn = 0; turn < 30 && app.pump(); ++turn)
    {
    }
    why = "stale";
    const bool written = window->writePng(shot, &why);
    if (!written)
        std::printf("NOTE     writePng: %s\n", why.c_str());
    P.eq("write.ok", written, 1);
    P.eq("write.why_cleared", why.empty(), 1);
    P.eq("write.no_why_pointer", window->writePng((dir / "again.png").string()), 1);

    funkgui::media::Bitmap png;
    std::string decodeWhy;
    const bool decoded = funkgui::media::decodeFile(shot.c_str(), png, &decodeWhy);
    P.eq("png.decodes", decoded, 1);
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    std::string captureWhy;
    const bool captured = window->capture(rgba, w, h, captureWhy);
    P.eq("png.is_capture_size", decoded && captured && png.w == w && png.h == h, 1);
    P.eq("png.is_capture", decoded && captured && png.rgba == rgba, 1);
    if (decoded && png.w > 0 && png.h > 0)
    {
        const double sx = static_cast<double>(png.w) / 240.0, sy = static_cast<double>(png.h) / 160.0;
        const auto at = [&](double x, double y)
        {
            const int px = static_cast<int>(x * sx), py = static_cast<int>(y * sy);
            return &png.rgba[(static_cast<size_t>(py) * static_cast<size_t>(png.w) + static_cast<size_t>(px)) * 4];
        };
        P.eq("png.ground", isCol(at(8, 8), kGround), 1);
        P.eq("png.box", isCol(at(70, 50), kBox), 1);
        std::printf("NOTE     %s: %d x %d\n", shot.c_str(), png.w, png.h);
    }

    why.clear();
    P.eq("bad_path.false", window->writePng((dir / "no-such-folder" / "x.png").string(), &why), 0);
    P.eq("bad_path.why", why.find("cannot write") != std::string::npos, 1);

    window->close();
    return P.finish();
}

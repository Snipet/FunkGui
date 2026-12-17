#pragma once

// The examples' shared plumbing, kept out of the way: examples::App is funkgui::desktop::App (include/funkgui/desktop/
// App.h) with the command line that CI and the tests run every example with. Its open() and run() are App's; in your
// own application write `funkgui::desktop::App app;` and nothing else changes.
//
//   funkgui_example_<name> [--frames <n>] [--shot <file.png>] [--theme <0|1>] [--size <w>x<h>] [--hidden]
//                          [--resize-sweep <folder>] [--help]
//
// - --frames n: runs n frames on a pinned clock (1/60 s a frame, every window drawn every frame), then exits: 0, or 1
//   when a window's frame could not be read back from the GPU or is blank (a single colour).
// - --shot file.png: after the frames (60 without --frames), writes the first window's frame, read back from the GPU,
//   as a PNG; every other open window goes to file-2.png, file-3.png, ... in the order they opened.
// - --theme 0|1: every window drawn in that theme (0 graphite, 1 paper); without it the windows follow the preference.
// - --size wxh: the first window's first logical size (WindowOptions::width and height), for a resizable Panel (a
//   fixed one keeps its own): small pictures of a layout that adapts.
// - --hidden: every window is made hidden and still ticks and draws (WindowOptions::hidden and runHidden): what a
//   machine on a shared display uses.
// - --resize-sweep folder (v0.29.0, MAC-RESIZE): after the frames, the first window (a resizable Panel) is resized by
//   the program through a sweep of logical sizes (down to its smallest in uneven steps, then up again, one by one px
//   for a few steps), each followed by turns of the loop until the window has drawn that size; every such frame is
//   written to <folder>/resize-<nnn>-<w>x<h>.png, and a line per step says the size asked, the Panel's and the
//   drawable's sizes, the scale drawn at and the window's live-resize counts (Diagnostics::resizeFrames and
//   resizeSkipped). Exits 1 when a step never reached its size or a frame could not be written. With RESIZE_TRACE=1
//   (FUNKGUI_RESIZE_TRACE in the environment) the host also traces every resize event (src/desktop/HostWindow.cpp).
// Without --frames and --shot, run() is App::run(): the application, until its last window closes. Either way every
// window is closed when run() returns, so a Panel declared after the App (destroyed first) is never called again.

#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/desktop/App.h>
#include <funkgui/panel/Panel.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace examples
{
    // The folder `sub` beside the running executable (examples/CMakeLists.txt copies each example's assets to
    // <the executable's folder>/assets/<name>): funkgui::desktop::App::basePath(), SDL's answer, which holds wherever
    // the program is started from and however (a path, the PATH, a double-click). The current folder when the system
    // cannot tell.
    inline std::filesystem::path besideExecutable(const std::filesystem::path& sub)
    {
        const std::string base = funkgui::desktop::App::basePath();    // UTF-8, ending with a separator
        if (base.empty())
            return std::filesystem::path(".") / sub;
        return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(base.data()), base.size())) / sub;
    }

    class App : public funkgui::desktop::App
    {
    public:
        explicit App(int argc, char** argv, funkgui::desktop::AppOptions options = {})
            : App(parse(argc, argv), std::move(options))
        {
        }

        // App::open, with the command line's --hidden and --theme applied to the window.
        funkgui::desktop::Window* open(funkgui::Panel& panel, funkgui::desktop::WindowOptions options = {})
        {
            return funkgui::desktop::App::open(panel, apply(std::move(options)));
        }
        funkgui::desktop::Window* open(std::unique_ptr<funkgui::Panel> panel,
                                       funkgui::desktop::WindowOptions options = {})
        {
            return funkgui::desktop::App::open(std::move(panel), apply(std::move(options)));
        }
        template <class T, class... Args>
        funkgui::desktop::Window* open(funkgui::desktop::WindowOptions options, Args&&... args)
        {
            return open(std::unique_ptr<funkgui::Panel>(new T(std::forward<Args>(args)...)), std::move(options));
        }

        // App::run, or the frames and the pictures (the top of this file).
        int run()
        {
            if (!line_.machine())
                return funkgui::desktop::App::run();
            const std::vector<funkgui::desktop::Window*> opened = windows();
            if (opened.empty())
            {
                std::fprintf(stderr, "%s: no window is open\n", line_.program.c_str());
                return 1;
            }
            funkgui::desktop::Window* first = opened.front();
            const long frames = line_.frames > 0 ? line_.frames : 60;
            while (first->isOpen() && static_cast<long>(first->diagnostics().ticks) < frames && pump())
            {
            }
            if (!line_.sweep.empty())
            {
                const int swept = resizeSweep(*first);
                for (funkgui::desktop::Window* w : windows())
                    w->close();
                return swept;
            }
            if (windows().empty())
            {
                std::fprintf(stderr, "%s: every window closed before the frames were done\n", line_.program.c_str());
                return 1;
            }
            int code = 0, n = 0;
            for (funkgui::desktop::Window* w : windows())
            {
                ++n;
                funkgui::Image img;
                std::string why;
                if (!w->capture(img.rgba, img.w, img.h, why))
                {
                    std::fprintf(stderr, "%s: no picture of window %d: %s\n", line_.program.c_str(), n, why.c_str());
                    code = 1;
                    continue;
                }
                if (!varied(img))
                {
                    std::fprintf(stderr, "%s: window %d drew a blank frame\n", line_.program.c_str(), n);
                    code = 1;
                }
                if (line_.shot.empty())
                    continue;
                const std::string file = n == 1 ? line_.shot : numbered(line_.shot, n);
                if (!funkgui::writePng(img, file.c_str()))
                {
                    std::fprintf(stderr, "%s: could not write %s\n", line_.program.c_str(), file.c_str());
                    code = 1;
                }
                else
                    std::printf("%s: wrote %s (%d x %d, %s)\n", line_.program.c_str(), file.c_str(), img.w, img.h,
                                w->diagnostics().renderer.c_str());
            }
            for (funkgui::desktop::Window* w : windows())
                w->close();                          // while every Panel is alive (App.h, "Lifetime")
            return code;
        }

    private:
        struct CommandLine
        {
            std::string program, shot;
            std::string sweep;                       // --resize-sweep
            long frames = 0;
            int  theme = -1;
            int  width = 0, height = 0;              // --size
            bool hidden = false;

            bool machine() const noexcept { return frames > 0 || !shot.empty() || !sweep.empty(); }
        };

        App(CommandLine line, funkgui::desktop::AppOptions options)
            : funkgui::desktop::App(pinned(line, std::move(options))), line_(std::move(line))
        {
        }

        static CommandLine parse(int argc, char** argv)
        {
            CommandLine c;
            c.program = argc > 0 && argv[0] != nullptr ? std::filesystem::path(argv[0]).filename().string() : "example";
            bool bad = false, help = false;
            for (int i = 1; i < argc; ++i)
            {
                const bool more = i + 1 < argc;
                if (std::strcmp(argv[i], "--frames") == 0 && more)
                    c.frames = std::atol(argv[++i]);
                else if (std::strcmp(argv[i], "--shot") == 0 && more)
                    c.shot = argv[++i];
                else if (std::strcmp(argv[i], "--theme") == 0 && more)
                    c.theme = std::atoi(argv[++i]);
                else if (std::strcmp(argv[i], "--size") == 0 && more)
                {
                    char x = 0;
                    if (std::sscanf(argv[++i], "%d%c%d", &c.width, &x, &c.height) != 3 || (x != 'x' && x != 'X')
                        || c.width < 1 || c.height < 1)
                        bad = true;
                }
                else if (std::strcmp(argv[i], "--resize-sweep") == 0 && more)
                    c.sweep = argv[++i];
                else if (std::strcmp(argv[i], "--hidden") == 0)
                    c.hidden = true;
                else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
                    help = true;
                else
                    bad = true;
            }
            if (c.frames < 0 || c.theme < -1 || c.theme > 1)
                bad = true;
            if (bad || help)
            {
                std::fprintf(bad ? stderr : stdout,
                             "usage: %s [--frames <n>] [--shot <file.png>] [--theme <0|1>] [--size <w>x<h>] [--hidden] "
                             "[--resize-sweep <folder>] [--help]\n",
                             c.program.c_str());
                std::exit(bad ? 2 : 0);              // before anything is open
            }
            return c;
        }

        // A machine's run: a pinned clock, and no waiting for the display.
        static funkgui::desktop::AppOptions pinned(const CommandLine& line, funkgui::desktop::AppOptions options)
        {
            if (line.machine())
            {
                options.fixedDt = 1.0f / 60.0f;
                options.vsync = false;
            }
            return options;
        }

        funkgui::desktop::WindowOptions apply(funkgui::desktop::WindowOptions options)
        {
            if (line_.width > 0 && windows().empty() && !sized_)
            {
                options.width = line_.width;
                options.height = line_.height;
                sized_ = true;
            }
            if (line_.hidden)
            {
                options.hidden = true;
                options.runHidden = true;
            }
            if (line_.theme >= 0)
                options.themeIndex = line_.theme;
            return options;
        }

        // --resize-sweep (the top of this file). 0, or 1 when a step failed.
        int resizeSweep(funkgui::desktop::Window& w)
        {
            std::error_code ec;
            const std::filesystem::path dir(line_.sweep);
            std::filesystem::create_directories(dir, ec);
            const int w0 = w.diagnostics().logicalW, h0 = w.diagnostics().logicalH;
            std::vector<std::pair<int, int>> sizes;
            for (int i = 1; i <= 4; ++i)                 // one px at a time, odd and even
                sizes.emplace_back(w0 - i, h0 - i);
            for (int i = 1; i <= 24; ++i)                // down in uneven steps (the limits stop it at the smallest)
                sizes.emplace_back(w0 - 4 - 37 * i, h0 - 4 - 19 * i);
            for (int i = 1; i <= 24; ++i)                // and up again
                sizes.emplace_back(w0 - 4 - 37 * 24 + 37 * i, h0 - 4 - 19 * 24 + 19 * i);
            int code = 0, n = 0;
            for (const auto& [sw, sh] : sizes)
            {
                ++n;
                if (!w.isOpen() || !w.setSize(std::max(1, sw), std::max(1, sh)))
                {
                    std::fprintf(stderr, "%s: the window cannot be resized (a fixed Panel?)\n", line_.program.c_str());
                    return 1;
                }
                // Turns until the window has drawn a size that no longer changes (the limits may clamp the one asked).
                int lastW = -1, lastH = -1, still = 0;
                for (int turn = 0; turn < 120 && still < 3 && pump(); ++turn)
                {
                    const auto d = w.diagnostics();
                    still = d.physW == lastW && d.physH == lastH ? still + 1 : 0;
                    lastW = d.physW;
                    lastH = d.physH;
                }
                const auto d = w.diagnostics();
                char file[64];
                std::snprintf(file, sizeof file, "resize-%03d-%dx%d.png", n, d.logicalW, d.logicalH);
                std::string why;
                const bool written = w.writePng((dir / file).string(), &why);
                const bool reached = (d.logicalW == sw || sw < d.logicalW) && (d.logicalH == sh || sh < d.logicalH);
                std::printf("%s: step %03d asked %dx%d  panel %dx%d  drawable %dx%d  scale %.4f  resizeFrames %u  "
                            "resizeSkipped %u  %s%s\n",
                            line_.program.c_str(), n, sw, sh, d.logicalW, d.logicalH, d.physW, d.physH, d.scale,
                            d.resizeFrames, d.resizeSkipped, written ? (dir / file).string().c_str() : why.c_str(),
                            reached ? "" : "  (NOT REACHED)");
                if (!written || !reached)
                    code = 1;
            }
            return code;
        }

        // More than one colour: anything was drawn on the ground.
        static bool varied(const funkgui::Image& img)
        {
            for (std::size_t i = 4; i + 3 < img.rgba.size(); i += 4)
                if (std::memcmp(&img.rgba[i], &img.rgba[0], 3) != 0)
                    return true;
            return false;
        }

        // "x.png" -> "x-<n>.png"
        static std::string numbered(const std::string& file, int n)
        {
            const std::filesystem::path p(file);
            return (p.parent_path() / (p.stem().string() + "-" + std::to_string(n) + p.extension().string())).string();
        }

        CommandLine line_;
        bool sized_ = false;                         // --size went to the first window
    };
}

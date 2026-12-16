// FUNKGUI_TEST name=fg.desktop.gradient timeout=300 gpu=1 links=desktop
//
// fg.desktop.gradient (v0.29.0, Canvas::gradient and Canvas::shadow on the GPU): a hidden DesktopHost window draws a
// Panel with every gradient kind and spread (rounded, four radii, translucent, one under a clip, hard stops),
// interleaved with primitives, a shadow and an image draw, through BgfxSink on the real GPU path (Metal, Direct3D 11,
// or Vulkan on X11: lavapipe on FunkGui's Linux machines), and the frame read back is compared with SoftRaster's image
// of the same recorded frame at one sample a pixel (the GPU's own sampling). As fg.desktop.host, on Linux it runs only
// when DISPLAY is set and otherwise skips every row with a note. Spec rows only.
//   open.*     the window opened and drew its frames
//   steps.*    the frame holds every kind of draw: gradients of the four kinds, an image, primitives between them
//   gpu.*      every pixel's channels within kTolerance of SoftRaster's but for at most kEdgeShare of them (hard edges
//              through pixel centres, where a float of difference moves a sample to the other side), and the gradients
//              drawn (not the ground) at their boxes' middles

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using funkgui::Gradient;
using funkgui::Rect;

namespace
{
    constexpr int kW = 360, kH = 240;
    constexpr uint32_t kPicture = 77;
    constexpr int kTolerance = 3;                    // a channel's difference that is rounding
    // At most this share of the channels beyond it: samples on a hard edge (a hard stop, a repeat's seam) that passes
    // exactly through pixel centres, where a float of difference puts the sample on the other side and the channel
    // changes outright. Measured on lavapipe (2026-12-16): 0.06 % (the conic's two hard diagonals through its centre),
    // every other channel within 2.
    constexpr double kEdgeShare = 0.002;

    class GradientPanel final : public funkgui::Panel
    {
    public:
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return kW; }
        int  height() const override { return kH; }
        void tick(float) override {}
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            const Col red{ 230, 30, 40, 255 }, blue{ 30, 60, 230, 255 }, yellow{ 250, 220, 20, 255 };
            const Col clear{ 30, 200, 120, 0 }, half{ 255, 255, 255, 128 };
            c.rrect(8, 8, 344, 224, 10, Col{ 44, 48, 56, 255 });
            c.shadow(Rect{ 20, 20, 100, 60 }, 10, 3, 5, 12, 0, Col{ 0, 0, 0, 160 });
            c.gradient(Rect{ 20, 20, 100, 60 }, Gradient::linear(120.0f, { { 0, red }, { 0.5f, half }, { 1, blue } }),
                       10.0f);
            c.rrect(30, 50, 30, 10, 3, yellow);
            c.gradient(Rect{ 135, 20, 100, 60 }, Gradient::radial({ { 0, yellow }, { 0.6f, red }, { 1, clear } },
                                                                    0.4f, 0.5f, 0.4f, 0.6f),
                       4.0f, 20.0f, 0.0f, 12.0f);
            c.image(kPicture, Rect{ 150, 40, 30, 30 }, 6.0f, 0.8f);
            c.gradient(Rect{ 250, 20, 90, 60 },
                       Gradient::conic(45.0f, { { 0, red }, { 0.25f, red }, { 0.25f, blue }, { 0.5f, yellow } })
                           .withSpread(Gradient::Spread::repeat),
                       30.0f);
            c.gradient(Rect{ 20, 100, 100, 60 },
                       Gradient::diamond({ { 0, yellow }, { 0.3f, blue }, { 0.6f, red } }, 0.5f, 0.5f, 0.3f, 0.4f)
                           .withSpread(Gradient::Spread::reflect),
                       8.0f, 0.7f);
            {
                funkgui::Canvas::ClipScope clip(c, Rect{ 140, 110, 80, 40 });
                c.gradient(Rect{ 135, 100, 100, 60 },
                           Gradient::linear(0.0f, { { 0.2f, blue }, { 0.3f, yellow } })
                               .withSpread(Gradient::Spread::repeat),
                           12.0f);
                c.rrect(150, 120, 20, 20, 10, red);
            }
            c.gradient(Rect{ 250, 100, 90, 60 }, Gradient::radial(red, blue).withSpread(Gradient::Spread::repeat),
                       0.0f);
            c.gradient(Rect{ 20, 175, 320, 50 }, Gradient::linear(90.0f, { { 0, Col{ 10, 10, 10, 255 } },
                                                                           { 1, Col{ 240, 240, 240, 255 } } }),
                       25.0f);
            c.rrect(150, 190, 60, 20, 4, Col{ 20, 20, 20, 200 }, 2.0f, yellow);
        }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.gradient", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    std::vector<uint8_t> checker(4u * 4u * 4u);
    for (int i = 0; i < 16; ++i)
    {
        const bool on = ((i % 4) + (i / 4)) % 2 == 0;
        checker[static_cast<std::size_t>(i) * 4u + 0u] = on ? 255 : 20;
        checker[static_cast<std::size_t>(i) * 4u + 1u] = on ? 255 : 120;
        checker[static_cast<std::size_t>(i) * 4u + 2u] = on ? 255 : 40;
        checker[static_cast<std::size_t>(i) * 4u + 3u] = 255;
    }
    funkgui::images::set(kPicture, 4, 4, checker.data());

    GradientPanel panel;
    funkgui::desktop::Options options;
    options.title = "fg.desktop.gradient";
    options.themeIndex = 0;
    options.hidden = true;
    options.vsync = false;
    options.fixedDt = 1.0f / 60.0f;
    options.prefsFile = false;
    funkgui::desktop::DesktopHost host(panel, options);
    std::string why;
    const bool opened = host.open(why);
    if (!opened)
        std::printf("NOTE     open() failed: %s\n", why.c_str());
    P.eq("open.ok", opened, 1);
    if (!opened)
        return P.finish();
    for (int i = 0; i < 4 && host.pump(); ++i)
        host.nudgeFullRate();
    const funkgui::desktop::DesktopHost::Diagnostics d = host.diagnostics();
    std::printf("NOTE     renderer %s, %d x %d px, scale %.3f\n", d.renderer.c_str(), d.physW, d.physH, d.scale);
    P.ge("open.frames", static_cast<double>(d.frames), 2);
    P.eq("open.no_overflow", static_cast<int64_t>(d.overflows), 0);

    // The same frame on the CPU.
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    funkgui::Canvas canvas(atlas);
    funkgui::FrameInfo info;
    info.logicalW = kW;
    info.logicalH = kH;
    info.dpi = static_cast<float>(d.scale);
    info.clear = funkgui::Theme::byIndex(0).ground;
    canvas.begin(info);
    panel.draw(canvas, funkgui::Theme::byIndex(0));
    const funkgui::PrimList& list = canvas.end();
    std::vector<funkgui::DrawStep> steps;
    funkgui::drawSteps(list, steps);
    int gradients = 0, images = 0, runs = 0;
    for (const funkgui::DrawStep& s : steps)
    {
        gradients += s.kind == funkgui::DrawStep::Kind::gradient ? 1 : 0;
        images += s.kind == funkgui::DrawStep::Kind::image ? 1 : 0;
        runs += s.kind == funkgui::DrawStep::Kind::prims ? 1 : 0;
    }
    P.eq("steps.gradients", gradients, 7);
    P.eq("steps.images", images, 1);
    P.ge("steps.runs_between", runs, 4);
    const funkgui::Image cpu = funkgui::rasterise(list, atlas, 1);

    std::vector<uint8_t> rgba;
    int cw = 0, ch = 0;
    const bool captured = host.capture(rgba, cw, ch, why);
    if (!captured)
        std::printf("NOTE     capture() failed: %s\n", why.c_str());
    P.eq("gpu.captured", captured, 1);
    if (captured)
    {
        P.eq("gpu.size", cw == cpu.w && ch == cpu.h && rgba.size() == cpu.rgba.size(), 1);
        if (cw == cpu.w && ch == cpu.h && rgba.size() == cpu.rgba.size())
        {
            std::size_t over = 0, channels = 0, histogram[6] = {};
            int worst = 0, wx = 0, wy = 0;
            for (std::size_t i = 0; i < rgba.size(); i += 4u)
                for (std::size_t k = 0; k < 3u; ++k)
                {
                    const int delta = std::abs(static_cast<int>(rgba[i + k]) - static_cast<int>(cpu.rgba[i + k]));
                    ++channels;
                    ++histogram[std::min(delta, 5)];
                    if (delta > kTolerance)
                        ++over;
                    if (delta > worst)
                    {
                        worst = delta;
                        wx = static_cast<int>((i / 4u) % static_cast<std::size_t>(cw));
                        wy = static_cast<int>((i / 4u) / static_cast<std::size_t>(cw));
                    }
                }
            const double share = static_cast<double>(over) / static_cast<double>(channels);
            std::printf("NOTE     GPU against SoftRaster: largest channel difference %d (at %d, %d); %zu of %zu "
                        "channels over %d (%.4f %%); |difference| 0: %zu, 1: %zu, 2: %zu, 3: %zu, 4: %zu, 5+: %zu\n",
                        worst, wx, wy, over, channels, kTolerance, share * 100.0, histogram[0], histogram[1],
                        histogram[2], histogram[3], histogram[4], histogram[5]);
            P.le("gpu.share_over_tolerance", share, kEdgeShare);
            // The middle of each gradient's box is drawn by both (not the ground).
            const Col ground = info.clear;
            const double s = static_cast<double>(cw) / kW;
            const float centres[][2] = { { 70, 50 }, { 185, 30 }, { 295, 50 }, { 70, 130 }, { 180, 145 },
                                         { 295, 130 }, { 100, 200 } };
            bool drawn = true;
            for (const auto& c : centres)
            {
                const auto at = (static_cast<std::size_t>(c[1] * s) * static_cast<std::size_t>(cw)
                                 + static_cast<std::size_t>(c[0] * s)) * 4u;
                const bool ground1 = rgba[at] == ground.r && rgba[at + 1] == ground.g && rgba[at + 2] == ground.b;
                drawn = drawn && !ground1;
            }
            P.eq("gpu.gradients_drawn", drawn, 1);
            funkgui::Image gpu;
            gpu.w = cw;
            gpu.h = ch;
            gpu.rgba = rgba;
            funkgui::writePng(gpu, "desktop-gradient-gpu.png");
            funkgui::writePng(cpu, "desktop-gradient-softraster.png");
        }
    }
    host.close();
    funkgui::images::remove(kPicture);
    return P.finish();
}

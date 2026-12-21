// FUNKGUI_TEST name=fg.desktop.text timeout=300 gpu=1 links=desktop
//
// fg.desktop.text (v0.29.0, text runs on the GPU): a hidden DesktopHost window draws a Panel of 200 labels in a
// loaded face (Inter, test/unit/text_fixtures.h) over 200 boxes, with bundled-face text, a clipped run, a fallback face
// and a gradient between them, through BgfxSink on the real GPU path (Metal, Direct3D 11, or Vulkan on X11: lavapipe
// on FunkGui's Linux machines), and the frame read back is compared with SoftRaster's image of the same recorded frame
// at one sample a pixel. As fg.desktop.host, on Linux it runs only when DISPLAY is set and otherwise skips every row
// with a note. Spec rows only.
//   open.*   the window opened and drew its frames
//   plan.*   the draw calls BgfxSink makes for the frame (canvas/Expand.h coalesceText) and bgfx's own count of them
//   gpu.*    every pixel's channels within kTolerance of SoftRaster's but for at most kShare of them, and the labels
//            drawn (ink where SoftRaster has ink)

#include "text_fixtures.h"

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using funkgui::Rect;

namespace
{
    constexpr int kW = 980, kH = 560;
    constexpr int kTolerance = 3;                    // a channel's difference that is rounding
    // At most this share of the channels beyond it: the GPU interpolates a glyph's texel coordinates and filters the
    // atlas in its own precision (a fraction of a texel), which moves a channel on a glyph's steep edge by a few
    // levels. Measured on lavapipe (2026-12-16): see the NOTE line this test prints.
    constexpr double kShare = 0.002;

    class TextPanel final : public funkgui::Panel
    {
    public:
        uint16_t face = 0;
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return kW; }
        int  height() const override { return kH; }
        void tick(float) override {}
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            funkgui::TextStyle label;
            label.px = 15.6f;
            label.font = face;
            const Col box{ 48, 54, 66, 255 }, ink{ 232, 236, 242, 255 };
            for (int i = 0; i < 200; ++i)
            {
                const float x = 8.0f + static_cast<float>(i % 8) * 120.0f, y = 8.0f + static_cast<float>(i / 8) * 20.0f;
                c.rrect(x, y, 114.0f, 18.0f, 4.0f, box);
                c.text(("Label " + std::to_string(i) + (i % 3 == 0 ? " AVA" : " \xe2\x86\x92")).c_str(), x + 6.0f,
                       y + 1.0f, label, ink);
            }
            c.gradient(Rect{ 8, 512, 300, 40 }, funkgui::Gradient::linear(90.0f, { { 0, box }, { 1, Col{ 30, 90, 160, 255 } } }),
                       6.0f);
            funkgui::TextStyle big = label;
            big.px = 30.0f;
            c.text("Proportional \xe2\x80\x9ctext\xe2\x80\x9d over a gradient", 16, 514, big, ink);
            c.text("Bundled face 0123", 470, 524, funkgui::TextStyle{ 15.0f }, ink);
            {
                funkgui::Canvas::ClipScope clip(c, Rect{ 640, 512, 120, 40 });
                c.text("Clipped at the edge of its box", 640, 516, big, Col{ 250, 200, 90, 255 });
            }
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
    T::Probe P("fg.desktop.text", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    namespace fx = text_fixtures;
    TextPanel panel;
    panel.face = funkgui::fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin");
    const uint16_t symbols = funkgui::fonts::load(std::span<const uint8_t>(fx::symbolsOtf, sizeof fx::symbolsOtf));
    const uint16_t chain[] = { symbols };
    funkgui::fonts::setFallbacks(panel.face, chain);
    P.eq("setup.faces", panel.face != 0 && symbols != 0, 1);

    funkgui::desktop::Options options;
    options.title = "fg.desktop.text";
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
    const bgfx::Stats* stats = bgfx::getStats();
    const uint32_t bgfxDraws = stats != nullptr ? stats->numDraw : 0u;

    // The same frame on the CPU.
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    funkgui::Canvas canvas(atlas);
    funkgui::FrameInfo info;
    info.logicalW = kW;
    info.logicalH = kH;
    info.dpi = static_cast<float>(d.scale);
    info.clear = funkgui::Theme::byIndex(0).ground;
    info.textGamma = funkgui::Theme::byIndex(0).textGamma;
    canvas.begin(info);
    panel.draw(canvas, funkgui::Theme::byIndex(0));
    const funkgui::PrimList& list = canvas.end();
    std::vector<funkgui::DrawStep> steps, plan;
    funkgui::drawSteps(list, steps);
    funkgui::coalesceText(list, steps, plan);
    std::printf("NOTE     %zu text runs (%zu glyphs) and %zu primitives: drawSteps %zu steps, BgfxSink's plan %zu draw "
                "calls; bgfx counted %u draw calls in its last frame\n",
                list.textRuns.size(), list.runGlyphs.size(), list.prims.size(), steps.size(), plan.size(),
                static_cast<unsigned>(bgfxDraws));
    P.eq("plan.runs", list.textRuns.size(), 202);
    P.le("plan.draw_calls", static_cast<double>(plan.size()), 6);
    // bgfx counts BgfxSink's submits and the view's touch (the clear): the plan's draw calls plus one.
    P.eq("plan.bgfx_counted", bgfxDraws == plan.size() + 1, 1);
    P.eq("plan.missing", list.missingGlyphs, 0);
    const funkgui::Image cpu = funkgui::rasterise(list, atlas, 1);

    std::vector<uint8_t> rgba;
    int cw = 0, ch = 0;
    const bool captured = host.capture(rgba, cw, ch, why);
    if (!captured)
        std::printf("NOTE     capture() failed: %s\n", why.c_str());
    P.eq("gpu.captured", captured, 1);
    if (captured)
    {
        const bool sameSize = cw == cpu.w && ch == cpu.h && rgba.size() == cpu.rgba.size();
        P.eq("gpu.size", sameSize, 1);
        if (sameSize)
        {
            std::size_t over = 0, channels = 0, histogram[6] = {}, inkCpu = 0, inkBoth = 0;
            int worst = 0, wx = 0, wy = 0;
            for (std::size_t i = 0; i < rgba.size(); i += 4u)
            {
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
                if (cpu.rgba[i] > 160)
                {
                    ++inkCpu;
                    inkBoth += rgba[i] > 160 ? 1u : 0u;
                }
            }
            const double share = static_cast<double>(over) / static_cast<double>(channels);
            std::printf("NOTE     GPU against SoftRaster: largest channel difference %d (at %d, %d); %zu of %zu "
                        "channels over %d (%.4f %%); |difference| 0: %zu, 1: %zu, 2: %zu, 3: %zu, 4: %zu, 5+: %zu\n",
                        worst, wx, wy, over, channels, kTolerance, share * 100.0, histogram[0], histogram[1],
                        histogram[2], histogram[3], histogram[4], histogram[5]);
            P.le("gpu.share_over_tolerance", share, kShare);
            P.ge("gpu.ink", static_cast<double>(inkCpu), 20000);
            P.ge("gpu.ink_matches", static_cast<double>(inkBoth), 0.995 * static_cast<double>(inkCpu));
            funkgui::Image gpu;
            gpu.w = cw;
            gpu.h = ch;
            gpu.rgba = rgba;
            funkgui::writePng(gpu, "desktop-text-gpu.png");
            funkgui::writePng(cpu, "desktop-text-softraster.png");
        }
    }
    host.close();
    funkgui::fonts::unload(panel.face);
    funkgui::fonts::unload(symbols);
    return P.finish();
}

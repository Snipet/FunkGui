// FUNKGUI_TEST name=fg.desktop.guard timeout=600 gpu=1 links=desktop
//
// fg.desktop.guard (v0.29.0): BgfxSink's optional resources, stale text and hostile values on the GPU path. A hidden
// DesktopHost window (Metal, Direct3D 11, or Vulkan on X11: lavapipe on FunkGui's Linux machines) draws a Panel whose
// content the test switches, and capture() reads back the last recording drawn again through the window's sink. As
// fg.desktop.host, on Linux it runs only when DISPLAY is set and otherwise skips every row with a note. Spec rows only.
//   open.*      the window opened and drew
//   gradient.*  with the gradient program refused (BgfxSink::setTestRefusals): a frame without gradients is byte for
//               byte the frame drawn with it; a frame with gradients is drawn (its primitives, text and picture) byte
//               for byte as the same frame without its gradients, each gradient counted in gradientsNotDrawn
//   atlas.*     with the glyph atlas's texture refused: the frame is drawn as the same frame without its text runs,
//               each run counted in textRunsWithoutAtlas
//   stale.*     a kept frame drawn again after the atlas was rebuilt draws its text runs as nothing and counts them
//               (staleTextRuns: through a sink of the test's, offscreen); fonts::generation() changed, which is what
//               tells a host to record it again, and (v0.29.0) the host's capture() does: its runs draw
//   storm.*     every record call with NaN and infinite arguments between the calls of a scene, and huge finite
//               calls under an opaque cover: drawn byte for byte as the scene alone, in bounded time

#include "canvas_guard_storm.h"
#include "text_fixtures.h"

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
// gpu/BgfxSink.h names no JUCE symbol (FunkGui::desktop compiles BgfxSink.cpp without JUCE). Indented, so that
// cmake/FunkGuiTargets.cmake's _funkgui_needs_juce, which takes every funkgui/gpu/ header for JUCE, keeps this test in
// the JUCE-free desktop preset.
  #include <funkgui/gpu/BgfxSink.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#include <bgfx/bgfx.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::Gradient;
using funkgui::Rect;

namespace
{
    constexpr int kW = 320, kH = 200;

    enum class Scene { plain, paint, storm, clean };

    class GuardPanel final : public funkgui::Panel
    {
    public:
        Scene    scene = Scene::plain;
        bool     gradients = true;                   // Scene::paint: with its gradients
        bool     runs = true;                        // Scene::paint: with its text runs
        uint16_t face = 0;

        void attach(funkgui::HostServices&) override {}
        int  width() const override { return kW; }
        int  height() const override { return kH; }
        void tick(float) override {}
        void draw(Canvas& c, const funkgui::Theme&) override
        {
            const Col ink{ 225, 230, 235, 255 }, red{ 230, 30, 40, 255 }, blue{ 30, 60, 230, 255 };
            switch (scene)
            {
                case Scene::plain:
                case Scene::paint:
                {
                    const bool paint = scene == Scene::paint;
                    c.rrect(8, 8, 304, 184, 8, Col{ 44, 48, 56, 255 });
                    if (paint && gradients)
                        c.gradient(Rect{ 20, 20, 120, 60 }, Gradient::linear(120.0f, red, blue), 8.0f);
                    c.rrect(30, 40, 40, 16, 4, Col{ 250, 220, 20, 255 });
                    c.text("Bundled 123", 30, 90, funkgui::TextStyle{ 14.0f }, ink);
                    if (paint && runs && face != 0)
                    {
                        funkgui::TextStyle st{ 16.0f };
                        st.font = face;
                        c.text("Loaded face", 30, 115, st, ink);
                    }
                    if (paint && gradients)
                        c.gradient(Rect{ 160, 20, 140, 80 }, Gradient::radial(red, blue), 12.0f, 0.8f);
                    c.image(guardstorm::kPicture, Rect{ 170, 110, 40, 40 }, 6.0f);
                    if (paint && runs && face != 0)
                    {
                        funkgui::TextStyle st{ 12.0f };
                        st.font = face;
                        c.text("Second run", 220, 160, st, ink);
                    }
                    c.segment(20, 170, 150, 150, 2.0f, ink);
                    break;
                }
                case Scene::storm:
                case Scene::clean:
                {
                    const bool storm = scene == Scene::storm;
                    if (storm)
                        guardstorm::huge(c, face);
                    c.rrect(-20, -20, kW + 40, kH + 40, 0, Col{ 30, 34, 40, 255 });   // an opaque cover
                    const uint16_t f = face;
                    if (storm)
                        guardstorm::scene(c, f, [f](Canvas& cv) { guardstorm::nonFinite(cv, f); });
                    else
                        guardstorm::scene(c, f, [](Canvas&) {});
                    break;
                }
            }
        }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    void claim(T::Probe& P, const std::string& key, bool ok, const std::string& what)
    {
        std::printf("%s %s: %s\n", ok ? "CLAIM   " : "FAILED  ", key.c_str(), what.c_str());
        P.eq(key, ok ? 1 : 0, 1);
    }

    struct Shot
    {
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        bool ok = false;
    };

    // Records the panel's current content (pumped frames) and reads it back.
    Shot shoot(funkgui::desktop::DesktopHost& host)
    {
        for (int i = 0; i < 2 && host.pump(); ++i)
            host.nudgeFullRate();
        Shot s;
        std::string why;
        s.ok = host.capture(s.rgba, s.w, s.h, why);
        if (!s.ok)
            std::printf("NOTE     capture() failed: %s\n", why.c_str());
        return s;
    }

    // Captures the last recording again, without recording.
    Shot again(funkgui::desktop::DesktopHost& host)
    {
        Shot s;
        std::string why;
        s.ok = host.capture(s.rgba, s.w, s.h, why);
        return s;
    }

    bool same(const Shot& a, const Shot& b)
    {
        return a.ok && b.ok && a.w == b.w && a.h == b.h && a.w > 0 && a.rgba == b.rgba;
    }

    std::size_t differing(const Shot& a, const Shot& b)
    {
        if (!a.ok || !b.ok || a.rgba.size() != b.rgba.size())
            return static_cast<std::size_t>(-1);
        std::size_t n = 0;
        for (std::size_t i = 0; i < a.rgba.size(); i += 4u)
            n += (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2]) ? 1 : 0;
        return n;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.guard", "", argc, argv);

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
    std::vector<uint8_t> px(4u * 4u * 4u);
    for (int i = 0; i < 16; ++i)
    {
        const bool on = ((i % 4) + (i / 4)) % 2 == 0;
        px[static_cast<std::size_t>(i) * 4u + 0u] = on ? 255 : 20;
        px[static_cast<std::size_t>(i) * 4u + 1u] = on ? 255 : 120;
        px[static_cast<std::size_t>(i) * 4u + 2u] = on ? 255 : 40;
        px[static_cast<std::size_t>(i) * 4u + 3u] = 255;
    }
    funkgui::images::set(guardstorm::kPicture, 4, 4, px.data());

    GuardPanel panel;
    panel.face = funkgui::fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin");
    P.eq("open.face", panel.face != 0, 1);
    funkgui::desktop::Options options;
    options.title = "fg.desktop.guard";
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
    using Sink = funkgui::BgfxSink;

    // ---- gradient.*
    panel.scene = Scene::plain;
    const Shot plain = shoot(host);
    P.eq("open.captured", plain.ok, 1);
    std::printf("NOTE     renderer %s, %d x %d px\n", host.diagnostics().renderer.c_str(), plain.w, plain.h);
    Sink::setTestRefusals({ true, false });
    const Shot plainRefused = shoot(host);
    claim(P, "gradient.plain_identical", same(plain, plainRefused),
          "a frame without gradients is byte for byte the same with the gradient program refused");

    panel.scene = Scene::paint;
    panel.gradients = false;
    const Shot withoutGradients = shoot(host);
    panel.gradients = true;
    const Sink::Skipped before = Sink::totalSkipped();
    const Shot refused = shoot(host);
    const Sink::Skipped after = Sink::totalSkipped();
    std::printf("NOTE     gradient program refused: %u gradient draws not drawn; %zu pixels differ from the frame "
                "without gradients\n",
                static_cast<unsigned>(after.gradientsNotDrawn - before.gradientsNotDrawn),
                differing(refused, withoutGradients));
    claim(P, "gradient.frame_drawn", same(refused, withoutGradients),
          "with the program refused, a frame with gradients draws as the same frame without them");
    claim(P, "gradient.counted", after.gradientsNotDrawn - before.gradientsNotDrawn >= 2
                                     && !Sink::gradientProgramReady(),
          "each gradient that was not drawn is counted, and the program is reported missing");
    Sink::setTestRefusals({ false, false });
    const Shot drawn = shoot(host);
    claim(P, "gradient.back", drawn.ok && !same(drawn, withoutGradients) && Sink::gradientProgramReady(),
          "with the refusal lifted the gradients draw again");

    // ---- atlas.*
    panel.runs = false;
    const Shot withoutRuns = shoot(host);
    panel.runs = true;
    Sink::setTestRefusals({ false, true });
    const Sink::Skipped b2 = Sink::totalSkipped();
    const Shot noAtlas = shoot(host);
    const Sink::Skipped a2 = Sink::totalSkipped();
    claim(P, "atlas.frame_drawn", same(noAtlas, withoutRuns),
          "with the glyph atlas refused, the frame draws as the same frame without its text runs");
    claim(P, "atlas.counted", a2.textRunsWithoutAtlas - b2.textRunsWithoutAtlas >= 2,
          "each run that was not drawn is counted");
    Sink::setTestRefusals({ false, false });

    // ---- stale.*
    const Shot fresh = shoot(host);
    claim(P, "stale.fresh", fresh.ok && !same(fresh, withoutRuns), "the runs draw with the atlas");
    // The frame as the host keeps it, recorded here too: since v0.29.0 the host's capture() records a stale frame
    // again (DesktopHost.h), so the sink's own rule is seen through a sink of the test's, offscreen.
    funkgui::PrimList keptList;
    {
        Canvas recorder(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = kW;
        info.logicalH = kH;
        info.dpi = static_cast<float>(host.diagnostics().scale);
        info.clear = funkgui::Theme::byIndex(0).ground;
        info.textGamma = funkgui::Theme::byIndex(0).textGamma;
        recorder.begin(info);
        panel.draw(recorder, funkgui::Theme::byIndex(0));
        keptList = recorder.end();
    }
    const uint64_t g0 = funkgui::fonts::generation();
    funkgui::fonts::setAtlasLimits(funkgui::fonts::atlasLimits());   // rebuilt empty: a new generation
    funkgui::fonts::prewarm(panel.face, "x");        // a glyph in it, so the sink has an atlas of that generation
    const uint64_t g1 = funkgui::fonts::generation();
    uint32_t staleOffscreen = 0;
    {
        const bgfx::Caps* caps = bgfx::getCaps();
        const auto view = static_cast<bgfx::ViewId>(caps != nullptr ? caps->limits.maxViews - 2u : 0u);
        const bgfx::TextureHandle target = bgfx::createTexture2D(static_cast<uint16_t>(host.diagnostics().physW),
                                                                 static_cast<uint16_t>(host.diagnostics().physH),
                                                                 false, 1, bgfx::TextureFormat::BGRA8,
                                                                 BGFX_TEXTURE_RT);
        const bgfx::FrameBufferHandle fb = bgfx::isValid(target) ? bgfx::createFrameBuffer(1, &target, true)
                                                                 : bgfx::FrameBufferHandle(BGFX_INVALID_HANDLE);
        if (bgfx::isValid(fb))
        {
            Sink offscreen;
            static_cast<void>(offscreen.submit(keptList, view, fb, host.diagnostics().physW,
                                               host.diagnostics().physH));
            staleOffscreen = offscreen.lastSkipped().staleTextRuns;
            bgfx::frame();
            bgfx::setViewFrameBuffer(view, BGFX_INVALID_HANDLE);
            bgfx::destroy(fb);                       // and its texture
            bgfx::frame();
        }
    }
    const Sink::Skipped b3 = Sink::totalSkipped();
    const Shot kept = again(host);                   // the kept recording: recorded again by capture()
    const Sink::Skipped a3 = Sink::totalSkipped();
    std::printf("NOTE     after the rebuild: generation %llu -> %llu; the kept recording drawn offscreen: %u stale "
                "runs; capture(): %u\n",
                static_cast<unsigned long long>(g0), static_cast<unsigned long long>(g1),
                static_cast<unsigned>(staleOffscreen), static_cast<unsigned>(a3.staleTextRuns - b3.staleTextRuns));
    claim(P, "stale.generation", g1 != g0, "fonts::generation() changed with the rebuild");
    claim(P, "stale.counted", staleOffscreen >= 2,
          "the kept recording drawn again draws its runs as nothing, each counted as stale");
    claim(P, "stale.capture_records_again", a3.staleTextRuns == b3.staleTextRuns && same(kept, fresh),
          "capture() records the stale frame again: its runs draw, none stale (v0.29.0)");
    const Shot rerecorded = shoot(host);
    claim(P, "stale.rerecorded", same(rerecorded, fresh), "recorded again, the frame draws its runs as before");

    // ---- storm.*
    panel.scene = Scene::clean;
    const Shot clean = shoot(host);
    panel.scene = Scene::storm;
    const auto t0 = std::chrono::steady_clock::now();
    const Shot stormy = shoot(host);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("NOTE     the storm frame (recorded and drawn three times) took %.3f s; %zu pixels differ\n", s,
                differing(stormy, clean));
    claim(P, "storm.identical", same(stormy, clean),
          "the scene with the storm draws byte for byte as the scene alone on the GPU");
    P.le("storm.seconds", s, 240.0);
    P.eq("storm.no_overflow", static_cast<int64_t>(host.diagnostics().overflows), 0);

    host.close();
    funkgui::images::remove(guardstorm::kPicture);
    funkgui::fonts::unload(panel.face);
    return P.finish();
}

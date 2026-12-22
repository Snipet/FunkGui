// FUNKGUI_TEST name=fg.desktop.limits timeout=600 gpu=1 links=desktop
//
// fg.desktop.limits (v0.30.0; gpu/BgfxContext.h "bgfx's memory", gpu/BgfxSink.h "Spilled frames" and Result::held):
// bgfx is started with little memory and nothing is drawn less for it. A hidden DesktopHost window starts bgfx (Metal,
// Direct3D 11, or Vulkan on X11: lavapipe on FunkGui's Linux machines); the test's own BgfxSinks draw offscreen and
// read back. As fg.desktop.host, on Linux it runs only when DISPLAY is set and otherwise skips every row with a note.
// Spec rows only.
//   start.*   the limits bgfx was started with
//   spill.*   a frame of every draw kind, with the transient buffer full: submitted from buffers of its own, byte for
//             byte the frame that fitted, as instances and as vertices; refused, or over kMaxSpillBytes: dropped and
//             counted; and a frame larger than the whole transient buffer draws every primitive
//   held.*    a frame of 5,000 draw calls: held, its target untouched, once for each of bgfx's two copies of a frame;
//             then drawn whole, and never held again; a small frame beside it is held with it and drawn with it
//   window.*  the same frame in the window: capture() shows every cell of it, and no overflow is counted

#include "canvas_guard_storm.h"
#include "text_fixtures.h"

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
// Names no JUCE symbol; indented so that _funkgui_needs_juce keeps this test in the desktop preset
// (fg.desktop.gradient_batch has the reason).
  #include <funkgui/gpu/BgfxContext.h>
  #include <funkgui/gpu/BgfxSink.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::BgfxSink;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::Gradient;
using funkgui::Rect;
using Result = funkgui::BgfxSink::Result;

namespace
{
    constexpr int kW = 400, kH = 400;
    constexpr int kCells = 50;                       // a side: 2,500 cells of a gradient and a box, 5,000 draw calls
    constexpr float kCell = 8.0f;
    const Col kBox{ 20, 220, 120, 255 };
    constexpr int kTooMany = static_cast<int>(BgfxSink::kMaxSpillBytes / 80u) + 1;   // boxes kMaxSpillBytes cannot hold

    uint16_t face = 0;

    // Every draw kind but a custom shader, whose quad goes the way of an image's.
    void everything(Canvas& c)
    {
        const Col ink{ 225, 230, 235, 255 }, red{ 230, 30, 40, 255 }, blue{ 30, 60, 230, 255 };
        c.rrect(8, 8, 384, 384, 8, Col{ 44, 48, 56, 255 });
        c.gradient(Rect{ 20, 20, 120, 60 }, Gradient::linear(120.0f, red, blue), 8.0f);
        c.rrect(30, 40, 40, 16, 4, Col{ 250, 220, 20, 255 });
        c.text("Bundled 123", 30, 90, funkgui::TextStyle{ 14.0f }, ink);
        funkgui::TextStyle st{ 16.0f };
        st.font = face;
        c.text("Loaded face", 30, 115, st, ink);
        c.image(guardstorm::kPicture, Rect{ 170, 110, 40, 40 }, 6.0f);
        c.gradient(Rect{ 160, 20, 140, 80 }, Gradient::radial(red, blue), 12.0f, 0.8f);
        c.segment(20, 170, 150, 150, 2.0f, ink);
        for (int i = 0; i < 600; ++i)
            c.rrect(10.0f + 12.0f * static_cast<float>(i % 30), 200.0f + 9.0f * static_cast<float>(i / 30), 9, 7, 2,
                    Col{ static_cast<uint8_t>(i), static_cast<uint8_t>(i * 7), 90, 255 });
    }

    // No two neighbouring draws of a kind, so no two share a draw call.
    void cells(Canvas& c)
    {
        for (int i = 0; i < kCells * kCells; ++i)
        {
            const float x = kCell * static_cast<float>(i % kCells), y = kCell * static_cast<float>(i / kCells);
            c.gradient(Rect{ x, y, kCell, kCell }, Gradient::linear(0.0f, Col{ 90, 0, 0, 255 }, Col{ 0, 0, 90, 255 }));
            c.rrect(x + 2, y + 2, 4, 4, 0, kBox);
        }
    }

    // How many cells of a frame `w` px wide show their box.
    int cellsDrawn(const std::vector<uint8_t>& px, int w, float scale, bool bgra)
    {
        int n = 0;
        for (int i = 0; i < kCells * kCells && !px.empty(); ++i)
        {
            const int x = static_cast<int>((kCell * static_cast<float>(i % kCells) + 4.0f) * scale);
            const int y = static_cast<int>((kCell * static_cast<float>(i / kCells) + 4.0f) * scale);
            const uint8_t* p = px.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w)
                                            + static_cast<std::size_t>(x)) * 4u;
            n += p[1] == kBox.g && p[bgra ? 2 : 0] == kBox.r && p[bgra ? 0 : 2] == kBox.b ? 1 : 0;
        }
        return n;
    }

    class CellsPanel final : public funkgui::Panel
    {
    public:
        bool many = false;
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return kW; }
        int  height() const override { return kH; }
        void tick(float) override {}
        void draw(Canvas& c, const funkgui::Theme&) override
        {
            if (many)
                cells(c);
            else
                c.rrect(4, 4, 20, 20, 4, kBox);
        }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    funkgui::PrimList record(const std::function<void(Canvas&)>& scene)
    {
        Canvas canvas(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = kW;
        info.logicalH = kH;
        info.dpi = 1.0f;
        info.clear = funkgui::Theme::byIndex(0).ground;
        canvas.begin(info);
        scene(canvas);
        return canvas.end();
    }

    // An offscreen target that keeps its picture between frames, as a window does.
    struct Target
    {
        bgfx::ViewId view = 0;
        bgfx::TextureHandle colour = BGFX_INVALID_HANDLE;
        bgfx::FrameBufferHandle fb = BGFX_INVALID_HANDLE;

        bool make(bgfx::ViewId v)
        {
            view = v;
            colour = bgfx::createTexture2D(kW, kH, false, 1, bgfx::TextureFormat::BGRA8, BGFX_TEXTURE_RT);
            if (bgfx::isValid(colour))
                fb = bgfx::createFrameBuffer(1, &colour, false);
            return bgfx::isValid(fb);
        }
        std::vector<uint8_t> read()
        {
            const bgfx::TextureHandle back = bgfx::createTexture2D(kW, kH, false, 1, bgfx::TextureFormat::BGRA8,
                                                                   BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
            const auto blitView = static_cast<bgfx::ViewId>(bgfx::getCaps()->limits.maxViews - 1u);
            bgfx::setViewFrameBuffer(blitView, fb);
            bgfx::touch(blitView);
            bgfx::blit(blitView, back, 0, 0, colour);
            std::vector<uint8_t> px(static_cast<std::size_t>(kW) * static_cast<std::size_t>(kH) * 4u);
            const uint32_t ready = bgfx::readTexture(back, px.data());
            uint32_t at = 0;
            for (int i = 0; i < 8 && at < ready; ++i)
                at = bgfx::frame();
            bgfx::setViewFrameBuffer(blitView, BGFX_INVALID_HANDLE);
            bgfx::destroy(back);
            return px;
        }
        void drop()
        {
            bgfx::setViewFrameBuffer(view, BGFX_INVALID_HANDLE);
            bgfx::setViewClear(view, BGFX_CLEAR_NONE);
            if (bgfx::isValid(fb))
                bgfx::destroy(fb);
            if (bgfx::isValid(colour))
                bgfx::destroy(colour);
        }
        Result submit(BgfxSink& sink, const funkgui::PrimList& l) const { return sink.submit(l, view, fb, kW, kH); }
    };

    // Takes what is left of this frame's transient buffer, as other editors' frames would.
    void fillTransient()
    {
        const uint32_t units = bgfx::getAvailInstanceDataBuffer(1u << 26, 16);
        bgfx::InstanceDataBuffer idb{};
        if (units > 0)
            bgfx::allocInstanceDataBuffer(&idb, units, 16);
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.limits", "", argc, argv);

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
    face = funkgui::fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin");
    std::vector<uint8_t> picture(4u * 4u * 4u);
    for (std::size_t i = 0; i < picture.size(); ++i)
        picture[i] = i % 4u == 3u ? 255 : static_cast<uint8_t>(i * 13u);
    funkgui::images::set(guardstorm::kPicture, 4, 4, picture.data());

    CellsPanel panel;
    funkgui::desktop::Options options;
    options.title = "fg.desktop.limits";
    options.themeIndex = 0;
    options.hidden = true;
    options.vsync = false;
    options.prefsFile = false;
    funkgui::desktop::DesktopHost host(panel, options);
    std::string why;
    const bool opened = host.open(why);
    if (!opened)
        std::printf("NOTE     open() failed: %s\n", why.c_str());
    P.eq("open.ok", opened, 1);
    if (!opened)
        return P.finish();
    host.pump();

    funkgui::BgfxContext& ctx = funkgui::BgfxContext::get();
    const bgfx::Caps* caps = bgfx::getCaps();
    P.eq("start.encoders", caps->limits.maxEncoders, 1);
    P.eq("start.uniform_bytes", static_cast<int64_t>(caps->limits.minUniformBufferSize), 256 << 10);
    P.eq("start.transient_index_bytes", static_cast<int64_t>(caps->limits.maxTransientIbSize), 64 << 10);
    P.eq("start.transient_vertex_bytes", static_cast<int64_t>(caps->limits.maxTransientVbSize),
         static_cast<int64_t>(ctx.config().transientVbBytes));
    P.eq("start.draw_calls_can_grow", caps->limits.maxDrawCalls >= 65535u, 1);

    Target t, second;
    P.eq("open.targets", t.make(static_cast<bgfx::ViewId>(caps->limits.maxViews - 2u))
                             && second.make(static_cast<bgfx::ViewId>(caps->limits.maxViews - 4u)), 1);
    BgfxSink sink;

    // ---- spill.*
    const funkgui::PrimList scene = record(everything);
    P.eq("spill.scene", !scene.prims.empty() && scene.gradients.size() == 2 && scene.images.size() == 1
                            && !scene.textRuns.empty(), 1);
    const funkgui::BgfxContext::Config was = ctx.config();
    for (const bool instancing : { true, false })
    {
        const std::string key = instancing ? "spill.instances" : "spill.vertices";
        funkgui::BgfxContext::Config c = was;
        c.instancing = instancing;
        ctx.configure(c);
        P.eq(key + ".fits", t.submit(sink, scene) == Result::submitted && sink.lastSpillBytes() == 0, 1);
        const uint32_t calls = sink.lastDrawCalls(), bytes = sink.lastUploadBytes();
        const std::vector<uint8_t> fitted = t.read();
        fillTransient();
        const Result r = t.submit(sink, scene);
        P.eq(key + ".spilled", r == Result::submitted && sink.lastSpillBytes() == bytes, 1);
        P.eq(key + ".same_calls", static_cast<int64_t>(sink.lastDrawCalls()), calls);
        P.eq(key + ".same_pixels", t.read() == fitted, 1);
        P.eq(key + ".drawn", std::any_of(fitted.begin() + 4, fitted.end(),
                                         [&, i = std::size_t{ 4 }](uint8_t v) mutable
                                         { return v != fitted[i++ % 4u]; }), 1);
    }
    ctx.configure(was);
    {
        BgfxSink::TestRefusals refusals;
        refusals.spill = true;
        BgfxSink::setTestRefusals(refusals);
        const uint32_t before = sink.overflowCount();
        fillTransient();
        const Result r = t.submit(sink, scene);
        P.eq("spill.refused_dropped", r == Result::droppedOverflow && sink.overflowCount() == before + 1
                                          && sink.lastSpillBytes() == 0, 1);
        BgfxSink::setTestRefusals({});
        bgfx::frame();
    }
    {
        // More records than the transient buffer holds: a wall of small boxes, then one over the last corner.
        const int boxes = static_cast<int>(ctx.config().transientVbBytes / 80u) + 5000;
        const funkgui::PrimList wall = record([boxes](Canvas& c)
        {
            for (int i = 0; i < boxes; ++i)
                c.rrect(static_cast<float>(i % kW), static_cast<float>(i / kW % kH), 1, 1, 0, Col{ 200, 40, 40, 255 });
            c.rrect(kW - 20, kH - 20, 20, 20, 0, kBox);
        });
        const Result r = t.submit(sink, wall);
        const std::vector<uint8_t> px = t.read();
        const std::size_t last = (static_cast<std::size_t>(kH - 10) * kW + (kW - 10)) * 4u;
        std::printf("NOTE     wall: result %d, %d boxes, %u vertices, %u bytes spilled; first pixel %d %d %d, last box "
                    "%d %d %d\n", static_cast<int>(r), boxes, static_cast<unsigned>(sink.lastVertexCount()),
                    static_cast<unsigned>(sink.lastSpillBytes()), px[2], px[1], px[0], px[last + 2], px[last + 1],
                    px[last]);
        P.eq("spill.larger_than_the_buffer", r == Result::submitted && sink.lastSpillBytes() > 0
                                                 && sink.lastVertexCount() == static_cast<uint32_t>(boxes + 1) * 6u
                                                 && px[last + 1] == kBox.g && px[2] > 150 && px[1] < 60, 1);
    }
    {
        const funkgui::PrimList huge = record([](Canvas& c)
        {
            for (int i = 0; i < kTooMany; ++i)
                c.rrect(static_cast<float>(i % kW), static_cast<float>(i / kW % kH), 1, 1, 0, kBox);
        });
        P.eq("spill.over_the_most_dropped", t.submit(sink, huge) == Result::droppedOverflow, 1);
        bgfx::frame();
    }

    // ---- held.*
    {
        P.eq("held.before", t.submit(sink, scene) == Result::submitted, 1);
        const std::vector<uint8_t> picturePx = t.read();
        const funkgui::PrimList many = record(cells);
        const funkgui::PrimList small = record([](Canvas& c) { c.rrect(0, 0, 40, 40, 0, kBox); });
        BgfxSink beside;
        int held = 0, besideHeld = 0;
        Result r = t.submit(sink, many);
        Result s = second.submit(beside, small);
        const uint32_t drawnWhileHeld = sink.lastDrawCalls();
        while ((r == Result::held || s == Result::held) && held < 20)
        {
            held += r == Result::held ? 1 : 0;
            besideHeld += s == Result::held ? 1 : 0;
            if (held == 1)
                P.eq("held.picture_kept", t.read() == picturePx, 1);   // runs the frames too
            else
                bgfx::frame();
            r = t.submit(sink, many);
            s = second.submit(beside, small);
        }
        std::printf("NOTE     held: %d frames, the small one beside it %d\n", held, besideHeld);
        P.eq("held.at_first", held >= 1 && drawnWhileHeld == 0, 1);
        P.eq("held.at_most_twice", held <= 2, 1);
        P.eq("held.beside_held_with_it", besideHeld == held, 1);
        P.eq("held.then_drawn", r == Result::submitted
                                    && sink.lastDrawCalls() == static_cast<uint32_t>(2 * kCells * kCells), 1);
        P.eq("held.every_cell", cellsDrawn(t.read(), kW, 1.0f, true), kCells * kCells);
        const std::vector<uint8_t> px = second.read();
        P.eq("held.beside_drawn", px[(20u * kW + 20u) * 4u + 1u], kBox.g);
        // Both of bgfx's copies have grown, or the one still to grow holds the frame once more: then never again.
        int late = 0;
        for (int i = 0; i < 6; ++i)
        {
            const Result again = t.submit(sink, many);
            late += again == Result::held ? 1 : 0;
            P.eq("held.steady_" + std::to_string(i), again == Result::submitted || (held + late <= 2 && i < 2), 1);
            bgfx::frame();
        }
        P.eq("held.steady_every_cell", cellsDrawn(t.read(), kW, 1.0f, true), kCells * kCells);
    }
    t.drop();
    second.drop();
    bgfx::frame();

    // ---- window.*: bgfx started again, so that the window is the one that needs it to grow
    host.close();
    P.eq("window.bgfx_stopped", ctx.valid(), 0);
    panel.many = true;
    const bool reopened = host.open(why);
    P.eq("window.opened", reopened, 1);
    if (reopened)
    {
        const uint32_t frames = host.diagnostics().frames;
        int turns = 0;
        for (; turns < 50 && host.diagnostics().frames == frames; ++turns)
            host.pump();
        std::printf("NOTE     window: drawn after %d turns\n", turns);
        P.eq("window.drawn_soon", turns <= 10 && host.diagnostics().frames > frames, 1);
        std::vector<uint8_t> px;
        int w = 0, h = 0;
        const bool captured = host.capture(px, w, h, why);
        P.eq("window.captured", captured, 1);
        P.eq("window.every_cell", cellsDrawn(px, w, static_cast<float>(host.diagnostics().scale), false),
             kCells * kCells);
        P.eq("window.no_overflow", static_cast<int64_t>(host.diagnostics().overflows), 0);
        host.close();
    }
    return P.finish();
}

// FUNKGUI_TEST name=fg.desktop.gradient_batch timeout=600 gpu=1 links=desktop
//
// fg.desktop.gradient_batch (v0.29.0, gpu/BgfxSink.h "Gradient runs"): a run of gradient draws is one instanced draw
// call of the batched gradient program, with the pixels the unbatched program draws one call each. A hidden DesktopHost
// window starts bgfx (Metal, Direct3D 11, or Vulkan on X11: lavapipe on FunkGui's Linux machines); the test's own
// BgfxSinks draw recorded frames offscreen and read them back, once batched and once with GradientBatching::off (the
// reference), on the same device, so no device's pixels are written down here. As fg.desktop.host, on Linux it runs
// only when DISPLAY is set and otherwise skips every row with a note. Where the device cannot run the batched program
// (BgfxSink::gradientBatchReady() false after a gradient frame), every frame draws one call per gradient: the test says
// so in a note, and its rows then check that fallback. Spec rows only.
//   open.*     the window opened and bgfx can read a texture back
//   pixels.*   each scene drawn batched and unbatched: largest channel difference at most kMostDifference (measured: 0)
//              and the gradients drawn at all; scenes at scale factors 1 and 2: every kind and spread, 2 to 8 stops,
//              four radii, opacity, clips (one off screen, one empty), partly off the frame
//   calls.*    60 consecutive gradients: 1 gradient call batched, 60 unbatched; 60 gradient cards (a gradient, a
//              rrect over it): 60 gradient calls either way (a run is never merged across a primitive); 600
//              consecutive: one call per table of kGradientTableRows (3); runs of 3 draw unbatched in automatic, of 4
//              (kGradientMinRun) batched; a run of one draws unbatched in automatic,
//              batched in always
//   none.*     a frame without gradients: the same draw calls, bytes and pixels with batching on and off, no table
//   fallback.* the batched program refused or a table refused: the same pixels, one call each
//   env.*      GRADIENT_BATCH: 0 off, 1 and auto automatic, always always, unset off
//   default.*  a sink as constructed is off: 60 consecutive gradients are 60 calls, no table; the bytes, calls and
//              pixels of off (gradient runs are opt-in: gpu/BgfxSink.h)
//   config.*   BgfxContext::Config::instancing off: no gradient drawn instanced either
//   overflow.* the transient buffer filled until a frame's vertices fit and its records do not: drawn one call each
//              (not dropped); 1 KiB fuller, drawn from buffers of its own (v0.30.0), dropped when those are refused
//   open.batched_program  required where the renderer is Metal, Direct3D 11 or Vulkan with instancing, a sampled
//              RGBA32F 2D texture and the context's quad; elsewhere a note names what is missing

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/core/Env.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
// gpu/BgfxSink.h names no JUCE symbol (FunkGui::desktop compiles BgfxSink.cpp without JUCE). Indented, so that
// cmake/FunkGuiTargets.cmake's _funkgui_needs_juce, which takes every funkgui/gpu/ header for JUCE, keeps this test in
// the JUCE-free desktop preset.
  #include <funkgui/gpu/BgfxSink.h>
  #include <funkgui/gpu/BgfxContext.h>
#include <funkgui/a11y/A11yItem.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <bgfx/bgfx.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::BgfxSink;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::Gradient;
using funkgui::Rect;

namespace
{
    constexpr int kW = 320, kH = 240;                // logical px of every scene
    // A channel's difference that is a last bit of a float in one program and not the other: the bound every channel
    // of a scene without hard stops and seams keeps. Measured on lavapipe (2026-12-16): 1, in 24 of the 7.68 million
    // channels of every scene, all in consecutive_600's top row, whose quads cross the frame's top edge (moved 20 px
    // down, none differ).
    constexpr int kMostDifference = 1;
    // Where a hard stop or a repeat's seam passes through a sample, that last bit may put the sample on the other side,
    // and the channel changes outright (fg.desktop.gradient's kEdgeShare, against SoftRaster): at most this share of a
    // scene's channels may be beyond kMostDifference. Measured on lavapipe: none.
    constexpr double kSeamShare = 0.0005;

    class BlankPanel final : public funkgui::Panel
    {
    public:
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return 64; }
        int  height() const override { return 48; }
        void tick(float) override {}
        void draw(Canvas& c, const funkgui::Theme&) override { c.rrect(4, 4, 20, 20, 4, Col{ 200, 80, 40, 255 }); }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    const Col kPalette[] = { { 230, 30, 40, 255 },  { 30, 60, 230, 255 },  { 250, 220, 20, 255 },
                             { 30, 200, 120, 0 },   { 255, 255, 255, 128 }, { 10, 10, 10, 255 },
                             { 140, 40, 200, 200 }, { 0, 180, 220, 255 } };

    // Gradient number i of a scene: kind, spread, stop count (2..8, a hard stop now and then) and geometry vary with i.
    Gradient gradientNo(int i)
    {
        Gradient g;
        g.kind = static_cast<Gradient::Kind>(1 + i % 4);
        g.spread = static_cast<Gradient::Spread>((i / 4) % 3);
        g.count = static_cast<uint8_t>(2 + i % 7);
        g.angle = static_cast<float>((i * 37) % 360);
        g.cx = 0.3f + 0.1f * static_cast<float>(i % 5);
        g.cy = 0.6f - 0.07f * static_cast<float>(i % 4);
        g.rx = 0.2f + 0.05f * static_cast<float>(i % 6);
        g.ry = 0.25f + 0.04f * static_cast<float>(i % 3);
        const float span = g.spread == Gradient::Spread::pad ? 1.0f : 0.45f;
        for (int k = 0; k < g.count; ++k)
        {
            float at = span * static_cast<float>(k) / static_cast<float>(g.count - 1);
            if (k == 2 && i % 3 == 0)
                at = span * static_cast<float>(1) / static_cast<float>(g.count - 1);   // a hard stop
            g.stops[k] = Gradient::Stop{ at, kPalette[(i + k * 3) % 8] };
        }
        return g;
    }

    using Scene = std::function<void(Canvas&)>;

    // 48 gradients in one run: every kind, spread and stop count, radii, opacity, clips (one wholly off screen, one
    // empty), some partly off the frame.
    void everyKind(Canvas& c)
    {
        c.rrect(0, 0, kW, kH, 0, Col{ 44, 48, 56, 255 });
        for (int i = 0; i < 48; ++i)
        {
            const float x = -6.0f + static_cast<float>(i % 8) * 41.5f, y = -4.0f + static_cast<float>(i / 8) * 41.0f;
            const Rect r{ x, y, 37.0f + static_cast<float>(i % 3), 34.0f + static_cast<float>(i % 4) };
            const float opacity = i % 5 == 4 ? 0.6f : 1.0f;
            if (i % 7 == 3)
            {
                Canvas::ClipScope clip(c, Rect{ x + 5.0f, y + 3.5f, 22.5f, 20.0f });
                c.gradient(r, gradientNo(i), 6.0f, opacity);
            }
            else if (i == 20)
            {
                Canvas::ClipScope clip(c, Rect{ 1000.0f, 1000.0f, 10.0f, 10.0f });   // nothing on screen
                c.gradient(r, gradientNo(i), 3.0f);
            }
            else if (i == 27)
            {
                Canvas::ClipScope clip(c, Rect{ x, y, 0.0f, 10.0f });                // an empty clip
                c.gradient(r, gradientNo(i), 3.0f);
            }
            else if (i % 2 == 0)
                c.gradient(r, gradientNo(i), static_cast<float>(i % 4) * 4.0f, static_cast<float>(i % 3) * 7.0f,
                           static_cast<float>(i % 5) * 3.0f, 18.0f, opacity);
            else
                c.gradient(r, gradientNo(i), static_cast<float>(i % 6) * 2.5f, opacity);
        }
    }

    // n gradients one after another.
    Scene consecutive(int n)
    {
        return [n](Canvas& c)
        {
            const int perRow = n <= 60 ? 10 : 30;
            const float w = static_cast<float>(kW) / static_cast<float>(perRow);
            for (int i = 0; i < n; ++i)
            {
                const float x = static_cast<float>(i % perRow) * w, y = static_cast<float>(i / perRow) * (w * 0.8f);
                c.gradient(Rect{ x + 1.0f, y + 1.0f, w - 2.0f, w * 0.8f - 2.0f }, gradientNo(i), 3.0f);
            }
        };
    }

    // n cards: a gradient, then a rrect over it.
    Scene cards(int n)
    {
        return [n](Canvas& c)
        {
            for (int i = 0; i < n; ++i)
            {
                const float x = static_cast<float>(i % 10) * 32.0f, y = static_cast<float>(i / 10) * 38.0f;
                c.gradient(Rect{ x + 1.0f, y + 1.0f, 30.0f, 36.0f }, gradientNo(i), 5.0f);
                c.rrect(x + 6.0f, y + 24.0f, 20.0f, 8.0f, 3.0f, Col{ 20, 20, 20, 220 });
            }
        };
    }

    // 40 gradients with no hard stop and no seam (pad, stops spread out): every channel within kMostDifference.
    void smooth(Canvas& c)
    {
        for (int i = 0; i < 40; ++i)
        {
            Gradient g = gradientNo(i);
            g.spread = Gradient::Spread::pad;
            for (int k = 0; k < g.count; ++k)
                g.stops[k].at = static_cast<float>(k) / static_cast<float>(g.count - 1);
            if (g.kind == Gradient::Kind::conic)
                g.stops[g.count - 1].col = g.stops[0].col;   // no seam at the start angle either
            const float x = static_cast<float>(i % 8) * 40.0f, y = static_cast<float>(i / 8) * 48.0f;
            c.gradient(Rect{ x + 2.0f, y + 2.0f, 36.0f, 44.0f }, g, static_cast<float>(i % 5) * 3.0f,
                       i % 3 == 0 ? 0.7f : 1.0f);
        }
    }

    void noGradients(Canvas& c)
    {
        for (int i = 0; i < 30; ++i)
            c.rrect(static_cast<float>(i % 6) * 50.0f + 4.0f, static_cast<float>(i / 6) * 45.0f + 4.0f, 40.0f, 36.0f,
                    6.0f, kPalette[i % 8], 1.5f, kPalette[(i + 3) % 8]);
    }

    funkgui::PrimList record(const Scene& scene, float scale)
    {
        Canvas canvas(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = kW;
        info.logicalH = kH;
        info.dpi = scale;
        info.clear = funkgui::Theme::byIndex(0).ground;
        canvas.begin(info);
        scene(canvas);
        return canvas.end();
    }

    struct Shot
    {
        bool ok = false;
        BgfxSink::Result result = BgfxSink::Result::empty;
        int w = 0;                                   // physical px a row
        std::vector<uint8_t> bgra;
        uint32_t draws = 0;
        uint32_t bytes = 0;
        BgfxSink::GradientCalls calls{};
        BgfxSink::Skipped skipped{};
    };

    // The list drawn by `sink` into an offscreen target of scale x the logical size, and read back (HostWindow's
    // capture() recipe: gpu/GpuPicture.h's).
    Shot shoot(BgfxSink& sink, const funkgui::PrimList& list, float scale,
               const std::function<void()>& beforeSubmit = {})
    {
        Shot shot;
        shot.w = static_cast<int>(static_cast<float>(kW) * scale);
        const bgfx::Caps* caps = bgfx::getCaps();
        const int pw = static_cast<int>(static_cast<float>(kW) * scale);
        const int ph = static_cast<int>(static_cast<float>(kH) * scale);
        const auto drawView = static_cast<bgfx::ViewId>(caps->limits.maxViews - 2u);
        const auto blitView = static_cast<bgfx::ViewId>(caps->limits.maxViews - 1u);
        const auto tw = static_cast<uint16_t>(pw), th = static_cast<uint16_t>(ph);
        bgfx::TextureHandle colour = bgfx::createTexture2D(tw, th, false, 1, bgfx::TextureFormat::BGRA8,
                                                           BGFX_TEXTURE_RT);
        bgfx::TextureHandle readback = bgfx::createTexture2D(tw, th, false, 1, bgfx::TextureFormat::BGRA8,
                                                             BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
        bgfx::FrameBufferHandle fb = bgfx::isValid(colour) ? bgfx::createFrameBuffer(1, &colour, false)
                                                           : bgfx::FrameBufferHandle(BGFX_INVALID_HANDLE);
        if (bgfx::isValid(fb) && bgfx::isValid(readback))
        {
            if (beforeSubmit)
                beforeSubmit();
            const BgfxSink::Result r = sink.submit(list, drawView, fb, pw, ph);
            shot.result = r;
            shot.draws = sink.lastDrawCalls();
            shot.bytes = sink.lastUploadBytes();
            shot.calls = sink.lastGradientCalls();
            shot.skipped = sink.lastSkipped();
            bgfx::setViewFrameBuffer(blitView, fb);
            bgfx::touch(blitView);
            bgfx::blit(blitView, readback, 0, 0, colour);
            shot.bgra.assign(static_cast<std::size_t>(pw) * static_cast<std::size_t>(ph) * 4u, 0);
            const uint32_t ready = bgfx::readTexture(readback, shot.bgra.data());
            uint32_t at = 0;
            for (int i = 0; i < 8 && at < ready; ++i)
                at = bgfx::frame();
            bgfx::setViewFrameBuffer(drawView, BGFX_INVALID_HANDLE);
            bgfx::setViewFrameBuffer(blitView, BGFX_INVALID_HANDLE);
            bgfx::setViewClear(drawView, BGFX_CLEAR_NONE);
            shot.ok = at >= ready && r == BgfxSink::Result::submitted;
        }
        if (bgfx::isValid(fb))
            bgfx::destroy(fb);
        if (bgfx::isValid(readback))
            bgfx::destroy(readback);
        if (bgfx::isValid(colour))
            bgfx::destroy(colour);
        bgfx::frame();
        return shot;
    }

    struct Compare
    {
        int most = 255;                              // the largest channel difference
        std::size_t differing = 0;                   // channels that differ at all
        int fx = -1, fy = -1;                        // the first pixel that differs (row by row from the top)
        std::size_t overOne = 0, channels = 0;       // channels beyond kMostDifference, of all compared

        // Within kMostDifference but for at most kSeamShare of the channels (a sample on a hard stop or seam).
        bool close() const noexcept
        {
            return channels > 0 && static_cast<double>(overOne) <= kSeamShare * static_cast<double>(channels);
        }
        bool drawn = false;                          // some pixel is not the clear colour
    };

    Compare compare(const Shot& a, const Shot& b)
    {
        Compare c;
        if (!a.ok || !b.ok || a.bgra.size() != b.bgra.size())
            return c;
        c.most = 0;
        const auto width = static_cast<std::size_t>(a.w);
        const Col ground = funkgui::Theme::byIndex(0).ground;
        for (std::size_t i = 0; i < a.bgra.size(); i += 4u)
        {
            for (std::size_t k = 0; k < 4u; ++k)
            {
                const int d = std::abs(static_cast<int>(a.bgra[i + k]) - static_cast<int>(b.bgra[i + k]));
                c.most = std::max(c.most, d);
                c.differing += d != 0 ? 1u : 0u;
                if (d != 0 && c.fx < 0)
                {
                    c.fx = static_cast<int>((i / 4u) % width);
                    c.fy = static_cast<int>((i / 4u) / width);
                }
                c.overOne += d > kMostDifference ? 1u : 0u;
                ++c.channels;
            }
            c.drawn = c.drawn || a.bgra[i] != ground.b || a.bgra[i + 1] != ground.g || a.bgra[i + 2] != ground.r;
        }
        return c;
    }

    void claim(T::Probe& P, const std::string& key, bool ok, const char* what)
    {
        if (!ok)
            std::printf("FAILED   %s: %s\n", key.c_str(), what);
        P.eq(key, ok, 1);
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.gradient_batch", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
#endif

    BlankPanel panel;
    funkgui::desktop::Options options;
    options.title = "fg.desktop.gradient_batch";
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
    for (int i = 0; i < 2 && host.pump(); ++i)
        host.nudgeFullRate();
    const bgfx::Caps* caps = bgfx::getCaps();
    const bool canRead = caps != nullptr && (caps->supported & BGFX_CAPS_TEXTURE_READ_BACK) != 0
                         && (caps->supported & BGFX_CAPS_TEXTURE_BLIT) != 0 && caps->limits.maxViews >= 4u
                         && caps->limits.maxTextureSize >= 2u * static_cast<uint32_t>(std::max(kW, kH));
    P.eq("open.read_back", canRead, 1);
    if (!canRead)
    {
        host.close();
        return P.finish();
    }
    std::printf("NOTE     renderer %s\n", host.diagnostics().renderer.c_str());

    BgfxSink batched, reference;
    batched.setGradientBatching(BgfxSink::GradientBatching::automatic);
    reference.setGradientBatching(BgfxSink::GradientBatching::off);

    // Whether this device runs the batched program at all (made at the first gradient draw that could use it).
    {
        const funkgui::PrimList probe = record(consecutive(2), 1.0f);
        static_cast<void>(shoot(batched, probe, 1.0f));
    }
    const bool ready = BgfxSink::gradientBatchReady();
    // Whether this device must batch: FunkGui's renderer (Metal, Direct3D 11, Vulkan) with instancing, a sampled
    // RGBA32F 2D texture as wide as a table row and the context's quad. There the batched program is required, so a
    // CI device that refuses it at run time fails here; only a device that lacks one of these passes on the fallback.
    const bgfx::RendererType::Enum renderer = bgfx::getRendererType();
    const char* missing = nullptr;
    if (renderer != bgfx::RendererType::Metal && renderer != bgfx::RendererType::Direct3D11
        && renderer != bgfx::RendererType::Vulkan)
        missing = "a renderer FunkGui batches on (Metal, Direct3D 11, Vulkan)";
    else if ((caps->supported & BGFX_CAPS_INSTANCING) == 0)
        missing = "instancing (BGFX_CAPS_INSTANCING)";
    else if ((caps->formats[bgfx::TextureFormat::RGBA32F] & BGFX_CAPS_FORMAT_TEXTURE_2D) == 0)
        missing = "a sampled RGBA32F 2D texture (BGFX_CAPS_FORMAT_TEXTURE_2D)";
    else if (caps->limits.maxTextureSize < 21u)
        missing = "a texture 21 texels wide";
    else if (!funkgui::BgfxContext::get().instancing())
        missing = "the context's instanced quad (BgfxContext::instancing())";
    const bool batches = missing == nullptr;
    if (batches)
    {
        std::printf("NOTE     the device has what batching needs: the batched gradient program is required\n");
        P.eq("open.batched_program", ready, 1);
    }
    else
    {
        std::printf("NOTE     the device lacks %s: every row below checks the fallback (one call per gradient)\n",
                    missing);
        P.note("batch_missing", std::string("\"") + missing + "\"");
    }
    P.note("batched_program", batches ? "true" : "false");

    // ---- pixels.*
    int mostOverall = 0;
    std::size_t differingOverall = 0, channelsOverall = 0;
    const struct { const char* name; Scene scene; } scenes[] = {
        { "every_kind", everyKind }, { "smooth", smooth }, { "consecutive_60", consecutive(60) },
        { "cards_60", cards(60) }, { "consecutive_600", consecutive(600) },
    };
    for (const auto& s : scenes)
        for (const float scale : { 1.0f, 2.0f })
        {
            const funkgui::PrimList list = record(s.scene, scale);
            const Shot a = shoot(batched, list, scale);
            const Shot b = shoot(reference, list, scale);
            const Compare c = compare(a, b);
            const std::string key = std::string("pixels.") + s.name + (scale > 1.5f ? ".x2" : ".x1");
            std::printf("NOTE     %s: %zu gradients; batched %u gradient calls (%u batched, %u tables), unbatched %u; "
                        "largest channel difference %d, %zu of %zu channels differ (the first at %d, %d), %zu by more "
                        "than %d\n",
                        key.c_str(), list.gradients.size(), static_cast<unsigned>(a.calls.drawCalls),
                        static_cast<unsigned>(a.calls.batchedCalls), static_cast<unsigned>(a.calls.tables),
                        static_cast<unsigned>(b.calls.drawCalls), c.most, c.differing, c.channels, c.fx, c.fy,
                        c.overOne, kMostDifference);
            mostOverall = std::max(mostOverall, c.most);
            differingOverall += c.differing;
            channelsOverall += c.channels;
            P.eq(key + ".shot", a.ok && b.ok, 1);
            if (std::string(s.name) == "smooth")
                P.le(key + ".most_difference", c.most, kMostDifference);
            else
                P.eq(key + ".within_difference", c.close(), 1);
            P.eq(key + ".drawn", c.drawn, 1);
            P.eq(key + ".none_skipped", a.skipped.gradientsNotDrawn + b.skipped.gradientsNotDrawn, 0);
        }
    std::printf("NOTE     over every scene: largest channel difference %d; %zu of %zu channels differ\n",
                mostOverall, differingOverall, channelsOverall);

    // ---- calls.*
    {
        const funkgui::PrimList list = record(consecutive(60), 1.0f);
        const Shot a = shoot(batched, list, 1.0f), b = shoot(reference, list, 1.0f);
        P.eq("calls.consecutive_60.batched", a.calls.drawCalls, batches ? 1 : 60);
        P.eq("calls.consecutive_60.batched_draws", a.calls.batchedDraws, batches ? 60 : 0);
        P.eq("calls.consecutive_60.tables", a.calls.tables, batches ? 1 : 0);
        P.eq("calls.consecutive_60.unbatched", b.calls.drawCalls, 60);
        P.eq("calls.consecutive_60.unbatched_tables", b.calls.tables, 0);
        P.eq("calls.consecutive_60.total", a.draws, batches ? 1 : 60);
        std::printf("NOTE     60 consecutive gradients: %u draw calls batched, %u unbatched\n",
                    static_cast<unsigned>(a.draws), static_cast<unsigned>(b.draws));
    }
    {
        const funkgui::PrimList list = record(cards(60), 1.0f);
        const Shot a = shoot(batched, list, 1.0f), b = shoot(reference, list, 1.0f);
        P.eq("calls.cards_60.batched", a.calls.drawCalls, 60);
        P.eq("calls.cards_60.batched_calls", a.calls.batchedCalls, 0);
        P.eq("calls.cards_60.unbatched", b.calls.drawCalls, 60);
        P.eq("calls.cards_60.same_total", a.draws == b.draws, 1);
        P.eq("calls.cards_60.no_table", a.calls.tables, 0);
        std::printf("NOTE     60 gradient cards: %u draw calls batched, %u unbatched\n", static_cast<unsigned>(a.draws),
                    static_cast<unsigned>(b.draws));
    }
    {
        const funkgui::PrimList list = record(consecutive(600), 1.0f);
        const Shot a = shoot(batched, list, 1.0f), b = shoot(reference, list, 1.0f);
        const int64_t tables = (600 + BgfxSink::kGradientTableRows - 1) / BgfxSink::kGradientTableRows;
        P.eq("calls.consecutive_600.batched", a.calls.drawCalls, batches ? tables : 600);
        P.eq("calls.consecutive_600.tables", a.calls.tables, batches ? tables : 0);
        P.eq("calls.consecutive_600.batched_draws", a.calls.batchedDraws, batches ? 600 : 0);
        P.eq("calls.consecutive_600.unbatched", b.calls.drawCalls, 600);
        std::printf("NOTE     600 consecutive gradients: %u draw calls batched (%u tables), %u unbatched\n",
                    static_cast<unsigned>(a.draws), static_cast<unsigned>(a.calls.tables),
                    static_cast<unsigned>(b.draws));
    }
    {
        // Runs shorter than kGradientMinRun draw one call each in automatic; one that long is one call.
        for (const int n : { BgfxSink::kGradientMinRun - 1, BgfxSink::kGradientMinRun })
        {
            const funkgui::PrimList list = record(consecutive(n), 1.0f);
            const Shot a = shoot(batched, list, 1.0f), b = shoot(reference, list, 1.0f);
            const bool batchedRun = n >= BgfxSink::kGradientMinRun && batches;
            P.eq("calls.min_run." + std::to_string(n),
                 a.calls.drawCalls == (batchedRun ? 1u : static_cast<uint32_t>(n))
                     && a.calls.batchedCalls == (batchedRun ? 1u : 0u) && compare(a, b).close(),
                 1);
        }
        // A run of one: no table in automatic; the batched program in always, with the same pixels.
        const auto one = [](Canvas& c) {
            c.rrect(10, 10, 100, 60, 4, Col{ 80, 80, 80, 255 });
            c.gradient(Rect{ 20, 20, 200, 120 }, gradientNo(5), 12.0f, 0.9f);
            c.rrect(30, 30, 20, 20, 4, Col{ 200, 80, 80, 255 });
        };
        const funkgui::PrimList list = record(one, 2.0f);
        BgfxSink always;
        always.setGradientBatching(BgfxSink::GradientBatching::always);
        const Shot a = shoot(batched, list, 2.0f), b = shoot(reference, list, 2.0f), c = shoot(always, list, 2.0f);
        P.eq("calls.single.automatic_unbatched",
             a.calls.batchedCalls == 0 && a.calls.tables == 0 && a.calls.drawCalls == 1, 1);
        P.eq("calls.single.always_batched", c.calls.batchedCalls, batches ? 1 : 0);
        P.eq("calls.single.always_pixels", compare(c, b).close(), 1);
        P.eq("calls.single.automatic_pixels", compare(a, b).most, 0);
    }

    // ---- none.*
    {
        const funkgui::PrimList list = record(noGradients, 2.0f);
        const Shot a = shoot(batched, list, 2.0f), b = shoot(reference, list, 2.0f);
        claim(P, "none.identical", compare(a, b).most == 0 && compare(a, b).drawn, "the same pixels");
        claim(P, "none.same_calls", a.draws == b.draws && a.bytes == b.bytes,
              "the same draw calls and bytes with batching on and off");
        claim(P, "none.nothing_for_gradients",
              a.calls.drawCalls == 0 && a.calls.tables == 0 && a.calls.batchedCalls == 0 && a.calls.refusedTables == 0,
              "no gradient call and no table");
    }

    // ---- fallback.*
    {
        const funkgui::PrimList list = record(everyKind, 1.0f);
        const Shot b = shoot(reference, list, 1.0f);
        BgfxSink::setTestRefusals({ false, false, true, false });
        const Shot noProgram = shoot(batched, list, 1.0f);
        const bool reportedMissing = !BgfxSink::gradientBatchReady();
        BgfxSink::setTestRefusals({ false, false, false, true });
        const Shot noTable = shoot(batched, list, 1.0f);
        BgfxSink::setTestRefusals({});
        claim(P, "fallback.program_pixels", compare(noProgram, b).most == 0,
              "the program refused: the reference's pixels");
        claim(P, "fallback.program_calls",
              noProgram.calls.batchedCalls == 0 && noProgram.calls.drawCalls == b.calls.drawCalls && reportedMissing,
              "one call per gradient, and the batched program reported missing");
        claim(P, "fallback.table_pixels", compare(noTable, b).most == 0, "a table refused: the reference's pixels");
        claim(P, "fallback.table_calls",
              noTable.calls.batchedCalls == 0 && noTable.calls.drawCalls == b.calls.drawCalls
                  && noTable.calls.refusedTables == (batches ? 1u : 0u),
              "one call per gradient, the refused table counted");
        const Shot back = shoot(batched, list, 1.0f);
        claim(P, "fallback.back", back.calls.batchedCalls == (batches ? 1u : 0u) && compare(back, b).close(),
              "with the refusals lifted the run is batched again");

        // GRADIENT_BATCH, read when a sink is constructed: 0 off, 1 and auto automatic, always always, unset off.
        const auto modeFor = [](const char* value) {
            if (value != nullptr)
                T::setEnv("FUNKGUI_GRADIENT_BATCH", value);
            else
                T::unsetEnv("FUNKGUI_GRADIENT_BATCH");
            funkgui::envReload();
            return BgfxSink().gradientBatching();
        };
        using M = BgfxSink::GradientBatching;
        claim(P, "env.zero_off", modeFor("0") == M::off, "GRADIENT_BATCH=0 selects off");
        claim(P, "env.one_automatic", modeFor("1") == M::automatic, "GRADIENT_BATCH=1 selects automatic");
        claim(P, "env.auto_automatic", modeFor("auto") == M::automatic, "GRADIENT_BATCH=auto selects automatic");
        claim(P, "env.always_always", modeFor("always") == M::always, "GRADIENT_BATCH=always selects always");
        claim(P, "env.unset_off", modeFor(nullptr) == M::off, "with GRADIENT_BATCH unset a sink starts off");

        // ---- default.*: a sink as constructed (GRADIENT_BATCH unset) draws as before gradient runs existed.
        BgfxSink fresh;
        const funkgui::PrimList sixty = record(consecutive(60), 1.0f);
        const Shot d = shoot(fresh, sixty, 1.0f), r = shoot(reference, sixty, 1.0f);
        claim(P, "default.off", fresh.gradientBatching() == M::off, "the default mode is off");
        claim(P, "default.sixty_calls",
              d.calls.drawCalls == 60 && d.calls.batchedCalls == 0 && d.calls.tables == 0 && d.calls.refusedTables == 0
                  && d.draws == 60,
              "60 consecutive gradients: 60 draw calls, no batched call, no table");
        claim(P, "default.same_as_off", d.bytes == r.bytes && d.draws == r.draws && compare(d, r).most == 0,
              "the default draws the bytes (no instance record), calls and pixels of off");
        const Shot de = shoot(fresh, list, 1.0f);
        claim(P, "default.every_kind", de.calls.batchedCalls == 0 && de.calls.tables == 0 && de.bytes == b.bytes
                                           && compare(de, b).most == 0,
              "the scene of every kind: one call each, the bytes and pixels of off");
    }

    // ---- timing (printed, not judged): 200 runs of n gradients, then a box, batched against one call each; the time
    // of a submitted, drawn and read-back frame, best of five. Boxes of 18 x 24 px, and of 3 x 4 px (the calls' cost
    // alone).
    for (const int n : { 2, 4, 8 })
        for (const float side : { 18.0f, 3.0f })
        {
            const auto runs = [n, side](Canvas& c) {
                for (int r = 0; r < 200; ++r)
                {
                    const float x = static_cast<float>(r % 20) * 16.0f, y = static_cast<float>(r / 20) * 24.0f;
                    for (int g = 0; g < n; ++g)
                        c.gradient(Rect{ x + 1.0f + static_cast<float>(g), y + 1.0f, side, side * 1.33f },
                                   gradientNo(r + g), 3.0f);
                    c.rrect(x + 2.0f, y + 16.0f, 10.0f, 5.0f, 2.0f, Col{ 20, 20, 20, 220 });
                }
            };
            const funkgui::PrimList list = record(runs, 1.0f);
            double best[2] = { 1e9, 1e9 };
            BgfxSink always;
            always.setGradientBatching(BgfxSink::GradientBatching::always);
            BgfxSink* sinks[2] = { &reference, &always };
            for (int k = 0; k < 5; ++k)
                for (int m = 0; m < 2; ++m)
                {
                    const auto t0 = std::chrono::steady_clock::now();
                    static_cast<void>(shoot(*sinks[m], list, 1.0f));
                    best[m] = std::min(best[m], std::chrono::duration<double, std::milli>(
                                                    std::chrono::steady_clock::now() - t0).count());
                }
            std::printf("NOTE     timing: 200 runs of %d gradients of %.0f px: one call each %.2f ms, batched "
                        "%.2f ms\n", n, side, best[0], best[1]);
        }

    // ---- config.*: BgfxContext::Config::instancing off draws no gradient instanced either (gpuInfo() says off)
    {
        const funkgui::PrimList list = record(consecutive(60), 1.0f);
        const Shot b = shoot(reference, list, 1.0f);
        funkgui::BgfxContext& ctx = funkgui::BgfxContext::get();
        const funkgui::BgfxContext::Config was = ctx.config();
        funkgui::BgfxContext::Config off = was;
        off.instancing = false;
        const bool applied = ctx.configure(off);
        const Shot a = shoot(batched, list, 1.0f);
        ctx.configure(was);
        const Shot back = shoot(batched, list, 1.0f);
        claim(P, "config.instancing_off",
              applied && a.calls.batchedCalls == 0 && a.calls.drawCalls == 60 && a.calls.tables == 0
                  && compare(a, b).most == 0,
              "with Config::instancing off, every gradient draws one call, the reference's pixels");
        claim(P, "config.instancing_on_again", back.calls.batchedCalls == (batches ? 1u : 0u),
              "with it on again the run is batched again");
    }

    // ---- overflow.*: the shared transient buffer filled by the test (as other editors' frames fill it) until the
    // frame's vertices fit but its runs' records do not: the gradients draw one call each, the frame is not dropped.
    {
        const funkgui::PrimList list = record(consecutive(60), 1.0f);
        const Shot b = shoot(reference, list, 1.0f);
        const uint32_t vertexBytes = b.bytes;        // 60 gradients' six 64-byte vertices, no instance
        const auto fill = [](uint32_t leaveBytes) {
            return [leaveBytes] {
                const uint32_t units = bgfx::getAvailInstanceDataBuffer(1u << 26, 16);
                const uint32_t leave = (leaveBytes + 15u) / 16u;
                if (units > leave)
                {
                    bgfx::InstanceDataBuffer idb{};
                    bgfx::allocInstanceDataBuffer(&idb, units - leave, 16);
                }
            };
        };
        const Shot tight = shoot(batched, list, 1.0f, fill(vertexBytes + 1024u));
        const auto tooFull = fill(vertexBytes > 1024u ? vertexBytes - 1024u : 0u);
        BgfxSink::TestRefusals refusals;
        refusals.spill = true;                       // v0.30.0: else drawn from a buffer of its own (below)
        BgfxSink::setTestRefusals(refusals);
        const Shot full = shoot(batched, list, 1.0f, tooFull);
        BgfxSink::setTestRefusals({});
        const Shot spilled = shoot(batched, list, 1.0f, tooFull);
        std::printf("NOTE     overflow: %u bytes of vertices; with room for them and 1 KiB more: %s, %u gradient calls "
                    "(%u batched); with 1 KiB less: %s\n",
                    static_cast<unsigned>(vertexBytes),
                    tight.result == BgfxSink::Result::submitted ? "submitted" : "dropped",
                    static_cast<unsigned>(tight.calls.drawCalls), static_cast<unsigned>(tight.calls.batchedCalls),
                    full.result == BgfxSink::Result::droppedOverflow ? "dropped" : "not dropped");
        claim(P, "overflow.records_dropped_not_frame",
              tight.result == BgfxSink::Result::submitted && tight.calls.batchedCalls == 0
                  && tight.calls.drawCalls == 60 && tight.calls.tables == 0 && compare(tight, b).most == 0,
              "a frame whose runs' records do not fit draws its gradients one call each, the reference's pixels");
        claim(P, "overflow.too_full_dropped", full.result == BgfxSink::Result::droppedOverflow,
              "a frame whose vertices do not fit is dropped when bgfx refuses its own buffers (the fill is where the "
              "row says)");
        claim(P, "overflow.too_full_spilled",
              spilled.result == BgfxSink::Result::submitted && spilled.calls.batchedCalls == 0
                  && spilled.calls.drawCalls == 60 && compare(spilled, b).most == 0,
              "and drawn from them otherwise, one call each, the reference's pixels");
    }

    host.close();
    return P.finish();
}

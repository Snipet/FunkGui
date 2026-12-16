// FUNKGUI_TEST name=fg.media.picture timeout=300 gpu=0
//
// fg.media.picture (v0.29.0; media/Picture.h, media/Svg.h SvgPicture): the registry handles. Plain C++ with no GPU
// (test/unit/media_fixtures.h). Every configuration, natively and under node. Spec rows only.
//
// - ids.*: allocateId() in the reserved range, distinct.
// - picture.*: fromMemory / fromFile / fromBitmap register the picture (images::has, its size), a failure is empty with
//   a reason, a picture larger than images::kMaxSide is fitted, moves transfer the id, destruction and reset() remove it.
// - anim.*: AnimatedPicture: every frame registered under its own id, the delays and duration, advance() timing (frame
//   changes exactly at the delays, the loop wrap, whole plays skipped in one step), loop counts (forever, three plays,
//   once: finished on the last frame), pause, restart, non-finite and negative dt ignored, frames removed at the end.
// - svgpic.*: SvgPicture::idFor's quantisation ladder, the raster size for a box, the cache (no rasterisation while the
//   ladder step holds, a stable id, a new raster on a new step or tint), fit(), removal.
// - frame.*: a Panel drawing Canvas::image(picture.id()) and the SVG through HeadlessHost and SoftRaster shows the
//   decoded texels (inside the image's antialiased edge). Writes media-frame.png and media-gif-frame3.png into the test's sandbox.

#include "media_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/media/Media.h>
#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace M = funkgui::media;
namespace F = media_fixtures;
namespace images = funkgui::images;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::Rect;

namespace
{
    struct Rgba
    {
        int r, g, b, a;
    };

    Rgba px(const funkgui::Image& img, int x, int y)
    {
        const uint8_t* p = img.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.w)
                                              + static_cast<std::size_t>(x)) * 4u;
        return { p[0], p[1], p[2], p[3] };
    }

    bool near(Rgba g, Rgba w, int tol)
    {
        const bool ok = std::abs(g.r - w.r) <= tol && std::abs(g.g - w.g) <= tol && std::abs(g.b - w.b) <= tol;
        if (!ok)
            std::printf("INFO     got %d %d %d, want %d %d %d\n", g.r, g.g, g.b, w.r, w.g, w.b);
        return ok;
    }

    Rgba rgbPattern(int x, int y) { return { x * 36 % 256, y * 50 % 256, (x + y) * 20 % 256, 255 }; }

    constexpr Col kGround{ 20, 30, 40, 255 };

    // A Panel that draws a decoded PNG at its own size (logical (0, 0), dpi 1: one texel per pixel) and an SVG
    // contained in a box. idFor() runs in tick(), never in draw().
    class Gallery final : public funkgui::Panel
    {
    public:
        M::Picture    png;
        M::SvgPicture svg;
        uint32_t      svgId = 0;
        Rect          svgBox{ 10.0f, 0.0f, 40.0f, 30.0f };

        void attach(funkgui::HostServices&) override {}
        int  width() const override { return 60; }
        int  height() const override { return 30; }
        void tick(float) override { svgId = svg.idFor(svgBox.w, svgBox.h, 1.0f); }
        void draw(Canvas& c, const funkgui::Theme&) override
        {
            c.rrect(0.0f, 0.0f, 60.0f, 30.0f, 0.0f, kGround);
            c.image(png.id(), { 0.0f, 0.0f, static_cast<float>(png.width()), static_cast<float>(png.height()) });
            c.image(svgId, svg.fit(svgBox));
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
    const funkgui::HeadlessGuiScope gui;
    T::Probe P("fg.media.picture", "", argc, argv);
    std::string why;

    // ---- ids ----------------------------------------------------------------------------------------------------------
    {
        std::set<uint32_t> seen;
        bool inRange = true;
        for (int i = 0; i < 1000; ++i)
        {
            const uint32_t id = M::allocateId();
            inRange = inRange && id >= M::kFirstId && id <= M::kLastId;
            seen.insert(id);
        }
        P.eq("ids.in_reserved_range", inRange, 1);
        P.eq("ids.distinct", static_cast<int64_t>(seen.size()), 1000);
    }

    // ---- picture ------------------------------------------------------------------------------------------------------
    {
        M::Picture a = M::Picture::fromMemory(F::png_rgb, &why);
        const uint32_t id = a.id();
        P.eq("picture.registered", static_cast<bool>(a) && id >= M::kFirstId && images::has(id), 1);
        P.eq("picture.size", a.width() * 100 + a.height(), 705);
        P.eq("picture.registry_size", images::width(id) * 100 + images::height(id), 705);
        const auto stored = images::picture(id);
        P.eq("picture.texels", stored && stored->level(0)[4] == 36 && stored->level(0)[5] == 0, 1);
        M::Picture b = std::move(a);
        P.eq("picture.move_transfers", a.id() == 0 && !a && b.id() == id && images::has(id), 1);
        M::Picture c = M::Picture::fromMemory(F::bmp_rgb);
        const uint32_t cid = c.id();
        c = std::move(b);
        P.eq("picture.move_assign_removes_old", c.id() == id && !images::has(cid) && images::has(id), 1);
        c.reset();
        P.eq("picture.reset_removes", !c && !images::has(id), 1);
        {
            const M::Picture scoped = M::Picture::fromMemory(F::svg_shapes);
            P.eq("picture.svg_intrinsic", images::has(scoped.id()) && scoped.width() == 40 && scoped.height() == 20, 1);
            c = M::Picture::fromMemory(F::jpeg_progressive);
            P.eq("picture.jpeg", c.width() == 16 && images::has(c.id()), 1);
            M::Picture bad = M::Picture::fromMemory(F::png_rgb.first(40), &why);
            P.eq("picture.failure_empty", !bad && bad.id() == 0 && !why.empty(), 1);
            std::printf("INFO     truncated PNG: %s\n", why.c_str());
            why.clear();
            P.eq("picture.empty_bitmap_refused", !M::Picture::fromBitmap(M::Bitmap{}, &why) && !why.empty(), 1);
            c.reset();
        }
        // A bitmap wider than the registry takes is fitted.
        M::Bitmap wide;
        wide.w = 5000;
        wide.h = 10;
        wide.rgba.assign(5000u * 10u * 4u, 255);
        const M::Picture w = M::Picture::fromBitmap(wide);
        P.eq("picture.fitted_to_registry", w.width() == images::kMaxSide && w.height() == 8 && images::has(w.id()), 1);
        // From a file, written here (in the test's sandbox).
        if (std::FILE* f = std::fopen("media-test.png", "wb"))
        {
            std::fwrite(F::png_rgba.data(), 1, F::png_rgba.size(), f);
            std::fclose(f);
        }
        const M::Picture file = M::Picture::fromFile("media-test.png", &why);
        P.eq("picture.from_file", file.width() == 6 && file.height() == 4 && images::has(file.id()), 1);
        std::vector<uint8_t> bytes;
        P.eq("picture.read_file_cap", M::readFile("media-test.png", bytes, &why, 10) == false && bytes.empty(), 1);
        std::printf("INFO     cap: %s\n", why.c_str());
        P.eq("picture.missing_file", !M::Picture::fromFile("no-such-file.png", &why) && !why.empty(), 1);
        std::printf("INFO     missing: %s\n", why.c_str());
    }

    // ---- anim ---------------------------------------------------------------------------------------------------------
    {
        std::vector<uint32_t> ids;
        {
            M::AnimatedPicture a = M::AnimatedPicture::fromMemory(F::gif_anim_forever, &why);
            P.eq("anim.frames", a.frameCount(), 5);
            for (int i = 0; i < a.frameCount(); ++i)
            {
                ids.push_back(a.id());
                a.advance(static_cast<float>(a.delayMs(i)) / 1000.0f);
            }
            std::set<uint32_t> distinct(ids.begin(), ids.end());
            bool all = distinct.size() == 5;
            for (const uint32_t id : ids)
                all = all && images::has(id) && images::width(id) == 8 && images::height(id) == 6;
            P.eq("anim.each_frame_registered", all, 1);
            P.eq("anim.delays", a.delayMs(0) == 100 && a.delayMs(1) == 100 && a.delayMs(2) == 250 && a.delayMs(3) == 100
                                    && a.delayMs(4) == 20 && a.delayMs(5) == 0, 1);
            P.near("anim.duration", a.duration(), 0.57, 1e-6);
            P.eq("anim.loops", a.loops(), 0);

            // Frame boundaries: 0 | 100 | 200 | 450 | 550 | 570 ms.
            a.restart();
            P.eq("anim.start", a.frame() == 0 && a.id() == ids[0], 1);
            P.eq("anim.before_first_delay", a.advance(0.0625f), 0);
            P.eq("anim.at_first_delay", a.advance(0.0625f) && a.frame() == 1 && a.id() == ids[1], 1);      // 125 ms
            P.eq("anim.into_frame2", a.advance(0.25f) && a.frame() == 2, 1);                                // 375 ms
            P.eq("anim.wrap_same_frame", a.advance(0.5f) == false && a.frame() == 2 && a.playsDone() == 1, 1);  // 875
            P.eq("anim.skip_whole_plays", a.advance(57.0f) == false && a.frame() == 2 && a.playsDone() == 101, 1);
            P.eq("anim.nonfinite_ignored", !a.advance(std::numeric_limits<float>::quiet_NaN()) && !a.advance(-1.0f)
                                               && !a.advance(std::numeric_limits<float>::infinity()) && a.frame() == 2, 1);
            a.setPlaying(false);
            P.eq("anim.paused", !a.advance(1.0f) && a.frame() == 2 && !a.playing(), 1);
            a.setPlaying(true);
            P.eq("anim.to_frame3", a.advance(0.2f) && a.frame() == 3, 1);
            a.restart();
            P.eq("anim.restart", a.frame() == 0 && a.playsDone() == 0 && !a.finished(), 1);
            // Exact boundaries in one step each: 100 ms lands on frame 1, 20 ms short of the end stays on 3.
            P.eq("anim.exact_boundary", a.advance(0.1f) && a.frame() == 1, 1);
            M::AnimatedPicture moved = std::move(a);
            P.eq("anim.move", !a && a.id() == 0 && moved.frame() == 1 && moved.id() == ids[1], 1);
        }
        bool gone = true;
        for (const uint32_t id : ids)
            gone = gone && !images::has(id);
        P.eq("anim.frames_removed", gone, 1);

        M::AnimatedPicture three = M::AnimatedPicture::fromMemory(F::gif_anim_twice);
        P.eq("anim.three_plays", three.loops(), 3);
        P.eq("anim.three_after_one", three.advance(1.0f) && three.frame() == 2 && three.playsDone() == 1, 1);  // 1000
        P.eq("anim.three_finishes", three.advance(1.0f) && three.frame() == 4 && three.finished()
                                        && three.playsDone() == 3, 1);
        P.eq("anim.finished_stays", !three.advance(1.0f) && three.frame() == 4, 1);
        three.restart();
        P.eq("anim.restart_after_finish", !three.finished() && three.advance(0.15f) && three.frame() == 1, 1);

        M::AnimatedPicture once = M::AnimatedPicture::fromMemory(F::gif_anim_once);
        P.eq("anim.once_steps", once.advance(0.56f) && once.frame() == 4 && !once.finished(), 1);
        P.eq("anim.once_finishes", !once.advance(0.02f) && once.frame() == 4 && once.finished(), 1);

        M::AnimatedPicture still = M::AnimatedPicture::fromMemory(F::png_rgb);
        P.eq("anim.still", still.frameCount() == 1 && !still.advance(10.0f) && images::has(still.id()), 1);
        P.eq("anim.failure", !M::AnimatedPicture::fromMemory(F::gif_anim_forever.first(12), &why) && !why.empty(), 1);

        // A frame of the animation, 16x, for a look.
        M::Animation an;
        if (M::decodeAnimation(F::gif_anim_forever, an) && an.frames.size() == 5)
        {
            funkgui::Image img;
            const M::Bitmap& b = an.frames[3];
            img.w = b.w * 16;
            img.h = b.h * 16;
            img.rgba.resize(static_cast<std::size_t>(img.w) * static_cast<std::size_t>(img.h) * 4u);
            for (int y = 0; y < img.h; ++y)
                for (int x = 0; x < img.w; ++x)
                    for (int c = 0; c < 4; ++c)
                    {
                        const std::size_t s = (static_cast<std::size_t>(y / 16) * 8u + static_cast<std::size_t>(x / 16)) * 4u;
                        const int a = b.rgba[s + 3];
                        const int bg = ((x / 8 + y / 8) % 2) != 0 ? 120 : 180;
                        img.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(img.w) + static_cast<std::size_t>(x)) * 4u
                                 + static_cast<std::size_t>(c)] =
                            static_cast<uint8_t>(c == 3 ? 255 : (b.rgba[s + static_cast<std::size_t>(c)] * a + bg * (255 - a)) / 255);
                    }
            funkgui::writePng(img, "media-gif-frame3.png");
        }
    }

    // ---- svgpic -------------------------------------------------------------------------------------------------------
    {
        P.eq("svgpic.ladder", M::SvgPicture::quantisedSide(16.0f) == 16 && M::SvgPicture::quantisedSide(16.5f) == 20
                                  && M::SvgPicture::quantisedSide(20.0f) == 20
                                  && M::SvgPicture::quantisedSide(20.5f) == 23 && M::SvgPicture::quantisedSide(24.0f) == 27
                                  && M::SvgPicture::quantisedSide(1.0f) == 1 && M::SvgPicture::quantisedSide(0.3f) == 1
                                  && M::SvgPicture::quantisedSide(1.1f) == 2 && M::SvgPicture::quantisedSide(48.0f) == 54
                                  && M::SvgPicture::quantisedSide(9000.0f) == images::kMaxSide
                                  && M::SvgPicture::quantisedSide(0.0f) == 0, 1);
        M::SvgPicture s = M::SvgPicture::parse(std::string_view(reinterpret_cast<const char*>(F::svg_icon.data()),
                                                                F::svg_icon.size()));
        const uint32_t id = s.idFor(24.0f, 24.0f, 1.0f);
        P.eq("svgpic.first", id >= M::kFirstId && images::has(id) && s.pixelWidth() == 27 && s.pixelHeight() == 27
                                 && s.rasterCount() == 1, 1);
        P.eq("svgpic.same_step_cached", s.idFor(25.0f, 25.5f, 1.0f) == id && s.rasterCount() == 1, 1);
        P.eq("svgpic.box_aspect_uses_shorter", s.idFor(24.0f, 100.0f, 1.0f) == id && s.rasterCount() == 1, 1);
        P.eq("svgpic.new_step", s.idFor(24.0f, 24.0f, 2.0f) == id && s.pixelWidth() == 54 && s.rasterCount() == 2
                                    && images::width(id) == 54, 1);
        P.eq("svgpic.back_down", s.idFor(24.0f, 24.0f, 1.0f) == id && s.pixelWidth() == 27 && s.rasterCount() == 3, 1);
        int animated = 0;
        for (int i = 0; i <= 100; ++i)                           // an animated resize from 24 to 28 px
            animated += s.idFor(24.0f + 0.04f * static_cast<float>(i), 24.0f + 0.04f * static_cast<float>(i), 1.0f) == id;
        P.eq("svgpic.animated_resize_rasters", s.rasterCount(), 4);  // 27 then 32: one new raster
        P.eq("svgpic.animated_resize_same_id", animated, 101);
        const Col tint{ 255, 0, 0, 255 };
        s.setTint(&tint);
        s.idFor(28.0f, 28.0f, 1.0f);
        P.eq("svgpic.tint_rasters_again", s.rasterCount(), 5);
        s.setTint(&tint);
        s.idFor(28.0f, 28.0f, 1.0f);
        P.eq("svgpic.same_tint_cached", s.rasterCount(), 5);
        const auto pic = images::picture(id);
        P.eq("svgpic.tinted_texel", pic && pic->level(0)[(16u * 32u + 16u) * 4u] == 255
                                        && pic->level(0)[(16u * 32u + 16u) * 4u + 1u] == 0, 1);
        P.eq("svgpic.bad_box", s.idFor(0.0f, 10.0f, 1.0f) == 0 && s.idFor(10.0f, 10.0f, -1.0f) == 0, 1);
        const M::SvgPicture shapes = M::SvgPicture::parse("<svg width='40' height='20'><rect width='40' height='20'/></svg>");
        const Rect f = shapes.fit({ 0.0f, 0.0f, 100.0f, 100.0f });
        P.eq("svgpic.fit", f.y == 25.0f && f.h == 50.0f, 1);
        M::SvgPicture moved = std::move(s);
        P.eq("svgpic.move", s.id() == 0 && moved.id() == id && images::has(id), 1);
        moved = M::SvgPicture{};
        P.eq("svgpic.removed", !images::has(id), 1);
        P.eq("svgpic.empty", M::SvgPicture{}.idFor(10.0f, 10.0f, 1.0f) == 0, 1);
    }

    // ---- svgvar: SvgPicture's variants (FIX-UI-B) -----------------------------------------------------------------------
    {
        M::SvgPicture s = M::SvgPicture::parse("<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'>"
                                               "<rect width='16' height='16' fill='currentColor'/></svg>");
        const Col red{ 255, 0, 0, 255 }, blue{ 0, 0, 255, 255 };
        const uint32_t r16 = s.idFor(16.0f, 16.0f, 1.0f, &red);
        const uint32_t b16 = s.idFor(16.0f, 16.0f, 1.0f, &blue);
        const uint32_t r32 = s.idFor(32.0f, 32.0f, 1.0f, &red);
        const uint32_t plain = s.idFor(16.0f, 16.0f, 1.0f, nullptr);
        P.eq("svgvar.distinct_ids", r16 != 0 && b16 != 0 && r32 != 0 && plain != 0 && r16 != b16 && r16 != r32
                                        && r16 != plain && b16 != r32, 1);
        P.eq("svgvar.rasters", s.rasterCount(), 4);
        P.eq("svgvar.cached", s.idFor(16.0f, 16.0f, 1.0f, &red) == r16 && s.idFor(16.0f, 16.0f, 1.0f, &blue) == b16
                                  && s.rasterCount() == 4, 1);
        const auto texel = [](uint32_t id, int ch)
        {
            const auto p = images::picture(id);
            return p ? static_cast<int>(p->level(0)[static_cast<size_t>(ch)]) : -1;
        };
        P.eq("svgvar.tints", texel(r16, 0) == 255 && texel(r16, 2) == 0 && texel(b16, 2) == 255 && texel(b16, 0) == 0, 1);
        P.eq("svgvar.sizes", images::width(r16) * 100 + images::width(r32), 16 * 100 + 32);
        P.eq("svgvar.old_api_apart", s.id() == 0 && s.pixelWidth() == 0, 1);
        const uint32_t old = s.idFor(16.0f, 16.0f, 1.0f);
        P.eq("svgvar.old_api_own_id", old != 0 && old != r16 && old != plain && s.id() == old && s.rasterCount() == 5, 1);
        // LRU: eight variants kept; a ninth after a new placement removes the least recently used
        s.beginPlacement();
        std::vector<uint32_t> ids;
        for (int k = 0; k < 8; ++k)
        {
            const Col c{ static_cast<uint8_t>(10 * k), 0, 0, 255 };
            ids.push_back(s.idFor(16.0f, 16.0f, 1.0f, &c));
        }
        // the four earlier variants (of the pass before) made room, least recently used first
        P.eq("svgvar.bound_evicts_earlier", s.variantCount() == 8 && !images::has(r32) && !images::has(plain)
                                                && !images::has(r16) && !images::has(b16) && images::has(ids[0]), 1);
        s.beginPlacement();
        const Col extra{ 1, 2, 3, 255 };
        const uint32_t e = s.idFor(16.0f, 16.0f, 1.0f, &extra);
        P.eq("svgvar.lru_bound", s.variantCount(), M::SvgPicture::kMaxVariants);
        P.eq("svgvar.lru_kept_recent", images::has(ids.back()) && images::has(e), 1);
        P.eq("svgvar.lru_removed_oldest", !images::has(ids[0]) && images::has(ids[1]), 1);
        // pinned: a placement asking for more than eight variants keeps every one it asked for
        s.beginPlacement();
        std::vector<uint32_t> pass;
        for (int k = 0; k < 10; ++k)
        {
            const Col c{ 0, static_cast<uint8_t>(20 * k), 0, 255 };
            pass.push_back(s.idFor(16.0f, 16.0f, 1.0f, &c));
        }
        int alive = 0;
        for (uint32_t id : pass)
            alive += images::has(id) ? 1 : 0;
        P.eq("svgvar.pinned_not_evicted", alive, 10);
        const uint32_t oldId = s.id();
        M::SvgPicture moved = std::move(s);
        P.eq("svgvar.move", moved.variantCount() >= 10 && s.variantCount() == 0 && images::has(pass[0]), 1);
        moved = M::SvgPicture{};
        P.eq("svgvar.removed", !images::has(pass[0]) && !images::has(e) && !images::has(oldId), 1);
    }

    // ---- frame: HeadlessHost + SoftRaster -----------------------------------------------------------------------------
    {
        auto& fonts = funkgui::FontService::get();
        const funkgui::FontAtlasSdf& atlas = fonts.atlas();
        if (!P.eq("frame.font_ok", fonts.ok(), 1))
            return P.finish();
        Gallery panel;
        panel.png = M::Picture::fromMemory(F::png_rgb);
        panel.svg = M::SvgPicture::parse("<svg xmlns='http://www.w3.org/2000/svg' width='40' height='20'>"
                                         "<rect width='20' height='20' fill='#ff0000'/>"
                                         "<rect x='20' width='20' height='20' fill='#0000ff'/></svg>");
        funkgui::HeadlessHost host(panel, 0, 1.0f);
        host.tick(1);
        const funkgui::PrimList& l = host.draw();
        P.eq("frame.images_drawn", static_cast<int64_t>(l.images.size()), 2);
        P.eq("frame.none_missing", l.missingImages, 0);
        const funkgui::Image img = funkgui::rasterise(l, atlas, 1);
        // Interior pixels are the texels exactly; the outermost ring is antialiased over the ground (the image
        // rule's edge: one physical px, centred on dst's edge), so it lies between the two.
        int bad = 0;
        for (int y = 1; y < 4 && img.w == 60; ++y)
            for (int x = 1; x < 6; ++x)
                bad += near(px(img, x, y), rgbPattern(x, y), 1) ? 0 : 1;
        P.eq("frame.png_texels", img.w == 60 && img.h == 30 ? bad : -1, 0);
        const Rgba edge = img.w == 60 ? px(img, 6, 4) : Rgba{ 0, 0, 0, 0 };     // want 216 200 200 over 20 30 40
        P.eq("frame.png_edge_blended", edge.r > 150 && edge.r < 216 && edge.g > 150 && edge.g < 200, 1);
        // The SVG contained in (10, 0, 40, 30): 40 x 20 at (10, 5); red left half, blue right half; ground around.
        P.eq("frame.svg_drawn", img.w == 60 && near(px(img, 20, 15), { 255, 0, 0, 255 }, 2)
                                    && near(px(img, 40, 15), { 0, 0, 255, 255 }, 2)
                                    && near(px(img, 30, 2), { 20, 30, 40, 255 }, 1)
                                    && near(px(img, 55, 15), { 20, 30, 40, 255 }, 1), 1);
        P.eq("frame.svg_raster_size", panel.svg.pixelWidth() * 100 + panel.svg.pixelHeight(), 4623);   // L 40 -> 46 on the ladder
        host.writePng("media-frame.png", 2);
    }

    return P.finish();
}

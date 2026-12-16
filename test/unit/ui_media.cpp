// FUNKGUI_TEST name=fg.ui.media timeout=60 gpu=0
//
// fg.ui.media: funkgui::media in a ui::View. image(const Picture&) drawn by its id at its size; image(AnimatedPicture&)
// advanced by the View's ticks (a repaint when its frame changes, full rate while it plays, idle once it finished);
// svg(SvgPicture&) sized by its document, rasterised for the laid-out box at the frame's dpi (a raster made when the
// dpi changes, none while nothing changes), drawn contained in its content box, tinted with the element's text colour
// when it uses currentColor. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Media.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    funkgui::media::Bitmap solid(int w, int h, uint8_t r)
    {
        funkgui::media::Bitmap b;
        b.w = w;
        b.h = h;
        b.rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255);
        for (size_t i = 0; i < b.rgba.size(); i += 4)
            b.rgba[i] = r;
        return b;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.media", "", argc, argv);

    // ---- Picture ---------------------------------------------------------------------------------------------------
    {
        funkgui::media::Picture pic = funkgui::media::Picture::fromBitmap(solid(30, 10, 200));
        FnView v([&](BuildContext&) { return div().itemsStart().child(image(pic).id("p")); },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const funkgui::PrimList& l = host.draw();
        P.eq("picture.size", uitest::same(v.bounds("p"), { 0, 0, 30, 10 }), 1);
        P.eq("picture.drawn", l.images.size() == 1 && l.images[0].id == pic.id(), 1);
    }

    // ---- AnimatedPicture ------------------------------------------------------------------------------------------------
    {
        funkgui::media::Animation anim;
        anim.frames = { solid(8, 8, 10), solid(8, 8, 20), solid(8, 8, 30) };
        anim.delaysMs = { 100, 100, 100 };
        anim.loops = 1;
        funkgui::media::AnimatedPicture gif = funkgui::media::AnimatedPicture::fromAnimation(anim);
        FnView v([&](BuildContext&) { return div().itemsStart().child(image(gif).id("g")); },
                 ViewOptions{ 50, 50, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("anim.size", uitest::same(v.bounds("g"), { 0, 0, 8, 8 }), 1);
        const uint32_t first = host.draw().images.at(0).id;
        host.tick(1, 0.01f);
        P.eq("anim.full_rate_while_playing", v.wantsFullRate(), 1);
        P.eq("anim.same_frame_no_repaint", v.needsDraw(), 0);
        host.tick(1, 0.1f);
        P.eq("anim.new_frame_repaints", v.needsDraw(), 1);
        const uint32_t second = host.draw().images.at(0).id;
        P.eq("anim.frame_changed", second != first && second == gif.id(), 1);
        const int builds = v.builds;
        host.tick(10, 0.1f);
        P.eq("anim.finished_idle", v.wantsFullRate(), 0);
        P.eq("anim.no_rebuilds", v.builds, builds);
    }

    // ---- SvgPicture -----------------------------------------------------------------------------------------------
    {
        const char* svgText = "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='12' viewBox='0 0 24 12'>"
                              "<rect x='0' y='0' width='24' height='12' fill='currentColor'/></svg>";
        funkgui::media::SvgPicture icon = funkgui::media::SvgPicture::parse(svgText);
        float boxW = 0.0f;
        FnView v([&](BuildContext&)
                 {
                     auto e = svg(icon).id("s").textColor(funkgui::Col{ 255, 0, 0, 255 });
                     if (boxW > 0.0f)
                         e.w(boxW).h(boxW);
                     return div().itemsStart().child(std::move(e));
                 },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 2.0f);
        P.eq("svg.parsed", static_cast<bool>(icon), 1);
        P.eq("svg.intrinsic_size", uitest::same(v.bounds("s"), { 0, 0, 24, 12 }), 1);
        const funkgui::PrimList& l0 = host.draw();
        // FIX-UI-B (REVIEW-A #6): an svg() element draws its own variant of the picture (SvgPicture::idFor with a
        // tint), not the picture's single raster id()
        const uint32_t v0 = l0.images.size() == 1 ? l0.images[0].id : 0u;
        const funkgui::Col red{ 255, 0, 0, 255 };
        P.eq("svg.drawn", v0 != 0 && v0 == icon.idFor(24.0f, 12.0f, 2.0f, &red), 1);
        host.tick(1);                                // the View learns the frame's dpi (2: the guess) and keeps it
        const int rasters = icon.rasterCount();
        host.tick(5);
        P.eq("svg.no_raster_when_idle", icon.rasterCount(), rasters);
        boxW = 100.0f;
        v.invalidate();
        host.tick(1);
        const funkgui::PrimList& l1 = host.draw();
        P.eq("svg.contained", l1.images.size() == 1 && uitest::same(l1.images[0].dst, { 0, 25, 100, 50 }), 1);
        const uint32_t v1 = l1.images.size() == 1 ? l1.images[0].id : 0u;   // (the variant, FIX-UI-B)
        P.ge("svg.raster_for_box", static_cast<double>(funkgui::images::width(v1)), 200.0);
        const int px = funkgui::images::width(v1);
        P.ge("svg.registered", static_cast<double>(px), 200.0);
        auto pic = funkgui::images::picture(v1);
        P.eq("svg.tinted_red", pic != nullptr && pic->pixels.size() > 4 && pic->pixels[0] > 200 && pic->pixels[1] < 30, 1);
    }

    // ---- FIX-UI-B (REVIEW-A #6): one SvgPicture in two elements, two tints, two sizes -------------------------------
    {
        funkgui::media::SvgPicture icon = funkgui::media::SvgPicture::parse(
            "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'>"
            "<rect width='16' height='16' fill='currentColor'/></svg>");
        const funkgui::Col red{ 255, 0, 0, 255 }, blue{ 0, 0, 255, 255 };
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("a").h(20).textColor(red).hover([](Style& s) { s.bg(funkgui::Col{ 1, 1, 1, 255 }); })
                                    .child(svg(icon).id("ia").w(16).h(16)))
                         .child(div().id("b").h(40).textColor(blue).child(svg(icon).id("ib").w(32).h(32)));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        host.tick(1);                                // the frame's dpi (1) learnt: the variants for it
        const funkgui::PrimList& l0 = host.draw();
        const int rasters = icon.rasterCount();
        for (int i = 0; i < 10; ++i)
        {
            host.move(5, 5);
            host.move(5, 50);
        }
        const funkgui::PrimList& l = host.draw();
        P.eq("svgvar.two_rasters_after_hovers", icon.rasterCount(), rasters);
        P.eq("svgvar.variants", icon.variantCount(), 4);   // two elements at dpi 2 (the guess), then at dpi 1
        P.eq("svgvar.two_images", l.images.size() == 2 && l.images[0].id != l.images[1].id && l0.images.size() == 2, 1);
        const auto texel = [](uint32_t id, int ch)
        {
            auto p = funkgui::images::picture(id);
            return p != nullptr && p->pixels.size() > 4 ? static_cast<int>(p->pixels[static_cast<size_t>(ch)]) : -1;
        };
        if (l.images.size() == 2)
        {
            P.eq("svgvar.first_red", texel(l.images[0].id, 0) > 200 && texel(l.images[0].id, 2) < 30, 1);
            P.eq("svgvar.second_blue", texel(l.images[1].id, 2) > 200 && texel(l.images[1].id, 0) < 30, 1);
            P.eq("svgvar.sizes", funkgui::images::width(l.images[0].id) * 100 + funkgui::images::width(l.images[1].id),
                 16 * 100 + 32);
        }
    }

    return P.finish();
}

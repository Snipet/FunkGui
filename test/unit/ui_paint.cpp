// FUNKGUI_TEST name=fg.ui.paint timeout=120 gpu=0
//
// fg.ui.paint: what ui::View records and what SoftRaster makes of it. A uniform border as the rrect's own (width,
// colour, radii); differing sides as four edge rectangles; opacity multiplied down a subtree; z-index ordering among
// siblings (negative, in flow, absolute, positive); overflow hidden clipping a child (the primitive cut at the clip)
// and hit-testing honouring it; visibility hidden and display none; shadows before the background and gradients as
// gradient draws; the focus outline; image object-fit rectangles and uvs (fill, contain, cover, none, scale-down);
// SoftRaster pixels at known points; and two PNGs of a small application screen (graphite and paper) in the test's
// sandbox (ui-paint-app-graphite.png, ui-paint-app-paper.png), plus an opacity strip. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using funkgui::Rect;
using funkgui::mix;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr Col kA{ 200, 40, 40, 255 }, kB{ 40, 200, 40, 255 }, kC{ 40, 40, 200, 255 }, kD{ 200, 200, 40, 255 };

    int indexOf(const funkgui::PrimList& l, Col fill)
    {
        for (size_t i = 0; i < l.prims.size(); ++i)
            if (l.prims[i].c0 == uitest::pack(fill) && static_cast<int>(l.prims[i].d2[2] + 0.5f) == 0)
                return static_cast<int>(i);
        return -1;
    }

    const uint8_t* pixel(const funkgui::Image& img, int x, int y)
    {
        return &img.rgba[(static_cast<size_t>(y) * static_cast<size_t>(img.w) + static_cast<size_t>(x)) * 4u];
    }

    bool near(const uint8_t* p, Col c, int tol = 3)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }

    // A small application screen: a sidebar, a header with buttons, cards with shadows and a scrolling list.
    Element appScreen(BuildContext& cx)
    {
        const funkgui::Theme& th = cx.theme();
        const Col card = mix(th.ground, th.ink100, 0.06f);
        const Col line = mix(th.ground, th.ink100, 0.14f);
        auto nav = div().w(180).hFull().bg(mix(th.ground, th.ink100, 0.03f)).borderR(1, line).p(12).gap(4)
                       .child(text("Workspace").textSize(15).bold().mb(8));
        const char* items[] = { "Overview", "Projects", "Messages", "Settings" };
        for (int i = 0; i < 4; ++i)
            nav.child(div().id(std::string("nav") + std::to_string(i)).px(10).py(7).rounded(6)
                          .bg(i == 1 ? th.accent : Col{ 0, 0, 0, 0 }).textColor(i == 1 ? white() : th.ink70)
                          .hover([&](Style& s) { s.bg(line); }).focusable().child(text(items[i])));
        auto list = div().id("list").flex1().overflowScroll().gap(6).p(2);
        for (int i = 0; i < 12; ++i)
            list.child(div().flex().itemsCenter().justifyBetween().px(12).py(8).rounded(6).bg(card)
                           .child(text("Task " + std::to_string(i + 1) + ": wire the inspector panel"))
                           .child(text(i % 3 == 0 ? "done" : "open").textSize(11)
                                      .textColor(i % 3 == 0 ? rgb(0x22c55e) : th.ink52)));
        auto statCard = [&](const char* label, const char* value, Col accent)
        {
            return div().flex1().p(14).rounded(10).bg(card).border(1, line).gap(6)
                .shadow(0, 4, 12, rgba(0, 0, 0, 0.35f))
                .child(text(label).textSize(11).textColor(th.ink52))
                .child(text(value).textSize(24).bold())
                .child(div().h(4).roundedFull().bg(Gradient::linear(90.0f, accent, mix(accent, th.ground, 0.7f))));
        };
        auto main = div().flex1().hFull().p(20).gap(16)
                        .child(div().flex().itemsCenter().gap(8)
                                   .child(text("Projects").textSize(22).bold())
                                   .child(spacer())
                                   .child(div().id("new").px(14).py(7).rounded(6).bg(th.accent).textColor(white())
                                              .child(text("New project")))
                                   .child(div().px(14).py(7).rounded(6).border(1, line).child(text("Import"))))
                        .child(div().flex().gap(12)
                                   .child(statCard("Open tasks", "42", rgb(0x3b82f6)))
                                   .child(statCard("Done this week", "17", rgb(0x22c55e)))
                                   .child(statCard("Blocked", "3", rgb(0xef4444))))
                        .child(text("This screen is built with funkgui::ui: flexbox layout, style refinements and a "
                                    "scrolling list, wrapped to the width of its column.").textColor(th.ink70))
                        .child(std::move(list));
        return div().flex().sizeFull().bg(th.ground).child(std::move(nav)).child(std::move(main));
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.paint", "", argc, argv);

    // ---- borders, radii, opacity --------------------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("u").size(40).border(2, kA).rounded(4, 6, 8, 10).bg(kB))
                         .child(div().id("d").size(40).borderT(1, kC).borderL(3, kD).bg(kB))
                         .child(div().opacity(0.5f).child(div().opacity(0.5f).size(10).bg(kC)));
                 },
                 ViewOptions{ 100, 120, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const funkgui::PrimList& l = host.draw();
        const funkgui::Prim* u = uitest::rrectWithBorder(l, kA);
        P.eq("border.uniform_is_rrect", u != nullptr && u->d2[0] == 2.0f && u->c0 == uitest::pack(kB), 1);
        P.eq("border.radii", u != nullptr && u->d1[0] == 4.0f && u->d1[1] == 6.0f && u->d1[2] == 8.0f && u->d1[3] == 10.0f, 1);
        const auto top = uitest::rrects(l, kC), left = uitest::rrects(l, kD);
        P.eq("border.sides_top", top.size() >= 1 && uitest::same(top[0], { 0, 40, 40, 1 }), 1);
        P.eq("border.sides_left", left.size() == 1 && uitest::same(left[0], { 0, 41, 3, 39 }), 1);
        bool quarter = false;
        for (const auto& p : l.prims)
            if ((p.c0 & 0xFFFFFFu) == (uitest::pack(kC) & 0xFFFFFFu) && (p.c0 >> 24) == 64u)
                quarter = true;
        P.eq("opacity.multiplies", quarter, 1);
    }

    // ---- z-order, clipping, visibility ----------------------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("stack").relative().size(60)
                                    .child(div().absolute().inset(0).z(2).bg(kA))
                                    .child(div().absolute().inset(0).z(-1).bg(kB))
                                    .child(div().size(10).bg(kC))
                                    .child(div().absolute().inset(0).bg(kD)))
                         .child(div().id("clip").size(30).overflowHidden().child(div().id("big").size(80).bg(kB)))
                         .child(div().id("hid").size(10).invisible().bg(kA).child(div().id("vis").visible().size(5).bg(kC)))
                         .child(div().size(10).hidden().bg(kD));
                 },
                 ViewOptions{ 100, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const funkgui::PrimList& l = host.draw();
        const int ia = indexOf(l, kA), ib = indexOf(l, kB), ic = indexOf(l, kC), id = indexOf(l, kD);
        P.eq("z.order", ib >= 0 && ib < ic && ic < id && id < ia, 1);
        // the clipped child: its quad cut at the container's edges (x 0..30, y 60..90)
        float maxX = 0.0f, maxY = 0.0f;
        int bigs = 0;
        for (size_t i = static_cast<size_t>(ia) + 1; i < l.prims.size(); ++i)
            if (l.prims[i].c0 == uitest::pack(kB))
            {
                maxX = std::max(maxX, l.prims[i].x1);
                maxY = std::max(maxY, l.prims[i].y1);
                ++bigs;
            }
        P.eq("clip.drawn", bigs >= 1, 1);
        P.le("clip.x", maxX, 30.0);
        P.le("clip.y", maxY, 90.0);
        host.move(20, 70);
        P.eq("clip.hit_inside", v.isHovered("big"), 1);
        host.move(50, 70);
        P.eq("clip.no_hit_outside", v.isHovered("big"), 0);
        P.eq("visibility.hidden_not_drawn", uitest::rrects(l, kA).size(), 1);   // the z=2 one only
        P.eq("visibility.child_visible", uitest::rrects(l, kC).size(), 2);
        P.eq("display.none_not_drawn", uitest::rrects(l, kD).size(), 1);
    }

    // ---- shadows, gradients, outline -----------------------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().sizeFull().p(20)
                         .child(div().id("card").size(50).rounded(8).bg(kB).shadow(0, 4, 10, Col{ 0, 0, 0, 120 })
                                    .focusable())
                         .child(div().id("g").mt(10).size(40).bg(Gradient::linear(90.0f, kA, kC)).border(1, kD));
                 },
                 ViewOptions{ 120, 160, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const funkgui::PrimList& l = host.draw();
        int shadowAt = -1;
        for (size_t i = 0; i < l.prims.size(); ++i)
            if ((l.prims[i].c0 >> 24) > 0 && (l.prims[i].c0 & 0xFFFFFFu) == 0 && l.prims[i].d2[1] > 0.0f)
            {
                shadowAt = static_cast<int>(i);
                break;
            }
        P.eq("shadow.before_box", shadowAt >= 0 && shadowAt < indexOf(l, kB), 1);
        P.eq("gradient.drawn", l.gradients.size() == 1 && uitest::same(l.gradients[0].rect, { 20, 80, 40, 40 }), 1);
        P.eq("gradient.border_over_it", uitest::rrectWithBorder(l, kD) != nullptr, 1);
        host.keys("tab");
        const funkgui::PrimList& l2 = host.draw();
        const funkgui::Prim* ring = uitest::rrectWithBorder(l2, funkgui::Theme::graphite().accent);
        P.eq("outline.focus_visible", ring != nullptr && ring->d2[0] == 2.0f, 1);
        if (ring != nullptr)
            P.near("outline.outside_by_2", ring->x0 + 1.5f, 16.0, 1e-4);
        host.click(30, 30);
        P.eq("outline.not_after_press", uitest::rrectWithBorder(host.draw(), funkgui::Theme::graphite().accent) == nullptr, 1);
    }

    // ---- images ---------------------------------------------------------------------------------------------------
    {
        std::vector<uint8_t> px(40 * 20 * 4, 255);
        const uint32_t id = 0x7e57u;
        funkgui::images::set(id, 40, 20, px.data());
        ObjectFit fit = ObjectFit::fill;
        float boxW = 100.0f;
        FnView v([&](BuildContext&) { return div().itemsStart().child(image(id).objectFit(fit).w(boxW).h(100)).child(image(id).id("nat")); },
                 ViewOptions{ 200, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const auto run = [&](ObjectFit f, float w) -> funkgui::ImageDraw
        {
            fit = f;
            boxW = w;
            v.invalidate();
            v.flush();
            const funkgui::PrimList& l = host.draw();
            return l.images.empty() ? funkgui::ImageDraw{} : l.images[0];
        };
        funkgui::ImageDraw d = run(ObjectFit::fill, 100);
        P.eq("image.fill", uitest::same(d.dst, { 0, 0, 100, 100 }) && uitest::same(d.uv, { 0, 0, 1, 1 }), 1);
        d = run(ObjectFit::contain, 100);
        P.eq("image.contain", uitest::same(d.dst, { 0, 25, 100, 50 }) && uitest::same(d.uv, { 0, 0, 1, 1 }), 1);
        d = run(ObjectFit::cover, 100);
        P.eq("image.cover", uitest::same(d.dst, { 0, 0, 100, 100 }) && uitest::same(d.uv, { 0.25f, 0, 0.5f, 1 }, 1e-4f), 1);
        d = run(ObjectFit::none, 100);
        P.eq("image.none", uitest::same(d.dst, { 30, 40, 40, 20 }) && uitest::same(d.uv, { 0, 0, 1, 1 }), 1);
        d = run(ObjectFit::none, 20);
        P.eq("image.none_cropped", uitest::same(d.dst, { 0, 40, 20, 20 }) && uitest::same(d.uv, { 0.25f, 0, 0.5f, 1 }, 1e-4f), 1);
        d = run(ObjectFit::scaleDown, 100);
        P.eq("image.scale_down_fits", uitest::same(d.dst, { 30, 40, 40, 20 }), 1);
        d = run(ObjectFit::scaleDown, 20);
        P.eq("image.scale_down_shrinks", uitest::same(d.dst, { 0, 45, 20, 10 }), 1);
        P.eq("image.intrinsic_size", uitest::same(v.bounds("nat"), { 0, 100, 40, 20 }), 1);
        funkgui::images::remove(id);
    }

    // ---- SoftRaster pixels and the application screen --------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().sizeFull().bg(kC).child(div().size(20).m(10).bg(kA).rounded(4))
                         .child(div().size(20).mx(10).bg(kB).opacity(0.5f));
                 },
                 ViewOptions{ 60, 80, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 2.0f);
        const funkgui::Image img = funkgui::rasterise(host.draw(), funkgui::FontService::get().atlas(), 2);
        P.eq("raster.size", img.w == 120 && img.h == 160, 1);
        if (img.w == 120 && img.h == 160)
        {
            P.eq("raster.red_centre", near(pixel(img, 40, 40), kA), 1);
            P.eq("raster.ground", near(pixel(img, 100, 10), kC), 1);
            P.eq("raster.rounded_corner", near(pixel(img, 20, 20), kC, 40), 1);
            const Col half{ static_cast<uint8_t>((kB.r + kC.r) / 2), static_cast<uint8_t>((kB.g + kC.g) / 2),
                            static_cast<uint8_t>((kB.b + kC.b) / 2), 255 };
            P.eq("raster.half_opacity", near(pixel(img, 40, 100), half, 4), 1);
        }
        host.writePng("ui-paint-opacity.png");
    }
    for (int themeIdx = 0; themeIdx < 2; ++themeIdx)
    {
        FnView v([](BuildContext& cx) { return appScreen(cx); }, ViewOptions{ 760, 460, 0, 0, false, 1.0f });
        HeadlessHost host(v, themeIdx, 2.0f);
        host.move(60, 113);                          // hover the third nav item
        host.keys("tab");                            // focus the first nav item from the keyboard
        v.scrollTo("list", 0, 30);
        const funkgui::PrimList& l = host.draw();
        P.eq(themeIdx == 0 ? "app.no_missing_glyphs.graphite" : "app.no_missing_glyphs.paper",
             static_cast<int64_t>(l.missingGlyphs), 0);
        P.eq(themeIdx == 0 ? "app.text_drawn.graphite" : "app.text_drawn.paper", uitest::textPrims(l) > 200, 1);
        const bool wrote = host.writePng(themeIdx == 0 ? "ui-paint-app-graphite.png" : "ui-paint-app-paper.png");
        P.eq(themeIdx == 0 ? "app.png.graphite" : "app.png.paper", wrote, 1);
    }

    return P.finish();
}

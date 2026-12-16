// FUNKGUI_TEST name=fg.ui.components.fonts timeout=120 gpu=0
//
// fg.ui.components.fonts: ui::View and the components with a loaded proportional face (the embedded Inter subset of
// text_fixtures.h, text/Fonts.h). The `font` token makes it the View's default face; fontSize is its em (CSS's
// font-size); text measures, wraps and ellipsises with it and is painted as text runs; a textInput places its caret by
// text::positions and a press finds the code point under it; components inherit the face; the bundled face still
// measures as before. Spec rows only.

#include "text_fixtures.h"
#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>

#include <cmath>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fx = text_fixtures;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.components.fonts", "", argc, argv);
    std::string why;
    const uint16_t inter = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "inter-latin", &why);
    P.eq("font.loaded", inter != 0, 1);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();

    // ---- fontSize is the em; textStyle carries the face ----------------------------------------------------------
    {
        Style s;
        s.font(inter).textSize(16);
        const funkgui::TextStyle ts = s.textStyle();
        P.eq("style.font_carried", ts.font, inter);
        P.near("style.em_is_font_size", funkgui::text::metrics(ts).em, 16.0, 1e-3);
        P.near("style.px", ts.px, 16.0 * (fx::latinAscender - fx::latinDescender) / fx::latinUnitsPerEm, 1e-3);
        Style b;
        b.textSize(13);
        P.near("style.bundled_unchanged", b.textStyle().px, 13.0, 0.0);
        P.eq("style.bundled_font0", b.textStyle().font, 0);
    }

    // ---- a View in the face: measure, wrap, ellipsis, paint ------------------------------------------------------------
    {
        const std::string para = "The quick brown fox jumps over the lazy dog";
        StyleSheet sheet;
        sheet.set("font", static_cast<float>(inter));
        FnView v([&](BuildContext&)
                 {
                     return div().p(10).gap(6)
                         .child(text(para).id("para").w(120).textSize(14))
                         .child(text(para).id("one").nowrap().ellipsis().w(100).textSize(14))
                         .child(text("Bundled").id("bundled").font(0).textSize(13))
                         .child(button("Inter button").id("btn"));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        v.setStyleSheet(std::move(sheet));
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        const Style* ps = v.computedStyle("para");
        P.eq("view.default_font_token", ps != nullptr && ps->text.fontId == inter, 1);
        const funkgui::TextStyle ts = ps->textStyle();
        const float lineH = funkgui::text::metrics(ts).lineHeight;
        const float wordW = funkgui::text::width(atlas, "quick", ts);
        P.eq("view.proportional", wordW != funkgui::text::width(atlas, "iiiii", ts), 1);
        const Rect pb = v.bounds("para");
        const int lines = static_cast<int>(std::lround(pb.h / lineH));
        P.ge("view.wraps", lines, 3);
        P.near("view.height_is_lines", pb.h, lines * lineH, 1.01);
        P.eq("view.inherited_by_components", v.computedStyle("btn")->text.fontId == inter, 1);
        P.eq("view.bundled_kept", v.computedStyle("bundled")->text.fontId == 0, 1);
        P.near("view.bundled_height", v.bounds("bundled").h,
               funkgui::text::metrics(funkgui::TextStyle{ 13.0f, 0.0f, 0.0f, false, 0 }).lineHeight, 1.01);
        const funkgui::PrimList& l = host.draw();
        int runs = 0;
        float maxRight = 0.0f;
        for (const funkgui::TextRun& r : l.textRuns)
        {
            runs += r.font == inter ? 1 : 0;
            if (r.bounds.y > v.bounds("one").y - 1.0f && r.bounds.y < v.bounds("one").bottom())
                maxRight = std::max(maxRight, r.bounds.right());
        }
        P.ge("view.painted_as_runs", runs, lines + 2);
        P.eq("view.bundled_prims", uitest::textPrims(l) > 0, 1);
        P.le("view.ellipsis_fits", maxRight, v.bounds("one").right() + 0.5f);
        P.eq("view.no_missing", l.missingGlyphs, 0);
    }

    // ---- textInput: the caret by positions, a press by the code point under it ----------------------------------------
    {
        std::string val = "Wilma";
        StyleSheet sheet;
        sheet.set("font", static_cast<float>(inter));
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(textInput(cx, "t", val, [&](const std::string& s) { val = s; }).w(200));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        v.setStyleSheet(std::move(sheet));
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        const Rect f = v.bounds("t/field");
        const funkgui::TextStyle ts = v.computedStyle("t/field")->textStyle();
        P.eq("input.font", ts.font, inter);
        float xs[8] = {};
        const size_t n = funkgui::text::positions(atlas, "Wilma", ts, xs, 8);
        P.eq("input.positions", static_cast<int>(n), 5);
        host.click(f.right() - 2, f.centreY());
        host.tick(1);
        P.near("input.caret_at_end", v.textInputRect().x - f.x, xs[4], 1e-3);
        // a press just right of the narrow "i" (between "i" and "l") puts the caret after it
        host.click(f.x + (xs[1] + xs[2]) * 0.5f - 0.3f * (xs[2] - xs[1]), f.centreY());
        host.keys("X");
        P.eq("input.press_by_positions", val == "WiXlma", 1);
        host.keys("left");
        host.tick(1);
        P.near("input.caret_after_i", v.textInputRect().x - f.x, xs[1], 1e-3);
    }

    funkgui::fonts::unload(inter);
    return P.finish();
}

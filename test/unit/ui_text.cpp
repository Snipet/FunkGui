// FUNKGUI_TEST name=fg.ui.text timeout=60 gpu=0
//
// fg.ui.text: text() elements in a ui::View. Measured sizes feeding layout (max-content in a row, the next item
// placed after it; min-content stopping a shrinking row at the longest word), greedy wrapping at spaces to the
// content width (lines and height checked against text::width of the words), runs of spaces collapsed, line feeds,
// nowrap, a long word overflowing, lineHeight (multiplier and px), letter spacing in the measure, textAlign moving the
// glyphs, ellipsis cutting a line (and letting it shrink), an empty text, baselines on device px, every glyph found.
// Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextFit.h>

#include <cmath>
#include <string>

namespace T = funkgui::test;
using funkgui::Align;
using funkgui::Rect;
using funkgui::TextStyle;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    float tw(const char* s, float px = 13.0f, float tracking = 0.0f)
    {
        TextStyle ts;
        ts.px = px;
        ts.tracking = tracking;
        return funkgui::text::width(funkgui::FontService::get().atlas(), s, ts);
    }

    float lineH(float px = 13.0f) { return funkgui::FontService::get().atlas().lineHeight() * px / 48.0f; }

    // The x of the leftmost glyph quad.
    float firstGlyphX(const funkgui::PrimList& l)
    {
        float x = 1e9f;
        for (const auto& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 1)
                x = std::min(x, p.x0);
        return x;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.text", "", argc, argv);
    const float lh = lineH();
    P.ge("font.baked", funkgui::FontService::get().atlas().baked() ? 1.0 : 0.0, 1.0);

    // ---- measuring -------------------------------------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().w(400)
                         .child(div().id("row").flex().child(text("hello world").id("t")).child(div().id("after").w(5).h(5)))
                         .child(div().id("narrow").flex().w(30).child(text("abc defghij").id("shrunk")))
                         .child(text("").id("empty"))
                         .child(div().id("spaced").flex().child(text("a    b").id("collapsed")));
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect t = v.bounds("t");
        P.near("measure.max_content_w", t.w, tw("hello world"), 1e-3);
        P.near("measure.one_line_h", t.h, lh, 1e-3);
        P.near("measure.next_item_after", v.bounds("after").x, tw("hello world"), 1e-3);
        P.near("measure.min_content_longest_word", v.bounds("shrunk").w, tw("defghij"), 1e-3);
        P.near("measure.min_content_two_lines", v.bounds("shrunk").h, 2.0f * lh, 1e-3);
        P.near("measure.empty_h", v.bounds("empty").h, 0.0, 1e-6);
        P.near("measure.spaces_collapse", v.bounds("collapsed").w, tw("a b"), 1e-3);
    }

    // ---- wrapping --------------------------------------------------------------------------------------------------
    {
        const std::string words[] = { "the", "quick", "brown", "fox", "jumps", "over", "the", "lazy", "dog" };
        const float width = tw("quick brown") + 1.0f;
        // the greedy reference
        int lines = 0;
        float cur = -1.0f;
        const float gap = tw("a b") - tw("a") - tw("b");
        for (const auto& w : words)
        {
            const float ww = tw(w.c_str());
            if (cur < 0.0f)
            {
                cur = ww;
                ++lines;
            }
            else if (cur + gap + ww > width + 0.01f)
            {
                cur = ww;
                ++lines;
            }
            else
                cur += gap + ww;
        }
        FnView v([&](BuildContext&)
                 {
                     return div()
                         .child(div().w(width).child(text("the quick brown fox jumps over the lazy dog").id("wrap")))
                         .child(div().w(width).child(text("the quick\nbrown").id("lf")))
                         .child(div().w(20).child(text("the quick brown").nowrap().id("nowrap")))
                         .child(div().w(20).child(text("abcdefghijkl").id("long")))
                         .child(div().w(width).child(text("the quick brown fox").lineHeight(2.0f).id("lh2")))
                         .child(div().w(width).child(text("the quick").lineHeightPx(30).id("lh30")))
                         .child(div().flex().child(text("ab cd").tracking(2).id("tracked")));
                 },
                 ViewOptions{ 400, 600, 0, 0, false, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("wrap.reference_lines", lines >= 3, 1);
        P.near("wrap.lines", v.bounds("wrap").h, static_cast<float>(lines) * lh, 1e-3);
        P.near("wrap.line_feed", v.bounds("lf").h, 2.0f * lh, 1e-3);
        P.near("wrap.nowrap_one_line", v.bounds("nowrap").h, lh, 1e-3);
        P.near("wrap.long_word_one_line", v.bounds("long").h, lh, 1e-3);
        P.near("lineheight.multiplier", v.bounds("lh2").h, 2.0f * 13.0f * 2.0f, 1e-3);   // "the quick" / "brown fox": 26 each
        P.near("lineheight.px", v.bounds("lh30").h, 30.0, 1e-3);
        P.near("tracking.measured", v.bounds("tracked").w, tw("ab cd", 13.0f, 2.0f), 1e-3);
        const funkgui::PrimList& l = host.draw();
        P.eq("glyphs.none_missing", static_cast<int64_t>(l.missingGlyphs), 0);
    }

    // ---- alignment, ellipsis, baselines ----------------------------------------------------------------------------------
    {
        Align align = Align::left;
        bool ellipsis = false;
        FnView v([&](BuildContext&)
                 {
                     auto t = text("Hello there world").id("t").textAlign(align);
                     if (ellipsis)
                         t.nowrap().ellipsis();
                     return div().child(div().w(ellipsis ? 60 : 300).child(std::move(t)));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 2.0f);
        const float x0 = firstGlyphX(host.draw());
        const int glyphs0 = uitest::textPrims(host.draw());
        align = Align::centre;
        v.invalidate();
        v.flush();
        const float xc = firstGlyphX(host.draw());
        align = Align::right;
        v.invalidate();
        v.flush();
        const float xr = firstGlyphX(host.draw());
        const float w = tw("Hello there world");
        P.near("align.centre", xc - x0, (300.0f - w) * 0.5f, 0.6);
        P.near("align.right", xr - x0, 300.0f - w, 0.6);
        align = Align::left;
        ellipsis = true;
        v.invalidate();
        v.flush();
        const funkgui::PrimList& l = host.draw();
        const int glyphsE = uitest::textPrims(l);
        P.eq("ellipsis.fewer_glyphs", glyphsE > 0 && glyphsE < glyphs0, 1);
        P.eq("ellipsis.no_missing", static_cast<int64_t>(l.missingGlyphs), 0);
        float right = 0.0f;
        for (const auto& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 1)
                right = std::max(right, p.x1);
        P.le("ellipsis.fits", right, 60.0 + 3.0);
        P.near("ellipsis.height_one_line", v.bounds("t").h, lh, 1e-3);

        // snapped edges (grid 1) after a fractional neighbour: the text measured on one line stays on one line
        FnView sn([](BuildContext&)
                  {
                      return div().child(div().flex().child(div().w(10.4f)).child(text("Task 2: wire the inspector panel"))
                                             .child(div().w(7.3f)));
                  },
                  ViewOptions{ 400, 50, 0, 0, false, 1.0f });
        HeadlessHost hs(sn, 0, 2.0f);
        float yMin = 1e9f, yMax = -1e9f;
        for (const auto& p : hs.draw().prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 1)
            {
                yMin = std::min(yMin, p.y0);
                yMax = std::max(yMax, p.y0);
            }
        P.le("snap.one_line", yMax - yMin, lh * 0.5);

        // baselines on device px: a box whose top is at a third of a px
        FnView b([](BuildContext&) { return div().child(div().mt(0.33f).child(text("Base").id("b"))); },
                 ViewOptions{ 100, 50, 0, 0, false, 0.0f });
        HeadlessHost hb(b, 0, 2.0f);
        const funkgui::PrimList& lb = hb.draw();
        const auto& atlas = funkgui::FontService::get().atlas();
        const funkgui::FontAtlasSdf::Glyph* g = atlas.glyph('B');
        bool snapped = false;
        if (g != nullptr)
            for (const auto& p : lb.prims)
                if (static_cast<int>(p.d2[2] + 0.5f) == 1)
                {
                    // the recorder puts a glyph quad's top at base + by * scale (Canvas::text): recover the base
                    const float base = p.y0 - g->by * (13.0f / 48.0f);
                    snapped = std::fabs(base * 2.0f - std::round(base * 2.0f)) < 0.01f;
                    break;
                }
        P.eq("baseline.on_device_px", snapped, 1);
    }

    return P.finish();
}

// FUNKGUI_TEST name=fg.ui.stylesheet timeout=120 gpu=0
//
// fg.ui.stylesheet: ui::StyleSheet through a ui::View. Every selector form (universal, type, custom types, #id,
// .class, compounds, :hover :active :focus :focus-visible :disabled :checked :selected :first-child :last-child
// :nth-child(odd | even | n | an+b), descendant and child combinators, lists); specificity, then source order; the
// cascade's layers (defaults < global < the View's sheet < inline < refinements) and inheritance; function rules
// reading tokens (the theme's, a sheet's, overridden by a higher layer) and restyling when a token or a rule changes
// (revision); malformed selectors reported and inert; performance sanity (5,000 elements x 200 rules). Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <chrono>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    Element tree()
    {
        return div().id("root").sizeFull()
            .child(div().id("list").cls("list")
                       .child(div().id("i1").cls("item").h(10))
                       .child(div().id("i2").cls("item current").h(10).selected())
                       .child(div().id("i3").cls("item").h(10).disabled())
                       .child(div().id("i4").cls("item").h(10)))
            .child(div().id("side").type("panel")
                       .child(div().id("b1").type("button").cls("primary large").h(20).checked().focusable())
                       .child(div().id("deep").child(div().id("deeper").cls("item"))))
            .child(text("hello").id("t"));
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.stylesheet", "", argc, argv);

    FnView v([](BuildContext&) { return tree(); }, ViewOptions{ 200, 300, 0, 0, false, 1.0f });
    HeadlessHost host(v, 0, 1.0f);

    // A rule `selector { margin-top: 7 }` in the View's sheet alone: which of `ids` it reaches.
    // FIX-UI-D (REVIEW-F #7): `paint` sets a background instead, for the :hover rows: a margin under :hover moves the
    // hovered boxes from under the pointer, and the View now hit-tests the hover again after such a layout.
    const auto reaches = [&](const char* selector, std::initializer_list<const char*> ids, bool paint = false)
    {
        const Col mark{ 1, 2, 3, 255 };
        v.styleSheet().clear();
        if (paint)
            v.styleSheet().rule(selector).bg(mark);
        else
            v.styleSheet().rule(selector).mt(7);
        host.tick(1);
        const char* all[] = { "root", "list", "i1", "i2", "i3", "i4", "side", "b1", "deep", "deeper", "t" };
        for (const char* id : all)
        {
            bool want = false;
            for (const char* w : ids)
                want = want || std::string(w) == id;
            const Col bg = v.computedStyle(id)->visual.background;
            const bool got = paint ? (bg.r == mark.r && bg.g == mark.g && bg.b == mark.b && bg.a == mark.a)
                                   : v.computedStyle(id)->layout.margin.top == Length(7);
            if (got != want)
            {
                std::printf("NOTE     %s: %s %s\n", selector, id, got ? "matched, not expected" : "expected, not matched");
                return false;
            }
        }
        return true;
    };

    P.eq("sel.universal", reaches("*", { "root", "list", "i1", "i2", "i3", "i4", "side", "b1", "deep", "deeper", "t" }), 1);
    P.eq("sel.type_div", reaches("div", { "root", "list", "i1", "i2", "i3", "i4", "deep", "deeper" }), 1);
    P.eq("sel.type_text", reaches("text", { "t" }), 1);
    P.eq("sel.custom_type", reaches("panel", { "side" }), 1);
    P.eq("sel.id", reaches("#i3", { "i3" }), 1);
    P.eq("sel.class", reaches(".item", { "i1", "i2", "i3", "i4", "deeper" }), 1);
    P.eq("sel.compound", reaches("button.primary.large", { "b1" }), 1);
    P.eq("sel.compound_miss", reaches("button.primary.small", {}), 1);
    P.eq("sel.compound_id_class", reaches(".item#i2.current", { "i2" }), 1);
    P.eq("sel.descendant", reaches("#side .item", { "deeper" }), 1);
    P.eq("sel.child", reaches("#side > .item", {}), 1);
    P.eq("sel.child_hit", reaches(".list > .item", { "i1", "i2", "i3", "i4" }), 1);
    P.eq("sel.mixed", reaches("#root > panel div > .item", { "deeper" }), 1);
    P.eq("sel.list", reaches("#i1, #t,button", { "i1", "t", "b1" }), 1);
    P.eq("sel.first_child", reaches(".item:first-child", { "i1", "deeper" }), 1);
    P.eq("sel.last_child", reaches(".list > :last-child", { "i4" }), 1);
    P.eq("sel.nth_odd", reaches(".item:nth-child(odd)", { "i1", "i3", "deeper" }), 1);
    P.eq("sel.nth_even", reaches(".item:nth-child(even)", { "i2", "i4" }), 1);
    P.eq("sel.nth_n", reaches(".list > :nth-child(3)", { "i3" }), 1);
    P.eq("sel.nth_anb", reaches(".list > :nth-child(3n+1)", { "i1", "i4" }), 1);
    P.eq("sel.nth_neg", reaches(".list > :nth-child(-n + 2)", { "i1", "i2" }), 1);
    P.eq("sel.disabled", reaches(":disabled", { "i3" }), 1);
    P.eq("sel.checked", reaches("button:checked", { "b1" }), 1);
    P.eq("sel.selected", reaches(".item:selected", { "i2" }), 1);
    P.eq("sel.focus_none", reaches(":focus", {}), 1);
    v.focus("b1");
    P.eq("sel.focus", reaches(":focus", { "b1" }), 1);
    P.eq("sel.focus_visible_not_from_code", reaches(":focus-visible", {}), 1);
    host.keys("tab");                                // b1 is the only stop: Tab keeps it, now from the keyboard
    P.eq("sel.focus_visible", reaches("#b1:focus-visible", { "b1" }), 1);
    v.blur();
    host.move(5, 5);
    P.eq("sel.hover_chain", reaches("div:hover", { "root", "list", "i1" }, true), 1);
    P.eq("sel.hover_descendant", reaches(".list:hover .item", { "i1", "i2", "i3", "i4" }, true), 1);
    v.styleSheet().clear();                          // the rules above moved the items: back to the plain layout
    host.tick(1);
    host.press(5, 15);
    P.eq("sel.active", reaches(".item:active", { "i2" }), 1);
    host.release();
    host.move(199, 299);

    // ---- specificity and order ----------------------------------------------------------------------------------
    {
        StyleSheet& s = v.styleSheet();
        s.clear();
        s.rule("#i1").w(30);
        s.rule(".item").w(10);
        s.rule("div.item").w(20);
        s.rule(".item").mt(1);
        s.rule(".item").mt(2);                        // later wins at equal specificity
        s.rule(".list .item").mt(3);                  // more classes
        s.rule("#i2").mt(4);
        s.rule(".item").mt(5);                        // later, lower: loses to the earlier, higher
        host.tick(1);
        P.eq("spec.id_beats_class", v.computedStyle("i1")->layout.width == Length(30), 1);
        P.eq("spec.type_adds", v.computedStyle("i3")->layout.width == Length(20), 1);
        P.eq("spec.classes_count", v.computedStyle("i1")->layout.margin.top == Length(3), 1);
        P.eq("spec.id_mt", v.computedStyle("i2")->layout.margin.top == Length(4), 1);
        P.eq("spec.order", v.computedStyle("deeper")->layout.margin.top == Length(5), 1);
        s.clear();
    }

    // ---- layers and inheritance ------------------------------------------------------------------------------------
    {
        FnView w([](BuildContext&)
                 {
                     return div().id("r").child(div().id("x").cls("c").h(10).ml(9).hover([](Style& st) { st.mr(8); }))
                         .child(div().id("y").cls("c"));
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        StyleSheet::defaults().rule(".c").mt(1).mb(1).ml(1).mr(1).pt(1);
        StyleSheet::global().rule(".c").mt(2).mb(2).ml(2).mr(2);
        w.styleSheet().rule(".c").mt(3).ml(3).mr(3);
        w.styleSheet().rule("#r").textColor(Col{ 1, 2, 3, 255 }).textSize(17);
        HeadlessHost h(w, 0, 1.0f);
        const Style& x = *w.computedStyle("x");
        P.eq("layer.defaults", x.layout.padding.top == Length(1), 1);
        P.eq("layer.global_over_defaults", x.layout.margin.bottom == Length(2), 1);
        P.eq("layer.view_over_global", x.layout.margin.top == Length(3), 1);
        P.eq("layer.inline_over_view", x.layout.margin.left == Length(9), 1);
        P.eq("layer.inherited", x.text.color.b == 3 && x.text.fontSize == 17.0f, 1);
        h.move(15, 5);
        P.eq("layer.refinement_over_inline", w.computedStyle("x")->layout.margin.right == Length(8), 1);
        P.eq("layer.y_unrefined", w.computedStyle("y")->layout.margin.right == Length(3), 1);
        StyleSheet::defaults().clear();
        StyleSheet::global().clear();
    }

    // ---- tokens -------------------------------------------------------------------------------------------------
    {
        FnView w([](BuildContext&) { return div().child(div().id("btn").cls("btn")).child(div().id("acc").cls("acc")); },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        StyleSheet::global().set("brand", Col{ 10, 20, 30, 255 }).set("pad", 6.0f).set("wide", pct(50));
        StyleSheet::global().rule(".btn", [](Style& s, const Tokens& t)
                                  { s.bg(t.color("brand")).p(t.number("pad")).w(t.length("wide")); });
        StyleSheet::global().rule(".acc", [](Style& s, const Tokens& t) { s.bg(t.color("accent")); });
        HeadlessHost h(w, 0, 1.0f);
        P.eq("tokens.color", w.computedStyle("btn")->visual.background.g, 20);
        P.eq("tokens.number", w.computedStyle("btn")->layout.padding.left == Length(6), 1);
        P.eq("tokens.length", w.computedStyle("btn")->layout.width == pct(50), 1);
        P.eq("tokens.theme_accent", w.computedStyle("acc")->visual.background.r, funkgui::Theme::graphite().accent.r);
        const uint64_t r0 = StyleSheet::global().revision();
        const int builds = w.builds;
        StyleSheet::global().set("brand", Col{ 99, 20, 30, 255 });
        P.eq("tokens.revision_moves", StyleSheet::global().revision() != r0, 1);
        h.tick(1);
        P.eq("tokens.restyled", w.computedStyle("btn")->visual.background.r, 99);
        P.eq("tokens.restyle_rebuilds_once", w.builds, builds + 1);
        w.styleSheet().set("brand", Col{ 55, 20, 30, 255 });
        h.tick(1);
        P.eq("tokens.view_overrides_global", w.computedStyle("btn")->visual.background.r, 55);
        Tokens swap;
        swap.set("brand", Col{ 77, 0, 0, 255 });
        w.styleSheet().setTokens(swap);
        h.tick(1);
        P.eq("tokens.swap_set", w.computedStyle("btn")->visual.background.r, 77);
        P.eq("tokens.fallback", Tokens().color("none", Col{ 4, 5, 6, 7 }).a == 7 && Tokens().number("x", 2.5f) == 2.5f, 1);
        // a rule edited through its reference
        Rule& r = StyleSheet::global().rule("#btn");
        h.tick(1);
        const uint64_t r1 = StyleSheet::global().revision();
        r.mt(13);
        P.eq("rule.edit_moves_revision", StyleSheet::global().revision() != r1, 1);
        h.tick(1);
        P.eq("rule.edit_applies", w.computedStyle("btn")->layout.margin.top == Length(13), 1);
        StyleSheet::global().clear();
    }

    // ---- malformed selectors --------------------------------------------------------------------------------------
    {
        StyleSheet s;
        const char* bad[] = { "", "  ", "..a", "#", ".", ":unknown", "a >", "> a", "a + b", "a ~ b", "::before",
                              ":nth-child(x)", ":nth-child(2", "a,", ",a", "a b,,c", "[x]", "a!", ":nth-child()" };
        int invalid = 0;
        for (const char* b : bad)
            invalid += s.rule(b).mt(1).valid() ? 0 : 1;
        P.eq("bad.all_invalid", invalid, static_cast<int64_t>(sizeof bad / sizeof bad[0]));
        P.eq("bad.reported", static_cast<int64_t>(s.errors().size()), static_cast<int64_t>(sizeof bad / sizeof bad[0]));
        P.eq("bad.kept_as_rules", static_cast<int64_t>(s.size()), static_cast<int64_t>(sizeof bad / sizeof bad[0]));
        std::printf("NOTE     e.g. %s\n", s.errors().empty() ? "" : s.errors()[2].c_str());
        P.eq("good.after_bad", s.rule("a > b.c:hover, *").valid(), 1);
        v.setStyleSheet(std::move(s));
        host.tick(1);
        P.eq("bad.inert", v.computedStyle("i1")->layout.margin.top == Length(0), 1);
    }

    // ---- performance: 5,000 elements x 200 rules ---------------------------------------------------------------------
    {
        StyleSheet& g = StyleSheet::global();
        for (int i = 0; i < 200; ++i)
        {
            const std::string n = std::to_string(i);
            switch (i % 4)
            {
                case 0: g.rule(".c" + n).mt(static_cast<float>(i % 7)); break;
                case 1: g.rule(".row .c" + n + ":hover").bg(Col{ 1, 2, 3, 255 }); break;
                case 2: g.rule("#e" + n + ", .k" + n).pl(2); break;
                default: g.rule("div.c" + n + ":nth-child(odd) > .c" + std::to_string(i - 1)).mb(1); break;
            }
        }
        FnView w([](BuildContext&)
                 {
                     auto root = div().sizeFull();
                     for (int r = 0; r < 500; ++r)
                     {
                         auto row = div().cls("row c" + std::to_string(r % 200));
                         for (int c = 0; c < 9; ++c)
                             row.child(div().cls("c" + std::to_string((r * 9 + c) % 200) + " k" + std::to_string(c)));
                         root.child(std::move(row));
                     }
                     return root;
                 },
                 ViewOptions{ 400, 400, 0, 0, false, 1.0f });
        HeadlessHost h(w, 0, 1.0f);
        const auto t0 = std::chrono::steady_clock::now();
        const int rounds = 5;
        for (int i = 0; i < rounds; ++i)
        {
            h.move(5.0f + static_cast<float>(i), 5.0f);  // a hover change: restyle, no rebuild
            w.invalidate();
            w.flush();
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / rounds;
        std::printf("NOTE     %u elements x 200 rules: rebuild + restyle + layout %.3f ms\n", w.stats().nodes, ms);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        P.note("perf_5000x200_ms", buf);
        P.ge("perf.nodes", static_cast<double>(w.stats().nodes), 5000.0);
        P.le("perf.generous_ms", ms, 500.0);
        g.clear();
    }

    return P.finish();
}

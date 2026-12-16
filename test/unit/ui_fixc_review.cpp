// FUNKGUI_TEST name=fg.ui.fixc.review timeout=300 gpu=0
//
// fg.ui.fixc.review (FIX-UI-C): the REVIEW-C findings in the components, overlays and transitions, one block each,
// built from the reviewer's reproducers (/scratchpad/review-c/r1.cpp, r4.cpp, r3.cpp, enumrg.cpp) and turned into spec
// rows: #2 an overlay anchored inside another overlay; #3 a press in a nested popover; #4 springs (damping 0, large
// damping and stiffness, the lifetime cap); #5 disabled inherited by descendants; #6 a long single line in textInput
// (painted from its visible part, delta undo); #7 virtualList at 10^7 and INT_MAX rows; #8 out-of-range indices; #10
// radioGroup<E> with a lambda; #12 the slider's wheel; #13 the password field; #14 a delayed transition at idle rate;
// and the smaller traps (select's a11y showMenu, a stale menu answer, paste filtering, overlays in the Tab order,
// animate() unseen). Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/widgets/Scroll.h>

#include <chrono>
#include <cstdio>
#include <climits>
#include <cmath>
#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::A11yItem;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    Rect centreOf(const View& v, std::string_view id)
    {
        const Rect b = v.bounds(id);
        return { b.centreX(), b.centreY(), 0, 0 };
    }

    const A11yItem* item(const std::vector<A11yItem>& items, std::string_view title)
    {
        for (const A11yItem& it : items)
            if (it.title == title)
                return &it;
        return nullptr;
    }

    enum class Mode { a, b, c };

    // #10: this compiles only with the deduction fix (REVIEW-C enumrg.cpp)
    Element modeGroup(BuildContext& cx, Mode m, Mode& out)
    {
        return radioGroup(cx, "mode", m, { { Mode::a, "A" }, { Mode::b, "B" }, { Mode::c, "C" } },
                          [&out](Mode x) { out = x; });
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fixc.review", "", argc, argv);

    // ---- #2: an overlay anchored to an element inside another overlay ---------------------------------------------
    for (int order = 0; order < 2; ++order)
    {
        FnView v([&](BuildContext& cx)
                 {
                     // order 1 calls the popover before the dialog that holds its anchor (dependency order)
                     if (order == 1)
                         popover(cx, "help", div().id("pop").w(80).h(30), [] {});
                     dialog(cx, "dlg", "Title", div().child(button("Help").id("help").tooltip("Tip text")),
                            button("OK").id("ok"), [] {});
                     if (order == 0)
                         popover(cx, "help", div().id("pop").w(80).h(30), [] {});
                     return div().sizeFull();
                 },
                 ViewOptions{ 600, 400, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(200);
        const Rect h = v.bounds("help"), p = v.bounds("pop");
        const std::string k = order == 0 ? "anchor.in_overlay" : "anchor.in_later_overlay";
        P.eq(k + ".help_centred", h.x > 100.0f && h.y > 100.0f, 1);
        // the content sits inside the popover's 1 px border and 12 px padding, the popover 6 px below its anchor (it
        // was at the view's top-left)
        P.in(k + ".popover_below", p.y - h.bottom(), 18.5, 20.5);
        P.in(k + ".popover_x", p.x - h.x, 12.5, 13.5);
        if (order == 0)
        {
            host.move(h.centreX(), h.centreY());
            host.tick(60);
            host.settle(100);
            const auto items = host.accessibility();
            const A11yItem* tip = item(items, "Tip text");
            P.eq("anchor.tooltip_shown", tip != nullptr, 1);
            P.in("anchor.tooltip_below_anchor", tip != nullptr ? tip->bounds.y - h.bottom() : -1.0f, 6.0, 12.0);
        }
    }

    // ---- #3: a press inside a nested popover ------------------------------------------------------------------------
    for (int order = 0; order < 2; ++order)
    {
        bool outer = true, inner = true;
        int outerDismiss = 0, innerDismiss = 0;
        FnView v([&](BuildContext& cx)
                 {
                     const auto outerPop = [&]
                     {
                         popover(cx, "btn", div().id("outerPop").w(160).h(80).child(button("Sub").id("sub")),
                                 [&] { ++outerDismiss; outer = false; });
                     };
                     const auto innerPop = [&]
                     {
                         popover(cx, "sub", div().id("innerPop").w(120).h(60).child(button("Pick").id("pick")),
                                 [&] { ++innerDismiss; inner = false; }, Placement::right);
                     };
                     if (order == 1 && outer && inner)
                         innerPop();                 // the nested one first: below its parent in the layers
                     if (outer)
                         outerPop();
                     if (order == 0 && outer && inner)
                         innerPop();
                     return div().p(10).child(button("Open").id("btn"));
                 },
                 ViewOptions{ 500, 400, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(100);
        const std::string k = order == 0 ? "nested" : "nested_reversed";
        const Rect pk = centreOf(v, "pick");
        P.eq(k + ".pick_placed", pk.x > 0.0f, 1);
        host.click(pk.x, pk.y);
        P.eq(k + ".press_in_inner_keeps_both", outerDismiss == 0 && innerDismiss == 0, 1);
        const Rect sb = centreOf(v, "outerPop");
        host.click(sb.x, sb.y + 30.0f);              // inside the outer one, outside the inner one
        P.eq(k + ".press_in_outer_closes_inner", outerDismiss == 0 && innerDismiss == 1, 1);
        host.click(450, 380);
        P.eq(k + ".press_outside_closes_outer", outerDismiss, 1);
    }

    // ---- #4: springs -------------------------------------------------------------------------------------------------
    {
        struct Case { const char* name; float k, c; };
        const Case cases[] = { { "damping0", 170.0f, 0.0f }, { "damping600", 170.0f, 600.0f },
                               { "stiff1e6", 1e6f, 26.0f }, { "stiff_inf", INFINITY, 26.0f },
                               { "damping_nan", 170.0f, NAN }, { "both_huge", 1e30f, 1e30f },
                               { "underdamped", 170.0f, 0.5f } };
        for (const Case& cs : cases)
        {
            float target = 0.0f, shown = 0.0f, worst = 0.0f;
            bool finite = true;
            FnView v([&](BuildContext& cx)
                     {
                         shown = cx.spring("s", target, cs.k, cs.c);
                         finite = finite && std::isfinite(shown);
                         worst = std::max(worst, std::fabs(shown));
                         return div().w(10).h(10);
                     },
                     ViewOptions{ 100, 100, 0, 0, false, 1.0f });
            HeadlessHost host(v, 0, 1.0f);
            target = 100.0f;
            v.invalidate();
            host.tick(1);
            const int frames = host.settle(3000);
            const std::string k = std::string("spring.") + cs.name;
            P.eq(k + ".settles", frames < 3000 && !v.wantsFullRate(), 1);
            P.eq(k + ".finite", finite, 1);
            P.near(k + ".lands", shown, 100.0, 1e-3);
            P.le(k + ".bounded", worst, 200.0);
            if (cs.c == 0.0f)
                P.le(k + ".snaps", frames, 2);       // damping 0 never settles: it lands at once
            if (cs.c == 0.5f)
                P.le(k + ".lifetime_cap", frames, 20 * 60 + 2);   // a light spring stops by the 20 s cap
        }
    }

    // ---- #5: disabled inherited ---------------------------------------------------------------------------------------
    {
        int choice = 0, tab = 0, inner = 0;
        bool sawDisabled = false;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(radioGroup(cx, "rg", choice, { "Low", "Mid", "High" }, [&](int i) { choice = i; })
                                    .disabled())
                         .child(tabs(cx, "tb", tab, { "A", "B" }, [&](int i) { tab = i; }, label("panel")).disabled())
                         .child(div().id("box").disabled().onWheel([&](const MouseWheelEvent& e) { sawDisabled = e.disabled; })
                                    .child(button("Inner").id("inner").onClick([&] { ++inner; })))
                         .child(button("After").id("after"));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        Rect r = centreOf(v, "rg/2");
        host.click(r.x, r.y);
        Rect t = centreOf(v, "tb/1");
        host.click(t.x, t.y);
        Rect in = centreOf(v, "inner");
        host.click(in.x, in.y);
        P.eq("disabled.radio_no_click", choice, 0);
        P.eq("disabled.tab_no_click", tab, 0);
        P.eq("disabled.inner_button_no_click", inner, 0);
        P.eq("disabled.no_focus_on_press", v.isFocused("rg/2") || v.isFocused("tb/1") || v.isFocused("inner"), 0);
        host.keys("tab");
        P.eq("disabled.tab_skips_to_after", v.isFocused("after"), 1);
        P.near("disabled.matches_disabled", v.computedStyle("rg/1")->visual.opacity, 0.45, 1e-6);
        P.near("disabled.tab_matches_disabled", v.computedStyle("tb/0")->visual.opacity, 0.45, 1e-6);
        const auto items = host.accessibility();
        const A11yItem* mid = item(items, "Mid");
        const A11yItem* innerItem = item(items, "Inner");
        P.eq("disabled.a11y_radio", mid != nullptr && !mid->enabled, 1);
        P.eq("disabled.a11y_inner", innerItem != nullptr && !innerItem->enabled, 1);
        host.wheel(in.x, in.y, 0.2f);
        P.eq("disabled.event_flag_inherited", sawDisabled, 1);
        v.focus("inner");
        host.keys("return");
        P.eq("disabled.focus_command_no_keys", inner, 0);
    }

    // ---- #6: a long single line -----------------------------------------------------------------------------------
    {
        std::string value;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(textInput(cx, "t", value, [&](const std::string& s) { value = s; }).w(200));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        const Rect b = v.bounds("t");
        host.click(b.centreX(), b.centreY());
        const size_t n = 1000000;
        host.setClipboard(std::string(n, 'a'));
        host.keys("ctrl+v");
        P.eq("long.pasted", value.size(), n);
        host.draw();
        const auto t0 = std::chrono::steady_clock::now();
        const funkgui::PrimList& l = host.draw();
        const auto t1 = std::chrono::steady_clock::now();
        const int glyphs = uitest::textPrims(l);
        P.in("long.glyphs_in_view_only", glyphs, 10, 120);   // a 200 px field shows a few dozen (was 10^6 recorded)
        const double drawMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::printf("NOTE     a draw at 10^6 bytes: %.3f ms, %d glyphs\n", drawMs, glyphs);
        P.le("long.draw_generous_ms", drawMs, 30.0);        // was 92.6 ms (REVIEW-C r3.cpp); measured well under 1
        // undo as deltas: 100 non-coalesced edits, then undo back to the paste, then before it
        for (int i = 0; i < 40; ++i)
            host.keys(i % 2 ? "left,b" : "backspace");
        P.eq("long.edited", value.size(), n - 20 + 20);
        host.keys("left,b");
        const std::string afterB = value;
        host.keys("ctrl+z");
        P.eq("long.undo_one", value.size() + 1 == afterB.size(), 1);
        int undos = 0;
        while (value != std::string(n, 'a') && undos < 100)
        {
            host.keys("ctrl+z");
            ++undos;
        }
        P.eq("long.undo_to_paste", value == std::string(n, 'a') && undos == 40, 1);
        host.keys("ctrl+z");
        P.eq("long.undo_paste", value.empty(), 1);
        host.keys("ctrl+shift+z");
        P.eq("long.redo_paste", value.size(), n);
        // the caret blink repaints without rebuilding
        host.move(299, 99);
        host.settle(100, 1.0f / 64.0f);
        const uint64_t builds = v.stats().builds;
        for (int i = 0; i < 64; ++i)
        {
            host.tick(1, 1.0f / 64.0f);
            if (v.needsDraw())
                host.draw();
        }
        P.eq("long.blink_no_rebuild", v.stats().builds, builds);
    }

    // ---- #7: virtualList at 10^7 and INT_MAX rows ------------------------------------------------------------------
    for (int count : { 10000000, INT_MAX })
    {
        FnView v([&](BuildContext& cx)
                 {
                     return div().sizeFull().child(virtualList(cx, "vl", count, 24.0f,
                                                               [](int i) { return div().id("row" + std::to_string(i)); })
                                                       .flex1());
                 },
                 ViewOptions{ 300, 400, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const std::string k = count == INT_MAX ? "vlist.intmax" : "vlist.1e7";
        for (float frac : { 0.37f, 1.0f })
        {
            const float room = static_cast<float>(kVirtualListMaxPx) - v.bounds("vl").h;
            v.scrollTo("vl", 0, frac * room);
            host.tick(2);
            const std::string kk = k + (frac < 1.0f ? ".middle" : ".end");
            // the rows built are around the list's position: find the first by its id near where it should be
            const Rect vb = v.bounds("vl");
            // where the list maps its scroll offset: offset * (rows' span / the offset's range)
            const double span = static_cast<double>(count) * 24.0 - vb.h, roomD = kVirtualListMaxPx - vb.h;
            const double expect = static_cast<double>(v.scrollOffset("vl").y) * span / roomD / 24.0;
            const int guess = static_cast<int>(std::min(expect, static_cast<double>(count - 1)));
            long long lo = -1;
            for (long long i = std::max(0, guess - 40); i <= static_cast<long long>(guess) + 40 && i < count; ++i)
                if (v.bounds("row" + std::to_string(i)).h > 0.0f)
                {
                    lo = i;
                    break;
                }
            const long long firstShown = lo;
            P.eq(kk + ".rows_built", firstShown >= 0, 1);
            bool exact = firstShown >= 0;
            int checked = 0;
            for (long long i = firstShown; exact && i >= 0 && i + 1 < count && checked < 20; ++i, ++checked)
            {
                const Rect a = v.bounds("row" + std::to_string(i)), c = v.bounds("row" + std::to_string(i + 1));
                if (c.h <= 0.0f)
                    break;
                exact = a.h == 24.0f && c.h == 24.0f && c.y - a.y == 24.0f;
            }
            P.eq(kk + ".rows_exact", exact && checked >= 10, 1);
            // a row is at the top edge of the viewport (no gap above the rows in view)
            bool covered = false;
            for (long long i = firstShown; i >= 0 && i < firstShown + 40 && i < count; ++i)
            {
                const Rect a = v.bounds("row" + std::to_string(i));
                if (a.h > 0.0f && a.y <= vb.y + 0.01f && a.bottom() > vb.y)
                    covered = true;
            }
            P.eq(kk + ".top_covered", covered, 1);
            if (frac == 1.0f)
            {
                const Rect last = v.bounds("row" + std::to_string(count - 1));
                P.near(kk + ".last_row_at_bottom", last.bottom(), vb.bottom(), 0.51);
            }
        }
        // the wheel moves the rows by its usual distance (3 rows a notch), not by the scaled offset
        v.scrollTo("vl", 0, 0.5f * (static_cast<float>(kVirtualListMaxPx) - v.bounds("vl").h));
        host.tick(2);
        const Rect vb = v.bounds("vl");
        // find the row at the top edge before and after one notch
        const auto rowAtTop = [&](int around) -> int
        {
            for (long long i = std::max(0, around - 60); i < static_cast<long long>(around) + 60 && i < count; ++i)
            {
                const Rect a = v.bounds("row" + std::to_string(i));
                if (a.h > 0.0f && a.y <= vb.y + 0.01f && a.bottom() > vb.y + 0.01f)
                    return static_cast<int>(i);
            }
            return -1;
        };
        const double mid = static_cast<double>(v.scrollOffset("vl").y) * (static_cast<double>(count) * 24.0 - vb.h)
                         / (kVirtualListMaxPx - vb.h) / 24.0;
        const int before = rowAtTop(static_cast<int>(mid));
        host.wheel(vb.centreX(), vb.centreY(), -funkgui::scroll::kWheelNotch);
        host.tick(1);
        const int after = rowAtTop(before);
        P.eq(k + ".wheel_three_rows", after - before, 3);
    }

    // ---- #8: out-of-range indices ----------------------------------------------------------------------------------
    {
        std::vector<int> got;
        int none = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(radioGroup(cx, "rg", 7, { "A", "B", "C" }, [&](int i) { got.push_back(i); }))
                         .child(tabs(cx, "tb", 7, { "A", "B", "C" }, [&](int i) { got.push_back(100 + i); }, div()))
                         .child(select(cx, 7, { "A", "B", "C" }, [&](int i) { got.push_back(200 + i); }).id("sel"))
                         .child(radioGroup(cx, "empty", 0, {}, [&](int) { ++none; }).id("empty").focusable());
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        v.focus("rg/0");
        host.tick(1);
        host.keys("up");
        v.focus("tb/0");
        host.tick(1);
        host.keys("left");
        v.focus("sel");
        host.tick(1);
        host.keys("up");
        v.focus("empty");
        host.tick(1);
        host.keys("up,down");
        P.eq("range.callbacks", got.size(), 3);
        P.eq("range.in_range", got.size() == 3 && got[0] == 2 && got[1] == 102 && got[2] == 202, 1);
        P.eq("range.zero_options_silent", none, 0);
    }

    // ---- #10: radioGroup<E> with a lambda ---------------------------------------------------------------------------
    {
        Mode m = Mode::a, out = Mode::a;
        FnView v([&](BuildContext& cx) { return div().p(10).child(modeGroup(cx, m, out)); },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        v.focus("mode/0");
        host.tick(1);
        host.keys("down");
        P.eq("enum.lambda_callback", static_cast<int>(out), static_cast<int>(Mode::b));
    }

    // ---- #12: the slider's wheel ----------------------------------------------------------------------------------
    {
        float val = 0.5f;
        int calls = 0;
        FnView v([&](BuildContext&)
                 {
                     return div().p(10).child(slider(val, [&](float x) { val = x; ++calls; }).id("s").w(200));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect b = v.bounds("s");
        for (int i = 0; i < 30; ++i)
            host.wheel(b.centreX(), b.centreY(), 0.02f, true);   // one small trackpad swipe
        // 30 x 0.02 = 0.6 units = 3.07 notches (scroll::kWheelNotch): three steps of 1/100 (was 0.50 -> 0.80)
        P.near("wheel.smooth_sums", val, 0.53, 1e-4);
        P.eq("wheel.smooth_calls", calls, 3);
        host.wheel(b.centreX(), b.centreY(), -funkgui::scroll::kWheelNotch, false);
        P.near("wheel.notch_one_step", val, 0.52, 1e-4);
        host.wheel(b.centreX(), b.centreY(), -0.01f, false);   // a tiny notched delta still steps once
        P.near("wheel.notch_at_least_one", val, 0.51, 1e-4);
    }

    // ---- #13: the password field ------------------------------------------------------------------------------------
    {
        std::string val = "ab cd";
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(textInput(cx, "pw", val, [&](const std::string& s) { val = s; },
                                                        TextInputOptions{ {}, true, 0, {}, "Password" }).w(200));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        const Rect f = v.bounds("pw/field");
        host.click(f.x + 2, f.centreY());
        funkgui::TextComposition comp;
        comp.text = "ka";
        v.textComposition(comp);
        host.tick(1);
        const funkgui::PrimList& l = host.draw();
        int glyphs = 0;
        bool allBullets = true;
        float u = -1.0f, vv = -1.0f;
        for (const funkgui::Prim& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 1)
            {
                ++glyphs;
                if (u < 0.0f)
                {
                    u = p.d0[0];
                    vv = p.d0[1];
                }
                // one glyph (a clip at the field's edge may trim a quad's uv by a fraction of a texel)
                allBullets = allBullets && std::fabs(p.d0[0] - u) < 0.002f && p.d0[1] == vv;
            }
        P.eq("password.composition_glyphs", glyphs, 7);   // 5 + 2
        P.eq("password.composition_masked", allBullets, 1);
        comp.text.clear();
        v.textComposition(comp);
        host.tick(1);
        host.doubleClick(f.x + 2, f.centreY());
        host.keys("x");
        P.eq("password.double_click_selects_all", val == "x", 1);
        host.keys("ctrl+a,ctrl+c,ctrl+x");
        P.eq("password.no_copy_cut", host.log.lastCopy.empty() && val == "x", 1);
        const auto items = host.accessibility();
        const A11yItem* pi = item(items, "Password");
        P.eq("password.a11y_value_masked", pi != nullptr && pi->value.empty(), 1);
    }

    // ---- #14: a delayed transition at idle rate ----------------------------------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().p(10).child(div().id("d").w(50).h(50).bg(funkgui::Col{ 0, 0, 0, 255 })
                                                  .transition(0.2f, Easing::linear, 1.0f)
                                                  .hover([](Style& s) { s.bg(funkgui::Col{ 255, 0, 0, 255 }); }));
                 },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.move(30, 30);
        P.eq("delay.sleeps_without_full_rate", v.wantsFullRate(), 0);
        host.tick(6, 1.0f / 12.0f);                  // the host's idle ticks through half the delay
        P.eq("delay.still_waiting", v.wantsFullRate() == false && v.computedStyle("d")->visual.background.r == 0, 1);
        host.tick(7, 1.0f / 12.0f);                  // past the delay: it moves, at full rate
        P.eq("delay.moves_at_full_rate", v.wantsFullRate(), 1);
        const int frames = host.settle(200);
        P.le("delay.ends", frames, 20);
        P.eq("delay.end_value", v.computedStyle("d")->visual.background.r, 255);
    }

    // ---- smaller traps ------------------------------------------------------------------------------------------------
    {
        // select's a11y showMenu opens at its box; a menu answer outside the options shown is ignored
        int chosen = -1;
        std::vector<std::string> opts = { "One", "Two", "Three" };
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(20).child(select(cx, 0, opts, [&](int i) { chosen = i; }).id("sel").w(140));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect sb = v.bounds("sel");
        uint32_t selId = 0;
        for (const A11yItem& it : host.accessibility())
            if (it.role == funkgui::A11yRole::comboBox)
                selId = it.id;
        v.a11yAction(selId, funkgui::A11yAction::showMenu);
        const funkgui::MenuRequest* req = host.pendingMenu();
        P.eq("select.a11y_menu_shown", req != nullptr, 1);
        P.eq("select.a11y_menu_at_box", req != nullptr && uitest::same(req->anchor, sb), 1);
        opts = { "One" };                            // the list shrinks while the menu is open
        v.invalidate();
        host.tick(1);
        host.chooseMenuItem(3);
        P.eq("select.stale_answer_from_list_shown", chosen, 2);   // the index into the list the menu showed
    }
    {
        // paste filters what typing refuses
        std::string val;
        FnView v([&](BuildContext& cx)
                 { return div().p(10).child(textInput(cx, "t", val, [&](const std::string& s) { val = s; }).w(200)); },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        const Rect b = v.bounds("t");
        host.click(b.centreX(), b.centreY());
        host.setClipboard(std::string("a\x01" "b\x7f" "c\td\r\ne\x1b"));
        host.keys("ctrl+v");
        P.eq("paste.controls_filtered", val == "abc d e", 1);
    }
    {
        // an overlay's elements come right after its anchor in the Tab order
        FnView v([&](BuildContext& cx)
                 {
                     popover(cx, "anchor", div().child(button("In").id("in")), [] {});
                     return div().p(10).gap(8).flex()
                         .child(button("First").id("first"))
                         .child(button("Anchor").id("anchor"))
                         .child(button("Last").id("last"));
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(100);
        v.focus("anchor");
        host.tick(1);
        host.keys("tab");
        P.eq("taborder.overlay_after_anchor", v.isFocused("in"), 1);
        host.keys("tab");
        P.eq("taborder.then_the_rest", v.isFocused("last"), 1);
    }
    {
        // animate() asks for full rate only while it can be seen
        int where = 0;                               // 0 in view, 1 scrolled out, 2 opacity 0, 3 under an opaque cover
        FnView v([&](BuildContext& cx)
                 {
                     if (where == 3)
                         cx.overlay(div().id("cover").inset(0).bg(funkgui::Col{ 10, 10, 10, 255 }));
                     auto spinner = canvas([](Canvas&, const Rect&, const PaintInfo&) {}).id("spin").size(20).animate();
                     if (where == 2)
                         spinner.opacity(0.0f);
                     return div().id("sc").h(100).overflowScroll()
                         .child(div().h(where == 1 ? 400.0f : 0.0f).shrink0())
                         .child(std::move(spinner))
                         .child(div().h(400).shrink0());
                 },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        P.eq("animate.seen_full_rate", v.wantsFullRate(), 1);
        const char* names[] = { "", "animate.scrolled_out_idle", "animate.transparent_idle", "animate.covered_idle" };
        for (int w = 1; w <= 3; ++w)
        {
            where = w;
            v.invalidate();
            host.tick(2);
            P.eq(names[w], v.wantsFullRate(), 0);
        }
        where = 0;
        v.invalidate();
        host.tick(2);
        P.eq("animate.seen_again", v.wantsFullRate(), 1);
    }

    return P.finish();
}

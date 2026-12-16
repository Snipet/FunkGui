// FUNKGUI_TEST name=fg.ui.fixc.api timeout=120 gpu=0
//
// fg.ui.fixc.api (FIX-UI-C): what the example applications and the multi-line field asked of the UI layer. A View's
// default face that survives a token swap (ViewOptions::font, setDefaultFont); the derived component tokens readable
// (View::tokens(), ui::componentTokens); tabs() keeping every panel mounted; a blurred textInput hiding its selection;
// the textInput's caret and selection from the tokens; Element::a11yValueFn asked only by accessibility(); and
// Element::onTick (every tick while displayed, full rate, no rebuild of its own, dt unscaled). Spec rows only.

#include "ui_testkit.h"

#include <funkgui/core/Ease.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/ui/Components.h>

#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::A11yItem;
using funkgui::Col;
using funkgui::HeadlessHost;
using uitest::FnView;

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fixc.api", "", argc, argv);

    // ---- B2a #2: the default face survives a token swap ------------------------------------------------------------
    {
        FnView v([&](BuildContext&) { return div().p(10).child(label("Hello").id("t")); },
                 ViewOptions().size(200, 100).defaultFont(7));
        HeadlessHost host(v, 0, 1.0f);
        P.eq("font.option", v.computedStyle("t")->text.fontId, 7);
        v.styleSheet().set("font", 3.0f);            // the token, when set, wins
        host.tick(1);
        P.eq("font.token_wins", v.computedStyle("t")->text.fontId, 3);
        v.styleSheet().setTokens(Tokens{});         // a token swap that drops `font`
        v.styleSheet().set("accent", Col{ 1, 2, 3, 255 });
        host.tick(1);
        P.eq("font.survives_swap", v.computedStyle("t")->text.fontId, 7);
        v.setDefaultFont(9);
        host.tick(1);
        P.eq("font.set_default", v.computedStyle("t")->text.fontId == 9 && v.defaultFont() == 9, 1);
    }

    // ---- B2a #3: derived component tokens -----------------------------------------------------------------------------
    {
        FnView v([&](BuildContext&) { return div().child(button("B").id("b")); }, ViewOptions().size(200, 100));
        HeadlessHost host(v, 0, 1.0f);
        const Tokens& tk = v.tokens();
        const Col surface = tk.color("surface");
        P.eq("tokens.surface_readable", tk.has("surface") && surface.a == 255, 1);
        P.eq("tokens.surface_is_the_buttons", uitest::pack(v.computedStyle("b")->visual.background), uitest::pack(surface));
        P.eq("tokens.others", tk.has("border") && tk.has("onAccent") && tk.has("inputBg") && tk.has("popoverBg")
                                  && tk.has("scrim") && tk.has("caret") && tk.has("selection"), 1);
        Tokens base;
        base.set("ground", Col{ 250, 250, 250, 255 }).set("ink100", Col{ 0, 0, 0, 255 });
        base.set("ink16", Col{ 220, 220, 220, 255 }).set("ink32", Col{ 180, 180, 180, 255 });
        base.set("accent", Col{ 0, 100, 200, 255 });
        const Tokens d = componentTokens(base);
        P.eq("tokens.free_function", d.has("surface") && d.has("dangerHover") && !base.has("surface"), 1);
        P.eq("tokens.light_on_accent_white", uitest::pack(d.color("onAccent")), uitest::pack(Col{ 255, 255, 255, 255 }));
        base.set("surface", Col{ 1, 2, 3, 255 });
        P.eq("tokens.set_one_kept", uitest::pack(componentTokens(base).color("surface")),
             uitest::pack(Col{ 1, 2, 3, 255 }));
        // the application's own value feeds the ones derived from it (surfaceHover mixes surface)
        P.eq("tokens.derived_follow", uitest::pack(componentTokens(base).color("surfaceHover"))
                                          != uitest::pack(d.color("surfaceHover")), 1);
    }

    // ---- B2a #5: tabs() keeping every panel mounted -------------------------------------------------------------------
    for (int keep = 0; keep < 2; ++keep)
    {
        int active = 0;
        std::string a = "abc", b;
        FnView v([&](BuildContext& cx)
                 {
                     const auto pa = [&] { return textInput(cx, "fa", a, [&](const std::string& s) { a = s; }); };
                     const auto pb = [&] { return textInput(cx, "fb", b, [&](const std::string& s) { b = s; }); };
                     auto onChange = [&](int i) { active = i; };
                     if (keep == 1)
                     {
                         std::vector<Element> panels;
                         panels.push_back(pa());
                         panels.push_back(pb());
                         return div().p(10).child(tabs(cx, "tb", active, { "A", "B" }, onChange, std::move(panels)));
                     }
                     // one panel: only the active tab's content is built
                     return div().p(10).child(tabs(cx, "tb", active, { "A", "B" }, onChange, active == 0 ? pa() : pb()));
                 },
                 ViewOptions().size(300, 200));
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        const Rect f = v.bounds("fa");
        host.click(f.right() - 4, f.centreY());
        host.keys("d,e");                            // "abcde", two typed: one undo step
        const Rect t1 = v.bounds("tb/1");
        host.click(t1.centreX(), t1.centreY());
        P.eq(keep ? "tabs.kept.switched" : "tabs.single.switched", active, 1);
        P.eq(keep ? "tabs.kept.hidden_not_laid_out" : "tabs.single.gone", v.bounds("fa").w == 0.0f, 1);
        const Rect t0 = v.bounds("tb/0");
        host.click(t0.centreX(), t0.centreY());
        const Rect f2 = v.bounds("fa");
        host.click(f2.right() - 4, f2.centreY());
        host.keys("ctrl+z");
        // kept: the field's undo survived the switch (back to "abc"); one panel: its history went with it
        if (keep == 1)
            P.eq("tabs.kept.undo_survives", a == "abc", 1);
        else
            P.eq("tabs.single.undo_lost", a == "abcde", 1);
        P.eq(keep ? "tabs.kept.panels_in_tree" : "tabs.single.one_panel", v.computedStyle("fb") != nullptr, keep);
    }

    // ---- B2a #6 and B2b #5: the selection hides on blur; caret and selection from the tokens ---------------------------
    {
        const Col kCaret{ 200, 10, 20, 255 }, kSel{ 10, 200, 30, 255 };
        std::string val = "hello";
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(textInput(cx, "t", val, [&](const std::string& s) { val = s; }).w(200))
                         .child(button("Next").id("next"));
                 },
                 ViewOptions().size(300, 200));
        v.styleSheet().set("caret", kCaret).set("selection", kSel);
        HeadlessHost host(v, 0, 1.0f);
        v.focus("t");
        host.tick(1);
        host.keys("cmd+a");
        host.tick(1);
        const funkgui::PrimList& l = host.draw();
        P.eq("input.selection_token", uitest::rrects(l, kSel).size(), 1);
        host.keys("right");                          // the caret shows (its blink restarts at a move)
        host.tick(1);
        P.eq("input.caret_token", uitest::rrects(host.draw(), kCaret).size(), 1);
        host.keys("cmd+a,tab");
        host.tick(1);
        P.eq("input.blurred", v.isFocused("next"), 1);
        P.eq("input.blurred_selection_hidden", uitest::rrects(host.draw(), kSel).size(), 0);
        host.keys("shift+tab");                      // back: Tab selects it all and it shows
        host.tick(1);
        P.eq("input.refocused_selection_shown", uitest::rrects(host.draw(), kSel).size(), 1);
    }

    // ---- TEXTAREA: a copy-free a11y value ------------------------------------------------------------------------------
    {
        int asked = 0;
        std::string doc(100000, 'x');
        FnView v([&](BuildContext&)
                 {
                     return div().p(10).child(div().id("doc").role(funkgui::A11yRole::staticText).label("Doc").h(20)
                                                  .a11yValueFn([&] { ++asked; return doc; }));
                 },
                 ViewOptions().size(200, 100));
        HeadlessHost host(v, 0, 1.0f);
        for (int i = 0; i < 5; ++i)
        {
            v.invalidate();
            host.tick(1);
            host.draw();
        }
        P.eq("a11yfn.not_asked_by_builds", asked, 0);
        const auto items = host.accessibility();
        bool found = false;
        for (const A11yItem& it : items)
            found = found || (it.title == "Doc" && it.value.size() == doc.size());
        P.eq("a11yfn.value", found, 1);
        P.eq("a11yfn.asked_once", asked, 1);
    }

    // ---- TEXTAREA: the component tick hook --------------------------------------------------------------------------
    {
        bool on = true, off = false, asks = true;
        View* self = nullptr;
        int ticks = 0;
        float sum = 0.0f;
        FnView v([&](BuildContext&)
                 {
                     Element e = div().id("ticker").w(10).h(10).disabled(off);
                     if (on)
                         e.onTick([&](const TickEvent& t)
                                  {
                                      ++ticks;
                                      sum += t.dt;
                                      if (asks)
                                          self->requestFrame();
                                  });
                     return div().child(std::move(e));
                 },
                 ViewOptions().size(100, 100));
        self = &v;
        HeadlessHost host(v, 0, 1.0f);
        const uint64_t builds = v.stats().builds;
        host.tick(10, 0.01f);
        P.eq("tick.called_each_tick", ticks, 10);
        P.eq("tick.full_rate_when_asked", v.wantsFullRate(), 1);
        asks = false;
        host.tick(1, 0.01f);
        P.eq("tick.idle_rate_otherwise", v.wantsFullRate(), 0);
        asks = true;
        P.eq("tick.no_rebuild_of_its_own", v.stats().builds, builds);
        const float scale = funkgui::ease::timeScale();
        funkgui::ease::setTimeScale(0.0f);
        host.tick(5, 0.01f);
        funkgui::ease::setTimeScale(scale);
        P.near("tick.dt_unscaled", sum, 0.16, 1e-5);   // 16 ticks of 0.01 s, 5 of them at time scale 0
        off = true;
        v.invalidate();
        host.tick(1);
        const int t0 = ticks;
        host.tick(3);
        P.eq("tick.disabled_not_called", ticks, t0);
        P.eq("tick.disabled_idle", v.wantsFullRate(), 0);
        off = false;
        on = false;
        v.invalidate();
        host.tick(1);
        P.eq("tick.removed_idle", v.wantsFullRate(), 0);
    }

    return P.finish();
}

// FUNKGUI_TEST name=fg.ui.motion.restyle timeout=120 gpu=0
//
// fg.ui.motion.restyle (v0.29.0): a restyle while a transition moves, in the three cases ui/Transition.h documents.
// - lose.*        an element whose style had a transition and loses it in the rebuild that changes it stops at once at
//                 the new style, an appear() that runs included; and one whose transition went in an earlier rebuild
//                 that changed nothing watched (the record must know it has none now) switches the change at once
// - quiet.*       that earlier rebuild on an appearing element: the later change switches at once and the appear()
//                 keeps its own clock (an element with no transition of its own, by its style before the change)
// - reduced.*     funkgui::ease::timeScale() 0 while a transition moves: the next change lands at once
// - keep.*        with a transition of its own, whatever moved goes on moving from the value shown (unchanged rule)
// Spec rows only, with a fixed dt of 1/64 s; a rebuild (invalidate) takes effect at the end of the next tick.

#include "ui_testkit.h"

#include <funkgui/core/Ease.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <string>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr float kDt = 1.0f / 64.0f;
    constexpr Col kA{ 0, 0, 0, 255 }, kB{ 64, 0, 0, 255 }, kC{ 128, 0, 0, 255 }, kHover{ 255, 0, 0, 255 };

    struct Model
    {
        Col  bg = kA;
        bool transition = true;
        bool appear = false;
    };

    Element item(const Model& m)
    {
        Element e = div();
        e.id("e").absolute().left(10).top(10).w(40).h(20).bg(m.bg).hover([](Style& s) { s.bg(kHover); });
        if (m.appear)
            e.appear(0.5f, [](Style& s) { s.opacity(0.0f).translateX(-12.0f); }, Easing::linear);
        if (m.transition)
            e.transition(0.125f, Easing::linear);
        else
            e.transitionNone();
        Element root = div();
        root.sizeFull().child(std::move(e));
        return root;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.motion.restyle", "", argc, argv);
    const ViewOptions opts{ 100, 100, 0, 0, false, 1.0f };

    // ---- lose.after_quiet_rebuild: hover in and out, a rebuild that only drops the transition, then a new colour ----
    {
        Model m;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.settle(100, kDt);
        host.move(20, 20);                           // hover in: the bg moves toward kHover
        host.tick(4, kDt);
        host.move(90, 90);                           // hover out: moving back toward kA
        host.tick(1, kDt);
        P.eq("lose.after_quiet_rebuild.moving_before", v.wantsFullRate() ? 1 : 0, 1);
        m.transition = false;                        // the same bg: nothing watched changes
        v.invalidate();
        host.tick(1, kDt);
        m.bg = kC;                                   // now a change, with no transition
        v.invalidate();
        host.tick(1, kDt);
        P.eq("lose.after_quiet_rebuild.bg_at_once", v.computedStyle("e")->visual.background.r, kC.r);
        P.eq("lose.after_quiet_rebuild.still", v.wantsFullRate() ? 1 : 0, 0);
        host.tick(4, kDt);
        P.eq("lose.after_quiet_rebuild.stays", v.computedStyle("e")->visual.background.r, kC.r);
    }

    // ---- lose.same_rebuild: the transition goes in the rebuild that changes the colour ----------------------------
    {
        Model m;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.settle(100, kDt);
        host.move(20, 20);
        host.tick(2, kDt);
        P.eq("lose.same_rebuild.moving_before", v.computedStyle("e")->visual.background.r < kHover.r, 1);
        host.move(90, 90);
        host.tick(1, kDt);
        m.transition = false;
        m.bg = kB;
        v.invalidate();
        host.tick(1, kDt);
        P.eq("lose.same_rebuild.bg_at_once", v.computedStyle("e")->visual.background.r, kB.r);
        P.eq("lose.same_rebuild.still", v.wantsFullRate() ? 1 : 0, 0);
    }

    // ---- lose.appearing: an element with a transition appears; the rebuild that changes its colour drops the
    // transition: everything stops at once, the appear() too ---------------------------------------------------------
    {
        Model m;
        m.appear = true;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.tick(8, kDt);
        const float mid = v.computedStyle("e")->visual.opacity;
        P.eq("lose.appearing.mid_way", mid > 0.0f && mid < 1.0f, 1);
        m.transition = false;
        m.bg = kC;
        v.invalidate();
        host.tick(1, kDt);
        const Style& s = *v.computedStyle("e");
        P.eq("lose.appearing.bg_at_once", s.visual.background.r, kC.r);
        P.near("lose.appearing.opacity_lands", s.visual.opacity, 1.0, 0.0);
        P.near("lose.appearing.offset_lands", s.visual.translateX, 0.0, 0.0);
        P.eq("lose.appearing.still", v.wantsFullRate() ? 1 : 0, 0);
    }

    // ---- quiet.appearing: the transition is dropped by a rebuild that changes nothing watched; a later change is one
    // of an element with no transition of its own: the colour switches at once, the appear() keeps its own clock ----
    {
        Model m;
        m.appear = true;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.tick(8, kDt);
        m.transition = false;
        v.invalidate();
        host.tick(1, kDt);
        P.eq("quiet.appearing.keeps_appearing", v.computedStyle("e")->visual.opacity < 1.0f, 1);
        m.bg = kC;
        v.invalidate();
        host.tick(1, kDt);                           // 10 ticks of 32 for the 0.5 s appear
        const Style& s = *v.computedStyle("e");
        P.eq("quiet.appearing.bg_at_once", s.visual.background.r, kC.r);
        P.near("quiet.appearing.keeps_its_clock", s.visual.opacity, 10.0 / 32.0, 1e-6);
        P.eq("quiet.appearing.moving", v.wantsFullRate() ? 1 : 0, 1);
        host.settle(200, kDt);
        P.near("quiet.appearing.lands", v.computedStyle("e")->visual.opacity, 1.0, 0.0);
    }

    // ---- reduced: timeScale() 0 while a hover's transition moves; the next change lands at once -------------------
    {
        Model m;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.settle(100, kDt);
        host.move(20, 20);
        host.tick(2, kDt);
        P.eq("reduced.moving_before", v.wantsFullRate() ? 1 : 0, 1);
        funkgui::ease::setTimeScale(0.0f);
        host.move(90, 90);                           // a change under reduced motion
        host.tick(1, kDt);
        P.eq("reduced.bg_at_once", v.computedStyle("e")->visual.background.r, kA.r);
        P.eq("reduced.still", v.wantsFullRate() ? 1 : 0, 0);
        funkgui::ease::setTimeScale(1.0f);
    }

    // ---- keep: with its own transition, a change mid-way moves on from the value shown (the rule, unchanged) -------
    {
        Model m;
        FnView v([&](BuildContext&) { return item(m); }, opts);
        HeadlessHost host(v, 0, 1.0f);
        host.move(90, 90);
        host.settle(100, kDt);
        host.move(20, 20);
        host.tick(4, kDt);                           // half of 0.125 s: about half way to kHover
        const int shown = v.computedStyle("e")->visual.background.r;
        P.eq("keep.half_way", shown > 100 && shown < 160, 1);
        host.move(90, 90);
        host.tick(1, kDt);
        const int back = v.computedStyle("e")->visual.background.r;
        P.eq("keep.from_shown", back < shown && back > shown / 2, 1);
        P.eq("keep.moving", v.wantsFullRate() ? 1 : 0, 1);
        host.settle(100, kDt);
        P.eq("keep.lands", v.computedStyle("e")->visual.background.r, kA.r);
    }

    return P.finish();
}

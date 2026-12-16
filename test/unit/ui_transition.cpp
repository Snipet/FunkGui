// FUNKGUI_TEST name=fg.ui.transition timeout=120 gpu=0
//
// fg.ui.transition: ui/Transition.h through ui::View, with a fixed dt of 1/64 s so every value is exact. A paint
// transition's values at chosen frames (linear and eased), the settle count, interruption from the value shown, delay,
// full rate only while moving and idle afterwards, :hover through a sheet rule, a token swap and a theme swap, layout
// properties switching at once, translate (painted and hit where it is shown), the enter transition (appear), tweens and
// springs (values per frame, rebuilds while moving, exact landing, forgotten keys), ease::timeScale, and the easing
// curves. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/core/Ease.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <cmath>
#include <string>

namespace T = funkgui::test;
using funkgui::Col;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr float kDt = 1.0f / 64.0f;
    constexpr Col kA{ 0, 0, 0, 255 }, kB{ 128, 64, 255, 255 };

    // What Style::lerp gives an opaque colour pair at t (straight, rounded to the nearest 8-bit value).
    int mixed(int a, int b, float t) { return static_cast<int>(std::floor(static_cast<float>(a) + (b - a) * t + 0.5f)); }

    class ThemeHost final : public funkgui::HostServices
    {
    public:
        int idx = 0;
        void   setUnboundedDrag(bool) override {}
        void   showParamMenu(funkgui::ParamPort&, float, float) override {}
        void   nudgeFullRate() override {}
        double nowSeconds() const override { return 0.0; }
        void   beginBatch() override {}
        void   endBatch() override {}
        int    themeIndex() const override { return idx; }
    };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.transition", "", argc, argv);

    // ---- easing curves ------------------------------------------------------------------------------------------------
    {
        bool ends = true, monotonic = true;
        for (Easing e : { Easing::linear, Easing::ease, Easing::easeIn, Easing::easeOut, Easing::easeInOut })
        {
            ends = ends && easeValue(e, 0.0f) == 0.0f && easeValue(e, 1.0f) == 1.0f && easeValue(e, -1.0f) == 0.0f
                && easeValue(e, 2.0f) == 1.0f;
            float prev = 0.0f;
            for (int i = 1; i <= 64; ++i)
            {
                const float v = easeValue(e, static_cast<float>(i) / 64.0f);
                monotonic = monotonic && v >= prev;
                prev = v;
            }
        }
        P.eq("ease.ends", ends, 1);
        P.eq("ease.monotonic", monotonic, 1);
        P.near("ease.linear_mid", easeValue(Easing::linear, 0.5f), 0.5, 0.0);
        P.near("ease.in_out_mid", easeValue(Easing::easeInOut, 0.5f), 0.5, 1e-4);
        P.near("ease.ease_quarter", easeValue(Easing::ease, 0.25f), 0.4094, 2e-3);   // CSS's `ease` at 0.25
        P.eq("ease.in_slow_start", easeValue(Easing::easeIn, 0.25f) < 0.25f && easeValue(Easing::easeOut, 0.25f) > 0.25f, 1);
    }

    // ---- a paint transition: exact frames, settle, interruption, idle ---------------------------------------------
    {
        bool on = false;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().child(div().id("box").h(20).w(on ? 80 : 40).bg(on ? kB : kA)
                                                        .transition(0.125f, Easing::linear));
                 },
                 ViewOptions{ 200, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1, kDt);
        P.eq("paint.first_style_no_transition", v.wantsFullRate(), 0);
        on = true;
        v.invalidate();
        host.tick(1, kDt);                           // the rebuild starts it: this frame shows the start
        const auto bgR = [&] { return static_cast<int>(v.computedStyle("box")->visual.background.r); };
        const auto bgB = [&] { return static_cast<int>(v.computedStyle("box")->visual.background.b); };
        P.eq("paint.start", bgR(), 0);
        P.eq("paint.layout_at_once", v.bounds("box").w == 80.0f, 1);
        P.eq("paint.full_rate", v.wantsFullRate() && v.needsDraw(), 1);
        host.tick(4, kDt);
        P.eq("paint.frame4_r", bgR(), mixed(0, 128, 0.5f));
        P.eq("paint.frame4_b", bgB(), mixed(0, 255, 0.5f));
        host.tick(1, kDt);
        P.eq("paint.frame5_b", bgB(), mixed(0, 255, 5.0f / 8.0f));
        const int rest = host.settle(100, kDt);
        P.eq("paint.settle_frames", rest, 3);        // 8 frames in all
        P.eq("paint.end_exact", bgR() == 128 && bgB() == 255, 1);
        host.draw();
        host.tick(3, kDt);
        P.eq("paint.idle_after", v.wantsFullRate() || v.needsDraw(), 0);
        const uint64_t restyles = v.stats().restyles;
        host.tick(10, kDt);
        P.eq("paint.idle_no_restyle", static_cast<int>(v.stats().restyles - restyles), 0);

        // interruption: back to A at frame 4, from the colour shown then
        on = false;
        v.invalidate();
        host.tick(1, kDt);
        host.tick(4, kDt);
        const int mid = bgB();
        P.eq("interrupt.mid", mid, mixed(255, 0, 0.5f));
        on = true;
        v.invalidate();
        host.tick(1, kDt);                           // restarts from `mid`
        P.eq("interrupt.from_shown", bgB(), mid);
        host.tick(2, kDt);
        P.eq("interrupt.progress", bgB(), mixed(mid, 255, 0.25f));
        P.eq("interrupt.settle", host.settle(100, kDt), 6);
        P.eq("interrupt.end", bgB(), 255);
    }

    // ---- delay and an eased curve -----------------------------------------------------------------------------------
    {
        bool on = false;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().child(div().id("box").h(20).bg(on ? kB : kA)
                                                        .transition(0.125f, Easing::easeOut, 0.0625f));
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        on = true;
        v.invalidate();
        host.tick(1, kDt);
        host.tick(4, kDt);                           // the delay: 4 frames
        P.eq("delay.waits", v.computedStyle("box")->visual.background.b, 0);
        // FIX-UI-C (REVIEW-C #14): a delay is waited out at the host's idle rate (this row wanted full rate)
        P.eq("delay.idle_rate_meanwhile", v.wantsFullRate(), 0);
        host.tick(2, kDt);
        P.eq("delay.eased", v.computedStyle("box")->visual.background.b, mixed(0, 255, easeValue(Easing::easeOut, 0.25f)));
        P.eq("delay.settle", host.settle(100, kDt), 6);   // 4 delay + 8 run in all
    }

    // ---- :hover through a sheet rule; a token swap; a theme swap -----------------------------------------------------
    {
        StyleSheet::global().rule(".card").transition(0.125f, Easing::linear);
        StyleSheet::global().set("cardBg", kA);
        StyleSheet::global().rule(".card", [](Style& s, const Tokens& t) { s.bg(t.color("cardBg")); });
        StyleSheet::global().rule(".card:hover").bg(kB);
        FnView v([&](BuildContext&) { return div().sizeFull().child(div().id("c").cls("card").h(50)); },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1, kDt);
        const int builds = v.builds;
        host.move(10, 10);
        P.eq("hover.starts_at_a", v.computedStyle("c")->visual.background.b, 0);
        host.tick(4, kDt);
        P.eq("hover.mid", v.computedStyle("c")->visual.background.b, mixed(0, 255, 0.5f));
        P.eq("hover.no_rebuild", v.builds, builds);
        host.move(10, 90);
        host.tick(1, kDt);
        P.eq("hover.out_interrupts", v.computedStyle("c")->visual.background.b, mixed(mixed(0, 255, 0.5f), 0, 1.0f / 8.0f));
        host.settle(100, kDt);
        StyleSheet::global().set("cardBg", Col{ 0, 0, 200, 255 });
        host.tick(1, kDt);                           // the sheet's revision moved: restyled, transitioning
        P.eq("token.starts", v.computedStyle("c")->visual.background.b, 0);
        host.tick(8, kDt);
        P.eq("token.lands", v.computedStyle("c")->visual.background.b, 200);
        StyleSheet::global().clear();
        host.tick(1, kDt);
    }
    {
        FnView v([&](BuildContext& cx)
                 {
                     return div().sizeFull().child(div().id("g").h(20).bg(cx.theme().ground).transition(0.125f, Easing::linear));
                 },
                 ViewOptions{ 50, 50, 0, 0, false, 1.0f });
        ThemeHost host;
        v.attach(host);
        v.tick(kDt);
        host.idx = 1;
        v.tick(kDt);
        const Col g = funkgui::Theme::graphite().ground, p = funkgui::Theme::paper().ground;
        P.eq("theme.starts", v.computedStyle("g")->visual.background.r, g.r);
        P.eq("theme.full_rate", v.wantsFullRate(), 1);
        for (int i = 0; i < 4; ++i)
            v.tick(kDt);
        P.eq("theme.mid", v.computedStyle("g")->visual.background.r, mixed(g.r, p.r, 0.5f));
        for (int i = 0; i < 4; ++i)
            v.tick(kDt);
        P.eq("theme.lands", v.computedStyle("g")->visual.background.r == p.r && !v.wantsFullRate(), 1);
    }

    // ---- translate: painted and hit where it is shown; its transition ---------------------------------------------------
    {
        bool moved = false;
        int clicks = 0;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().child(div().id("t").size(20, 20).bg(kB).translateX(moved ? 50.0f : 0.0f)
                                                        .transition(0.125f, Easing::linear).onClick([&] { ++clicks; }));
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        moved = true;
        v.invalidate();
        host.tick(1, kDt);
        host.tick(4, kDt);
        P.near("translate.mid", v.bounds("t").x, 25.0, 1e-4);
        host.settle(100, kDt);
        P.near("translate.end", v.bounds("t").x, 50.0, 0.0);
        host.click(10, 10);
        P.eq("translate.not_hit_at_layout", clicks, 0);
        host.click(60, 10);
        P.eq("translate.hit_where_shown", clicks, 1);
        const auto boxes = uitest::rrects(host.draw(), kB);
        P.eq("translate.painted", boxes.size() == 1 && uitest::same(boxes[0], { 50, 0, 20, 20 }, 0.6f), 1);
    }

    // ---- appear: a new keyed element fades in -------------------------------------------------------------------------
    {
        int count = 1;
        FnView v([&](BuildContext&)
                 {
                     Element root = div();
                     root.sizeFull();
                     for (int i = 0; i < count; ++i)
                         root.child(div().key(i).id("item" + std::to_string(i)).h(10).bg(kB)
                                        .appear(0.125f, [](Style& s) { s.opacity(0.0f).translateY(8.0f); }, Easing::linear));
                     return root;
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.settle(100, kDt);
        P.near("appear.first_landed", v.computedStyle("item0")->visual.opacity, 1.0, 0.0);
        count = 2;
        v.invalidate();
        host.tick(1, kDt);
        P.near("appear.starts", v.computedStyle("item1")->visual.opacity, 0.0, 0.0);
        P.near("appear.offset", v.bounds("item1").y, 18.0, 1e-5);
        P.near("appear.old_untouched", v.computedStyle("item0")->visual.opacity, 1.0, 0.0);
        host.tick(4, kDt);
        P.near("appear.mid", v.computedStyle("item1")->visual.opacity, 0.5, 1e-6);
        P.eq("appear.settle", host.settle(100, kDt), 4);
        P.near("appear.end", v.bounds("item1").y, 10.0, 0.0);
    }

    // ---- tween and spring ------------------------------------------------------------------------------------------------
    {
        float target = 100.0f, seen = -1.0f;
        bool useSpring = false, ask = true;
        FnView v([&](BuildContext& cx)
                 {
                     if (ask)
                         seen = useSpring ? cx.spring("s", target) : cx.tween("w", target, 0.125f, Easing::linear);
                     return div().sizeFull().child(div().id("side").w(seen).h(10));
                 },
                 ViewOptions{ 300, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.near("tween.first_is_target", seen, 100.0, 0.0);
        P.eq("tween.idle", v.wantsFullRate(), 0);
        target = 200.0f;
        v.invalidate();
        host.tick(1, kDt);
        P.near("tween.starts", seen, 100.0, 0.0);
        P.eq("tween.full_rate", v.wantsFullRate(), 1);
        const int b0 = v.builds;
        host.tick(4, kDt);
        P.near("tween.mid", seen, 150.0, 1e-4);
        P.eq("tween.rebuilds_each_frame", v.builds - b0, 4);
        P.near("tween.layout_follows", v.bounds("side").w, 150.0, 0.0);
        P.eq("tween.settle", host.settle(100, kDt), 4);
        P.near("tween.lands_exactly", seen, 200.0, 0.0);
        target = 120.0f;
        v.invalidate();
        host.tick(3, kDt);
        target = 300.0f;                             // interrupted: from where it is
        const float at = seen;
        v.invalidate();
        host.tick(1, kDt);
        // the tick that rebuilds advances the old tween first (3/8 of the way), then restarts from there
        P.near("tween.interrupt_from_value", seen, 200.0 + (120.0 - 200.0) * 3.0 / 8.0, 1e-4);
        P.eq("tween.interrupt_moved_on", seen < at, 1);
        host.settle(100, kDt);
        P.near("tween.interrupt_lands", seen, 300.0, 0.0);
        // a spring: moves, lands exactly, stops
        useSpring = true;
        v.invalidate();
        host.tick(1, kDt);
        target = 0.0f;
        v.invalidate();
        host.tick(1, kDt);
        host.tick(8, kDt);
        P.eq("spring.moving", seen < 300.0f && seen > 0.0f && v.wantsFullRate(), 1);
        const int frames = host.settle(600, kDt);
        P.le("spring.settles", frames, 120);
        P.near("spring.lands_exactly", seen, 0.0, 0.0);
        // a key not asked for is forgotten: asked again, it starts at its target
        ask = false;
        v.invalidate();
        host.tick(1, kDt);
        ask = true;
        useSpring = false;
        target = 42.0f;
        v.invalidate();
        host.tick(1, kDt);
        P.near("tween.forgotten", seen, 42.0, 0.0);
        P.eq("tween.forgotten_idle", v.wantsFullRate(), 0);
    }

    // ---- ease::timeScale 0: no animation --------------------------------------------------------------------------------
    {
        funkgui::ease::setTimeScale(0.0f);
        bool on = false;
        FnView v([&](BuildContext& cx)
                 {
                     const float w = cx.tween("w", on ? 80.0f : 40.0f, 0.5f);
                     return div().sizeFull().child(div().id("b").h(10).w(w).bg(on ? kB : kA).transition(0.5f));
                 },
                 ViewOptions{ 100, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        on = true;
        v.invalidate();
        host.tick(1, kDt);
        P.eq("timescale0.immediate", v.computedStyle("b")->visual.background.b == 255 && v.bounds("b").w == 80.0f
                                         && !v.wantsFullRate(), 1);
        funkgui::ease::setTimeScale(1.0f);
    }

    return P.finish();
}

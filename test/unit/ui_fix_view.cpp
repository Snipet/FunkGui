// FUNKGUI_TEST name=fg.ui.fix.view timeout=300 gpu=0
//
// fg.ui.fix.view (FIX-UI-B): the REVIEW-A findings in ui::View, one block each, turned into spec rows (the
// reproducers' crashes are use-after-free that an ASan build of this test reports; the rows check the behaviour).
// #1 a focus handler run from View::focus() (no dispatch) and from cx.focus() in build() that flushes a rebuild;
// #4 a state<T> asked for with no element of its id, used by a handler; #5 an animated picture dropped then
// invalidated, ticked and drawn; #16 two types of state under one id; a throwing build(); #3 focus of an element the
// coming rebuild makes (in a handler, before invalidate()), dropped and counted when no build makes it; #7 a token
// set assigned through tokens(); #13 tokens set to their own value, rule() inside build(), a rule edit restyling
// without a rebuild; #8 NaN scroll offsets and wheel deltas; #9 nothing non-finite reaches the Canvas; #12 hover
// hit-tested again after a wheel scroll and a rebuild; #15 a tree 2,000 deep (left out from ui::kMaxDepth = 128
// levels, counted; FIX-UI-C: was 256);
// #14 incremental restyle, scroll and culling (restyled-node counts, painted/culled counts, and a few hundred random
// interaction sequences whose recorded frame equals a full rebuild's, dump for dump); timings at 10,000 rows (notes).
// Interface: bounds() inside build() and onLayout(); ViewOptions' designated and fluent forms and default minimum;
// whiteSpace pre; style-sheet groups; the focus outline outside an overflow-hidden ancestor. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Media.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/ui/Components.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace ui = funkgui::ui;
using funkgui::Col;
using funkgui::Rect;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr Col kRow{ 10, 10, 10, 255 }, kHot{ 250, 0, 0, 255 }, kBlue{ 0, 0, 200, 255 }, kRed{ 200, 0, 0, 255 };

    struct Counted
    {
        static inline int alive = 0;
        int value = 0;
        Counted() { ++alive; }
        explicit Counted(int v) : value(v) { ++alive; }
        ~Counted() { --alive; }
        Counted(const Counted&) = delete;
        Counted& operator=(const Counted&) = delete;
    };

    bool finitePrims(const funkgui::PrimList& l)
    {
        for (const auto& p : l.prims)
            if (!std::isfinite(p.x0) || !std::isfinite(p.y0) || !std::isfinite(p.x1) || !std::isfinite(p.y1)
                || !std::isfinite(p.d2[0]) || !std::isfinite(p.d2[1]) || !std::isfinite(p.d2[2]))
                return false;
        for (const auto& im : l.images)
            if (!std::isfinite(im.dst.x) || !std::isfinite(im.dst.y) || !std::isfinite(im.dst.w)
                || !std::isfinite(im.dst.h))
                return false;
        return true;
    }

    double nowMs()
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::string slurp(const std::filesystem::path& p)
    {
        std::ifstream f(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }

    // The last draw's dump as a string.
    std::string dumpOf(HeadlessHost& host, const std::filesystem::path& p)
    {
        host.writeDump(p.string().c_str());
        return slurp(p);
    }

    uint32_t rng(uint32_t& s)
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fix.view", "", argc, argv);
    // Beside the test, not the system's temporary folder: two build trees running this test at once (two agents, two
    // presets) wrote the same fg_ui_fix_*.dump there and one of them read the other's.
    const std::filesystem::path tmp = std::filesystem::current_path();

    // ---- #1: a focus handler outside a dispatch that flushes a rebuild ----------------------------------------------
    {
        FnView* self = nullptr;
        int ran = 0;
        size_t seen = 0;
        FnView v([&](BuildContext&)
                 {
                     std::string tag(64, 'x');
                     return div().sizeFull().child(div().id("f").h(20).focusable().onFocus([&self, &ran, &seen, tag]
                     {
                         self->invalidate();
                         self->flush();               // refused under the guard: the rebuild comes after
                         ++ran;
                         seen = tag.size();           // (freed here before FIX-UI-B: ASan use-after-free)
                     }));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        self = &v;
        HeadlessHost host(v, 0, 1.0f);
        const int b0 = v.builds;
        v.focus("f");
        P.eq("guard.focus_handler_ran", ran, 1);
        P.eq("guard.capture_alive", static_cast<int64_t>(seen), 64);
        P.eq("guard.rebuilt_after", v.builds, b0 + 1);
        P.eq("guard.focused", v.isFocused("f"), 1);

        // cx.focus() inside build(): its handler runs at the end of that rebuild, under the guard too
        bool ask = false;
        int ran2 = 0;
        FnView* self2 = nullptr;
        FnView w([&](BuildContext& cx)
                 {
                     if (ask)
                         cx.focus("g");
                     std::string tag(32, 'y');
                     return div().sizeFull().child(div().id("g").h(20).focusable().onFocus([&self2, &ran2, tag]
                     {
                         self2->invalidate();
                         self2->flush();
                         ran2 += tag.size() == 32 ? 1 : 100;
                     }));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        self2 = &w;
        HeadlessHost h2(w, 0, 1.0f);
        ask = true;
        w.invalidate();
        w.flush();
        ask = false;
        P.eq("guard.build_focus_ran", ran2, 1);
        P.eq("guard.build_focus_focused", w.isFocused("g"), 1);
    }

    // ---- REVIEW-C #1: onScroll from refresh() and onFocus from a modal's focus trap, flushing ----------------------
    {
        FnView* self = nullptr;
        bool open = false;
        int scrolled = 0, focused = 0;
        FnView v([&](BuildContext& cx)
                 {
                     const std::string tag(40, 'x');
                     if (open)
                         modal(cx, "m", div().child(button("OK").id("ok").onFocus([&self, &focused, tag]
                         {
                             self->invalidate();
                             self->flush();
                             focused += tag.size() == 40 ? 1 : 100;
                         })), [&] { open = false; });
                     return div().sizeFull().child(div().id("s").h(50).overflowScroll()
                                                       .onScroll([&self, &scrolled, tag]
                                                       {
                                                           self->invalidate();
                                                           self->flush();
                                                           scrolled += tag.size() == 40 ? 1 : 100;
                                                       })
                                                       .child(div().h(500)));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        self = &v;
        HeadlessHost host(v, 0, 1.0f);
        v.scrollTo("s", 0, 30);
        host.tick(1);
        P.eq("guard.on_scroll_flush", scrolled, 1);
        open = true;
        v.invalidate();
        host.tick(1);
        P.eq("guard.trap_focus_flush", focused, 1);
        P.eq("guard.trap_focused", v.isFocused("ok"), 1);
    }

    // ---- REVIEW-C #9: NaN into a slider and a tween -----------------------------------------------------------------
    {
        float got = 0.5f;
        int calls = 0;
        float target = 10.0f;
        float shown = 0.0f;
        FnView v([&](BuildContext& cx)
                 {
                     shown = cx.tween("t", target, 0.5f);
                     return div().sizeFull().child(slider(std::nanf(""), [&](float x) { got = x; ++calls; },
                                                          SliderRange{ 0.0f, 1.0f, 0.0f }).id("sl"));
                 },
                 ViewOptions{ 200, 100, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        v.focus("sl");
        v.key(funkgui::KeyEvent{ funkgui::Key::right });
        P.eq("nan.slider_value_finite", calls == 0 || std::isfinite(got), 1);
        target = std::nanf("");
        v.invalidate();
        v.flush();
        P.eq("nan.tween_target_dropped", std::isfinite(shown) && shown == 10.0f, 1);
        target = 20.0f;
        v.invalidate();
        v.flush();
        host.tick(60);
        P.eq("nan.tween_moves_on", shown == 20.0f, 1);
    }

    // ---- #4: state with no element of its id ------------------------------------------------------------------------
    {
        Counted::alive = 0;
        int clicks = 0, seenValue = 0;
        bool ask = true;
        FnView v([&](BuildContext& cx)
                 {
                     auto root = div().sizeFull();
                     if (ask)
                     {
                         Counted& n = cx.state<Counted>("counter");
                         root.child(div().id("btn").h(20).onClick([&n, &clicks, &seenValue]
                         {
                             ++n.value;
                             ++clicks;
                             seenValue = n.value;
                         }));
                     }
                     return root;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("state.kept_through_its_build", Counted::alive, 1);
        host.click(10, 10);
        host.click(10, 10);
        P.eq("state.handler_used_it", clicks, 2);
        P.eq("state.value_kept_across_builds", seenValue, 2);
        ask = false;
        v.invalidate();
        v.flush();
        P.eq("state.gone_when_not_asked", Counted::alive, 0);
    }

    // ---- #16: two types under one id ----------------------------------------------------------------------------------
    {
        FnView v([&](BuildContext& cx)
                 {
                     cx.state<int>("x") = 7;
                     cx.state<float>("x") = 2.5f;
                     return div().id("x");
                 },
                 ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("typetag.distinct", v.state<int>("x") == 7 && v.state<float>("x") == 2.5f, 1);
        P.eq("typetag.addresses_differ",
             static_cast<const void*>(&ui::detail::TypeTag<int>::tag) != static_cast<const void*>(&ui::detail::TypeTag<float>::tag), 1);
    }

    // ---- a throwing build() (not under Emscripten: the web preset builds without exceptions) -----------------------
#if !defined(__EMSCRIPTEN__)
    {
        bool boom = false;
        FnView v([&](BuildContext&)
                 {
                     if (boom)
                         throw std::runtime_error("build failed");
                     return div().sizeFull().child(div().id("a").h(10));
                 },
                 ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        boom = true;
        v.invalidate();
        bool caught = false;
        try
        {
            v.flush();
        }
        catch (const std::runtime_error&)
        {
            caught = true;
        }
        boom = false;
        P.eq("throw.propagates", caught, 1);
        P.eq("throw.old_tree_kept", uitest::same(v.bounds("a"), { 0, 0, 50, 10 }), 1);
        const int b = v.builds;
        v.invalidate();
        v.flush();
        P.eq("throw.builds_again", v.builds, b + 1);
    }
#endif

    // ---- #5: an animated picture dropped, invalidated, then ticked and drawn ----------------------------------------
    {
        auto gif = std::make_unique<funkgui::media::AnimatedPicture>();
        {
            // two 2x2 frames: an animation that plays
            std::vector<funkgui::media::Bitmap> frames(2);
            for (int k = 0; k < 2; ++k)
            {
                frames[static_cast<size_t>(k)].w = 2;
                frames[static_cast<size_t>(k)].h = 2;
                frames[static_cast<size_t>(k)].rgba.assign(16, static_cast<uint8_t>(k * 200 + 10));
            }
            funkgui::media::Animation an;
            for (auto& f : frames)
            {
                an.frames.push_back(std::move(f));
                an.delaysMs.push_back(50);
            }
            an.loops = 0;
            *gif = funkgui::media::AnimatedPicture::fromAnimation(an);
        }
        FnView v([&](BuildContext&)
                 {
                     auto root = div().sizeFull();
                     if (gif)
                         root.child(ui::image(*gif).w(20).h(20));
                     return root;
                 },
                 ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        host.tick(5);
        gif.reset();                                 // dropped from the model
        v.invalidate();
        host.draw();                                 // before the rebuild: draws the id it took (now unregistered)
        host.tick(3);                                // the rebuild runs before the media tick
        const funkgui::PrimList& l = host.draw();
        P.eq("media.dropped_then_drawn", l.images.size(), 0);
        P.eq("media.idle_after", v.wantsFullRate(), 0);
    }

    // ---- #3: commands for elements a rebuild is about to make -------------------------------------------------------
    {
        bool editing = false;
        FnView* vp = nullptr;
        FnView v([&](BuildContext&)
                 {
                     auto root = div().sizeFull();
                     root.child(div().id("edit").h(20).onClick([&] { editing = true; vp->focus("field"); }));
                     if (editing)
                         root.child(div().id("field").h(20).focusable());
                     return root;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        vp = &v;
        HeadlessHost host(v, 0, 1.0f);
        host.click(10, 10);
        P.eq("commands.focus_in_click", std::string(v.focusedId()) == "field", 1);
        editing = false;
        v.invalidate();
        v.flush();
        bool show = false;
        FnView w([&](BuildContext&)
                 {
                     auto root = div().sizeFull();
                     if (show)
                         root.child(div().id("later").h(20).focusable());
                     return root;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost h2(w, 0, 1.0f);
        show = true;
        w.focus("later");
        w.invalidate();
        h2.tick(1);
        P.eq("commands.focus_then_invalidate", std::string(w.focusedId()) == "later", 1);
        w.focus("nowhere");
        P.eq("commands.waits", static_cast<int64_t>(w.stats().droppedCommands), 0);
        w.invalidate();
        h2.tick(1);
        P.eq("commands.dropped_after_a_build", static_cast<int64_t>(w.stats().droppedCommands), 1);
        P.eq("commands.focus_kept", std::string(w.focusedId()) == "later", 1);
    }

    // ---- #7, #13: tokens and rules -----------------------------------------------------------------------------------
    {
        Tokens dark;
        dark.set("panel", kBlue);
        FnView v([&](BuildContext&) { return div().sizeFull().cls("p"); }, ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        v.styleSheet().set("panel", kRed);
        v.styleSheet().rule(".p", [](Style& s, const Tokens& t) { s.bg(t.color("panel")); });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        v.styleSheet().tokens() = dark;              // a token set made earlier (an older revision)
        host.tick(1);
        P.eq("tokens.assign_noticed", v.needsDraw(), 1);
        P.eq("tokens.assign_drawn", uitest::rrects(host.draw(), kBlue).size(), 1);

        Tokens t;
        t.set("a", 1.0f);
        const uint64_t r = t.revision();
        t.set("a", 1.0f);
        P.eq("tokens.same_value_no_bump", t.revision() == r, 1);
        t.set("a", 2.0f);
        P.eq("tokens.new_value_bumps", t.revision() != r, 1);

        FnView u([&](BuildContext&) { return div().sizeFull(); }, ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        u.onUpdate = [&](float) { u.styleSheet().set("accent", Col{ 1, 2, 3, 255 }); };
        HeadlessHost hu(u, 0, 1.0f);
        hu.draw();
        hu.tick(2);
        const int b = u.builds;
        hu.draw();
        hu.tick(10);
        P.eq("tokens.set_each_tick_idle", u.builds, b);
        P.eq("tokens.set_each_tick_no_draw", u.needsDraw(), 0);

        FnView rb([&](BuildContext& cx)
                  {
                      cx.sheet().rule(".btn").px(12);  // refused (#13b)
                      return div().sizeFull().cls("btn");
                  },
                  ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        HeadlessHost hr(rb, 0, 1.0f);
        hr.draw();
        hr.tick(10);
        P.eq("rules.in_build_refused", rb.styleSheet().size(), 0);
        P.eq("rules.in_build_counted", static_cast<int64_t>(rb.stats().refusedRules), 1);
        P.eq("rules.in_build_idle", rb.builds, 1);

        // #13c: a rule edit restyles without a rebuild
        FnView re([&](BuildContext&) { return div().sizeFull().child(div().id("q").cls("q")); },
                  ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        HeadlessHost hre(re, 0, 1.0f);
        hre.draw();
        re.styleSheet().rule(".q").h(20);
        hre.tick(1);
        P.eq("rules.edit_no_rebuild", re.builds, 1);
        P.eq("rules.edit_applies", uitest::same(re.bounds("q"), { 0, 0, 50, 20 }), 1);

        // groups
        StyleSheet sheet;
        auto g = sheet.group("ex");
        g.rule(".a").p(4);
        g.rule(".b").p(5);
        sheet.rule(".c").p(6);
        const uint64_t r0 = sheet.revision();
        P.eq("group.size", static_cast<int64_t>(g.size()), 2);
        sheet.group("ex").clear();
        P.eq("group.cleared", static_cast<int64_t>(g.size()) * 100 + static_cast<int64_t>(sheet.size()), 1);
        P.eq("group.clear_bumps", sheet.revision() != r0, 1);
        g.rule(".a").p(7);
        P.eq("group.again", static_cast<int64_t>(sheet.size()), 2);
        FnView gv([&](BuildContext&) { return div().child(div().id("a").cls("a").h(1)).child(div().id("c").cls("c").h(1)); },
                  ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        gv.setStyleSheet(std::move(sheet));
        HeadlessHost hg(gv, 0, 1.0f);
        P.eq("group.applies", gv.computedStyle("a")->layout.padding.top == ui::px(7)
                                  && gv.computedStyle("c")->layout.padding.top == ui::px(6), 1);
    }

    // ---- #8, #9: non-finite numbers ----------------------------------------------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     auto list = div().id("list").h(100).overflowScroll();
                     for (int i = 0; i < 20; ++i)
                         list.child(div().h(20).bg(kRow));
                     return div().sizeFull().child(std::move(list));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const float nan = std::nanf("");
        v.scrollTo("list", 0.0f, 40.0f);
        v.scrollTo("list", 0.0f, nan);
        P.near("nan.scrollto_refused", v.scrollOffset("list").y, 40.0, 1e-4);
        host.wheel(10, 10, nan);
        P.near("nan.wheel_refused", v.scrollOffset("list").y, 40.0, 1e-4);
        P.eq("nan.frame_finite", finitePrims(host.draw()), 1);
        host.wheel(10, 10, -1.0f);
        P.eq("nan.wheel_still_works", v.scrollOffset("list").y > 40.0f, 1);

        FnView w([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().h(10).bg(kRow).shadow(BoxShadow{ nan, 2.0f, INFINITY, 0.0f, kRed }))
                         .child(div().h(10).bg(kRow).rounded(nan).border(INFINITY, kRed))
                         .child(div().h(10).bg(kRow).outline(nan, kRed, 2.0f))
                         .child(div().h(10).bg(kRow).translateX(nan))
                         .child(div().h(10).bg(kRow).opacity(nan))
                         .child(ui::text("abc").textSize(nan))
                         .child(ui::text("abc").lineHeight(INFINITY))
                         .child(div().w(INFINITY).h(INFINITY).bg(kRow))
                         .child(div().p(INFINITY).bg(kRow));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost hw(w, 0, 1.0f);
        P.eq("nan.paint_values_finite", finitePrims(hw.draw()), 1);
        hw.move(5, 5);
        hw.click(5, 25);
        P.eq("nan.hit_test_survives", finitePrims(hw.draw()), 1);
    }

    // ---- #12: hover after a wheel scroll and after a rebuild ---------------------------------------------------------
    {
        bool swap = false;
        FnView v([&](BuildContext&)
                 {
                     auto list = div().id("list").h(100).overflowScroll();
                     for (int i = 0; i < 20; ++i)
                         list.child(div().id("row" + std::to_string(swap ? 19 - i : i)).h(20).bg(kRow)
                                        .hover([](Style& s) { s.bg(kHot); }));
                     return div().sizeFull().child(std::move(list));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.move(10, 10);
        P.eq("hover.before", v.isHovered("row0"), 1);
        host.wheel(10, 10, -1.0f);
        const float y = v.scrollOffset("list").y;
        const int under = static_cast<int>((10.0f + y) / 20.0f);
        P.eq("hover.after_wheel_moves", v.isHovered("row" + std::to_string(under)) && !v.isHovered("row0"), under != 0 ? 1 : 0);
        v.scrollTo("list", 0, 0);
        host.move(10, 10);
        swap = true;
        v.invalidate();
        v.flush();
        P.eq("hover.after_rebuild_is_under_pointer", v.isHovered("row19") && !v.isHovered("row0"), 1);
        P.eq("hover.drawn", uitest::rrects(host.draw(), kHot).size(), 1);
    }

    // ---- #15: depth ---------------------------------------------------------------------------------------------------
    {
#if defined(__EMSCRIPTEN__)
        // wasm's 64 kB stack: the Element tree itself is destroyed recursively (FIX-UI-A makes that iterative)
        const int deep = 300;
#else
        const int deep = 2000;
#endif
        FnView v([&](BuildContext&)
                 {
                     Element e = ui::text("x");
                     for (int i = 0; i < deep; ++i)
                     {
                         Element p = div();
                         p.child(std::move(e));
                         e = std::move(p);
                     }
                     return e;
                 },
                 ViewOptions{ 200, 200, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        host.move(5, 5);
        std::vector<funkgui::A11yItem> items;
        v.accessibility(items);
        // FIX-UI-C: the View keeps the levels the layout lays out, 0 .. ui::kMaxDepth - 1 (was 257 at a limit of 256)
        P.eq("depth.nodes_capped", static_cast<int64_t>(v.stats().nodes), ui::kMaxDepth);
        P.eq("depth.too_deep_counted", static_cast<int64_t>(v.stats().tooDeep), 1);
    }

    // ---- interface: bounds() in build(), onLayout(), ViewOptions --------------------------------------------------------
    {
        struct Readout final : public View
        {
            Readout() : View(ViewOptions().size(200, 100).minSize(50, 40)) {}
            std::string shown;
            Rect last{};
            int layouts = 0;
            Element build(BuildContext& cx) override
            {
                const Rect b = cx.bounds("box");
                shown = std::to_string(static_cast<int>(b.w));
                return div().sizeFull().child(div().id("box").wFull().h(20)).child(ui::text(shown));
            }
            void onLayout() override
            {
                ++layouts;
                const Rect b = bounds("box");
                if (b.w != last.w)
                {
                    last = b;
                    invalidate();
                }
            }
        } r;
        HeadlessHost host(r, 0, 1.0f);
        P.eq("readout.settles_at_attach", r.shown == "200", 1);
        host.resize(300, 100);
        P.eq("readout.follows_resize", r.shown == "300", 1);
        P.eq("options.fluent_min", r.minWidth() * 1000 + r.minHeight(), 50040);
        const ViewOptions d{ .width = 1200, .height = 660, .minWidth = 420 };
        P.eq("options.designated", d.width == 1200 && d.minWidth == 420 && d.resizable && d.layoutGrid == 1.0f, 1);
        FnView dm([](BuildContext&) { return div(); }, ViewOptions{ .width = 640, .height = 60 });
        P.eq("options.default_min", dm.minWidth() * 1000 + dm.minHeight(), 100060);
        FnView fx([](BuildContext&) { return div(); }, ViewOptions().size(80, 90).fixed());
        P.eq("options.fixed", !fx.resizable() && fx.minWidth() == 80, 1);
    }

    // ---- whiteSpace pre -----------------------------------------------------------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().flex().child(ui::text("a  b").id("pre2").whiteSpace(WhiteSpace::pre)))
                         .child(div().flex().child(ui::text("a b").id("pre1").whiteSpace(WhiteSpace::pre)))
                         .child(div().flex().child(ui::text("a  b").id("norm")))
                         .child(div().w(10).child(ui::text("long line here\nx\n").id("lines").whiteSpace(WhiteSpace::pre)))
                         .child(div().flex().child(ui::text("\tx").id("tab").whiteSpace(WhiteSpace::pre)))
                         .child(div().flex().child(ui::text("        x").id("eight").whiteSpace(WhiteSpace::pre)));
                 },
                 ViewOptions{ 300, 200, 0, 0, true, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        const float w2 = v.bounds("pre2").w, w1 = v.bounds("pre1").w, wn = v.bounds("norm").w;
        P.eq("pre.keeps_spaces", w2 > w1 + 0.5f, 1);
        P.near("pre.normal_collapses", wn, w1, 0.01);
        const float lineH = v.bounds("pre1").h;
        P.near("pre.breaks_only_at_line_feeds", v.bounds("lines").h, 2.0 * lineH, 0.01);
        P.eq("pre.no_wrap_at_width", v.bounds("lines").w <= 10.01f, 1);
        P.near("pre.tab_is_a_stop", v.bounds("tab").w, v.bounds("eight").w, 0.01);
        P.eq("pre.drawn", uitest::textPrims(host.draw()) > 0, 1);
    }

    // ---- the focus outline outside an overflow-hidden ancestor --------------------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().p(20).child(
                         div().id("clip").h(40).overflowHidden()
                             .child(div().id("a").h(40).focusable().bg(kRow))
                             .child(div().id("b").h(40).focusable().bg(kRow)));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        v.key(funkgui::KeyEvent{ funkgui::Key::tab });
        const funkgui::PrimList& l = host.draw();
        const funkgui::Prim* ring = uitest::rrectWithBorder(l, funkgui::Theme::graphite().accent);
        P.eq("outline.drawn", ring != nullptr, 1);
        if (ring != nullptr)
        {
            // the ring is 2 px outside the 60 x 40 box at (20, 20): its outer edge at y 16, above the clip's top
            P.eq("outline.not_cut_by_clip", ring->y0 + 1.5f < 20.0f, 1);
            P.eq("outline.last", ring == &l.prims.back(), 1);
        }
        v.focus("b");                                // (by code: not scrolled into view; still :focus-visible)
        const funkgui::PrimList& l2 = host.draw();
        const funkgui::Prim* ring2 = uitest::rrectWithBorder(l2, funkgui::Theme::graphite().accent);
        // b lies at y 60..100 below the clip (20..60): its ring is cut at the clip grown by the ring's reach (65)
        P.eq("outline.cut_far_outside", ring2 == nullptr || ring2->y1 <= 66.0f, 1);
    }

    // ---- #14: incremental work, culling and frames equal to a full rebuild's ----------------------------------------
    {
        const int rows = 10000;
        StyleSheet::global().rule(".row:hover").bg(kHot);
        FnView v([&](BuildContext&)
                 {
                     auto list = div().id("list").sizeFull().overflowScroll();
                     for (int i = 0; i < rows; ++i)
                         list.child(div().cls("row").h(20).bg(kRow).child(ui::text("row " + std::to_string(i))));
                     return div().sizeFull().child(std::move(list));
                 },
                 ViewOptions{ 400, 400, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        P.eq("cull.records_visible_rows", v.stats().painted < 100 && v.stats().culled > 9000, 1);
        host.move(10, 5);
        host.move(10, 25);
        P.eq("restyle.hover_is_local", v.stats().restyledNodes < 20, 1);
        const uint64_t layouts = v.stats().layouts;
        host.wheel(10, 10, -1.0f);
        P.eq("scroll.no_layout", v.stats().layouts, static_cast<int64_t>(layouts));
        P.eq("scroll.no_build", v.builds, 1);

        // timings (notes): hover change, wheel step, draw
        const int n = 40;
        double t0 = nowMs();
        for (int i = 0; i < n; ++i)
            host.move(10, 5.0f + 20.0f * static_cast<float>(i % 15));
        const double hover = (nowMs() - t0) / n;
        t0 = nowMs();
        for (int i = 0; i < n; ++i)
            host.wheel(10, 10, i % 2 == 0 ? -1.0f : 1.0f);
        const double wheel = (nowMs() - t0) / n;
        t0 = nowMs();
        for (int i = 0; i < n; ++i)
        {
            v.requestFrame();
            host.draw();
        }
        const double draw = (nowMs() - t0) / n;
        char buf[128];
        std::printf("NOTE     10,000 rows: hover %.3f ms, wheel %.3f ms, draw %.3f ms\n", hover, wheel, draw);
        std::snprintf(buf, sizeof buf, "%.3f", hover);
        P.note("perf_10000_hover_ms", buf);
        std::snprintf(buf, sizeof buf, "%.3f", wheel);
        P.note("perf_10000_wheel_ms", buf);
        std::snprintf(buf, sizeof buf, "%.3f", draw);
        P.note("perf_10000_draw_ms", buf);
        P.le("perf.hover_generous_ms", hover, 50.0);
        StyleSheet::global().clear();
    }
    {
        // random interaction sequences: the frame after them equals the frame a full rebuild records in that state
        StyleSheet::global().rule(".row:hover").bg(kHot);
        StyleSheet::global().rule(".grid:hover .cell").bg(kBlue);
        StyleSheet::global().rule(".cell:focus").shadow(BoxShadow{ 0.0f, 2.0f, 4.0f, 0.0f, kRed });
        int bad = 0, sequences = 0;
        uint32_t seed = 0x9e3779b9u;
        for (int seq = 0; seq < 200; ++seq)
        {
            FnView v([&](BuildContext&)
                     {
                         auto list = div().id("list").h(150).overflowScroll().p(2);
                         for (int i = 0; i < 40; ++i)
                         {
                             auto row = div().cls("row grid").flex().gap(2).h(18).id("r" + std::to_string(i))
                                            .hover([](Style& s) { s.opacity(0.5f); });
                             for (int c = 0; c < 3; ++c)
                                 row.child(div().cls("cell").w(20).h(14).bg(kRow).focusable()
                                               .active([](Style& s) { s.translateX(2.0f); }));
                             row.child(ui::text("r" + std::to_string(i)));
                             list.child(std::move(row));
                         }
                         auto inner = div().id("inner").h(60).overflowScroll();
                         for (int i = 0; i < 10; ++i)
                             inner.child(div().h(15).bg(i % 2 ? kRow : kRed).hover([](Style& s) { s.z(2).bg(kHot); }));
                         return div().sizeFull().child(std::move(list)).child(std::move(inner));
                     },
                     ViewOptions{ 120, 220, 0, 0, true, 1.0f });
            HeadlessHost host(v, 0, 1.0f);
            for (int step = 0; step < 12; ++step)
            {
                const float x = static_cast<float>(rng(seed) % 120), y = static_cast<float>(rng(seed) % 220);
                switch (rng(seed) % 6)
                {
                    case 0: host.move(x, y); break;
                    case 1: host.wheel(x, y, (rng(seed) % 2 ? 1.0f : -1.0f) * static_cast<float>(1 + rng(seed) % 3)); break;
                    case 2: host.click(x, y); break;
                    case 3: v.key(funkgui::KeyEvent{ funkgui::Key::tab }); break;
                    case 4: host.press(x, y); host.draw(); host.release(); break;
                    default: host.move(x, y); host.draw(); break;
                }
            }
            if (seq % 3 == 0)
                host.press(10, 10);
            host.draw();
            const std::string incremental = dumpOf(host, tmp / "fg_ui_fix_a.dump");
            v.invalidate();
            v.flush();
            host.draw();
            const std::string full = dumpOf(host, tmp / "fg_ui_fix_b.dump");
            if (seq % 3 == 0)
                host.release();
            ++sequences;
            if (incremental != full || incremental.empty())
                ++bad;
        }
        std::filesystem::remove(tmp / "fg_ui_fix_a.dump");
        std::filesystem::remove(tmp / "fg_ui_fix_b.dump");
        P.eq("frames.sequences", sequences, 200);
        P.eq("frames.equal_to_full_rebuild", bad, 0);
        StyleSheet::global().clear();
    }

    return P.finish();
}

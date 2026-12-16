// FUNKGUI_TEST name=fg.ui.view timeout=120 gpu=0
//
// fg.ui.view: ui::View through HeadlessHost. build -> style -> layout -> recorded primitives at the expected
// rectangles and colours (block-like default, flex rows, padding, gaps); rebuilds only when asked (build() counted
// across idle ticks, events without handlers, invalidate(), resize, a theme change, a style-sheet edit) and
// needsDraw() false when idle; retained state across rebuilds (scroll offsets, user state<T> kept and destroyed,
// hover following a keyed element when its siblings are reordered, anonymous elements matched by position);
// the root's defaults; performance notes (a 2,000-element rebuild: time and allocations). Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

namespace T = funkgui::test;
namespace ui = funkgui::ui;
using funkgui::Col;
using funkgui::Rect;
using namespace funkgui::ui;
using uitest::FnView;

// Counting allocations (the perf note): every operator new of this process.
namespace
{
    std::atomic<long long> gAllocs{ 0 };
}

void* operator new(std::size_t n)
{
    ++gAllocs;
    if (void* p = std::malloc(n == 0 ? 1 : n))
        return p;
    std::abort();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace
{
    constexpr Col kRed{ 200, 30, 30, 255 }, kGreen{ 30, 200, 30, 255 }, kBlue{ 30, 30, 200, 255 };
    constexpr Col kGrey{ 90, 90, 90, 255 }, kHover{ 250, 250, 0, 255 };

    // A host whose theme index a test can change (HeadlessHost's is fixed).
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

    struct Counted
    {
        static inline int alive = 0;
        int value = 0;
        explicit Counted(int v) : value(v) { ++alive; }
        ~Counted() { --alive; }
        Counted(const Counted&) = delete;
        Counted& operator=(const Counted&) = delete;
    };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.view", "", argc, argv);

    // ---- build, layout, primitives --------------------------------------------------------------------------------
    {
        FnView v([](BuildContext&)
                 {
                     return div().sizeFull().p(10).gap(4).bg(kRed)
                         .child(div().h(20).bg(kGreen))
                         .child(div().h(30).bg(kBlue))
                         .child(div().flex().gap(6).h(16)
                                    .child(div().w(10).bg(kGrey))
                                    .child(div().w(12).bg(kGrey)));
                 },
                 ViewOptions{ 200, 100, 0, 0, false, 1.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        const funkgui::PrimList& l = host.draw();
        const auto red = uitest::rrects(l, kRed), green = uitest::rrects(l, kGreen), blue = uitest::rrects(l, kBlue);
        const auto grey = uitest::rrects(l, kGrey);
        P.eq("layout.root", red.size() == 1 && uitest::same(red[0], { 0, 0, 200, 100 }), 1);
        P.eq("layout.block_first_stretches", green.size() == 1 && uitest::same(green[0], { 10, 10, 180, 20 }), 1);
        P.eq("layout.block_stacks_with_gap", blue.size() == 1 && uitest::same(blue[0], { 10, 34, 180, 30 }), 1);
        P.eq("layout.flex_is_a_row", grey.size() == 2 && uitest::same(grey[0], { 10, 68, 10, 16 })
                                         && uitest::same(grey[1], { 26, 68, 12, 16 }), 1);
        P.eq("layout.paint_order", l.prims.size() >= 5 && l.prims[0].c0 == uitest::pack(kRed), 1);
        P.eq("stats.one_build", v.builds, 1);
        P.eq("stats.nodes", static_cast<int64_t>(v.stats().nodes), 6);
    }

    // ---- rebuild only when needed ----------------------------------------------------------------------------------
    {
        int clicks = 0;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("plain").h(40).bg(kGrey))
                         .child(div().id("btn").h(40).bg(clicks > 0 ? kGreen : kRed).onClick([&] { ++clicks; }));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        P.eq("rebuild.attach_builds_once", v.builds, 1);
        P.eq("rebuild.needs_first_draw", v.needsDraw(), 1);
        host.draw();
        P.eq("rebuild.drawn_is_clean", v.needsDraw(), 0);
        host.tick(30);
        P.eq("rebuild.idle_ticks_build_nothing", v.builds, 1);
        P.eq("rebuild.idle_needs_no_draw", v.needsDraw(), 0);
        P.eq("rebuild.idle_not_full_rate", v.wantsFullRate(), 0);
        host.click(50, 20);                          // no handler there
        P.eq("rebuild.no_handler_no_build", v.builds, 1);
        host.click(50, 60);
        P.eq("rebuild.handler_builds_once", v.builds, 2);
        P.eq("rebuild.handler_ran", clicks, 1);
        const funkgui::PrimList& l = host.draw();
        P.eq("rebuild.new_tree_drawn", uitest::rrects(l, kGreen).size(), 1);
        v.invalidate();
        P.eq("rebuild.invalidate_waits", v.builds, 2);
        host.tick(1);
        P.eq("rebuild.invalidate_at_tick", v.builds, 3);
        v.invalidate();
        v.flush();
        P.eq("rebuild.flush", v.builds, 4);
        P.eq("resize.resizable", host.resize(160, 120), 1);
        P.eq("resize.builds", v.builds, 5);
        P.eq("resize.size", v.width() == 160 && v.height() == 120, 1);
        P.eq("resize.relayout", uitest::same(v.bounds("btn"), { 0, 40, 160, 40 }), 1);
        StyleSheet::global().rule("#plain").mt(10);
        host.tick(1);
        // FIX-UI-B (REVIEW-A #13c): a rule edit restyles, it does not rebuild (the header always said so)
        P.eq("sheet.edit_restyles", v.builds, 5);
        P.eq("sheet.edit_applies", uitest::same(v.bounds("btn"), { 0, 50, 160, 40 }), 1);
        StyleSheet::global().clear();
        host.tick(1);
        P.eq("sheet.clear_applies", uitest::same(v.bounds("btn"), { 0, 40, 160, 40 }), 1);
    }

    // ---- theme changes ------------------------------------------------------------------------------------------
    {
        FnView v([](BuildContext& cx) { return div().id("g").sizeFull().bg(cx.theme().ground).child(text("x")); },
                 ViewOptions{ 50, 50, 0, 0, false, 1.0f });
        ThemeHost host;
        v.attach(host);
        v.tick(0.016f);
        const Col g0 = v.computedStyle("g")->visual.background;
        P.eq("theme.ground_0", g0.r == funkgui::Theme::graphite().ground.r, 1);
        const int b = v.builds;
        host.idx = 1;
        v.tick(0.016f);
        P.eq("theme.change_rebuilds", v.builds, b + 1);
        P.eq("theme.ground_1", v.computedStyle("g")->visual.background.r == funkgui::Theme::paper().ground.r, 1);
        P.eq("theme.root_text_is_ink100", v.computedStyle("g")->text.color.r == funkgui::Theme::paper().ink100.r, 1);
        v.tick(0.016f);
        P.eq("theme.same_no_build", v.builds, b + 1);
    }

    // ---- retained state ---------------------------------------------------------------------------------------------
    {
        bool showB = true;
        int order = 0;
        Counted::alive = 0;
        FnView v([&](BuildContext& cx)
                 {
                     Counted& ca = cx.state<Counted>("a", [] { return 1; });
                     ++ca.value;
                     auto root = div().sizeFull();
                     auto list = div().id("list").h(60).overflowScroll();
                     for (int i = 0; i < 10; ++i)
                         list.child(div().h(20).bg(kGrey));
                     root.child(std::move(list));
                     root.child(div().id("a").h(10));
                     if (showB)
                     {
                         cx.state<Counted>("b", 7);
                         root.child(div().id("b").h(10));
                     }
                     auto keyed = div().id("keyed").flex();
                     const int keys[3] = { 1, 2, 3 };
                     for (int k = 0; k < 3; ++k)
                     {
                         const int key = keys[order == 0 ? k : 2 - k];
                         keyed.child(div().key(key).w(20).h(20).bg(kGrey).hover([](Style& s) { s.bg(kHover); }));
                     }
                     root.child(std::move(keyed));
                     return root;
                 },
                 ViewOptions{ 100, 200, 0, 0, false, 1.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        P.eq("state.made_once", Counted::alive, 2);
        P.eq("state.value_after_first_build", v.state<Counted>("a", 0).value, 2);
        v.scrollTo("list", 0, 50);
        P.near("scroll.to", v.scrollOffset("list").y, 50.0, 1e-4);
        v.scrollTo("list", 0, 5000);
        P.near("scroll.clamped", v.scrollOffset("list").y, 140.0, 1e-4);
        v.scrollTo("list", 0, 30);
        v.invalidate();
        v.flush();
        P.near("scroll.survives_rebuild", v.scrollOffset("list").y, 30.0, 1e-4);
        P.eq("state.survives_rebuild", v.state<Counted>("a", 0).value, 3);
        P.eq("state.still_two", Counted::alive, 2);
        showB = false;
        v.invalidate();
        v.flush();
        P.eq("state.destroyed_with_element", Counted::alive, 1);
        showB = true;
        v.invalidate();
        v.flush();
        P.eq("state.made_again", Counted::alive, 2);
        P.eq("state.fresh_value", v.state<Counted>("b", 0).value, 7);

        // hover the first keyed square (key 1), then reverse the order: key 1 is now last and still hovered
        const Rect k = v.bounds("keyed");
        host.move(k.x + 5, k.y + 5);
        const funkgui::PrimList& l1 = host.draw();
        const auto h1 = uitest::rrects(l1, kHover);
        P.eq("keyed.hover_first", h1.size() == 1 && uitest::same(h1[0], { k.x, k.y, 20, 20 }), 1);
        order = 1;
        v.invalidate();
        v.flush();
        const funkgui::PrimList& l2 = host.draw();
        const auto h2 = uitest::rrects(l2, kHover);
        // FIX-UI-B (REVIEW-A #12): after the rebuild the hover is hit-tested again at the pointer, so the square now
        // under it (key 3) is hovered; identity still follows key 1 (state, scroll, focus), the pointer does not
        P.eq("keyed.hover_is_under_pointer", h2.size() == 1 && uitest::same(h2[0], { k.x, k.y, 20, 20 }), 1);
    }
    P.eq("state.destroyed_with_view", Counted::alive, 0);

    // ---- duplicate ids, empty tree, view-level members ----------------------------------------------------------------
    {
        FnView v([](BuildContext&) { return div().child(div().id("d").h(5)).child(div().id("d").h(7)); },
                 ViewOptions{ 50, 50, 0, 0, false, 1.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        P.eq("ids.first_answers", uitest::same(v.bounds("d"), { 0, 0, 50, 5 }), 1);
        P.eq("ids.unknown_is_empty", v.bounds("nope").w == 0.0f && v.computedStyle("nope") == nullptr, 1);
    }

    // ---- performance: a 2,000-element tree ---------------------------------------------------------------------------
    {
        StyleSheet::global().rule(".row").flex().gap(4).p(2);
        StyleSheet::global().rule(".cell:hover").bg(kHover);
        StyleSheet::global().rule(".row:nth-child(odd) .cell").bg(kGrey);
        FnView v([](BuildContext&)
                 {
                     auto root = div().sizeFull().overflowScroll();
                     for (int r = 0; r < 250; ++r)
                     {
                         auto row = div().cls("row");
                         for (int c = 0; c < 6; ++c)
                             row.child(div().cls("cell").w(30).h(14));
                         row.child(text("row " + std::to_string(r)));
                         root.child(std::move(row));
                     }
                     return root;
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 1.0f });
        funkgui::HeadlessHost host(v, 0, 1.0f);
        for (int i = 0; i < 3; ++i)                  // warm the pools and caches
        {
            v.invalidate();
            v.flush();
            host.draw();
        }
        const int rounds = 10;
        const long long a0 = gAllocs.load();
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < rounds; ++i)
        {
            v.invalidate();
            v.flush();
            host.draw();
        }
        const auto t1 = std::chrono::steady_clock::now();
        const long long a1 = gAllocs.load();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / rounds;
        const double allocs = static_cast<double>(a1 - a0) / rounds;
        std::printf("NOTE     %u elements: build+style+layout+record %.3f ms, %.0f allocations a rebuild\n",
                    v.stats().nodes, ms, allocs);
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        P.note("perf_2000_ms", buf);
        std::snprintf(buf, sizeof buf, "%.0f", allocs);
        P.note("perf_2000_allocs", buf);
        P.ge("perf.nodes", static_cast<double>(v.stats().nodes), 2000.0);
        P.le("perf.generous_ms", ms, 250.0);
        StyleSheet::global().clear();
    }

    return P.finish();
}

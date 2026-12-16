// FUNKGUI_TEST name=fg.ui.fixd.review timeout=300 gpu=0
//
// fg.ui.fixd.review (FIX-UI-D): the REVIEW-F findings in ui::View, its style sheets and the svg variant cache, one block
// each, built from the reviewer's reproducers (/scratchpad/review-f/*.cpp). Spec rows only.
// - #1 stale.*: a model item dropped, then View::invalidate() from outside any dispatch (a timer, another window): no
//   callback stored on an element of the old tree runs again (onTick, a11yValueFn, canvas() painting, onClick through a
//   pointer event, an a11y action, onBlur through a command, onScroll, an overlay's onDismiss). Every callback records
//   whether its item was dropped when it ran, so a row fails without a sanitizer too.
// - #2 svgtwo.*: one SvgPicture shown by two Views keeps both Views' variants.
// - #3 anchor.*: an overlay is placed again after a restyle that translates its anchor.
// - #4 fonts.*: a global fallback set after the layout lays the text out again at the next tick.
// - #5 focus.*: a focus() from an onBlur handler runs after the focus change it interrupted; a chain is bounded.
// - #6 svgbound.*: the 8-variant bound holds through restyles and colour transitions.
// - #7 hover.*: the hover is hit-tested again after a restyle that moves boxes.
// - #8 group.*: re-registering a group keeps the sheet's size and the cascade's source order.
// - #9 cull.*: a scroll container narrower than its scrollbar keeps its thumb when culled.
// - a11y.*: textArea and codeEditor read-only report A11yItem::readOnly (REVIEW-E F7); a textInput stays editable.
// - content.*: View::contentBounds with percentage padding at fractional positions is codeEditor's box exactly.
// - fonts.textarea_*: fallbacks set under a View holding a textArea: it re-wraps and the View lays out at the tick.

#include "../../src/ui/SheetIndex.h"
#include "text_fixtures.h"
#include "ui_testkit.h"

#include <funkgui/media/Svg.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>

#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fx = text_fixtures;
using namespace funkgui::ui;
using funkgui::A11yAction;
using funkgui::A11yItem;
using funkgui::A11yRole;
using funkgui::Col;
using funkgui::HeadlessHost;
using funkgui::Rect;
using uitest::FnView;

namespace
{
    // A model whose items callbacks capture by pointer; `dropped` outlives them, so a callback that runs for a dropped
    // item is counted (and its pointer is not read).
    struct Item
    {
        int    id = 0;
        double phase = 0.0;
    };

    struct Model
    {
        std::vector<std::unique_ptr<Item>> items;
        std::set<int> dropped;
        int deadCalls = 0, liveCalls = 0;

        explicit Model(int n)
        {
            for (int i = 0; i < n; ++i)
                items.push_back(std::make_unique<Item>(Item{ i, 0.0 }));
        }
        // true when the item may be read
        bool use(int id)
        {
            if (dropped.count(id) != 0)
            {
                ++deadCalls;
                return false;
            }
            ++liveCalls;
            return true;
        }
        void drop(int id)
        {
            for (size_t k = 0; k < items.size(); ++k)
                if (items[k]->id == id)
                {
                    items.erase(items.begin() + static_cast<std::ptrdiff_t>(k));
                    break;
                }
            dropped.insert(id);
        }
    };

    uint32_t a11yIdOf(const std::vector<A11yItem>& items, std::string_view title)
    {
        for (const A11yItem& it : items)
            if (it.title == title)
                return it.id;
        return 0;
    }

    const char* kSquare = "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'>"
                          "<rect width='16' height='16' fill='#08f'/></svg>";
    const char* kTinted = "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'>"
                          "<rect width='16' height='16' fill='currentColor'/></svg>";
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fixd.review", "", argc, argv);

    // ---- #1: no callback of a tree the model left -----------------------------------------------------------------
    {
        // onTick (REVIEW-F tickstale.cpp)
        Model m(3);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         Item* p = it.get();
                         const int id = p->id;
                         col.child(div().key(id).h(20).onTick([&m, p, id](const TickEvent& e)
                                                              {
                                                                  if (m.use(id))
                                                                      p->phase += e.dt;
                                                              }));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        m.drop(0);                                   // a model update from a timer
        v.invalidate();
        P.eq("stale.full_rate_until_tick", v.wantsFullRate(), 1);
        host.tick(1);
        P.eq("stale.tick_dead_calls", m.deadCalls, 0);
        P.eq("stale.tick_rebuilt_first", v.builds, 2);
        P.eq("stale.tick_live_ran", m.items.size() == 2 && m.items[0]->phase > 0.0 && m.items[1]->phase > 0.0, 1);
        P.eq("stale.idle_after_tick", v.wantsFullRate(), 0);
    }
    {
        // a11yValueFn (a11ystale.cpp): the last value while the rebuild waits; never the dropped item's function
        Model m(3);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         Item* p = it.get();
                         const int id = p->id;
                         col.child(div().key(id).h(20).role(A11yRole::slider).label("item " + std::to_string(id))
                                       .a11yValueFn([&m, p, id]
                                                    { return m.use(id) ? std::to_string(p->id * 10) : std::string("?"); }));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const auto first = host.accessibility();
        m.drop(1);
        v.invalidate();
        const auto during = host.accessibility();    // a host's poll between the invalidate and the tick
        P.eq("stale.a11y_dead_calls", m.deadCalls, 0);
        bool lastValue = false;
        for (const A11yItem& it : during)
            lastValue = lastValue || (it.title == "item 1" && it.value == "10");
        P.eq("stale.a11y_last_value", lastValue, 1);
        host.tick(1);
        const auto after = host.accessibility();
        P.eq("stale.a11y_after_tick", a11yIdOf(after, "item 1") == 0 && a11yIdOf(after, "item 2") != 0
                                          && m.deadCalls == 0, 1);

        // an a11y action given to the dropped element's id goes nowhere; to a live one, to the current tree
        Model m2(3);
        FnView v2([&](BuildContext&)
                  {
                      Element col = div().sizeFull();
                      for (auto& it : m2.items)
                      {
                          const int id = it->id;
                          col.child(div().key(id).h(20).role(A11yRole::button).label("b" + std::to_string(id))
                                        .onClick([&m2, id] { m2.use(id); }));
                      }
                      return col;
                  },
                  ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost h2(v2, 0, 1.0f);
        const auto list = h2.accessibility();
        const uint32_t gone = a11yIdOf(list, "b0"), kept = a11yIdOf(list, "b2");
        m2.drop(0);
        v2.invalidate();
        v2.a11yAction(gone, A11yAction::press);
        v2.a11yAction(kept, A11yAction::press);
        P.eq("stale.a11y_action_dead_calls", m2.deadCalls, 0);
        P.eq("stale.a11y_action_live", m2.liveCalls, 1);
    }
    {
        // canvas() painting: left out while the rebuild waits (needsDraw stays true), painted after the tick
        Model m(3);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         const int id = it->id;
                         col.child(canvas([&m, id](funkgui::Canvas& c, const Rect& r, const PaintInfo&)
                                          {
                                              if (m.use(id))
                                                  c.rrect(r.x, r.y, r.w, r.h, 0.0f, Col{ 200, 10, 10, 255 });
                                          }).key(id).h(20));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        m.drop(2);
        v.invalidate();
        host.draw();                                 // a host that draws before it ticks (an exposed window)
        P.eq("stale.paint_dead_calls", m.deadCalls, 0);
        P.eq("stale.paint_needs_draw", v.needsDraw(), 1);
        m.liveCalls = 0;
        host.tick(1);
        host.draw();
        P.eq("stale.paint_after_tick", m.liveCalls == 2 && m.deadCalls == 0, 1);
    }
    {
        // a pointer event rebuilds first: the press reaches the element that is there now (sent to the Panel directly:
        // HeadlessHost's press moves the pointer first, an event of its own that would rebuild before it)
        Model m(3);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         const int id = it->id;
                         col.child(div().key(id).h(20).onMouseDown([&m, id] { m.use(id); }));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        m.drop(0);
        v.invalidate();
        funkgui::PointerEvent e;
        e.x = 50.0f;
        e.y = 10.0f;                                 // where item 0 was; item 1 is there after the rebuild
        v.pointerDown(e);
        v.pointerUp(e);
        P.eq("stale.press_dead_calls", m.deadCalls, 0);
        P.eq("stale.press_current", m.liveCalls, 1);
    }
    {
        // a command from outside: the dropped focused element's onBlur does not run
        Model m(3);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         const int id = it->id;
                         col.child(div().id("f" + std::to_string(id)).h(20).focusable().onBlur([&m, id] { m.use(id); }));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        v.focus("f0");
        m.drop(0);
        v.invalidate();
        v.focus("f2");
        P.eq("stale.command_dead_calls", m.deadCalls, 0);
        P.eq("stale.command_focused", v.isFocused("f2"), 1);
    }
    {
        // onScroll and an overlay's onDismiss of a dropped item
        Model m(2);
        FnView v([&](BuildContext&)
                 {
                     Element col = div().sizeFull();
                     for (auto& it : m.items)
                     {
                         const int id = it->id;
                         auto list = div().key(id).h(40).overflowScroll().onScroll([&m, id](const ScrollEvent&) { m.use(id); });
                         for (int r = 0; r < 10; ++r)
                             list.child(div().h(20));
                         col.child(std::move(list));
                     }
                     return col;
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        m.drop(0);
        v.invalidate();
        funkgui::WheelEvent w;
        w.x = 50.0f;
        w.y = 20.0f;
        w.dy = -1.0f;
        v.wheel(w);                                  // where list 0 was: list 1 scrolls
        host.tick(1);
        P.eq("stale.scroll_dead_calls", m.deadCalls, 0);
        P.eq("stale.scroll_current", m.liveCalls, 1);
        Model m2(1);
        bool showPop = true;
        FnView d([&](BuildContext& cx)
                 {
                     if (showPop && !m2.items.empty())
                     {
                         const int id = m2.items[0]->id;
                         OverlayOptions o;
                         o.dismissOnOutsidePress = true;
                         o.onDismiss = [&m2, id] { m2.use(id); };
                         cx.overlay(div().w(20).h(20).inset(60), o);
                     }
                     return div().sizeFull();
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost hd(d, 0, 1.0f);
        m2.drop(0);
        d.invalidate();
        funkgui::PointerEvent e;
        e.x = 5.0f;
        e.y = 95.0f;                                 // outside the overlay that no build makes any more
        d.pointerDown(e);
        d.pointerUp(e);
        P.eq("stale.dismiss_dead_calls", m2.deadCalls, 0);
    }

    // ---- #2: one SvgPicture in two Views (svgtwo.cpp) ----------------------------------------------------------------
    {
        auto pic = funkgui::media::SvgPicture::parse(kSquare);
        const auto make = [&](float base)
        {
            return [&pic, base](BuildContext&)
            {
                Element row = div().sizeFull().flex();
                float s = base;
                for (int i = 0; i < 6; ++i)
                {
                    row.child(svg(pic).size(s));
                    s *= 1.3f;
                }
                return row;
            };
        };
        FnView a(make(10.0f), ViewOptions{ 900, 300, 0, 0, true, 1.0f });
        FnView b(make(50.0f), ViewOptions{ 900, 300, 0, 0, true, 1.0f });
        HeadlessHost ha(a, 0, 1.0f);
        ha.draw();
        HeadlessHost hb(b, 0, 1.0f);
        const auto& lb = hb.draw();
        P.eq("svgtwo.b_draws_all", static_cast<int64_t>(lb.images.size()) * 100 + lb.missingImages, 600);
        const auto& la = ha.draw();
        P.eq("svgtwo.a_keeps_all", static_cast<int64_t>(la.images.size()) * 100 + la.missingImages, 600);
        ha.tick(1);
        hb.tick(1);
        const auto& la2 = ha.draw();
        P.eq("svgtwo.a_after_ticks", static_cast<int64_t>(la2.images.size()) * 100 + la2.missingImages, 600);
    }
    {
        // a View that goes unpins its variants: the other View's placements trim the cache back to the bound
        auto pic = funkgui::media::SvgPicture::parse(kSquare);
        int sizeBase = 10;
        FnView a([&](BuildContext&)
                 {
                     Element row = div().sizeFull().flex();
                     for (int i = 0; i < 6; ++i)
                         row.child(svg(pic).size(static_cast<float>(sizeBase + 7 * i)));
                     return row;
                 },
                 ViewOptions{ 900, 300, 0, 0, true, 1.0f });
        HeadlessHost ha(a, 0, 1.0f);
        {
            FnView b([&](BuildContext&)
                     {
                         Element row = div().sizeFull().flex();
                         for (int i = 0; i < 6; ++i)
                             row.child(svg(pic).size(static_cast<float>(100 + 9 * i)));
                         return row;
                     },
                     ViewOptions{ 900, 300, 0, 0, true, 1.0f });
            HeadlessHost hb(b, 0, 1.0f);
            hb.draw();
        }
        sizeBase = 12;
        a.invalidate();
        ha.tick(1);
        P.le("svgtwo.closed_view_unpinned", pic.variantCount(), funkgui::media::SvgPicture::kMaxVariants);
    }

    // ---- #3: an overlay follows its anchor's translate (anchor.cpp) ------------------------------------------------
    {
        FnView v([&](BuildContext& cx)
                 {
                     OverlayOptions o;
                     o.anchorId = "btn";
                     o.placement = Placement::below;
                     o.gap = 0.0f;
                     cx.overlay(div().id("pop").w(30).h(10), o);
                     return div().sizeFull().child(div().id("btn").ml(20).mt(20).w(40).h(20)
                                                       .hover([](Style& s) { s.translateY(6.0f); }));
                 },
                 ViewOptions{ 200, 200, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.move(40, 30);                           // still over the button once it moved
        host.tick(1);
        P.eq("anchor.hovered", v.isHovered("btn"), 1);
        P.near("anchor.moved", v.bounds("btn").bottom(), 46.0, 1e-4);
        P.near("anchor.pop_follows", v.bounds("pop").y, v.bounds("btn").bottom(), 1e-4);
        host.move(150, 150);
        host.tick(1);
        P.near("anchor.pop_back", v.bounds("pop").y, 40.0, 1e-4);
    }

    // ---- #4: fonts::generation() (fontstale.cpp) --------------------------------------------------------------------
    {
        std::string why;
        const uint16_t latin = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "fixd-latin", &why);
        const uint16_t symbols = funkgui::fonts::load({ fx::symbolsOtf, sizeof fx::symbolsOtf }, "fixd-symbols", &why);
        P.eq("fonts.loaded", latin != 0 && symbols != 0, 1);
        const std::string s = "go \xE2\x86\x92 \xE2\x9C\x93 \xE2\x86\x90";   // arrows and a check mark: symbols only
        FnView v([&](BuildContext&)
                 { return div().sizeFull().flex().itemsStart().child(text(s).id("t").font(latin).textSize(20)); },
                 ViewOptions{ 300, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        const float before = v.bounds("t").w;
        const uint64_t layouts = v.stats().layouts;
        const uint16_t fb[] = { symbols };
        funkgui::fonts::setGlobalFallbacks(fb);
        host.tick(1);
        const float want = funkgui::text::width(funkgui::FontService::get().atlas(), s.c_str(),
                                                v.computedStyle("t")->textStyle());
        P.eq("fonts.relaid_out", v.stats().layouts > layouts && v.needsDraw(), 1);
        P.eq("fonts.wider", v.bounds("t").w > before + 10.0f, 1);
        P.near("fonts.box_is_text", v.bounds("t").w, std::ceil(want), 1.0);
        host.draw();
        const uint64_t settled = v.stats().layouts;
        host.tick(3);
        P.eq("fonts.no_layout_when_unchanged", v.stats().layouts, static_cast<int64_t>(settled));
        funkgui::fonts::setGlobalFallbacks({});
        funkgui::fonts::unload(symbols);
        funkgui::fonts::unload(latin);
    }

    // ---- #5: focus() from a blur handler (focusnest.cpp) ---------------------------------------------------------
    {
        std::string log;
        FnView* self = nullptr;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().flex()
                         .child(div().id("a").w(40).h(40).focusable()
                                    .onFocus([&] { log += " focus(a)"; })
                                    .onBlur([&] { log += " blur(a)"; self->focus("c"); }))
                         .child(div().id("b").w(40).h(40).focusable()
                                    .onFocus([&] { log += " focus(b)"; }).onBlur([&] { log += " blur(b)"; }))
                         .child(div().id("c").w(40).h(40).focusable()
                                    .onFocus([&] { log += " focus(c)"; }).onBlur([&] { log += " blur(c)"; }));
                 },
                 ViewOptions{ 200, 100, 0, 0, true, 1.0f });
        self = &v;
        HeadlessHost host(v, 0, 1.0f);
        v.focus("a");
        log.clear();
        host.click(60, 20);                          // a press on b
        host.tick(1);
        P.eq("focus.events_in_order", log == " blur(a) focus(b) blur(b) focus(c)", 1);
        if (log != " blur(a) focus(b) blur(b) focus(c)")
            std::printf("NOTE     focus events:%s\n", log.c_str());
        P.eq("focus.ends_on_c", v.isFocused("c") && !v.isFocused("b"), 1);
        log.clear();
        host.keys("shift+tab");                      // Tab from c back to b: a's handler is not involved
        P.eq("focus.tab", log == " blur(c) focus(b)" && v.isFocused("b"), 1);

        // two blur handlers that send the focus to each other: bounded, and counted
        int blurs = 0;
        FnView w([&](BuildContext&)
                 {
                     return div().sizeFull().flex()
                         .child(div().id("x").w(40).h(40).focusable().onBlur([&] { ++blurs; w.focus("x"); }))
                         .child(div().id("y").w(40).h(40).focusable().onBlur([&] { ++blurs; w.focus("y"); }));
                 },
                 ViewOptions{ 200, 100, 0, 0, true, 1.0f });
        HeadlessHost hw(w, 0, 1.0f);
        w.focus("x");
        const uint64_t dropped = w.stats().droppedCommands;
        w.focus("y");
        hw.tick(2);
        P.le("focus.chain_bounded", blurs, 20);
        P.eq("focus.chain_dropped_counted", w.stats().droppedCommands > dropped, 1);
    }

    // ---- #6: the variant bound (svgtrans.cpp) ------------------------------------------------------------------------
    {
        auto pic = funkgui::media::SvgPicture::parse(kTinted);
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().child(div().id("btn").w(40).h(40).textColor(rgb(0x334155))
                                                       .transition(0.2f)
                                                       .hover([](Style& s) { s.textColor(rgb(0xff0000)); })
                                                       .child(svg(pic).size(16)));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        for (int i = 0; i < 40; ++i)
        {
            host.move(10, 10);
            for (int f = 0; f < 15; ++f)
            {
                host.tick(1, (1.0f + 0.37f * static_cast<float>((i * 7 + f) % 11)) / 60.0f);
                host.draw();
            }
            host.move(90, 90);
            for (int f = 0; f < 15; ++f)
            {
                host.tick(1, (1.0f + 0.37f * static_cast<float>((i * 7 + f) % 11)) / 60.0f);
                host.draw();
            }
        }
        P.le("svgbound.transition_variants", pic.variantCount(), funkgui::media::SvgPicture::kMaxVariants);
        P.le("svgbound.transition_rasters", pic.rasterCount(), 4);
        P.eq("svgbound.no_rebuild", v.builds, 1);
        P.eq("svgbound.end_colour", v.computedStyle("btn")->text.color.r == 0x33, 1);
    }
    {
        // twelve icons, each with its own hover colour: restyles only, every variant made after the first placement
        auto pic = funkgui::media::SvgPicture::parse(kTinted);
        FnView v([&](BuildContext&)
                 {
                     Element row = div().sizeFull().flex();
                     for (int i = 0; i < 12; ++i)
                     {
                         const Col c{ static_cast<uint8_t>(20 * i), 40, 200, 255 };
                         row.child(div().w(16).h(16).textColor(rgb(0x101010))
                                       .hover([c](Style& s) { s.textColor(c); })
                                       .child(svg(pic).size(16)));
                     }
                     return row;
                 },
                 ViewOptions{ 300, 40, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.draw();
        int missing = 0;
        for (int i = 0; i < 12; ++i)
        {
            host.move(8.0f + 16.0f * static_cast<float>(i), 8.0f);
            host.tick(1);
            missing += static_cast<int>(host.draw().missingImages);
        }
        P.le("svgbound.restyle_variants", pic.variantCount(), funkgui::media::SvgPicture::kMaxVariants);
        P.eq("svgbound.restyle_none_missing", missing, 0);
        P.eq("svgbound.restyle_no_layout", v.stats().layouts, 1);
    }

    // ---- #7: hover after a restyle that moves boxes (hoverstale.cpp) -----------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().flex()
                         .child(div().id("a").w(50).h(40).hover([](Style& s) { s.w(10); }))
                         .child(div().id("b").w(50).h(40));
                 },
                 ViewOptions{ 200, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.move(30, 20);
        host.tick(1);
        // a shrank from under the pointer: b is hovered; one hit test per refresh, so a does not take it back at once
        P.eq("hover.after_layout", !v.isHovered("a") && v.isHovered("b"), 1);
        v.invalidate();
        v.flush();
        P.eq("hover.matches_rebuild", !v.isHovered("a") && v.isHovered("b"), 1);

        FnView t([&](BuildContext&)
                 {
                     return div().sizeFull().flex()
                         .child(div().id("a").w(50).h(40).hover([](Style& s) { s.translateX(60.0f); }))
                         .child(div().id("b").w(50).h(40));
                 },
                 ViewOptions{ 200, 100, 0, 0, true, 1.0f });
        HeadlessHost ht(t, 0, 1.0f);
        ht.move(30, 20);
        ht.tick(1);
        P.eq("hover.after_translate", !t.isHovered("a"), 1);
    }

    // ---- #7 follow-up (the fuzzer's last rebuild mismatches): a sheet edit without a layout hit-tests the hover again
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("a").cls("a").w(60).h(40))
                         .child(div().id("b").cls("b").w(60).h(40).mt(-40).z(-1));   // under a
                 },
                 ViewOptions{ 200, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.move(30, 20);
        host.tick(1);
        P.eq("hover.sheet_before", v.isHovered("a") && !v.isHovered("b"), 1);
        v.styleSheet().rule(".a").pointerEvents(PointerEvents::none);   // a rule edit: a restyle, no layout
        host.tick(1);
        P.eq("hover.sheet_pointer_events", !v.isHovered("a") && v.isHovered("b"), 1);
        auto g = v.styleSheet().group("g");
        g.rule(".b").translateX(100.0f);             // b moves from under the pointer
        host.tick(1);
        P.eq("hover.sheet_translate", !v.isHovered("b"), 1);
        g.clear();                                   // and back
        host.tick(1);
        P.eq("hover.sheet_translate_back", v.isHovered("b"), 1);
        P.eq("hover.sheet_no_layout", v.stats().layouts, 1);
    }

    // ---- #8: a group registered again and again (groupgrow.cpp) ------------------------------------------------------
    {
        StyleSheet sheet;
        auto g = sheet.group("plugin-instance");
        for (int i = 0; i < 4000; ++i)
        {
            g.clear();
            g.rule(".knob").p(4).rounded(6);
            g.rule(".knob:hover").bg(rgb(0x334155));
        }
        P.eq("group.size", static_cast<int64_t>(sheet.size()), 2);
        P.le("group.slots_bounded", static_cast<double>(sheet.state().rules.size()), 4.0);

        // the cascade's source order: a group's rule added again comes after the rules added before it
        StyleSheet s2;
        auto g2 = s2.group("g");
        g2.rule(".x").bg(Col{ 255, 0, 0, 255 });
        s2.rule(".x").bg(Col{ 0, 0, 255, 255 });
        FnView v([&](BuildContext&) { return div().sizeFull().child(div().id("x").cls("x").h(10)); },
                 ViewOptions{ 50, 50, 0, 0, true, 1.0f });
        v.setStyleSheet(std::move(s2));
        HeadlessHost host(v, 0, 1.0f);
        P.eq("group.order_before", v.computedStyle("x")->visual.background.b, 255);
        auto g3 = v.styleSheet().group("g");
        g3.clear();
        g3.rule(".x").bg(Col{ 0, 255, 0, 255 });     // takes the cleared slot, and comes last in the cascade
        host.tick(1);
        P.eq("group.order_after", v.computedStyle("x")->visual.background.g, 255);
        P.le("group.slot_reused", static_cast<double>(v.styleSheet().state().rules.size()), 2.0);
    }

    // ---- #9: culling keeps a scrollbar that leaves its box (scrollcull.cpp) -----------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().child(div().w(60).h(80).flex().overflowHidden().bg(rgb(0x202020))
                                                       .child(div().w(62).h(10).shrink(0))
                                                       .child(div().id("s").w(3).h(80).shrink(0).overflowScroll()
                                                                  .child(div().h(400))));
                 },
                 ViewOptions{ 100, 100, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const auto& l = host.draw();
        bool thumb = false;
        for (const funkgui::Prim& p : l.prims)
            thumb = thumb || (p.x0 > 50.0f && p.x0 < 60.0f);
        P.eq("cull.thumb_outside_box", thumb, 1);
        P.eq("cull.box_itself_culled", v.bounds("s").x >= 60.0f, 1);
    }

    // ---- additions: read-only fields in the accessibility tree (REVIEW-E F7) ----------------------------------------
    for (int ro = 0; ro < 2; ++ro)
    {
        std::string ta = "notes", ce = "int x = 1;\n", ti = "name";
        FnView v([&](BuildContext& cx)
                 {
                     TextAreaOptions to;
                     to.label = "TA";
                     to.readOnly = ro != 0;
                     CodeEditorOptions co;
                     co.editor.readOnly = ro != 0;
                     TextInputOptions io;
                     io.label = "TI";
                     return div().sizeFull().flex().flexCol()
                         .child(textArea(cx, "ta", ta, [&](const std::string& x) { ta = x; }, to).h(60))
                         .child(codeEditor(cx, "ce", ce, [&](const std::string& x) { ce = x; }, co).label("CE").h(60))
                         .child(textInput(cx, "ti", ti, [&](const std::string& x) { ti = x; }, io));
                 },
                 ViewOptions{ 300, 300, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        const auto items = host.accessibility();
        int taRo = -1, ceRo = -1, tiRo = -1;
        for (const A11yItem& it : items)
        {
            if (it.title == "TA")
                taRo = it.readOnly ? 1 : 0;
            if (it.title == "CE")
                ceRo = it.readOnly ? 1 : 0;
            if (it.title == "TI")
                tiRo = it.readOnly ? 1 : 0;
        }
        const std::string k = ro != 0 ? "a11y.read_only." : "a11y.editable.";
        P.eq(k + "textarea", taRo, ro);
        P.eq(k + "codeeditor", ceRo, ro);
        P.eq(k + "textinput_editable", tiRo, 0);   // (a textInput has no read-only option)
    }

    // ---- additions: View::contentBounds and codeEditor's box ----------------------------------------------------
    {
        std::string code;
        for (int k = 0; k < 40; ++k)
            code += "value" + std::to_string(k) + " = f(a, b);\n";
        funkgui::TextEditor* ed = nullptr;
        FnView v([&](BuildContext& cx)
                 {
                     Element e = codeEditor(cx, "ce", code, [&](const std::string& x) { code = x; });
                     ed = codeEditorWidget(cx, "ce");
                     e.w(pct(61.3f)).h(173.7f).border(1.5f, rgb(0x888888)).p(pct(3.3f)).pl(pct(4.7f));
                     return div().sizeFull().pl(10.37f).pt(7.29f).child(div().w(13.11f).h(3.3f)).child(std::move(e));
                 },
                 ViewOptions{ 397, 300, 0, 0, true, 0.0f });   // unsnapped: fractional edges stay fractional
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        host.draw();
        host.tick(1);
        const Rect cb = v.contentBounds("ce"), b = v.bounds("ce");
        P.eq("content.fractional", cb.x != std::floor(cb.x) || cb.w != std::floor(cb.w), 1);
        P.eq("content.inside_border", cb.x > b.x && cb.y > b.y && cb.right() < b.right() && cb.bottom() < b.bottom(), 1);
        P.eq("content.editor_box_exact", ed != nullptr && ed->bounds().x == cb.x && ed->bounds().y == cb.y
                                             && ed->bounds().w == cb.w && ed->bounds().h == cb.h, 1);
        const Rect none = v.contentBounds("no-such-id");
        P.eq("content.missing_empty", none.x == 0.0f && none.y == 0.0f && none.w == 0.0f && none.h == 0.0f, 1);
    }

    // ---- additions: a textArea re-wraps when fallbacks change, without an input event (#4 with FIX-TEXT F4) ------
    {
        std::string why;
        const uint16_t latin = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "fixd-latin2", &why);
        const uint16_t symbols = funkgui::fonts::load({ fx::symbolsOtf, sizeof fx::symbolsOtf }, "fixd-symbols2", &why);
        std::string body;
        for (int k = 0; k < 12; ++k)
            body += "go \xE2\x86\x92 \xE2\x9C\x93 \xE2\x86\x90 \xE2\x86\x92 ";
        FnView v([&](BuildContext& cx)
                 {
                     TextAreaOptions to;
                     return div().sizeFull().font(latin).textSize(16)
                         .child(textArea(cx, "ta", body, [&](const std::string& x) { body = x; }, to).w(220).h(200));
                 },
                 ViewOptions{ 300, 300, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        host.draw();
        TextAreaInfo before, after;
        textAreaInfo(v, "ta", before);
        const uint64_t layouts = v.stats().layouts;
        const uint16_t fb[] = { symbols };
        funkgui::fonts::setGlobalFallbacks(fb);
        host.tick(1);                                // no input event: the tick alone
        host.draw();
        host.tick(1);
        textAreaInfo(v, "ta", after);
        P.eq("fonts.textarea_relaid_out", v.stats().layouts > layouts, 1);
        P.eq("fonts.textarea_rewrapped", after.visualLines > before.visualLines, 1);
        if (!(after.visualLines > before.visualLines))
            std::printf("NOTE     textArea lines %d -> %d\n", before.visualLines, after.visualLines);
        funkgui::fonts::setGlobalFallbacks({});
        funkgui::fonts::unload(symbols);
        funkgui::fonts::unload(latin);
    }

    return P.finish();
}

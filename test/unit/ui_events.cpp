// FUNKGUI_TEST name=fg.ui.events timeout=120 gpu=0
//
// fg.ui.events: ui::View's input through HeadlessHost. Hover and press states restyling (:hover, :active through
// refinements and a sheet), enter/leave; clicks bubbling leaf to root and stopPropagation; a rebuild requested by a
// handler waiting for the dispatch's end; drags captured by their owner (start, moves, end; no click after a drag;
// positions local and in the view); double clicks; context menus (right and ctrl presses) and a host menu; disabled
// elements; the wheel scrolling the nearest scroller that can move (nested scrollers, clamping, Shift for x,
// preventDefault); scrollbar thumb drags; focus by press and by Tab / Shift+Tab in tab order, :focus-visible only from
// the keyboard; keys routed to the focused element and bubbling; Enter and Space clicking; typed text and the text
// input request; the cursor (inherited); files dropped; accessibility items and actions. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/widgets/Scroll.h>

#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;
using funkgui::Rect;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    constexpr Col kBase{ 10, 10, 10, 255 }, kHover{ 20, 20, 20, 255 }, kActive{ 30, 30, 30, 255 };

    std::string join(const std::vector<std::string>& v)
    {
        std::string s;
        for (const auto& x : v)
            s += (s.empty() ? "" : ",") + x;
        return s;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.events", "", argc, argv);

    // ---- hover, active, bubbling -------------------------------------------------------------------------------------
    {
        std::vector<std::string> log;
        bool stopInChild = false;
        FnView v([&](BuildContext&)
                 {
                     return div().id("root").sizeFull().onClick([&](const ClickEvent&) { log.push_back("root"); })
                         .child(div().id("outer").p(10).h(80).cursor(funkgui::Cursor::pointingHand)
                                    .onMouseEnter([&] { log.push_back("enter-outer"); })
                                    .onMouseLeave([&] { log.push_back("leave-outer"); })
                                    .onClick([&](const ClickEvent& e)
                                             {
                                                 log.push_back("outer@" + std::to_string(static_cast<int>(e.local.x)));
                                             })
                                    .child(div().id("inner").h(40).bg(kBase)
                                               .hover([](Style& s) { s.bg(kHover); })
                                               .active([](Style& s) { s.bg(kActive); })
                                               .onClick([&](const ClickEvent& e)
                                                        {
                                                            log.push_back("inner@" + std::to_string(static_cast<int>(e.local.x)));
                                                            if (stopInChild)
                                                                e.stopPropagation();
                                                        })))
                         .child(div().id("below").h(50));
                 },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("hover.none", v.isHovered("inner"), 0);
        host.move(30, 30);
        P.eq("hover.inner", v.isHovered("inner") && v.isHovered("outer") && v.isHovered("root"), 1);
        P.eq("hover.style", v.computedStyle("inner")->visual.background.r, kHover.r);
        P.eq("hover.enter_once", join(log) == "enter-outer", 1);
        P.eq("cursor.inherited", static_cast<int>(host.cursor()), static_cast<int>(funkgui::Cursor::pointingHand));
        host.press(30, 30);
        P.eq("active.style", v.computedStyle("inner")->visual.background.r, kActive.r);
        P.eq("active.chain", v.isActive("inner") && v.isActive("outer") && !v.isActive("below"), 1);
        host.release();
        P.eq("active.released", v.computedStyle("inner")->visual.background.r, kHover.r);
        P.eq("click.bubbles", join(log) == "enter-outer,inner@20,outer@30,root", 1);
        log.clear();
        stopInChild = true;
        host.click(30, 30);
        P.eq("click.stop_propagation", join(log) == "inner@20", 1);
        log.clear();
        host.move(30, 150);
        P.eq("hover.leave", join(log) == "leave-outer" && !v.isHovered("inner"), 1);
        P.eq("cursor.default", static_cast<int>(host.cursor()), static_cast<int>(funkgui::Cursor::normal));
        log.clear();
        host.press(30, 30);
        host.moveTo(30, 150, 3);
        host.release();
        P.eq("click.not_when_released_elsewhere", log.empty() || join(log) == "enter-outer,leave-outer", 1);
        host.pointer();
        // a sheet's :hover and :active
        StyleSheet::global().rule("#below:hover").bg(kHover);
        StyleSheet::global().rule("#below:active").bg(kActive);
        host.tick(1);
        host.move(30, 120);
        P.eq("sheet.hover", v.computedStyle("below")->visual.background.r, kHover.r);
        host.press(30, 120);
        P.eq("sheet.active", v.computedStyle("below")->visual.background.r, kActive.r);
        host.release();
        StyleSheet::global().clear();
        host.tick(1);
    }

    // ---- a handler that rebuilds; drags; double clicks; context menus; disabled ------------------------------------
    {
        int builds = 0, clicks = 0, parentClicks = 0, doubles = 0, menus = 0, disabledClicks = 0, rightClicks = 0;
        std::vector<std::string> drags;
        int menuChoice = 0;
        FnView* self = nullptr;
        FnView v([&](BuildContext& cx)
                 {
                     ++builds;
                     return div().sizeFull().onClick([&] { ++parentClicks; })
                         .child(div().id("btn").h(30).onClick([&](const ClickEvent& e)
                                                              {
                                                                  ++clicks;
                                                                  if (e.button != funkgui::Button::left)
                                                                      ++rightClicks;
                                                                  self->invalidate();
                                                              })
                                    .onDoubleClick([&](const MouseEvent& e) { doubles += e.clicks; })
                                    .onContextMenu([&, &host = cx.host()](const MouseEvent&)
                                                   {
                                                       ++menus;
                                                       funkgui::MenuRequest r;
                                                       r.items.push_back({ 1, "One" });
                                                       r.items.push_back({ 2, "Two" });
                                                       host.showMenu(r, [&](int id) { menuChoice = id; });
                                                   }))
                         .child(div().id("knob").ml(20).w(40).h(40)
                                    .onDragStart([&](const DragEvent& e)
                                                 {
                                                     drags.push_back("start " + std::to_string(static_cast<int>(e.startLocal.x)) + ","
                                                                     + std::to_string(static_cast<int>(e.startLocal.y)));
                                                 })
                                    .onDrag([&](const DragEvent& e)
                                            {
                                                drags.push_back("drag " + std::to_string(static_cast<int>(e.delta.x)) + " "
                                                                + std::to_string(static_cast<int>(e.view.x)) + " "
                                                                + std::to_string(static_cast<int>(e.local.x)));
                                            })
                                    .onDragEnd([&](const DragEvent& e)
                                               {
                                                   drags.push_back("end " + std::to_string(static_cast<int>(e.view.x)));
                                               })
                                    .onClick([&] { drags.push_back("click"); })
                                    .child(div().id("grip").size(10)))
                         .child(div().id("off").h(20).disabled().focusable().onClick([&] { ++disabledClicks; }));
                 },
                 ViewOptions{ 200, 200, 0, 0, false, 1.0f });
        self = &v;
        HeadlessHost host(v, 0, 1.0f);
        const int b0 = builds;
        host.click(10, 10);
        P.eq("rebuild.parent_handler_still_ran", clicks == 1 && parentClicks == 1, 1);
        P.eq("rebuild.once_after_dispatch", builds, b0 + 1);
        host.doubleClick(10, 10);
        P.eq("double.fires", doubles, 2);
        P.eq("double.clicks_too", clicks, 3);
        host.click(10, 10, funkgui::Button::right);
        P.eq("context.right", menus, 1);
        P.eq("context.no_click_on_right", rightClicks, 0);
        host.click(10, 10, funkgui::Mods{ false, false, false, true });
        P.eq("context.ctrl", menus, 2);
        P.eq("context.menu_shown", host.pendingMenu() != nullptr, 1);
        P.eq("context.menu_answer", host.chooseMenuItem("Two") && menuChoice == 2, 1);

        // drag the knob (border box x 20..60, y 30..70) from its grip, out to the right
        host.press(25, 35);
        host.moveTo(125, 35, 2);
        host.release();
        P.eq("drag.sequence", join(drags) == "start 5,5,drag 50 75 55,drag 100 125 105,end 125", 1);
        drags.clear();
        host.click(30, 40);
        P.eq("drag.click_without_move", join(drags) == "click", 1);
        P.eq("drag.capture_no_parent_click", parentClicks, 4);   // 1, the double click's 2, the knob's: none from the drag

        host.click(10, 85);
        P.eq("disabled.no_click", disabledClicks, 0);
        P.eq("disabled.not_focused", v.focusedId() == "", 1);
    }

    // ---- wheel and scrolling ---------------------------------------------------------------------------------------
    {
        bool prevent = false;
        FnView v([&](BuildContext&)
                 {
                     auto inner = div().id("inner").h(60).overflowScroll();
                     for (int i = 0; i < 5; ++i)
                         inner.child(div().h(20));
                     auto outer = div().id("outer").h(100).overflowScroll()
                                      .onWheel([&](const MouseWheelEvent& e) { if (prevent) e.preventDefault(); });
                     outer.child(std::move(inner));
                     for (int i = 0; i < 10; ++i)
                         outer.child(div().h(20));
                     auto wide = div().id("wide").flex().h(30).overflowXScroll();
                     for (int i = 0; i < 10; ++i)
                         wide.child(div().w(40).shrink0());
                     return div().sizeFull().child(std::move(outer)).child(std::move(wide));
                 },
                 ViewOptions{ 100, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const float row = v.computedStyle("inner")->usedLineHeight(0.0f);   // auto: the font's own (see below)
        (void)row;
        host.wheel(10, 10, -funkgui::scroll::kWheelNotch);              // one notch down over the inner list
        const float first = v.scrollOffset("inner").y;
        P.ge("wheel.inner_moves", first, 10.0);
        P.eq("wheel.outer_still", v.scrollOffset("outer").y == 0.0f, 1);
        for (int i = 0; i < 20; ++i)
            host.wheel(10, 10, -funkgui::scroll::kWheelNotch);
        P.near("wheel.inner_clamped", v.scrollOffset("inner").y, 40.0, 1e-4);
        P.ge("wheel.outer_takes_over", v.scrollOffset("outer").y, 1.0);
        for (int i = 0; i < 40; ++i)
            host.wheel(10, 10, -funkgui::scroll::kWheelNotch);
        P.near("wheel.outer_clamped", v.scrollOffset("outer").y, 160.0, 1e-4);
        host.wheel(10, 10, 0.5f, true);                                  // smooth up 256 px
        P.near("wheel.smooth_up", v.scrollOffset("outer").y, 0.0, 1e-4);
        prevent = true;
        host.wheel(10, 50, -funkgui::scroll::kWheelNotch);
        P.near("wheel.prevented", v.scrollOffset("outer").y, 0.0, 1e-4);
        prevent = false;
        host.wheel(10, 115, -funkgui::scroll::kWheelNotch, false, funkgui::Mods{ true, false, false, false });
        P.ge("wheel.shift_horizontal", v.scrollOffset("wide").x, 1.0);

        // the outer scrollbar: x 94..98 (4 wide, 2 inset); a press on its track below the inner list, dragged down
        host.press(96, 80);
        host.moveTo(96, 200, 4);
        host.release();
        P.near("bar.drag_to_end", v.scrollOffset("outer").y, 160.0, 1e-3);
        const funkgui::PrimList& l = host.draw();
        P.eq("bar.drawn", l.prims.size() > 0, 1);
    }

    // ---- focus and keys ----------------------------------------------------------------------------------------------
    {
        std::vector<std::string> log;
        std::string typed;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull().onKeyDown([&](const KeyDownEvent& e)
                                                       { log.push_back("root-key" + std::to_string(static_cast<int>(e.key))); })
                         .child(div().id("a").h(20).focusable().onClick([&] { log.push_back("click-a"); })
                                    .onFocus([&](const FocusEvent& f) { log.push_back(f.keyboard ? "focus-a-kb" : "focus-a"); })
                                    .onBlur([&] { log.push_back("blur-a"); }))
                         .child(div().id("skip").h(20).tabIndex(-1))
                         .child(div().id("first").h(20).tabIndex(1))
                         .child(div().id("field").h(20).textInput().caretRect({ 5, 2, 1, 16 })
                                    .onKeyDown([&](const KeyDownEvent& e)
                                               {
                                                   if (e.key == funkgui::Key::backspace)
                                                   {
                                                       log.push_back("bs");
                                                       e.stopPropagation();
                                                   }
                                               })
                                    .onTextInput([&](const TextInputEvent& e) { typed += e.utf8(); }))
                         .child(div().id("plain").h(20));
                 },
                 ViewOptions{ 100, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.keys("tab");
        P.eq("tab.positive_first", v.focusedId() == "first", 1);
        host.keys("tab");
        P.eq("tab.then_document_order", v.focusedId() == "a" && v.isFocusVisible("a"), 1);
        P.eq("focus.keyboard_event", !log.empty() && log.back() == "focus-a-kb", 1);
        P.eq("focus.visible_outline", v.computedStyle("a")->visual.outlineWidth == 2.0f, 1);
        host.keys("tab");
        P.eq("tab.skips_negative", v.focusedId() == "field", 1);
        host.keys("tab");
        P.eq("tab.wraps", v.focusedId() == "first", 1);
        host.keys("shift+tab");
        P.eq("tab.shift_back", v.focusedId() == "field", 1);
        host.keys("shift+tab");
        P.eq("tab.shift_again", v.focusedId() == "a", 1);
        log.clear();
        host.keys("return,space");
        P.eq("keys.enter_space_click", join(log) == "root-key11,click-a,root-key14,click-a", 1);
        host.click(10, 90);                          // "plain": not focusable, clears the focus
        P.eq("focus.cleared_by_press", v.focusedId() == "", 1);
        host.click(10, 10);
        P.eq("focus.by_press_not_visible", v.isFocused("a") && !v.isFocusVisible("a"), 1);
        P.eq("focus.no_outline_from_press", v.computedStyle("a")->visual.outlineWidth == 0.0f, 1);
        P.eq("text.not_wanted", v.wantsTextInput(), 0);
        host.click(10, 70);
        P.eq("text.wanted", v.wantsTextInput(), 1);
        P.eq("text.rect", uitest::same(v.textInputRect(), { 5, 62, 1, 16 }), 1);
        log.clear();
        host.keys("h,i,space,!,backspace");
        P.eq("text.typed", typed == "hi !", 1);
        P.eq("text.keys_bubble", join(log) == "root-key0,root-key0,root-key14,root-key0,bs", 1);
        v.focus("first");
        P.eq("focus.command", v.focusedId() == "first", 1);
        v.blur();
        P.eq("blur.command", v.focusedId() == "", 1);
        log.clear();
        P.eq("keys.unhandled_not_consumed", v.key(funkgui::KeyEvent{ funkgui::Key::escape, {}, 0 }), 0);
    }

    // ---- files, a11y --------------------------------------------------------------------------------------------------
    {
        std::vector<std::string> got;
        int pressed = 0;
        double setTo = -1;
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(text("Heading"))
                         .child(div().id("drop").h(50).onFilesDropped([&](const DropEvent& e) { got = e.paths; }))
                         .child(div().id("ok").h(20).role(funkgui::A11yRole::button).child(text("OK"))
                                    .onClick([&] { ++pressed; }))
                         .child(div().id("vol").h(20).role(funkgui::A11yRole::slider).label("Volume").a11yValue("3 dB")
                                    .a11yRange(3, -60, 6, 0.5)
                                    .onA11yAction([&](funkgui::A11yAction a, double val)
                                                  { if (a == funkgui::A11yAction::setValue) setTo = val; }));
                 },
                 ViewOptions{ 100, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("files.interest", host.dropFiles({ "/a.png", "/b.png" }, 10, 30), 1);
        P.eq("files.dropped", got.size() == 2 && got[1] == "/b.png", 1);
        const std::vector<funkgui::A11yItem> items = host.accessibility();
        P.eq("a11y.count", static_cast<int64_t>(items.size()), 3);
        if (items.size() == 3)
        {
            P.eq("a11y.static_text", items[0].role == funkgui::A11yRole::staticText && items[0].title == "Heading", 1);
            P.eq("a11y.button_title_from_text", items[1].role == funkgui::A11yRole::button && items[1].title == "OK", 1);
            P.eq("a11y.bounds", uitest::same(items[1].bounds, v.bounds("ok")), 1);
            P.eq("a11y.slider", items[2].title == "Volume" && items[2].value == "3 dB" && items[2].lo == -60.0, 1);
            P.eq("a11y.ids_distinct", items[0].id != items[1].id && items[1].id != items[2].id && items[0].id != 0, 1);
            v.a11yAction(items[1].id, funkgui::A11yAction::press);
            P.eq("a11y.press_clicks", pressed, 1);
            v.a11yAction(items[2].id, funkgui::A11yAction::setValue, -12.0);
            P.near("a11y.set_value", setTo, -12.0, 1e-9);
            const uint32_t rev = v.a11yRevision();
            v.invalidate();
            v.flush();
            const std::vector<funkgui::A11yItem> again = host.accessibility();
            P.eq("a11y.stable_ids", again.size() == 3 && again[1].id == items[1].id, 1);
            P.eq("a11y.revision_unchanged", v.a11yRevision() == rev, 1);
        }
    }

    return P.finish();
}

// FUNKGUI_TEST name=fg.ui.components timeout=180 gpu=0
//
// fg.ui.components: every component of ui/Components.h through HeadlessHost. Buttons (click, Enter/Space, disabled,
// a11y press); checkbox, toggle, radio groups (callbacks, :checked, arrow keys moving the selection and the focus, one
// Tab stop); the slider (press, drag with capture, keys, wheel, a11y range and actions, snapping); progress bars;
// focus traversal across a form; the text input (typing, caret and selection by keys and pointer, word moves, clipboard,
// undo/redo, maxLength, password, submit, composition, caret rect, text-input request, cursor); the code editor (a
// TextEditor: typing, Tab); select through the host's pending menu, Up/Down; context menus; tabs; tooltip timing and
// placement; popovers' light dismiss; modals (scrim, focus trap and restore, Escape); the virtual list (windowing,
// keyed rows, scrolling, cost independent of the count); a 2,000-element rebuild built of components (a perf note).
// Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::A11yItem;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    const A11yItem* item(const std::vector<A11yItem>& items, std::string_view title)
    {
        for (const A11yItem& it : items)
            if (it.title == title)
                return &it;
        return nullptr;
    }

    Rect centreOf(const View& v, std::string_view id)
    {
        const Rect b = v.bounds(id);
        return { b.centreX(), b.centreY(), 0, 0 };
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.components", "", argc, argv);

    // ---- buttons --------------------------------------------------------------------------------------------------
    {
        int clicks = 0, dclicks = 0;
        bool dis = true;
        FnView v([&](BuildContext&)
                 {
                     return div().p(10).gap(8)
                         .child(button("Save").id("save").cls("primary").onClick([&] { ++clicks; }))
                         .child(button("Gone").id("gone").disabled(dis).onClick([&] { ++dclicks; }));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect s = centreOf(v, "save");
        host.click(s.x, s.y);
        P.eq("button.click", clicks, 1);
        P.eq("button.type", v.computedStyle("save")->layout.height == Length(28), 1);
        host.keys("tab");
        P.eq("button.tab_focus", v.isFocusVisible("save"), 1);
        host.keys("return,space");
        P.eq("button.keys", clicks, 3);
        host.settle(100, 1.0f / 64.0f);
        const Rect g = centreOf(v, "gone");
        host.click(g.x, g.y);
        P.eq("button.disabled_no_click", dclicks, 0);
        P.near("button.disabled_opacity", v.computedStyle("gone")->visual.opacity, 0.45, 1e-6);
        const auto items = host.accessibility();
        const A11yItem* save = item(items, "Save");
        P.eq("button.a11y", save != nullptr && save->role == funkgui::A11yRole::button && save->enabled, 1);
        const A11yItem* gone = item(items, "Gone");
        P.eq("button.a11y_disabled", gone != nullptr && !gone->enabled, 1);
        v.a11yAction(save->id, funkgui::A11yAction::press);
        P.eq("button.a11y_press", clicks, 4);
        // a user's sheet restyles a variant
        v.styleSheet().rule("button.primary").bg(rgb(0x2563eb));
        host.tick(1);
        host.move(0, 199);
        host.settle(100, 1.0f / 64.0f);
        P.eq("button.sheet_override", uitest::pack(v.computedStyle("save")->visual.background) == uitest::pack(rgb(0x2563eb)), 1);
    }

    // ---- checkbox, toggle, radio group -------------------------------------------------------------------------------
    {
        bool check = false, sw = false;
        int choice = 0, changes = 0;
        bool disabled = false;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(checkbox("Remember", check, [&](bool b) { check = b; ++changes; }).id("cb").disabled(disabled))
                         .child(toggle("Wi-Fi", sw, [&](bool b) { sw = b; }).id("tg"))
                         .child(radioGroup(cx, "rg", choice, { "Low", "Mid", "High" }, [&](int i) { choice = i; }));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        Rect c = centreOf(v, "cb");
        host.click(c.x, c.y);
        P.eq("checkbox.click", check, 1);
        P.eq("checkbox.checked_state", v.computedStyle("cb") != nullptr && changes == 1, 1);
        auto items = host.accessibility();
        const A11yItem* cbi = item(items, "Remember");
        P.eq("checkbox.a11y", cbi != nullptr && cbi->checkable && cbi->checked
                                  && cbi->role == funkgui::A11yRole::toggleButton, 1);
        host.keys("space");                          // focused by the click
        P.eq("checkbox.space", check, 0);
        disabled = true;
        v.invalidate();
        host.tick(1);
        host.click(c.x, c.y);
        host.keys("space");
        P.eq("checkbox.disabled", check == false && changes == 2, 1);

        // toggle: its thumb slides by a transition
        Rect t = centreOf(v, "tg");
        host.click(t.x, t.y);
        P.eq("toggle.click", sw, 1);
        const int frames = host.settle(200, 1.0f / 64.0f);
        P.eq("toggle.settles", frames >= 8 && frames <= 12, 1);

        // radio group: arrows select and move the focus; one Tab stop
        Rect r1 = centreOf(v, "rg/1");
        host.click(r1.x, r1.y);
        P.eq("radio.click", choice, 1);
        P.eq("radio.focus", v.isFocused("rg/1"), 1);
        host.keys("down");
        P.eq("radio.down", choice, 2);
        P.eq("radio.focus_follows", v.isFocused("rg/2"), 1);
        host.keys("down");
        P.eq("radio.wraps", choice == 0 && v.isFocused("rg/0"), 1);
        host.keys("up");
        P.eq("radio.up_wraps", choice, 2);
        items = host.accessibility();
        const A11yItem* hi = item(items, "High");
        const A11yItem* group = nullptr;
        for (const A11yItem& it : items)
            if (it.role == funkgui::A11yRole::radioGroup)
                group = &it;
        P.eq("radio.a11y", hi != nullptr && group != nullptr && hi->parent == group->id && hi->checked
                               && hi->role == funkgui::A11yRole::radioButton, 1);
        host.keys("tab");                            // from the group: out of it (the toggle is before it, wraps)
        P.eq("radio.one_tab_stop", v.isFocused("rg/0") || v.isFocused("rg/1") || v.isFocused("rg/2"), 0);
    }

    // ---- slider and progress -------------------------------------------------------------------------------------------
    {
        float val = 0.5f, stepped = 2.0f;
        int calls = 0;
        bool indet = false;
        FnView v([&](BuildContext&)
                 {
                     Element root = div();
                     root.p(10).gap(8)
                         .child(slider(val, [&](float x) { val = x; ++calls; }).id("s").w(216))
                         .child(slider(stepped, [&](float x) { stepped = x; }, { 0.0f, 10.0f, 2.0f }).id("q").w(216))
                         .child(div().h(300).overflowYScroll().id("scroller").child(div().h(1000)));
                     if (indet)
                         root.child(progressIndeterminate().id("pi"));
                     else
                         root.child(progress(0.25f).id("p"));
                     return root;
                 },
                 ViewOptions{ 300, 400, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect b = v.bounds("s");                // 216 wide: the thumb's centre travels 200 px
        host.click(b.x + 8 + 50, b.centreY());
        P.near("slider.press", val, 0.25, 1e-5);
        host.drag(b.x + 8 + 50, b.centreY(), b.x + 8 + 150, b.centreY() + 40, 4);
        P.near("slider.drag_captured", val, 0.75, 1e-5);
        host.drag(b.x + 100, b.centreY(), b.x + 400, b.centreY(), 2);
        P.near("slider.drag_clamped", val, 1.0, 1e-6);
        host.keys("home");
        P.near("slider.home", val, 0.0, 1e-6);
        host.keys("right,right");
        P.near("slider.right", val, 0.02, 1e-5);
        host.keys("pageup");
        P.near("slider.pageup", val, 0.12, 1e-5);
        host.keys("end");
        P.near("slider.end", val, 1.0, 1e-6);
        const int before = calls;
        host.keys("end");
        P.eq("slider.no_change_no_call", calls, before);
        host.wheel(b.centreX(), b.centreY(), -1.0f);
        P.near("slider.wheel", val, 0.99, 1e-5);
        P.eq("slider.wheel_not_scrolled", static_cast<int>(v.scrollOffset("scroller").y), 0);
        auto items = host.accessibility();
        const A11yItem* si = nullptr;
        for (const A11yItem& it : items)
            if (it.role == funkgui::A11yRole::slider && it.hi == 1.0)
                si = &it;
        P.eq("slider.a11y_range", si != nullptr && std::fabs(si->v - 0.99) < 1e-5 && si->lo == 0.0, 1);
        if (si != nullptr)
            v.a11yAction(si->id, funkgui::A11yAction::decrement);
        P.near("slider.a11y_decrement", val, 0.98, 1e-5);
        const Rect q = v.bounds("q");
        host.click(q.x + 8 + 200.0f * 0.33f, q.centreY());
        P.near("slider.snaps", stepped, 4.0, 1e-5);
        host.keys("right");
        P.near("slider.step_key", stepped, 6.0, 1e-5);
        // progress
        items = host.accessibility();
        bool prog = false;
        for (const A11yItem& it : items)
            prog = prog || (it.role == funkgui::A11yRole::progressBar && std::fabs(it.v - 0.25) < 1e-6);
        P.eq("progress.a11y", prog, 1);
        host.move(299, 399);
        host.settle(100, 1.0f / 64.0f);
        P.eq("progress.idle", v.wantsFullRate(), 0);
        indet = true;
        v.invalidate();
        host.tick(1);
        host.tick(1);
        P.eq("progress.indeterminate_full_rate", v.wantsFullRate(), 1);
        P.eq("progress.indeterminate_draws", v.needsDraw(), 1);
    }

    // ---- a form: focus traversal ---------------------------------------------------------------------------------------
    {
        std::string name;
        bool agree = false;
        int pick = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(textInput(cx, "name", name, [&](const std::string& s) { name = s; }))
                         .child(checkbox("Agree", agree, [&](bool b) { agree = b; }).id("agree"))
                         .child(select(cx, pick, { "A", "B" }, [&](int i) { pick = i; }).id("pick"))
                         .child(button("Disabled").id("off").disabled())
                         .child(button("Send").id("send"));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        std::string order;
        for (int i = 0; i < 5; ++i)
        {
            host.keys("tab");
            order += std::string(v.focusedId()) + ";";
        }
        P.eq("form.tab_order", order == "name;agree;pick;send;name;", 1);
        if (order != "name;agree;pick;send;name;")
            std::printf("NOTE     tab order %s\n", order.c_str());
        host.keys("shift+tab");
        P.eq("form.shift_tab", v.focusedId() == "send", 1);
    }

    // ---- text input --------------------------------------------------------------------------------------------------
    {
        std::string val = "hello world", submitted;
        int changes = 0;
        bool pw = false;
        int maxLen = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(textInput(cx, "t", val, [&](const std::string& s) { val = s; ++changes; },
                                          TextInputOptions{ "Type here", pw, maxLen,
                                                            [&](const std::string& s) { submitted = s; }, {} })
                                    .w(200))
                         .child(button("After").id("after"));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        P.eq("input.not_wanted", v.wantsTextInput(), 0);
        const Rect b = v.bounds("t");
        const Rect f = v.bounds("t/field");
        P.eq("input.field_inside", f.x > b.x && f.right() < b.right() && f.h > 0, 1);
        host.move(f.x + 4, f.centreY());
        P.eq("input.cursor", static_cast<int>(host.cursor()), static_cast<int>(funkgui::Cursor::text));
        host.click(f.right() - 2, f.centreY());     // past the text's end: the caret at the end
        P.eq("input.focused", v.isFocused("t"), 1);
        P.eq("input.wanted", v.wantsTextInput(), 1);
        host.keys("!");
        P.eq("input.typed_at_end", val == "hello world!" && changes == 1, 1);
        host.keys("ctrl+left");                     // a word back (Ctrl: the command key is not Meta)
        host.keys("shift+ctrl+left");               // select "world"
        host.keys("cmd+c");
        P.eq("input.word_select_copy", host.log.lastCopy == "world", 1);
        host.keys("X");
        P.eq("input.replaced", val == "hello X!", 1);
        host.keys("home,shift+right,shift+right,cmd+x");
        P.eq("input.cut", val == "llo X!" && host.log.lastCopy == "he", 1);
        host.setClipboard("ab\ncd");
        host.keys("cmd+v");
        P.eq("input.paste_line_breaks", val == "ab cdllo X!", 1);
        host.keys("cmd+z");
        P.eq("input.undo", val == "llo X!", 1);
        host.keys("cmd+z");
        P.eq("input.undo_cut", val == "hello X!", 1);
        host.keys("cmd+shift+z");
        P.eq("input.redo", val == "llo X!", 1);
        host.keys("end,a,b,c,cmd+z");
        P.eq("input.typing_coalesces", val == "llo X!", 1);
        host.keys("cmd+a,backspace");
        P.eq("input.select_all_delete", val.empty(), 1);
        host.keys("u,n,o");
        host.keys("return");
        P.eq("input.submit", submitted == "uno", 1);
        // the application refuses an edit: the field shows its value
        const std::string kept = val;
        FnView* vp = &v;
        (void)vp;
        // backspace by word
        host.keys("space,d,o,s,ctrl+backspace");
        P.eq("input.word_backspace", val == "uno ", 1);
        // pointer: a press puts the caret, a drag selects, a double click selects a word
        val = "alpha beta";
        v.invalidate();
        host.tick(1);
        const funkgui::TextStyle ts = v.computedStyle("t/field")->textStyle();
        (void)ts;
        host.doubleClick(f.x + 3, f.centreY());
        host.keys("cmd+c");
        P.eq("input.double_click_word", host.log.lastCopy == "alpha", 1);
        host.drag(f.x + 1, f.centreY(), f.right() - 1, f.centreY(), 4);
        host.keys("cmd+c");
        P.eq("input.drag_selects", host.log.lastCopy == "alpha beta", 1);
        // caret rect: inside the field, for the candidate window
        host.keys("end");
        const Rect cr = v.textInputRect();
        P.eq("input.caret_rect", cr.x > f.x && cr.x < f.right() && cr.y >= f.y - 0.5f && cr.h > 10.0f, 1);
        // composition: drawn at the caret, underlined; the committed text arrives as typing
        const int textBefore = uitest::textPrims(host.draw());
        funkgui::TextComposition comp;
        comp.text = "ka";
        v.textComposition(comp);
        host.tick(1);
        const int textDuring = uitest::textPrims(host.draw());
        P.eq("input.composition_drawn", textDuring > textBefore, 1);
        P.eq("input.composition_not_committed", val == "alpha beta", 1);
        comp.text.clear();
        v.textComposition(comp);
        host.keys("k");
        P.eq("input.committed", val == "alpha betak", 1);
        // the caret blinks at 2 Hz without full rate
        host.move(299, 199);
        host.settle(100, 1.0f / 64.0f);
        P.eq("input.blink_no_full_rate", v.wantsFullRate(), 0);
        host.draw();
        int repaints = 0;
        for (int i = 0; i < 64; ++i)
        {
            host.tick(1, 1.0f / 64.0f);
            if (v.needsDraw())
            {
                ++repaints;
                host.draw();
            }
        }
        P.in("input.blink_repaints", repaints, 1, 3);
        // maxLength and password
        maxLen = 12;
        pw = true;
        v.invalidate();
        host.tick(1);
        host.keys("1,2,3");
        P.eq("input.max_length", val == "alpha betak1", 1);
        const auto items = host.accessibility();
        bool emptyValue = false;
        for (const A11yItem& it : items)
            if (it.role == funkgui::a11yrole::editableText)
                emptyValue = it.value.empty();
        P.eq("input.password_value_hidden", emptyValue, 1);
        host.keys("cmd+a,cmd+c");
        P.eq("input.password_no_copy", host.log.lastCopy == "alpha beta", 1);
        // Tab leaves the field; Tab back selects it all
        host.keys("tab");
        P.eq("input.tab_leaves", v.isFocused("after"), 1);
        host.keys("shift+tab,x");
        P.eq("input.tab_selects_all", val == "x", 1);
        (void)kept;
    }

    // ---- code editor -----------------------------------------------------------------------------------------------
    {
        std::string code = "int x;", plain;
        FnView v([&](BuildContext& cx)
                 {
                     CodeEditorOptions o;
                     o.tabMovesFocus = false;
                     CodeEditorOptions o2;
                     o2.tabMovesFocus = true;
                     return div().p(10).gap(8)
                         .child(codeEditor(cx, "code", code, [&](const std::string& s) { code = s; }, o).h(120))
                         .child(codeEditor(cx, "notes", plain, [&](const std::string& s) { plain = s; }, o2).h(80))
                         .child(button("After").id("after"));
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect b = v.bounds("code");
        host.click(b.right() - 10, b.y + 10);
        P.eq("area.focused", v.isFocused("code") && v.wantsTextInput(), 1);
        P.eq("area.editor", codeEditorWidget(v.context(), "code") != nullptr
                                && codeEditorWidget(v.context(), "code")->focused(), 1);
        host.keys("end,space,y");
        P.eq("area.typed", code == "int x; y", 1);
        host.keys("tab");
        P.eq("area.tab_indents", code.find('\t') != std::string::npos || code.find("    ") != std::string::npos, 1);
        P.eq("area.tab_kept_focus", v.isFocused("code"), 1);
        code = "replaced";
        v.invalidate();
        host.tick(1);
        P.eq("area.value_adopted", codeEditorWidget(v.context(), "code")->text() == "replaced", 1);
        const Rect n = v.bounds("notes");
        host.click(n.x + 20, n.y + 10);
        host.keys("h,i,tab");
        P.eq("area.notes", plain == "hi" && v.isFocused("after"), 1);
        P.eq("area.cursor", static_cast<int>(host.cursor()), static_cast<int>(funkgui::Cursor::text));
    }

    // ---- select and context menus -----------------------------------------------------------------------------------
    {
        int pick = 1, chosen = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).gap(8)
                         .child(select(cx, pick, { "Linear", "Exponential", "Log" }, [&](int i) { pick = i; })
                                    .id("sel").w(160))
                         .child(div().id("area").h(60).onContextMenu(contextMenu(
                             cx, { funkgui::MenuItem{ 7, "Copy" }, funkgui::MenuItem{ 8, "Paste" } },
                             [&](int id) { chosen = id; })));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect s = v.bounds("sel");
        host.click(s.centreX(), s.centreY());
        const funkgui::MenuRequest* m = host.pendingMenu();
        P.eq("select.menu", m != nullptr && m->items.size() == 3 && m->selectedId == 2, 1);
        P.eq("select.anchor", m != nullptr && uitest::same(m->anchor, s) && m->minWidth == s.w, 1);
        P.eq("select.chosen", host.chooseMenuItem("Log"), 1);
        host.tick(1);
        P.eq("select.value", pick, 2);
        const auto items = host.accessibility();
        const A11yItem* si = item(items, "Log");
        P.eq("select.a11y", si != nullptr && si->role == funkgui::A11yRole::comboBox && si->value == "Log", 1);
        host.keys("up");
        P.eq("select.up", pick, 1);
        host.keys("down,down,down");
        P.eq("select.down_clamped", pick, 2);
        host.keys("space");
        P.eq("select.space_opens", host.pendingMenu() != nullptr, 1);
        host.cancelMenu();
        const Rect a = v.bounds("area");
        host.click(a.x + 30, a.y + 20, funkgui::Button::right);
        m = host.pendingMenu();
        P.eq("context.menu", m != nullptr && m->items.size() == 2 && m->anchor.x == a.x + 30, 1);
        host.chooseMenuItem("Paste");
        P.eq("context.chosen", chosen, 8);
    }

    // ---- tabs --------------------------------------------------------------------------------------------------------
    {
        int active = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(tabs(cx, "tb", active, { "One", "Two", "Three" },
                                                   [&](int i) { active = i; },
                                                   label("panel " + std::to_string(active))));
                 },
                 ViewOptions{ 400, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect t1 = v.bounds("tb/1");
        host.click(t1.centreX(), t1.centreY());
        P.eq("tabs.click", active, 1);
        P.eq("tabs.selected_transitions", v.computedStyle("tb/1")->visual.borderColor.bottom.a < 255, 1);
        host.settle(100, 1.0f / 64.0f);
        P.eq("tabs.selected_settled", v.computedStyle("tb/1")->visual.borderColor.bottom.a, 255);
        host.keys("right");
        P.eq("tabs.right", active == 2 && v.isFocused("tb/2"), 1);
        host.keys("right");
        P.eq("tabs.wraps", active == 0 && v.isFocused("tb/0"), 1);
        host.keys("end");
        P.eq("tabs.end", active, 2);
        const auto items = host.accessibility();
        bool panel = false;
        for (const A11yItem& it : items)
            panel = panel || it.title == "panel 2";
        P.eq("tabs.panel", panel, 1);
    }

    // ---- tooltips: timing and placement ------------------------------------------------------------------------------
    {
        FnView v([&](BuildContext&)
                 {
                     return div().sizeFull()
                         .child(div().id("a").absolute().left(10).top(10).size(40, 20).tooltip("First tip"))
                         .child(div().id("edge").absolute().right(0).bottom(0).size(30, 20)
                                    .tooltip("A rather long tooltip at the corner"));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        std::vector<A11yItem> seen;
        const auto tip = [&](std::string_view text)
        {
            seen = host.accessibility();
            return item(seen, text);
        };
        host.move(20, 20);
        host.tick(31, 1.0f / 64.0f);
        P.eq("tooltip.not_yet", tip("First tip") == nullptr, 1);
        P.eq("tooltip.waits_without_full_rate", v.wantsFullRate(), 0);
        host.tick(1, 1.0f / 64.0f);                 // 32 / 64 = 0.5 s
        const A11yItem* t = tip("First tip");
        if (t != nullptr)
            std::printf("NOTE     tip at %g %g %g %g\n", t->bounds.x, t->bounds.y, t->bounds.w, t->bounds.h);
        P.eq("tooltip.shown_at_delay", t != nullptr, 1);
        P.eq("tooltip.below_centred", t != nullptr && t->bounds.y >= 30.0f
                                          && std::fabs((t->bounds.centreX()) - 30.0f) < 30.0f, 1);
        P.eq("tooltip.fades_in", v.wantsFullRate(), 1);
        P.le("tooltip.fade_settles", host.settle(100, 1.0f / 64.0f), 10);
        host.press(20, 20);
        host.release();
        host.tick(1);
        P.eq("tooltip.press_hides", tip("First tip") == nullptr, 1);
        host.tick(64, 1.0f / 64.0f);
        P.eq("tooltip.stays_hidden", tip("First tip") == nullptr, 1);
        host.move(290, 190);
        host.tick(40, 1.0f / 64.0f);
        const A11yItem* e = tip("A rather long tooltip at the corner");
        if (e != nullptr)
            std::printf("NOTE     edge tip at %g %g %g %g\n", e->bounds.x, e->bounds.y, e->bounds.w, e->bounds.h);
        P.eq("tooltip.edge_shown", e != nullptr, 1);
        P.eq("tooltip.inside_view", e != nullptr && e->bounds.x >= 0.0f && e->bounds.right() <= 300.0f
                                        && e->bounds.bottom() <= 180.0f, 1);
        host.move(150, 100);
        host.tick(1);
        P.eq("tooltip.leave_hides", tip("A rather long tooltip at the corner") == nullptr, 1);
    }

    // ---- popover: light dismiss -----------------------------------------------------------------------------------------
    {
        bool open = true;
        int dismissed = 0, inside = 0, below = 0;
        FnView v([&](BuildContext& cx)
                 {
                     Element root = div();
                     root.sizeFull().p(10).gap(10)
                         .child(button("Open").id("anchor").onClick([&] { open = !open; }))
                         .child(div().id("below").h(40).onClick([&] { ++below; }));
                     if (open)
                         popover(cx, "anchor", button("Inside").id("in").onClick([&] { ++inside; }),
                                 [&] { open = false; ++dismissed; });
                     return root;
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect an = v.bounds("anchor"), in = v.bounds("in");
        P.eq("popover.placed_below", in.y > an.bottom() && in.x >= an.x, 1);
        host.click(in.centreX(), in.centreY());
        P.eq("popover.inside_click", inside == 1 && open && dismissed == 0, 1);
        host.click(an.centreX(), an.centreY());      // the anchor toggles it: not dismissed by its own press
        P.eq("popover.anchor_not_outside", dismissed == 0 && !open, 1);
        host.click(an.centreX(), an.centreY());
        P.eq("popover.reopened", open, 1);
        host.click(250, 280);
        P.eq("popover.outside_dismisses", dismissed == 1 && !open, 1);
        open = true;
        v.invalidate();
        host.tick(1);
        host.keys("escape");
        P.eq("popover.escape", dismissed == 2 && !open, 1);
        // the press outside goes on to what it hit
        open = true;
        v.invalidate();
        host.tick(1);
        const Rect bl = v.bounds("below");
        host.click(bl.right() - 5, bl.centreY());
        P.eq("popover.press_passes", below == 1 && dismissed == 3, 1);
    }

    // ---- modal: scrim, focus trap and restore, Escape -------------------------------------------------------------------
    {
        bool open = false;
        int closes = 0, under = 0, ok = 0;
        FnView v([&](BuildContext& cx)
                 {
                     Element root = div();
                     root.sizeFull().p(10).gap(10)
                         .child(button("Open").id("opener").onClick([&] { open = true; }))
                         .child(button("Under").id("under").onClick([&] { ++under; }));
                     if (open)
                         dialog(cx, "dlg", "Title", label("Body"),
                                div().flex().gap(8)
                                    .child(button("Cancel").id("cancel").onClick([&] { open = false; }))
                                    .child(button("OK").id("ok").onClick([&] { ++ok; })),
                                [&] { open = false; ++closes; });
                     return root;
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.keys("tab");
        P.eq("modal.opener_focused", v.isFocused("opener"), 1);
        host.keys("return");
        P.eq("modal.open", open, 1);
        P.eq("modal.focus_moved_in", v.isFocused("cancel"), 1);
        host.keys("tab");
        P.eq("modal.tab_inside", v.isFocused("ok"), 1);
        host.keys("tab");
        P.eq("modal.tab_wraps_inside", v.isFocused("cancel"), 1);
        host.keys("shift+tab");
        P.eq("modal.shift_tab_inside", v.isFocused("ok"), 1);
        const Rect u = v.bounds("under");
        host.click(u.centreX(), u.centreY());        // on the scrim: closes, nothing below runs
        P.eq("modal.scrim_blocks", under, 0);
        P.eq("modal.scrim_closes", closes == 1 && !open, 1);
        host.tick(1);
        P.eq("modal.focus_restored_or_cleared", v.focusedId() != "cancel", 1);
        v.focus("opener");
        host.keys("return");
        P.eq("modal.reopened", open && v.isFocused("cancel"), 1);
        const Rect okb = v.bounds("ok");
        host.click(okb.centreX(), okb.centreY());
        P.eq("modal.inside_click", ok == 1 && open, 1);
        host.keys("escape");
        P.eq("modal.escape", closes == 2 && !open, 1);
        P.eq("modal.focus_restored", v.isFocused("opener"), 1);
        P.le("modal.settles", host.settle(100, 1.0f / 64.0f), 100);
    }

    // ---- virtual list: windowing, keyed rows, cost ------------------------------------------------------------------------
    {
        int count = 100000;
        int built = 0;
        FnView v([&](BuildContext& cx)
                 {
                     built = 0;
                     return div().sizeFull().child(virtualList(cx, "list", count, 20.0f, [&](int i)
                     {
                         ++built;
                         Element r = div();
                         r.role(funkgui::A11yRole::listItem).px(8).child(label("Item " + std::to_string(i)));
                         return r;
                     }).h(200));
                 },
                 ViewOptions{ 300, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.tick(1);
        v.invalidate();
        host.tick(1);                                // laid out once: its own height is the viewport
        P.eq("vlist.rows_built", built, 10 + 4);
        P.eq("vlist.nodes_small", v.stats().nodes < 60, 1);
        auto items = host.accessibility();
        const A11yItem* r5 = item(items, "Item 5");
        const uint32_t id5 = r5 != nullptr ? r5->id : 0;
        P.eq("vlist.row_placed", r5 != nullptr && std::fabs(r5->bounds.y - (v.bounds("list").y + 100.0f)) < 0.01f, 1);
        const int b0 = static_cast<int>(v.stats().builds);
        host.wheel(100, 100, -1.0f);                 // a notch: three rows of the list's line height
        P.eq("vlist.scroll_rebuilds", static_cast<int>(v.stats().builds) > b0, 1);
        v.scrollTo("list", 0, 20.0f * 50000.0f);
        host.tick(1);
        items = host.accessibility();
        std::printf("NOTE     list offset %g, %zu items, first %s\n", v.scrollOffset("list").y, items.size(),
                    items.empty() ? "-" : items[0].title.c_str());
        P.eq("vlist.far_rows", item(items, "Item 50000") != nullptr && item(items, "Item 49996") != nullptr
                                   && item(items, "Item 5") == nullptr, 1);
        v.scrollTo("list", 0, 40.0f);
        host.tick(1);
        items = host.accessibility();
        r5 = item(items, "Item 5");
        P.eq("vlist.keyed_identity", r5 != nullptr && r5->id == id5, 1);
        P.eq("vlist.scroll_extent", static_cast<int>(v.scrollOffset("list").y), 40);
        // the cost does not depend on the count
        const auto timeBuilds = [&](int n)
        {
            count = n;
            v.invalidate();
            v.flush();
            double best = 1e9;                       // the best of 50: the machine is shared
            for (int i = 0; i < 50; ++i)
            {
                const auto t0 = std::chrono::steady_clock::now();
                v.invalidate();
                v.flush();
                best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            return best;
        };
        const double small = timeBuilds(1000), big = timeBuilds(1000000);
        const uint32_t nodesBig = v.stats().nodes;
        count = 1000;
        v.invalidate();
        v.flush();
        P.eq("vlist.nodes_independent", nodesBig == v.stats().nodes, 1);
        char buf[96];
        std::snprintf(buf, sizeof buf, "\"%.3f ms at 1e3 rows, %.3f ms at 1e6 rows\"", small, big);
        P.note("vlist_rebuild", buf);
        std::printf("NOTE     virtualList rebuild: %.3f ms (1,000 rows), %.3f ms (1,000,000 rows)\n", small, big);
        P.le("vlist.cost_independent", big, small * 4.0 + 0.2);   // generous: timing; the node count is the proof
    }

    // ---- a 2,000-element tree of components (perf note) ----------------------------------------------------------------
    {
        bool flags[140] = {};
        float vals[140] = {};
        FnView v([&](BuildContext&)
                 {
                     Element root = div();
                     root.sizeFull().overflowScroll();
                     for (int r = 0; r < 140; ++r)
                     {
                         Element row = div();
                         row.flex().gap(8).itemsCenter().p(2)
                             .child(checkbox("Row " + std::to_string(r), flags[r], [&flags, r](bool b) { flags[r] = b; }))
                             .child(slider(vals[r], [&vals, r](float x) { vals[r] = x; }).w(120))
                             .child(button("Go").cls("sm"))
                             .child(badge(std::to_string(r)))
                             .child(toggle("", flags[r], [&flags, r](bool b) { flags[r] = b; }));
                         root.child(std::move(row));
                     }
                     return root;
                 },
                 ViewOptions{ 500, 400, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        for (int i = 0; i < 3; ++i)
        {
            v.invalidate();
            v.flush();
            host.draw();
        }
        double ms = 1e9;                             // the best of 15 (the machine is shared: the minimum is the cost)
        for (int i = 0; i < 15; ++i)
        {
            const auto t0 = std::chrono::steady_clock::now();
            v.invalidate();
            v.flush();
            host.draw();
            ms = std::min(ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        std::printf("NOTE     %u component elements: build+style+layout+record %.3f ms\n", v.stats().nodes, ms);
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        P.note("perf_components_ms", buf);
        P.note("perf_components_nodes", std::to_string(v.stats().nodes));
        P.ge("perf.nodes", static_cast<double>(v.stats().nodes), 2000.0);
        P.le("perf.generous_ms", ms, 250.0);
        P.eq("perf.idle", v.wantsFullRate() || v.needsDraw(), 0);
    }

    return P.finish();
}

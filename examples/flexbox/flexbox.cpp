// flexbox: a layout playground and three real layouts, all made by funkgui::ui's flexbox (CSS Flexible Box Level 1,
// in C++, no browser). At the top, a row of numbered items in a container whose flex properties the chips on the left
// switch, item 2 given grow, a basis, a width with and without shrink, or its own alignment, and the rectangles the
// layout computed, read back as text. Below, the same engine making an app shell, a wrapping grid of cards and a modal
// centred over a scrim. Resize the window: everything reflows, and the page scrolls when it no longer fits.
//
// What to look at:
// - flex(), flexDirection(), flexWrap(), justifyContent(), alignItems(), gap(): the container's properties.
// - grow(), shrink0(), basis(), alignSelf(), flex1(), spacer(): an item's.
// - w(ui::pct(30)), maxW(), minW(), h(): sizes, percentages of the parent's.
// - absolute().inset(0): an overlay out of the flow, covering its relative parent (the modal's scrim).
// - View::bounds(id): an element's rectangle at the last layout, read in update(), which builds again when it moved.
// - onMouseEnter/onMouseLeave and onClick: a handler that runs makes the View build again, so changing a member is
//   all a handler does.

#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <cmath>
#include <initializer_list>
#include <string>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class FlexboxView final : public View
{
public:
    // ViewOptions: 1180 x 680 logical px to start, resizable down to 420 x 320, edges on whole px.
    FlexboxView() : View(ViewOptions{ 1180, 680, 420, 320, true, 1.0f }) {}

    // The layout runs after build(), so the readout shows the rectangles of the last layout: update() (each tick,
    // before a rebuild) reads them with bounds() and builds again when they moved (a resize, a chip, another item).
    // build() asks for that tick with requestFrame(): an idle View is not ticked by every host.
    void update(float) override
    {
        const Rect stage = bounds("stage"), item = hovered_ >= 0 ? bounds(itemId(hovered_)) : Rect{};
        if (!same(stage, shownStage_) || !same(item, shownItem_))
        {
            shownStage_ = stage;
            shownItem_ = item;
            invalidate();
        }
    }

    Element build(BuildContext& cx) override
    {
        const Theme& th = cx.theme();
        cx.requestFrame();                                            // one tick after this layout, for update()
        return div().sizeFull().overflowYScroll().bg(th.ground).p(16).gap(14)
            .child(div().flex().flexWrap().itemsCenter().gap(12)
                       .child(text("FLEXBOX").textSize(20).bold().tracking(1))
                       .child(text("click the chips (or Tab and Space); resize the window").textColor(th.ink52)))
            .child(div().flex().flexWrap().gap(16).itemsStart()
                       .child(controls())
                       .child(div().grow().basis(380).gap(8).child(stage()).child(readout())))
            .child(caption("THE SAME ENGINE, THREE LAYOUTS"))
            .child(div().flex().flexWrap().gap(14)
                       .child(frame("APP SHELL: TOOLBAR, SIDEBAR, CONTENT, STATUS BAR", appShell()))
                       .child(frame("CARD GRID: WRAP, GROW, BASIS", cardGrid()))
                       .child(frame("MODAL: ABSOLUTE SCRIM, CENTRED", modal())));
    }

private:
    // ---- The playground's controls: one group of chips per property ----------------------------------------------
    Element caption(const char* s) const { return text(s).textSize(10).tracking(0.6f).textColor(theme().ink52); }

    Element chip(const char* label, bool on) const
    {
        const Theme& th = theme();
        return text(label).focusable().cursor(Cursor::pointingHand).px(8).py(3).rounded(4).textSize(11)
            .bg(on ? th.accent : th.ink16).textColor(on ? th.ground : th.ink70)
            .when(!on, [&th](Element& e) { e.hover([&th](Style& s) { s.bg(th.ink32).textColor(th.ink100); }); });
    }

    // A row of chips that sets `value` to the index of the one clicked.
    Element group(const char* label, std::initializer_list<const char*> names, int& value) const
    {
        auto chips = div().flex().flexWrap().gap(4);
        int index = 0;
        for (const char* name : names)
        {
            chips.child(chip(name, value == index).onClick([&value, index] { value = index; }));
            ++index;
        }
        return div().gap(5).child(caption(label)).child(std::move(chips));
    }

    Element controls()
    {
        return div().w(330).shrink0().gap(10)
            .child(group("FLEX-DIRECTION", { "row", "column", "row-reverse", "column-reverse" }, direction_))
            .child(group("FLEX-WRAP", { "nowrap", "wrap", "wrap-reverse" }, wrap_))
            .child(group("JUSTIFY-CONTENT", { "start", "center", "end", "between", "around", "evenly" }, justify_))
            .child(group("ALIGN-ITEMS", { "stretch", "start", "center", "end" }, align_))
            .child(group("GAP", { "0", "4", "12", "24" }, gap_))
            .child(group("ITEMS", { "3", "5", "8", "12" }, count_))
            .child(group("ITEM 2", { "none", "grow(1)", "basis(40%)", "w(220)", "w(220).shrink0()", "selfEnd()" },
                         special_));
    }

    // ---- The playground ------------------------------------------------------------------------------------------
    static std::string itemId(int i) { return "item-" + std::to_string(i); }

    // Items of different sizes (their padding varies), so that alignment and wrapping show.
    Element item(int i)
    {
        auto e = div().id(itemId(i)).px(10 + (i % 3) * 8).py(6 + (i % 4) * 6).rounded(6).itemsCenter().justifyCenter()
                     .bg(hsl(205.0f + static_cast<float>(i) * 14.0f, 0.55f, 0.48f))
                     .hover([](Style& s) { s.outline(2, white(), -2); })
                     .onMouseEnter([this, i] { hovered_ = i; })
                     .onMouseLeave([this, i] { if (hovered_ == i) hovered_ = -1; })
                     .child(text(std::to_string(i + 1)).bold().textColor(white()));
        if (i == 1)                                                   // item 2: the one the last group changes
        {
            e.border(2, white());
            switch (special_)
            {
                case 1: e.grow(1); break;
                case 2: e.basis(pct(40)); break;
                case 3: e.w(220); break;
                case 4: e.w(220).shrink0(); break;
                case 5: e.selfEnd(); break;
                default: break;
            }
        }
        return e;
    }

    Element stage()
    {
        const FlexDirection directions[] = { FlexDirection::row, FlexDirection::column, FlexDirection::rowReverse,
                                             FlexDirection::columnReverse };
        const FlexWrap wraps[] = { FlexWrap::nowrap, FlexWrap::wrap, FlexWrap::wrapReverse };
        const FlexAlign justifies[] = { FlexAlign::start, FlexAlign::center, FlexAlign::end, FlexAlign::spaceBetween,
                                        FlexAlign::spaceAround, FlexAlign::spaceEvenly };
        const FlexAlign aligns[] = { FlexAlign::stretch, FlexAlign::start, FlexAlign::center, FlexAlign::end };
        const float gaps[] = { 0.0f, 4.0f, 12.0f, 24.0f };
        const int counts[] = { 3, 5, 8, 12 };

        auto box = div().id("stage").flex().flexDirection(directions[direction_]).flexWrap(wraps[wrap_])
                       .justifyContent(justifies[justify_]).alignItems(aligns[align_]).gap(gaps[gap_])
                       .h(260).p(10).rounded(8).overflowHidden().border(1, theme().ink32)
                       .bg(funkgui::mix(theme().ground, theme().ink16, 0.4f));
        for (int i = 0; i < counts[count_]; ++i)
            box.child(item(i));
        return box;
    }

    static std::string describe(const char* what, const Rect& r)
    {
        char s[96];
        std::snprintf(s, sizeof s, "%s at (%.0f, %.0f), %.0f \xC3\x97 %.0f", what, static_cast<double>(r.x),
                      static_cast<double>(r.y), static_cast<double>(r.w), static_cast<double>(r.h));
        return s;
    }

    Element readout() const
    {
        const Theme& th = theme();
        return div().gap(3).px(2)
            .child(text(describe("stage", shownStage_)).nowrap().ellipsis().tabular().textColor(th.ink70))
            .child(text(hovered_ >= 0 ? describe(("item " + std::to_string(hovered_ + 1)).c_str(), shownItem_)
                                      : std::string("hover an item to read its rectangle"))
                       .nowrap().ellipsis().tabular().textColor(hovered_ >= 0 ? th.accent : th.ink32));
    }

    // ---- Three real layouts ----------------------------------------------------------------------------------------
    Element frame(const char* title, Element content) const
    {
        return div().grow().basis(320).minW(260).h(240).gap(6).child(caption(title)).child(std::move(content));
    }

    Element line(Length width) const { return div().w(width).h(7).rounded(3).bg(theme().ink16); }

    Element appShell() const
    {
        const Theme& th = theme();
        const Col panel = funkgui::mix(th.ground, th.ink16, 0.5f);
        auto dot = [](Col c) { return div().size(9).roundedFull().bg(c); };
        auto nav = div().w(pct(32)).maxW(130).p(8).gap(6).bg(panel).borderR(1, th.ink16);
        for (const char* name : { "Inbox", "Drafts", "Sent", "Archive" })
            nav.child(text(name).px(6).py(2).rounded(3).textSize(11).when(name[0] == 'I', [&th](Element& e)
                                                                           { e.bg(th.accentDim); }));
        auto content = div().flex1().p(10).gap(7).child(text("Weekly report").bold());
        for (int i = 0; i < 6; ++i)
            content.child(line(pct(static_cast<float>(95 - (i * 23) % 40))));
        return div().flex1().rounded(6).overflowHidden().border(1, th.ink32)
            .child(div().flex().itemsCenter().gap(5).h(28).px(8).bg(panel).borderB(1, th.ink16)
                       .child(dot(rgb(0xef4444))).child(dot(rgb(0xf59e0b))).child(dot(rgb(0x22c55e)))
                       .child(text("Mail").ml(8).textSize(11))
                       .child(spacer())
                       .child(text("New").textSize(11).px(8).py(1).rounded(3).bg(th.accent).textColor(th.ground)))
            .child(div().flex().flex1().child(std::move(nav)).child(std::move(content)))
            .child(div().flex().itemsCenter().h(20).px(8).bg(panel).borderT(1, th.ink16)
                       .child(text("Ready").textSize(10).textColor(th.ink52)).child(spacer())
                       .child(text("12 messages").textSize(10).textColor(th.ink52)));
    }

    Element cardGrid() const
    {
        auto grid = div().flex1().flex().flexWrap().contentStart().gap(6).p(6).rounded(6).overflowYScroll()
                        .border(1, theme().ink32);
        for (int i = 0; i < 10; ++i)
            grid.child(div().grow().basis(84).h(52).p(6).rounded(5)
                           .bg(hsl(150.0f + 21.0f * static_cast<float>(i), 0.45f, 0.42f))
                           .child(text("Card " + std::to_string(i + 1)).textSize(11).textColor(white())));
        return grid;
    }

    Element modal() const
    {
        const Theme& th = theme();
        auto page = div().flex1().relative().p(10).gap(7).rounded(6).overflowHidden().border(1, th.ink32);
        for (int i = 0; i < 9; ++i)
            page.child(line(pct(static_cast<float>(90 - (i * 17) % 45))));
        return std::move(page).child(
            div().absolute().inset(0).bg(rgba(0, 0, 0, 0.55f)).flex().itemsCenter().justifyCenter()   // the scrim
                .child(div().w(pct(75)).maxW(260).p(12).gap(8).rounded(8).bg(th.ground).border(1, th.ink32)
                           .shadow(0, 8, 24, rgba(0, 0, 0, 0.5f))
                           .child(text("Discard changes?").bold())
                           .child(text("The draft will be lost.").textSize(11).textColor(th.ink52))
                           .child(div().flex().justifyEnd().gap(6)
                                      .child(text("Cancel").textSize(11).px(8).py(3).rounded(4).bg(th.ink16))
                                      .child(text("Discard").textSize(11).px(8).py(3).rounded(4).bg(th.accent)
                                                 .textColor(th.ground)))));
    }

    static bool same(const Rect& a, const Rect& b)
    {
        return std::abs(a.x - b.x) < 0.5f && std::abs(a.y - b.y) < 0.5f && std::abs(a.w - b.w) < 0.5f
            && std::abs(a.h - b.h) < 0.5f;
    }

    int direction_ = 0, wrap_ = 1, justify_ = 0, align_ = 0, gap_ = 2, count_ = 2, special_ = 0;
    int hovered_ = -1;                                                // the item under the pointer, or -1
    Rect shownStage_{}, shownItem_{};                                 // what the readout shows
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the View headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <memory>

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: flexbox";
    // The App owns the View (a ui::View is a funkgui::Panel): it closes it before it is destroyed.
    if (app.open(std::make_unique<FlexboxView>(), window) == nullptr)
    {
        std::fprintf(stderr, "flexbox: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

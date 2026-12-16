// FUNKGUI_TEST name=fg.ui.element timeout=60 gpu=0
//
// fg.ui.element: ui::Element as a builder value (ui/Element.h). The element functions' kinds and type names; inline
// styles through Styled's setters; identity (id, key, type) and classes as read back; children by value, from
// ranges (moved or copied), initializer lists, childIf, when and the text shorthand; deep copies; refinements and
// handlers kept; the block-like default as a View computes it (no flex(): a column; flex(): a row; flexCol() after
// flex(): a column; a rule's flex(): a row); spacer(); the brief's example compiles with both using-directives inside
// a View. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>

#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;

using namespace funkgui;
using namespace funkgui::ui;

namespace
{
    // The brief's example: `text`, `div`, `rgb` and `Cursor` resolve inside a View with both using-directives.
    class Counter final : public View
    {
    public:
        int count = 0;
        Counter() : View(ViewOptions{ 240, 160, 0, 0, false, 1.0f }) {}
        Element build(BuildContext& cx) override
        {
            auto row = div().flex().flexRow().gap(8).itemsCenter();
            for (int i = 0; i < 3; ++i)
                row.child(div().size(24).rounded(12).bg(i < count % 4 ? rgb(0x3b82f6) : rgb(0x334155)));
            return div().flex().flexCol().gap(12).p(16).sizeFull().bg(cx.theme().ground)
                .child(text("Count: " + std::to_string(count)).textSize(18))
                .child(std::move(row))
                .child(div().id("inc").cls("btn").px(12).py(6).rounded(6).bg(rgb(0x2563eb))
                           .hover([](Style& s) { s.bg(rgb(0x1d4ed8)); })
                           .cursor(Cursor::pointingHand)
                           .onClick([this](const ClickEvent&) { ++count; })
                           .child(text("Increment")));
        }
    };

    FlexDirection directionOf(Element e, const char* sheetRule = nullptr)
    {
        if (sheetRule != nullptr)
            StyleSheet::global().rule(sheetRule).flex();
        uitest::FnView v([&e](BuildContext&) { return div().child(Element(e).id("probe")); },
                         ViewOptions{ 50, 50, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const FlexDirection d = v.computedStyle("probe")->layout.flexDirection;
        StyleSheet::global().clear();
        return d;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.element", "", argc, argv);

    // ---- kinds and type names ------------------------------------------------------------------------------------
    P.eq("kind.div", div().kind() == ElementKind::div && div().typeName() == "div", 1);
    P.eq("kind.text", ui::text("hi").kind() == ElementKind::text && ui::text("hi").textValue() == "hi", 1);
    P.eq("kind.image", ui::image(7).kind() == ElementKind::image && ui::image(7).typeName() == "image", 1);
    P.eq("kind.canvas", ui::canvas(nullptr).kind() == ElementKind::canvas, 1);
    P.eq("kind.custom_type", div().type("button").typeName() == "button", 1);
    P.eq("kind.empty_is_div", Element().kind() == ElementKind::div && Element().childCount() == 0, 1);
    {
        Element s = spacer();
        P.eq("spacer.flex1", s.style().layout.flexGrow == 1.0f && s.style().layout.flexBasis == pct(0.0f), 1);
    }

    // ---- inline style and identity ---------------------------------------------------------------------------------
    {
        Element e = div().id("main").key(3).cls("a  b").cls("c").w(120).px(8).bg(rgb(0x102030)).disabled();
        P.eq("style.width", e.style().layout.width == Length(120), 1);
        P.eq("style.marked", e.style().has(Prop::width) && e.style().has(Prop::paddingLeft)
                                 && !e.style().has(Prop::paddingTop), 1);
        P.eq("style.bg", e.style().visual.background.r == 0x10, 1);
        P.eq("identity.id", e.idName() == "main", 1);
        P.eq("classes.all", e.hasClass("a") && e.hasClass("b") && e.hasClass("c") && !e.hasClass("d"), 1);
        P.eq("classes.no_empty", !e.hasClass(""), 1);
    }

    // ---- children ------------------------------------------------------------------------------------------------
    {
        std::vector<Element> items;
        for (int i = 0; i < 4; ++i)
            items.push_back(ui::text(std::to_string(i)));
        Element copied = div().children(items);
        P.eq("children.lvalue_range_copies", copied.childCount() == 4 && items.size() == 4
                                                 && items[0].kind() == ElementKind::text, 1);
        Element moved = div().children(std::move(items));
        P.eq("children.rvalue_range_moves", moved.childCount() == 4 && moved.childAt(3).textValue() == "3", 1);
        Element list = div().children({ ui::text("a"), ui::text("b") });
        P.eq("children.initializer_list", list.childCount() == 2 && list.childAt(1).textValue() == "b", 1);
        Element cond = div().childIf(true, div()).childIf(false, div()).when(true, [](Element& e) { e.cls("on"); })
                           .when(false, [](Element& e) { e.cls("off"); });
        P.eq("children.child_if", cond.childCount(), 1);
        P.eq("children.when", cond.hasClass("on") && !cond.hasClass("off"), 1);
        Element sh = div().child("label");
        P.eq("children.text_shorthand", sh.childCount() == 1 && sh.childAt(0).kind() == ElementKind::text
                                            && sh.childAt(0).textValue() == "label", 1);
    }

    // ---- copies and moves ----------------------------------------------------------------------------------------
    {
        int hits = 0;
        Element a = div().id("x").child(ui::text("t")).onClick([&hits] { ++hits; }).hover([](Style& s) { s.w(3); });
        Element b = a;                               // deep
        Element c = std::move(a);
        P.eq("copy.deep", b.childCount() == 1 && b.idName() == "x" && b.childAt(0).textValue() == "t", 1);
        P.eq("move.leaves_empty", a.data() == nullptr && c.idName() == "x", 1);
        P.eq("copy.independent", b.data() != c.data() && b.childAt(0).data() != c.childAt(0).data(), 1);
    }

    // ---- the block-like default ------------------------------------------------------------------------------------
    P.eq("block.default_column", directionOf(div()) == FlexDirection::column, 1);
    P.eq("block.flex_row", directionOf(div().flex()) == FlexDirection::row, 1);
    P.eq("block.flex_then_col", directionOf(div().flex().flexCol()) == FlexDirection::column, 1);
    P.eq("block.explicit_row", directionOf(div().flexRow()) == FlexDirection::row, 1);
    P.eq("block.rule_flex_row", directionOf(div().cls("tb"), ".tb") == FlexDirection::row, 1);
    P.eq("block.flex1_stays_column", directionOf(div().flex1()) == FlexDirection::column, 1);

    // ---- the brief's example runs -------------------------------------------------------------------------------------
    {
        Counter v;
        HeadlessHost host(v, 0, 1.0f);
        const Rect b = v.bounds("inc");
        host.click(b.centreX(), b.centreY());
        host.click(b.centreX(), b.centreY());
        P.eq("example.clicks", v.count, 2);
        host.move(b.centreX(), b.centreY());
        P.eq("example.cursor", static_cast<int>(host.cursor()), static_cast<int>(Cursor::pointingHand));
        P.eq("example.hover_style", v.computedStyle("inc")->visual.background.b == 0xd8, 1);
    }

    return P.finish();
}

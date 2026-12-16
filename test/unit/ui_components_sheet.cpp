// FUNKGUI_TEST name=fg.ui.components.sheet timeout=120 gpu=0
//
// fg.ui.components.sheet: every component of ui/Components.h in each of its states (rest, hover, active, focus,
// disabled, checked) in both themes, written to ui-components-graphite.png and ui-components-paper.png in the test's
// directory for a person (or an agent) to look at. The hover, active and focus columns are made by the default rules
// themselves: each rule of StyleSheet::defaults() whose selector names :hover, :active or :focus-visible is copied into
// the View's sheet with that pseudo-class replaced by a class (.is-hover, .is-active, .is-focus) that the cells carry,
// so the columns show exactly what the real states draw. Then the overlays (a tooltip, a popover, a dialog) in
// ui-components-overlays-<theme>.png. Spec rows only: the frames draw, nothing is missing, the files are written.

#include "text_fixtures.h"
#include "ui_testkit.h"

#include "../../src/ui/SheetIndex.h"

#include <funkgui/media/Svg.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/Fonts.h>

#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using uitest::FnView;

namespace
{
    const char* kIcon = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" width="16" height="16">
        <path d="M8 2v12M2 8h12" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" fill="none"/></svg>)";

    // `sel` with the pseudo-class `pseudo` (exactly: ":focus" is not ":focus-visible") replaced by `cls`, or "".
    std::string replaced(std::string sel, std::string_view pseudo, std::string_view cls)
    {
        bool any = false;
        for (size_t at = sel.find(pseudo); at != std::string::npos; at = sel.find(pseudo, at))
        {
            const size_t end = at + pseudo.size();
            if (end < sel.size() && (sel[end] == '-' || (sel[end] >= 'a' && sel[end] <= 'z')))
            {
                at = end;
                continue;
            }
            sel.replace(at, pseudo.size(), cls);
            at += cls.size();
            any = true;
        }
        return any ? sel : std::string();
    }

    // Rewrites StyleSheet::defaults() in place, in its order: each selector that names :hover, :active, :focus or
    // :focus-visible gains a twin with the pseudo-class replaced by a class (.is-hover, .is-active, .is-focus), so a
    // cell with the class draws what the state draws, through the same rules at the same place in the cascade.
    void forceStates()
    {
        struct Saved
        {
            std::string sel;
            Style style;
            RuleFn fn;
        };
        std::vector<Saved> saved;
        for (const Rule& r : StyleSheet::defaults().state().rules)
            saved.push_back({ r.selectorText(), r.style(), r.function() });
        StyleSheet::defaults().clear();
        const std::pair<const char*, const char*> map[] = { { ":hover", ".is-hover" }, { ":active", ".is-active" },
                                                            { ":focus-visible", ".is-focus" },
                                                            { ":focus", ".is-focus" } };
        for (const Saved& sv : saved)
        {
            std::string list;
            size_t from = 0;
            while (from <= sv.sel.size())
            {
                size_t comma = sv.sel.find(',', from);
                if (comma == std::string::npos)
                    comma = sv.sel.size();
                const std::string part = sv.sel.substr(from, comma - from);
                list += (list.empty() ? "" : ",") + part;
                for (const auto& [pseudo, cls] : map)
                    if (const std::string twin = replaced(part, pseudo, cls); !twin.empty())
                        list += "," + twin;
                from = comma + 1;
            }
            Rule& copy = StyleSheet::defaults().rule(list, sv.fn);
            copy.styleRef().refine(sv.style);
        }
    }

    Element cellLabel(std::string s)
    {
        Element e = label(std::move(s));
        e.textSize(11).textColor(funkgui::Col{ 128, 128, 128, 255 }).w(84).shrink0();
        return e;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.components.sheet", "", argc, argv);
    funkgui::media::SvgPicture icon = funkgui::media::SvgPicture::parse(kIcon);
    P.eq("icon.parsed", static_cast<bool>(icon), 1);

    const char* states[] = { "rest", "hover", "active", "focus", "disabled", "checked" };
    const char* classes[] = { "", "is-hover", "is-active", "is-focus", "", "" };

    const uint16_t inter = funkgui::fonts::load({ text_fixtures::latinTtf, sizeof text_fixtures::latinTtf }, "inter");
    P.eq("inter.loaded", inter != 0, 1);
    for (int pass = 0; pass < 4; ++pass)
    {
        const int theme = pass % 2;
        const bool useInter = pass >= 2;             // the same sheet with a proportional face as the View's default
        StyleSheet::global().set("font", useInter ? static_cast<float>(inter) : 0.0f);
        float sliderV = 0.35f;
        std::string typed = "Hello, world";
        FnView v([&](BuildContext& cx)
        {
            Element grid = div();
            grid.flex().flexCol().gap(14).p(20).sizeFull().bg(cx.theme().ground);
            {
                Element head = div();
                head.flex().gap(12).child(cellLabel(""));
                for (const char* s : states)
                {
                    Element h = label(s);
                    h.w(150).textSize(11).textColor(cx.theme().ink52);
                    head.child(std::move(h));
                }
                grid.child(std::move(head));
            }
            // One row: `make(column)` builds the cell of each state column.
            const auto row = [&](const char* name, const std::function<Element(int)>& make)
            {
                Element r = div();
                r.flex().gap(12).itemsCenter().minH(30).child(cellLabel(name));
                for (int c = 0; c < 6; ++c)
                {
                    Element cell = div();
                    cell.flex().w(150).itemsCenter();
                    Element e = make(c);
                    if (classes[c][0] != 0)
                        e.cls(classes[c]);
                    if (c == 4)
                        e.disabled();
                    cell.child(std::move(e));
                    r.child(std::move(cell));
                }
                grid.child(std::move(r));
            };
            row("button", [&](int) { return button("Button"); });
            row("primary", [&](int) { Element b = button("Save"); b.cls("primary"); return b; });
            row("ghost", [&](int) { Element b = button("Ghost"); b.cls("ghost"); return b; });
            row("danger", [&](int) { Element b = button("Delete"); b.cls("danger"); return b; });
            row("icon", [&](int c)
            {
                if (c % 2 == 0)
                    return button(icon, "Add");
                return iconButton(icon, "Add");
            });
            row("checkbox", [&](int c) { return checkbox("Check", c == 5, [](bool) {}); });
            row("radio", [&](int c) { return radio("Radio", c == 5, [] {}); });
            row("toggle", [&](int c) { return toggle("Switch", c == 5, [](bool) {}); });
            row("slider", [&](int c)
            {
                Element s = slider(c == 5 ? 0.8f : sliderV, [&](float x) { sliderV = x; });
                s.w(130);
                return s;
            });
            row("progress", [&](int c)
            {
                Element p = c == 5 ? progressIndeterminate() : progress(0.6f);
                p.w(130);
                return p;
            });
            row("textinput", [&](int c)
            {
                const std::string id = "ti" + std::to_string(c);
                Element t = textInput(cx, id, c == 0 || c == 4 ? std::string() : typed,
                                      [&](const std::string& s) { typed = s; },
                                      TextInputOptions{ "Placeholder", c == 5, 0, {}, {} });
                t.w(140).minW(0);
                return t;
            });
            row("select", [&](int c)
            {
                Element s = select(cx, c % 3, { "Linear", "Exponential", "Log" }, [](int) {});
                s.w(140);
                return s;
            });
            row("badge", [&](int c)
            {
                const char* cls[] = { "", "accent", "danger", "outline", "", "" };
                Element b = badge(c == 0 ? "Badge" : (c == 1 ? "New" : (c == 2 ? "Error" : "v0.29")));
                if (cls[c][0] != 0)
                    b.cls(cls[c]);
                return b;
            });
            grid.child(div().flex().gap(12).child(cellLabel("tabs"))
                           .child(tabs(cx, "tabs", 1, { "General", "Audio", "Advanced" }, [](int) {},
                                       label("The active tab's panel")).w(420)));
            grid.child(div().flex().gap(12).child(cellLabel("separator")).child(separator().w(420)));
            return grid;
        },
        ViewOptions{ 1060, 720, 0, 0, false, 1.0f });
        if (pass == 0)
            forceStates();
        // the View's built-in focus ring, below every sheet, for the forced focus
        StyleSheet::defaults().rule(".is-focus", [](Style& s, const Tokens& t) { s.outline(2.0f, t.color("focus"), 2.0f); });
        StyleSheet::defaults().rule("textinput.is-focus, progress.is-focus, badge.is-focus").outlineNone();
        HeadlessHost host(v, theme, 1.0f);
        host.tick(2);
        v.focus("ti3/field");                       // nothing: a canvas is not focusable, but the caret shows on focus
        v.focus("ti3");
        host.tick(1);
        const funkgui::PrimList& l = host.draw();
        const std::string name = std::string("ui-components-") + (theme == 0 ? "graphite" : "paper")
                               + (useInter ? "-inter" : "") + ".png";
        const std::string k = std::to_string(pass);
        P.eq(("sheet.wrote." + k).c_str(), host.writePng(name.c_str()), 1);
        P.eq(("sheet.glyphs." + k).c_str(), l.missingGlyphs, 0);
        P.ge(("sheet.prims." + k).c_str(), static_cast<double>(l.prims.size()), 120.0);
        P.eq(("sheet.runs." + k).c_str(), l.textRuns.empty() ? 0 : 1, useInter ? 1 : 0);
    }

    StyleSheet::global().set("font", 0.0f);

    // ---- overlays: a tooltip and a popover, then a dialog ----------------------------------------------------------
    for (int theme = 0; theme < 2; ++theme)
        for (int pass = 0; pass < 2; ++pass)
        {
            FnView v([&](BuildContext& cx)
            {
                Element root = div();
                root.flex().flexCol().gap(16).p(24).sizeFull().bg(cx.theme().ground);
                root.child(div().flex().gap(12)
                               .child(button("Hover me").id("tip").tooltip("Saves the preset to disk"))
                               .child(button("Options").id("pop")));
                root.child(label("A paragraph of text under the overlays, to show what a scrim does to it."));
                if (pass == 0)
                    popover(cx, "pop", div().flex().flexCol().gap(8)
                                           .child(checkbox("Auto-save", true, [](bool) {}))
                                           .child(toggle("Snap to grid", false, [](bool) {})), [] {});
                else
                    dialog(cx, "dlg", "Discard changes?",
                           label("The preset has unsaved changes. Discarding them cannot be undone."),
                           div().flex().gap(8).child(button("Cancel").cls("ghost")).child(button("Discard").cls("danger")),
                           [] {});
                return root;
            },
            ViewOptions{ 560, 300, 0, 0, false, 1.0f });
            HeadlessHost host(v, theme, 1.0f);
            host.move(60, 36);
            host.tick(40, 1.0f / 64.0f);            // past the tooltip's delay (it needs no full rate meanwhile)
            host.settle(200, 1.0f / 64.0f);
            const funkgui::PrimList& l = host.draw();
            const std::string name = std::string(pass == 0 ? "ui-components-popover-" : "ui-components-dialog-")
                                   + (theme == 0 ? "graphite" : "paper") + ".png";
            const std::string k = std::to_string(theme) + "." + std::to_string(pass);
            P.eq(("overlays.wrote." + k).c_str(), host.writePng(name.c_str()), 1);
            P.eq(("overlays.glyphs." + k).c_str(), l.missingGlyphs, 0);
        }
    return P.finish();
}

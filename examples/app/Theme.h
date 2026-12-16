#pragma once

// Theme.h: how Notes looks, in one place. A style sheet of class rules (built in C++, no CSS text), two token sets
// (dark and light) that the rules read, the face (Inter, else the bundled one) and the icons. NotesView.cpp names
// classes and almost never a colour, so changing the look is editing this file.
//
// What to look at:
// - palette(dark, font): the palette as named values. The rules are functions of the tokens
//   (`s.rule(".row:selected", [](Style& st, const Tokens& t) { ... })`), so switching theme is one setTokens() and no
//   rule is rebuilt. "font" is a token too: the View's whole tree inherits it.
// - fillSheet(sheet): pseudo-states (:hover, :selected, :focus-visible, :disabled), descendant selectors, transitions
//   on everything interactive (`transition(0.12f)`), and the components' own types (button, textinput, badge,
//   virtuallist) restyled where the defaults do not suit.
// - Icons: tiny hand-written SVGs that stroke with currentColor, so each takes the text colour of the element that
//   shows it. One SvgPicture per place an icon is drawn in a given colour: a picture drawn in two colours at once shows
//   the last one (a known gap of this release), so the sidebar keeps a muted and a selected copy of each icon.

#include <funkgui/media/Svg.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextStyle.h>
#include <funkgui/ui/Ui.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace notes
{
    namespace ui = funkgui::ui;

    // Inter from `file` (or the face already loaded under that name); 0, the bundled face, when it is absent.
    inline uint16_t loadInter(const std::filesystem::path& file)
    {
        if (const uint16_t id = funkgui::fonts::find("Inter"))
            return id;
        return funkgui::fonts::loadFile(file.string().c_str(), "Inter");
    }

    // The palette. The theme's own names (ground, ink100 ... ink16, accent, accentDim, focus) are read by the
    // components' default rules too; the others are this application's.
    inline ui::Tokens palette(bool dark, uint16_t font)
    {
        using ui::rgb;
        ui::Tokens t;
        if (dark)
            t.set("ground", rgb(0x18191c)).set("sidebar", rgb(0x1e1f23)).set("listBg", rgb(0x1b1c1f))
             .set("ink100", rgb(0xe9e9eb)).set("ink70", rgb(0xb4b6bb)).set("ink52", rgb(0x8b8e95))
             .set("ink32", rgb(0x5d6068)).set("ink16", rgb(0x2c2e33)).set("line", rgb(0x2a2c30))
             .set("accent", rgb(0xe8b04a)).set("accentDim", rgb(0x5a4520)).set("onAccent", rgb(0x1f1606))
             .set("rowHover", rgb(0x232428)).set("rowSelected", rgb(0x2f2a20)).set("inputBg", rgb(0x202125))
             .set("popoverBg", rgb(0x25262a)).set("surface", rgb(0x25262a)).set("surfaceHover", rgb(0x2d2e33))
             .set("surfaceActive", rgb(0x34353a)).set("border", rgb(0x34363b)).set("borderHover", rgb(0x45474d))
             .set("danger", rgb(0xe5534b)).set("dangerHover", rgb(0xf0645c)).set("shadow", ui::rgba(0, 0, 0, 0.45f))
             .set("scrim", ui::rgba(8, 8, 10, 0.55f));
        else
            t.set("ground", rgb(0xfcfbf9)).set("sidebar", rgb(0xf3f1ed)).set("listBg", rgb(0xf8f7f4))
             .set("ink100", rgb(0x1d1d1f)).set("ink70", rgb(0x4a4a4f)).set("ink52", rgb(0x76767c))
             .set("ink32", rgb(0xa8a8ad)).set("ink16", rgb(0xe6e4df)).set("line", rgb(0xe7e5e0))
             .set("accent", rgb(0xb8740c)).set("accentDim", rgb(0xf3dfb8)).set("onAccent", rgb(0xffffff))
             .set("rowHover", rgb(0xefede8)).set("rowSelected", rgb(0xf6e8cc)).set("inputBg", rgb(0xffffff))
             .set("popoverBg", rgb(0xffffff)).set("surface", rgb(0xffffff)).set("surfaceHover", rgb(0xf3f1ed))
             .set("surfaceActive", rgb(0xe9e6e0)).set("border", rgb(0xdcdad4)).set("borderHover", rgb(0xc8c5be))
             .set("danger", rgb(0xd1433b)).set("dangerHover", rgb(0xb8362f)).set("shadow", ui::rgba(40, 30, 10, 0.16f))
             .set("scrim", ui::rgba(30, 28, 24, 0.28f));
        t.set("focus", t.color("accent")).set("font", static_cast<float>(font)).set("radius", 6.0f);
        return t;
    }

    // The note's body. The text area draws with the bundled monospaced face whatever this says (README.md, "What the
    // library lacks"), so this is its size and weight only.
    inline funkgui::TextStyle bodyFont()
    {
        funkgui::TextStyle t;
        t.px = 14.0f;
        return t;
    }

    inline void fillSheet(ui::StyleSheet& s)
    {
        using ui::Style;
        using T = const ui::Tokens&;
        using Cur = funkgui::Cursor;
        const auto c = [](T t, const char* name) { return t.color(name); };

        // ---- the shell ---------------------------------------------------------------------------------------------
        s.rule(".app", [c](Style& st, T t) { st.sizeFull().bg(c(t, "ground")).textColor(c(t, "ink100")).textSize(13); });
        s.rule(".toolbar", [c](Style& st, T t)
               { st.flex().itemsCenter().gap(4).h(48).px(10).shrink0().borderB(1, c(t, "line")); });
        s.rule(".toolbar .brand").textSize(14).bold().px(6);
        s.rule("textinput.search").w(260).minW(120).shrink();
        s.rule(".search-icon", [c](Style& st, T t) { st.size(15).shrink0().textColor(c(t, "ink52")); });
        s.rule(".body").flex().flex1().minH(0);
        s.rule(".statusbar", [c](Style& st, T t)
               { st.flex().itemsCenter().gap(14).h(26).px(14).shrink0().borderT(1, c(t, "line")).textSize(11)
                     .textColor(c(t, "ink52")).tabular(); });
        s.rule(".statusbar .dirty", [c](Style& st, T t) { st.textColor(c(t, "accent")); });

        // ---- sidebar -----------------------------------------------------------------------------------------------
        s.rule(".sidebar", [c](Style& st, T t)
               { st.shrink0().overflowHidden().bg(c(t, "sidebar")).borderR(1, c(t, "line")); });
        s.rule(".side-inner").w(220).py(10).gap(1);
        s.rule(".side-heading", [c](Style& st, T t)
               { st.textSize(11).bold().tracking(0.4f).textColor(c(t, "ink52")).px(16).pt(14).pb(6); });
        s.rule(".side-item", [c](Style& st, T t)
               { st.flex().itemsCenter().gap(9).h(30).px(10).mx(8).rounded(6).textColor(c(t, "ink70"))
                     .cursor(Cur::pointingHand).transition(0.12f); });
        s.rule(".side-item:hover", [c](Style& st, T t) { st.bg(c(t, "rowHover")).textColor(c(t, "ink100")); });
        s.rule(".side-item:selected", [c](Style& st, T t) { st.bg(c(t, "rowSelected")).textColor(c(t, "ink100")); });
        s.rule(".side-item:focus-visible").outlineOffset(-2);
        s.rule(".side-icon", [c](Style& st, T t) { st.size(16).shrink0().textColor(c(t, "ink52")); });
        s.rule(".side-icon.on", [c](Style& st, T t) { st.textColor(c(t, "accent")); });
        s.rule(".side-label").flex1().nowrap().ellipsis();
        s.rule(".count", [c](Style& st, T t) { st.textSize(11).tabular().textColor(c(t, "ink52")); });

        // ---- the list ----------------------------------------------------------------------------------------------
        s.rule(".list-pane", [c](Style& st, T t) { st.shrink0().minH(0).bg(c(t, "listBg")).borderR(1, c(t, "line")); });
        s.rule(".list-head").flex().itemsCenter().gap(8).h(44).px(16).shrink0();
        s.rule(".list-title").bold().textSize(14);
        s.rule("virtuallist.list").flex1().minH(0);
        s.rule("virtuallist.list:focus-visible").outlineOffset(-2);
        s.rule(".row", [c](Style& st, T t)
               { st.sizeFull().justifyCenter().gap(3).pl(13).pr(14).borderL(3, ui::transparent())
                     .borderB(1, c(t, "line")).cursor(Cur::pointingHand).transition(0.12f); });
        s.rule(".row:hover", [c](Style& st, T t) { st.bg(c(t, "rowHover")); });
        s.rule(".row:selected", [c](Style& st, T t)
               { st.bg(c(t, "rowSelected")).borderColorL(c(t, "accent")); });
        s.rule(".row-top").flex().itemsCenter().gap(6);
        s.rule(".row-title").flex1().bold().nowrap().ellipsis();
        s.rule(".row-pin", [c](Style& st, T t) { st.size(13).shrink0().textColor(c(t, "accent")); });
        s.rule(".row-snippet", [c](Style& st, T t) { st.nowrap().ellipsis().textSize(12).textColor(c(t, "ink52")); });
        s.rule(".row-meta", [c](Style& st, T t) { st.flex().gap(8).textSize(11).textColor(c(t, "ink32")); });
        s.rule(".row-meta .row-tag", [c](Style& st, T t) { st.textColor(c(t, "accent")); });

        // ---- the editor --------------------------------------------------------------------------------------------
        s.rule(".editor").flex1().minW(0).minH(0);
        s.rule(".editor-head").gap(10).px(28).pt(18).pb(6).shrink0();
        s.rule(".editor-tools").flex().itemsCenter().gap(4);
        s.rule(".editor-tools .when", [c](Style& st, T t) { st.flex1().textSize(11).textColor(c(t, "ink52")); });
        s.rule("textinput.note-title", [](Style& st, T) { st.h(40).px(0).border(0).bg(ui::transparent()).textSize(22).bold(); });
        s.rule(".tags").flex().flexWrap().itemsCenter().gap(6);
        s.rule("badge.tag", [c](Style& st, T t)
               { st.flex().itemsCenter().gap(4).pl(8).pr(4).h(22).textSize(12).bg(c(t, "rowSelected"))
                     .textColor(c(t, "ink100")).transition(0.12f); });
        s.rule(".tag-x", [c](Style& st, T t)
               { st.size(16).p(2).rounded(8).textColor(c(t, "ink52")).cursor(Cur::pointingHand).transition(0.12f); });
        s.rule(".tag-x:hover", [c](Style& st, T t) { st.bg(c(t, "surfaceHover")); });
        s.rule("button.add-tag", [c](Style& st, T t) { st.h(22).px(8).textSize(12).textColor(c(t, "ink52")); });
        s.rule(".attachment", [c](Style& st, T t)
               { st.maxH(180).maxW(ui::pct(100.0f)).rounded(8).border(1, c(t, "line")).selfStart(); });
        s.rule("textarea.note-body").flex1().minH(120).mx(22).mb(8);
        s.rule(".tag-pop").w(240).gap(8).p(2);
        s.rule(".tag-pop .hint", [c](Style& st, T t) { st.textSize(11).textColor(c(t, "ink52")); });
        s.rule(".suggestions").flex().flexWrap().gap(6);

        // ---- empty states, dialogs, the toast ------------------------------------------------------------------------
        s.rule(".empty").flex1().itemsCenter().justifyCenter().gap(10).p(24);
        s.rule(".empty-icon", [c](Style& st, T t) { st.size(44).textColor(c(t, "ink32")); });
        s.rule(".empty-title").textSize(16).bold();
        s.rule(".empty-hint", [c](Style& st, T t) { st.textColor(c(t, "ink52")).textCenter().maxW(300).lineHeight(1.4f); });
        s.rule("dialog").w(380);
        s.rule(".toast", [c](Style& st, T t)
               { st.w(300).gap(8).px(16).py(12).rounded(10).bg(c(t, "popoverBg")).border(1, c(t, "border"))
                     .shadow(0, 8, 24, c(t, "shadow")); });
        s.rule(".toast .hint", [c](Style& st, T t) { st.textSize(11).textColor(c(t, "ink52")); });

        // ---- the components, toned down for a document application ---------------------------------------------------
        s.rule("button.icon", [c](Style& st, T t) { st.bg(ui::transparent()).borderColor(ui::transparent()).textColor(c(t, "ink70")); });
        s.rule("button.icon:hover", [c](Style& st, T t) { st.bg(c(t, "surfaceHover")).textColor(c(t, "ink100")); });
        s.rule("button.icon.on", [c](Style& st, T t) { st.textColor(c(t, "accent")); });
        s.rule("button:disabled").opacity(0.35f);
    }

    // Tiny icons, 24 x 24, drawn for this example. Each stroke uses currentColor (the element's text colour).
    namespace icon
    {
        inline std::string svg(const char* body)
        {
            return std::string("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\" viewBox=\"0 0 24 24\">"
                               "<g fill=\"none\" stroke=\"currentColor\" stroke-width=\"1.8\" stroke-linecap=\"round\" "
                               "stroke-linejoin=\"round\">")
                 + body + "</g></svg>";
        }
        inline constexpr const char* plus = "<path d=\"M12 5v14M5 12h14\"/>";
        inline constexpr const char* trash =
            "<path d=\"M4 7h16M10 11v6M14 11v6M6 7l1 12a2 2 0 0 0 2 2h6a2 2 0 0 0 2-2l1-12M9 7V4h6v3\"/>";
        inline constexpr const char* search = "<circle cx=\"11\" cy=\"11\" r=\"6.5\"/><path d=\"M16 16l4.5 4.5\"/>";
        inline constexpr const char* sun =
            "<circle cx=\"12\" cy=\"12\" r=\"4\"/><path d=\"M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4"
            "M17.3 17.3l1.4 1.4M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4\"/>";
        inline constexpr const char* moon = "<path d=\"M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z\"/>";
        inline constexpr const char* more =
            "<circle cx=\"5.5\" cy=\"12\" r=\"1.2\"/><circle cx=\"12\" cy=\"12\" r=\"1.2\"/>"
            "<circle cx=\"18.5\" cy=\"12\" r=\"1.2\"/>";
        inline constexpr const char* sidebar = "<rect x=\"3.5\" y=\"4.5\" width=\"17\" height=\"15\" rx=\"2.5\"/><path d=\"M9.5 4.5v15\"/>";
        inline constexpr const char* pin = "<path d=\"M9 3.5h6l-1 6.5 3 3H7l3-3-1-6.5zM12 13v7.5\"/>";
        inline constexpr const char* tag =
            "<path d=\"M3.5 12.5V4.5a1 1 0 0 1 1-1h8l8 8-9 9z\"/><circle cx=\"8\" cy=\"8\" r=\"1.3\"/>";
        inline constexpr const char* close = "<path d=\"M7 7l10 10M17 7L7 17\"/>";
        inline constexpr const char* note =
            "<rect x=\"5\" y=\"3.5\" width=\"14\" height=\"17\" rx=\"2\"/><path d=\"M8.5 8h7M8.5 12h7M8.5 16h4\"/>";
        inline constexpr const char* inbox = "<path d=\"M4 13l2.5-8h11L20 13v6H4zM4 13h4.5l1.5 2.5h4l1.5-2.5H20\"/>";
        inline constexpr const char* window = "<rect x=\"3.5\" y=\"5\" width=\"17\" height=\"14\" rx=\"2\"/><path d=\"M3.5 9h17\"/>";
        inline constexpr const char* back = "<path d=\"M15 5l-7 7 7 7\"/>";
        inline constexpr const char* copy =
            "<rect x=\"8.5\" y=\"8.5\" width=\"11\" height=\"11\" rx=\"2\"/><path d=\"M15.5 8.5V6a1.5 1.5 0 0 0-1.5-1.5H6"
            "A1.5 1.5 0 0 0 4.5 6v8A1.5 1.5 0 0 0 6 15.5h2.5\"/>";

        inline funkgui::media::SvgPicture make(const char* body)
        {
            return funkgui::media::SvgPicture::parse(svg(body));
        }
    }

    // Every icon, once per place and colour it is drawn in.
    struct Icons
    {
        funkgui::media::SvgPicture toggleSidebar = icon::make(icon::sidebar), add = icon::make(icon::plus),
            remove = icon::make(icon::trash), search = icon::make(icon::search), sun = icon::make(icon::sun),
            moon = icon::make(icon::moon), more = icon::make(icon::more), rowPin = icon::make(icon::pin),
            pin = icon::make(icon::pin), window = icon::make(icon::window), copy = icon::make(icon::copy),
            tagX = icon::make(icon::close), addTag = icon::make(icon::plus), back = icon::make(icon::back),
            empty = icon::make(icon::note),
            // the sidebar: muted, and the selected row's (accent) copy
            all = icon::make(icon::inbox), allOn = icon::make(icon::inbox), pinned = icon::make(icon::pin),
            pinnedOn = icon::make(icon::pin), tag = icon::make(icon::tag), tagOn = icon::make(icon::tag);
    };
}

// stylesheet: a settings screen styled by style sheets made in C++, and themed by tokens. build() names classes, ids
// and types and sets almost no style of its own; every look comes from rules: type, .class, #id, compound, descendant
// and child selectors, the pseudo-classes :hover :active :focus-visible :disabled :checked :selected :first-child
// :nth-child(odd), specificity and order (the badges), and the cascade's layers (the four chips at the bottom right).
// The chips at the top swap the token set (the window's theme, graphite, paper or a palette of our own): every rule
// that reads a token is a function of the tokens, so the whole screen restyles and no rule is rebuilt.
//
// What to look at:
// - View::styleSheet().rule(".row:hover", [](Style& s, const Tokens& t) { ... }): a rule as a function of the tokens.
// - rule("...").px(12).rounded(6): a rule with fixed values (Styled's setters, as on an element).
// - Element::cls(), id(), type(), selected(), checked(), disabled(): what selectors match.
// - StyleSheet::setTokens(Tokens): swaps the token set; names are the theme's (ground, ink100 ... ink16, accent,
//   accentDim, signal, focus) plus any of your own.
// - StyleSheet::defaults() < StyleSheet::global() < the View's sheet < inline: the cascade's layers, lowest first.
//   (Both process-wide sheets are shared by every View of the program, so this example fills them once.)

#include <funkgui/core/Theme.h>
#include <funkgui/ui/Ui.h>

#include <cstdio>
#include <string>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class StylesheetView final : public View
{
public:
    // ViewOptions: 1000 x 480 logical px to start, resizable down to 400 x 320, edges on whole px.
    StylesheetView() : View(ViewOptions{ 1000, 480, 400, 320, true, 1.0f })
    {
        fillProcessSheets();
        fillSheet(styleSheet());
    }

    // ---- The screen: structure and behaviour only ----------------------------------------------------------------
    Element build(BuildContext&) override
    {
        auto palettes = div().cls("segmented");
        const char* names[] = { "Window theme", "Graphite", "Paper", "Ocean" };
        for (int i = 0; i < 4; ++i)
            palettes.child(text(names[i]).cls("seg").focusable().selected(palette_ == i)
                               .onClick([this, i] { choosePalette(i); }));

        return div().cls("screen")
            .child(div().cls("header").child(text("Settings").cls("title")).child(spacer()).child(std::move(palettes)))
            .child(div().cls("columns")
                       .child(div().id("general").cls("section")
                                  .child(text("GENERAL").cls("heading"))
                                  .child(switches()))
                       .child(div().id("output").cls("section")
                                  .child(text("OUTPUT DEVICE").cls("heading"))
                                  .child(choices()))
                       .child(div().id("rules").cls("section")
                                  .child(text("SPECIFICITY, THEN ORDER").cls("heading"))
                                  .child(div().cls("badges")
                                             .child(text(".badge").cls("badge"))
                                             .child(text("#beta beats .badge").id("beta").cls("badge"))
                                             .child(text("later .hot beats .new").cls("badge new hot")))
                                  .child(text("Ids count first, then classes and pseudo-classes, then types; "
                                              "at equal specificity the later rule wins.").cls("note"))
                                  .child(text("CASCADE LAYERS").cls("heading"))
                                  .child(div().id("layers")
                                             .child(text("defaults()").cls("layer"))
                                             .child(text("global()").cls("layer"))
                                             .child(text("View's sheet").cls("layer"))
                                             .child(text("inline").cls("layer").bg(rgb(0x059669))))   // inline style
                                  .child(text("Each chip names the layer that coloured it: a higher layer wins "
                                              "whatever its specificity.").cls("note"))))
            .child(div().cls("footer")
                       .child(text("Reset").id("reset").cls("btn").focusable().onClick([this] { reset(); }))
                       .child(text(message_).cls("status"))
                       .child(text("Apply").cls("btn primary").focusable()
                                  .onClick([this] { message_ = "Applied."; })));
    }

private:
    struct Setting { const char* label; const char* hint; bool on; bool enabled; };

    Element switches()
    {
        auto list = div().cls("list");
        for (Setting& s : settings_)
            list.child(div().cls("row").focusable().disabled(!s.enabled)
                           .onClick([this, &s] { s.on = !s.on; message_.clear(); })
                           .child(div().cls("label").child(text(s.label)).child(text(s.hint).cls("hint")))
                           .child(div().type("switch").checked(s.on).child(div().cls("knob"))));
        return list;
    }

    Element choices()
    {
        auto list = div().cls("list choices");
        const char* devices[] = { "Built-in speakers", "Studio monitors", "Headphones", "HDMI display", "Network" };
        for (int i = 0; i < 5; ++i)
            list.child(div().cls("row").focusable().selected(device_ == i)
                           .onClick([this, i] { device_ = i; message_.clear(); })
                           .child(text("\xE2\x80\xA2").cls("dot"))                      // U+2022, a bullet
                           .child(text(devices[i]).cls("label")));
        return list;
    }

    // ---- Tokens: the theme's names, from a built-in theme or a palette of our own --------------------------------
    static Tokens tokensOf(const Theme& th)
    {
        Tokens t;
        t.set("ground", th.ground).set("ink100", th.ink100).set("ink70", th.ink70).set("ink52", th.ink52)
         .set("ink32", th.ink32).set("ink16", th.ink16).set("accent", th.accent).set("accentDim", th.accentDim)
         .set("signal", th.signal).set("focus", th.accent);
        return t;
    }

    static Tokens ocean()
    {
        Tokens t;
        t.set("ground", rgb(0x0b1d2a)).set("ink100", rgb(0xe6f1f8)).set("ink70", rgb(0xa9c1d1))
         .set("ink52", rgb(0x7f9bb0)).set("ink32", rgb(0x4b6577)).set("ink16", rgb(0x1f3a4c))
         .set("accent", rgb(0x2dd4bf)).set("accentDim", rgb(0x115e59)).set("signal", rgb(0xfbbf24))
         .set("focus", rgb(0xfbbf24));
        return t;
    }

    void choosePalette(int i)
    {
        palette_ = i;
        // An empty set: the View's theme's own tokens show through (they follow the window's theme).
        styleSheet().setTokens(i == 1 ? tokensOf(Theme::graphite()) : i == 2 ? tokensOf(Theme::paper())
                               : i == 3 ? ocean() : Tokens());
    }

    void reset()
    {
        for (Setting& s : settings_)
            s.on = s.label[0] == 'L' || s.label[0] == 'C';
        device_ = 0;
        message_ = "Defaults restored.";
    }

    // ---- The View's sheet ------------------------------------------------------------------------------------------
    static void fillSheet(StyleSheet& s)
    {
        // Layout rules: fixed values.
        s.rule(".screen").sizeFull().overflowYScroll().p(20).gap(18);
        s.rule(".header, .footer, .row, .badges, #layers").flex().itemsCenter();
        s.rule(".header").gap(12);
        s.rule("text.title").textSize(22).bold();                      // type and class: a compound selector
        s.rule(".columns").grow().flex().flexWrap().itemsStart().gap(20);   // grow: the footer at the bottom
        s.rule(".section").grow().basis(280).minW(260).gap(10);
        s.rule(".list").rounded(8).overflowHidden();
        s.rule(".row").gap(10).px(12).py(9).cursor(Cursor::pointingHand);
        s.rule(".label").grow().gap(2);
        s.rule(".badges, #layers").flexWrap().gap(6);
        s.rule(".badge").px(8).py(3).rounded(10).textSize(11);
        s.rule(".footer").gap(10).pt(14);
        s.rule(".footer > :first-child").mrAuto();                     // Reset alone on the left
        s.rule(".btn").px(16).py(6).rounded(6).cursor(Cursor::pointingHand);
        s.rule(".choices > .row > .dot").invisible();
        s.rule(".choices > .row:selected > .dot").visible();           // child combinators and a pseudo-class

        // Colour rules: functions of the tokens, so a new token set restyles them.
        using T = const Tokens&;                                       // shorthand for the functions' second parameter
        s.rule(".screen", [](Style& st, T t) { st.bg(t.color("ground")).textColor(t.color("ink100")); });
        s.rule(".segmented", [](Style& st, T t) { st.flex().gap(2).p(3).rounded(8).bg(t.color("ink16")); });
        s.rule(".seg", [](Style& st, T t) { st.px(10).py(4).rounded(6).textSize(11).textColor(t.color("ink70")); });
        s.rule(".seg:hover", [](Style& st, T t) { st.textColor(t.color("ink100")); });
        s.rule(".seg:selected", [](Style& st, T t)
               { st.bg(t.color("ground")).textColor(t.color("ink100")).shadow(0, 1, 3, rgba(0, 0, 0, 0.3f)); });
        s.rule(".section .heading", [](Style& st, T t) { st.textSize(10).tracking(0.6f).textColor(t.color("ink52")); });
        s.rule(".list", [](Style& st, T t) { st.border(1, t.color("ink16")); });
        s.rule(".row:nth-child(odd)", [](Style& st, T t)               // the stripes
               { st.bg(funkgui::mix(t.color("ground"), t.color("ink16"), 0.5f)); });
        s.rule(".row:hover", [](Style& st, T t) { st.bg(funkgui::mix(t.color("ground"), t.color("accent"), 0.12f)); });
        s.rule(".row:active", [](Style& st, T t) { st.bg(funkgui::mix(t.color("ground"), t.color("accent"), 0.25f)); });
        s.rule(".row:focus-visible", [](Style& st, T t) { st.outline(2, t.color("focus"), -2); });   // inside the clip
        s.rule(".row:disabled").opacity(0.4f).cursor(Cursor::notAllowed);
        s.rule(".row .hint", [](Style& st, T t) { st.textSize(11).textColor(t.color("ink52")); });
        s.rule(".choices > .row:selected", [](Style& st, T t)
               { st.bg(funkgui::mix(t.color("ground"), t.color("accent"), 0.18f)).bold(); });
        s.rule(".dot", [](Style& st, T t) { st.textColor(t.color("accent")); });

        // A type selector: every element made with type("switch"); :checked moves its knob to the end.
        s.rule("switch", [](Style& st, T t) { st.flex().w(36).h(20).p(3).roundedFull().bg(t.color("ink32")); });
        s.rule("switch:checked", [](Style& st, T t) { st.bg(t.color("accent")).justifyEnd(); });
        s.rule("switch > .knob", [](Style& st, T t) { st.size(14).roundedFull().bg(t.color("ground")); });

        // Specificity, then order: #beta is written first and still wins; .new and .hot are equal, so the later wins.
        s.rule("#beta", [](Style& st, T t) { st.bg(t.color("accent")).textColor(t.color("ground")); });
        s.rule(".badge", [](Style& st, T t) { st.bg(t.color("ink16")).textColor(t.color("ink70")); });
        s.rule(".badge.new").bg(rgb(0x2563eb)).textColor(white());
        s.rule(".badge.hot").bg(rgb(0xdc2626)).textColor(white());

        // The third layer of the cascade demo (fillProcessSheets() has the first two).
        s.rule(".layer:nth-child(n+3)").bg(rgb(0x7c3aed)).textColor(white());

        s.rule(".btn", [](Style& st, T t) { st.bg(t.color("ink16")); });
        s.rule(".btn:hover", [](Style& st, T t) { st.bg(t.color("ink32")); });
        s.rule(".btn.primary", [](Style& st, T t) { st.bg(t.color("accent")).textColor(t.color("ground")).bold(); });
        s.rule(".btn.primary:hover", [](Style& st, T t)
               { st.bg(funkgui::mix(t.color("accent"), t.color("ink100"), 0.2f)); });
        s.rule(".btn:active").opacity(0.7f);
        s.rule("#reset", [](Style& st, T t) { st.textColor(t.color("accent")); });
        s.rule(".note", [](Style& st, T t) { st.textSize(11).lineHeight(1.4f).textColor(t.color("ink52")); });
        s.rule(".status", [](Style& st, T t) { st.textColor(t.color("ink52")); });
    }

    // The process-wide layers, filled once per program (every View reads them). In `#layers`, defaults() styles
    // every chip with an id in its selector, and global()'s rule wins on chips 2 to 4 with less specificity: a higher
    // layer wins whatever the specificity. The View's sheet wins on 3 and 4, and the inline style on 4.
    static void fillProcessSheets()
    {
        static bool filled = false;
        if (filled)
            return;
        filled = true;
        StyleSheet::defaults().rule("#layers .layer", [](Style& st, const Tokens& t)
                                    { st.px(8).py(4).rounded(4).textSize(11).bg(t.color("ink16"))
                                          .textColor(t.color("ink100")); });
        StyleSheet::global().rule(".layer:nth-child(n+2)", [](Style& st, const Tokens& t)
                                  { st.bg(t.color("accentDim")).textColor(t.color("ink100")); });
    }

    Setting settings_[5] = { { "Launch at login", "Start with the system", true, true },
                             { "Check for updates", "Once a day", true, true },
                             { "Send usage statistics", "Disabled by your organisation", false, false },
                             { "Reduce motion", "Fewer animations", false, true },
                             { "Show hidden files", "Names that start with a dot", false, true } };
    int palette_ = 0, device_ = 1;
    std::string message_;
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
    window.title = "FunkGui: style sheets and tokens";
    // The App owns the View (a ui::View is a funkgui::Panel): it closes it before it is destroyed.
    if (app.open(std::make_unique<StylesheetView>(), window) == nullptr)
    {
        std::fprintf(stderr, "stylesheet: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

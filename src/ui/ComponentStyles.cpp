// The components' default rules in StyleSheet::defaults() (include/funkgui/ui/Components.h "Styles"),
// and the tooltip's element.

#include "ViewImpl.h"

#include <funkgui/ui/Color.h>

namespace funkgui::ui
{
    namespace
    {
        bool dark(const Tokens& t)
        {
            const Col g = t.color("ground");
            return 0.2126f * g.r + 0.7152f * g.g + 0.0722f * g.b < 128.0f;
        }

        Col tok(const Tokens& t, std::string_view name, Col fallback)
        {
            return t.has(name) ? t.color(name, fallback) : fallback;
        }

        // The derived colours (each a token the application may set instead).
        Col surface(const Tokens& t)
        {
            return tok(t, "surface", dark(t) ? mix(t.color("ground"), t.color("ink100"), 0.07f)
                                             : mix(t.color("ground"), white(), 0.65f));
        }
        Col surfaceHover(const Tokens& t)
        {
            return tok(t, "surfaceHover", mix(surface(t), t.color("ink100"), dark(t) ? 0.07f : 0.04f));
        }
        Col surfaceActive(const Tokens& t)
        {
            return tok(t, "surfaceActive", mix(surface(t), t.color("ink100"), dark(t) ? 0.13f : 0.09f));
        }
        Col border(const Tokens& t)
        {
            return tok(t, "border", mix(t.color("ink16"), t.color("ink32"), dark(t) ? 0.45f : 0.55f));
        }
        Col borderHover(const Tokens& t) { return tok(t, "borderHover", t.color("ink32")); }
        Col accentHover(const Tokens& t)
        {
            return tok(t, "accentHover", dark(t) ? mix(t.color("accent"), white(), 0.14f)
                                                 : mix(t.color("accent"), black(), 0.10f));
        }
        Col onAccent(const Tokens& t) { return tok(t, "onAccent", dark(t) ? t.color("ground") : white()); }
        Col danger(const Tokens& t) { return tok(t, "danger", dark(t) ? rgb(0xE5484D) : rgb(0xC43333)); }
        Col dangerHover(const Tokens& t)
        {
            return tok(t, "dangerHover", dark(t) ? mix(danger(t), white(), 0.14f) : mix(danger(t), black(), 0.10f));
        }
        Col onDanger(const Tokens& t) { return tok(t, "onDanger", white()); }
        Col inputBg(const Tokens& t)
        {
            return tok(t, "inputBg", dark(t) ? mix(t.color("ground"), black(), 0.25f) : mix(t.color("ground"), white(), 0.8f));
        }
        Col popoverBg(const Tokens& t)
        {
            return tok(t, "popoverBg", dark(t) ? mix(t.color("ground"), t.color("ink100"), 0.06f) : white());
        }
        Col scrim(const Tokens& t) { return tok(t, "scrim", dark(t) ? Col{ 0, 0, 0, 150 } : Col{ 24, 22, 20, 96 }); }
        Col shadowCol(const Tokens& t) { return dark(t) ? Col{ 0, 0, 0, 120 } : Col{ 30, 25, 20, 46 }; }
        Col caret(const Tokens& t) { return tok(t, "caret", t.color("accent")); }
        Col selection(const Tokens& t) { return tok(t, "selection", t.color("accentDim")); }
        Col selectionInactive(const Tokens& t) { return tok(t, "selectionInactive", t.color("ink16")); }
        Col placeholder(const Tokens& t) { return tok(t, "placeholder", t.color("ink32")); }
        float radius(const Tokens& t) { return t.number("radius", 6.0f); }
        float controlH(const Tokens& t) { return t.number("controlHeight", 28.0f); }

        constexpr float kFast = 0.12f;               // the controls' transition

        // Every rule a function of the tokens (so a theme or token swap restyles them).
        void add(StyleSheet& s)
        {
            // ---- button -----------------------------------------------------------------------------------------
            s.rule("button", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().justifyCenter().gap(6).h(controlH(t)).px(12).shrink0().rounded(radius(t))
                    .bg(surface(t)).border(1.0f, border(t)).textColor(t.color("ink100")).nowrap()
                    .transition(kFast);
            });
            s.rule("button:hover", [](Style& st, const Tokens& t) { st.bg(surfaceHover(t)).borderColor(borderHover(t)); });
            s.rule("button:active", [](Style& st, const Tokens& t) { st.bg(surfaceActive(t)); });
            s.rule("button.primary", [](Style& st, const Tokens& t)
            { st.bg(t.color("accent")).borderColor(t.color("accent")).textColor(onAccent(t)); });
            s.rule("button.primary:hover", [](Style& st, const Tokens& t)
            { st.bg(accentHover(t)).borderColor(accentHover(t)); });
            s.rule("button.primary:active", [](Style& st, const Tokens& t)
            { st.bg(t.color("accent")).borderColor(t.color("accent")); });
            s.rule("button.danger", [](Style& st, const Tokens& t)
            { st.bg(danger(t)).borderColor(danger(t)).textColor(onDanger(t)); });
            s.rule("button.danger:hover", [](Style& st, const Tokens& t)
            { st.bg(dangerHover(t)).borderColor(dangerHover(t)); });
            s.rule("button.danger:active", [](Style& st, const Tokens& t) { st.bg(danger(t)).borderColor(danger(t)); });
            s.rule("button.ghost", [](Style& st, const Tokens&) { st.bg(transparent()).borderColor(transparent()); });
            s.rule("button.ghost:hover", [](Style& st, const Tokens& t) { st.bg(surfaceHover(t)); });
            s.rule("button.ghost:active", [](Style& st, const Tokens& t) { st.bg(surfaceActive(t)); });
            s.rule("button.sm").h(22).px(8).textSize(12).gap(4);
            s.rule("button.lg").h(36).px(16).textSize(14).gap(8);
            s.rule("button.icon", [](Style& st, const Tokens& t) { st.w(controlH(t)).px(0); });
            s.rule("button.icon.sm").w(22);
            s.rule("button.icon.lg").w(36);
            s.rule(".button-icon").size(14).shrink0();
            s.rule("button.icon .button-icon").size(16);

            // ---- checkbox, radio, toggle ------------------------------------------------------------------------
            s.rule("checkbox, radio, toggle").flex().itemsCenter().gap(8).minH(20).shrink0().rounded(4);
            s.rule(".checkbox-box", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().justifyCenter().size(16).shrink0().rounded(4).bg(inputBg(t))
                    .border(1.0f, border(t)).textColor(onAccent(t)).transition(kFast);
            });
            s.rule("checkbox:hover .checkbox-box, radio:hover .radio-ring", [](Style& st, const Tokens& t)
            { st.borderColor(borderHover(t)); });
            s.rule("checkbox:checked .checkbox-box, radio:checked .radio-ring", [](Style& st, const Tokens& t)
            { st.bg(t.color("accent")).borderColor(t.color("accent")); });
            s.rule("checkbox:checked:hover .checkbox-box, radio:checked:hover .radio-ring",
                   [](Style& st, const Tokens& t) { st.bg(accentHover(t)).borderColor(accentHover(t)); });
            s.rule(".checkbox-mark").size(10);
            s.rule(".radio-ring", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().justifyCenter().size(16).shrink0().roundedFull().bg(inputBg(t))
                    .border(1.0f, border(t)).transition(kFast);
            });
            s.rule(".radio-dot", [](Style& st, const Tokens& t) { st.size(6).roundedFull().bg(onAccent(t)); });
            s.rule("radiogroup").flex().flexCol().gap(8);
            s.rule(".toggle-track", [](Style& st, const Tokens& t)
            {
                st.relative().w(30).h(18).shrink0().roundedFull().bg(border(t)).transition(kFast);
            });
            s.rule("toggle:hover .toggle-track", [](Style& st, const Tokens& t) { st.bg(borderHover(t)); });
            s.rule("toggle:checked .toggle-track", [](Style& st, const Tokens& t) { st.bg(t.color("accent")); });
            s.rule("toggle:checked:hover .toggle-track", [](Style& st, const Tokens& t) { st.bg(accentHover(t)); });
            s.rule(".toggle-thumb", [](Style& st, const Tokens& t)
            {
                st.absolute().top(2).left(2).size(14).roundedFull().bg(dark(t) ? t.color("ink100") : white())
                    .shadow(0.0f, 1.0f, 2.0f, Col{ 0, 0, 0, 60 }).transition(0.15f, Easing::easeInOut);
            });
            s.rule("toggle:checked .toggle-thumb").translateX(12);
            s.rule("checkbox:disabled, radio:disabled, toggle:disabled, button:disabled, slider:disabled, "
                   "select:disabled, textinput:disabled, textarea:disabled, tab:disabled")
                .opacity(0.45f);

            // ---- slider, progress -------------------------------------------------------------------------------
            s.rule("slider").flex().itemsCenter().h(20).minW(80).shrink0().rounded(4);
            s.rule(".slider-track", [](Style& st, const Tokens& t)
            { st.relative().flex1().h(4).roundedFull().bg(border(t)); });
            s.rule(".slider-fill", [](Style& st, const Tokens& t)
            { st.absolute().left(0).top(0).bottom(0).roundedFull().bg(t.color("accent")); });
            s.rule(".slider-thumb", [](Style& st, const Tokens& t)
            {
                st.absolute().top(-6).size(16).ml(-8).roundedFull().bg(dark(t) ? t.color("ink100") : white())
                    .border(1.0f, border(t)).shadow(0.0f, 1.0f, 3.0f, Col{ 0, 0, 0, 70 }).transition(kFast);
            });
            s.rule("slider:hover .slider-thumb, slider:active .slider-thumb", [](Style& st, const Tokens& t)
            { st.borderColor(t.color("accent")); });
            s.rule("progress", [](Style& st, const Tokens& t)
            { st.relative().h(6).minW(80).roundedFull().bg(border(t)).overflowHidden().shrink0(); });
            s.rule(".progress-fill", [](Style& st, const Tokens& t)
            {
                st.absolute().left(0).top(0).bottom(0).roundedFull().bg(t.color("accent")).textColor(t.color("accent"));
            });
            s.rule("progress.indeterminate .progress-fill").bg(transparent()).right(0);

            // ---- text input, text area, select ------------------------------------------------------------------
            s.rule("textinput", [](Style& st, const Tokens& t)
            {
                st.flex().itemsStretch().h(controlH(t)).px(8).minW(160).shrink0().rounded(radius(t)).bg(inputBg(t))
                    .border(1.0f, border(t)).textColor(t.color("ink100")).transition(kFast);
            });
            s.rule("textinput:hover", [](Style& st, const Tokens& t) { st.borderColor(borderHover(t)); });
            s.rule("textinput:focus", [](Style& st, const Tokens& t) { st.borderColor(t.color("accent")); });
            s.rule("textinput:focus-visible, textarea:focus-visible").outlineNone();
            s.rule(".textinput-field").flex1();
            s.rule("select", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().gap(8).h(controlH(t)).pl(10).pr(8).minW(120).shrink0().rounded(radius(t))
                    .bg(surface(t)).border(1.0f, border(t)).textColor(t.color("ink100")).nowrap().transition(kFast);
            });
            s.rule("select:hover", [](Style& st, const Tokens& t) { st.bg(surfaceHover(t)).borderColor(borderHover(t)); });
            s.rule("select:active", [](Style& st, const Tokens& t) { st.bg(surfaceActive(t)); });
            s.rule(".select-value").flex1().ellipsis();
            s.rule(".select-chevron", [](Style& st, const Tokens& t) { st.size(10).shrink0().textColor(t.color("ink52")); });

            // ---- tabs, separator, badge -------------------------------------------------------------------------
            s.rule("tabs").flex().flexCol();
            s.rule("tabbar", [](Style& st, const Tokens& t) { st.flex().gap(4).borderB(1.0f, t.color("ink16")); });
            s.rule("tab", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().h(32).px(12).mb(-1).borderB(2.0f, transparent()).textColor(t.color("ink52"))
                    .nowrap().transition(kFast);
            });
            s.rule("tab:hover", [](Style& st, const Tokens& t) { st.textColor(t.color("ink100")); });
            s.rule("tab:selected", [](Style& st, const Tokens& t)
            { st.textColor(t.color("ink100")).borderColorB(t.color("accent")); });
            s.rule("tab:focus-visible").outlineOffset(-2);
            s.rule("tabpanel").pt(12);
            s.rule("separator", [](Style& st, const Tokens& t)
            { st.h(1).shrink0().selfStretch().bg(t.color("ink16")); });
            s.rule("separator.vertical").w(1).h(auto_());
            s.rule("badge", [](Style& st, const Tokens& t)
            {
                st.flex().itemsCenter().h(18).px(7).roundedFull().shrink0().selfCenter().bg(surfaceActive(t))
                    .textColor(t.color("ink70")).textSize(11).nowrap();
            });
            s.rule("badge.accent", [](Style& st, const Tokens& t) { st.bg(t.color("accent")).textColor(onAccent(t)); });
            s.rule("badge.danger", [](Style& st, const Tokens& t) { st.bg(danger(t)).textColor(onDanger(t)); });
            s.rule("badge.outline", [](Style& st, const Tokens& t)
            { st.bg(transparent()).border(1.0f, border(t)).textColor(t.color("ink70")); });

            // ---- lists ----------------------------------------------------------------------------------------------
            s.rule("virtuallist").overflowYScroll();

            // ---- overlays ---------------------------------------------------------------------------------------
            s.rule("tooltip", [](Style& st, const Tokens& t)
            {
                st.px(8).py(4).rounded(4).bg(t.color("ink100")).textColor(t.color("ground")).textSize(12).nowrap()
                    .maxW(320).shadow(0.0f, 2.0f, 8.0f, shadowCol(t));
            });
            s.rule("popover", [](Style& st, const Tokens& t)
            {
                st.flex().flexCol().p(12).gap(8).minW(160).rounded(radius(t) + 2.0f).bg(popoverBg(t))
                    .border(1.0f, border(t)).textColor(t.color("ink100")).shadow(0.0f, 6.0f, 20.0f, shadowCol(t));
            });
            s.rule("modal", [](Style& st, const Tokens& t)
            { st.flex().itemsCenter().justifyCenter().bg(scrim(t)); });
            s.rule("dialog", [](Style& st, const Tokens& t)
            {
                st.flex().flexCol().gap(12).p(20).minW(280).maxW(560).rounded(radius(t) + 4.0f).bg(popoverBg(t))
                    .border(1.0f, border(t)).textColor(t.color("ink100")).shadow(0.0f, 12.0f, 36.0f, shadowCol(t));
            });
            s.rule(".dialog-title").textSize(15).bold();
            s.rule(".dialog-body", [](Style& st, const Tokens& t) { st.flex().flexCol().gap(8).textColor(t.color("ink70")); });
            s.rule(".dialog-footer").flex().justifyEnd().gap(8).pt(4);
        }

        bool gRegistered = false;                    // defaults() is process-wide by design (StyleSheet.h)
    }

    // The derived tokens, one definition (the rules above read the same functions).
    void addComponentTokens(Tokens& t)
    {
        struct Derived
        {
            const char* name;
            Col (*fn)(const Tokens&);
        };
        // in dependency order: a later one may read an earlier one (surfaceHover reads surface)
        static constexpr Derived kDerived[] = {
            { "surface", &surface }, { "surfaceHover", &surfaceHover }, { "surfaceActive", &surfaceActive },
            { "border", &border }, { "borderHover", &borderHover }, { "accentHover", &accentHover },
            { "onAccent", &onAccent }, { "danger", &danger }, { "dangerHover", &dangerHover },
            { "onDanger", &onDanger }, { "inputBg", &inputBg }, { "popoverBg", &popoverBg }, { "scrim", &scrim },
            { "caret", &caret }, { "selection", &selection }, { "selectionInactive", &selectionInactive },
            { "placeholder", &placeholder },
        };
        for (const Derived& d : kDerived)
            if (!t.has(d.name))
                t.set(d.name, d.fn(t));
        if (!t.has("radius"))
            t.set("radius", 6.0f);
        if (!t.has("controlHeight"))
            t.set("controlHeight", 28.0f);
        if (!t.has("tooltipDelay"))
            t.set("tooltipDelay", 0.5f);
    }

    Tokens componentTokens(const Tokens& t)
    {
        Tokens r = t;
        addComponentTokens(r);
        return r;
    }

    void registerTextAreaStyles(StyleSheet& defaults);    // TextArea.cpp: the textarea and codeeditor rules
    void registerMarkdownStyles(StyleSheet& defaults);    // Markdown.cpp: the markdown rules

    void registerComponentStyles()
    {
        StyleSheet& d = StyleSheet::defaults();
        if (gRegistered && d.size() > 0)
            return;
        gRegistered = true;
        add(d);
        registerTextAreaStyles(d);
        registerMarkdownStyles(d);
    }

    Element tooltipElement(const std::string& text)
    {
        return div().type("tooltip").key("fg-tooltip").pointerEventsNone()
            .appear(0.12f, [](Style& s) { s.opacity(0.0f).translateY(-2.0f); })
            .child(ui::text(text));
    }
}

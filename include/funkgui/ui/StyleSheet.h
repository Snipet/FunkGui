#pragma once

// Global style sheets for funkgui::ui (v0.29.0), built in C++: no CSS text is parsed, only selectors.
//
//   StyleSheet sheet;
//   sheet.set("accent", rgb(0x2563eb)).set("radius", 6.0f);
//   sheet.rule(".btn").px(12).py(6).rounded(6);
//   sheet.rule(".btn:hover", [](Style& s, const Tokens& t) { s.bg(t.color("accent")); });
//   sheet.rule("#sidebar > .item:first-child, .item.current").bold();
//
// Selectors (CSS's grammar for these forms)
//   *  type  #id  .class  compound (button.primary.large:hover)  descendant (a b)  child (a > b)  lists (a, b)
//   pseudo-classes :hover :active :focus :focus-visible :disabled :checked :selected :first-child :last-child
//   :nth-child(odd | even | <n> | <a>n+<b>)  (counting element siblings from 1, as CSS)
// The type is an element's type name (div, text, image, canvas, or what Element::type() set). A selector list that
// does not parse is reported in errors() and its whole rule matches nothing (CSS drops such a rule); nothing throws.
//
// Cascade (ui::View, lowest first)
//   View's built-in rules (`*:focus-visible` draws an outline in the theme's accent: outlineNone() removes it)
//   < StyleSheet::defaults() (process-wide; where components register the defaults of their types)
//   < StyleSheet::global() (process-wide; the application's)
//   < the View's own sheet (View::styleSheet())
//   < the element's inline style < its inline state refinements (Element::hover() …), then inheritance from the
//   parent. Within a sheet: specificity (ids, then classes and pseudo-classes, then types), then source order (a later
//   rule wins). Each selector of a list counts with its own specificity, as CSS.
//
// Tokens: typed named values (colours, numbers, Lengths) that a rule's function reads when a View resolves styles.
// A View merges, lowest first: its theme's colours (ground, ink100, ink70, ink52, ink32, ink16, accent, accentDim,
// signal, as funkgui::Theme names them, and `focus` = accent), then the tokens of defaults(), global() and its own
// sheet. Changing a token (or swapping a whole set) bumps revision(), and the View restyles: the rules themselves
// stay as they are. A function rule runs once per View and token change (not per element): its result depends on the
// tokens only. The static setters of a function rule apply first, then the function.
//
// revision() changes whenever a rule is added or edited (through the Rule& a call returned), a token is set, or the
// sheet is cleared; values come from one process-wide counter, so two sheets never share one. A View compares the
// revisions of the sheets it reads at each tick and restyles when one moved.
//
// Matching cost: rules are indexed by the rightmost compound of each selector (its id, else its first class, else its
// type, else universal), so an element is tested only against rules that can match it.
//
// Threads: a sheet is the message thread's (the thread its Views run on); global() and defaults() are created on
// first use and never destroyed.

#include <funkgui/core/Col.h>
#include <funkgui/ui/Length.h>
#include <funkgui/ui/Style.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::ui
{
    namespace detail
    {
        struct SheetState;

        struct TokenEntry
        {
            enum class Kind : uint8_t { color, number, length };
            uint64_t    hash = 0;
            std::string name;
            Kind        kind = Kind::number;
            Col         c{ 0, 0, 0, 0 };
            float       f = 0.0f;
            Length      l{};
        };
    }

    class Tokens
    {
    public:
        Tokens();

        Tokens& set(std::string_view name, Col c);
        Tokens& set(std::string_view name, float v);
        Tokens& set(std::string_view name, Length v);

        // A missing name (or one of another kind) answers the fallback; a number read as a length is px.
        Col    color(std::string_view name, Col fallback = Col{ 0, 0, 0, 0 }) const;
        float  number(std::string_view name, float fallback = 0.0f) const;
        Length length(std::string_view name, Length fallback = Length()) const;
        bool   has(std::string_view name) const;

        void   merge(const Tokens& over);            // over's values replace this one's of the same name
        void   clear();
        size_t size() const;
        uint64_t revision() const noexcept { return revision_; }

    private:
        const detail::TokenEntry* find(std::string_view name) const;
        detail::TokenEntry& slot(std::string_view name);

        std::vector<detail::TokenEntry> entries_;
        uint64_t revision_;
    };

    using RuleFn = std::function<void(Style&, const Tokens&)>;

    class Rule : public Styled<Rule>
    {
    public:
        Rule(detail::SheetState* owner, std::string selectors, RuleFn fn);

        Style& styleRef();                           // a setter called on the rule bumps its sheet's revision
        const Style& style() const noexcept { return style_; }
        const RuleFn& function() const noexcept { return fn_; }
        const std::string& selectorText() const noexcept { return text_; }
        bool valid() const noexcept { return valid_; }   // false: the selector list did not parse

    private:
        friend class StyleSheet;
        detail::SheetState* owner_;
        Style       style_{};
        RuleFn      fn_;
        std::string text_;
        bool        valid_ = false;
    };

    class StyleSheet
    {
    public:
        StyleSheet();
        ~StyleSheet();
        StyleSheet(StyleSheet&&) noexcept;
        StyleSheet& operator=(StyleSheet&&) noexcept;
        StyleSheet(const StyleSheet&) = delete;
        StyleSheet& operator=(const StyleSheet&) = delete;

        // A rule for a selector list; chain Styled's setters on the result. The reference stays valid for the sheet's
        // life (until clear()).
        Rule& rule(std::string_view selectors);
        Rule& rule(std::string_view selectors, RuleFn fn);

        // Tokens (see the top).
        StyleSheet& set(std::string_view name, Col c);
        StyleSheet& set(std::string_view name, float v);
        StyleSheet& set(std::string_view name, Length v);
        Tokens&       tokens();
        const Tokens& tokens() const;
        void          setTokens(Tokens t);

        // One line per rule whose selectors did not parse: `"<selectors>": <why> (at <offset>)`.
        const std::vector<std::string>& errors() const;

        size_t   size() const;                       // rules, valid or not
        void     clear();                            // every rule, token and error
        uint64_t revision() const;

        static StyleSheet& global();
        static StyleSheet& defaults();

        detail::SheetState& state() const noexcept { return *state_; }   // internal: ui::View reads the index

    private:
        std::unique_ptr<detail::SheetState> state_;
    };
}

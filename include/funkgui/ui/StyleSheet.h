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
// sheet. Changing a token (or swapping a whole set, through setTokens() or an assignment to tokens()) bumps
// revision(), and the View rebuilds (its build() may read the tokens); setting a token to the value it has changes
// nothing. A function rule runs once per View and token change (not per element): its result depends on the tokens
// only. The static setters of a function rule apply first, then the function.
//
// revision() changes whenever a rule is added, edited (through the Rule& a call returned) or removed (a group's
// clear()), a token changes, or the sheet is cleared; values come from one process-wide counter, so two sheets never
// share one. A View compares the sheets it reads at each tick: a rule change restyles it (no rebuild), a token change
// rebuilds it.
//
// Matching cost: rules are indexed by the rightmost compound of each selector (its id, else its first class, else its
// type, else universal), so an element is tested only against rules that can match it; a selector is matched right
// to left, each run of child-combined compounds at the nearest ancestor where it matches (exact, and linear in the
// depth times the compounds: no backtracking).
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
        detail::TokenEntry& slot(std::string_view name, bool& made);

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
        friend class RuleGroup;
        friend struct detail::SheetState;
        detail::SheetState* owner_;
        Style       style_{};
        RuleFn      fn_;
        std::string text_;
        bool        valid_ = false;
        uint64_t    group_ = 0;                      // the group's name hash (0: none)
        bool        removed_ = false;                // its group was cleared: inert, kept so references stay valid
    };

    class StyleSheet;

    // A named set of a sheet's rules that can be cleared as a unit (StyleSheet::group). A handle: cheap to copy, valid
    // while its sheet lives; two handles of one name are the same group.
    class RuleGroup
    {
    public:
        Rule&  rule(std::string_view selectors);     // as StyleSheet::rule, the rule belonging to the group
        Rule&  rule(std::string_view selectors, RuleFn fn);
        // Removes every rule of the group (and their selector errors); the sheet's revision moves when there was one.
        // A removed rule stays allocated as an inert object (a Rule& kept from it stays valid and does nothing) until
        // the sheet's next rule(): FIX-UI-D (REVIEW-F #8), a removed rule's slot serves the next rule the sheet adds
        // (any group's, or none), so re-registering a group (clear(), then rule()) any number of times keeps the
        // sheet's memory and the cost of a clear() to its live rules; a Rule& kept from a removed rule then names
        // that later rule. Keep Rule& only for rules not removed.
        void   clear();
        size_t size() const;                         // rules in the group now

    private:
        friend class StyleSheet;
        RuleGroup(StyleSheet& s, uint64_t hash) noexcept : sheet_(&s), hash_(hash) {}
        StyleSheet* sheet_;
        uint64_t    hash_;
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
        // life (until clear()), or, for a rule of a group, until the group is cleared (RuleGroup::clear()).
        // Refused while a ui::View's build() runs on this thread (it would add a rule each build): the call returns a
        // scratch rule that belongs to no sheet, and the View counts it (ViewStats::refusedRules). Add rules before
        // attaching, in onAttach() or update(), or keep them in a group().
        Rule& rule(std::string_view selectors);
        Rule& rule(std::string_view selectors, RuleFn fn);

        // FIX-UI-B: the group of rules named `name` (made on first use). `auto g = StyleSheet::global().group("mine");
        // g.clear(); g.rule(".x").p(4);` registers a component's or a plug-in instance's rules idempotently. A group's
        // rules take part in the cascade exactly as the sheet's others, in the order they were added.
        RuleGroup group(std::string_view name);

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
        friend class RuleGroup;
        Rule& addRule(std::string_view selectors, RuleFn fn, uint64_t group);
        std::unique_ptr<detail::SheetState> state_;
    };
}

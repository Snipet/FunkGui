// ui::StyleSheet, Rule, Tokens and the selector parser and matcher (include/funkgui/ui/StyleSheet.h).

#include "ElementData.h"
#include "SheetIndex.h"

#include <funkgui/ui/StyleSheet.h>

#include <atomic>
#include <cstdio>

namespace funkgui::ui
{
    namespace detail
    {
        uint64_t nextRevision() noexcept
        {
            static std::atomic<uint64_t> counter{ 0 };
            return counter.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        // ---- the parser ---------------------------------------------------------------------------------------------

        namespace
        {
            struct Parser
            {
                std::string_view s;
                size_t           i = 0;
                std::string      why;

                bool fail(const char* w)
                {
                    why = w;
                    return false;
                }
                bool atEnd() const { return i >= s.size(); }
                char peek() const { return i < s.size() ? s[i] : '\0'; }
                static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
                static bool identStart(char c)
                {
                    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
                }
                static bool identChar(char c) { return identStart(c) || (c >= '0' && c <= '9'); }
                void skipSpace()
                {
                    while (!atEnd() && space(s[i]))
                        ++i;
                }

                bool ident(std::string_view& out)
                {
                    const size_t start = i;
                    if (atEnd() || !identStart(s[i]))
                        return fail("a name was expected");
                    while (!atEnd() && identChar(s[i]))
                        ++i;
                    out = s.substr(start, i - start);
                    if (out == "-" || out == "--")
                        return fail("a name was expected");
                    return true;
                }

                bool integer(int& out)
                {
                    bool neg = false;
                    if (peek() == '+' || peek() == '-')
                    {
                        neg = peek() == '-';
                        ++i;
                    }
                    if (atEnd() || s[i] < '0' || s[i] > '9')
                        return fail("a number was expected");
                    long v = 0;
                    while (!atEnd() && s[i] >= '0' && s[i] <= '9')
                    {
                        v = v * 10 + (s[i] - '0');
                        if (v > 100000)
                            return fail("a number is too large");
                        ++i;
                    }
                    out = static_cast<int>(neg ? -v : v);
                    return true;
                }

                // odd | even | b | an+b | an-b | n | -n+b | +n…, spaces allowed around the sign.
                bool nth(Nth& out)
                {
                    skipSpace();
                    std::string_view word;
                    const size_t save = i;
                    if (identStart(peek()) && peek() != '-')
                    {
                        if (!ident(word))
                            return false;
                        if (word == "odd")
                        {
                            out = { 2, 1, false };
                            skipSpace();
                            return true;
                        }
                        if (word == "even")
                        {
                            out = { 2, 0, false };
                            skipSpace();
                            return true;
                        }
                        i = save;
                    }
                    int sign = 1;
                    if (peek() == '+' || peek() == '-')
                    {
                        sign = peek() == '-' ? -1 : 1;
                        ++i;
                    }
                    const bool digits = peek() >= '0' && peek() <= '9';
                    int v = 0;
                    if (digits && !integer(v))
                        return false;
                    if (peek() == 'n' || peek() == 'N')
                    {
                        ++i;
                        out.a = sign * (digits ? v : 1);
                        out.b = 0;
                        skipSpace();
                        if (peek() == '+' || peek() == '-')
                        {
                            const int bsign = peek() == '-' ? -1 : 1;
                            ++i;
                            skipSpace();
                            if (!(peek() >= '0' && peek() <= '9'))
                                return fail("a number was expected");
                            int bv = 0;
                            if (!integer(bv))
                                return false;
                            out.b = bsign * bv;
                        }
                    }
                    else
                    {
                        if (!digits)
                            return fail("an+b was expected");
                        out.a = 0;
                        out.b = sign * v;
                    }
                    out.fromEnd = false;
                    skipSpace();
                    return true;
                }

                bool pseudo(Compound& c, uint32_t& specB)
                {
                    std::string_view name;
                    if (!ident(name))
                        return false;
                    ++specB;
                    const auto st = [&](State x) { c.states |= 1u << static_cast<unsigned>(x); return true; };
                    if (name == "hover") return st(State::hover);
                    if (name == "active") return st(State::active);
                    if (name == "focus") return st(State::focus);
                    if (name == "focus-visible") return st(State::focusVisible);
                    if (name == "disabled") return st(State::disabled);
                    if (name == "checked") return st(State::checked);
                    if (name == "selected") return st(State::selected);
                    if (name == "first-child")
                    {
                        c.nth.push_back({ 0, 1, false });
                        return true;
                    }
                    if (name == "last-child")
                    {
                        c.nth.push_back({ 0, 1, true });
                        return true;
                    }
                    if (name == "nth-child")
                    {
                        if (peek() != '(')
                            return fail("nth-child needs (an+b)");
                        ++i;
                        Nth n;
                        if (!nth(n))
                            return false;
                        if (peek() != ')')
                            return fail("')' was expected");
                        ++i;
                        c.nth.push_back(n);
                        return true;
                    }
                    return fail("unknown pseudo-class");
                }

                // One compound: [type | *] then any of #id .class :pseudo. false with why on an error; `empty`
                // when nothing was there.
                bool compound(Compound& c, uint32_t& spec, bool& empty)
                {
                    empty = true;
                    uint32_t a = 0, b = 0, t = 0;
                    if (peek() == '*')
                    {
                        ++i;
                        empty = false;
                    }
                    else if (identStart(peek()))
                    {
                        std::string_view name;
                        if (!ident(name))
                            return false;
                        c.type = nameHash(name);
                        ++t;
                        empty = false;
                    }
                    for (;;)
                    {
                        const char ch = peek();
                        if (ch == '#')
                        {
                            ++i;
                            std::string_view name;
                            if (!ident(name))
                                return false;
                            if (c.id != 0 && c.id != nameHash(name))
                                c.id = 1;                       // two different ids: matches nothing (no hash is 1
                            else                                // for a real name in practice; see matches())
                                c.id = nameHash(name);
                            ++a;
                        }
                        else if (ch == '.')
                        {
                            ++i;
                            std::string_view name;
                            if (!ident(name))
                                return false;
                            c.classes.push_back(nameHash(name));
                            ++b;
                        }
                        else if (ch == ':')
                        {
                            ++i;
                            if (peek() == ':')
                                return fail("pseudo-elements are not supported");
                            if (!pseudo(c, b))
                                return false;
                        }
                        else
                            break;
                        empty = false;
                    }
                    spec += (a << 20) + (b << 10) + t;
                    return true;
                }

                bool complex(Selector& sel)
                {
                    skipSpace();
                    uint32_t spec = 0;
                    for (;;)
                    {
                        Compound c;
                        bool empty = true;
                        if (!compound(c, spec, empty))
                            return false;
                        if (empty)
                            return fail(sel.parts.empty() ? "a selector was expected" : "a selector was expected after a combinator");
                        sel.parts.push_back(std::move(c));
                        const size_t before = i;
                        skipSpace();
                        const bool spaced = i > before;
                        if (atEnd() || peek() == ',')
                            break;
                        if (peek() == '>')
                        {
                            ++i;
                            skipSpace();
                            sel.child.push_back(1);
                            continue;
                        }
                        if (peek() == '+' || peek() == '~')
                            return fail("sibling combinators are not supported");
                        if (!spaced)
                            return fail("unexpected character");
                        sel.child.push_back(0);
                    }
                    sel.specificity = spec;
                    return true;
                }
            };
        }

        bool parseSelectors(std::string_view text, std::vector<Selector>& out, std::string& why, size_t& at)
        {
            Parser p{ text, 0, {} };
            out.clear();
            for (;;)
            {
                Selector sel;
                if (!p.complex(sel))
                {
                    why = p.why;
                    at = p.i;
                    out.clear();
                    return false;
                }
                out.push_back(std::move(sel));
                if (p.atEnd())
                    return true;
                if (p.peek() == ',')
                {
                    ++p.i;
                    continue;
                }
                why = "unexpected character";
                at = p.i;
                out.clear();
                return false;
            }
        }

        // ---- matching -----------------------------------------------------------------------------------------------

        namespace
        {
            bool nthMatches(const Nth& t, uint32_t index, uint32_t count) noexcept
            {
                const int pos = t.fromEnd ? static_cast<int>(count) - static_cast<int>(index) + 1
                                          : static_cast<int>(index);
                if (t.a == 0)
                    return pos == t.b;
                const int d = pos - t.b;
                return d % t.a == 0 && d / t.a >= 0;
            }

            bool compoundMatches(const Compound& c, const MatchNode& n) noexcept
            {
                if (c.type != 0 && c.type != n.type)
                    return false;
                if (c.id != 0 && c.id != n.id)
                    return false;
                if ((c.states & n.states) != c.states)
                    return false;
                for (uint64_t cl : c.classes)
                {
                    bool found = false;
                    for (uint32_t k = 0; k < n.classCount && !found; ++k)
                        found = n.classes[k] == cl;
                    if (!found)
                        return false;
                }
                for (const Nth& t : c.nth)
                    if (!nthMatches(t, n.index, n.count))
                        return false;
                return true;
            }

            // parts[0..k] against n (parts[k] must match n itself).
            bool matchFrom(const Selector& s, size_t k, const MatchNode& n) noexcept
            {
                if (!compoundMatches(s.parts[k], n))
                    return false;
                if (k == 0)
                    return true;
                if (s.child[k - 1] != 0)
                    return n.parent != nullptr && matchFrom(s, k - 1, *n.parent);
                for (const MatchNode* a = n.parent; a != nullptr; a = a->parent)
                    if (matchFrom(s, k - 1, *a))
                        return true;
                return false;
            }
        }

        bool matches(const Selector& s, const MatchNode& n) noexcept
        {
            return !s.parts.empty() && matchFrom(s, s.parts.size() - 1, n);
        }

        void SheetIndex::clear()
        {
            selectors.clear();
            byId.clear();
            byClass.clear();
            byType.clear();
            universal.clear();
        }

        void SheetIndex::add(Selector s)
        {
            const uint32_t i = static_cast<uint32_t>(selectors.size());
            const Compound& last = s.parts.back();
            if (last.id != 0)
                byId[last.id].push_back(i);
            else if (!last.classes.empty())
                byClass[last.classes.front()].push_back(i);
            else if (last.type != 0)
                byType[last.type].push_back(i);
            else
                universal.push_back(i);
            selectors.push_back(std::move(s));
        }
    }

    // ---- Tokens ---------------------------------------------------------------------------------------------------

    Tokens::Tokens() : revision_(detail::nextRevision()) {}

    const detail::TokenEntry* Tokens::find(std::string_view name) const
    {
        const uint64_t h = detail::nameHash(name);
        for (const auto& e : entries_)
            if (e.hash == h && e.name == name)
                return &e;
        return nullptr;
    }

    detail::TokenEntry& Tokens::slot(std::string_view name)
    {
        revision_ = detail::nextRevision();
        const uint64_t h = detail::nameHash(name);
        for (auto& e : entries_)
            if (e.hash == h && e.name == name)
                return e;
        entries_.emplace_back();
        entries_.back().hash = h;
        entries_.back().name.assign(name);
        return entries_.back();
    }

    Tokens& Tokens::set(std::string_view name, Col c)
    {
        auto& e = slot(name);
        e.kind = detail::TokenEntry::Kind::color;
        e.c = c;
        return *this;
    }

    Tokens& Tokens::set(std::string_view name, float v)
    {
        auto& e = slot(name);
        e.kind = detail::TokenEntry::Kind::number;
        e.f = v;
        return *this;
    }

    Tokens& Tokens::set(std::string_view name, Length v)
    {
        auto& e = slot(name);
        e.kind = detail::TokenEntry::Kind::length;
        e.l = v;
        return *this;
    }

    Col Tokens::color(std::string_view name, Col fallback) const
    {
        const auto* e = find(name);
        return e != nullptr && e->kind == detail::TokenEntry::Kind::color ? e->c : fallback;
    }

    float Tokens::number(std::string_view name, float fallback) const
    {
        const auto* e = find(name);
        return e != nullptr && e->kind == detail::TokenEntry::Kind::number ? e->f : fallback;
    }

    Length Tokens::length(std::string_view name, Length fallback) const
    {
        const auto* e = find(name);
        if (e == nullptr)
            return fallback;
        if (e->kind == detail::TokenEntry::Kind::length)
            return e->l;
        if (e->kind == detail::TokenEntry::Kind::number)
            return Length(e->f);
        return fallback;
    }

    bool Tokens::has(std::string_view name) const { return find(name) != nullptr; }

    void Tokens::merge(const Tokens& over)
    {
        if (over.entries_.empty())
            return;
        for (const auto& e : over.entries_)
        {
            bool done = false;
            for (auto& mine : entries_)
                if (mine.hash == e.hash && mine.name == e.name)
                {
                    mine = e;
                    done = true;
                    break;
                }
            if (!done)
                entries_.push_back(e);
        }
        revision_ = detail::nextRevision();
    }

    void Tokens::clear()
    {
        entries_.clear();
        revision_ = detail::nextRevision();
    }

    size_t Tokens::size() const { return entries_.size(); }

    // ---- Rule -----------------------------------------------------------------------------------------------------

    Rule::Rule(detail::SheetState* owner, std::string selectors, RuleFn fn)
        : owner_(owner), fn_(std::move(fn)), text_(std::move(selectors))
    {
    }

    Style& Rule::styleRef()
    {
        if (owner_ != nullptr)
            owner_->touch();
        return style_;
    }

    // ---- StyleSheet -----------------------------------------------------------------------------------------------

    StyleSheet::StyleSheet() : state_(std::make_unique<detail::SheetState>())
    {
        state_->touch();
    }

    StyleSheet::~StyleSheet() = default;

    StyleSheet::StyleSheet(StyleSheet&& o) noexcept : state_(std::move(o.state_))
    {
        o.state_ = std::make_unique<detail::SheetState>();
        o.state_->touch();
    }

    StyleSheet& StyleSheet::operator=(StyleSheet&& o) noexcept
    {
        if (this != &o)
        {
            state_ = std::move(o.state_);
            state_->touch();                         // a View that read the old one restyles
            o.state_ = std::make_unique<detail::SheetState>();
            o.state_->touch();
        }
        return *this;
    }

    Rule& StyleSheet::rule(std::string_view selectors) { return rule(selectors, nullptr); }

    Rule& StyleSheet::rule(std::string_view selectors, RuleFn fn)
    {
        auto& st = *state_;
        const uint32_t index = static_cast<uint32_t>(st.rules.size());
        st.rules.emplace_back(&st, std::string(selectors), std::move(fn));
        Rule& r = st.rules.back();
        std::vector<detail::Selector> parsed;
        std::string why;
        size_t at = 0;
        if (detail::parseSelectors(selectors, parsed, why, at))
        {
            r.valid_ = true;
            for (auto& s : parsed)
            {
                s.rule = index;
                st.index.add(std::move(s));
            }
        }
        else
        {
            std::string line = "\"";
            line.append(selectors);
            line += "\": ";
            line += why;
            char buf[48];
            std::snprintf(buf, sizeof buf, " (at %zu)", at);
            line += buf;
            st.errors.push_back(std::move(line));
        }
        st.touch();
        return r;
    }

    StyleSheet& StyleSheet::set(std::string_view name, Col c) { state_->tokens.set(name, c); return *this; }
    StyleSheet& StyleSheet::set(std::string_view name, float v) { state_->tokens.set(name, v); return *this; }
    StyleSheet& StyleSheet::set(std::string_view name, Length v) { state_->tokens.set(name, v); return *this; }
    Tokens& StyleSheet::tokens() { return state_->tokens; }
    const Tokens& StyleSheet::tokens() const { return state_->tokens; }

    void StyleSheet::setTokens(Tokens t)
    {
        state_->tokens = std::move(t);
        state_->touch();
    }

    const std::vector<std::string>& StyleSheet::errors() const { return state_->errors; }
    size_t StyleSheet::size() const { return state_->rules.size(); }

    void StyleSheet::clear()
    {
        auto& st = *state_;
        st.rules.clear();
        st.index.clear();
        st.errors.clear();
        st.tokens.clear();
        st.touch();
    }

    uint64_t StyleSheet::revision() const
    {
        const uint64_t a = state_->rulesRevision, b = state_->tokens.revision();
        return a > b ? a : b;
    }

    StyleSheet& StyleSheet::global()
    {
        static StyleSheet* s = new StyleSheet();
        return *s;
    }

    StyleSheet& StyleSheet::defaults()
    {
        static StyleSheet* s = new StyleSheet();
        return *s;
    }
}

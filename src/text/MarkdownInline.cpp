// The Markdown parser's inline half (text/Markdown.h): code spans, emphasis, links and images, autolinks, raw HTML,
// entities and escapes, in one pass over a block's text plus the delimiter pass the CommonMark specification describes
// in its appendix.
//
// The output is flat (enter, content, leave), so emphasis is two entries put beside its delimiter runs rather than a
// subtree that is moved: no recursion, however deep the nesting. The working list is an arena linked by index.
//
// What keeps hostile text linear: a code span's search remembers where the last run of each length is; the searches
// that can reach the end of the text (a comment's "-->", a declaration's '>') are not repeated once they failed; the
// delimiter pass remembers, for each kind of closer, below which opener there is nothing for it; a link destination
// nests at most kMaxParens parentheses; a label has at most kMaxLabel characters.

#include "MarkdownDetail.h"

#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>

namespace funkgui::text::md
{
    namespace
    {
        struct Entity
        {
            const char* name;
            uint32_t    a, b;
        };
        struct Range
        {
            uint32_t first, last;
        };
        struct Fold
        {
            uint32_t first, last;
            int      stride, delta;
        };
        struct FoldMulti
        {
            uint32_t    cp;
            const char* to;
        };
#include "MarkdownTables.inc"

        constexpr size_t npos = std::string_view::npos;
        constexpr size_t kMaxLabel = 999;            // characters between a label's brackets (the specification's)
        constexpr size_t kMaxEntityName = 32;        // longer than the longest name
        constexpr int    kMaxParens = 32;            // nested in a bare link destination (the specification asks for 3)

        bool asciiPunct(unsigned char c) noexcept
        {
            return (c >= '!' && c <= '/') || (c >= ':' && c <= '@') || (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
        }

        void putUtf8(std::string& out, uint32_t c)
        {
            if (c < 0x80)
                out.push_back(static_cast<char>(c));
            else if (c < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (c >> 6)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
            else if (c < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0 | (c >> 18)));
                out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }

        // The code point that starts at s[at] and the bytes it takes (a malformed one: U+FFFD, one byte).
        uint32_t cpAt(std::string_view s, size_t at, size_t& len) noexcept
        {
            const unsigned char c = static_cast<unsigned char>(s[at]);
            len = 1;
            if (c < 0x80)
                return c;
            const size_t n = c >= 0xF0 ? 4 : (c >= 0xE0 ? 3 : (c >= 0xC0 ? 2 : 0));
            if (n == 0 || at + n > s.size())
                return 0xFFFD;
            uint32_t cp = n == 2 ? (c & 0x1Fu) : (n == 3 ? (c & 0x0Fu) : (c & 0x07u));
            for (size_t k = 1; k < n; ++k)
            {
                const unsigned char d = static_cast<unsigned char>(s[at + k]);
                if ((d & 0xC0u) != 0x80u)
                    return 0xFFFD;
                cp = (cp << 6) | (d & 0x3Fu);
            }
            len = n;
            return cp;
        }

        uint32_t cpBefore(std::string_view s, size_t at) noexcept
        {
            size_t i = at - 1;
            for (int k = 0; k < 3 && i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u; ++k)
                --i;
            size_t len = 0;
            const uint32_t cp = cpAt(s, i, len);
            return i + len == at ? cp : 0xFFFD;
        }

        bool uniSpace(uint32_t c) noexcept
        {
            return c == ' ' || (c >= '\t' && c <= '\r') || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A)
                || c == 0x202F || c == 0x205F || c == 0x3000;
        }

        bool uniPunct(uint32_t c) noexcept
        {
            if (c < 0x80)
                return asciiPunct(static_cast<unsigned char>(c));
            const auto* it = std::upper_bound(std::begin(kPunct), std::end(kPunct), c,
                                              [](uint32_t v, const Range& r) { return v < r.first; });
            return it != std::begin(kPunct) && c <= std::prev(it)->last;
        }

        void foldTo(std::string& out, uint32_t c)
        {
            if (c < 0x80)
            {
                out.push_back(lower(static_cast<char>(c)));
                return;
            }
            const auto* m = std::lower_bound(std::begin(kFoldMulti), std::end(kFoldMulti), c,
                                             [](const FoldMulti& f, uint32_t v) { return f.cp < v; });
            if (m != std::end(kFoldMulti) && m->cp == c)
            {
                out += m->to;
                return;
            }
            const auto* it = std::upper_bound(std::begin(kFold), std::end(kFold), c,
                                              [](uint32_t v, const Fold& r) { return v < r.first; });
            if (it != std::begin(kFold))
            {
                const Fold& f = *std::prev(it);
                if (c <= f.last && (c - f.first) % static_cast<uint32_t>(f.stride) == 0)
                    c = static_cast<uint32_t>(static_cast<int64_t>(c) + f.delta);
            }
            putUtf8(out, c);
        }

        // A label as references are matched: case folded, ends trimmed, inner white space one space.
        std::string normalise(std::string_view s)
        {
            s = trim(s);
            std::string out;
            out.reserve(s.size());
            bool gap = false;
            for (size_t i = 0; i < s.size();)
            {
                if (space(s[i]))
                {
                    gap = true;
                    ++i;
                    continue;
                }
                if (gap)
                    out.push_back(' ');
                gap = false;
                size_t len = 0;
                foldTo(out, cpAt(s, i, len));
                i += len;
            }
            return out;
        }

        // The entity at s[at] == '&': its end and its text appended to out, or npos.
        size_t entity(std::string_view s, size_t at, std::string& out)
        {
            size_t i = at + 1;
            if (i < s.size() && s[i] == '#')
            {
                ++i;
                const bool hex = i < s.size() && (s[i] == 'x' || s[i] == 'X');
                if (hex)
                    ++i;
                const size_t from = i;
                uint32_t v = 0;
                for (; i < s.size() && i - from < (hex ? 6u : 7u); ++i)
                {
                    const char c = lower(s[i]);
                    if (digit(c))
                        v = v * (hex ? 16u : 10u) + static_cast<uint32_t>(c - '0');
                    else if (hex && c >= 'a' && c <= 'f')
                        v = v * 16u + static_cast<uint32_t>(c - 'a' + 10);
                    else
                        break;
                }
                if (i == from || i >= s.size() || s[i] != ';')
                    return npos;
                putUtf8(out, v == 0 || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF) ? 0xFFFDu : v);
                return i + 1;
            }
            const size_t from = i;
            while (i < s.size() && i - from <= kMaxEntityName && alnum(s[i]))
                ++i;
            if (i == from || i >= s.size() || s[i] != ';')
                return npos;
            const std::string_view name = s.substr(from, i - from);
            const auto* e = std::lower_bound(std::begin(kEntities), std::end(kEntities), name,
                                             [](const Entity& en, std::string_view v) { return en.name < v; });
            if (e == std::end(kEntities) || name != e->name)
                return npos;
            putUtf8(out, e->a);
            if (e->b != 0)
                putUtf8(out, e->b);
            return i + 1;
        }

        size_t skipSpaces(std::string_view s, size_t i) noexcept
        {
            while (i < s.size() && space(s[i]))
                ++i;
            return i;
        }

        // Spaces and tabs, at most one line end, spaces and tabs.
        size_t skipToToken(std::string_view s, size_t i) noexcept
        {
            while (i < s.size() && blank(s[i]))
                ++i;
            if (i < s.size() && s[i] == '\n')
            {
                ++i;
                while (i < s.size() && blank(s[i]))
                    ++i;
            }
            return i;
        }

        // The closing tag or the open tag at s[at] == '<', or npos.
        size_t tagEnd(std::string_view s, size_t at) noexcept
        {
            size_t i = at + 1;
            const bool closing = i < s.size() && s[i] == '/';
            if (closing)
                ++i;
            if (i >= s.size() || !alpha(s[i]))
                return npos;
            while (i < s.size() && (alnum(s[i]) || s[i] == '-'))
                ++i;
            if (closing)
            {
                i = skipSpaces(s, i);
                return i < s.size() && s[i] == '>' ? i + 1 : npos;
            }
            for (;;)
            {
                const size_t before = i;
                i = skipSpaces(s, i);
                if (i >= s.size())
                    return npos;
                if (s[i] == '>')
                    return i + 1;
                if (s[i] == '/')
                    return i + 1 < s.size() && s[i + 1] == '>' ? i + 2 : npos;
                if (i == before || !(alpha(s[i]) || s[i] == '_' || s[i] == ':'))
                    return npos;
                while (i < s.size() && (alnum(s[i]) || s[i] == '_' || s[i] == ':' || s[i] == '.' || s[i] == '-'))
                    ++i;
                const size_t eq = skipSpaces(s, i);
                if (eq >= s.size() || s[eq] != '=')
                    continue;
                i = skipSpaces(s, eq + 1);
                if (i >= s.size())
                    return npos;
                if (s[i] == '"' || s[i] == '\'')
                {
                    i = s.find(s[i], i + 1);
                    if (i == npos)
                        return npos;
                    ++i;
                    continue;
                }
                const size_t v = i;
                while (i < s.size() && !space(s[i]) && s[i] != '"' && s[i] != '\'' && s[i] != '=' && s[i] != '<'
                       && s[i] != '>' && s[i] != '`')
                    ++i;
                if (i == v)
                    return npos;
            }
        }

        size_t after(std::string_view s, size_t from, std::string_view what) noexcept
        {
            const size_t e = s.find(what, from);
            return e == npos ? npos : e + what.size();
        }

        // A link destination at s[i]; its end, or npos.
        size_t destination(std::string_view s, size_t i, std::string& out)
        {
            if (i < s.size() && s[i] == '<')
            {
                const size_t from = ++i;
                for (; i < s.size() && s[i] != '>'; ++i)
                {
                    if (s[i] == '\n' || s[i] == '<')
                        return npos;
                    if (s[i] == '\\' && i + 1 < s.size() && asciiPunct(static_cast<unsigned char>(s[i + 1])))
                        ++i;
                }
                if (i >= s.size())
                    return npos;
                out = unescape(s.substr(from, i - from));
                return i + 1;
            }
            const size_t from = i;
            int open = 0;
            for (; i < s.size(); ++i)
            {
                const unsigned char c = static_cast<unsigned char>(s[i]);
                if (c == '\\' && i + 1 < s.size() && asciiPunct(static_cast<unsigned char>(s[i + 1])))
                    ++i;
                else if (c == '(')
                {
                    if (++open > kMaxParens)
                        return npos;
                }
                else if (c == ')')
                {
                    if (open == 0)
                        break;
                    --open;
                }
                else if (c <= 0x20 || c == 0x7F)
                    break;
            }
            if (open != 0)
                return npos;
            out = unescape(s.substr(from, i - from));
            return i;
        }

        // A link title at s[i] (its opening quote or parenthesis); its end, or npos.
        size_t title(std::string_view s, size_t i, std::string& out)
        {
            if (i >= s.size() || (s[i] != '"' && s[i] != '\'' && s[i] != '('))
                return npos;
            const char close = s[i] == '(' ? ')' : s[i];
            const size_t from = ++i;
            for (; i < s.size() && s[i] != close; ++i)
            {
                if (close == ')' && s[i] == '(')
                    return npos;
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
            }
            if (i >= s.size())
                return npos;
            out = unescape(s.substr(from, i - from));
            return i + 1;
        }

        // A label `[...]` at s[at]: its end, or npos.
        size_t labelEnd(std::string_view s, size_t at) noexcept
        {
            if (at >= s.size() || s[at] != '[')
                return npos;
            for (size_t i = at + 1; i < s.size() && i - at <= kMaxLabel + 1; ++i)
            {
                if (s[i] == ']')
                    return i + 1;
                if (s[i] == '[')
                    return npos;
                if (s[i] == '\\' && i + 1 < s.size() && asciiPunct(static_cast<unsigned char>(s[i + 1])))
                    ++i;
            }
            return npos;
        }

        // ---- the inline parser -----------------------------------------------------------------------------------

        using Kind = MarkdownInline::Kind;
        using Nest = MarkdownInline::Nest;

        struct Tok
        {
            Kind kind = Kind::text;
            Nest nest = Nest::leaf;
            bool automatic = false;                  // a bare URL's link: undone inside a link
            int  prev = -1, next = -1;
            std::string text;
            LinkPtr link;
        };

        struct Delim                                 // a run of * _ or ~
        {
            char cc = 0;
            int  num = 0, orig = 0;
            int  tok = -1;
            int  prev = -1, next = -1;               // in the delimiter stack
            bool open = false, close = false;
            bool inWord = false;                     // a letter or a digit right before it
        };

        struct Bracket
        {
            int    tok = -1;
            int    prev = -1;
            int    delims = -1;                      // the top of the delimiter stack when it opened
            size_t after = 0;                        // the text's position after '['
            bool   image = false, active = true;
            bool   bracketAfter = false;
        };

        class Parser
        {
        public:
            Parser(const InlineInput& in, bool& usesRefs)
                : s_(in.text), refs_(in.refs), tail_(in.tail), usesRefs_(usesRefs)
            {
            }

            void run(std::vector<MarkdownInline>& out)
            {
                while (pos_ < s_.size())
                    step();
                if (tail_)
                    closeTail();
                emphasis(-1);
                collect(out);
            }

        private:
            std::string_view s_;
            const RefMap* refs_;
            bool tail_;
            bool& usesRefs_;
            size_t pos_ = 0;
            std::vector<Tok> toks_;
            int first_ = -1, last_ = -1;
            std::vector<Delim> delims_;
            int top_ = -1;
            std::vector<Bracket> brackets_;
            int bracket_ = -1;
            std::unordered_map<size_t, size_t> ticks_;   // length of a backtick run: where the last one starts
            bool ticksScanned_ = false;
            bool noComment_ = false, noPi_ = false, noDecl_ = false, noCdata_ = false;

            // ---- the list ---------------------------------------------------------------------------------------

            int make(Kind k, Nest n)
            {
                Tok t;
                t.kind = k;
                t.nest = n;
                toks_.push_back(std::move(t));
                return static_cast<int>(toks_.size()) - 1;
            }

            Tok& tok(int i) { return toks_[static_cast<size_t>(i)]; }
            Delim& delim(int i) { return delims_[static_cast<size_t>(i)]; }
            Bracket& bracket(int i) { return brackets_[static_cast<size_t>(i)]; }

            void link(int prev, int t, int next)
            {
                tok(t).prev = prev;
                tok(t).next = next;
                (prev >= 0 ? tok(prev).next : first_) = t;
                (next >= 0 ? tok(next).prev : last_) = t;
            }
            int append(int t)
            {
                link(last_, t, -1);
                return t;
            }
            void insertAfter(int at, int t) { link(at, t, tok(at).next); }
            void insertBefore(int at, int t) { link(tok(at).prev, t, at); }
            void unlink(int t)
            {
                const int p = tok(t).prev, n = tok(t).next;
                (p >= 0 ? tok(p).next : first_) = n;
                (n >= 0 ? tok(n).prev : last_) = p;
            }

            int appendText(std::string_view t)
            {
                const int i = append(make(Kind::text, Nest::leaf));
                tok(i).text.assign(t);
                return i;
            }

            char peek(size_t ahead = 0) const noexcept { return pos_ + ahead < s_.size() ? s_[pos_ + ahead] : '\0'; }

            // ---- one step ---------------------------------------------------------------------------------------

            void step()
            {
                const char c = s_[pos_];
                switch (c)
                {
                    case '\n': newline(); return;
                    case '\\': backslash(); return;
                    case '`': backticks(); return;
                    case '*':
                    case '_':
                    case '~': run(c); return;
                    case '[':
                        open(false);
                        return;
                    case '!':
                        if (peek(1) == '[')
                        {
                            open(true);
                            return;
                        }
                        break;
                    case ']': close(); return;
                    case '<':
                        if (angle())
                            return;
                        break;
                    case '&':
                    {
                        std::string e;
                        const size_t end = entity(s_, pos_, e);
                        if (end != npos)
                        {
                            appendText(e);
                            pos_ = end;
                            return;
                        }
                        break;
                    }
                    case '\0':
                        appendText("\xEF\xBF\xBD");
                        ++pos_;
                        return;
                    case 'h':
                    case 'H':
                    case 'w':
                    case 'W':
                    case 'f':
                    case 'F':
                        if (bareUrl())
                            return;
                        break;
                    default: break;
                }
                plain();
            }

            static bool special(char c) noexcept
            {
                switch (c)
                {
                    case '\n': case '\\': case '`': case '*': case '_': case '~': case '[': case '!': case ']':
                    case '<': case '&': case '\0': return true;
                    default: return false;
                }
            }

            // Where a bare URL may start: not inside a word, and `www.` only at the start, after white space, or after
            // * _ ~ (
            bool urlBoundary(size_t at) const noexcept
            {
                if (at == 0)
                    return true;
                const char b = s_[at - 1];
                if (lower(s_[at]) != 'w')
                    return !alnum(b);
                return space(b) || b == '*' || b == '_' || b == '~' || b == '(';
            }

            void plain()
            {
                size_t i = pos_ + 1;                 // the first byte is text whatever it is
                for (; i < s_.size() && !special(s_[i]); ++i)
                {
                    const char c = lower(s_[i]);
                    if ((c == 'h' || c == 'w' || c == 'f') && urlBoundary(i))
                        break;
                }
                appendText(s_.substr(pos_, i - pos_));
                pos_ = i;
            }

            void newline()
            {
                ++pos_;
                bool hard = false;
                if (last_ >= 0 && tok(last_).kind == Kind::text)
                {
                    std::string& t = tok(last_).text;
                    size_t n = t.size();
                    while (n > 0 && t[n - 1] == ' ')
                        --n;
                    hard = t.size() - n >= 2;
                    t.resize(n);
                }
                append(make(hard ? Kind::hardBreak : Kind::softBreak, Nest::leaf));
                while (blank(peek()))
                    ++pos_;
            }

            void backslash()
            {
                ++pos_;
                const char c = peek();
                if (c == '\n')
                {
                    ++pos_;
                    append(make(Kind::hardBreak, Nest::leaf));
                    while (blank(peek()))
                        ++pos_;
                }
                else if (asciiPunct(static_cast<unsigned char>(c)))
                {
                    appendText(s_.substr(pos_, 1));
                    ++pos_;
                }
                else
                    appendText("\\");
            }

            size_t runOf(char c, size_t at) const noexcept
            {
                size_t i = at;
                while (i < s_.size() && s_[i] == c)
                    ++i;
                return i - at;
            }

            void codeSpan(std::string_view inner)
            {
                std::string t(inner);
                std::replace(t.begin(), t.end(), '\n', ' ');
                if (t.size() > 2 && t.front() == ' ' && t.back() == ' ' && t.find_first_not_of(' ') != npos)
                    t = t.substr(1, t.size() - 2);
                putNul(t);
                const int i = append(make(Kind::code, Nest::leaf));
                tok(i).text = std::move(t);
            }

            static void putNul(std::string& t)
            {
                for (size_t i = t.find('\0'); i != npos; i = t.find('\0', i))
                    t.replace(i, 1, "\xEF\xBF\xBD");
            }

            void backticks()
            {
                const size_t n = runOf('`', pos_);
                const size_t from = pos_ + n;
                if (!ticksScanned_)
                {
                    ticksScanned_ = true;
                    for (size_t i = from; i < s_.size();)
                    {
                        i = s_.find('`', i);
                        if (i == npos)
                            break;
                        const size_t k = runOf('`', i);
                        ticks_[k] = i;
                        i += k;
                    }
                }
                const auto it = ticks_.find(n);
                if (it != ticks_.end() && it->second >= from)
                    for (size_t i = from; i < s_.size();)
                    {
                        i = s_.find('`', i);
                        if (i == npos)
                            break;
                        const size_t k = runOf('`', i);
                        if (k == n)
                        {
                            codeSpan(s_.substr(from, i - from));
                            pos_ = i + n;
                            return;
                        }
                        i += k;
                    }
                if (tail_)                           // still being written: code to the end
                {
                    std::string_view rest = s_.substr(from);
                    while (!rest.empty() && rest.back() == '`')
                        rest.remove_suffix(1);
                    if (!rest.empty())
                        codeSpan(rest);
                    pos_ = s_.size();
                    return;
                }
                appendText(s_.substr(pos_, n));
                pos_ = from;
            }

            // ---- emphasis ---------------------------------------------------------------------------------------

            void run(char c)
            {
                const size_t n = runOf(c, pos_);
                const uint32_t before = pos_ == 0 ? '\n' : cpBefore(s_, pos_);
                size_t len = 0;
                const uint32_t next = pos_ + n >= s_.size() ? '\n' : cpAt(s_, pos_ + n, len);
                const bool spaceAfter = uniSpace(next), spaceBefore = uniSpace(before);
                const bool punctAfter = uniPunct(next), punctBefore = uniPunct(before);
                const bool left = !spaceAfter && (!punctAfter || spaceBefore || punctBefore);
                const bool right = !spaceBefore && (!punctBefore || spaceAfter || punctAfter);
                Delim d;
                d.cc = c;
                d.num = d.orig = static_cast<int>(n);
                d.open = c == '_' ? left && (!right || punctBefore) : left;
                d.close = c == '_' ? right && (!left || punctAfter) : right;
                d.inWord = !spaceBefore && !punctBefore;
                d.tok = appendText(s_.substr(pos_, n));
                pos_ += n;
                if (c == '~' && n > 2)
                    return;
                if (!d.open && !d.close && !(tail_ && pos_ == s_.size()))
                    return;
                d.prev = top_;
                delims_.push_back(d);
                const int i = static_cast<int>(delims_.size()) - 1;
                if (top_ >= 0)
                    delim(top_).next = i;
                top_ = i;
            }

            void dropDelim(int i)
            {
                const int p = delim(i).prev, n = delim(i).next;
                if (p >= 0)
                    delim(p).next = n;
                if (n >= 0)
                    delim(n).prev = p;
                else
                    top_ = p;
            }

            // A pair of `use` delimiters of opener o and closer c becomes an emphasis.
            void wrap(int o, int c, int use)
            {
                Delim& od = delim(o);
                Delim& cd = delim(c);
                const Kind k = od.cc == '~' ? Kind::strike : (use == 2 ? Kind::strong : Kind::emphasis);
                const int a = make(k, Nest::enter), b = make(k, Nest::leave);
                insertAfter(od.tok, a);
                insertBefore(cd.tok, b);
                od.num -= use;
                cd.num -= use;
                tok(od.tok).text.resize(static_cast<size_t>(od.num));
                tok(cd.tok).text.resize(static_cast<size_t>(cd.num));
            }

            // The specification's "process emphasis": matches the delimiters above `bottom` and removes them.
            // keep: leaves the unmatched ones on the stack.
            void emphasis(int bottom, bool keep = false)
            {
                // Below which delimiter there is no opener for a closer: by kind, whether the closer can open too, and
                // its length modulo 3 (~: its length).
                int floor[3][2][3];
                for (auto& a : floor)
                    for (auto& b : a)
                        for (int& v : b)
                            v = bottom;
                int c = top_;
                while (c >= 0 && delim(c).prev > bottom)
                    c = delim(c).prev;
                if (c <= bottom)
                    return;
                while (c >= 0)
                {
                    const Delim cd = delim(c);
                    if (!cd.close)
                    {
                        c = cd.next;
                        continue;
                    }
                    const int kind = cd.cc == '*' ? 0 : (cd.cc == '_' ? 1 : 2);
                    int& low = floor[kind][cd.open ? 1 : 0][cd.orig % 3];
                    int o = cd.prev;
                    bool found = false;
                    while (o > low)                  // indices grow up the stack; low >= bottom >= -1
                    {
                        const Delim& od = delim(o);
                        if (od.cc == cd.cc && od.open)
                        {
                            const bool odd = (cd.open || od.close) && cd.orig % 3 != 0 && (od.orig + cd.orig) % 3 == 0;
                            if (cd.cc == '~' ? od.num == cd.num : !odd)
                            {
                                found = true;
                                break;
                            }
                        }
                        o = od.prev;
                    }
                    if (!found)
                    {
                        low = std::max(bottom, cd.prev);
                        const int next = cd.next;
                        if (!cd.open && !keep)
                            dropDelim(c);
                        c = next;
                        continue;
                    }
                    while (delim(c).prev != o)
                        dropDelim(delim(c).prev);
                    const int use = cd.cc == '~' ? cd.num : (cd.num >= 2 && delim(o).num >= 2 ? 2 : 1);
                    wrap(o, c, use);
                    if (delim(o).num == 0)
                    {
                        unlink(delim(o).tok);
                        dropDelim(o);
                    }
                    if (delim(c).num == 0)
                    {
                        const int next = delim(c).next;
                        unlink(delim(c).tok);
                        dropDelim(c);
                        c = next;
                    }
                }
                if (!keep)
                    while (top_ > bottom)
                        dropDelim(top_);
            }

            // The end of a streamed text: a closer that is half there is taken away, and what is open is closed.
            void closeTail()
            {
                if (top_ >= 0 && delim(top_).tok == last_)
                {
                    const Delim& d = delim(top_);
                    for (int o = d.prev; o >= 0; o = delim(o).prev)
                        if (delim(o).cc == d.cc && delim(o).open)
                        {
                            if (delim(o).num > d.num)
                            {
                                unlink(d.tok);
                                dropDelim(top_);
                            }
                            break;
                        }
                }
                emphasis(-1, true);
                for (int i = top_; i >= 0; i = delim(i).prev)
                {
                    Delim& d = delim(i);
                    if (d.tok == last_)
                    {
                        unlink(d.tok);               // it opens nothing yet
                        continue;
                    }
                    if (!d.open || d.inWord)
                        continue;
                    while (d.num > 0)
                    {
                        const int use = d.cc == '~' ? d.num : (d.num >= 2 ? 2 : 1);
                        const Kind k = d.cc == '~' ? Kind::strike : (use == 2 ? Kind::strong : Kind::emphasis);
                        insertAfter(d.tok, make(k, Nest::enter));
                        append(make(k, Nest::leave));
                        d.num -= use;
                    }
                    unlink(d.tok);
                }
                top_ = -1;
            }

            // ---- links and images -------------------------------------------------------------------------------

            void open(bool image)
            {
                if (bracket_ >= 0)
                    bracket(bracket_).bracketAfter = true;
                Bracket b;
                b.image = image;
                b.tok = appendText(image ? "![" : "[");
                b.prev = bracket_;
                b.delims = top_;
                pos_ += image ? 2 : 1;
                b.after = pos_;
                brackets_.push_back(b);
                bracket_ = static_cast<int>(brackets_.size()) - 1;
            }

            // `(destination "title")` at pos_: its end, or npos.
            size_t inlineTarget(MarkdownLink& l) const
            {
                size_t i = skipSpaces(s_, pos_ + 1);
                i = destination(s_, i, l.url);
                if (i == npos)
                    return npos;
                const size_t t = skipSpaces(s_, i);
                if (t > i)
                {
                    const size_t e = title(s_, t, l.title);
                    i = e != npos ? skipSpaces(s_, e) : t;
                }
                return i < s_.size() && s_[i] == ')' ? i + 1 : npos;
            }

            LinkPtr reference(std::string_view label)
            {
                if (trim(label).empty())
                    return nullptr;
                usesRefs_ = true;
                if (refs_ == nullptr || refs_->empty())
                    return nullptr;
                const auto it = refs_->find(normalise(label));
                return it == refs_->end() ? nullptr : it->second;
            }

            void close()
            {
                const size_t at = pos_++;
                if (bracket_ < 0)
                {
                    appendText("]");
                    return;
                }
                const Bracket b = bracket(bracket_);
                if (!b.active)
                {
                    appendText("]");
                    bracket_ = b.prev;
                    return;
                }
                LinkPtr target;
                size_t end = npos;
                if (peek() == '(')
                {
                    MarkdownLink l;
                    end = inlineTarget(l);
                    if (end != npos)
                        target = std::make_shared<const MarkdownLink>(std::move(l));
                    else if (tail_ && s_.find(')', pos_) == npos)
                    {
                        target = std::make_shared<const MarkdownLink>();   // the target is still being written
                        end = s_.size();
                    }
                }
                if (target == nullptr)
                {
                    const size_t e = labelEnd(s_, pos_);
                    if (e != npos && e > pos_ + 2)
                    {
                        target = reference(s_.substr(pos_ + 1, e - pos_ - 2));
                        end = e;
                    }
                    else if (!b.bracketAfter && at - b.after <= kMaxLabel)
                    {
                        target = reference(s_.substr(b.after, at - b.after));
                        end = e != npos ? e : pos_;
                    }
                }
                if (target == nullptr)
                {
                    bracket_ = b.prev;
                    appendText("]");
                    return;
                }
                pos_ = end;
                emphasis(b.delims);
                const Kind k = b.image ? Kind::image : Kind::link;
                Tok& t = tok(b.tok);                 // the bracket itself becomes the opening entry
                t.kind = k;
                t.nest = Nest::enter;
                t.text.clear();
                t.link = std::move(target);
                if (!b.image)
                    for (int i = tok(b.tok).next; i >= 0;)
                    {
                        const int next = tok(i).next;
                        if (tok(i).automatic)
                            unlink(i);
                        i = next;
                    }
                append(make(k, Nest::leave));
                bracket_ = b.prev;
                if (!b.image)                        // no links in links
                    for (int i = bracket_; i >= 0; i = bracket(i).prev)
                        if (!bracket(i).image)
                        {
                            if (!bracket(i).active)
                                break;
                            bracket(i).active = false;
                        }
            }

            void appendLink(std::string url, std::string_view shown, bool automatic)
            {
                MarkdownLink l;
                l.url = std::move(url);
                const int a = append(make(Kind::link, Nest::enter));
                tok(a).link = std::make_shared<const MarkdownLink>(std::move(l));
                tok(a).automatic = automatic;
                appendText(shown);
                const int z = append(make(Kind::link, Nest::leave));
                tok(z).automatic = automatic;
            }

            // `<scheme:...>`, `<user@host>` or raw HTML at pos_.
            bool angle()
            {
                const size_t from = pos_ + 1;
                size_t i = from;
                if (i < s_.size() && alpha(s_[i]))
                {
                    while (i < s_.size() && i - from <= 32 && (alnum(s_[i]) || s_[i] == '+' || s_[i] == '.' || s_[i] == '-'))
                        ++i;
                    if (i < s_.size() && s_[i] == ':' && i - from >= 2 && i - from <= 32)
                    {
                        while (i < s_.size() && static_cast<unsigned char>(s_[i]) > 0x20 && s_[i] != '<' && s_[i] != '>')
                            ++i;
                        if (i < s_.size() && s_[i] == '>')
                        {
                            const std::string_view u = s_.substr(from, i - from);
                            appendLink(std::string(u), u, false);
                            pos_ = i + 1;
                            return true;
                        }
                    }
                }
                if (const size_t e = address(from); e != npos)
                {
                    const std::string_view u = s_.substr(from, e - from);
                    appendLink("mailto:" + std::string(u), u, false);
                    pos_ = e + 1;
                    return true;
                }
                const size_t end = html();
                if (end == npos)
                    return false;
                const int t = append(make(Kind::html, Nest::leaf));
                tok(t).text.assign(s_.substr(pos_, end - pos_));
                putNul(tok(t).text);
                pos_ = end;
                return true;
            }

            // The specification's e-mail address up to a '>': where the '>' is, or npos.
            size_t address(size_t i) const noexcept
            {
                const size_t from = i;
                constexpr std::string_view kExtra = ".!#$%&'*+/=?^_`{|}~-";
                while (i < s_.size() && (alnum(s_[i]) || kExtra.find(s_[i]) != npos))
                    ++i;
                if (i == from || i >= s_.size() || s_[i] != '@')
                    return npos;
                for (;;)
                {
                    const size_t label = ++i;
                    while (i < s_.size() && (alnum(s_[i]) || s_[i] == '-'))
                        ++i;
                    if (i == label || i - label > 63 || s_[label] == '-' || s_[i - 1] == '-' || i >= s_.size())
                        return npos;
                    if (s_[i] == '>')
                        return i;
                    if (s_[i] != '.')
                        return npos;
                }
            }

            size_t html() noexcept
            {
                const char c = peek(1);
                bool* failed = nullptr;
                if (c == '?')
                    failed = &noPi_;
                else if (c == '!')
                    failed = peek(2) == '-' ? &noComment_ : (peek(2) == '[' ? &noCdata_ : &noDecl_);
                if (failed != nullptr && *failed)
                    return npos;
                const size_t e = htmlEnd(s_, pos_, false);
                // Not found although it began: its end is nowhere in the rest of the text.
                if (e == npos && failed != nullptr
                    && (c == '?' || (failed == &noComment_ && peek(3) == '-') || (failed == &noDecl_ && alpha(peek(2)))
                        || (failed == &noCdata_ && s_.substr(pos_, 9) == "<![CDATA[")))
                    *failed = true;
                return e;
            }

            // ---- bare URLs (GFM's extended autolinks) -------------------------------------------------------------

            // The end of the domain at i, or i when it is none: labels of letters, digits, - and _ with a '.' between
            // (`dot`: at least one), no '_' in the last two but one that ends the text's emphasis (`_www.a.com_`). A name
            // is at most kMaxDomain bytes, so that a text that keeps starting one costs no more than that each time.
            size_t domainEnd(size_t i, bool dot) const noexcept
            {
                constexpr size_t kMaxDomain = 1024;
                const size_t from = i;
                int dots = 0, under = 0, underBefore = 0;
                for (; i < s_.size(); ++i)
                {
                    if (i - from > kMaxDomain)
                        return from;
                    const unsigned char c = static_cast<unsigned char>(s_[i]);
                    if (c == '_')
                        ++under;
                    else if (c == '.')
                    {
                        if (i + 1 >= s_.size() || !(alnum(s_[i + 1]) || s_[i + 1] == '-' || s_[i + 1] == '_'
                                                    || static_cast<unsigned char>(s_[i + 1]) >= 0x80))
                            break;
                        underBefore = under;
                        under = 0;
                        ++dots;
                    }
                    else if (!(alnum(s_[i]) || c == '-' || c >= 0x80))
                        break;
                }
                if (i >= s_.size() || (s_[i] != '/' && s_[i] != ':' && s_[i] != '?' && s_[i] != '#'))
                    for (; i > from && s_[i - 1] == '_'; --i)
                        --under;
                if (i == from || under > 0 || underBefore > 0 || (dot && dots == 0))
                    return from;
                return i;
            }

            bool bareUrl()
            {
                if (!urlBoundary(pos_))
                    return false;
                size_t host = pos_;
                bool www = false;
                if (startsWithCi(s_, pos_, "www."))
                    www = true;
                else if (startsWithCi(s_, pos_, "http://"))
                    host += 7;
                else if (startsWithCi(s_, pos_, "https://"))
                    host += 8;
                else if (startsWithCi(s_, pos_, "ftp://"))
                    host += 6;
                else
                    return false;
                size_t end = domainEnd(host, www);
                if (end == host || (!www && !alnum(s_[host]) && static_cast<unsigned char>(s_[host]) < 0x80))
                    return false;
                const bool inBracket = bracket_ >= 0;
                int parens = 0;                      // ')' less '(' in the link
                while (end < s_.size() && !space(s_[end]) && s_[end] != '<' && s_[end] != '\0'
                       && !(inBracket && s_[end] == ']'))
                    ++end;
                for (size_t i = host; i < end; ++i)
                    parens += s_[i] == ')' ? 1 : (s_[i] == '(' ? -1 : 0);
                while (end > host)                   // trailing punctuation is the sentence's
                {
                    const char c = s_[end - 1];
                    if (c == '?' || c == '!' || c == '.' || c == ',' || c == ':' || c == '*' || c == '_' || c == '~'
                        || c == '\'' || c == '"')
                        --end;
                    else if (c == ')' && parens > 0)
                    {
                        --end;
                        --parens;
                    }
                    else if (c == ';')
                    {
                        size_t i = end - 1;
                        while (i > host && alnum(s_[i - 1]))
                            --i;
                        end = i < end - 1 && i > host && s_[i - 1] == '&' ? i - 1 : end - 1;
                    }
                    else
                        break;
                }
                if (end <= host)
                    return false;
                const std::string_view u = s_.substr(pos_, end - pos_);
                appendLink((www ? "http://" : "") + std::string(u), u, true);
                pos_ = end;
                return true;
            }

            // ---- the result ---------------------------------------------------------------------------------------

            static void pushText(std::vector<MarkdownInline>& out, std::string_view t)
            {
                if (t.empty())
                    return;
                MarkdownInline m;
                m.text.assign(t);
                out.push_back(std::move(m));
            }

            // One text entry, its e-mail addresses made links (GFM).
            static void pushAddresses(std::vector<MarkdownInline>& out, std::string_view t)
            {
                size_t done = 0;
                for (size_t at = t.find('@'); at != npos; at = t.find('@', at + 1))
                {
                    size_t a = at;
                    while (a > done && (alnum(t[a - 1]) || t[a - 1] == '.' || t[a - 1] == '+' || t[a - 1] == '-'
                                        || t[a - 1] == '_'))
                        --a;
                    size_t z = at + 1;
                    int dots = 0;
                    while (z < t.size())
                    {
                        if (alnum(t[z]) || t[z] == '-' || t[z] == '_')
                            ++z;
                        else if (t[z] == '.' && z + 1 < t.size() && alnum(t[z + 1]))
                        {
                            ++dots;
                            ++z;
                        }
                        else
                            break;
                    }
                    if (a == at || dots == 0 || !alpha(t[z - 1]) || (z < t.size() && (t[z] == '@')))
                        continue;
                    constexpr std::string_view kMail = "mailto:";
                    const bool scheme = a >= done + kMail.size() && startsWithCi(t, a - kMail.size(), kMail)
                        && (a - kMail.size() == done || !alnum(t[a - kMail.size() - 1]));
                    const size_t from = scheme ? a - kMail.size() : a;
                    pushText(out, t.substr(done, from - done));
                    const std::string_view shown = t.substr(from, z - from);
                    MarkdownInline m;
                    m.kind = Kind::link;
                    m.nest = Nest::enter;
                    MarkdownLink l;
                    l.url = (scheme ? "" : "mailto:") + std::string(shown);
                    m.link = std::make_shared<const MarkdownLink>(std::move(l));
                    out.push_back(std::move(m));
                    pushText(out, shown);
                    MarkdownInline e;
                    e.kind = Kind::link;
                    e.nest = Nest::leave;
                    out.push_back(std::move(e));
                    done = z;
                    at = z - 1;
                }
                pushText(out, t.substr(done));
            }

            void collect(std::vector<MarkdownInline>& out)
            {
                std::string text;
                int links = 0;
                const auto flush = [&]
                {
                    if (links > 0 || text.find('@') == npos)
                        pushText(out, text);
                    else
                        pushAddresses(out, text);
                    text.clear();
                };
                for (int i = first_; i >= 0; i = tok(i).next)
                {
                    Tok& t = tok(i);
                    if (t.kind == Kind::text)
                    {
                        text += t.text;
                        continue;
                    }
                    flush();
                    if (t.kind == Kind::link || t.kind == Kind::image)
                        links += t.nest == Nest::enter ? 1 : -1;
                    MarkdownInline m;
                    m.kind = t.kind;
                    m.nest = t.nest;
                    m.text = std::move(t.text);
                    m.link = std::move(t.link);
                    out.push_back(std::move(m));
                }
                flush();
            }
        };
    }

    // ---- shared with the block half ------------------------------------------------------------------------------

    bool startsWithCi(std::string_view s, size_t at, std::string_view word) noexcept
    {
        if (at > s.size() || s.size() - at < word.size())
            return false;
        for (size_t i = 0; i < word.size(); ++i)
            if (lower(s[at + i]) != word[i])
                return false;
        return true;
    }

    std::string_view trim(std::string_view s) noexcept
    {
        while (!s.empty() && space(s.front()))
            s.remove_prefix(1);
        while (!s.empty() && space(s.back()))
            s.remove_suffix(1);
        return s;
    }

    std::string unescape(std::string_view s)
    {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();)
        {
            if (s[i] == '\\' && i + 1 < s.size() && asciiPunct(static_cast<unsigned char>(s[i + 1])))
            {
                out.push_back(s[i + 1]);
                i += 2;
                continue;
            }
            if (s[i] == '&')
            {
                const size_t e = entity(s, i, out);
                if (e != npos)
                {
                    i = e;
                    continue;
                }
            }
            if (s[i] == '\0')
                out += "\xEF\xBF\xBD";
            else
                out.push_back(s[i]);
            ++i;
        }
        return out;
    }

    size_t htmlEnd(std::string_view s, size_t at, bool tagsOnly) noexcept
    {
        if (at + 1 >= s.size() || s[at] != '<')
            return npos;
        const char c = s[at + 1];
        if (c != '!' && c != '?')
            return tagEnd(s, at);
        if (tagsOnly)
            return npos;
        if (c == '?')
            return after(s, at + 2, "?>");
        const std::string_view rest = s.substr(at);
        if (rest.substr(0, 4) == "<!--")
        {
            if (rest.substr(4, 1) == ">")
                return at + 5;
            if (rest.substr(4, 2) == "->")
                return at + 6;
            return after(s, at + 4, "-->");
        }
        if (rest.substr(0, 9) == "<![CDATA[")
            return after(s, at + 9, "]]>");
        if (rest.size() > 2 && alpha(rest[2]))
            return after(s, at + 2, ">");
        return npos;
    }

    size_t parseDefinition(std::string_view s, std::string& label, MarkdownLink& out)
    {
        size_t i = labelEnd(s, 0);
        if (i == npos || i >= s.size() || s[i] != ':')
            return 0;
        const std::string_view raw = s.substr(1, i - 2);
        if (trim(raw).empty())
            return 0;
        i = skipToToken(s, i + 1);
        const size_t dest = i;
        if (i >= s.size())
            return 0;
        i = destination(s, i, out.url);
        if (i == npos || i == dest)
            return 0;
        const auto lineEnd = [&s](size_t at)         // only blanks up to the line's end: past it, else 0
        {
            while (at < s.size() && blank(s[at]))
                ++at;
            if (at >= s.size())
                return at;
            return s[at] == '\n' ? at + 1 : size_t{ 0 };
        };
        const size_t t = skipToToken(s, i);
        size_t end = 0;
        if (t > i)
        {
            const size_t e = title(s, t, out.title);
            end = e != npos ? lineEnd(e) : 0;
        }
        if (end == 0)
        {
            out.title.clear();
            end = lineEnd(i);                        // without the title, when it is not alone on its lines
        }
        if (end != 0)
            label = normalise(raw);
        return end;
    }

    void parseInlines(const InlineInput& in, std::vector<MarkdownInline>& out, bool& usesRefs)
    {
        Parser(in, usesRefs).run(out);
    }
}

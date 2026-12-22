// The Markdown parser's block half and the document (text/Markdown.h): lines to a tree of blocks, by the strategy the
// CommonMark specification describes in its appendix (each line is matched against the open containers, may start new
// blocks, and what is left is added to the innermost open one), and MarkdownDocument, which parses again only what a
// change to the source can reach.
//
// Why reparsing from one block back is enough: a top-level block's extent depends on its own lines and on the line
// after it (which may continue it), never on more. So a change inside block K can change K and join K to K - 1, and
// the parse starts at K - 1. It stops at the first line, past the change, that starts a top-level block both in the new
// parse and in the old one: from there both read the same text in the same state (nothing open). The one block that
// does not start in that state is a table under a paragraph, whose header was read as the paragraph's last line
// (`carved`): the parse neither starts nor stops there.

#include "MarkdownDetail.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace funkgui::text
{
    using namespace md;

    namespace
    {
        using Kind = MarkdownBlock::Kind;
        constexpr size_t npos = std::string_view::npos;
        constexpr int kCodeIndent = 4;

        struct Node
        {
            Kind kind = Kind::paragraph;
            bool open = true;
            bool ordered = false, tight = true, fenced = false, setext = false;
            bool carved = false;                     // table: its first line was read as a line of the paragraph before it
            char marker = 0;                         // list: the bullet or the delimiter; code: the fence character
            int  level = 0;                          // heading level, ordered list's number, fence length
            int  indent = 0;                         // item: where its marker is; fenced code: the fence's indent
            int  padding = 0;                        // item: from the marker to its content
            int  html = 0;                           // the kind of HTML block, 1 to 7
            int  first = 0, last = 0;                // lines
            size_t begin = 0;                        // the offset of its first line
            size_t textAt = npos;                    // paragraph: the offset of its first character
            int  parent = -1;
            int  depth = 0;                          // containers down to it
            std::string text;
            std::string info;
            std::vector<int> children;
            std::vector<std::vector<std::string>> rows;      // table: its cells' text, the header first
            std::vector<std::pair<bool, Align>> columns;     // table
        };

        // A row's cells: split at '|' (not "\|", which becomes a '|'), the outer ones optional, trimmed. At most
        // `most` cells are kept; the count is of all of them up to kMaxMarkdownColumns + 1.
        int splitRow(std::string_view s, size_t most, std::vector<std::string>* out)
        {
            s = trim(s);
            if (!s.empty() && s.front() == '|')
                s.remove_prefix(1);
            int n = 0;
            std::string cell;
            size_t i = 0;
            bool ended = false;
            const auto put = [&]
            {
                ++n;
                if (out != nullptr && out->size() < most)
                    out->emplace_back(trim(cell));
                cell.clear();
            };
            for (; i < s.size() && n <= kMaxMarkdownColumns; ++i)
            {
                ended = false;
                if (s[i] == '\\' && i + 1 < s.size())
                {
                    if (s[i + 1] != '|')
                        cell.push_back('\\');
                    cell.push_back(s[++i]);
                }
                else if (s[i] == '|')
                {
                    put();
                    ended = true;
                }
                else
                    cell.push_back(s[i]);
            }
            if (!ended && !(n == 0 && trim(cell).empty()))
                put();
            return n;
        }

        // `| :-- | --: |`: the columns' alignments; false when the line is not a delimiter row.
        bool delimiterRow(std::string_view s, std::vector<std::pair<bool, Align>>& out)
        {
            out.clear();
            for (char c : s)
                if (c != '|' && c != '-' && c != ':' && !space(c))
                    return false;
            std::vector<std::string> cells;
            const int n = splitRow(s, static_cast<size_t>(kMaxMarkdownColumns), &cells);
            if (n < 1 || n > kMaxMarkdownColumns)
                return false;
            for (const std::string& c : cells)
            {
                std::string_view v = c;
                const bool l = !v.empty() && v.front() == ':';
                if (l)
                    v.remove_prefix(1);
                const bool r = !v.empty() && v.back() == ':';
                if (r)
                    v.remove_suffix(1);
                if (v.empty() || v.find_first_not_of('-') != npos)
                    return false;
                out.emplace_back(l || r, l && r ? Align::centre : (r ? Align::right : Align::left));
            }
            return true;
        }

        constexpr std::string_view kHtmlBlocks[] = {
            "address", "article", "aside", "base", "basefont", "blockquote", "body", "caption", "center", "col",
            "colgroup", "dd", "details", "dialog", "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure",
            "footer", "form", "frame", "frameset", "h1", "h2", "h3", "h4", "h5", "h6", "head", "header", "hr", "html",
            "iframe", "legend", "li", "link", "main", "menu", "menuitem", "nav", "noframes", "ol", "optgroup",
            "option", "p", "param", "search", "section", "summary", "table", "tbody", "td", "tfoot", "th", "thead",
            "title", "tr", "track", "ul"
        };
        constexpr std::string_view kHtmlRaw[] = { "pre", "script", "style", "textarea" };

        // Which kind of HTML block (the specification's 1 to 7) starts at s[0] == '<'; 0: none.
        int htmlStart(std::string_view s, bool inParagraph)
        {
            if (s.size() < 2 || s[0] != '<')
                return 0;
            if (s[1] == '?')
                return 3;
            if (s[1] == '!')
            {
                if (s.substr(0, 4) == "<!--")
                    return 2;
                if (s.substr(0, 9) == "<![CDATA[")
                    return 5;
                return s.size() > 2 && alpha(s[2]) ? 4 : 0;
            }
            const bool closing = s[1] == '/';
            const size_t from = closing ? 2 : 1;
            size_t i = from;
            while (i < s.size() && alnum(s[i]))
                ++i;
            std::string name(s.substr(from, std::min<size_t>(i - from, 16)));
            for (char& c : name)
                c = lower(c);
            const bool ends = i >= s.size() || blank(s[i]) || s[i] == '>';
            if (!closing && ends && std::find(std::begin(kHtmlRaw), std::end(kHtmlRaw), name) != std::end(kHtmlRaw))
                return 1;
            if ((ends || s.substr(i, 2) == "/>")
                && std::binary_search(std::begin(kHtmlBlocks), std::end(kHtmlBlocks), std::string_view(name)))
                return 6;
            if (inParagraph)
                return 0;
            const size_t e = htmlEnd(s, 0, true);
            return e != npos && trim(s.substr(e)).empty() ? 7 : 0;
        }

        bool htmlStops(int kind, std::string_view line)
        {
            switch (kind)
            {
                case 1:
                    for (size_t i = line.find("</"); i != npos; i = line.find("</", i + 1))
                        for (std::string_view t : kHtmlRaw)
                            if (startsWithCi(line, i + 2, t) && i + 2 + t.size() < line.size()
                                && line[i + 2 + t.size()] == '>')
                                return true;
                    return false;
                case 2: return line.find("-->") != npos;
                case 3: return line.find("?>") != npos;
                case 4: return line.find('>') != npos;
                case 5: return line.find("]]>") != npos;
                default: return false;
            }
        }

        bool thematicBreak(std::string_view s) noexcept
        {
            char c = 0;
            int n = 0;
            for (char x : s)
            {
                if (blank(x))
                    continue;
                if ((x != '*' && x != '-' && x != '_') || (c != 0 && x != c))
                    return false;
                c = x;
                ++n;
            }
            return n >= 3;
        }

        // ---- the block parser ------------------------------------------------------------------------------------

        // Parses lines of `src` into nodes under a document node (index 0).
        class Blocks
        {
        public:
            std::vector<Node> nodes;

            explicit Blocks(std::string_view src) : src_(src)
            {
                nodes.emplace_back();
                nodes[0].kind = Kind::quote;         // any container kind: only its children are read
            }

            // Reads from offset `from`. stop(offset) is asked for each line that starts a top-level block: true ends
            // the parse there, that block left out. Returns the offset where the parse ended.
            template <class Stop>
            size_t run(size_t from, Stop&& stop, uint64_t& lines)
            {
                size_t at = from;
                while (at < src_.size())
                {
                    size_t e = at;
                    while (e < src_.size() && src_[e] != '\n' && src_[e] != '\r')
                        ++e;
                    size_t next = e;
                    if (next < src_.size())
                        next += src_[e] == '\r' && e + 1 < src_.size() && src_[e + 1] == '\n' ? 2 : 1;
                    lineAt_ = at;
                    ln_ = src_.substr(at, e - at);
                    const size_t had = nodes[0].children.size();
                    line();
                    ++lines;
                    if (nodes[0].children.size() > had)
                    {
                        const int fresh = nodes[0].children.back();
                        if (nodes[static_cast<size_t>(fresh)].begin == at && stop(at))
                        {
                            tip_ = 0;
                            nodes[0].children.pop_back();
                            return at;
                        }
                    }
                    prevAt_ = at;
                    at = next;
                }
                while (tip_ > 0)
                    finish(tip_, lineNo_);
                return src_.size();
            }

        private:
            std::string_view src_, ln_;
            size_t lineAt_ = 0, prevAt_ = 0;
            int  lineNo_ = 0;
            int  tip_ = 0;
            size_t off_ = 0, next_ = 0;              // in ln_: here, and the next character that is not blank
            int  col_ = 0, nextCol_ = 0, indent_ = 0;
            bool blank_ = false, partTab_ = false;
            bool allClosed_ = true;
            int  matched_ = 0, oldTip_ = 0;

            Node& node(int i) { return nodes[static_cast<size_t>(i)]; }

            void findNext()
            {
                size_t i = off_;
                int c = col_;
                for (; i < ln_.size(); ++i)
                {
                    if (ln_[i] == ' ')
                        ++c;
                    else if (ln_[i] == '\t')
                        c += 4 - c % 4;
                    else
                        break;
                }
                blank_ = i >= ln_.size();
                next_ = i;
                nextCol_ = c;
                indent_ = nextCol_ - col_;
            }

            void advance(size_t count, bool columns)
            {
                while (count > 0 && off_ < ln_.size())
                {
                    if (ln_[off_] == '\t')
                    {
                        const int to = 4 - col_ % 4;
                        if (columns)
                        {
                            partTab_ = static_cast<size_t>(to) > count;
                            const int by = partTab_ ? static_cast<int>(count) : to;
                            col_ += by;
                            off_ += partTab_ ? 0 : 1;
                            count -= static_cast<size_t>(by);
                        }
                        else
                        {
                            partTab_ = false;
                            col_ += to;
                            ++off_;
                            --count;
                        }
                    }
                    else
                    {
                        partTab_ = false;
                        ++off_;
                        ++col_;
                        --count;
                    }
                }
            }

            void advanceToNext()
            {
                off_ = next_;
                col_ = nextCol_;
                partTab_ = false;
            }

            std::string_view rest() const { return ln_.substr(std::min(off_, ln_.size())); }
            bool indented() const noexcept { return indent_ >= kCodeIndent; }

            void addLine()
            {
                Node& t = node(tip_);
                if (partTab_)
                {
                    ++off_;                          // the rest of the tab, as spaces
                    t.text.append(static_cast<size_t>(4 - col_ % 4), ' ');
                }
                const std::string_view r = rest();
                t.text.append(r);
                t.text.push_back('\n');
            }

            static bool takesLines(const Node& n) noexcept
            {
                return n.kind == Kind::paragraph || n.kind == Kind::codeBlock || n.kind == Kind::htmlBlock;
            }

            bool holds(int parent, Kind child)
            {
                switch (node(parent).kind)
                {
                    case Kind::quote:
                    case Kind::listItem: return child != Kind::listItem;
                    case Kind::list: return child == Kind::listItem;
                    default: return false;
                }
            }

            int add(Kind k)
            {
                while (!holds(tip_, k))
                    finish(tip_, lineNo_ - 1);
                Node n;
                n.kind = k;
                n.parent = tip_;
                n.depth = node(tip_).depth + (k == Kind::quote || k == Kind::list || k == Kind::listItem ? 1 : 0);
                n.first = n.last = lineNo_;
                n.begin = lineAt_;
                nodes.push_back(std::move(n));
                const int i = static_cast<int>(nodes.size()) - 1;
                node(tip_).children.push_back(i);
                tip_ = i;
                return i;
            }

            void closeUnmatched()
            {
                if (allClosed_)
                    return;
                while (oldTip_ != matched_)
                {
                    const int p = node(oldTip_).parent;
                    finish(oldTip_, lineNo_ - 1);
                    oldTip_ = p;
                }
                allClosed_ = true;
            }

            // Takes the definitions at the start of a paragraph out of it.
            void takeDefinitions(int i)
            {
                size_t at = 0;
                std::string label;
                for (;;)
                {
                    if (at >= node(i).text.size() || node(i).text[at] != '[')
                        break;
                    MarkdownLink l;
                    const size_t e = parseDefinition(std::string_view(node(i).text).substr(at), label, l);
                    if (e == 0)
                        break;
                    defs.push_back({ topOf(i), std::move(label), std::make_shared<const MarkdownLink>(std::move(l)) });
                    label.clear();
                    at += e;
                }
                if (at == 0)
                    return;
                node(i).text.erase(0, at);
                node(i).textAt = npos;
            }

            int topOf(int i)
            {
                while (node(i).parent > 0)
                    i = node(i).parent;
                return i;
            }

            void finish(int i, int line)
            {
                Node& n = node(i);
                n.open = false;
                n.last = std::max(n.first, line);
                switch (n.kind)
                {
                    case Kind::paragraph:
                        takeDefinitions(i);
                        if (trim(node(i).text).empty())
                            node(i).kind = Kind::definitions;
                        break;
                    case Kind::codeBlock:
                        if (n.fenced)
                        {
                            const size_t nl = n.text.find('\n');
                            n.info = unescape(trim(std::string_view(n.text).substr(0, nl)));
                            n.text.erase(0, nl == npos ? nl : nl + 1);
                        }
                        else
                            trimBlankLines(n);
                        break;
                    case Kind::htmlBlock: trimBlankLines(n); break;
                    case Kind::listItem:
                        if (!n.children.empty())
                            n.last = node(n.children.back()).last;
                        else
                            n.last = n.first;
                        break;
                    case Kind::list:
                        n.last = node(n.children.back()).last;
                        for (size_t k = 0; k < n.children.size() && n.tight; ++k)
                        {
                            const Node& item = node(n.children[k]);
                            if (k + 1 < n.children.size() && item.last + 1 != node(n.children[k + 1]).first)
                                n.tight = false;
                            for (size_t j = 0; j + 1 < item.children.size() && n.tight; ++j)
                                if (node(item.children[j]).last + 1 != node(item.children[j + 1]).first)
                                    n.tight = false;
                        }
                        break;
                    default: break;
                }
                tip_ = node(i).parent;
            }

            // Blank lines at the end of a block's text, taken off (and off its last line).
            static void trimBlankLines(Node& n)
            {
                size_t end = n.text.size();
                while (end > 0)
                {
                    size_t b = end - 1;              // the '\n' of the last line
                    while (b > 0 && n.text[b - 1] != '\n')
                        --b;
                    if (!trim(std::string_view(n.text).substr(b, end - b)).empty())
                        break;
                    end = b;
                }
                n.text.resize(end);
                n.last = std::max(n.first, n.first + static_cast<int>(std::count(n.text.begin(), n.text.end(), '\n')) - 1);
            }

            // Whether an open block goes on in this line: 0 yes, 1 no, 2 the line was its closing fence.
            int goesOn(int i)
            {
                Node& n = node(i);
                switch (n.kind)
                {
                    case Kind::quote:
                        if (indented() || next_ >= ln_.size() || ln_[next_] != '>')
                            return 1;
                        advanceToNext();
                        advance(1, false);
                        if (off_ < ln_.size() && blank(ln_[off_]))
                            advance(1, true);
                        return 0;
                    case Kind::list: return 0;
                    case Kind::listItem:
                        if (blank_)
                        {
                            if (n.children.empty())
                                return 1;            // an item may start with one blank line, not two
                            advanceToNext();
                        }
                        else if (indent_ >= n.indent + n.padding)
                            advance(static_cast<size_t>(n.indent + n.padding), true);
                        else
                            return 1;
                        return 0;
                    case Kind::codeBlock:
                        if (n.fenced)
                        {
                            if (!indented() && next_ < ln_.size() && ln_[next_] == n.marker)
                            {
                                size_t e = next_;
                                while (e < ln_.size() && ln_[e] == n.marker)
                                    ++e;
                                if (e - next_ >= static_cast<size_t>(n.level) && trim(ln_.substr(e)).empty())
                                {
                                    finish(i, lineNo_);
                                    return 2;
                                }
                            }
                            for (int k = n.indent; k > 0 && off_ < ln_.size() && blank(ln_[off_]); --k)
                                advance(1, true);
                            return 0;
                        }
                        if (indented())
                            advance(kCodeIndent, true);
                        else if (blank_)
                            advanceToNext();
                        else
                            return 1;
                        return 0;
                    case Kind::htmlBlock: return blank_ && n.html >= 6 ? 1 : 0;
                    case Kind::paragraph:
                    case Kind::table: return blank_ ? 1 : 0;
                    default: return 1;
                }
            }

            enum class Start { none, container, leaf, done };

            // Tries to start a block in container c at the line's next character.
            Start startBlock(int c)
            {
                const std::string_view s = ln_.substr(next_);
                const char ch = s.empty() ? '\0' : s.front();
                const bool paragraph = node(c).kind == Kind::paragraph;
                if (!indented())
                {
                    if (ch == '>' && deeper(c, 1))
                    {
                        advanceToNext();
                        advance(1, false);
                        if (off_ < ln_.size() && blank(ln_[off_]))
                            advance(1, true);
                        closeUnmatched();
                        add(Kind::quote);
                        return Start::container;
                    }
                    if (ch == '#')
                    {
                        const size_t n = std::min(s.find_first_not_of('#'), s.size());
                        if (n <= 6 && (n == s.size() || blank(s[n])))
                        {
                            closeUnmatched();
                            const int h = add(Kind::heading);
                            node(h).level = static_cast<int>(n);
                            std::string_view t = trim(s.substr(n));
                            const size_t e = t.find_last_not_of('#');   // a closing sequence, after a blank
                            if (e == npos)
                                t = {};
                            else if (e + 1 < t.size() && blank(t[e]))
                                t = trim(t.substr(0, e));
                            node(h).text.assign(t);
                            finish(h, lineNo_);
                            return Start::done;
                        }
                    }
                    if (ch == '`' || ch == '~')
                    {
                        const size_t n = std::min(s.find_first_not_of(ch), s.size());
                        if (n >= 3 && (ch == '~' || s.find('`', n) == npos))
                        {
                            closeUnmatched();
                            const int f = add(Kind::codeBlock);
                            node(f).fenced = true;
                            node(f).marker = ch;
                            node(f).level = static_cast<int>(n);
                            node(f).indent = indent_;
                            advanceToNext();
                            advance(n, false);
                            return Start::leaf;
                        }
                    }
                    if (ch == '<')
                    {
                        const bool lazy = !allClosed_ && !blank_ && node(tip_).kind == Kind::paragraph;
                        const int k = htmlStart(s, paragraph || lazy);
                        if (k != 0)
                        {
                            closeUnmatched();
                            const int h = add(Kind::htmlBlock);
                            node(h).html = k;
                            return Start::leaf;      // its indentation is part of it
                        }
                    }
                    if (paragraph && (ch == '=' || ch == '-'))
                    {
                        const size_t n = std::min(s.find_first_not_of(ch), s.size());
                        if (trim(s.substr(n)).empty())
                        {
                            closeUnmatched();
                            takeDefinitions(c);
                            if (!trim(node(c).text).empty())
                            {
                                node(c).kind = Kind::heading;
                                node(c).level = ch == '=' ? 1 : 2;
                                node(c).setext = true;
                                tip_ = c;
                                finish(c, lineNo_);
                                return Start::done;
                            }
                        }
                    }
                    if ((ch == '*' || ch == '-' || ch == '_') && thematicBreak(s))
                    {
                        closeUnmatched();
                        finish(add(Kind::thematicBreak), lineNo_);
                        return Start::done;
                    }
                }
                if (listItem(c))
                    return Start::container;
                if (indented() && node(tip_).kind != Kind::paragraph && !blank_)
                {
                    advance(kCodeIndent, true);
                    closeUnmatched();
                    add(Kind::codeBlock);
                    return Start::leaf;
                }
                if (paragraph && !indented() && (ch == '|' || ch == '-' || ch == ':') && table(c, s))
                    return Start::done;
                return Start::none;
            }

            // Whether `more` containers may nest in c (a leaf's depth is its parent's).
            bool deeper(int c, int more) { return node(c).depth + more <= kMaxMarkdownDepth; }

            bool listItem(int c)
            {
                if (indented())
                    return false;
                const std::string_view s = ln_.substr(next_);
                if (s.empty())
                    return false;
                const bool paragraph = node(c).kind == Kind::paragraph;
                size_t n = 0;
                bool ordered = false;
                char marker = s[0];
                int number = 0;
                if (marker == '*' || marker == '+' || marker == '-')
                    n = 1;
                else
                {
                    while (n < s.size() && n < 10 && digit(s[n]))
                    {
                        if (n < 9)
                            number = number * 10 + (s[n] - '0');
                        ++n;
                    }
                    if (n == 0 || n > 9 || n >= s.size() || (s[n] != '.' && s[n] != ')') || (paragraph && number != 1))
                        return false;
                    ordered = true;
                    marker = s[n++];
                }
                if (n < s.size() && !blank(s[n]))
                    return false;
                if (paragraph && trim(s.substr(n)).empty())
                    return false;                    // an empty item does not interrupt a paragraph
                if (!deeper(c, node(c).kind == Kind::list ? 1 : 2))
                    return false;
                const int at = indent_;
                advanceToNext();
                advance(n, true);
                const int col = col_;
                const size_t off = off_;
                const bool part = partTab_;
                do
                    advance(1, true);
                while (col_ - col < 5 && off_ < ln_.size() && blank(ln_[off_]));
                const bool empty = off_ >= ln_.size();
                const int gap = col_ - col;
                int padding = static_cast<int>(n) + gap;
                if (gap >= 5 || gap < 1 || empty)
                {
                    padding = static_cast<int>(n) + 1;
                    col_ = col;
                    off_ = off;
                    partTab_ = part;
                    if (off_ < ln_.size() && blank(ln_[off_]))
                        advance(1, true);
                }
                closeUnmatched();
                if (node(tip_).kind != Kind::list || node(c).kind != Kind::list || node(c).ordered != ordered
                    || node(c).marker != marker)
                {
                    const int l = add(Kind::list);
                    node(l).ordered = ordered;
                    node(l).marker = marker;
                    node(l).level = number;
                }
                const int i = add(Kind::listItem);
                node(i).indent = at;
                node(i).padding = padding;
                return true;
            }

            // The line is a delimiter row under paragraph c's last line, which has as many cells: a table.
            bool table(int c, std::string_view s)
            {
                std::vector<std::pair<bool, Align>> columns;
                if (!delimiterRow(s, columns))
                    return false;
                std::string& t = node(c).text;
                if (t.empty())
                    return false;
                const size_t nl = t.rfind('\n', t.size() - 2);
                const size_t from = t.size() < 2 || nl == npos ? 0 : nl + 1;
                const std::string header = t.substr(from);
                std::vector<std::string> cells;
                if (splitRow(header, columns.size(), &cells) != static_cast<int>(columns.size()))
                    return false;
                closeUnmatched();
                int i = c;
                if (from > 0)                        // the lines before it stay a paragraph
                {
                    t.resize(from);
                    finish(c, lineNo_ - 2);
                    i = add(Kind::table);
                    node(i).carved = true;
                    node(i).begin = prevAt_;
                    node(i).first = lineNo_ - 1;
                }
                else
                {
                    node(i).kind = Kind::table;
                    node(i).text.clear();
                    tip_ = i;
                }
                node(i).columns = std::move(columns);
                node(i).rows.push_back(std::move(cells));
                return true;
            }

            void line()
            {
                ++lineNo_;
                off_ = next_ = 0;
                col_ = nextCol_ = 0;
                partTab_ = blank_ = false;
                oldTip_ = tip_;
                int c = 0;
                while (!node(c).children.empty() && node(node(c).children.back()).open)
                {
                    const int child = node(c).children.back();
                    findNext();
                    const int r = goesOn(child);
                    if (r == 2)
                        return;
                    if (r == 1)
                        break;
                    c = child;
                }
                allClosed_ = c == oldTip_;
                matched_ = c;
                bool leaf = node(c).kind != Kind::paragraph && takesLines(node(c));
                while (!leaf)
                {
                    findNext();
                    const Start st = startBlock(c);
                    if (st == Start::done)
                        return;
                    if (st == Start::none)
                    {
                        advanceToNext();
                        break;
                    }
                    c = tip_;
                    leaf = st == Start::leaf;
                }
                if (!allClosed_ && !blank_ && node(tip_).kind == Kind::paragraph)
                {
                    addLine();                       // a lazy continuation line
                    return;
                }
                closeUnmatched();
                if (takesLines(node(c)))
                {
                    if (node(c).kind == Kind::paragraph && blank_)
                        return;
                    addLine();
                    if (node(c).kind == Kind::htmlBlock && node(c).html <= 5 && htmlStops(node(c).html, rest()))
                        finish(c, lineNo_);
                }
                else if (node(c).kind == Kind::table && !blank_)
                {
                    Node& t = node(c);
                    t.rows.emplace_back();
                    splitRow(rest(), t.columns.size(), &t.rows.back());
                }
                else if (off_ < ln_.size() && !blank_)
                {
                    const int p = add(Kind::paragraph);
                    advanceToNext();
                    node(p).textAt = lineAt_ + off_;
                    addLine();
                }
            }

        public:
            struct Def
            {
                int         top = 0;                 // the top-level node it is in
                std::string label;
                LinkPtr     link;
            };
            std::vector<Def> defs;
        };

        // ---- nodes to blocks ----------------------------------------------------------------------------------------

        struct Builder
        {
            std::string_view src;
            Blocks&       b;
            const RefMap& refs;
            size_t        begin = 0;                 // the top-level block's
            bool          usesRefs = false;
            uint64_t      parsed = 0;

            void inlines(std::string_view t, bool tail, MarkdownBlock& out)
            {
                InlineInput in;
                in.text = trim(t);
                in.refs = &refs;
                in.tail = tail;
                parseInlines(in, out.inlines, usesRefs);
            }

            // Recursion: at most kMaxMarkdownDepth containers.
            void build(int i, bool tail, MarkdownBlock& out)
            {
                Node& n = b.nodes[static_cast<size_t>(i)];
                out.kind = n.kind;
                switch (n.kind)
                {
                    case Kind::heading:
                        out.level = n.level;
                        inlines(n.text, tail, out);
                        break;
                    case Kind::paragraph: inlines(n.text, tail, out); break;
                    case Kind::codeBlock:
                    case Kind::htmlBlock:
                        out.text = std::move(n.text);
                        for (size_t z = out.text.find('\0'); z != npos; z = out.text.find('\0', z))
                            out.text.replace(z, 1, "\xEF\xBF\xBD");
                        out.info = std::move(n.info);
                        break;
                    case Kind::table: rows(n, tail, out); break;
                    case Kind::list:
                        out.ordered = n.ordered;
                        out.tight = n.tight;
                        out.level = n.level;
                        children(n, tail, out);
                        break;
                    case Kind::listItem:
                        task(n, out);
                        children(n, tail, out);
                        break;
                    case Kind::quote: children(n, tail, out); break;
                    default: break;
                }
            }

            void children(const Node& n, bool tail, MarkdownBlock& out)
            {
                out.children.reserve(n.children.size());
                for (size_t k = 0; k < n.children.size(); ++k)
                {
                    const int c = n.children[k];
                    if (b.nodes[static_cast<size_t>(c)].kind == Kind::definitions)
                        continue;
                    out.children.emplace_back();
                    build(c, tail && k + 1 == n.children.size(), out.children.back());
                }
            }

            // `[ ] ` or `[x] ` at the start of an item's first paragraph.
            void task(const Node& n, MarkdownBlock& out)
            {
                if (n.children.empty())
                    return;
                Node& p = b.nodes[static_cast<size_t>(n.children.front())];
                const std::string& t = p.text;
                if (p.kind != Kind::paragraph || p.textAt == npos || t.size() < 4 || t[0] != '[' || t[2] != ']'
                    || !(blank(t[3]) || t[3] == '\n') || !(t[1] == ' ' || t[1] == 'x' || t[1] == 'X'))
                    return;
                out.task = t[1] == ' ' ? 0 : 1;
                out.taskAt = p.textAt + 1 - begin;
                p.text.erase(0, 3);
            }

            void rows(const Node& n, bool tail, MarkdownBlock& out)
            {
                out.children.resize(n.rows.size());
                for (size_t r = 0; r < n.rows.size(); ++r)
                {
                    MarkdownBlock& row = out.children[r];
                    row.kind = Kind::tableRow;
                    row.header = r == 0;
                    row.children.resize(n.rows[r].size());
                    for (size_t c = 0; c < n.rows[r].size(); ++c)
                    {
                        MarkdownBlock& cell = row.children[c];
                        cell.kind = Kind::tableCell;
                        cell.header = r == 0;
                        cell.aligned = n.columns[c].first;
                        cell.align = n.columns[c].second;
                        inlines(n.rows[r][c], tail && r + 1 == n.rows.size() && c + 1 == n.rows[r].size(), cell);
                    }
                }
            }
        };

        // Where a streamed source stops for now: before a last line that holds only what a block could start with.
        size_t settled(std::string_view s) noexcept
        {
            size_t at = s.size();
            while (at > 0 && s[at - 1] != '\n' && s[at - 1] != '\r')
                --at;
            std::string_view l = s.substr(at);
            while (!l.empty() && (blank(l.front()) || l.front() == '>'))
                l.remove_prefix(1);
            l = trim(l);
            if (l.empty())
                return s.size();
            size_t i = 0;
            while (i < l.size() && i < 9 && digit(l[i]))
                ++i;
            if (i > 0)
            {
                if (i < l.size() && (l[i] == '.' || l[i] == ')'))
                    ++i;
                return i == l.size() ? at : s.size();
            }
            const bool row = l.front() == '|' || l.front() == ':';
            for (char c : l)
                if (row ? c != '|' && c != ':' && c != '-' && !blank(c) : c != l.front() && !blank(c))
                    return s.size();
            return row || std::string_view("-=*_#`~+").find(l.front()) != npos ? at : s.size();
        }

        struct Definition
        {
            std::string label;
            LinkPtr     link;
        };
    }

    // ---- the document -----------------------------------------------------------------------------------------------

    struct MarkdownDocument::Impl
    {
        // What update() knows of an entry beside it (the same index).
        struct Side
        {
            bool usesRefs = false;
            bool tail = false;                       // parsed as the end of a stream
            bool carved = false;                     // reads as it does only after the entry before it (Node::carved)
            std::vector<Definition> defs;
        };

        std::string source;
        std::vector<Entry> entries;
        std::vector<Side> sides;
        RefMap refs;
        uint64_t nextId = 1;
        bool streaming = false, truncated = false;
        Stats stats;

        std::string_view slice(const Entry& e) const { return std::string_view(source).substr(e.begin, e.end - e.begin); }

        // The first definition of a label wins. True when the map is another one than before.
        bool collectRefs()
        {
            RefMap m;
            for (const Side& s : sides)
                for (const Definition& d : s.defs)
                    m.emplace(d.label, d.link);
            bool same = m.size() == refs.size();
            for (auto it = m.begin(); same && it != m.end(); ++it)
            {
                const auto o = refs.find(it->first);
                same = o != refs.end() && (o->second == it->second
                                           || (o->second->url == it->second->url && o->second->title == it->second->title));
            }
            refs.swap(m);
            return !same;
        }

        void buildFrom(Blocks& b, int node, size_t begin, bool tail, Entry& e, Side& s)
        {
            auto block = std::make_shared<MarkdownBlock>();
            Builder w{ source, b, refs, begin, false, 0 };
            w.build(node, tail, *block);
            e.block = std::move(block);
            s.usesRefs = w.usesRefs;
            s.tail = tail;
            ++stats.blocks;
        }

        // The entry at or before i whose text can be parsed on its own.
        size_t whole(size_t i) const noexcept
        {
            while (i > 0 && sides[i].carved)
                --i;
            return i;
        }

        // An entry parsed again from its own text.
        void rebuild(size_t i, bool tail)
        {
            Entry& e = entries[i];
            Blocks b(std::string_view(source).substr(0, e.end));
            b.run(entries[whole(i)].begin, [](size_t) { return false; }, stats.lines);
            for (int n : b.nodes[0].children)
                if (b.nodes[static_cast<size_t>(n)].begin == e.begin)
                    buildFrom(b, n, e.begin, tail, e, sides[i]);
        }

        bool update(std::string_view s, bool stream);
    };

    bool MarkdownDocument::Impl::update(std::string_view s, bool stream)
    {
        truncated = s.size() > kMaxMarkdownBytes;
        if (truncated)
        {
            s = s.substr(0, kMaxMarkdownBytes);
            const size_t nl = s.rfind('\n');
            if (nl != npos)
                s = s.substr(0, nl + 1);
        }
        if (stream)
            s = s.substr(0, settled(s));

        const size_t was = source.size(), now = s.size(), lim = std::min(was, now);
        const size_t pre = static_cast<size_t>(std::mismatch(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(lim),
                                                             s.begin()).first - source.begin());
        if (pre == was && pre == now && stream == streaming)
            return false;
        size_t suf = 0;
        while (suf < lim - pre && source[was - 1 - suf] == s[now - 1 - suf])
            ++suf;
        const size_t changedWas = was - suf, changedNow = now - suf;

        // From one block before the one the change is in (see the top).
        size_t i0 = static_cast<size_t>(std::upper_bound(entries.begin(), entries.end(), pre,
                                                         [](size_t v, const Entry& e) { return v < e.begin; })
                                        - entries.begin());
        i0 = i0 >= 2 ? whole(i0 - 2) : 0;
        const size_t from = i0 == 0 ? 0 : entries[i0].begin;

        std::string next(s);
        size_t i1 = entries.size();                  // the first old entry kept after the change
        Blocks b(next);
        const size_t end = b.run(from,
            [&](size_t at)
            {
                if (at < changedNow)
                    return false;
                const size_t old = at - changedNow + changedWas;
                const auto it = std::lower_bound(entries.begin() + static_cast<std::ptrdiff_t>(i0), entries.end(), old,
                                                 [](const Entry& e, size_t v) { return e.begin < v; });
                if (it == entries.end() || it->begin != old)
                    return false;
                const size_t k = static_cast<size_t>(it - entries.begin());
                if (sides[k].carved)
                    return false;
                i1 = k;
                return true;
            },
            stats.lines);

        // The entries as they will be: kept, parsed now, kept.
        const std::vector<int>& tops = b.nodes[0].children;
        std::vector<Entry> old(std::make_move_iterator(entries.begin() + static_cast<std::ptrdiff_t>(i0)),
                               std::make_move_iterator(entries.begin() + static_cast<std::ptrdiff_t>(i1)));
        std::vector<Side> oldSides(std::make_move_iterator(sides.begin() + static_cast<std::ptrdiff_t>(i0)),
                                   std::make_move_iterator(sides.begin() + static_cast<std::ptrdiff_t>(i1)));
        std::vector<Entry> fresh(tops.size());
        std::vector<Side> freshSides(tops.size());
        for (size_t k = 0; k < tops.size(); ++k)
        {
            fresh[k].begin = b.nodes[static_cast<size_t>(tops[k])].begin;
            freshSides[k].carved = b.nodes[static_cast<size_t>(tops[k])].carved;
            fresh[k].end = k + 1 < tops.size() ? b.nodes[static_cast<size_t>(tops[k + 1])].begin : end;
        }
        size_t at = 0;
        for (Blocks::Def& d : b.defs)                // in document order, so by top-level node
        {
            while (at < tops.size() && tops[at] < d.top)
                ++at;
            if (at < tops.size() && tops[at] == d.top)
                freshSides[at].defs.push_back({ std::move(d.label), std::move(d.link) });
        }

        // An entry whose text did not change keeps its block and its id, counted from either end; the others take the
        // ids that are left, in order.
        const auto same = [&](size_t fi, size_t oi)
        {
            const Entry& f = fresh[fi];
            const Entry& o = old[oi];
            return f.end - f.begin == o.end - o.begin && freshSides[fi].carved == oldSides[oi].carved
                && std::memcmp(next.data() + f.begin, source.data() + o.begin, f.end - f.begin) == 0;
        };
        size_t head = 0, foot = 0;
        const size_t both = std::min(fresh.size(), old.size());
        while (head < both && same(head, head))
            ++head;
        while (foot < both - head && same(fresh.size() - 1 - foot, old.size() - 1 - foot))
            ++foot;
        const auto take = [&](size_t f, size_t o)
        {
            fresh[f].id = old[o].id;
            if (!oldSides[o].tail)
            {
                fresh[f].block = std::move(old[o].block);
                freshSides[f].usesRefs = oldSides[o].usesRefs;
            }
        };
        for (size_t k = 0; k < head; ++k)
            take(k, k);
        for (size_t k = 0; k < foot; ++k)
            take(fresh.size() - 1 - k, old.size() - 1 - k);
        for (size_t k = head; k < fresh.size() - foot; ++k)
            fresh[k].id = k < old.size() - foot ? old[k].id : nextId++;

        const size_t shiftFrom = i0 + fresh.size();
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i0), entries.begin() + static_cast<std::ptrdiff_t>(i1));
        sides.erase(sides.begin() + static_cast<std::ptrdiff_t>(i0), sides.begin() + static_cast<std::ptrdiff_t>(i1));
        entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(i0), std::make_move_iterator(fresh.begin()),
                       std::make_move_iterator(fresh.end()));
        sides.insert(sides.begin() + static_cast<std::ptrdiff_t>(i0), std::make_move_iterator(freshSides.begin()),
                     std::make_move_iterator(freshSides.end()));
        for (size_t k = shiftFrom; k < entries.size(); ++k)
        {
            entries[k].begin = entries[k].begin - changedWas + changedNow;
            entries[k].end = entries[k].end - changedWas + changedNow;
        }
        if (i0 > 0)
            entries[i0 - 1].end = i0 < entries.size() ? entries[i0].begin : now;
        source.swap(next);                           // `next` keeps the old text alive no longer than this call
        streaming = stream;

        const bool refsChanged = collectRefs();
        // The parser's views point into the text that was `next`: std::string::swap may have moved a short one, so the
        // blocks are built from the nodes (which own their text), never from the views.
        for (size_t k = 0; k < tops.size(); ++k)
        {
            Entry& e = entries[i0 + k];
            Side& sd = sides[i0 + k];
            if (e.block == nullptr || (refsChanged && sd.usesRefs))
                buildFrom(b, tops[k], e.begin, stream && i0 + k + 1 == entries.size(), e, sd);
        }
        for (size_t k = 0; k < entries.size(); ++k)
        {
            const bool tail = stream && k + 1 == entries.size();
            const bool parsed = k >= i0 && k < i0 + tops.size();
            if (sides[k].tail != tail || (!parsed && refsChanged && sides[k].usesRefs))
                rebuild(k, tail);
        }
        return true;
    }

    MarkdownDocument::MarkdownDocument() : impl_(std::make_unique<Impl>()) {}
    MarkdownDocument::~MarkdownDocument() = default;
    MarkdownDocument::MarkdownDocument(MarkdownDocument&& o) noexcept = default;
    MarkdownDocument& MarkdownDocument::operator=(MarkdownDocument&& o) noexcept = default;

    bool MarkdownDocument::update(std::string_view source, bool streaming) { return impl_->update(source, streaming); }
    const std::vector<MarkdownDocument::Entry>& MarkdownDocument::blocks() const noexcept { return impl_->entries; }
    const std::string& MarkdownDocument::source() const noexcept { return impl_->source; }
    bool MarkdownDocument::truncated() const noexcept { return impl_->truncated; }
    const MarkdownDocument::Stats& MarkdownDocument::stats() const noexcept { return impl_->stats; }
}

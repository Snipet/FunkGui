// FUNKGUI_TEST name=fg.text.markdown timeout=300 gpu=0
//
// fg.text.markdown (v0.30.0, text/Markdown.h): the Markdown parser. Plain C++ with no GPU: every configuration. Spec
// rows only. The specifications' own examples are not in the repository (tools/markdown/check_spec.py runs them); the
// ones here are written for this test, a few for each rule.
//
// - block.* / inline.* / gfm.*: a document's HTML (markdown_html.h).
// - model.*: what a renderer reads: kinds, levels, tasks and where their boxes are, columns, links.
// - update.*: a document changed step by step is what a fresh parse of the text gives (a deterministic sweep of random
//   edits, streaming or not), unchanged blocks keep their pointer and id, ids are unique, entries touch, and an edit in
//   a long document parses a few lines, not the document.
// - stream.*: half-written syntax at the end of a stream.
// - limit.*: depth, columns, size; any bytes; the work is linear.

#include "markdown_html.h"

#include <funkgui/test/Harness.h>
#include <funkgui/text/Markdown.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace T = funkgui::test;
using funkgui::text::MarkdownBlock;
using funkgui::text::MarkdownDocument;
using funkgui::text::MarkdownInline;
using Kind = MarkdownBlock::Kind;

namespace
{
    struct Example
    {
        const char* key;
        const char* md;
        const char* html;
    };

    constexpr Example kExamples[] = {
        // ---- blocks
        { "block.paragraph", "one\ntwo\n\nthree\n", "<p>one\ntwo</p>\n<p>three</p>\n" },
        { "block.heading", "# One #\n###### Six\n####### no\n#no\n",
          "<h1>One</h1>\n<h6>Six</h6>\n<p>####### no\n#no</p>\n" },
        { "block.setext", "One\ntwo\n===\nThree\n---\n", "<h1>One\ntwo</h1>\n<h2>Three</h2>\n" },
        { "block.rule", "***\n- - -\n__\n", "<hr />\n<hr />\n<p>__</p>\n" },
        { "block.code_indented", "    a\n\n      b\nc\n", "<pre><code>a\n\n  b\n</code></pre>\n<p>c</p>\n" },
        { "block.code_fenced", "```cpp x\nint a;\n\n~~~\n```\n",
          "<pre><code class=\"language-cpp\">int a;\n\n~~~\n</code></pre>\n" },
        { "block.code_unclosed", "~~~\na\n", "<pre><code>a\n</code></pre>\n" },
        { "block.code_tabs", "\ta\tb\n", "<pre><code>a\tb\n</code></pre>\n" },
        { "block.quote", "> a\nb\n> > c\n\nd\n",
          "<blockquote>\n<p>a\nb</p>\n<blockquote>\n<p>c</p>\n</blockquote>\n</blockquote>\n<p>d</p>\n" },
        { "block.list_tight", "- a\n- b\n  - c\n", "<ul>\n<li>a</li>\n<li>b\n<ul>\n<li>c</li>\n</ul>\n</li>\n</ul>\n" },
        { "block.list_loose", "1. a\n\n2. b\n", "<ol>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n</li>\n</ol>\n" },
        { "block.list_start", "7) a\n8) b\n", "<ol start=\"7\">\n<li>a</li>\n<li>b</li>\n</ol>\n" },
        { "block.list_marker_changes", "- a\n+ b\n", "<ul>\n<li>a</li>\n</ul>\n<ul>\n<li>b</li>\n</ul>\n" },
        { "block.list_number_in_text", "in\n1985. a\n", "<p>in\n1985. a</p>\n" },
        { "block.list_blocks", "- a\n\n      code\n\n  > q\n",
          "<ul>\n<li>\n<p>a</p>\n<pre><code>code\n</code></pre>\n<blockquote>\n<p>q</p>\n</blockquote>\n</li>\n</ul>\n" },
        { "block.html", "<div>\n*a*\n\n*b*\n", "<div>\n*a*\n<p><em>b</em></p>\n" },
        { "block.html_comment", "<!-- a\n\nb -->\nc\n", "<!-- a\n\nb -->\n<p>c</p>\n" },
        { "block.definitions", "[a]: /x \"T\"\n[a]: /y\n\n[A]\n", "<p><a href=\"/x\" title=\"T\">A</a></p>\n" },
        { "block.crlf", "a\r\nb\rc\r\n\r\nd", "<p>a\nb\nc</p>\n<p>d</p>\n" },
        { "block.empty", "", "" },
        { "block.blank", " \n\t\n", "" },
        // ---- inlines
        { "inline.emphasis", "*a* _b_ **c** __d__ ***e***\n",
          "<p><em>a</em> <em>b</em> <strong>c</strong> <strong>d</strong> <em><strong>e</strong></em></p>\n" },
        { "inline.emphasis_nested", "**a *b* c**d\n", "<p><strong>a <em>b</em> c</strong>d</p>\n" },
        { "inline.emphasis_words", "a_b_c 2 * 3 * 4\n", "<p>a_b_c 2 * 3 * 4</p>\n" },
        { "inline.emphasis_three", "*a**b*\n", "<p><em>a**b</em></p>\n" },
        { "inline.code", "`a` `` b`c `` `*d*` `e\n", "<p><code>a</code> <code>b`c</code> <code>*d*</code> `e</p>\n" },
        { "inline.escape", "\\*a\\* \\q \\\\\n", "<p>*a* \\q \\</p>\n" },
        { "inline.entity", "&amp; &copy; &#65; &#x42; &nope; &#0;\n", "<p>&amp; \xC2\xA9 A B &amp;nope; \xEF\xBF\xBD</p>\n" },
        { "inline.link", "[a *b*](/x \"t\") [c](<d e>) [f]( )\n",
          "<p><a href=\"/x\" title=\"t\">a <em>b</em></a> <a href=\"d%20e\">c</a> <a href=\"\">f</a></p>\n" },
        { "inline.link_parens", "[a](b(c)d) [e](f(g\n", "<p><a href=\"b(c)d\">a</a> [e](f(g</p>\n" },
        { "inline.link_in_link", "[a [b](/c) d](/e)\n", "<p>[a <a href=\"/c\">b</a> d](/e)</p>\n" },
        { "inline.reference", "[a][b] [b][] [b] [c]\n\n[b]: /u\n",
          "<p><a href=\"/u\">a</a> <a href=\"/u\">b</a> <a href=\"/u\">b</a> [c]</p>\n" },
        { "inline.image", "![a *b*](/i.png \"t\")\n", "<p><img src=\"/i.png\" alt=\"a b\" title=\"t\" /></p>\n" },
        { "inline.autolink", "<https://a.b/c?d=e> <x@y.z> <no>\n",
          "<p><a href=\"https://a.b/c?d=e\">https://a.b/c?d=e</a> <a href=\"mailto:x@y.z\">x@y.z</a> <no></p>\n" },
        { "inline.html", "a <b c='d'>e</b> < f\n", "<p>a <b c='d'>e</b> &lt; f</p>\n" },
        { "inline.breaks", "a  \nb\\\nc \nd\n", "<p>a<br />\nb<br />\nc\nd</p>\n" },
        // ---- GitHub's
        { "gfm.table", "| a | b |\n|:--|--:|\n| *c* | d\\|e |\nf\n",
          "<table>\n<thead>\n<tr>\n<th align=\"left\">a</th>\n<th align=\"right\">b</th>\n</tr>\n</thead>\n<tbody>\n<tr>\n"
          "<td align=\"left\"><em>c</em></td>\n<td align=\"right\">d|e</td>\n</tr>\n<tr>\n<td align=\"left\">f</td>\n"
          "<td align=\"right\"></td>\n</tr>\n</tbody>\n</table>\n" },
        { "gfm.table_after_text", "x\na|b\n-|-\n\ny\n",
          "<p>x</p>\n<table>\n<thead>\n<tr>\n<th>a</th>\n<th>b</th>\n</tr>\n</thead>\n</table>\n<p>y</p>\n" },
        { "gfm.table_not", "a|b\n-|-|-\n", "<p>a|b\n-|-|-</p>\n" },
        { "gfm.strike", "~~a~~ ~b~ ~~~c~~~\n", "<p><del>a</del> <del>b</del> ~~~c~~~</p>\n" },
        { "gfm.url", "www.a.com/b, (https://c.d/e) x@y.z.\n",
          "<p><a href=\"http://www.a.com/b\">www.a.com/b</a>, (<a href=\"https://c.d/e\">https://c.d/e</a>) "
          "<a href=\"mailto:x@y.z\">x@y.z</a>.</p>\n" },
        { "gfm.url_not", "awww.a.com https:// www.a_b.c\n", "<p>awww.a.com https:// www.a_b.c</p>\n" },
    };

    std::string escaped(std::string_view s)
    {
        std::string o;
        for (char c : s)
            o += c == '\n' ? std::string("\\n") : c == '\r' ? std::string("\\r") : std::string(1, c);
        return o;
    }

    bool same(T::Probe& P, std::string_view key, const std::string& got, const std::string& want)
    {
        if (got != want)
            std::printf("INFO     %.*s\n  got  %s\n  want %s\n", static_cast<int>(key.size()), key.data(),
                        escaped(got).c_str(), escaped(want).c_str());
        return P.eq(key, got == want, 1);
    }

    uint32_t rng = 0x2545F491u;
    uint32_t next(uint32_t n)
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng % n;
    }

    std::string repeated(std::string_view s, size_t bytes)
    {
        std::string o;
        o.reserve(bytes + s.size());
        while (o.size() < bytes)
            o += s;
        return o;
    }

    // Entries touch, start where the text starts and end where it ends, and have ids of their own.
    bool sound(const MarkdownDocument& d)
    {
        std::set<uint64_t> ids;
        size_t at = d.blocks().empty() ? 0 : d.blocks().front().begin;
        for (const auto& e : d.blocks())
        {
            if (e.block == nullptr || e.id == 0 || !ids.insert(e.id).second || e.begin != at || e.end <= e.begin)
                return false;
            at = e.end;
        }
        return d.blocks().empty() || at == d.source().size();
    }

    int depthOf(const MarkdownBlock& top)
    {
        std::vector<std::pair<const MarkdownBlock*, int>> todo{ { &top, 1 } };
        int most = 0;
        while (!todo.empty())
        {
            const auto [b, n] = todo.back();
            todo.pop_back();
            most = std::max(most, n);
            for (const MarkdownBlock& c : b->children)
                todo.emplace_back(&c, n + 1);
        }
        return most;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.text.markdown", "", argc, argv);

    for (const Example& e : kExamples)
        same(P, e.key, mdhtml::html(e.md), e.html);

    // ---- model ------------------------------------------------------------------------------------------------------
    {
        MarkdownDocument d;
        const std::string src = "## H\n\n- [x] done\n- [ ] not\n- plain\n\n|a|b|\n|:-:|---|\n|1|2|\n\n[t](u:v \"w\")\n";
        P.eq("model.update_changed", d.update(src), 1);
        P.eq("model.update_unchanged", d.update(src), 0);
        const auto& b = d.blocks();
        P.eq("model.blocks", b.size() == 4 && b[0].block->kind == Kind::heading && b[0].block->level == 2
                                 && b[1].block->kind == Kind::list && b[2].block->kind == Kind::table
                                 && b[3].block->kind == Kind::paragraph, 1);
        if (b.size() == 4)
        {
            const MarkdownBlock& l = *b[1].block;
            P.eq("model.list", !l.ordered && l.tight && l.children.size() == 3 && l.children[0].kind == Kind::listItem, 1);
            if (l.children.size() == 3)
            {
                P.eq("model.tasks", l.children[0].task == 1 && l.children[1].task == 0 && l.children[2].task == -1, 1);
                P.eq("model.task_at", src[b[1].begin + l.children[0].taskAt] == 'x'
                                          && src.compare(b[1].begin + l.children[1].taskAt - 1, 3, "[ ]") == 0, 1);
            }
            const MarkdownBlock& t = *b[2].block;
            P.eq("model.table", t.children.size() == 2 && t.children[0].header && !t.children[1].header
                                    && t.children[1].children.size() == 2, 1);
            if (t.children.size() == 2 && t.children[1].children.size() == 2)
                P.eq("model.columns", t.children[1].children[0].aligned
                                          && t.children[1].children[0].align == funkgui::Align::centre
                                          && !t.children[1].children[1].aligned, 1);
            const auto& in = b[3].block->inlines;
            P.eq("model.link", in.size() == 3 && in[0].kind == MarkdownInline::Kind::link
                                   && in[0].nest == MarkdownInline::Nest::enter && in[0].link != nullptr
                                   && in[0].link->url == "u:v" && in[0].link->title == "w" && in[1].text == "t"
                                   && in[2].nest == MarkdownInline::Nest::leave, 1);
        }
        P.eq("model.entries_touch", sound(d), 1);
    }

    // ---- update -----------------------------------------------------------------------------------------------------
    {
        std::string s;
        for (int i = 0; i < 2000; ++i)
            s += "Paragraph " + std::to_string(i) + " of *many*.\n\n";
        MarkdownDocument d;
        d.update(s);
        const auto was = d.blocks();
        const uint64_t lines = d.stats().lines;
        s.insert(s.find("Paragraph 1000 ") + 10, "x");
        d.update(s);
        const auto& now = d.blocks();
        size_t kept = 0;
        for (size_t i = 0; i < std::min(was.size(), now.size()); ++i)
            kept += was[i].block == now[i].block && was[i].id == now[i].id ? 1 : 0;
        P.eq("update.edit_keeps_blocks", now.size() == 2000 && kept == 1999, 1);
        P.eq("update.edited_block_keeps_id", now[1000].id == was[1000].id && now[1000].block != was[1000].block, 1);
        P.le("update.edit_reads_few_lines", static_cast<double>(d.stats().lines - lines), 12);
        const uint64_t before = d.stats().lines;
        for (int i = 0; i < 100; ++i)
            d.update(s += "word ", true);
        P.le("update.append_reads_few_lines", static_cast<double>(d.stats().lines - before), 600);

        // A definition that changes reaches the blocks that name it, and only those.
        MarkdownDocument r;
        r.update("[a]\n\nplain\n\n[a]: /x\n");
        const auto r0 = r.blocks();
        r.update("[a]\n\nplain\n\n[a]: /y\n");
        same(P, "update.reference", mdhtml::html(r), "<p><a href=\"/y\">a</a></p>\n<p>plain</p>\n");
        P.eq("update.reference_only", r.blocks()[0].block != r0[0].block && r.blocks()[0].id == r0[0].id
                                          && r.blocks()[1].block == r0[1].block, 1);
    }
    {
        static constexpr std::string_view kParts[] = {
            "*", "**", "_", "`", "``", "[", "]", "(", ")", "![", "](/u)", "[a]", "[b]", "[a]: /url\n", "\n[a]: /u2 't'\n\n",
            "\n", "\n", "\n\n", "\n\n", "\n\n", "> ", "- ", "  - ", "1. ", "2) ", "    ", "  ", " ", "\t", "# ", "a", "foo",
            "bar baz\n", "\\", "&amp;", "<b>", "<div>\n", "<!-- ", "-->", "---\n", "===\n", "***\n", "```\n", "```cpp\n",
            "~~~\n", "\r", "\r\n", "\r\n\r\n", "| a | b |\n|---|:-:|\n", "|", "~~", "- [ ] ", "- [x] x\n", "www.a.com",
            "x@y.z", "<pre>", "</pre>", "\xC3\xA9", "\xFF", "\xC3"
        };
        const auto part = [&] { return kParts[next(static_cast<uint32_t>(std::size(kParts)))]; };
        int edits = 0, right = 0, soundOnes = 0;
        for (int doc = 0; doc < 1500; ++doc)
        {
            std::string s;
            for (uint32_t i = next(40); i > 0; --i)
                s += part();
            bool streaming = next(2) != 0;
            MarkdownDocument d;
            d.update(s, streaming);
            for (int e = 0; e < 8; ++e)
            {
                const std::string was = s;
                const size_t at = next(static_cast<uint32_t>(s.size()) + 1);
                switch (next(4))
                {
                    case 0: s += part(); break;
                    case 1: s.erase(at, next(8)); break;
                    case 2: s.insert(at, part()); break;
                    default: s = s.substr(0, at) + std::string(part()) + s.substr(std::min<size_t>(s.size(), at + next(12)));
                }
                streaming = next(8) == 0 ? !streaming : streaming;
                d.update(s, streaming);
                ++edits;
                soundOnes += sound(d) ? 1 : 0;
                if (mdhtml::html(d) == mdhtml::html(s, streaming))
                    ++right;
                else if (edits - right < 4)
                    std::printf("INFO     an edit gives another document: %s -> %s\n", escaped(was).c_str(),
                                escaped(s).c_str());
            }
        }
        P.eq("update.sweep", right, edits);
        P.eq("update.sweep_sound", soundOnes, edits);
    }

    // ---- stream -----------------------------------------------------------------------------------------------------
    {
        constexpr Example kHalf[] = {
            { "stream.strong", "a **bo", "<p>a <strong>bo</strong></p>\n" },
            { "stream.strong_opening", "a **", "<p>a </p>\n" },
            { "stream.nested", "**a *b", "<p><strong>a <em>b</em></strong></p>\n" },
            { "stream.code", "a `b *c", "<p>a <code>b *c</code></p>\n" },
            { "stream.strike", "~~a", "<p><del>a</del></p>\n" },
            { "stream.link", "a [b](https://c", "<p>a <a href=\"\">b</a></p>\n" },
            { "stream.fence", "```", "" },
            { "stream.fence_closing", "```\na\n``", "<pre><code>a\n</code></pre>\n" },
            { "stream.heading", "a\n\n##", "<p>a</p>\n" },
            { "stream.setext", "a\n-", "<p>a</p>\n" },
            { "stream.item", "- a\n-", "<ul>\n<li>a</li>\n</ul>\n" },
            { "stream.table", "|a|\n|-", "<p>|a|</p>\n" },
            { "stream.lone_star", "2 * 3", "<p>2 * 3</p>\n" },
        };
        for (const Example& e : kHalf)
            same(P, e.key, mdhtml::html(e.md, true), e.html);
        MarkdownDocument d;
        d.update("a **bo", true);
        P.eq("stream.ends", d.update("a **bo", false), 1);
        same(P, "stream.ended", mdhtml::html(d), "<p>a **bo</p>\n");
    }

    // ---- limit ------------------------------------------------------------------------------------------------------
    {
        MarkdownDocument d;
        d.update(repeated("> ", 4000) + "a\n");
        P.eq("limit.depth", d.blocks().size() == 1 && depthOf(*d.blocks()[0].block) <= funkgui::text::kMaxMarkdownDepth + 1,
             1);
        d.update(repeated("|a", 2 * 128) + "|\n" + repeated("|-", 2 * 128) + "|\n");
        P.eq("limit.columns", d.blocks()[0].block->kind == Kind::table, 1);
        d.update(repeated("|a", 2 * 129) + "|\n" + repeated("|-", 2 * 129) + "|\n");
        P.eq("limit.columns_over", d.blocks()[0].block->kind == Kind::paragraph, 1);

        std::string bytes;
        for (int i = 0; i < 20000; ++i)
            bytes += static_cast<char>(next(256));
        d.update(bytes);
        P.eq("limit.any_bytes", sound(d), 1);

        // Text that makes a careless parser quadratic. The bound is loose: half a megabyte at a thousandth of the speed
        // of a linear parser would take minutes.
        constexpr std::string_view kHard[] = { "[", "![[", "[a](", "*a ", "a**b", "*a_ ", "`", "`a``b```c", "<", "<!--",
                                               "<? ", "<a ", "> ", "- ", "* a\n", "&", "~~a ", "www.a_", "(http://a.b",
                                               "a@", "|", "a|b\n-|-\n", "[a]: b\n", "[a]: <", "\n", "    a\n\n", ">\n" };
        double worst = 0.0;
        for (const std::string_view h : kHard)
        {
            const std::string s = repeated(h, size_t{ 1 } << 19);
            const auto t0 = std::chrono::steady_clock::now();
            MarkdownDocument m;
            m.update(s, true);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > worst)
                std::printf("INFO     %s repeated to 512 KiB: %.0f ms\n", escaped(h).c_str(), ms);
            worst = std::max(worst, ms);
        }
        P.le("limit.linear", worst, 20000.0);

        d.update(repeated("line of text\n", funkgui::text::kMaxMarkdownBytes + 100));
        P.eq("limit.bytes", d.truncated() && d.source().size() <= funkgui::text::kMaxMarkdownBytes
                                && d.source().back() == '\n' && d.blocks().size() == 1, 1);
    }
    return P.finish();
}

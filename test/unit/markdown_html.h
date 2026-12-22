#pragma once

// A parsed Markdown document as the HTML the CommonMark and GFM specifications' examples are written in (not a test: no
// FUNKGUI_TEST line). For fg.text.markdown and tools/MarkdownHtml.cpp (tools/markdown/check_spec.py) only: it writes
// raw HTML as it stands, so it is no way to make a web page of untrusted text.

#include <funkgui/text/Markdown.h>

#include <cstdio>
#include <string>
#include <string_view>

namespace mdhtml
{
    using funkgui::text::MarkdownBlock;
    using funkgui::text::MarkdownDocument;
    using funkgui::text::MarkdownInline;

    inline std::string escape(std::string_view s)
    {
        std::string o;
        for (char c : s)
            switch (c)
            {
                case '&': o += "&amp;"; break;
                case '<': o += "&lt;"; break;
                case '>': o += "&gt;"; break;
                case '"': o += "&quot;"; break;
                default: o += c;
            }
        return o;
    }

    // A URL percent-encoded as the specification's examples do it: what is encoded already stays.
    inline std::string url(std::string_view s)
    {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            const auto hex = [&](size_t k)
            { return k < s.size() && std::string_view("0123456789abcdefABCDEF").find(s[k]) != std::string_view::npos; };
            const bool ok = c < 0x80 && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                                         || std::string_view(";/?:@&=+$,-_.!~*'()#").find(s[i]) != std::string_view::npos
                                         || (c == '%' && hex(i + 1) && hex(i + 2)));
            if (ok)
                o += s[i];
            else
            {
                char b[4];
                std::snprintf(b, sizeof b, "%%%02X", static_cast<unsigned>(c));
                o += b;
            }
        }
        return escape(o);
    }

    inline std::string inlines(const std::vector<MarkdownInline>& v)
    {
        using K = MarkdownInline::Kind;
        std::string o;
        int image = 0;
        std::vector<const MarkdownInline*> images;
        for (const MarkdownInline& m : v)
        {
            const bool enter = m.nest == MarkdownInline::Nest::enter;
            if (m.kind == K::image)
            {
                if (enter)
                {
                    if (image++ == 0)
                        o += "<img src=\"" + url(m.link->url) + "\" alt=\"";
                    images.push_back(&m);
                }
                else
                {
                    if (--image == 0)
                    {
                        o += "\"";
                        if (!images.back()->link->title.empty())
                            o += " title=\"" + escape(images.back()->link->title) + "\"";
                        o += " />";
                    }
                    images.pop_back();
                }
                continue;
            }
            if (image > 0)
            {
                if (m.nest == MarkdownInline::Nest::leaf)
                    o += m.kind == K::softBreak || m.kind == K::hardBreak ? "\n" : (m.kind == K::html ? m.text : escape(m.text));
                continue;
            }
            switch (m.kind)
            {
                case K::text: o += escape(m.text); break;
                case K::softBreak: o += "\n"; break;
                case K::hardBreak: o += "<br />\n"; break;
                case K::code: o += "<code>" + escape(m.text) + "</code>"; break;
                case K::html: o += m.text; break;
                case K::emphasis: o += enter ? "<em>" : "</em>"; break;
                case K::strong: o += enter ? "<strong>" : "</strong>"; break;
                case K::strike: o += enter ? "<del>" : "</del>"; break;
                case K::link:
                    if (enter)
                    {
                        o += "<a href=\"" + url(m.link->url) + "\"";
                        if (!m.link->title.empty())
                            o += " title=\"" + escape(m.link->title) + "\"";
                        o += ">";
                    }
                    else
                        o += "</a>";
                    break;
                default: break;
            }
        }
        return o;
    }

    inline void line(std::string& o)
    {
        if (!o.empty() && o.back() != '\n')
            o += '\n';
    }

    inline void block(std::string& o, const MarkdownBlock& b, bool tight)
    {
        using K = MarkdownBlock::Kind;
        switch (b.kind)
        {
            case K::paragraph:
                if (tight)
                {
                    o += inlines(b.inlines);
                    break;
                }
                line(o);
                o += "<p>" + inlines(b.inlines) + "</p>\n";
                break;
            case K::heading:
            {
                const std::string h = "h" + std::to_string(b.level);
                line(o);
                o += "<" + h + ">" + inlines(b.inlines) + "</" + h + ">\n";
                break;
            }
            case K::codeBlock:
                line(o);
                o += "<pre><code";
                if (!b.info.empty())
                    o += " class=\"language-" + escape(b.info.substr(0, b.info.find_first_of(" \t"))) + "\"";
                o += ">" + escape(b.text) + "</code></pre>\n";
                break;
            case K::htmlBlock:
                line(o);
                o += b.text;
                line(o);
                break;
            case K::thematicBreak:
                line(o);
                o += "<hr />\n";
                break;
            case K::quote:
                line(o);
                o += "<blockquote>\n";
                for (const MarkdownBlock& c : b.children)
                    block(o, c, false);
                line(o);
                o += "</blockquote>\n";
                break;
            case K::list:
                line(o);
                o += b.ordered ? (b.level == 1 ? "<ol>\n" : "<ol start=\"" + std::to_string(b.level) + "\">\n") : "<ul>\n";
                for (const MarkdownBlock& c : b.children)
                {
                    line(o);
                    o += "<li>";
                    if (c.task >= 0)
                        o += c.task == 1 ? "<input checked=\"\" disabled=\"\" type=\"checkbox\"> "
                                         : "<input disabled=\"\" type=\"checkbox\"> ";
                    for (const MarkdownBlock& g : c.children)
                        block(o, g, b.tight);
                    o += "</li>\n";
                }
                o += b.ordered ? "</ol>\n" : "</ul>\n";
                break;
            case K::table:
                line(o);
                o += "<table>\n<thead>\n";
                for (size_t r = 0; r < b.children.size(); ++r)
                {
                    const MarkdownBlock& row = b.children[r];
                    if (r == 1)
                        o += "<tbody>\n";
                    o += "<tr>\n";
                    const char* t = r == 0 ? "th" : "td";
                    for (size_t c = 0; c < b.children[0].children.size(); ++c)   // the missing cells as GFM's empty ones
                    {
                        const MarkdownBlock& head = b.children[0].children[c];
                        o += std::string("<") + t;
                        if (head.aligned)
                            o += head.align == funkgui::Align::left ? " align=\"left\""
                                : (head.align == funkgui::Align::right ? " align=\"right\"" : " align=\"center\"");
                        o += ">";
                        if (c < row.children.size())
                            o += inlines(row.children[c].inlines);
                        o += std::string("</") + t + ">\n";
                    }
                    o += "</tr>\n";
                    if (r == 0)
                        o += "</thead>\n";
                }
                if (b.children.size() > 1)
                    o += "</tbody>\n";
                o += "</table>\n";
                break;
            default: break;
        }
    }

    inline std::string html(const MarkdownDocument& d)
    {
        std::string o;
        for (const MarkdownDocument::Entry& e : d.blocks())
            block(o, *e.block, false);
        return o;
    }

    inline std::string html(std::string_view source, bool streaming = false)
    {
        MarkdownDocument d;
        d.update(source, streaming);
        return html(d);
    }
}

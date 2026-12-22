// FUNKGUI_TEST name=fg.ui.markdown timeout=300 gpu=0
//
// fg.ui.markdown (v0.30.0): ui::markdown (ui/Markdown.h) through HeadlessHost, in the bundled monospaced face and the
// embedded Inter subset (text_fixtures.h). The parser has its own test (fg.text.markdown).
//
// - show.*: each kind of block and inline as text in document order, headings' sizes, list markers' alignment, a short
//   row's columns, nothing for a link definition, the empty document.
// - wrap.*: lines at every width against text::width, long words, East Asian text, hard breaks, code that does not
//   wrap.
// - link.* / task.* / image.* / code.*: the callbacks, where the elements lie (also after a resize), the resolver, the
//   highlighter, the copy button.
// - select.*: presses, drags across blocks both ways, words and blocks, Shift, keys, copying lists, tables and code,
//   the colours with and without the focus, auto-scroll, a selection while the text grows and when its block goes.
// - keep.*: an edit lays out only what it touched; a code block keeps its scroll offset.
// - robust.*: any bytes, deep nesting, a table of short rows, options that change from build to build.
// Writes PNGs of a document in both themes. Spec rows only.

#include "text_fixtures.h"
#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace T = funkgui::test;
namespace ui = funkgui::ui;
namespace fonts = funkgui::fonts;
using funkgui::Col;
using funkgui::HeadlessHost;
using funkgui::Rect;

namespace
{
    // A document in a scroll container, at (20, 20) in the View.
    struct Page
    {
        std::string source;
        ui::MarkdownOptions opt{};
        uint16_t font = 0;
        float size = 13.0f;
        Col surface{};
        std::vector<std::string> opened;
        std::vector<std::pair<size_t, bool>> ticked;
        uitest::FnView view;
        HeadlessHost host;

        explicit Page(std::string text, int w = 480, int h = 640, int theme = 0, ui::MarkdownOptions o = {})
            : source(std::move(text)), opt(std::move(o)),
              view([this](ui::BuildContext& cx)
                   {
                       surface = cx.tokens().color("surface");
                       return ui::div().id("page").sizeFull().p(20).overflowYScroll().font(font).textSize(size)
                           .bg(cx.tokens().color("ground")).child(ui::markdown(cx, "md", source, opt));
                   },
                   ui::ViewOptions{ .width = w, .height = h, .minWidth = 60, .minHeight = 60 }),
              host(view, theme)
        {
            host.tick(3);
            host.draw();
        }
        Page(const Page&) = delete;
        Page& operator=(const Page&) = delete;

        void links() { opt.onLink = [this](const std::string& u) { opened.push_back(u); }; refresh(); }
        void tasks() { opt.onTask = [this](size_t at, bool on) { ticked.emplace_back(at, on); }; refresh(); }
        void refresh()
        {
            view.invalidate();
            host.tick(3);
            host.draw();
        }
        void show(std::string text)
        {
            source = std::move(text);
            refresh();
        }
        std::vector<ui::MarkdownTextInfo> text() { return ui::markdownText(view, "md"); }
        std::string selection() { return ui::markdownSelection(view, "md"); }
        // The box of the first leaf that starts with `s`.
        Rect box(std::string_view s)
        {
            for (const auto& i : text())
                if (i.text.compare(0, s.size(), s) == 0)
                    return i.bounds;
            return {};
        }
        std::string joined(const char* between = "|")
        {
            std::string out;
            for (const auto& i : text())
                out += (out.empty() ? "" : between) + i.text;
            return out;
        }
    };

    float advance() { return funkgui::text::width(funkgui::FontService::get().atlas(), "0", ui::Style{}.textStyle()); }

    int count(const std::vector<funkgui::A11yItem>& v, funkgui::A11yRole r)
    {
        return static_cast<int>(std::count_if(v.begin(), v.end(), [r](const funkgui::A11yItem& i) { return i.role == r; }));
    }

    std::string repeated(std::string_view s, int n)
    {
        std::string out;
        for (int i = 0; i < n; ++i)
            out += s;
        return out;
    }

    constexpr const char* kDocument =
        "# A document\n\nWith **bold**, *italic*, ***both***, `code`, ~~struck~~ and [a link](https://example.com \"Title\").\n\n"
        "- One, long enough that it wraps at the width of this window\n- Two\n  - Nested\n- [x] Done\n- [ ] To do\n\n"
        "1. First\n2. Second\n\n> A quotation\n\n```cpp\nint main()\n{\n\treturn 0; // done\n}\n```\n\n"
        "| Name | Value |\n|:--|--:|\n| a | 1.5 |\n| b | 22 |\n\n---\n\n<b>raw</b>\n";
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.markdown", "", argc, argv);
    const float adv = advance();

    // ---- show -------------------------------------------------------------------------------------------------------
    {
        Page p(kDocument);
        P.eq("show.text", p.joined() == "A document|With bold, italic, both, code, struck and a link.|"
                                        "One, long enough that it wraps at the width of this window|Two|Nested|Done|To do|"
                                        "First|Second|A quotation|int main()\n{\n\treturn 0; // done\n}|Name|Value|a|1.5|b|22|"
                                        "<b>raw</b>", 1);
        P.eq("show.png_dark", p.host.writePng("ui-markdown-dark.png"), 1);
        const Rect h = p.box("A document"), one = p.box("One"), two = p.box("Two"), nested = p.box("Nested");
        P.eq("show.heading_larger", h.h > p.box("Two").h * 1.4f, 1);
        P.eq("show.list_indent", one.x > h.x && one.x == two.x && nested.x > two.x && p.box("Done").x == two.x, 1);
        P.eq("show.order", h.y < one.y && one.bottom() <= two.y && two.bottom() <= nested.y, 1);
        P.eq("show.table_right", p.box("1.5").right(), p.box("Value").right());
        P.eq("show.table_rows", p.box("1.5").y == p.box("a").y && p.box("1.5").x == p.box("22").x, 1);
        P.eq("show.spans_width", h.w, 440.0);

        // The bundled face has every glyph used here.
        P.eq("show.no_missing_glyph", p.host.draw().missingGlyphs, 0);

        Page light(kDocument, 480, 640, 1);
        P.eq("show.png_light", light.host.writePng("ui-markdown-light.png"), 1);

        p.show("");
        P.eq("show.empty", p.text().size(), 0);
        p.host.click(100, 100);
        p.host.drag(100, 100, 300, 300);
        P.eq("show.empty_selection", p.selection().size(), 0);
        p.show("[a]: https://example.com\n\nText with [a].\n");
        P.eq("show.definition_hidden", p.joined() == "Text with a.", 1);
        P.eq("show.definition_no_gap", p.box("Text").y, 20.0);
        p.show("a  \nb\\\nc\nd   e\n");
        P.eq("show.breaks", p.joined() == "a\nb\nc d e", 1);
        p.show("b &lt;x&gt; &copy;\n");
        P.eq("show.entities", p.joined() == "b <x> \xC2\xA9", 1);

        // The scale, and a rule that wins over it.
        p.show("# H\n\ntext\n");
        const float before = p.box("H").h;
        P.near("show.h1_scale", before / p.box("text").h, 1.85 * 1.25 / 1.5, 0.08);
        p.view.styleSheet().rule("mdheading.h1").textSize(13).lineHeight(1.5f);
        p.refresh();
        P.near("show.rule_sets_size", p.box("H").h, p.box("text").h, 1.0);   // boxes are snapped to px

        // Numbers are as wide as the list's last one: every item starts at the same x.
        p.show("8. a\n9. b\n10. c\n");
        P.eq("show.numbers_align", p.box("a").x == p.box("c").x, 1);
        // An item after a longer number starts further right.
        const float narrow = p.box("a").x;
        p.show("99999998. a\n99999999. b\n");
        P.eq("show.numbers_wide", p.box("a").x > narrow + 4.0f * adv, 1);
        P.eq("show.marker_first_build", Page("99999998. a\n99999999. b\n", 480, 640, 0).box("a").x, p.box("a").x);

        // A row with fewer cells than the header keeps its columns under the others', whatever is squeezed.
        p.host.resize(260, 640);
        p.show("| one two three | four five six | seven eight |\n|--|--|--|\n| a |\n| b b b b b | c | d |\n");
        P.eq("show.short_row", p.box("a").x == p.box("b b").x && p.box("a").w == p.box("b b").w, 1);
        P.eq("show.short_row_padded", p.text().size(), 9);
    }

    // ---- wrap -------------------------------------------------------------------------------------------------------
    {
        const std::string words = "alpha beta gamma, delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi";
        std::string why;
        const uint16_t inter = fonts::load({ text_fixtures::latinTtf, sizeof text_fixtures::latinTtf }, "md-latin", &why);
        P.eq("wrap.font", inter != 0, 1);
        Page p(words);
        int wrong = 0, lines = 0;
        for (const uint16_t font : { uint16_t{ 0 }, inter })
        {
            p.font = font;
            for (int w = 100; w <= 500; w += 13)
            {
                p.host.resize(w, 640);
                p.refresh();
                const auto t = p.text();
                ui::Style s;
                s.text.fontId = font;
                std::string all;
                const float room = static_cast<float>(w) - 40.0f;
                for (size_t i = 0; i < t[0].lines.size(); ++i)
                {
                    const std::string& l = t[0].lines[i];
                    const auto width = [&](const std::string& x)
                    { return funkgui::text::width(funkgui::FontService::get().atlas(), x.c_str(), s.textStyle()); };
                    wrong += width(l) > room + 1.01f ? 1 : 0;
                    // The next word would not have fitted.
                    if (i + 1 < t[0].lines.size())
                        wrong += width(l + " " + t[0].lines[i + 1].substr(0, t[0].lines[i + 1].find(' '))) <= room ? 1 : 0;
                    all += (i > 0 ? " " : "") + l;
                    ++lines;
                }
                wrong += all != words ? 1 : 0;
                wrong += std::fabs(t[0].bounds.h - static_cast<float>(t[0].lines.size()) * t[0].bounds.h
                                                       / static_cast<float>(std::max<size_t>(1, t[0].lines.size()))) > 0.01f;
            }
        }
        P.eq("wrap.lines_wrong", wrong, 0);
        std::printf("INFO     %d lines\n", lines);
        P.eq("wrap.lines_seen", lines > 200, 1);

        // Bold text is measured in its own face: with a real one the weight is not added again.
        p.font = inter;
        p.opt.fonts.bold = inter;
        p.show("**" + words + "**");
        P.eq("wrap.real_bold", p.text()[0].lines.empty(), 0);
        fonts::unload(inter);
        p.refresh();
        P.eq("wrap.unloaded_font", p.text().size(), 1);

        p.font = 0;
        p.opt.fonts = {};
        p.host.resize(140, 640);
        const int fit = static_cast<int>(std::floor(101.0f / adv));
        p.show(repeated("x", 40) + " y");
        P.eq("wrap.long_word", static_cast<int>(p.text()[0].lines[0].size()), fit);
        p.show("a " + repeated("x", 40));
        P.eq("wrap.long_word_after", p.text()[0].lines[0] == "a", 1);
        // Chinese, with a full stop that may not start a line. No bundled face draws it, so it is as wide as nothing here:
        // full-width words between Latin ones show where a line may break.
        p.show(repeated("abc\xE6\xBC\xA2", 12) + "\xE3\x80\x82");
        {
            const auto t = p.text();
            int starts = 0, inside = 0;
            for (const auto& l : t[0].lines)
            {
                starts += l.compare(0, 3, "\xE3\x80\x82") == 0 ? 1 : 0;
                inside += l[0] != 'a' && l[0] != '\xE6' ? 1 : 0;
            }
            P.eq("wrap.cjk", t[0].lines.size() >= 3 && starts == 0 && inside == 0, 1);
        }

        // Code's face lacks the arrow: the text's draws it, inside one background and with no width lost.
        {
            const uint16_t latin = fonts::load({ text_fixtures::latinTtf, sizeof text_fixtures::latinTtf }, "md-latin", &why);
            const uint16_t symbols = fonts::load({ text_fixtures::symbolsOtf, sizeof text_fixtures::symbolsOtf }, "md-symbols", &why);
            p.font = symbols;
            p.opt.fonts.mono = latin;
            p.show("`a\xE2\x86\x92" "b`");
            const auto& list = p.host.draw();
            P.eq("wrap.code_other_face", list.missingGlyphs, 0);
            const auto pills = uitest::rrects(list, p.surface);
            P.eq("wrap.code_one_pill", pills.size(), 1);
            p.font = 0;
            p.opt.fonts.mono = 0;
            p.refresh();
            fonts::unload(latin);
            fonts::unload(symbols);
        }
        p.show("    " + repeated("code ", 30) + "\n    b\n");
        P.eq("wrap.code_does_not", p.text()[0].lines.size(), 2);
        P.eq("wrap.code_scrolls", p.box("code").w > 140.0f, 1);
        p.show("one\\\ntwo");
        P.eq("wrap.hard_break", p.text()[0].lines.size(), 2);
    }

    // ---- links ------------------------------------------------------------------------------------------------------
    {
        Page p("Before [first](https://a.example/x \"T\") and [the second one](/b?c) after.\n");
        const Rect b = p.box("Before");
        const float y = b.y + b.h * 0.5f;
        p.host.click(b.x + 9.0f * adv, y);
        P.eq("link.none_without_callback", p.opened.size(), 0);
        P.eq("link.no_button_without_callback", count(p.host.accessibility(), funkgui::A11yRole::button), 0);
        p.links();
        P.eq("link.buttons", count(p.host.accessibility(), funkgui::A11yRole::button), 2);
        p.host.click(b.x + 9.0f * adv, y);
        P.eq("link.click", p.opened.size() == 1 && p.opened[0] == "https://a.example/x", 1);
        p.host.click(b.x + 3.0f * adv, y);
        P.eq("link.click_beside", p.opened.size(), 1);
        p.host.click(b.x + 20.0f * adv, y);
        P.eq("link.click_second", p.opened.size() == 2 && p.opened[1] == "/b?c", 1);
        p.host.move(b.x + 20.0f * adv, y);
        P.eq("link.cursor", p.host.cursor() == funkgui::Cursor::pointingHand, 1);
        p.host.move(b.x + 3.0f * adv, y);
        P.eq("link.cursor_text", p.host.cursor() == funkgui::Cursor::text, 1);

        // A drag that starts and ends on a link selects; it does not open it.
        p.host.drag(b.x + 17.2f * adv, y, b.x + 21.2f * adv, y);
        P.eq("link.drag_selects", p.opened.size() == 2 && p.selection() == "the ", 1);
        p.host.keys("escape");

        // The keyboard: Tab goes from link to link, Enter opens, also with a selection made by the pointer before.
        p.host.drag(b.x + 17.2f * adv, y, b.x + 21.2f * adv, y);
        p.host.keys("tab,return");
        P.eq("link.keyboard", p.opened.size(), 3);
        p.host.click(b.x + 1.0f, y);
        p.opened.clear();

        // Narrower: the links lie over their text on its new lines, one of them on two.
        p.host.resize(200, 640);
        p.host.tick(3);
        const auto t = p.text();
        P.eq("link.wrapped", t[0].lines.size() == 2 && t[0].lines[0] == "Before first and the second", 1);
        const float lh = t[0].bounds.h / static_cast<float>(t[0].lines.size());
        const float x = t[0].bounds.x, top = t[0].bounds.y;
        p.host.click(x + 18.5f * adv, top + lh * 0.5f);
        P.eq("link.first_piece", p.opened.size() == 1 && p.opened[0] == "/b?c", 1);
        p.host.click(x + 2.5f * adv, top + lh * 1.5f);
        P.eq("link.second_piece", p.opened.size() == 2 && p.opened[1] == "/b?c", 1);
        P.eq("link.one_item_each", count(p.host.accessibility(), funkgui::A11yRole::button), 2);

        // Settled: nothing asks for builds for ever.
        const int builds = p.view.builds;
        p.host.tick(30);
        P.eq("link.settles", p.view.builds, builds);

        // Centred in a table's cell.
        p.host.resize(480, 640);
        p.show("| a heading |\n|:-:|\n| [x](u) |\n");
        const Rect c = p.box("x");
        p.opened.clear();
        p.host.click(c.x + c.w * 0.5f, c.y + c.h * 0.5f);
        P.eq("link.centred", p.opened.size(), 1);
        p.show("<javascript:alert(1)>\n");
        const Rect j = p.box("javascript");
        p.host.click(j.x + 5.0f, j.y + j.h * 0.5f);
        P.eq("link.verbatim_url", p.opened.size() == 2 && p.opened[1] == "javascript:alert(1)", 1);
    }

    // ---- tasks ------------------------------------------------------------------------------------------------------
    {
        Page p("intro\n\n- [ ] one\n- [X] two\n  1. [ ] three\n");
        const auto boxes = [&] { return count(p.host.accessibility(), funkgui::A11yRole::toggleButton); };
        P.eq("task.boxes", boxes(), 3);
        std::string titles;
        for (const funkgui::A11yItem& i : p.host.accessibility())
            if (i.role == funkgui::A11yRole::toggleButton)
                titles += i.title + (i.checked ? "+" : "-");
        P.eq("task.announced", titles == "one-two+three-", 1);
        const auto press = [&](std::string_view s)
        {
            const Rect r = p.box(s);
            p.host.click(r.x - 13.0f, r.y + r.h * 0.5f);
        };
        press("one");
        P.eq("task.none_without_callback", p.ticked.size(), 0);
        p.tasks();
        press("one");
        press("two");
        press("three");
        P.eq("task.calls", p.ticked.size(), 3);
        int right = 0;
        const char* before[] = { "- [", "- [", "1. [" };
        for (size_t i = 0; i < p.ticked.size() && i < 3; ++i)
        {
            const std::string b = before[i];
            const size_t at = p.ticked[i].first;
            right += at >= b.size() && p.source.compare(at - b.size(), b.size(), b) == 0 && p.source[at + 1] == ']'
                  && p.ticked[i].second == (p.source[at] == ' ') ? 1 : 0;
        }
        P.eq("task.at", right, 3);
        P.eq("task.no_selection", p.selection().size(), 0);
        p.source[p.ticked[0].first] = 'x';
        p.refresh();
        P.eq("task.stored", p.joined() == "intro|one|two|three", 1);
        press("one");
        P.eq("task.off", p.ticked.size() == 4 && !p.ticked[3].second, 1);
    }

    // ---- images -----------------------------------------------------------------------------------------------------
    {
        Page p("![a cat](cat.png)\n\nText ![dog](dog.png) text\n\n[![badge](b.svg)](/there) ![gone](gone.png)\n\n![e]()\n");
        P.eq("image.alt", p.joined() == "a cat|Text dog text|badge gone|e", 1);
        std::vector<std::string> asked;
        p.opt.image = [&asked](const std::string& url, const std::string& alt) -> std::optional<ui::Element>
        {
            asked.push_back(url + ":" + alt);
            if (url == "gone.png")
                return std::nullopt;
            return ui::div().id(url).w(40).h(30);
        };
        p.links();
        P.eq("image.asked", asked.size() >= 3 && asked[0] == "cat.png:a cat" && asked[1] == "b.svg:badge"
                                && asked[2] == "gone.png:gone", 1);
        int empty = 0;
        for (const std::string& a : asked)
            empty += a[0] == ':' ? 1 : 0;
        P.eq("image.no_empty_url", empty, 0);
        P.eq("image.shown", p.view.bounds("cat.png").w == 40.0f && p.view.bounds("cat.png").h == 30.0f, 1);
        P.eq("image.rest_is_text", p.joined() == "Text dog text|e", 1);
        const Rect b = p.view.bounds("b.svg");
        p.host.click(b.x + 5.0f, b.y + 5.0f);
        P.eq("image.linked", p.opened.size() == 1 && p.opened[0] == "/there", 1);
    }

    // ---- code -------------------------------------------------------------------------------------------------------
    {
        Page p("```CPP title=x\nint a;\n```\n");
        const Rect b = p.box("int");
        const auto find = [&](std::string_view label)
        {
            for (const funkgui::A11yItem& i : p.host.accessibility())
                if (i.title.find(label) != std::string::npos)
                    return i.bounds;
            return Rect{};
        };
        const Rect copy = find("Copy code");
        P.eq("code.button", copy.w > 0.0f && copy.x > b.x, 1);
        p.host.click(copy.x + copy.w * 0.5f, copy.y + copy.h * 0.5f);
        P.eq("code.copied", p.host.log.copies == 1 && p.host.log.lastCopy == "int a;", 1);
        P.eq("code.no_selection", p.selection().size(), 0);
        const int builds = p.view.builds;
        p.host.tick(150);
        P.eq("code.button_resets", p.view.builds > builds && p.view.builds < builds + 5, 1);
        p.opt.copyButton = false;
        p.refresh();
        P.eq("code.no_button", find("Copy code").w, 0.0);

        // The highlighter: asked once per block and language, its spans clamped to the line whatever it answers.
        struct Odd final : funkgui::text::Highlighter
        {
            uint32_t line(std::string_view, uint32_t state, std::vector<funkgui::text::Span>& out) const override
            {
                out.push_back({ -5, 2, 1 });
                out.push_back({ 1, 4, 2 });
                out.push_back({ 3, 1000000, 60000 });
                return state + 1;
            }
        };
        std::vector<std::string> asked;
        p.opt.highlighter = [&asked](std::string_view l) -> std::shared_ptr<const funkgui::text::Highlighter>
        {
            asked.emplace_back(l);
            return std::make_shared<Odd>();
        };
        p.show("```Rust,ignore\na\xC3\xA9" "bcdef\n\n\tx\n```\n");
        p.refresh();
        P.eq("code.language", asked.size() == 1 && asked[0] == "rust", 1);
        P.eq("code.odd_spans", p.joined() == "a\xC3\xA9" "bcdef\n\n\tx", 1);
        p.opt.highlighter = {};
        p.show("```\nplain\n```\n");
        const int plain = uitest::textPrims(p.host.draw());
        P.eq("code.painted", plain, 5);
    }

    // ---- selection --------------------------------------------------------------------------------------------------
    {
        Page p("# Title\n\nHello world, again.\n\n- one\n- two\n  - three\n\n1. num\n\n| a | b |\n|--|--|\n| c | d |\n\n"
               "```\nx = 1\ny = 2\n```\n\nEnd\n");
        const auto at = [&](std::string_view s, float chars)
        {
            const Rect r = p.box(s);
            return funkgui::Point{ r.x + chars * adv, r.y + r.h * 0.5f };
        };
        const auto drag = [&](funkgui::Point a, funkgui::Point b) { p.host.drag(a.x, a.y, b.x, b.y); };
        drag(at("Hello", 2.1f), at("Hello", 7.9f));
        P.eq("select.drag", p.selection() == "llo wo", 1);
        drag(at("Hello", 7.9f), at("Hello", 2.1f));
        P.eq("select.drag_back", p.selection() == "llo wo", 1);
        p.host.click(at("Hello", 3.0f).x, at("Hello", 3.0f).y);
        P.eq("select.press_clears", p.selection().size(), 0);
        p.host.click(at("Hello", 7.9f).x, at("Hello", 7.9f).y, { .shift = true });
        P.eq("select.shift", p.selection() == "lo wo", 1);
        p.host.doubleClick(at("Hello", 7.9f).x, at("Hello", 7.9f).y);
        P.eq("select.word", p.selection() == "world", 1);
        const auto triple = [&](float x, float y)
        {
            funkgui::PointerEvent e;
            e.x = x;
            e.y = y;
            e.clicks = 3;
            p.view.pointerMove(e);
            p.view.pointerDown(e);
            p.view.pointerUp(e);
        };
        triple(at("Hello", 7.9f).x, at("Hello", 7.9f).y);
        P.eq("select.triple", p.selection() == "Hello world, again.", 1);

        drag(at("Hello", 13.0f), at("two", 1.9f));
        P.eq("select.across", p.selection() == "again.\n\n- one\n- tw", 1);
        drag(at("one", 1.0f), at("num", 3.0f));
        P.eq("select.lists", p.selection() == "ne\n- two\n  - three\n\n1. num", 1);
        drag(at("num", 1.0f), at("d", 1.0f));
        P.eq("select.table", p.selection() == "um\n\na\tb\nc\td", 1);
        // Outside every block: the nearest text.
        p.host.drag(21.0f, 21.0f, 470.0f, 639.0f);
        const std::string all = "Title\n\nHello world, again.\n\n- one\n- two\n  - three\n\n1. num\n\na\tb\nc\td\n\n"
                                "x = 1\ny = 2\n\nEnd";
        P.eq("select.everything", p.selection() == all, 1);
        p.host.keys("escape");
        P.eq("select.escape", p.selection().size(), 0);
        const char* chord = p.host.commandKeyIsMeta() ? "cmd+" : "ctrl+";
        p.host.keys((std::string(chord) + "a").c_str());
        P.eq("select.all_key", p.selection() == all, 1);
        p.host.keys((std::string(chord) + "c").c_str());
        P.eq("select.copy_key", p.host.log.copies == 1 && p.host.log.lastCopy == all, 1);
        ui::markdownClearSelection(p.view, "md");
        p.host.keys((std::string(chord) + "c").c_str());
        P.eq("select.copy_nothing", p.host.log.copies, 1);
        ui::markdownSelectAll(p.view, "md");
        p.host.tick(1);
        P.eq("select.all_call", p.selection() == all, 1);

        // A line of code by a triple press.
        const Rect code = p.box("x = 1");
        triple(code.x + 2.0f * adv, code.y + code.h * 0.75f);
        P.eq("select.code_line", p.selection() == "y = 2", 1);

        // Painted: the focused colour, then the other one.
        p.view.styleSheet().tokens().set("selection", Col{ 1, 2, 3 }).set("selectionInactive", Col{ 4, 5, 6 });
        drag(at("Hello", 2.1f), at("Hello", 7.9f));
        p.host.tick(1);
        const auto on = uitest::rrects(p.host.draw(), Col{ 1, 2, 3 });
        P.eq("select.painted", on.size() == 1 && std::fabs(on[0].w - 6.0f * adv) < 0.6f, 1);
        P.near("select.painted_at", on.empty() ? 0.0f : on[0].x, p.box("Hello").x + 2.0f * adv, 0.6);
        p.view.blur();
        p.host.tick(2);
        P.eq("select.painted_inactive", uitest::rrects(p.host.draw(), Col{ 4, 5, 6 }).size(), 1);

        // It stays on its text while more arrives and while other blocks change, and ends with its block.
        p.opt.streaming = true;
        p.show("Hello world\n\nThe **sec");
        drag(at("Hello", 6.0f), at("The", 2.0f));
        P.eq("select.stream", p.selection() == "world\n\nTh", 1);
        p.show("Hello world\n\nThe **second** paragraph");
        P.eq("select.stream_grows", p.selection() == "world\n\nTh", 1);
        p.show("Hello world\n\nThe **second** paragraph\n\n- and\n- more");
        P.eq("select.stream_more", p.selection() == "world\n\nTh", 1);
        p.show("Hello world\n");
        P.eq("select.block_gone", p.selection().size(), 0);

        // Past the edge of the scroll container: it scrolls while the pointer stays there.
        p.opt.scrollId = "page";
        p.opt.streaming = false;
        std::string many;
        for (int i = 0; i < 100; ++i)
            many += "Paragraph " + std::to_string(i) + "\n\n";
        p.show(many);
        const funkgui::Point from = at("Paragraph 0", 0.0f);
        p.host.press(from.x, from.y);
        p.host.moveTo(from.x + 50.0f, 700.0f, 4);
        p.host.tick(60);
        const float scrolled = p.view.scrollOffset("page").y;
        P.eq("select.auto_scroll", scrolled > 200.0f && p.selection().size() > 200, 1);
        p.host.release();
        p.host.tick(30);
        P.eq("select.auto_scroll_ends", p.view.scrollOffset("page").y, scrolled);
        P.eq("select.auto_scroll_idle", p.view.wantsFullRate(), 0);
    }

    // ---- what is kept -----------------------------------------------------------------------------------------------
    {
        std::string text;
        for (int i = 0; i < 50; ++i)
            text += "Paragraph number " + std::to_string(i) + " with some words.\n\n";
        text += "```\n" + repeated("wide ", 60) + "\n```\n\nLast\n";
        Page p(text);
        const uint64_t first = ui::markdownLayouts(p.view, "md");
        P.eq("keep.first", first >= 52, 1);
        p.refresh();
        P.eq("keep.rebuild", ui::markdownLayouts(p.view, "md") - first, 0);
        p.host.resize(400, 640);
        p.host.tick(3);
        P.eq("keep.resize_measures_nothing", ui::markdownLayouts(p.view, "md") - first, 0);
        std::string edited = text;
        edited.replace(edited.find("number 20"), 6, "Number");
        p.show(edited);
        P.eq("keep.edit", ui::markdownLayouts(p.view, "md") - first, 1);
        p.show("New first\n\n" + edited);
        P.eq("keep.insert", ui::markdownLayouts(p.view, "md") - first <= 3, 1);

        // A code block's sideways scroll offset, while blocks before and after it change.
        p.view.scrollTo("page", 0.0f, 1.0e6f);
        p.host.tick(1);
        const Rect b = p.box("wide");
        p.host.wheel(b.x + 20.0f, b.y + 4.0f, -1.0f, false, { .shift = true });
        p.host.tick(1);
        const float x = p.box("wide").x;
        P.eq("keep.scrolled", x < b.x, 1);
        p.show("Another first\n\n" + edited + "\nmore\n");
        P.eq("keep.scroll_offset", p.box("wide").x, x);
        P.eq("keep.document", ui::markdownDocument(p.view, "md") != nullptr
                                  && ui::markdownDocument(p.view, "md")->source().size() == p.source.size(), 1);
        P.eq("keep.no_such_id", ui::markdownDocument(p.view, "nothing") == nullptr && ui::markdownText(p.view, "x").empty(), 1);
    }

    // ---- robust -----------------------------------------------------------------------------------------------------
    {
        uint32_t seed = 12345;
        const auto next = [&seed](uint32_t n)
        {
            seed = seed * 1664525u + 1013904223u;
            return (seed >> 8) % n;
        };
        constexpr std::string_view kBits[] = { "# ", "- ", "1. ", "> ", "```\n", "\n", "\n\n", "**", "*", "`", "[", "](u)", "|",
                                               "|--|--|\n", "~~", "![", "<b>", "- [ ] ", "word ", "\t", "    ", "\\", "\xFF",
                                               "\xE6\xBC\xA2", "e\xCC\x81", "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB",
                                               "---\n", "https://a.b/c ", "&amp;", "a_long_word_that_does_not_end" };
        Page p("");
        p.links();
        p.tasks();
        int bad = 0;
        for (int i = 0; i < 400; ++i)
        {
            // Text that grows, is cut, or starts again, with the pointer and the keys on it.
            if (next(12) == 0)
                p.source.clear();
            else if (next(5) == 0)
                p.source.resize(next(static_cast<uint32_t>(p.source.size()) + 1));
            for (uint32_t k = next(12); k > 0; --k)
                p.source += kBits[next(static_cast<uint32_t>(std::size(kBits)))];
            if (next(20) == 0)
                p.host.resize(static_cast<int>(60 + next(500)), 640);
            p.opt.streaming = next(2) == 0;
            p.size = 8.0f + static_cast<float>(next(4)) * 4.0f;
            p.view.invalidate();
            p.host.tick(static_cast<int>(next(2)) + 1);
            const auto r = [&](uint32_t n) { return static_cast<float>(next(n)); };
            switch (next(5))
            {
                case 0: p.host.drag(r(500), r(640), r(500), r(640), 3); break;
                case 1: p.host.doubleClick(r(500), r(640)); break;
                case 2: p.host.keys("ctrl+a,ctrl+c,tab"); break;
                case 3: p.host.wheel(r(500), r(640), r(5) - 2.0f); break;
                default: break;
            }
            p.host.draw();
            for (const auto& t : p.text())
                for (size_t k = 0; k < t.lines.size(); ++k)
                    bad += t.lines[k].find('\n') != std::string::npos ? 1 : 0;
            bad += ui::markdownDocument(p.view, "md")->source().size() > p.source.size() * 3 ? 1 : 0;
        }
        P.eq("robust.random", bad, 0);

        p.show(repeated("> ", 500) + repeated("- ", 500) + "deep");
        P.eq("robust.deep", p.text().size() >= 1, 1);
        p.show(repeated("|a", 128) + "|\n" + repeated("|-", 128) + "|\n" + repeated("|b|\n", 2000));
        P.eq("robust.short_rows", p.text().size() >= 2128 && p.text().size() <= 2128 + 4096, 1);
        p.show("a\n\nb\n");
        p.opt.headingScale = { NAN, -1.0f, 1.0e30f, 0.0f, 1.0f, 1.0f };
        p.show("# a\n## b\n### c\n#### d\n");
        P.eq("robust.scale", p.text().size() == 4 && std::isfinite(p.box("c").h) && p.box("a").h > 0.0f, 1);
    }
    return P.finish();
}

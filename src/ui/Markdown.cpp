// ui::markdown (include/funkgui/ui/Markdown.h): a Markdown document as elements.
//
// The parser (text/Markdown.h) keeps the document between builds; this file turns its blocks into elements each build
// and keeps, per top-level block, what is worth keeping: its leaves. A leaf is one stretch of text that wraps by itself
// (a paragraph, a heading, a table's cell, a code block), shown by one canvas() whose measure function answers layout
// and whose paint callback draws the lines in the view. A leaf lives as long as its block does not change (the parser
// gives an unchanged block the same pointer), and with it its measured and wrapped text.
//
// The selection is two positions, each a (block id, leaf, byte) triple, so text that arrives after it, or an edit in
// another block, leaves it where it is. Positions become points and back through the leaves' own lines and the View's
// bounds of their canvases. Links are elements laid over their text, from the lines as last wrapped; when the layout
// then gives the leaf another width, the tick after it asks for one more build. Only the View's public API is used.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>
#include <funkgui/ui/CodeEditor.h>
#include <funkgui/ui/Color.h>
#include <funkgui/ui/Markdown.h>
#include <funkgui/ui/StyleSheet.h>

#include "TextUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    namespace
    {
        using namespace textutil;
        using text::MarkdownBlock;
        using text::MarkdownInline;
        using Kind = MarkdownBlock::Kind;
        using IKind = MarkdownInline::Kind;
        using Nest = MarkdownInline::Nest;

        constexpr float kInf = std::numeric_limits<float>::infinity();
        constexpr float kNoWrap = 1.0e9f;            // a width nothing is wrapped at
        constexpr float kSlack = 1.0f;               // layout snaps edges to whole px: a line may be this much too wide
        constexpr float kMonoScale = 0.88f;          // code beside a proportional face, of the text's em
        constexpr float kPillPad = 3.0f;             // inline code's background, px each side
        constexpr float kMaxMinEm = 18.0f;           // a table column's minimum is at most this many em
        constexpr double kCopiedFor = 1.5;           // seconds the copy button says so
        constexpr size_t kMaxA11yLabel = 1024;       // bytes; a longer leaf's whole text is its a11y value
        constexpr size_t kMaxTooltip = 160;          // bytes of a URL
        constexpr size_t kMaxEmptyCells = 4096;      // made for a table's short rows; past it they just end

        const FontAtlasSdf& atlas() { return FontService::get().atlas(); }

        Col faded(Col c, float opacity) noexcept
        {
            return opacity >= 1.0f ? c : fade(c, opacity > 0.0f ? opacity : 0.0f);
        }

        // ---- faces --------------------------------------------------------------------------------------------------

        enum RunBits : uint8_t { kBold = 1, kItalic = 2, kMono = 4 };

        // What text of one computed style is drawn in: a TextStyle per combination of RunBits.
        struct Faces
        {
            struct Key
            {
                TextStyle ts{};
                float     lineHeight = 0.0f;
                MarkdownFonts fonts{};
                uint64_t  generation = 0;

                bool operator==(const Key& o) const noexcept
                {
                    return ts.px == o.ts.px && ts.tracking == o.ts.tracking && ts.weight == o.ts.weight
                        && ts.tabular == o.ts.tabular && ts.font == o.ts.font && lineHeight == o.lineHeight
                        && fonts == o.fonts && generation == o.generation;
                }
            };

            uint64_t  id = 0;                        // never reused
            Key       key{};
            TextStyle ts[8]{};
            float     ascent[8]{};
            float     lh = 1.0f;                     // a line
            float     baseline = 0.0f;               // from a line's top
            float     glyphTop = 0.0f, glyphH = 0.0f;// the text's own box in it
            float     em = 13.0f, xHeight = 6.0f;
            float     space[2]{};                    // a space's advance, plain and mono
        };

        // ---- leaves -------------------------------------------------------------------------------------------------

        // Bytes [a, b) of a leaf's text in one style. Runs cover the text without a gap.
        struct Run
        {
            uint32_t a = 0, b = 0;
            uint8_t  bits = 0;
            bool     strike = false, pill = false;   // pill: inline code, with a background
            bool     from = false, to = false;       // the pill starts, ends with it
            uint16_t hl = 0;                         // the highlighter's style (code blocks)
            int32_t  link = -1;                      // in Leaf::links
        };

        struct LinkRef
        {
            std::shared_ptr<const text::MarkdownLink> link;
            std::string text;
        };

        // A piece of a run on one line: its box from x, w wide, its glyphs from tx.
        struct Frag
        {
            uint32_t a = 0, b = 0, run = 0;
            float    x = 0.0f, tx = 0.0f, w = 0.0f;
        };

        // A visual line: bytes [a, b), without the blanks that hang at its end; the next one starts at `next`.
        struct Line
        {
            uint32_t a = 0, b = 0, next = 0;
            uint32_t f0 = 0, f1 = 0;                 // its fragments
            float    w = 0.0f;
        };

        enum class Sep : uint8_t { blank, line, tab };

        struct Leaf;

        // A table's column widths: every cell of a column answers layout with the column's, so its rows line up.
        struct Table
        {
            std::vector<Leaf*> cells;
            std::vector<float> most, least;          // by column: the widest cell, its longest word
            uint64_t head = 0, body = 0;             // the Faces they were measured in
        };

        struct Leaf
        {
            // What it is: made with its block, then constant.
            std::string id;                          // its canvas's
            std::string text;
            std::vector<Run> runs;
            std::vector<LinkRef> links;
            std::string lead;                        // what copying puts before it (a list's marker, the indent)
            Sep    sep = Sep::blank;                 // and between it and the leaf before it
            bool   code = false;                     // not wrapped, a line per '\n'
            bool   header = false;                   // in a table's first row
            int    level = 0;                        // a heading's
            int    column = 0;
            Table* table = nullptr;
            uint64_t entry = 0;
            uint32_t index = 0;                      // among its entry's leaves
            // Its place in the document as the last build showed it.
            size_t   flat = 0;
            uint64_t shown = 0;                      // the build that showed it last
            // Its measured text: the advance of each code point in `faces`.
            uint64_t faces = 0;
            std::vector<float> adv;
            float natural = 0.0f, least = 0.0f;
            // Its lines at `width`.
            float width = -1.0f;
            std::vector<Line> lines;
            std::vector<Frag> frags;
            // What its link elements were placed for.
            float    linkWidth = -1.0f;
            uint64_t linkFaces = 0;
        };

        // What is kept of a top-level block.
        struct Kept
        {
            std::shared_ptr<const MarkdownBlock> block;
            std::vector<std::unique_ptr<Leaf>>   leaves;
            std::vector<std::unique_ptr<Table>>  tables;
            uint64_t build = 0;                      // the last one it was unchanged in
        };

        struct Pos
        {
            uint64_t entry = 0;                      // 0: none
            uint32_t leaf = 0, at = 0;
        };

        // A position in the document as it is now.
        struct Spot
        {
            size_t flat = 0, at = 0;
            bool operator<(const Spot& o) const noexcept { return flat != o.flat ? flat < o.flat : at < o.at; }
            bool operator==(const Spot& o) const noexcept { return flat == o.flat && at == o.at; }
        };

        // ---- inline content to a leaf's text ------------------------------------------------------------------------

        class LeafText
        {
        public:
            // `mono`: the face of code. What it has no glyph for is drawn in the text's face.
            LeafText(Leaf& l, uint16_t mono) : l_(l), mono_(mono) {}

            void inlines(const std::vector<MarkdownInline>& v)
            {
                int bold = 0, italic = 0, strike = 0;
                std::vector<int32_t> open;           // the links around here
                std::string s;
                for (const MarkdownInline& m : v)
                {
                    const int by = m.nest == Nest::enter ? 1 : -1;
                    Run r;
                    r.bits = static_cast<uint8_t>((bold > 0 ? kBold : 0) | (italic > 0 ? kItalic : 0));
                    r.strike = strike > 0;
                    r.link = open.empty() ? -1 : open.back();
                    switch (m.kind)
                    {
                        case IKind::text:
                            sanitizeLine(m.text, s);
                            words(s, r);
                            break;
                        case IKind::softBreak: words(" ", r); break;
                        case IKind::hardBreak:
                            while (!l_.text.empty() && l_.text.back() == ' ')
                                cut();
                            put("\n", r);
                            break;
                        case IKind::code:
                            sanitizeLine(m.text, s);
                            r.pill = r.from = true;
                            code(s, r);
                            if (!s.empty())
                                l_.runs.back().to = true;
                            break;
                        case IKind::html:
                            sanitizeLine(m.text, s);
                            code(s, r);
                            break;
                        case IKind::emphasis: italic += by; break;
                        case IKind::strong: bold += by; break;
                        case IKind::strike: strike += by; break;
                        case IKind::link:
                            if (m.nest == Nest::enter)
                            {
                                open.push_back(static_cast<int32_t>(l_.links.size()));
                                l_.links.push_back({ m.link, {} });
                            }
                            else if (!open.empty())
                                open.pop_back();
                            break;
                        case IKind::image: break;    // its alt text is its content
                    }
                }
                while (!l_.text.empty() && l_.text.back() == ' ')
                    cut();
                for (const Run& r : l_.runs)
                    if (r.link >= 0)
                        l_.links[static_cast<size_t>(r.link)].text.append(l_.text, r.a, r.b - r.a);
            }

            void code(const std::string& s, const Run& like)
            {
                Run r = like;
                for (size_t a = 0; a < s.size();)
                {
                    const bool has = mapped(s, a);
                    size_t b = nextCp(s, a);
                    while (b < s.size() && mapped(s, b) == has)
                        b = nextCp(s, b);
                    r.bits = static_cast<uint8_t>(has ? like.bits | kMono : like.bits & ~kMono);
                    put(std::string_view(s).substr(a, b - a), r);
                    r.from = false;
                    a = b;
                }
            }

            void put(std::string_view s, const Run& like)
            {
                if (s.empty())
                    return;
                Run r = like;
                r.a = static_cast<uint32_t>(l_.text.size());
                l_.text += s;
                r.b = static_cast<uint32_t>(l_.text.size());
                if (!l_.runs.empty())
                {
                    Run& p = l_.runs.back();
                    if (p.bits == r.bits && p.strike == r.strike && !p.pill && !r.pill && p.hl == r.hl
                        && p.link == r.link)
                    {
                        p.b = r.b;
                        return;
                    }
                }
                l_.runs.push_back(r);
            }

        private:
            Leaf& l_;
            uint16_t mono_;
            std::string t_;

            bool mapped(const std::string& s, size_t i) const
            {
                const auto c = static_cast<unsigned char>(s[i]);
                if (c < 0x80)
                    return true;
                return mono_ != 0 ? fonts::hasGlyph(mono_, cpAt(s, i)) : atlas().glyph(cpAt(s, i)) != nullptr;
            }

            // Text with its runs of spaces collapsed, as HTML shows them.
            void words(std::string_view s, const Run& r)
            {
                t_.clear();
                char last = l_.text.empty() ? ' ' : l_.text.back();
                for (char c : s)
                {
                    if (c == ' ' && (last == ' ' || last == '\n'))
                        continue;
                    t_.push_back(c);
                    last = c;
                }
                put(t_, r);
            }

            void cut()
            {
                l_.text.pop_back();
                if (!l_.runs.empty() && --l_.runs.back().b <= l_.runs.back().a)
                    l_.runs.pop_back();
            }
        };

        // Whether a paragraph holds only images (in links or not) and the blanks between them.
        bool onlyImages(const std::vector<MarkdownInline>& v)
        {
            int image = 0;
            bool any = false;
            for (const MarkdownInline& m : v)
            {
                if (m.kind == IKind::image)
                {
                    image += m.nest == Nest::enter ? 1 : -1;
                    any = true;
                }
                else if (image > 0 || m.kind == IKind::link || m.kind == IKind::softBreak || m.kind == IKind::hardBreak)
                    continue;
                else if (m.kind != IKind::text || m.text.find_first_not_of(' ') != std::string::npos)
                    return false;
            }
            return any;
        }

        std::string altOf(const std::vector<MarkdownInline>& v, size_t& i)
        {
            std::string alt;
            for (int depth = 1; ++i < v.size();)
            {
                if (v[i].kind == IKind::image)
                {
                    depth += v[i].nest == Nest::enter ? 1 : -1;
                    if (depth == 0)
                        break;
                }
                alt += v[i].kind == IKind::softBreak || v[i].kind == IKind::hardBreak ? std::string(" ") : v[i].text;
            }
            std::string s;
            sanitizeLine(alt, s);
            return s;
        }

        // The language a fence names: the first word of its info string, lower case.
        std::string languageOf(std::string_view info)
        {
            std::string s(info.substr(0, info.find_first_of(" \t,{:")));
            for (char& c : s)
                c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            return s;
        }

        std::shared_ptr<const text::Highlighter> builtInHighlighter(std::string_view language)
        {
            static constexpr std::string_view kC[] = {
                "c", "h", "cc", "cpp", "c++", "cxx", "hpp", "objc", "objective-c", "cs", "csharp", "java", "js", "jsx",
                "javascript", "ts", "tsx", "typescript", "json", "jsonc", "rust", "rs", "go", "swift", "kotlin", "kt",
                "scala", "dart", "php", "glsl", "hlsl", "wgsl", "metal", "css", "scss", "zig", "proto"
            };
            static constexpr std::string_view kScript[] = {
                "python", "py", "sh", "bash", "zsh", "shell", "console", "yaml", "yml", "toml", "ini", "ruby", "rb", "perl",
                "pl", "r", "make", "makefile", "cmake", "dockerfile", "docker", "powershell", "ps1", "elixir", "nix"
            };
            static const auto c = std::make_shared<const text::KeywordHighlighter>(text::KeywordRules::cLike());
            static const auto script = std::make_shared<const text::KeywordHighlighter>(text::KeywordRules::scriptLike());
            if (std::find(std::begin(kC), std::end(kC), language) != std::end(kC))
                return c;
            if (std::find(std::begin(kScript), std::end(kScript), language) != std::end(kScript))
                return script;
            return nullptr;
        }

        // East Asian characters, between which a line may break without a space.
        bool wide(uint32_t c) noexcept
        {
            return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF01 && c <= 0xFF60)
                || (c >= 0x20000 && c <= 0x3FFFF);
        }
        // Those that do not start a line.
        bool closing(uint32_t c) noexcept
        {
            switch (c)
            {
                case 0x3001: case 0x3002: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015:
                case 0x30FC: case 0xFF01: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F:
                case 0xFF3D: case 0xFF5D: return true;
                default: return c < 0x2E80;
            }
        }

        // ---- the component ------------------------------------------------------------------------------------------

        struct Ctl
        {
            View*           view = nullptr;
            std::string     id;
            MarkdownOptions opt{};
            text::MarkdownDocument doc;

            std::unordered_map<uint64_t, Kept> kept;     // by entry id
            std::vector<Kept> retired;               // until the tree that shows them is gone
            double retiredAt = -1.0;
            std::vector<Leaf*> flat;                 // the leaves shown, in document order
            std::vector<Leaf*> linked;               // those with link elements, or waiting for them
            uint64_t builds = 0;
            uint64_t layouts = 0;

            std::vector<std::unique_ptr<Faces>> faces;
            uint64_t nextFaces = 1;

            // The selection: from `anchor` to `head`; [grainA, grainB) is what a double or triple press took.
            Pos    anchor{}, head{}, grainA{}, grainB{};
            int    grain = 0;                        // 0 characters, 1 words, 2 blocks
            bool   dragging = false, autoScroll = false;
            bool   selecting = false;                // the last press selected something: its click opens no link
            Point  dragAt{};
            // As this build shows it.
            bool   selected = false;
            Spot   selA{}, selB{};

            std::string copied;                      // the code block whose button says "Copied"
            double copiedUntil = 0.0;

            struct Colours
            {
                Col link, codeBg, border, ink52, ink100, accent, onAccent, sel, selInactive;
            } col{};
            std::vector<text::HighlightStyle> palette;
            Theme theme{};
            bool  active = false;                    // the focus is in it

            std::string scratch;
            std::vector<float> pens;

            // ---- faces ----------------------------------------------------------------------------------------------

            const Faces& facesFor(const Style& s, float scale)
            {
                Faces::Key k;
                if (scale == 1.0f)
                    k.ts = s.textStyle();
                else
                {
                    Style big;
                    big.text = s.text;
                    big.text.fontSize = s.text.fontSize * scale;
                    k.ts = big.textStyle();
                }
                k.fonts = opt.fonts;
                k.generation = fonts::generation();
                const text::TextMetrics m = text::metrics(k.ts);
                {
                    Style sized;
                    sized.text = s.text;
                    sized.text.fontSize = s.text.fontSize * scale;
                    k.lineHeight = std::max(1.0f, sized.usedLineHeight(m.lineHeight));
                }
                for (const auto& f : faces)
                    if (f->key == k)
                        return *f;
                if (faces.size() >= 64)
                    faces.clear();
                auto f = std::make_unique<Faces>();
                f->id = nextFaces++;
                f->key = k;
                const float em = m.em > 0.0f ? m.em : k.ts.px * 0.75f;
                const bool heavy = k.ts.weight >= Style::kBoldWeight * 0.5f;
                for (int i = 0; i < 8; ++i)
                {
                    const bool mono = (i & kMono) != 0, italic = (i & kItalic) != 0;
                    const bool bold = (i & kBold) != 0 || heavy;
                    TextStyle t = k.ts;
                    const auto makeBold = [&]
                    {
                        if (bold)
                            t.weight = std::max(t.weight, Style::kBoldWeight);
                    };
                    if (mono)
                    {
                        t.font = opt.fonts.mono;
                        t.tracking = 0.0f;
                        makeBold();
                        if (italic)
                            t.font = leaning(t.font);
                    }
                    else if (bold && italic && opt.fonts.boldItalic != 0)
                    {
                        t.font = opt.fonts.boldItalic;
                        t.weight = 0.0f;
                    }
                    else if (bold && opt.fonts.bold != 0)
                    {
                        t.font = italic ? leaning(opt.fonts.bold) : opt.fonts.bold;
                        t.weight = 0.0f;
                    }
                    else
                    {
                        makeBold();
                        if (italic)
                            t.font = opt.fonts.italic != 0 ? opt.fonts.italic : leaning(t.font);
                    }
                    if (t.font != k.ts.font)
                    {
                        // The same em: a face's px is its ascent plus descent, which differs from face to face.
                        const float own = text::metrics(t).em;
                        if (own > 0.0f)
                            t.px *= em / own;
                        if (mono && opt.fonts.mono != k.ts.font)
                            t.px *= kMonoScale;
                    }
                    f->ts[i] = t;
                    f->ascent[i] = text::metrics(t).ascent;
                }
                f->lh = k.lineHeight;
                f->em = em;
                f->xHeight = m.xHeight;
                f->glyphH = m.ascent + m.descent;
                f->glyphTop = (f->lh - f->glyphH) * 0.5f;
                f->baseline = f->glyphTop + m.ascent;
                f->space[0] = text::width(atlas(), " ", f->ts[0]);
                f->space[1] = text::width(atlas(), " ", f->ts[kMono]);
                if (!(f->space[0] > 0.0f))
                    f->space[0] = em * 0.3f;
                if (!(f->space[1] > 0.0f))
                    f->space[1] = em * 0.5f;
                faces.push_back(std::move(f));
                return *faces.back();
            }

            static uint16_t leaning(uint16_t font)
            {
                const uint16_t o = fonts::oblique(font);
                return o != 0 ? o : font;
            }

            float scaleOf(const Leaf& l) const
            {
                if (l.level <= 0)
                    return 1.0f;
                // A rule that sets the heading's size wins over the scale.
                const Style* box = view->computedStyle(l.id + "h");
                if (box != nullptr && box->has(Prop::fontSize))
                    return 1.0f;
                const float s = opt.headingScale[static_cast<size_t>(std::min(l.level, 6) - 1)];
                return std::isfinite(s) ? std::clamp(s, 0.25f, 8.0f) : 1.0f;
            }

            const Faces& facesOf(const Leaf& l)
            {
                static const Style kNone{};
                const Style* s = view->computedStyle(l.id);
                return facesFor(s != nullptr ? *s : kNone, scaleOf(l));
            }

            // ---- measuring and wrapping -----------------------------------------------------------------------------

            void shape(Leaf& l, const Faces& f)
            {
                if (l.faces == f.id)
                    return;
                ++layouts;
                l.faces = f.id;
                l.width = -1.0f;
                l.adv.clear();
                l.adv.reserve(l.text.size());
                float x = 0.0f, words = 0.0f, word = 0.0f;       // the pen; the line to its last word's end; the word
                l.natural = l.least = 0.0f;
                const auto endLine = [&]
                {
                    l.natural = std::max(l.natural, words);
                    l.least = std::max(l.least, word);
                    x = words = word = 0.0f;
                };
                for (const Run& r : l.runs)
                {
                    const TextStyle& ts = f.ts[r.bits & 7];
                    const float tab = 4.0f * f.space[(r.bits & kMono) != 0 ? 1 : 0];
                    for (size_t i = r.a; i < r.b;)
                    {
                        const char c = l.text[i];
                        if (c == '\n')
                        {
                            l.adv.push_back(0.0f);
                            endLine();
                            ++i;
                            continue;
                        }
                        if (c == '\t')
                        {
                            const float w = l.code ? tab - std::fmod(x, tab) : tab;
                            l.adv.push_back(w);
                            x += w;
                            l.least = std::max(l.least, word);
                            word = 0.0f;
                            ++i;
                            continue;
                        }
                        const size_t end = std::min<size_t>(r.b, l.text.find_first_of("\n\t", i));
                        scratch.assign(l.text, i, end - i);
                        pens.resize(end - i);
                        const size_t n = text::positions(atlas(), scratch.c_str(), ts, pens.data(), pens.size());
                        float was = 0.0f;
                        size_t at = i;
                        for (size_t k = 0; k < n && at < end; ++k)
                        {
                            float w = pens[k] - was;
                            was = pens[k];
                            const size_t to = nextCp(l.text, at);
                            if (at == r.a && r.from)
                                w += kPillPad;
                            if (to == r.b && r.to)
                                w += kPillPad;
                            l.adv.push_back(w);
                            x += w;
                            if (l.text[at] == ' ' && !r.pill)
                            {
                                l.least = std::max(l.least, word);
                                word = 0.0f;
                            }
                            else
                            {
                                word += w;
                                words = x;
                            }
                            at = to;
                        }
                        for (; at < end; at = nextCp(l.text, at))
                            l.adv.push_back(0.0f);
                        i = end;
                    }
                }
                endLine();
                l.natural = std::ceil(l.natural);
                l.least = std::ceil(std::min(l.least, kMaxMinEm * f.em));
            }

            // Wraps a shaped leaf at `width`: greedy, at spaces, between East Asian characters, and inside a word that is
            // longer than the line.
            void wrap(Leaf& l, const Faces& f, float width)
            {
                if (l.code || !(width < l.natural - kSlack))
                    width = kNoWrap;
                if (l.width == width)
                    return;
                l.width = width;
                l.lines.clear();
                l.frags.clear();
                const std::string& s = l.text;
                size_t run = 0;
                const auto line = [&](size_t a, size_t b, size_t next)
                {
                    while (b > a && next < s.size() && s[b - 1] == ' ' && !l.code)
                        --b;
                    Line n;
                    n.a = static_cast<uint32_t>(a);
                    n.b = static_cast<uint32_t>(b);
                    n.next = static_cast<uint32_t>(next);
                    n.f0 = static_cast<uint32_t>(l.frags.size());
                    float x = 0.0f;
                    while (run < l.runs.size() && l.runs[run].b <= a)
                        ++run;
                    for (size_t r = run; r < l.runs.size() && l.runs[r].a < b; ++r)
                        fragments(l, f, r, std::max<size_t>(a, l.runs[r].a), std::min<size_t>(b, l.runs[r].b), x);
                    n.f1 = static_cast<uint32_t>(l.frags.size());
                    n.w = x;
                    l.lines.push_back(n);
                };
                size_t start = 0, brk = 0;           // the line's start; the last place it may break (start: none)
                float x = 0.0f, atBrk = 0.0f;
                size_t k = 0;
                uint32_t prev = 0;
                for (size_t i = 0; i < s.size(); ++k)
                {
                    const uint32_t c = cpAt(s, i);
                    const size_t to = nextCp(s, i);
                    const float w = k < l.adv.size() ? l.adv[k] : 0.0f;
                    if (c == '\n')
                    {
                        line(start, i, to);
                        start = brk = to;
                        x = atBrk = 0.0f;
                    }
                    else if (c == ' ' || (c == '\t' && !l.code))
                    {
                        x += w;
                        brk = to;
                        atBrk = x;
                    }
                    else
                    {
                        if (i > start && (wide(c) || wide(prev)) && !(wide(prev) && closing(c)))
                        {
                            brk = i;
                            atBrk = x;
                        }
                        while (x + w > width + kSlack && i > start && isStop(s, i))
                        {
                            if (brk > start)
                            {
                                line(start, brk, brk);
                                x -= atBrk;
                                start = brk;
                            }
                            else
                            {
                                line(start, i, i);
                                x = 0.0f;
                                start = brk = i;
                            }
                            atBrk = 0.0f;
                        }
                        x += w;
                    }
                    prev = c;
                    i = to;
                }
                line(start, s.size(), s.size());
            }

            // Bytes [a, b) of run r on a line, from pen x: one fragment, or one between every two tabs.
            void fragments(Leaf& l, const Faces& f, size_t r, size_t a, size_t b, float& x)
            {
                const Run& run = l.runs[r];
                const TextStyle& ts = f.ts[run.bits & 7];
                while (a < b)
                {
                    if (l.text[a] == '\t')
                    {
                        const float tab = 4.0f * f.space[(run.bits & kMono) != 0 ? 1 : 0];
                        x += l.code ? tab - std::fmod(x, tab) : tab;
                        ++a;
                        continue;
                    }
                    const size_t end = std::min(b, std::min(l.text.find('\t', a), l.text.size()));
                    Frag g;
                    g.a = static_cast<uint32_t>(a);
                    g.b = static_cast<uint32_t>(end);
                    g.run = static_cast<uint32_t>(r);
                    g.x = x;
                    g.tx = x + (run.from && a == run.a ? kPillPad : 0.0f);
                    scratch.assign(l.text, a, end - a);
                    // The pen after it, not text::width: tracking belongs between it and what follows.
                    pens.resize(end - a);
                    const size_t n = text::positions(atlas(), scratch.c_str(), ts, pens.data(), pens.size());
                    x = g.tx + (n > 0 ? pens[n - 1] : 0.0f) + (run.to && end == run.b ? kPillPad : 0.0f);
                    g.w = x - g.x;
                    l.frags.push_back(g);
                    a = end;
                }
            }

            void columns(Table& t)
            {
                const Leaf* top = nullptr;
                const Leaf* body = nullptr;
                for (const Leaf* c : t.cells)
                {
                    if (c->header && top == nullptr)
                        top = c;
                    if (!c->header)
                    {
                        body = c;
                        break;
                    }
                }
                const uint64_t h = top != nullptr ? facesOf(*top).id : 0, b = body != nullptr ? facesOf(*body).id : 0;
                if (h == t.head && b == t.body && !t.most.empty())
                    return;
                t.most.assign(t.most.size(), 0.0f);
                t.least.assign(t.least.size(), 0.0f);
                for (Leaf* c : t.cells)
                {
                    shape(*c, facesOf(*c));
                    const size_t k = static_cast<size_t>(c->column);
                    if (t.most.size() <= k)
                    {
                        t.most.resize(k + 1, 0.0f);
                        t.least.resize(k + 1, 0.0f);
                    }
                    t.most[k] = std::max(t.most[k], c->natural);
                    t.least[k] = std::max(t.least[k], c->least);
                }
                t.head = h;
                t.body = b;
            }

            Size measure(Leaf& l, float availW, MeasureMode mode)
            {
                if (l.table != nullptr)
                    columns(*l.table);
                const Faces& f = facesOf(l);         // (a later facesOf() may drop it)
                shape(l, f);
                float most = l.natural, least = l.least;
                if (l.table != nullptr)
                {
                    const size_t k = static_cast<size_t>(l.column);
                    most = l.table->most[k];
                    least = std::min(most, l.table->least[k]);
                }
                const float lh = f.lh;
                if (l.code)
                    least = most;
                float w = most;
                if (mode == MeasureMode::exactly && std::isfinite(availW))
                    w = std::max(0.0f, availW);
                else if (mode == MeasureMode::atMost && std::isfinite(availW))
                    w = std::max(least, std::min(most, availW));
                wrap(l, f, w);
                return { w, static_cast<float>(l.lines.size()) * lh };
            }

            // The leaf laid out for the width layout gave it (view px of its canvas in `box`).
            const Faces& ready(Leaf& l, Rect& box)
            {
                box = view->contentBounds(l.id);
                const Faces& f = facesOf(l);
                shape(l, f);
                wrap(l, f, box.w);
                return f;
            }

            // ---- positions ------------------------------------------------------------------------------------------

            float alignOffset(const Leaf& l, float boxW, float lineW) const
            {
                const Style* s = view->computedStyle(l.id);
                return s != nullptr ? alignOffset(s->text.textAlign, boxW, lineW) : 0.0f;
            }
            static float alignOffset(Align a, float boxW, float lineW)
            {
                const float room = std::max(0.0f, boxW - lineW);
                return a == Align::centre ? room * 0.5f : (a == Align::right ? room : 0.0f);
            }

            // The pen at byte `at` of a line, from the line's start.
            float penAt(const Leaf& l, const Faces& f, const Line& n, size_t at)
            {
                float x = 0.0f;
                for (uint32_t g = n.f0; g < n.f1; ++g)
                {
                    const Frag& fr = l.frags[g];
                    if (at <= fr.a)
                        return at == fr.a ? fr.x : x;
                    if (at < fr.b)
                    {
                        scratch.assign(l.text, fr.a, at - fr.a);
                        pens.resize(scratch.size());
                        const size_t k = text::positions(atlas(), scratch.c_str(), f.ts[l.runs[fr.run].bits & 7], pens.data(),
                                                         pens.size());
                        return fr.tx + (k > 0 ? pens[k - 1] : 0.0f);
                    }
                    x = fr.x + fr.w;
                }
                return x;
            }

            // The caret stop nearest to x on a line.
            size_t byteAt(const Leaf& l, const Faces& f, const Line& n, float x)
            {
                if (x <= 0.0f || n.f0 == n.f1)
                    return n.a;
                for (uint32_t g = n.f0; g < n.f1; ++g)
                {
                    const Frag& fr = l.frags[g];
                    if (x < fr.x)                    // in the tab before it
                    {
                        const float from = g > n.f0 ? l.frags[g - 1].x + l.frags[g - 1].w : 0.0f;
                        const size_t before = g > n.f0 ? l.frags[g - 1].b : n.a;
                        return x < (from + fr.x) * 0.5f ? before : fr.a;
                    }
                    if (x >= fr.x + fr.w)
                        continue;
                    scratch.assign(l.text, fr.a, fr.b - fr.a);
                    pens.resize(scratch.size());
                    const size_t k = text::positions(atlas(), scratch.c_str(), f.ts[l.runs[fr.run].bits & 7], pens.data(),
                                                     pens.size());
                    size_t at = fr.a;
                    float pen = 0.0f;
                    size_t best = fr.a;
                    float bestD = std::fabs(x - fr.tx);
                    for (size_t i = 0; i < k && at < fr.b; ++i)
                    {
                        at = nextCp(l.text, at);
                        pen = pens[i];
                        const float d = std::fabs(x - fr.tx - pen);
                        if (d < bestD && isStop(l.text, at))
                        {
                            best = at;
                            bestD = d;
                        }
                    }
                    return best;
                }
                return n.b;
            }

            // The position nearest to a point in view px.
            bool hit(Point p, Pos& out)
            {
                Leaf* best = nullptr;
                float bestY = kInf, bestX = kInf;
                for (Leaf* l : flat)
                {
                    const Rect r = view->bounds(l->id);
                    if (r.h <= 0.0f)
                        continue;
                    const float dy = p.y < r.y ? r.y - p.y : (p.y >= r.bottom() ? p.y - r.bottom() + 0.001f : 0.0f);
                    const float dx = p.x < r.x ? r.x - p.x : (p.x >= r.right() ? p.x - r.right() : 0.0f);
                    if (dy < bestY || (dy == bestY && dx < bestX))
                    {
                        best = l;
                        bestY = dy;
                        bestX = dx;
                    }
                }
                if (best == nullptr)
                    return false;
                Rect box;
                const Faces& f = ready(*best, box);
                const auto last = static_cast<float>(best->lines.size() - 1);
                const auto row = static_cast<size_t>(std::clamp(std::floor((p.y - box.y) / f.lh), 0.0f, last));
                const Line& n = best->lines[row];
                size_t at = byteAt(*best, f, n, p.x - box.x - alignOffset(*best, box.w, n.w));
                if (p.y < box.y && best->flat == 0)
                    at = 0;
                else if (p.y >= box.bottom() && best->flat + 1 == flat.size())
                    at = best->text.size();
                out = { best->entry, best->index, static_cast<uint32_t>(at) };
                return true;
            }

            Leaf* leafOf(const Pos& p) const
            {
                const auto it = kept.find(p.entry);
                if (p.entry == 0 || it == kept.end() || it->second.leaves.empty())
                    return nullptr;
                const auto& v = it->second.leaves;
                Leaf* l = v[std::min<size_t>(p.leaf, v.size() - 1)].get();
                return l->shown == builds ? l : nullptr;
            }

            bool spot(const Pos& p, Spot& out) const
            {
                const Leaf* l = leafOf(p);
                if (l == nullptr)
                    return false;
                out.flat = l->flat;
                out.at = stopFloor(l->text, l->index == p.leaf ? p.at : l->text.size());
                return true;
            }

            Pos posOf(const Spot& s) const
            {
                const Leaf* l = flat[s.flat];
                return { l->entry, l->index, static_cast<uint32_t>(s.at) };
            }

            // selected, selA, selB from the positions; a position whose block is gone ends the selection.
            void resolve()
            {
                Spot a, b;
                selected = false;
                if (!spot(anchor, a) || !spot(head, b))
                {
                    if (!dragging)
                        anchor = head = {};
                    return;
                }
                selA = std::min(a, b);
                selB = std::max(a, b);
                selected = selA < selB;
            }

            void clear()
            {
                anchor = head = {};
                selected = false;
            }

            void selectAll()
            {
                if (flat.empty())
                    return;
                anchor = posOf({ 0, 0 });
                head = posOf({ flat.size() - 1, flat.back()->text.size() });
                grain = 0;
                resolve();
            }

            // The word or the block around p.
            void around(const Pos& p, Pos& a, Pos& b) const
            {
                a = b = p;
                const Leaf* l = leafOf(p);
                if (l == nullptr)
                    return;
                size_t from = 0, to = l->text.size();
                if (grain == 1)
                    wordAt(l->text, p.at, from, to);
                else if (l->code)
                {
                    const size_t at = std::min<size_t>(p.at, l->text.size());
                    const size_t before = at > 0 ? l->text.rfind('\n', at - 1) : std::string::npos;
                    from = before == std::string::npos ? 0 : before + 1;
                    to = std::min(l->text.find('\n', at), l->text.size());
                }
                a.at = static_cast<uint32_t>(from);
                b.at = static_cast<uint32_t>(to);
            }

            void extendTo(const Pos& p)
            {
                if (grain == 0)
                {
                    head = p;
                    return;
                }
                Pos a, b;
                around(p, a, b);
                Spot sa, sb, ga, gb;
                if (!spot(a, sa) || !spot(b, sb) || !spot(grainA, ga) || !spot(grainB, gb))
                    return;
                if (sa < ga)
                {
                    anchor = grainB;
                    head = a;
                }
                else
                {
                    anchor = grainA;
                    head = gb < sb ? b : grainB;
                }
            }

            std::string selection() const
            {
                std::string out;
                if (!selected)
                    return out;
                const bool many = selB.flat > selA.flat;
                for (size_t i = selA.flat; i <= selB.flat && i < flat.size(); ++i)
                {
                    const Leaf& l = *flat[i];
                    const size_t a = i == selA.flat ? selA.at : 0;
                    const size_t b = i == selB.flat ? selB.at : l.text.size();
                    if (i > selA.flat)
                        out += l.sep == Sep::blank ? "\n\n" : (l.sep == Sep::line ? "\n" : "\t");
                    if (many && a == 0)
                        out += l.lead;
                    out.append(l.text, std::min(a, l.text.size()), b > a ? b - a : 0);
                }
                return out;
            }

            // ---- events ---------------------------------------------------------------------------------------------

            void press(const MouseEvent& m)
            {
                if (m.popup || m.button != Button::left)
                    return;
                Pos p;
                if (!hit(m.view, p))
                    return;
                dragging = true;
                autoScroll = false;
                dragAt = m.view;
                if (m.clicks >= 2)
                {
                    grain = m.clicks == 2 ? 1 : 2;
                    around(p, grainA, grainB);
                    anchor = grainA;
                    head = grainB;
                }
                else
                {
                    grain = 0;
                    if (!m.mods.shift || anchor.entry == 0)
                        anchor = p;
                    head = p;
                }
                resolve();
                selecting = selected;
            }

            Rect scrollBox() const
            {
                const Size v = view->viewSize();
                Rect r = opt.scrollId.empty() ? Rect{} : view->bounds(opt.scrollId);
                if (!(r.h > 0.0f))
                    return { 0.0f, 0.0f, v.w, v.h };
                const float y1 = std::min(r.bottom(), v.h);
                r.y = std::max(r.y, 0.0f);
                r.h = std::max(0.0f, y1 - r.y);
                return r;
            }

            void drag(const DragEvent& e)
            {
                if (!dragging)
                    return;
                dragAt = e.view;
                const Rect r = scrollBox();
                autoScroll = !opt.scrollId.empty() && (e.view.y < r.y || e.view.y >= r.bottom());
                Pos p;
                if (hit(e.view, p))
                {
                    extendTo(p);
                    resolve();
                    selecting = selecting || selected;
                }
            }

            void tick(const TickEvent& t)
            {
                bool again = false;
                if (dragging && autoScroll)
                {
                    const Rect r = scrollBox();
                    const float over = dragAt.y < r.y ? dragAt.y - r.y : dragAt.y - r.bottom();
                    const float speed = std::min(3000.0f, 60.0f + 12.0f * std::fabs(over)) * (over < 0.0f ? -1.0f : 1.0f);
                    const Point at = view->scrollOffset(opt.scrollId);
                    view->scrollTo(opt.scrollId, at.x, std::max(0.0f, at.y + speed * t.dt));
                    Pos p;
                    if (hit(dragAt, p))
                    {
                        extendTo(p);
                        resolve();
                    }
                    view->requestFrame();            // the next tick soon, while it lasts
                    again = true;
                }
                for (const Leaf* l : linked)         // their elements lie where the text was before the last layout
                    again = again || std::fabs(view->contentBounds(l->id).w - l->linkWidth) > 0.01f
                        || facesOf(*l).id != l->linkFaces;
                if (!copied.empty() && t.time >= copiedUntil)
                {
                    copied.clear();
                    again = true;
                }
                if (again)
                    view->invalidate();
            }

            bool copy() const
            {
                HostServices* h = view->host();
                if (!selected || h == nullptr)
                    return false;
                h->copyText(selection());
                return true;
            }

            bool key(const KeyboardEvent& k)
            {
                const HostServices* h = view->host();
                const bool meta = h != nullptr && h->commandKeyIsMeta();
                if (k.key == Key::escape && selected)
                {
                    clear();
                    return true;
                }
                if (k.key != Key::character || !(meta ? k.mods.cmd : k.mods.ctrl) || k.mods.alt || k.mods.shift)
                    return false;
                if (k.ch == 'a' || k.ch == 'A')
                {
                    selectAll();
                    return true;
                }
                return (k.ch == 'c' || k.ch == 'C') && copy();
            }

            // ---- paint ----------------------------------------------------------------------------------------------

            void paint(Leaf& l, Canvas& c, const Rect& r, const PaintInfo& info)
            {
                const Faces& f = facesFor(*info.style, scaleOf(l));
                shape(l, f);
                wrap(l, f, r.w);
                const float viewH = view->viewSize().h;
                const auto count = static_cast<float>(l.lines.size());
                const auto first = static_cast<size_t>(std::clamp(std::floor(-r.y / f.lh), 0.0f, count));
                const auto last = static_cast<size_t>(std::clamp(std::ceil((viewH - r.y) / f.lh), 0.0f, count));
                const float op = info.opacity;
                const Col ink = faded(info.style->text.color, op);
                const Align align = info.style->text.textAlign;
                const bool some = selected && l.shown == builds && l.flat >= selA.flat && l.flat <= selB.flat;
                const size_t sa = some && l.flat == selA.flat ? selA.at : 0;
                const size_t sb = !some ? 0 : (l.flat == selB.flat ? selB.at : l.text.size());
                const bool on = some && l.flat < selB.flat;          // it goes on past this leaf
                for (size_t i = first; i < last; ++i)
                {
                    const Line& n = l.lines[i];
                    const float x = r.x + alignOffset(align, r.w, n.w), top = r.y + static_cast<float>(i) * f.lh;
                    const float base = c.snapY(top + f.baseline);
                    for (uint32_t g = n.f0; g < n.f1; ++g)
                    {
                        const Frag& fr = l.frags[g];
                        if (!l.runs[fr.run].pill)
                            continue;
                        while (!l.runs[l.frags[g].run].to && g + 1 < n.f1)
                            ++g;
                        c.rrect(x + fr.x, base - f.baseline + f.glyphTop, l.frags[g].x + l.frags[g].w - fr.x, f.glyphH, 4.0f,
                                faded(col.codeBg, op));
                    }
                    if (some && sa <= n.b && sb >= n.a && (sb > sa || on))
                    {
                        const float x0 = sa > n.a ? penAt(l, f, n, sa) : 0.0f;
                        float x1 = sb < n.b ? penAt(l, f, n, sb) : n.w;
                        // A line end inside the selection shows as a little of the space after it.
                        if ((sb > n.b && n.next > n.b) || (on && l.text.empty() && l.table == nullptr))
                            x1 += f.space[0] * 0.75f;
                        if (x1 > x0)
                            c.rrect(x + x0, top, x1 - x0, f.lh, 0.0f, faded(active ? col.sel : col.selInactive, op));
                    }
                    for (uint32_t g = n.f0; g < n.f1; ++g)
                    {
                        const Frag& fr = l.frags[g];
                        const Run& run = l.runs[fr.run];
                        Col colour = run.link >= 0 ? faded(col.link, op) : ink;
                        TextStyle ts = f.ts[run.bits & 7];
                        if (run.hl != 0 && run.hl < palette.size())
                        {
                            const text::HighlightStyle& hs = palette[run.hl];
                            colour = faded(hs.resolve(theme), op);
                            ts.weight += hs.weight;
                        }
                        scratch.assign(l.text, fr.a, fr.b - fr.a);
                        c.text(scratch.c_str(), x + fr.tx, base - f.ascent[run.bits & 7], ts, colour);
                        if (run.strike)
                            c.rrect(x + fr.x, c.snapY(base - f.xHeight * 0.55f), fr.w, 1.0f, 0.0f, colour);
                    }
                }
            }

            // A list's marker, right-aligned before its text: a number, a bullet or a task's box.
            void paintMarker(Canvas& c, const Rect& r, const PaintInfo& info, const std::string& number, int depth, int task)
            {
                const Faces& f = facesFor(*info.style, 1.0f);
                const float op = info.opacity;
                const float base = c.snapY(r.y + f.baseline);
                const float gap = f.em * 0.55f;
                const Col ink = faded(col.ink52, op);
                if (task >= 0)
                {
                    const float s = std::round(std::clamp(f.em * 1.05f, 10.0f, 40.0f));
                    const float x = c.snapX(r.right() - gap - s), y = c.snapY(base - f.xHeight * 0.55f - s * 0.5f);
                    const bool on = task > 0;
                    c.rrect(x, y, s, s, s * 0.25f, on ? faded(col.accent, op) : Col{ 0, 0, 0, 0 }, on ? 0.0f : 1.0f,
                            faded(info.hovered ? col.ink52 : col.border, op));
                    if (on)
                    {
                        const Col mark = faded(col.onAccent, op);
                        const float t = std::max(1.25f, s * 0.12f);
                        c.segment(x + s * 0.26f, y + s * 0.52f, x + s * 0.43f, y + s * 0.70f, t, mark);
                        c.segment(x + s * 0.43f, y + s * 0.70f, x + s * 0.75f, y + s * 0.31f, t, mark);
                    }
                    return;
                }
                if (!number.empty())
                {
                    c.text(number.c_str(), r.right() - gap, base - f.ascent[0], f.ts[0], ink, Align::right);
                    return;
                }
                const float s = std::max(3.0f, f.em * 0.34f);
                const float cx = r.right() - gap - s * 0.5f, cy = base - f.xHeight * 0.5f;
                if (depth % 3 == 0)
                    c.disc(cx, cy, s * 0.5f, ink);
                else if (depth % 3 == 1)
                    c.disc(cx, cy, s * 0.5f, Col{ 0, 0, 0, 0 }, 1.0f, ink);
                else
                    c.rrect(cx - s * 0.45f, cy - s * 0.45f, s * 0.9f, s * 0.9f, 0.0f, ink);
            }
        };

        Ctl* findCtl(View& view, std::string_view id)
        {
            if (view.computedStyle(id) == nullptr)
                return nullptr;
            Ctl& c = view.state<Ctl>(id);
            return c.view != nullptr ? &c : nullptr;
        }

        // ---- building -----------------------------------------------------------------------------------------------

        // One build's walk over the document.
        class Builder
        {
        public:
            explicit Builder(Ctl& c) : c_(c) {}

            void entry(const text::MarkdownDocument::Entry& e, Element& root)
            {
                entry_ = &e;
                kept_ = &c_.kept[e.id];
                leaf_ = table_ = mark_ = 0;
                if (kept_->block != e.block)
                {
                    *kept_ = Kept{};
                    kept_->block = e.block;
                }
                indent_ = 0;
                lead_.clear();
                sep_ = Sep::blank;
                if (e.block->kind != Kind::definitions)
                    root.child(block(*e.block, 0).key(static_cast<int64_t>(e.id)));
            }

        private:
            Ctl& c_;
            const text::MarkdownDocument::Entry* entry_ = nullptr;
            Kept* kept_ = nullptr;
            size_t leaf_ = 0, table_ = 0, mark_ = 0; // the next ones of the entry
            size_t indent_ = 0;                      // in the text a copy gives
            std::string lead_;                       // markers waiting for their item's first leaf
            Sep    sep_ = Sep::blank;

            // The entry's next leaf; `make` fills a new one in.
            template <class Make>
            Leaf& leaf(Make&& make)
            {
                if (leaf_ == kept_->leaves.size())
                {
                    auto l = std::make_unique<Leaf>();
                    l->entry = entry_->id;
                    l->index = static_cast<uint32_t>(leaf_);
                    l->id = c_.id + "/" + std::to_string(entry_->id) + "." + std::to_string(leaf_);
                    l->lead = lead_.empty() ? std::string(indent_, ' ') : lead_;
                    l->sep = sep_;
                    make(*l);
                    kept_->leaves.push_back(std::move(l));
                }
                lead_.clear();
                sep_ = Sep::blank;
                return *kept_->leaves[leaf_++];
            }

            void show(Leaf& l)
            {
                l.flat = c_.flat.size();
                l.shown = c_.builds;
                c_.flat.push_back(&l);
            }

            // The canvas of a leaf, with its links' elements over it.
            Element shown(Leaf& l)
            {
                show(l);
                Ctl* c = &c_;
                Leaf* p = &l;
                Element e = canvas([c, p](Canvas& cv, const Rect& r, const PaintInfo& info) { c->paint(*p, cv, r, info); });
                e.id(l.id).type("mdtext").measure([c, p](float w, MeasureMode m) { return c->measure(*p, w, m); });
                e.role(A11yRole::staticText);
                if (l.text.size() <= kMaxA11yLabel)
                    e.label(l.text);
                else
                {
                    e.label(l.text.substr(0, stopFloor(l.text, kMaxA11yLabel)));
                    e.a11yValueFn([p] { return p->text; });
                }
                if (l.links.empty() || !c_.opt.onLink)
                    return e;
                c_.linked.push_back(p);
                Element box = div().relative().child(std::move(e));
                links(l, box);
                return box;
            }

            void links(Leaf& l, Element& box)
            {
                Rect at;
                const Faces& f = c_.ready(l, at);
                l.linkWidth = at.w;
                l.linkFaces = f.id;
                if (!(at.w > 0.0f))
                    return;                          // not laid out yet: the tick after the layout builds again
                int32_t link = -1;                   // the last one placed, and its line
                for (size_t i = 0; i < l.lines.size(); ++i)
                {
                    const Line& n = l.lines[i];
                    const float ax = c_.alignOffset(l, at.w, n.w);
                    for (uint32_t g = n.f0; g < n.f1;)
                    {
                        const int32_t k = l.runs[l.frags[g].run].link;
                        const float x0 = l.frags[g].x;
                        float x1 = x0;
                        for (; g < n.f1 && l.runs[l.frags[g].run].link == k; ++g)
                            x1 = l.frags[g].x + l.frags[g].w;
                        if (k < 0)
                            continue;
                        const LinkRef& ref = l.links[static_cast<size_t>(k)];
                        const bool first = k != link;
                        link = k;
                        const auto top = static_cast<float>(i) * f.lh;
                        Element e = div().type("mdlink").absolute().left(ax + x0).top(top + f.glyphTop).w(x1 - x0)
                                        .h(f.glyphH);
                        clickable(e, ref.link, ref.text, first);
                        if (first)
                            e.id(l.id + "/" + std::to_string(k));
                        box.child(std::move(e));
                    }
                }
            }

            // Makes e open a link. Only one element of a link takes the focus and is listed for assistive technologies.
            void clickable(Element& e, const std::shared_ptr<const text::MarkdownLink>& link, const std::string& title,
                           bool main)
            {
                Ctl* c = &c_;
                e.onClick([c, link](const ClickEvent& ev)
                {
                    ev.stopPropagation();
                    if (c->opt.onLink && (ev.keyboard || !c->selecting))
                        c->opt.onLink(link->url);
                });
                std::string tip;
                sanitizeLine(link->title.empty() ? link->url : link->title, tip);
                if (tip.size() > kMaxTooltip)
                    tip = tip.substr(0, stopFloor(tip, kMaxTooltip)) + "\xE2\x80\xA6";
                if (!tip.empty())
                    e.tooltip(std::move(tip));
                if (main)
                    e.focusable().role(A11yRole::button).label(title);
            }

            Element block(const MarkdownBlock& b, int depth)
            {
                switch (b.kind)
                {
                    case Kind::paragraph: return paragraph(b);
                    case Kind::heading: return heading(b);
                    case Kind::codeBlock: return code(b);
                    case Kind::htmlBlock:
                    {
                        Leaf& l = leaf([&](Leaf& n) { verbatim(n, b.text, c_.opt.fonts.mono); });
                        return div().type("mdhtml").child(shown(l));
                    }
                    case Kind::thematicBreak: return div().type("mdrule");
                    case Kind::quote:
                    {
                        Element e = div().type("mdquote");
                        for (const MarkdownBlock& k : b.children)
                            add(e, k, depth);
                        return e;
                    }
                    case Kind::list: return list(b, depth);
                    case Kind::table: return table(b);
                    case Kind::listItem:
                    case Kind::tableRow:
                    case Kind::tableCell:
                    case Kind::definitions: break;
                }
                return div();
            }

            void add(Element& to, const MarkdownBlock& b, int depth)
            {
                if (b.kind != Kind::definitions)
                    to.child(block(b, depth));
            }

            Element paragraph(const MarkdownBlock& b)
            {
                Leaf& l = leaf([&](Leaf& n) { LeafText(n, c_.opt.fonts.mono).inlines(b.inlines); });
                if (c_.opt.image && onlyImages(b.inlines))
                    if (std::optional<Element> e = images(b.inlines))
                        return std::move(*e);
                return div().type("mdparagraph").child(shown(l));
            }

            std::optional<Element> images(const std::vector<MarkdownInline>& v)
            {
                Element row = div().type("mdimages");
                bool any = false;
                std::shared_ptr<const text::MarkdownLink> link;
                for (size_t i = 0; i < v.size(); ++i)
                {
                    if (v[i].kind == IKind::link)
                        link = v[i].nest == Nest::enter ? v[i].link : nullptr;
                    if (v[i].kind != IKind::image || v[i].nest != Nest::enter)
                        continue;
                    const std::shared_ptr<const text::MarkdownLink> source = v[i].link;
                    const std::string alt = altOf(v, i);
                    std::optional<Element> e;
                    if (source != nullptr && !source->url.empty())
                        e = c_.opt.image(source->url, alt);
                    any = any || e.has_value();
                    Element picture = e.has_value() ? std::move(*e) : ui::text(alt);
                    if (link != nullptr && c_.opt.onLink)
                    {
                        Element a = div().type("mdlink").cls("image");
                        clickable(a, link, alt, true);
                        a.child(std::move(picture));
                        picture = std::move(a);
                    }
                    row.child(std::move(picture));
                }
                if (!any)
                    return std::nullopt;
                return row;
            }

            Element heading(const MarkdownBlock& b)
            {
                Leaf& l = leaf([&](Leaf& n)
                {
                    LeafText(n, c_.opt.fonts.mono).inlines(b.inlines);
                    n.level = std::clamp(b.level, 1, 6);
                });
                static constexpr const char* kLevels[] = { "h1", "h2", "h3", "h4", "h5", "h6" };
                return div().id(l.id + "h").type("mdheading").cls(kLevels[l.level - 1]).child(shown(l));
            }

            // Text as it stands, in the monospaced face.
            static void verbatim(Leaf& n, std::string_view text, uint16_t mono)
            {
                std::string s;
                sanitize(text, s);
                while (!s.empty() && s.back() == '\n')
                    s.pop_back();
                LeafText(n, mono).code(s, Run{});
            }

            Element code(const MarkdownBlock& b)
            {
                Leaf& l = leaf([&](Leaf& n)
                {
                    n.code = true;
                    const std::string language = languageOf(b.info);
                    std::shared_ptr<const text::Highlighter> h =
                        c_.opt.highlighter ? c_.opt.highlighter(language) : builtInHighlighter(language);
                    verbatim(n, b.text, c_.opt.fonts.mono);
                    if (h != nullptr)
                        highlight(n, *h, c_.opt.fonts.mono);
                });
                Element e = div().type("mdcode")
                                .child(div().cls("mdcode-scroll").flex().overflowXScroll()
                                           .child(shown(l).grow().shrink0()));
                if (c_.opt.copyButton)
                {
                    Ctl* c = &c_;
                    Leaf* p = &l;
                    const bool done = c_.copied == l.id;
                    e.child(div().type("mdcopy").when(done, [](Element& x) { x.cls("copied"); }).focusable()
                                .role(A11yRole::button).label("Copy code").child(done ? "Copied" : "Copy")
                                .onMouseDown([](const MouseEvent& m) { m.stopPropagation(); })
                                .onClick([c, p](const ClickEvent& ev)
                                {
                                    ev.stopPropagation();
                                    if (HostServices* host = c->view->host())
                                    {
                                        host->copyText(p->text);
                                        c->copied = p->id;
                                        c->copiedUntil = c->view->time() + kCopiedFor;
                                    }
                                }));
                }
                return e;
            }

            static void highlight(Leaf& n, const text::Highlighter& h, uint16_t mono)
            {
                const std::string s = std::move(n.text);
                n.text.clear();
                n.runs.clear();
                n.text.reserve(s.size());
                LeafText out(n, mono);
                std::vector<text::Span> spans;
                uint32_t state = 0;
                const Run plain;
                for (size_t a = 0;;)
                {
                    const size_t nl = std::min(s.find('\n', a), s.size());
                    const std::string_view line = std::string_view(s).substr(a, nl - a);
                    spans.clear();
                    state = h.line(line, state, spans);
                    size_t at = a;
                    for (const text::Span& sp : spans)
                    {
                        // Whatever it answers, spans are in order, inside the line and on code points.
                        const auto clamped = [&](int x)
                        { return stopFloor(s, a + std::min(line.size(), static_cast<size_t>(std::max(0, x)))); };
                        const size_t from = std::max(at, clamped(sp.start)), to = std::max(from, clamped(sp.end));
                        out.code(s.substr(at, from - at), plain);
                        Run r = plain;
                        r.hl = sp.style;
                        out.code(s.substr(from, to - from), r);
                        at = to;
                    }
                    out.code(s.substr(at, std::min(nl + 1, s.size()) - at), plain);
                    if (nl >= s.size())
                        break;
                    a = nl + 1;
                }
            }

            Element list(const MarkdownBlock& b, int depth)
            {
                Element e = div().type("mdlist").role(a11yrole::list);
                if (!b.tight)
                    e.cls("loose");
                std::string longest;                 // every marker is as wide as the last number
                if (b.ordered)
                    longest = std::to_string(int64_t{ b.level } + static_cast<int64_t>(b.children.size()) - 1) + ".";
                const size_t indent = indent_;
                int64_t number = b.level;
                for (const MarkdownBlock& item : b.children)
                {
                    std::string shownNumber = b.ordered ? std::to_string(number) + "." : std::string();
                    if (lead_.empty())
                        lead_.assign(indent, ' ');
                    const size_t from = lead_.size();
                    lead_ += b.ordered ? shownNumber + " " : "- ";
                    indent_ = lead_.size();
                    if (item.task >= 0)
                        lead_ += item.task > 0 ? "[x] " : "[ ] ";
                    if (&item != &b.children.front() && b.tight)
                        sep_ = Sep::line;
                    const size_t had = c_.flat.size();
                    Element body = div().cls("mditem-body");
                    for (const MarkdownBlock& k : item.children)
                    {
                        if (b.tight && &k != &item.children.front())
                            sep_ = Sep::line;
                        add(body, k, depth + 1);
                    }
                    if (c_.flat.size() == had)       // an item with no text: nothing carries its marker
                        lead_.resize(from);
                    if (lead_.find_first_not_of(' ') == std::string::npos)
                        lead_.clear();
                    Element marker = mark(std::move(shownNumber), depth, item, longest);
                    if (item.task >= 0)              // a box is announced with its item's text
                    {
                        const std::string& s = c_.flat.size() > had ? c_.flat[had]->text : lead_;
                        marker.label(s.substr(0, stopFloor(s, kMaxA11yLabel)));
                    }
                    e.child(div().type("mditem").role(A11yRole::listItem).child(std::move(marker)).child(std::move(body)));
                    ++number;
                }
                indent_ = indent;
                return e;
            }

            Element mark(std::string number, int depth, const MarkdownBlock& item, const std::string& longest)
            {
                Ctl* c = &c_;
                const int task = item.task;
                Element e = canvas([c, number = std::move(number), depth, task](Canvas& cv, const Rect& r, const PaintInfo& info)
                                   { c->paintMarker(cv, r, info, number, depth, task); });
                const std::string id = c_.id + "/" + std::to_string(entry_->id) + "m" + std::to_string(mark_++);
                e.id(id).type(task >= 0 ? "mdtask" : "mdmarker").shrink0();
                e.measure([c, id, longest](float, MeasureMode)
                {
                    const Style* s = c->view->computedStyle(id);
                    const Faces& f = c->facesFor(s != nullptr ? *s : Style{}, 1.0f);
                    float w = f.em * 1.6f;
                    if (!longest.empty())
                        w = std::max(w, text::width(atlas(), longest.c_str(), f.ts[0]) + f.em * 0.55f);
                    return Size{ std::ceil(w), f.lh };
                });
                if (task < 0)
                    return e;
                e.checked(task > 0).role(A11yRole::toggleButton);
                if (c_.opt.onTask)
                {
                    const size_t at = entry_->begin + item.taskAt;
                    e.cls("live").focusable().onMouseDown([](const MouseEvent& m) { m.stopPropagation(); });
                    e.onClick([c, at, task](const ClickEvent& ev)
                    {
                        ev.stopPropagation();
                        if (c->opt.onTask)
                            c->opt.onTask(at, task == 0);
                    });
                }
                else
                    e.a11yReadOnly();
                return e;
            }

            Element table(const MarkdownBlock& b)
            {
                if (table_ == kept_->tables.size())
                    kept_->tables.push_back(std::make_unique<Table>());
                Table* t = kept_->tables[table_++].get();
                Element rows = div().cls("mdtable-rows");
                const size_t columns = b.children.empty() ? 0 : b.children.front().children.size();
                size_t spare = kMaxEmptyCells;
                static const MarkdownBlock kEmpty{};
                for (size_t r = 0; r < b.children.size(); ++r)
                {
                    const MarkdownBlock& row = b.children[r];
                    Element line = div().type("mdrow").role(a11yrole::row);
                    if (row.header)
                        line.cls("header");
                    size_t cells = row.children.size();
                    if (cells < columns && columns - cells <= spare)
                    {
                        spare -= columns - cells;
                        cells = columns;
                    }
                    for (size_t k = 0; k < cells; ++k)
                    {
                        const MarkdownBlock& cell = k < row.children.size() ? row.children[k] : kEmpty;
                        if (k > 0)
                            sep_ = Sep::tab;
                        else if (r > 0)
                            sep_ = Sep::line;
                        Leaf& l = leaf([&](Leaf& n)
                        {
                            LeafText(n, c_.opt.fonts.mono).inlines(cell.inlines);
                            if (k > 0)
                                n.lead.clear();
                            n.column = static_cast<int>(k);
                            n.header = row.header;
                            n.table = t;
                            t->cells.push_back(&n);
                        });
                        Element box = div().type("mdcell").role(a11yrole::cell);
                        if (cell.aligned)
                            box.textAlign(cell.align);
                        box.child(shown(l));
                        line.child(std::move(box));
                    }
                    rows.child(std::move(line));
                }
                return div().type("mdtable").role(a11yrole::table).child(std::move(rows));
            }
        };
    }

    Element markdown(BuildContext& cx, std::string_view id, std::string_view source, MarkdownOptions options)
    {
        Ctl& ctl = cx.state<Ctl>(id);
        ctl.view = &cx.view();
        ctl.id.assign(id);
        if (ctl.opt.fonts.mono != options.fonts.mono)
            for (auto& [key, k] : ctl.kept)
                k.block = nullptr;                   // its leaves are made again
        ctl.opt = std::move(options);
        ctl.doc.update(source, ctl.opt.streaming);
        ++ctl.builds;

        const Tokens& t = cx.tokens();
        const auto colour = [&](const char* name, const char* other) { return t.color(t.has(name) ? name : other); };
        ctl.col = { colour("link", "accent"), colour("codeBg", "surface"), t.color("border"), t.color("ink52"),
                    t.color("ink100"), t.color("accent"), t.color("onAccent"), t.color("selection"),
                    t.color("selectionInactive") };
        ctl.palette = codeEditorPalette(t);
        ctl.theme = cx.theme();
        for (const auto& [name, field] : { std::pair{ "ink100", &Theme::ink100 }, std::pair{ "ink70", &Theme::ink70 },
                                           std::pair{ "ink52", &Theme::ink52 }, std::pair{ "ink32", &Theme::ink32 },
                                           std::pair{ "accent", &Theme::accent }, std::pair{ "signal", &Theme::signal } })
            ctl.theme.*field = t.color(name, ctl.theme.*field);
        const std::string_view focus = cx.view().focusedId();
        ctl.active = focus.substr(0, id.size()) == id && (focus.size() == id.size() || focus[id.size()] == '/');

        Ctl* c = &ctl;
        Element e = div().id(id).type("markdown").tabIndex(-1);
        // Blocks that are gone or were changed. The tree on screen still points at their leaves, so they are kept until
        // the next build (of another tick: a tree that uses the id twice is wrong, but no reason to crash).
        if (ctl.retiredAt != cx.time())
            ctl.retired.clear();
        ctl.retiredAt = cx.time();
        const auto& blocks = ctl.doc.blocks();
        for (const auto& entry : blocks)
            if (const auto it = ctl.kept.find(entry.id); it != ctl.kept.end() && it->second.block == entry.block)
                it->second.build = ctl.builds;
        for (auto it = ctl.kept.begin(); it != ctl.kept.end();)
        {
            const auto next = std::next(it);
            if (it->second.build != ctl.builds)
            {
                ctl.retired.push_back(std::move(it->second));
                ctl.kept.erase(it);
            }
            it = next;
        }
        ctl.flat.clear();
        ctl.linked.clear();
        Builder b(ctl);
        for (const auto& entry : blocks)
            b.entry(entry, e);
        ctl.resolve();

        e.onMouseDown([c](const MouseEvent& m) { c->press(m); });
        e.onDrag([c](const DragEvent& d) { c->drag(d); });
        e.onDragEnd([c] { c->dragging = c->autoScroll = false; });
        e.onMouseUp([c] { c->dragging = c->autoScroll = false; });
        e.onKeyDown([c](const KeyboardEvent& k)
        {
            if (c->key(k))
            {
                k.preventDefault();
                k.stopPropagation();
            }
        });
        e.onFocus([] {});                            // a handler that runs rebuilds: the selection's colour
        e.onBlur([c] { c->dragging = c->autoScroll = false; });
        e.onTick([c](const TickEvent& tick) { c->tick(tick); });
        return e;
    }

    const text::MarkdownDocument* markdownDocument(View& view, std::string_view id)
    {
        const Ctl* c = findCtl(view, id);
        return c != nullptr ? &c->doc : nullptr;
    }

    std::string markdownSelection(View& view, std::string_view id)
    {
        const Ctl* c = findCtl(view, id);
        return c != nullptr ? c->selection() : std::string();
    }

    void markdownSelectAll(View& view, std::string_view id)
    {
        if (Ctl* c = findCtl(view, id))
        {
            c->selectAll();
            view.invalidate();
        }
    }

    void markdownClearSelection(View& view, std::string_view id)
    {
        if (Ctl* c = findCtl(view, id))
        {
            c->clear();
            view.invalidate();
        }
    }

    std::vector<MarkdownTextInfo> markdownText(View& view, std::string_view id)
    {
        std::vector<MarkdownTextInfo> out;
        if (Ctl* c = findCtl(view, id))
            for (Leaf* l : c->flat)
            {
                MarkdownTextInfo i;
                i.text = l->text;
                c->ready(*l, i.bounds);
                for (const Line& n : l->lines)
                    i.lines.push_back(l->text.substr(n.a, n.b - n.a));
                out.push_back(std::move(i));
            }
        return out;
    }

    uint64_t markdownLayouts(View& view, std::string_view id)
    {
        const Ctl* c = findCtl(view, id);
        return c != nullptr ? c->layouts : 0;
    }

    void registerMarkdownStyles(StyleSheet& d)       // called by registerComponentStyles()
    {
        const auto codeBg = [](const Tokens& t) { return t.color(t.has("codeBg") ? "codeBg" : "surface"); };
        const auto link = [](const Tokens& t) { return t.color(t.has("link") ? "link" : "accent"); };
        d.rule("markdown", [](Style& st, const Tokens& t)
        { st.flex().flexCol().gap(12).minW(0).lineHeight(1.5f).textColor(t.color("ink100")); });
        d.rule("markdown:focus-visible").outlineNone();
        d.rule("mdtext").cursor(Cursor::text).minW(0);
        d.rule("mdheading").bold().lineHeight(1.25f).mt(8);
        d.rule("mdheading:first-child").mt(0);
        d.rule("mdheading.h1, mdheading.h2", [](Style& st, const Tokens& t) { st.pb(6).borderB(1.0f, t.color("ink16")); });
        d.rule("mdheading.h6", [](Style& st, const Tokens& t) { st.textColor(t.color("ink70")); });
        d.rule("mdquote", [](Style& st, const Tokens& t)
        { st.flex().flexCol().gap(12).pl(14).borderL(3.0f, t.color("border")).textColor(t.color("ink70")); });
        d.rule("mdlist").flex().flexCol().gap(4);
        d.rule("mdlist.loose").gap(10);
        d.rule("mditem").flex().itemsStart();
        d.rule(".mditem-body").flex().flexCol().flex1().minW(0).gap(4);
        d.rule("mdlist.loose > mditem > .mditem-body").gap(10);
        d.rule("mdtask.live").cursor(Cursor::pointingHand);
        d.rule("mdtask:focus-visible").outlineOffset(-1).rounded(4);
        d.rule("mdcode", [codeBg](Style& st, const Tokens& t)
        { st.relative().rounded(t.number("radius", 6.0f)).bg(codeBg(t)).border(1.0f, t.color("ink16")); });
        d.rule(".mdcode-scroll").px(12).py(10);
        d.rule("mdhtml", [](Style& st, const Tokens& t) { st.textColor(t.color("ink52")); });
        d.rule("mdcopy", [](Style& st, const Tokens& t)
        {
            st.absolute().top(6).right(6).px(8).py(3).rounded(4).bg(t.color("surfaceActive")).textColor(t.color("ink70"))
                .textSize(11).lineHeightNormal().cursor(Cursor::pointingHand).opacity(0.0f).transition(0.12f);
        });
        d.rule("mdcode:hover mdcopy, mdcopy:focus-visible, mdcopy.copied").opacity(1.0f);
        d.rule("mdcopy:hover", [](Style& st, const Tokens& t) { st.textColor(t.color("ink100")); });
        d.rule("mdtable").flex().overflowXScroll();
        d.rule(".mdtable-rows").flex().flexCol().minW(0);
        d.rule("mdrow").flex().itemsStretch();
        d.rule("mdcell", [](Style& st, const Tokens& t) { st.px(10).py(6).shrink().borderB(1.0f, t.color("ink16")); });
        d.rule("mdrow.header mdcell", [](Style& st, const Tokens& t) { st.bold().borderB(1.0f, t.color("border")); });
        d.rule("mdrule", [](Style& st, const Tokens& t) { st.h(1).shrink0().my(6).bg(t.color("border")); });
        d.rule("mdlink", [link](Style& st, const Tokens& t)
        { st.cursor(Cursor::pointingHand).borderB(1.0f, fade(link(t), 0.35f)).rounded(2); });
        d.rule("mdlink:hover", [link](Style& st, const Tokens& t) { st.borderColorB(link(t)); });
        d.rule("mdlink.image").borderB(0.0f);
        d.rule("mdimages").flex().flexWrap().itemsCenter().gap(6);
    }
}

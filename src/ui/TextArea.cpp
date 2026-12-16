// TEXTAREA: ui::textArea, a multi-line text field for prose (include/funkgui/ui/TextArea.h).
//
// One canvas() leaf: its measure function answers layout from the wrapped layout, its paint callback draws the visible
// lines, the selection, the composition, the caret and the scrollbars, and its handlers edit the document. State per
// element id (cx.state<Ctl>), per document key inside it (Doc). Only the public API of the View is used (no private
// header of src/ui): bounds, computedStyle, state, time, onTick, requestFrame, host.
//
// The UTF-8 stepping, caret stops, word classes and the paste filter are TextUtil.h's (shared with the other text
// components); the derived colour tokens are still copied from src/ui/ComponentStyles.cpp (below, named where they are).

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>
#include <funkgui/ui/Color.h>
#include <funkgui/ui/StyleSheet.h>
#include <funkgui/ui/TextArea.h>
#include <funkgui/widgets/Scroll.h>

#include "TextUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    namespace
    {
        using namespace textutil;

        bool blankByte(char c) noexcept { return c == ' ' || c == '\t' || c == '\n'; }

        Col faded(Col c, float opacity) noexcept
        {
            return opacity >= 1.0f ? c : fade(c, opacity > 0.0f ? opacity : 0.0f);
        }

        const FontAtlasSdf& atlas() { return FontService::get().atlas(); }

        // ---- the wrapped layout ---------------------------------------------------------------------------------

        struct LayoutKey
        {
            float     width = -1.0f;                 // the content width (0 with wrap off: no width dependence)
            TextStyle ts{};
            int       tabSize = 4;
            bool      wrap = true;
            uint64_t  fonts = 0;                     // fonts::generation(): fallbacks set, a face unloaded (F4)

            // Widths within 1 px are one: layout's pixel snapping must not make measure and paint disagree.
            bool sameAs(const LayoutKey& o) const noexcept
            {
                return std::fabs(width - o.width) < 1.0f && ts.px == o.ts.px && ts.tracking == o.ts.tracking
                    && ts.weight == o.ts.weight && ts.tabular == o.ts.tabular && ts.font == o.ts.font
                    && tabSize == o.tabSize && wrap == o.wrap && fonts == o.fonts;
            }
        };

        struct VLine
        {
            uint32_t off = 0, len = 0;               // bytes from the paragraph's start; len includes the hanging
                                                     // blanks at its end (never the '\n')
            float    w = 0.0f;                       // its width without them
        };

        struct Para
        {
            uint32_t start = 0, len = 0;             // bytes (len without the '\n')
            uint32_t firstLine = 0, lines = 1;
        };

        // A code-point boundary of a line: its byte offset from the line's start and the pen there.
        struct Stop
        {
            uint32_t at = 0;
            float    x = 0.0f;
            bool     stop = true;                    // a caret stop
        };

        // FIX-TEXT (REVIEW-E F8): a line at least this long keeps its stops between calls (a long line without
        // wrapping: one measure per edit, not one per caret move, frame and question), and is painted from its
        // visible part only. Shorter lines are measured each time, as before.
        constexpr size_t kLongLine = 256;            // bytes
        constexpr size_t kKeptLines = 4;

        struct KeptStops
        {
            size_t line = std::numeric_limits<size_t>::max();
            size_t a = 0, b = 0;                     // the line's bytes when measured
            float  w = 0.0f;
            uint64_t use = 0;
            std::vector<Stop> st;
        };

        // The pen at offset `at` (from the line's start) of a line's stops: the last stop at or before it.
        float xIn(const std::vector<Stop>& st, size_t at)
        {
            const auto it = std::upper_bound(st.begin(), st.end(), at,
                                             [](size_t v, const Stop& s) { return v < s.at; });
            return it == st.begin() ? 0.0f : std::prev(it)->x;
        }

        class TextLayout
        {
        public:
            LayoutKey key{};
            bool valid = false;
            std::vector<Para>  paras;
            std::vector<VLine> lines;
            uint64_t fullLayouts = 0, parasWrapped = 0;

            bool matches(const LayoutKey& k) const noexcept { return valid && key.sameAs(k); }

            void release()
            {
                valid = false;
                std::vector<KeptStops>().swap(kept_);
                std::vector<Para>().swap(paras);
                std::vector<VLine>().swap(lines);
                std::vector<uint32_t>().swap(cps_);
                std::vector<uint32_t>().swap(offs_);
                std::vector<float>().swap(adv_);
                std::vector<float>().swap(xs_);
                std::vector<Para>().swap(newParas_);
                std::vector<VLine>().swap(newLines_);
                std::string().swap(seg_);
            }

            void build(const std::string& text, const LayoutKey& k)
            {
                key = k;
                valid = true;
                ++fullLayouts;
                kept_.clear();
                paras.clear();
                lines.clear();
                maxW_ = 0.0f;
                maxDirty_ = false;
                tab_ = tabStop();
                size_t at = 0;
                for (;;)
                {
                    const size_t nl = text.find('\n', at);
                    const size_t end = nl == std::string::npos ? text.size() : nl;
                    Para p;
                    p.start = static_cast<uint32_t>(at);
                    p.len = static_cast<uint32_t>(end - at);
                    p.firstLine = static_cast<uint32_t>(lines.size());
                    wrapPara(text, p, lines);
                    paras.push_back(p);
                    if (nl == std::string::npos)
                        break;
                    at = nl + 1;
                }
            }

            // Bytes [from, oldTo) of the text were replaced and are now [from, newTo): re-wraps the paragraphs the
            // edit touched and moves the ones after it.
            // FIX-TEXT (REVIEW-E F1): a range that does not describe this text and this layout drops the layout (the
            // next question lays it out whole) rather than reading outside the text.
            void edit(const std::string& text, size_t from, size_t oldTo, size_t newTo)
            {
                if (!valid)
                    return;
                const size_t oldSize = paras.empty() ? 0 : size_t{ paras.back().start } + paras.back().len;
                if (paras.empty() || from > oldTo || oldTo > oldSize || from > newTo || newTo > text.size()
                    || text.size() != oldSize - (oldTo - from) + (newTo - from))
                {
                    valid = false;
                    kept_.clear();
                    return;
                }
                tab_ = tabStop();
                const size_t p0 = paraAt(from);
                const size_t p1 = paraAt(oldTo);
                const int64_t delta = static_cast<int64_t>(newTo) - static_cast<int64_t>(oldTo);
                const size_t regionStart = paras[p0].start;
                const size_t regionEnd =
                    static_cast<size_t>(static_cast<int64_t>(paras[p1].start) + paras[p1].len + delta);
                const uint32_t l0 = paras[p0].firstLine;
                const uint32_t l1 = paras[p1].firstLine + paras[p1].lines;
                for (uint32_t l = l0; l < l1 && !maxDirty_; ++l)
                    if (lines[l].w >= maxW_)
                        maxDirty_ = true;            // the widest line may have gone
                newParas_.clear();
                newLines_.clear();
                size_t at = regionStart;
                for (;;)
                {
                    const size_t nl = text.find('\n', at);
                    const size_t end = nl == std::string::npos || nl > regionEnd ? regionEnd : nl;
                    Para p;
                    p.start = static_cast<uint32_t>(at);
                    p.len = static_cast<uint32_t>(end - at);
                    p.firstLine = static_cast<uint32_t>(l0 + newLines_.size());
                    wrapPara(text, p, newLines_);
                    newParas_.push_back(p);
                    if (end >= regionEnd)
                        break;
                    at = end + 1;
                }
                const int64_t dLines = static_cast<int64_t>(newLines_.size()) - static_cast<int64_t>(l1 - l0);
                lines.erase(lines.begin() + l0, lines.begin() + l1);
                lines.insert(lines.begin() + l0, newLines_.begin(), newLines_.end());
                const auto pb = paras.begin() + static_cast<std::ptrdiff_t>(p0);
                paras.erase(pb, pb + static_cast<std::ptrdiff_t>(p1 - p0 + 1));
                paras.insert(paras.begin() + static_cast<std::ptrdiff_t>(p0), newParas_.begin(), newParas_.end());
                for (size_t q = p0 + newParas_.size(); q < paras.size(); ++q)
                {
                    paras[q].start = static_cast<uint32_t>(static_cast<int64_t>(paras[q].start) + delta);
                    paras[q].firstLine = static_cast<uint32_t>(static_cast<int64_t>(paras[q].firstLine) + dLines);
                }
                // kept stops: the edited lines' go, the later lines' move (their bytes did not change)
                for (KeptStops& k : kept_)
                {
                    if (k.line == std::numeric_limits<size_t>::max() || k.line < l0)
                        continue;
                    if (k.line < l1)
                        k.line = std::numeric_limits<size_t>::max();
                    else
                    {
                        k.line = static_cast<size_t>(static_cast<int64_t>(k.line) + dLines);
                        k.a = static_cast<size_t>(static_cast<int64_t>(k.a) + delta);
                        k.b = static_cast<size_t>(static_cast<int64_t>(k.b) + delta);
                    }
                }
            }

            // The stops of visual line `line` (bytes [a, b) of text, as range() gives them) and its width: a long
            // line's kept (F8), a short one's measured into `scratch`. The reference is valid until the next call.
            const std::vector<Stop>& lineStops(const std::string& text, size_t line, size_t a, size_t b, float& w,
                                               std::vector<Stop>& scratch)
            {
                if (b - a < kLongLine)
                {
                    w = stops(text, a, b, scratch);
                    return scratch;
                }
                if (kept_.capacity() < kKeptLines)
                    kept_.reserve(kKeptLines);   // no reallocation: a reference handed out stays put
                for (KeptStops& k : kept_)
                    if (k.line == line && k.a == a && k.b == b)
                    {
                        k.use = ++keptClock_;
                        w = k.w;
                        return k.st;
                    }
                KeptStops* slot = nullptr;
                if (kept_.size() < kKeptLines)
                    slot = &kept_.emplace_back();
                else
                {
                    slot = &kept_[0];
                    for (KeptStops& k : kept_)
                        if (k.use < slot->use)
                            slot = &k;
                }
                slot->line = line;
                slot->a = a;
                slot->b = b;
                slot->use = ++keptClock_;
                slot->w = stops(text, a, b, slot->st);
                w = slot->w;
                return slot->st;
            }

            float maxWidth()
            {
                if (maxDirty_)
                {
                    maxW_ = 0.0f;
                    for (const VLine& l : lines)
                        maxW_ = std::max(maxW_, l.w);
                    maxDirty_ = false;
                }
                return maxW_;
            }

            size_t paraAt(size_t byte) const noexcept
            {
                size_t lo = 0, hi = paras.size();
                while (hi - lo > 1)
                {
                    const size_t mid = (lo + hi) / 2;
                    if (paras[mid].start <= byte)
                        lo = mid;
                    else
                        hi = mid;
                }
                return lo;
            }

            size_t paraOfLine(size_t line) const noexcept
            {
                size_t lo = 0, hi = paras.size();
                while (hi - lo > 1)
                {
                    const size_t mid = (lo + hi) / 2;
                    if (paras[mid].firstLine <= line)
                        lo = mid;
                    else
                        hi = mid;
                }
                return lo;
            }

            // The visual line that shows offset `byte`; upstream: at a soft-wrap boundary, the line above.
            size_t lineAt(size_t byte, bool upstream) const noexcept
            {
                const Para& p = paras[paraAt(byte)];
                const uint32_t rel = static_cast<uint32_t>(std::min<size_t>(byte - p.start, p.len));
                size_t lo = 0, hi = p.lines;         // the last line whose off <= rel (binary: long paragraphs)
                while (hi - lo > 1)
                {
                    const size_t mid = (lo + hi) / 2;
                    if (lines[p.firstLine + mid].off <= rel)
                        lo = mid;
                    else
                        hi = mid;
                }
                if (upstream && lo > 0 && lines[p.firstLine + lo].off == rel)
                    --lo;
                return p.firstLine + lo;
            }

            // A line's bytes [from, to) and whether a soft wrap ends it.
            void range(size_t line, size_t& from, size_t& to, bool& soft) const noexcept
            {
                const Para& p = paras[paraOfLine(line)];
                const VLine& v = lines[line];
                from = static_cast<size_t>(p.start) + v.off;
                to = from + v.len;
                soft = line + 1 < static_cast<size_t>(p.firstLine) + p.lines;
            }

            // The boundaries of bytes [from, to) of s set as one line (tabs to their stops from its start), the end
            // included, into out; returns the line's width without its trailing blanks.
            // (Offsets in out are from `from`.)
            float stops(const std::string& s, size_t from, size_t to, std::vector<Stop>& out)
            {
                out.clear();
                to = std::min(to, s.size());
                from = std::min(from, to);
                const float tab = tabStop();
                const float tr = key.ts.tracking;
                float x = 0.0f, vis = 0.0f;
                size_t i = from;
                out.push_back({ 0u, 0.0f, true });
                while (i < to)
                {
                    if (s[i] == '\t')
                    {
                        x = (std::floor(x / tab + 1e-4f) + 1.0f) * tab;
                        ++i;
                        out.push_back({ static_cast<uint32_t>(i - from), x, isStop(s, i) });
                        continue;
                    }
                    size_t j = i;
                    while (j < to && s[j] != '\t')
                        ++j;
                    seg_.assign(s, i, j - i);
                    xs_.resize(cpCount(seg_) + 1);
                    const size_t got =
                        funkgui::text::positions(atlas(), seg_.c_str(), key.ts, xs_.data(), xs_.size());
                    size_t b = 0, k = 0;
                    float pen = 0.0f;
                    while (b < seg_.size())
                    {
                        const char c0 = seg_[b];
                        b = nextCp(seg_, b);
                        if (k < got)
                            pen = xs_[k];
                        ++k;
                        if (c0 != ' ')
                            vis = x + pen - tr;
                        out.push_back({ static_cast<uint32_t>(i + b - from), x + pen, isStop(s, i + b) });
                    }
                    x += pen;
                    i = j;
                }
                return std::max(0.0f, vis);
            }

            float tabStop() const
            {
                const float sp = funkgui::text::width(atlas(), " ", key.ts) + key.ts.tracking;
                return std::max(1.0f, sp * static_cast<float>(std::max(1, key.tabSize)));
            }

        private:
            // Wraps paragraph p of text (sets p.lines) and appends its lines: greedy, breaking after a run of blanks
            // (which hangs at the line's end), a word wider than the line before the first stop that does not fit.
            void wrapPara(const std::string& text, Para& p, std::vector<VLine>& out)
            {
                ++parasWrapped;
                const size_t first = out.size();
                const char* s = text.data() + p.start;
                const size_t len = p.len;
                const float W = key.width;
                const float tr = key.ts.tracking;
                if (len == 0)
                {
                    out.push_back({ 0, 0, 0.0f });
                    p.lines = 1;
                    return;
                }
                cps_.clear();
                offs_.clear();
                adv_.clear();
                size_t i = 0;
                while (i < len)
                {
                    if (s[i] == '\t')
                    {
                        cps_.push_back('\t');
                        offs_.push_back(static_cast<uint32_t>(i));
                        adv_.push_back(0.0f);
                        ++i;
                        continue;
                    }
                    size_t j = i;
                    while (j < len && s[j] != '\t')
                        ++j;
                    seg_.assign(s + i, j - i);
                    xs_.resize(cpCount(seg_) + 1);
                    const size_t got =
                        funkgui::text::positions(atlas(), seg_.c_str(), key.ts, xs_.data(), xs_.size());
                    size_t b = 0, k = 0;
                    float prev = 0.0f;
                    while (b < seg_.size())
                    {
                        const char* q = seg_.data() + b;
                        cps_.push_back(funkgui::text::decodeUtf8(q));
                        offs_.push_back(static_cast<uint32_t>(i + b));
                        const float pen = k < got ? xs_[k] : prev;
                        adv_.push_back(pen - prev);
                        prev = pen;
                        ++k;
                        b = nextCp(seg_, b);
                    }
                    i = j;
                }
                const size_t n = cps_.size();
                const auto blank = [this](size_t k) { return cps_[k] == ' ' || cps_[k] == '\t'; };
                const auto stopAt = [this, n](size_t k)
                {
                    if (k == 0 || k >= n)
                        return true;
                    if (extending(cps_[k]))
                        return false;
                    return cps_[k - 1] != 0x200D;
                };
                const auto advance = [this](float x, size_t k)
                {
                    return cps_[k] == '\t' ? (std::floor(x / tab_ + 1e-4f) + 1.0f) * tab_ : x + adv_[k];
                };
                const auto emit = [&](size_t a, size_t b, float w)
                {
                    VLine v;
                    v.off = offs_[a];
                    v.len = (b < n ? offs_[b] : static_cast<uint32_t>(len)) - offs_[a];
                    v.w = std::max(0.0f, w);
                    out.push_back(v);
                    if (v.w > maxW_)
                        maxW_ = v.w;
                };
                const auto widthOf = [&](size_t a, size_t b)
                {
                    float x = 0.0f, vis = 0.0f;
                    for (size_t k = a; k < b; ++k)
                    {
                        x = advance(x, k);
                        if (!blank(k))
                            vis = x - tr;
                    }
                    return vis;
                };
                const bool wraps = key.wrap && W > 0.0f;

                size_t lineStart = 0;
                size_t brk = 0;                      // the latest break opportunity on this line (0: none)
                float brkW = 0.0f;                   // the line's width if broken there
                float x = 0.0f, vis = 0.0f;
                for (size_t k = 0; k < n; ++k)
                {
                    if (blank(k))
                    {
                        x = advance(x, k);
                        continue;
                    }
                    if (k > lineStart && blank(k - 1))
                    {
                        brk = k;
                        brkW = vis;
                    }
                    if (wraps && k > lineStart && advance(x, k) - tr > W)
                    {
                        size_t at = brk;
                        float w = brkW;
                        if (at <= lineStart)
                        {
                            at = k;
                            while (at > lineStart && !stopAt(at))
                                --at;
                            w = widthOf(lineStart, at);
                        }
                        // at least one stop per line; a word still too wide breaks again before k's stop
                        while (at > lineStart)
                        {
                            emit(lineStart, at, w);
                            lineStart = at;
                            brk = 0;
                            x = 0.0f;
                            vis = 0.0f;
                            for (size_t q = at; q < k; ++q)
                            {
                                x = advance(x, q);
                                if (!blank(q))
                                    vis = x - tr;
                            }
                            if (!(advance(x, k) - tr > W))
                                break;
                            at = k;
                            while (at > lineStart && !stopAt(at))
                                --at;
                            w = widthOf(lineStart, at);
                        }
                    }
                    x = advance(x, k);
                    vis = x - tr;
                }
                emit(lineStart, n, widthOf(lineStart, n));
                p.lines = static_cast<uint32_t>(out.size() - first);
            }

            std::vector<uint32_t> cps_, offs_;
            std::vector<float> adv_, xs_;
            std::string seg_;
            std::vector<Para> newParas_;
            std::vector<VLine> newLines_;
            std::vector<KeptStops> kept_;
            uint64_t keptClock_ = 0;
            float tab_ = 1.0f;
            float maxW_ = 0.0f;
            bool maxDirty_ = false;
        };

        // ---- undo -----------------------------------------------------------------------------------------------

        enum class EditKind : uint8_t { none, typing, back, fwd, other };

        constexpr size_t kStepOverhead = 48;         // bytes a step counts beside its strings

        struct Step
        {
            size_t at = 0;
            std::string removed, inserted;
            size_t caretBefore = 0, anchorBefore = 0;
            size_t bytes() const noexcept { return removed.size() + inserted.size() + kStepOverhead; }
        };

        // ---- a document's state -----------------------------------------------------------------------------------

        struct Doc
        {
            std::string key;
            std::string text;                        // what the field shows and reported last
            std::string raw;                         // the value adopted, when the filter changed it
            bool   hasRaw = false;
            size_t cps = 0;                          // code points in text
            size_t caret = 0, anchor = 0;
            bool   upstream = false;
            float  goalX = -1.0f;
            float  scrollX = 0.0f, scrollY = 0.0f;
            std::string comp;
            int    compCursor = -1;
            double blinkOrigin = 0.0;
            std::deque<Step> undo;
            std::vector<Step> redo;
            size_t undoBytes = 0;
            EditKind last = EditKind::none;
            TextLayout lay;
            uint64_t lastUse = 0;
            bool   reveal = false;
            // a press in progress
            bool   dragging = false, barDrag = false, barVertical = true, autoScroll = false;
            int    gran = 0;                         // 0 code points, 1 words, 2 paragraphs
            size_t gA = 0, gB = 0;                   // the word or paragraph the press selected
            float  barGrab = 0.0f;
            Point  dragPoint{};
            double autoTime = -1.0;
            // paint and hit-test scratch (reused: no allocation per frame at rest)
            std::vector<Stop> stops;
            std::string scratch, scratch2;
        };

        struct Colors
        {
            Col caret{}, sel{}, selInactive{}, placeholder{}, bar{}, barHot{};
        };

        // The geometry of the field in view px for a computed style.
        struct Geo
        {
            bool      ok = false;
            Rect      content{}, padBox{};
            TextStyle ts{};
            float     lh = 0.0f, ascent = 0.0f, descent = 0.0f;
            Align     align = Align::left;
        };

        // The derived tokens (border, borderHover, inputBg) are ui::componentTokens' (Components.h): the View's
        // merged tokens, which the rules are given, already hold them.

        // The default rules. registerComponentStyles() (ComponentStyles.cpp) adds them with the other components'
        // through registerTextAreaStyles() below, when the first View is made: never from inside a build(), where a
        // sheet refuses new rules (StyleSheet.h).
        void addStyles(StyleSheet& d)
        {
            d.rule("textarea", [](Style& st, const Tokens& t)
            {
                st.p(8).minW(160).shrink0().rounded(t.number("radius", 6.0f)).bg(t.color("inputBg"))
                    .border(1.0f, t.color("border")).textColor(t.color("ink100")).transition(0.12f);
            });
            d.rule("textarea:hover", [](Style& st, const Tokens& t) { st.borderColor(t.color("borderHover")); });
            d.rule("textarea:focus", [](Style& st, const Tokens& t) { st.borderColor(t.color("accent")); });
            d.rule("textarea:focus-visible").outlineNone();
            d.rule("textarea:disabled").opacity(0.45f);
        }

        // ---- the controller: one per element id, kept in cx.state ---------------------------------------------------

        struct Ctl
        {
            std::vector<std::unique_ptr<Doc>> docs;
            Doc*     cur = nullptr;
            uint64_t clock = 0;
            // refreshed by every build (the handlers of a tree run before the next build)
            View*    view = nullptr;
            std::string id;
            TextAreaOptions opt;
            std::function<void(const std::string&)> onChange;
            Colors   col;

            Doc& doc() { return *cur; }

            // ---- documents --------------------------------------------------------------------------------------

            void select(std::string_view value)
            {
                Doc* d = nullptr;
                for (auto& p : docs)
                    if (p->key == opt.documentKey)
                        d = p.get();
                if (d == nullptr)
                {
                    const size_t keep = static_cast<size_t>(std::max(1, opt.keepDocuments));
                    while (docs.size() >= keep)
                    {
                        size_t lru = 0;
                        for (size_t i = 1; i < docs.size(); ++i)
                            if (docs[i]->lastUse < docs[lru]->lastUse)
                                lru = i;
                        if (docs[lru].get() == cur)
                            cur = nullptr;
                        docs.erase(docs.begin() + static_cast<std::ptrdiff_t>(lru));
                    }
                    docs.push_back(std::make_unique<Doc>());
                    d = docs.back().get();
                    d->key = opt.documentKey;
                    adopt(*d, value);
                }
                else if (value != std::string_view(d->hasRaw ? d->raw : d->text))
                    adopt(*d, value);
                if (cur != d)
                {
                    if (cur != nullptr)
                    {
                        cur->lay.release();          // a document not shown keeps no layout
                        cur->comp.clear();
                        cur->dragging = cur->barDrag = cur->autoScroll = false;
                    }
                    cur = d;                         // its own scroll and caret, as it was left
                }
                d->lastUse = ++clock;
            }

            // A new document: no undo step, undo and redo cleared, the selection clamped, a press in progress ended.
            // FIX-TEXT (REVIEW-E F10): the layout re-wraps only the paragraphs between the common prefix and suffix
            // of the old text and the new one (an edit in the other window of the same document costs this one about
            // what the edit cost there).
            static void adopt(Doc& d, std::string_view value)
            {
                std::string fresh;
                d.hasRaw = sanitize(value, fresh);
                if (d.hasRaw)
                    d.raw.assign(value);
                else
                    std::string().swap(d.raw);
                const size_t a = d.text.size(), b = fresh.size(), lim = std::min(a, b);
                const size_t pre = static_cast<size_t>(
                    std::mismatch(d.text.begin(), d.text.begin() + static_cast<std::ptrdiff_t>(lim), fresh.begin()).first
                    - d.text.begin());
                size_t suf = 0;
                while (suf < lim - pre && d.text[a - 1 - suf] == fresh[b - 1 - suf])
                    ++suf;
                d.lay.edit(fresh, pre, a - suf, b - suf);
                d.text.swap(fresh);
                d.cps = cpCount(d.text);
                d.undo.clear();
                d.redo.clear();
                d.undoBytes = 0;
                d.last = EditKind::none;
                d.caret = stopFloor(d.text, d.caret);
                d.anchor = stopFloor(d.text, d.anchor);
                d.upstream = false;
                d.goalX = -1.0f;
                d.comp.clear();
                endPress(d);
            }

            // FIX-TEXT (REVIEW-E F1): the text changed under a press (an edit, an undo, a new value): the word or
            // paragraph it selected no longer describes the text, so the press ends (a drag selects again after the
            // next press). A scrollbar drag goes on: it holds no offset.
            static void endPress(Doc& d)
            {
                d.dragging = false;
                d.autoScroll = false;
                d.gran = 0;
                d.gA = d.gB = 0;
            }

            // FIX-TEXT (F1): every stored offset back on a code-point boundary inside the text (a no-op when the
            // edits kept them there, as they do): run before an event's handler uses them.
            static void checkOffsets(Doc& d)
            {
                d.caret = boundary(d.text, d.caret);
                d.anchor = boundary(d.text, d.anchor);
                d.gA = boundary(d.text, d.gA);
                d.gB = boundary(d.text, d.gB);
                if (d.caret == 0)
                    d.upstream = false;
            }

            // ---- geometry -------------------------------------------------------------------------------------

            LayoutKey keyFor(const TextStyle& ts, float width) const
            {
                LayoutKey k;
                k.ts = ts;
                k.tabSize = std::max(1, opt.tabSize);
                k.wrap = opt.wrap;
                k.width = opt.wrap ? std::max(0.0f, width) : 0.0f;
                k.fonts = funkgui::fonts::generation();
                return k;
            }

            static Geo geoFor(const Style& s, const Rect& content, const Rect& padBox)
            {
                Geo g;
                g.ok = content.w > 0.0f;
                g.content = content;
                g.padBox = padBox;
                g.ts = s.textStyle();
                const funkgui::text::TextMetrics m = funkgui::text::metrics(g.ts);
                g.lh = std::max(1.0f, s.usedLineHeight(m.lineHeight));
                g.ascent = m.ascent;
                g.descent = m.descent;
                g.align = s.text.textAlign;
                return g;
            }

            // From the View's last layout (handlers, builds, reads).
            Geo geo() const
            {
                const Style* s = view->computedStyle(id);
                const Rect b = view->bounds(id);
                if (s == nullptr || !(b.w > 0.0f))
                    return {};
                const Edges<float>& bw = s->layout.border;
                const Rect p{ b.x + bw.left, b.y + bw.top, std::max(0.0f, b.w - bw.left - bw.right),
                              std::max(0.0f, b.h - bw.top - bw.bottom) };
                const Edges<Length>& pd = s->layout.padding;
                const float pl = pd.left.resolve(b.w, 0.0f), pr = pd.right.resolve(b.w, 0.0f);
                const float pt = pd.top.resolve(b.w, 0.0f), pb = pd.bottom.resolve(b.w, 0.0f);
                const Rect c{ p.x + pl, p.y + pt, std::max(0.0f, p.w - pl - pr), std::max(0.0f, p.h - pt - pb) };
                return geoFor(*s, c, p);
            }

            TextLayout& ensure(const Geo& g)
            {
                Doc& d = doc();
                const LayoutKey k = keyFor(g.ts, g.content.w);
                if (!d.lay.matches(k))
                    d.lay.build(d.text, k);
                return d.lay;
            }

            float contentHeight(const Geo& g) { return static_cast<float>(ensure(g).lines.size()) * g.lh; }
            float contentWidth(const Geo& g)
            {
                return opt.wrap ? g.content.w : ensure(g).maxWidth() + 2.0f;
            }

            float maxScrollY(const Geo& g, float viewH) { return std::max(0.0f, contentHeight(g) - viewH); }
            float maxScrollX(const Geo& g) { return std::max(0.0f, contentWidth(g) - g.content.w); }

            float alignOffset(const Geo& g, float lineW) const
            {
                if (g.align == Align::left)
                    return 0.0f;
                const float room = g.content.w - lineW;
                if (!(room > 0.0f))
                    return 0.0f;
                return g.align == Align::centre ? room * 0.5f : room;
            }

            // The caret's line and x (content px from the line box's left, alignment included).
            void caretPos(const Geo& g, size_t& line, float& x)
            {
                Doc& d = doc();
                TextLayout& L = ensure(g);
                line = L.lineAt(d.caret, d.upstream);
                size_t a, b;
                bool soft;
                L.range(line, a, b, soft);
                float w = 0.0f;
                const std::vector<Stop>& st = L.lineStops(d.text, line, a, b, w, d.stops);
                x = alignOffset(g, w) + xIn(st, d.caret > a ? d.caret - a : 0);
                if (opt.wrap)
                    x = std::min(x, std::max(0.0f, g.content.w - 1.0f));   // hanging blanks stop at the edge
            }

            // The offset nearest to content x on a visual line, and whether it is shown upstream.
            size_t hitLine(const Geo& g, size_t line, float x, bool& upstream)
            {
                Doc& d = doc();
                TextLayout& L = ensure(g);
                size_t a, b;
                bool soft;
                L.range(line, a, b, soft);
                float w = 0.0f;
                const std::vector<Stop>& st = L.lineStops(d.text, line, a, b, w, d.stops);
                const float xr = x - alignOffset(g, w);
                size_t lo = 0, hi = st.size();
                if (st.size() > 2 * kLongLine)
                {
                    // F8: a long line looks near the pen (pens only grow along a line) rather than at every stop
                    const size_t k = static_cast<size_t>(std::lower_bound(st.begin(), st.end(), xr,
                                                         [](const Stop& s, float v) { return s.x < v; }) - st.begin());
                    lo = k > kLongLine ? k - kLongLine : 0;
                    hi = std::min(st.size(), k + kLongLine);
                }
                size_t best = 0;
                float bestD = std::numeric_limits<float>::max();
                for (size_t k = lo; k < hi; ++k)
                {
                    const Stop& s = st[k];
                    if (!s.stop)
                        continue;
                    const float dd = std::fabs(s.x - xr);
                    if (dd < bestD)
                    {
                        bestD = dd;
                        best = s.at;
                    }
                }
                best += a;
                upstream = soft && best == b && b > a;
                return best;
            }

            // The offset under a view point (y clamped to the lines).
            size_t hitPoint(const Geo& g, Point p, bool& upstream)
            {
                Doc& d = doc();
                TextLayout& L = ensure(g);
                const float sy = std::clamp(d.scrollY, 0.0f, maxScrollY(g, g.content.h));
                const float sx = opt.wrap ? 0.0f : std::clamp(d.scrollX, 0.0f, maxScrollX(g));
                const float y = p.y - g.content.y + sy;
                const float x = p.x - g.content.x + sx;
                const long li = static_cast<long>(std::floor(y / g.lh));
                const size_t line = static_cast<size_t>(std::clamp<long>(li, 0, static_cast<long>(L.lines.size()) - 1));
                return hitLine(g, line, x, upstream);
            }

            // The viewport height a reveal assumes: the last layout's, or with autoGrow what the field grows to.
            float viewHeight(const Geo& g)
            {
                float h = g.content.h;
                if (opt.autoGrow)
                {
                    const float minH = static_cast<float>(std::max(1, opt.minRows)) * g.lh;
                    const float maxH = opt.maxRows > 0 ? static_cast<float>(std::max(opt.maxRows, opt.minRows)) * g.lh
                                                       : std::numeric_limits<float>::infinity();
                    h = std::max(h, std::clamp(contentHeight(g), minH, maxH));
                }
                return h;
            }

            void reveal(const Geo& g)
            {
                Doc& d = doc();
                size_t line;
                float x;
                caretPos(g, line, x);
                const float viewH = viewHeight(g);
                const float top = static_cast<float>(line) * g.lh;
                if (top < d.scrollY)
                    d.scrollY = top;
                if (top + g.lh > d.scrollY + viewH)
                    d.scrollY = top + g.lh - viewH;
                d.scrollY = std::clamp(d.scrollY, 0.0f, maxScrollY(g, viewH));
                if (!opt.wrap)
                {
                    if (x < d.scrollX)
                        d.scrollX = x;
                    if (x + 2.0f > d.scrollX + g.content.w)
                        d.scrollX = x + 2.0f - g.content.w;
                    d.scrollX = std::clamp(d.scrollX, 0.0f, maxScrollX(g));
                }
                else
                    d.scrollX = 0.0f;
            }

            // ---- measure (ui/Layout.h's questions) ------------------------------------------------------------------

            Size measure(float availW, MeasureMode mode)
            {
                const Style* s = view != nullptr ? view->computedStyle(id) : nullptr;
                const Style fallback{};
                const Style& st = s != nullptr ? *s : fallback;
                const float w = (mode == MeasureMode::exactly || (mode == MeasureMode::atMost && std::isfinite(availW)))
                                    && availW > 0.0f ? availW : 0.0f;
                const Geo g = geoFor(st, Rect{ 0.0f, 0.0f, w, 0.0f }, Rect{});
                if (!opt.autoGrow)
                    return { w, static_cast<float>(std::max(1, opt.rows)) * g.lh };
                const float minH = static_cast<float>(std::max(1, opt.minRows)) * g.lh;
                const float maxH = opt.maxRows > 0 ? static_cast<float>(std::max(opt.maxRows, opt.minRows)) * g.lh
                                                   : std::numeric_limits<float>::infinity();
                if (cur == nullptr || (opt.wrap && w < 1.0f))
                    return { w, minH };              // no width to wrap at: the least height (consistent at 0)
                return { w, std::clamp(contentHeight(g), minH, maxH) };
            }

            // ---- edits --------------------------------------------------------------------------------------------

            void touch() { doc().blinkOrigin = view->time(); }

            bool hasSel() { return doc().caret != doc().anchor; }
            size_t selFrom() { return std::min(doc().caret, doc().anchor); }
            size_t selTo() { return std::max(doc().caret, doc().anchor); }

            void place(size_t at, bool extend, bool upstream = false)
            {
                Doc& d = doc();
                d.caret = stopFloor(d.text, at);
                if (!extend)
                    d.anchor = d.caret;
                d.upstream = upstream && d.caret > 0;
                d.last = EditKind::none;
                d.goalX = -1.0f;
                d.reveal = true;
                touch();
            }

            void enforceBound()
            {
                Doc& d = doc();
                while (d.undoBytes > opt.undoBytes && d.undo.size() > 1)
                {
                    d.undoBytes -= d.undo.front().bytes();
                    d.undo.pop_front();
                }
                while (d.undoBytes > opt.undoBytes && !d.redo.empty())
                {
                    d.undoBytes -= d.redo.front().bytes();
                    d.redo.erase(d.redo.begin());
                }
            }

            void record(size_t from, size_t to, const std::string& ins, EditKind kind)
            {
                Doc& d = doc();
                for (const Step& s : d.redo)
                    d.undoBytes -= s.bytes();
                d.redo.clear();
                Step* top = d.undo.empty() ? nullptr : &d.undo.back();
                const bool sel = d.caret != d.anchor;
                if (top != nullptr && !sel && kind == d.last)
                {
                    if (kind == EditKind::typing && from == to && top->at + top->inserted.size() == from)
                    {
                        const bool ws = !ins.empty() && blankByte(ins.front());
                        const bool prevWs = !top->inserted.empty() && blankByte(top->inserted.back());
                        if (!(ws && !prevWs))
                        {
                            top->inserted += ins;
                            d.undoBytes += ins.size();
                            enforceBound();
                            return;
                        }
                    }
                    else if (kind == EditKind::back && ins.empty() && to == top->at && top->inserted.empty())
                    {
                        top->removed.insert(0, d.text, from, to - from);
                        top->at = from;
                        d.undoBytes += to - from;
                        enforceBound();
                        return;
                    }
                    else if (kind == EditKind::fwd && ins.empty() && from == top->at && top->inserted.empty())
                    {
                        top->removed.append(d.text, from, to - from);
                        d.undoBytes += to - from;
                        enforceBound();
                        return;
                    }
                }
                Step s;
                s.at = from;
                s.removed.assign(d.text, from, to - from);
                s.inserted = ins;
                s.caretBefore = d.caret;
                s.anchorBefore = d.anchor;
                d.undoBytes += s.bytes();
                d.undo.push_back(std::move(s));
                enforceBound();
            }

            void changed()
            {
                Doc& d = doc();
                d.hasRaw = false;
                std::string().swap(d.raw);
                d.reveal = true;
                touch();
                if (onChange)
                    onChange(d.text);
            }

            // Replaces [from, to) with ins (cut to maxLength).
            bool replace(size_t from, size_t to, std::string ins, EditKind kind)
            {
                if (opt.readOnly)
                    return false;
                Doc& d = doc();
                checkOffsets(d);
                to = boundary(d.text, to);           // F1: a range inside the text, on code-point boundaries
                from = boundary(d.text, std::min(from, to));
                const size_t removedCps = cpCount(std::string_view(d.text).substr(from, to - from));
                if (opt.maxLength > 0)
                {
                    const size_t keep = d.cps - removedCps;
                    size_t room = static_cast<size_t>(opt.maxLength) > keep ? static_cast<size_t>(opt.maxLength) - keep : 0;
                    size_t cut = 0;
                    while (cut < ins.size() && room > 0)
                    {
                        cut = nextCp(ins, cut);
                        --room;
                    }
                    ins.resize(cut);
                }
                if (ins.empty() && from == to)
                    return false;
                record(from, to, ins, kind);
                d.text.replace(from, to - from, ins);
                d.cps = d.cps - removedCps + cpCount(ins);
                d.lay.edit(d.text, from, to, from + ins.size());
                d.caret = d.anchor = from + ins.size();
                d.upstream = false;
                d.goalX = -1.0f;
                d.last = kind;
                endPress(d);
                changed();
                return true;
            }

            bool insert(const std::string& s, EditKind kind) { return replace(selFrom(), selTo(), s, kind); }

            bool undoRedo(bool isUndo)
            {
                Doc& d = doc();
                if (opt.readOnly)
                    return false;
                checkOffsets(d);
                // F1: a step that does not describe the text (it never should) drops the history, not the bytes
                const auto fits = [&d](const Step& s, const std::string& now)
                {
                    return s.at <= d.text.size() && now.size() <= d.text.size() - s.at
                        && d.text.compare(s.at, now.size(), now) == 0;
                };
                if ((isUndo && !d.undo.empty() && !fits(d.undo.back(), d.undo.back().inserted))
                    || (!isUndo && !d.redo.empty() && !fits(d.redo.back(), d.redo.back().removed)))
                {
                    d.undo.clear();
                    d.redo.clear();
                    d.undoBytes = 0;
                    return false;
                }
                if (isUndo)
                {
                    if (d.undo.empty())
                        return false;
                    Step s = std::move(d.undo.back());
                    d.undo.pop_back();
                    d.text.replace(s.at, s.inserted.size(), s.removed);
                    d.cps = d.cps - cpCount(s.inserted) + cpCount(s.removed);
                    d.lay.edit(d.text, s.at, s.at + s.inserted.size(), s.at + s.removed.size());
                    d.caret = boundary(d.text, s.caretBefore);
                    d.anchor = boundary(d.text, s.anchorBefore);
                    d.redo.push_back(std::move(s));
                }
                else
                {
                    if (d.redo.empty())
                        return false;
                    Step s = std::move(d.redo.back());
                    d.redo.pop_back();
                    d.text.replace(s.at, s.removed.size(), s.inserted);
                    d.cps = d.cps - cpCount(s.removed) + cpCount(s.inserted);
                    d.lay.edit(d.text, s.at, s.at + s.removed.size(), s.at + s.inserted.size());
                    d.caret = d.anchor = s.at + s.inserted.size();
                    d.undo.push_back(std::move(s));
                }
                d.upstream = false;
                d.goalX = -1.0f;
                d.last = EditKind::none;
                endPress(d);
                changed();
                return true;
            }

            void copy()
            {
                if (!hasSel())
                    return;
                if (HostServices* h = view->host())
                    h->copyText(std::string_view(doc().text).substr(selFrom(), selTo() - selFrom()));
            }

            void selectAll()
            {
                Doc& d = doc();
                d.anchor = 0;
                d.caret = d.text.size();
                d.upstream = false;
                d.last = EditKind::none;
                d.reveal = true;
                touch();
            }

            // ---- moves ------------------------------------------------------------------------------------------

            // Up/Down by n visual lines (n < 0: up), keeping the goal x.
            void vertical(long n, bool extend)
            {
                const Geo g = geo();
                Doc& d = doc();
                if (!g.ok)
                    return;
                TextLayout& L = ensure(g);
                size_t line;
                float x;
                caretPos(g, line, x);
                if (d.goalX >= 0.0f)
                    x = d.goalX;
                const long target = static_cast<long>(line) + n;
                if (target < 0)
                    place(0, extend);
                else if (target >= static_cast<long>(L.lines.size()))
                    place(d.text.size(), extend);
                else
                {
                    bool up = false;
                    const size_t at = hitLine(g, static_cast<size_t>(target), x, up);
                    place(at, extend, up);
                }
                d.goalX = x;
            }

            // The visual line's start or end (end: upstream at a soft wrap).
            void lineEdge(bool end, bool extend)
            {
                const Geo g = geo();
                Doc& d = doc();
                if (!g.ok)
                {
                    // no layout yet: the paragraph's
                    size_t a = d.caret, b = d.caret;
                    while (a > 0 && d.text[a - 1] != '\n')
                        --a;
                    while (b < d.text.size() && d.text[b] != '\n')
                        ++b;
                    place(end ? b : a, extend);
                    return;
                }
                TextLayout& L = ensure(g);
                size_t a, b;
                bool soft;
                L.range(L.lineAt(d.caret, d.upstream), a, b, soft);
                if (end)
                    place(b, extend, soft);
                else
                    place(a, extend);
            }

            size_t lineStartOffset()
            {
                const Geo g = geo();
                Doc& d = doc();
                if (!g.ok)
                {
                    size_t a = d.caret;
                    while (a > 0 && d.text[a - 1] != '\n')
                        --a;
                    return a;
                }
                TextLayout& L = ensure(g);
                size_t a, b;
                bool soft;
                L.range(L.lineAt(d.caret, d.upstream), a, b, soft);
                return a;
            }

            void paragraphMove(bool down, bool extend)
            {
                Doc& d = doc();
                const std::string& t = d.text;
                size_t i = d.caret;
                if (!down)
                {
                    if (i > 0 && t[i - 1] == '\n')
                        --i;
                    while (i > 0 && t[i - 1] != '\n')
                        --i;
                }
                else
                {
                    if (i < t.size() && t[i] == '\n')
                        ++i;
                    while (i < t.size() && t[i] != '\n')
                        ++i;
                }
                place(i, extend);
            }

            // ---- keys -------------------------------------------------------------------------------------------

            bool key(const KeyboardEvent& e)
            {
                HostServices* h = view->host();
                const bool meta = h != nullptr ? h->commandKeyIsMeta() : false;
                const Mods m = e.mods;
                const bool lineMod = meta && m.cmd;
                const bool wordMod = meta ? m.alt : (m.ctrl || m.alt);
                const bool docMod = meta ? m.cmd : m.ctrl;
                const bool chord = meta ? m.cmd : m.ctrl;
                Doc& d = doc();
                checkOffsets(d);
                const size_t n = d.text.size();
                switch (e.key)
                {
                    case Key::left:
                    case Key::right:
                    {
                        const bool right = e.key == Key::right;
                        if (hasSel() && !m.shift && !wordMod && !lineMod)
                        {
                            place(right ? selTo() : selFrom(), false);
                            return true;
                        }
                        if (lineMod)
                        {
                            lineEdge(right, m.shift);
                            return true;
                        }
                        size_t to;
                        if (wordMod)
                            to = right ? stopCeil(d.text, wordRight(d.text, d.caret))
                                       : stopFloor(d.text, wordLeft(d.text, d.caret));
                        else
                            to = right ? nextStop(d.text, d.caret) : prevStop(d.text, d.caret);
                        place(to, m.shift);
                        return true;
                    }
                    case Key::up:
                    case Key::down:
                    {
                        const bool down = e.key == Key::down;
                        if (docMod && meta)
                            place(down ? n : 0, m.shift);
                        else if (wordMod)
                            paragraphMove(down, m.shift);
                        else
                        {
                            if (hasSel() && !m.shift)
                                place(down ? selTo() : selFrom(), false);
                            vertical(down ? 1 : -1, m.shift);
                        }
                        return true;
                    }
                    case Key::home:
                    case Key::end:
                    {
                        const bool end = e.key == Key::end;
                        if (docMod)
                            place(end ? n : 0, m.shift);
                        else
                            lineEdge(end, m.shift);
                        return true;
                    }
                    case Key::pageUp:
                    case Key::pageDown:
                    {
                        const Geo g = geo();
                        if (!g.ok)
                            return true;
                        const long rows = std::max(1L, static_cast<long>(std::floor(g.content.h / g.lh)) - 1);
                        const bool down = e.key == Key::pageDown;
                        d.scrollY = std::clamp(d.scrollY + (down ? 1.0f : -1.0f) * static_cast<float>(rows) * g.lh,
                                               0.0f, maxScrollY(g, g.content.h));
                        vertical(down ? rows : -rows, m.shift);
                        return true;
                    }
                    case Key::backspace:
                    case Key::del:
                    {
                        if (opt.readOnly)
                            return false;
                        if (hasSel())
                        {
                            replace(selFrom(), selTo(), {}, EditKind::other);
                            return true;
                        }
                        const bool back = e.key == Key::backspace;
                        size_t to;
                        if (lineMod)
                        {
                            if (back)
                                to = lineStartOffset();
                            else
                            {
                                to = d.caret;
                                while (to < n && d.text[to] != '\n')
                                    ++to;
                            }
                        }
                        else if (wordMod)
                            to = back ? stopFloor(d.text, wordLeft(d.text, d.caret))
                                      : stopCeil(d.text, wordRight(d.text, d.caret));
                        else
                            to = back ? prevCp(d.text, d.caret) : nextStop(d.text, d.caret);
                        const EditKind k = wordMod || lineMod ? EditKind::other : (back ? EditKind::back : EditKind::fwd);
                        if (back)
                            replace(to, d.caret, {}, k);
                        else
                            replace(d.caret, to, {}, k);
                        return true;
                    }
                    case Key::enter:
                    {
                        if (chord)
                        {
                            if (opt.onSubmit)
                                opt.onSubmit(d.text);
                            return true;
                        }
                        if (opt.readOnly)
                            return false;
                        d.comp.clear();
                        insert("\n", EditKind::typing);
                        return true;
                    }
                    case Key::tab:
                    {
                        if (!opt.tabInserts || opt.readOnly || m.shift || m.cmd || m.ctrl || m.alt)
                            return false;
                        insert("\t", EditKind::typing);
                        return true;
                    }
                    case Key::character:
                    {
                        if (!chord)
                            return false;            // typed text: onTextInput
                        const char32_t c = e.ch >= U'A' && e.ch <= U'Z' ? e.ch + (U'a' - U'A') : e.ch;
                        if (c == U'a')
                        {
                            selectAll();
                            return true;
                        }
                        if (c == U'c')
                        {
                            copy();
                            return true;
                        }
                        if (c == U'x')
                        {
                            if (hasSel() && !opt.readOnly)
                            {
                                copy();
                                replace(selFrom(), selTo(), {}, EditKind::other);
                            }
                            return true;
                        }
                        if (c == U'v')
                        {
                            if (opt.readOnly)
                                return true;
                            std::string clean;
                            sanitize(h != nullptr ? h->clipboardText() : std::string(), clean);
                            if (!clean.empty())
                                insert(clean, EditKind::other);
                            return true;
                        }
                        if (c == U'z')
                        {
                            undoRedo(!m.shift);
                            return true;
                        }
                        if (c == U'y')
                        {
                            undoRedo(false);
                            return true;
                        }
                        return false;
                    }
                    default:
                        return false;
                }
            }

            // ---- the pointer -------------------------------------------------------------------------------------

            // The scrollbar under a view point: its axis and thumb (the View's track grown to 10 px across).
            bool barAt(const Geo& g, Point p, bool& vertical, Rect& thumbOut)
            {
                Doc& d = doc();
                for (int axis = 0; axis < 2; ++axis)
                {
                    Rect track, thumb;
                    if (!barGeometry(g, axis == 0, d.scrollX, d.scrollY, g.content.h, track, thumb))
                        continue;
                    const float grow = (10.0f - scroll::kBarW) * 0.5f;
                    const Rect hitR = axis == 0 ? Rect{ track.x - grow, track.y, track.w + 2.0f * grow, track.h }
                                                : Rect{ track.x, track.y - grow, track.w, track.h + 2.0f * grow };
                    if (hitR.contains(p))
                    {
                        vertical = axis == 0;
                        thumbOut = thumb;
                        return true;
                    }
                }
                return false;
            }

            // The View's scrollbar geometry (ViewEvents.cpp scrollbarGeometry) over the field's padding box.
            bool barGeometry(const Geo& g, bool vertical, float sx, float sy, float viewH, Rect& track, Rect& thumb)
            {
                const Rect& p = g.padBox;
                const float bw = scroll::kBarW, in = scroll::kBarInset;
                if (vertical)
                {
                    const float content = contentHeight(g);
                    if (!(content - viewH > 0.5f))
                        return false;
                    track = { p.right() - in - bw, p.y + in, bw, std::max(0.0f, p.h - 2.0f * in) };
                    const scroll::Thumb t = scroll::thumb(track.h, content, viewH, std::clamp(sy, 0.0f, content - viewH));
                    thumb = { track.x, track.y + t.pos, bw, t.size };
                }
                else
                {
                    if (opt.wrap)
                        return false;
                    const float content = contentWidth(g);
                    if (!(content - g.content.w > 0.5f))
                        return false;
                    track = { p.x + in, p.bottom() - in - bw, std::max(0.0f, p.w - 2.0f * in), bw };
                    const scroll::Thumb t =
                        scroll::thumb(track.w, content, g.content.w, std::clamp(sx, 0.0f, content - g.content.w));
                    thumb = { track.x + t.pos, track.y, t.size, bw };
                }
                return track.w > 0.0f && track.h > 0.0f;
            }

            void dragBar(const Geo& g, Point p)
            {
                Doc& d = doc();
                Rect track, thumb;
                if (!barGeometry(g, d.barVertical, d.scrollX, d.scrollY, g.content.h, track, thumb))
                    return;
                if (d.barVertical)
                {
                    const float room = track.h - thumb.h;
                    const float range = maxScrollY(g, g.content.h);
                    const float pos = std::clamp(p.y - track.y - d.barGrab, 0.0f, std::max(0.0f, room));
                    d.scrollY = room > 0.0f ? pos / room * range : 0.0f;
                }
                else
                {
                    const float room = track.w - thumb.w;
                    const float range = maxScrollX(g);
                    const float pos = std::clamp(p.x - track.x - d.barGrab, 0.0f, std::max(0.0f, room));
                    d.scrollX = room > 0.0f ? pos / room * range : 0.0f;
                }
            }

            // Extends the selection to a view point (y kept inside the field: the auto-scroll moves further).
            void selectTo(const Geo& g, Point p)
            {
                Doc& d = doc();
                Point q = p;
                q.y = std::clamp(q.y, g.content.y, g.content.y + std::max(0.0f, g.content.h - 0.01f));
                bool up = false;
                const size_t at = hitPoint(g, q, up);
                if (d.gran == 0)
                {
                    d.caret = at;
                    d.upstream = up && at > 0;
                }
                else
                {
                    size_t a, b;
                    if (d.gran == 1)
                        wordAt(d.text, at, a, b);
                    else
                        paraAt(at, a, b);
                    const size_t gA = boundary(d.text, d.gA), gB = boundary(d.text, d.gB);   // F1
                    if (at < gA)
                    {
                        d.anchor = gB;
                        d.caret = boundary(d.text, a);
                    }
                    else
                    {
                        d.anchor = gA;
                        d.caret = boundary(d.text, std::max(b, gB));
                    }
                    d.upstream = false;
                }
                d.last = EditKind::none;
                d.goalX = -1.0f;
                d.reveal = true;
                touch();
            }

            void paraAt(size_t at, size_t& a, size_t& b)
            {
                const std::string& t = doc().text;
                a = std::min(at, t.size());
                b = a;
                while (a > 0 && t[a - 1] != '\n')
                    --a;
                while (b < t.size() && t[b] != '\n')
                    ++b;
            }

            void mouseDown(const MouseEvent& m)
            {
                if (m.button != Button::left || m.popup)
                    return;
                const Geo g = geo();
                Doc& d = doc();
                checkOffsets(d);
                if (!g.ok)
                    return;
                bool vertical = true;
                Rect thumb;
                if (barAt(g, m.view, vertical, thumb))
                {
                    d.barDrag = true;
                    d.barVertical = vertical;
                    const bool onThumb = thumb.contains(m.view);
                    d.barGrab = vertical ? (onThumb ? m.view.y - thumb.y : thumb.h * 0.5f)
                                         : (onThumb ? m.view.x - thumb.x : thumb.w * 0.5f);
                    if (!onThumb)
                        dragBar(g, m.view);
                    return;
                }
                d.barDrag = false;
                d.dragging = true;
                d.autoScroll = false;
                d.dragPoint = m.view;
                bool up = false;
                const size_t at = hitPoint(g, m.view, up);
                if (m.clicks >= 3)
                {
                    paraAt(at, d.gA, d.gB);
                    d.gran = 2;
                    d.anchor = d.gA;
                    d.caret = d.gB;
                    d.upstream = false;
                    d.last = EditKind::none;
                    d.goalX = -1.0f;
                    touch();
                }
                else if (m.clicks == 2)
                {
                    wordAt(d.text, at, d.gA, d.gB);
                    d.gran = 1;
                    d.anchor = d.gA;
                    d.caret = d.gB;
                    d.upstream = false;
                    d.last = EditKind::none;
                    d.goalX = -1.0f;
                    touch();
                }
                else
                {
                    d.gran = 0;
                    place(at, m.mods.shift, up);
                }
            }

            void drag(const DragEvent& e)
            {
                const Geo g = geo();
                Doc& d = doc();
                if (!g.ok)
                    return;
                if (d.barDrag)
                {
                    dragBar(g, e.view);
                    return;
                }
                if (!d.dragging)
                    return;
                checkOffsets(d);
                d.dragPoint = e.view;
                const bool outside = e.view.y < g.content.y || e.view.y >= g.content.bottom();
                if (outside && !d.autoScroll)
                    d.autoTime = view->time();
                d.autoScroll = outside;
                selectTo(g, e.view);
            }

            void release()
            {
                Doc& d = doc();
                d.dragging = d.barDrag = d.autoScroll = false;
            }

            // One auto-scroll step (from the field's onTick while the drag holds the pointer past an edge).
            void autoStep(const Geo& g)
            {
                Doc& d = doc();
                checkOffsets(d);
                const double now = view->time();
                const float dt = d.autoTime >= 0.0 ? static_cast<float>(now - d.autoTime) : 0.0f;
                d.autoTime = now;
                const float over = d.dragPoint.y < g.content.y ? d.dragPoint.y - g.content.y
                                                               : d.dragPoint.y - g.content.bottom();
                const float speed = std::min(3000.0f, 60.0f + 12.0f * std::fabs(over)) * (over < 0.0f ? -1.0f : 1.0f);
                d.scrollY = std::clamp(d.scrollY + speed * dt, 0.0f, maxScrollY(g, g.content.h));
                const bool keepReveal = d.reveal;
                selectTo(g, d.dragPoint);
                d.reveal = keepReveal;              // the caret is where the pointer is: no reveal fights the scroll
            }

            bool wheel(const MouseWheelEvent& w)
            {
                const Geo g = geo();
                Doc& d = doc();
                if (!g.ok)
                    return false;
                const bool horizontal = !opt.wrap && (w.mods.shift || w.dx != 0.0f);
                if (horizontal)
                {
                    const float delta = w.mods.shift && w.dx == 0.0f ? w.dy : w.dx;
                    const float before = d.scrollX;
                    d.scrollX = std::clamp(d.scrollX - scroll::wheelPx(delta, w.smooth, g.lh), 0.0f, maxScrollX(g));
                    return d.scrollX != before;
                }
                const float before = d.scrollY;
                d.scrollY = std::clamp(d.scrollY - scroll::wheelPx(w.dy, w.smooth, g.lh), 0.0f,
                                       maxScrollY(g, g.content.h));
                return d.scrollY != before;
            }

            // ---- paint --------------------------------------------------------------------------------------------

            // A frame's scroll offsets and visible lines [first, last).
            struct Frame
            {
                Geo   g;
                float sx = 0.0f, sy = 0.0f;
                size_t first = 0, last = 0;
            };

            Frame frame(const Geo& g)
            {
                Frame f;
                f.g = g;
                Doc& d = doc();
                TextLayout& L = ensure(g);
                f.sy = std::clamp(d.scrollY, 0.0f, maxScrollY(g, g.content.h));
                f.sx = opt.wrap ? 0.0f : std::clamp(d.scrollX, 0.0f, maxScrollX(g));
                const float y0 = f.sy / g.lh;
                f.first = static_cast<size_t>(std::max(0.0f, std::floor(y0)));
                f.last = std::min(L.lines.size(), static_cast<size_t>(std::ceil((f.sy + g.content.h) / g.lh)) + 1);
                if (f.first > f.last)
                    f.first = f.last;
                return f;
            }

            // The selection's rectangle on a line (false when it does not touch it).
            bool selRect(const Frame& f, size_t line, Rect& out)
            {
                Doc& d = doc();
                const size_t from = selFrom(), to = selTo();
                if (from == to)
                    return false;
                TextLayout& L = d.lay;
                size_t a, b;
                bool soft;
                L.range(line, a, b, soft);
                const size_t paraEnd = soft ? b : b + 1;     // the '\n' belongs to the line
                if (to <= a || from >= paraEnd || (from >= b && soft))
                    return false;
                float w = 0.0f;
                const std::vector<Stop>& st = L.lineStops(d.text, line, a, b, w, d.stops);
                const float ax = alignOffset(f.g, w);
                float x0 = xIn(st, std::max(from, a) - a);
                float x1 = xIn(st, std::min(to, b) - a);
                if (to > b && !soft && b < d.text.size())
                    x1 += funkgui::text::width(atlas(), " ", f.g.ts);   // the selected line feed
                if (opt.wrap)
                {
                    x0 = std::min(x0, f.g.content.w);
                    x1 = std::min(x1, f.g.content.w);
                }
                if (!(x1 > x0))
                    return false;
                out = { f.g.content.x - f.sx + ax + x0, f.g.content.y - f.sy + static_cast<float>(line) * f.g.lh,
                        x1 - x0, f.g.lh };
                return true;
            }

            void paint(Canvas& c, const Rect& r, const PaintInfo& info)
            {
                if (cur == nullptr)
                    return;
                Doc& d = doc();
                const Style& s = *info.style;
                const Edges<float>& bw = s.layout.border;
                const Rect padBox{ info.border.x + bw.left, info.border.y + bw.top,
                                   std::max(0.0f, info.border.w - bw.left - bw.right),
                                   std::max(0.0f, info.border.h - bw.top - bw.bottom) };
                const Geo g = geoFor(s, r, padBox);
                const Frame f = frame(g);
                TextLayout& L = d.lay;
                const float op = info.opacity;
                const Col ink = faded(s.text.color, op);
                const bool focused = info.focused && !info.disabled;
                const bool composing = focused && !d.comp.empty() && !opt.readOnly;
                const size_t caretLine = L.lineAt(d.caret, d.upstream);
                const float ox = r.x - f.sx, oy = r.y - f.sy;
                const float glyphH = g.ascent + g.descent;
                const auto yTop = [&](size_t line)
                {
                    const float top = oy + static_cast<float>(line) * g.lh;
                    return c.snapY(top + (g.lh - glyphH) * 0.5f + g.ascent) - g.ascent;
                };
                c.pushClip(padBox);
                float caretX = -1.0f;
                size_t caretRow = caretLine;
                for (size_t line = f.first; line < f.last; ++line)
                {
                    size_t a, b;
                    bool soft;
                    L.range(line, a, b, soft);
                    if (composing && line == caretLine)
                    {
                        // the line with the composition inserted at the caret
                        std::string& t = d.scratch2;
                        t.assign(d.text, a, d.caret - a);
                        const size_t c0 = t.size();
                        t += d.comp;
                        const size_t c1 = t.size();
                        t.append(d.text, d.caret, b - d.caret);
                        const float w = L.stops(t, 0, t.size(), d.stops);
                        const float ax = alignOffset(g, w);
                        drawRuns(c, t, 0, t.size(), d.stops, ox + ax, yTop(line), g.ts, ink, padBox);
                        const float u0 = xIn(d.stops, c0), u1 = xIn(d.stops, c1);
                        c.rrect(ox + ax + u0, yTop(line) + glyphH, u1 - u0, 1.0f, 0.0f, ink);
                        size_t at = c1;
                        if (d.compCursor >= 0)
                        {
                            at = c0;
                            for (int k = 0; k < d.compCursor && at < c1; ++k)
                                at = nextCp(t, at);
                        }
                        caretX = ax + xIn(d.stops, at);
                        caretRow = line;
                        continue;
                    }
                    Rect sr;
                    if (!composing && selRect(f, line, sr))
                        c.rrect(sr.x, sr.y, sr.w, sr.h, 0.0f, faded(focused ? col.sel : col.selInactive, op));
                    float w = 0.0f;
                    const std::vector<Stop>& st = L.lineStops(d.text, line, a, b, w, d.stops);
                    const float ax = alignOffset(g, w);
                    drawRuns(c, d.text, a, b, st, ox + ax, yTop(line), g.ts, ink, padBox);
                    if (line == caretLine)
                        caretX = ax + xIn(st, d.caret > a ? d.caret - a : 0);
                }
                if (d.text.empty() && !composing && !opt.placeholder.empty())
                {
                    const float w = L.stops(opt.placeholder, 0, opt.placeholder.size(), d.stops);
                    drawRuns(c, opt.placeholder, 0, opt.placeholder.size(), d.stops, ox + alignOffset(g, w), yTop(0),
                             g.ts, faded(col.placeholder, op), padBox);
                }
                if (focused && !opt.readOnly && std::fmod(info.time - d.blinkOrigin, 1.0) < 0.5)
                {
                    if (caretX < 0.0f)
                    {
                        size_t line;
                        caretPos(g, line, caretX);
                        caretRow = line;
                    }
                    if (opt.wrap)
                        caretX = std::min(caretX, std::max(0.0f, g.content.w - 1.0f));
                    const float x = std::round((ox + caretX) * info.dpi) / info.dpi - 0.75f;
                    c.rrect(x, oy + static_cast<float>(caretRow) * g.lh, 1.5f, g.lh, 0.0f, faded(col.caret, op));
                }
                for (int axis = 0; axis < 2; ++axis)
                {
                    Rect track, thumb;
                    if (barGeometry(g, axis == 0, f.sx, f.sy, g.content.h, track, thumb))
                    {
                        const bool hot = d.barDrag && d.barVertical == (axis == 0);
                        c.rrect(thumb.x, thumb.y, thumb.w, thumb.h, scroll::kBarW * 0.5f,
                                faded(hot ? col.barHot : col.bar, op));
                    }
                }
                c.popClip();
            }

            // Draws bytes [from, to) of s as runs between tabs, at the stops' pens (left edge x0). A long line (F8)
            // draws only its stops within the clip's x range (and 64 px either side), cut at caret stops.
            void drawRuns(Canvas& c, const std::string& s, size_t from, size_t to, const std::vector<Stop>& st,
                          float x0, float yTop, const TextStyle& ts, Col ink, const Rect& clip)
            {
                Doc& d = doc();
                size_t k = 0;                        // the stop at i
                size_t i = from;
                if (st.size() > 2 * kLongLine && to - from > kLongLine)
                {
                    const auto byX = [](const Stop& q, float v) { return q.x < v; };
                    size_t k0 = static_cast<size_t>(std::lower_bound(st.begin(), st.end(), clip.x - x0 - 64.0f, byX)
                                                    - st.begin());
                    size_t k1 = static_cast<size_t>(std::lower_bound(st.begin(), st.end(),
                                                                     clip.right() - x0 + 64.0f, byX) - st.begin());
                    k0 = std::min(k0, st.size() - 1);
                    k1 = std::min(k1, st.size() - 1);
                    while (k0 > 0 && !st[k0].stop)
                        --k0;
                    while (k1 + 1 < st.size() && !st[k1].stop)
                        ++k1;
                    k = k0;
                    i = std::min(to, from + st[k0].at);
                    to = std::max(i, std::min(to, from + st[k1].at));
                }
                while (i < to)
                {
                    if (s[i] == '\t')
                    {
                        ++i;
                        continue;
                    }
                    size_t j = i;
                    bool any = false;
                    while (j < to && s[j] != '\t')
                    {
                        any = any || s[j] != ' ';
                        ++j;
                    }
                    if (any)
                    {
                        while (k + 1 < st.size() && from + st[k].at < i)
                            ++k;
                        d.scratch.assign(s, i, j - i);
                        c.text(d.scratch.c_str(), x0 + st[k].x, yTop, ts, ink);
                    }
                    i = j;
                }
            }
        };

        Ctl* findCtl(View& view, std::string_view id)
        {
            if (view.computedStyle(id) == nullptr)
                return nullptr;
            Ctl& ctl = view.state<Ctl>(id);
            return ctl.cur != nullptr ? &ctl : nullptr;
        }
    }

    // ---- textArea --------------------------------------------------------------------------------------------

    void registerCodeEditorStyles(StyleSheet& defaults);   // CodeEditor.cpp

    // Declared in ComponentStyles.cpp: the two multi-line fields' rules (textarea, codeeditor).
    void registerTextAreaStyles(StyleSheet& defaults)
    {
        addStyles(defaults);
        registerCodeEditorStyles(defaults);
    }

    Element textArea(BuildContext& cx, std::string_view id, std::string_view value,
                     std::function<void(const std::string&)> onChange, TextAreaOptions options)
    {
        Ctl& ctl = cx.state<Ctl>(id);
        ctl.view = &cx.view();
        ctl.id.assign(id);
        ctl.opt = std::move(options);
        ctl.onChange = std::move(onChange);
        const Tokens& t = cx.tokens();
        ctl.col.caret = t.color("caret");            // derived tokens: ui::componentTokens (cx.tokens() has them)
        ctl.col.sel = t.color("selection");
        ctl.col.selInactive = t.color("selectionInactive");
        ctl.col.placeholder = t.color("placeholder");
        ctl.col.bar = t.color("ink32");
        ctl.col.barHot = t.color("ink52");
        ctl.select(value);
        Doc& d = ctl.doc();
        Ctl::checkOffsets(d);
        Ctl* cp = &ctl;

        const bool focused = cx.isFocused(id);
        if (!focused)
            d.comp.clear();
        const Geo g = ctl.geo();
        if (g.ok)
        {
            if (d.reveal)
            {
                ctl.reveal(g);
                d.reveal = false;
            }
            else
            {
                d.scrollY = std::clamp(d.scrollY, 0.0f, ctl.maxScrollY(g, ctl.viewHeight(g)));
                if (ctl.opt.wrap)
                    d.scrollX = 0.0f;
            }
        }

        Element e = canvas([cp](Canvas& c, const Rect& r, const PaintInfo& info) { cp->paint(c, r, info); });
        e.id(id).type("textarea").cursor(Cursor::text).role(a11yrole::editableText);
        if (ctl.opt.readOnly)
            e.focusable();
        else
            e.textInput();
        e.a11yReadOnly(ctl.opt.readOnly);            // FIX-UI-D (REVIEW-E F7): announced as not editable
        e.label(!ctl.opt.label.empty() ? ctl.opt.label : ctl.opt.placeholder);
        e.a11yValueFn([cp] { return cp->doc().text; });   // read when accessibility asks, not copied per build
        e.measure([cp](float availW, MeasureMode mode) { return cp->measure(availW, mode); });
        if (focused)
            e.animate(0.5f, d.blinkOrigin);
        if (focused && g.ok)
        {
            size_t line;
            float x;
            ctl.caretPos(g, line, x);
            const Rect b = cx.bounds(id);
            const float sy = std::clamp(d.scrollY, 0.0f, ctl.maxScrollY(g, ctl.viewHeight(g)));
            const float sx = ctl.opt.wrap ? 0.0f : d.scrollX;
            e.caretRect({ g.content.x - b.x + x - sx, g.content.y - b.y + static_cast<float>(line) * g.lh - sy, 2.0f,
                          g.lh });
        }
        e.onMouseDown([cp](const MouseEvent& m) { cp->mouseDown(m); });
        e.onDrag([cp](const DragEvent& de) { cp->drag(de); });
        e.onDragEnd([cp] { cp->release(); });
        if (d.dragging && d.autoScroll)              // the component tick hook (Element::onTick): steps at time scale 0 too
            e.onTick([cp](const TickEvent&)
            {
                const Geo tg = cp->geo();
                if (tg.ok && cp->doc().dragging && cp->doc().autoScroll)
                {
                    cp->autoStep(tg);
                    cp->view->invalidate();
                    cp->view->requestFrame();        // the next tick soon, while it lasts
                }
            });
        e.onMouseUp([cp] { cp->release(); });
        e.onWheel([cp](const MouseWheelEvent& w)
        {
            if (cp->wheel(w))
            {
                w.preventDefault();
                w.stopPropagation();
            }
        });
        e.onKeyDown([cp](const KeyboardEvent& k)
        {
            if (cp->key(k))
            {
                k.preventDefault();
                k.stopPropagation();
            }
        });
        e.onTextInput([cp](const TextInputEvent& ti)
        {
            if (ti.ch < 0x20 || ti.ch == 0x7F || cp->opt.readOnly)
                return;
            std::string s;
            sanitize(ti.utf8(), s);
            cp->doc().comp.clear();
            cp->insert(s, EditKind::typing);
            ti.stopPropagation();
        });
        e.onTextComposition([cp](const CompositionEvent& ce)
        {
            if (cp->opt.readOnly)
                return;
            Doc& dd = cp->doc();
            sanitize(ce.text, dd.comp);
            dd.comp.erase(std::remove(dd.comp.begin(), dd.comp.end(), '\n'), dd.comp.end());
            dd.compCursor = ce.cursor;
            dd.reveal = true;
            cp->touch();
            ce.stopPropagation();
        });
        e.onFocus([cp] { cp->touch(); });
        e.onBlur([cp]
        {
            cp->doc().comp.clear();
            cp->release();
        });
        return e;
    }

    // ---- reading back ------------------------------------------------------------------------------------------------

    bool textAreaInfo(View& view, std::string_view id, TextAreaInfo& out, bool withLineStarts)
    {
        Ctl* ctl = findCtl(view, id);
        if (ctl == nullptr)
            return false;
        Doc& d = ctl->doc();
        out = TextAreaInfo{};
        out.text = d.text;
        out.caret = static_cast<int>(d.caret);
        out.anchor = static_cast<int>(d.anchor);
        out.caretUpstream = d.upstream;
        out.composition = d.comp;
        out.scrollX = d.scrollX;
        out.scrollY = d.scrollY;
        out.undoSteps = d.undo.size();
        out.redoSteps = d.redo.size();
        out.undoBytes = d.undoBytes;
        out.documents = ctl->docs.size();
        const Geo g = ctl->geo();
        if (g.ok)
        {
            TextLayout& L = ctl->ensure(g);
            out.lineHeight = g.lh;
            out.contentWidth = L.key.width;
            out.visualLines = static_cast<int>(L.lines.size());
            out.paragraphs = static_cast<int>(L.paras.size());
            if (withLineStarts)
                for (size_t i = 0; i < L.lines.size(); ++i)
                {
                    size_t a, b;
                    bool soft;
                    L.range(i, a, b, soft);
                    out.lineStarts.push_back(static_cast<int>(a));
                }
            const Ctl::Frame f = ctl->frame(g);
            size_t line;
            float x;
            ctl->caretPos(g, line, x);
            out.caretRect = { g.content.x - f.sx + x, g.content.y - f.sy + static_cast<float>(line) * g.lh, 1.5f, g.lh };
            for (size_t i = f.first; i < f.last; ++i)
            {
                Rect r;
                if (ctl->selRect(f, i, r))
                    out.selectionRects.push_back(r);
            }
        }
        out.fullLayouts = d.lay.fullLayouts;
        out.paragraphsWrapped = d.lay.parasWrapped;
        return true;
    }

    Size textAreaMeasure(View& view, std::string_view id, float availW, MeasureMode wMode)
    {
        Ctl* ctl = findCtl(view, id);
        return ctl != nullptr ? ctl->measure(availW, wMode) : Size{};
    }
}

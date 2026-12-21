#pragma once

// The style vocabulary of tools/ui/layout-oracle.cjs as fluent setter calls (fg.ui.layout). Each token maps to the
// ui::Styled setter whose CSS the generator writes for it, so the Chromium cases also check that the setters set the
// properties they name. A text leaf ("text:W,W,… lh:N") gets FakeText as its measure function.

#include <funkgui/ui/Layout.h>
#include <funkgui/ui/Style.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace ui_layout_tokens
{
    namespace ui = funkgui::ui;

    // Greedy wrapping of fixed-width words (no space width), lines lh px high: a stand-in for text that the generator
    // renders as inline-blocks in a font-size:0 block. min-content = the widest word, max-content = the sum; atMost
    // answers a block's fit-content width (clamped to [min, max]) as Chromium sizes that block.
    struct FakeText
    {
        std::vector<float> words;
        float lh = 10.0f;
        int calls = 0;

        float maxContent() const { float s = 0.0f; for (float w : words) s += w; return s; }
        float minContent() const { float m = 0.0f; for (float w : words) m = w > m ? w : m; return m; }
        int lines(float width) const
        {
            if (words.empty())
                return 0;
            int n = 1;
            float used = 0.0f;
            bool first = true;
            for (float w : words)
            {
                if (!first && used + w > width)
                {
                    ++n;
                    used = 0.0f;
                }
                used += w;
                first = false;
            }
            return n;
        }

        static ui::Size measure(void* ctx, float availW, ui::MeasureMode wMode, float, ui::MeasureMode)
        {
            FakeText& t = *static_cast<FakeText*>(ctx);
            ++t.calls;
            float w;
            if (wMode == ui::MeasureMode::exactly)
                w = availW;
            else if (wMode == ui::MeasureMode::atMost)
            {
                w = availW < t.minContent() ? t.minContent() : availW;
                w = w > t.maxContent() ? t.maxContent() : w;
            }
            else
                w = t.maxContent();
            return { w, static_cast<float>(t.lines(w)) * t.lh };
        }
    };

    inline ui::Length len(const std::string& v)
    {
        if (v == "auto")
            return ui::auto_();
        if (!v.empty() && v.back() == '%')
            return ui::pct(std::strtof(v.c_str(), nullptr));
        return ui::px(std::strtof(v.c_str(), nullptr));
    }

    inline ui::FlexAlign align(const std::string& v)
    {
        if (v == "start") return ui::FlexAlign::start;
        if (v == "end") return ui::FlexAlign::end;
        if (v == "center") return ui::FlexAlign::center;
        if (v == "stretch") return ui::FlexAlign::stretch;
        if (v == "baseline") return ui::FlexAlign::baseline;
        if (v == "between") return ui::FlexAlign::spaceBetween;
        if (v == "around") return ui::FlexAlign::spaceAround;
        if (v == "evenly") return ui::FlexAlign::spaceEvenly;
        return ui::FlexAlign::autoAlign;
    }

    // Applies a style string; returns false on an unknown token. A text leaf's words go to `text` (if non-null).
    inline bool apply(ui::Style& s, const char* style, FakeText* text, bool* isText)
    {
        if (isText) *isText = false;
        const char* p = style;
        while (*p != 0)
        {
            while (*p == ' ') ++p;
            if (*p == 0) break;
            const char* e = p;
            while (*e != 0 && *e != ' ') ++e;
            const std::string tok(p, e);
            p = e;
            const size_t colon = tok.find(':');
            const std::string k = tok.substr(0, colon), v = colon == std::string::npos ? "" : tok.substr(colon + 1);
            const float f = std::strtof(v.c_str(), nullptr);
            if (k == "row") s.flexRow();
            else if (k == "col") s.flexCol();
            else if (k == "rowrev") s.flexRowReverse();
            else if (k == "colrev") s.flexColReverse();
            else if (k == "wrap") s.flexWrap();
            else if (k == "wraprev") s.flexWrapReverse();
            else if (k == "nowrap") s.flexNowrap();
            else if (k == "none") s.hidden();
            else if (k == "abs") s.absolute();
            else if (k == "ovh") s.overflowHidden();
            else if (k == "ovs") s.overflowScroll();
            else if (k == "ovxs") s.overflowXScroll();
            else if (k == "ovys") s.overflowYScroll();
            else if (k == "grow") s.grow(f);
            else if (k == "shrink") s.shrink(f);
            else if (k == "basis") s.basis(len(v));
            else if (k == "aspect") s.aspect(f);
            else if (k == "items") s.alignItems(align(v));
            else if (k == "self") s.alignSelf(align(v));
            else if (k == "content") s.alignContent(align(v));
            else if (k == "justify") s.justifyContent(align(v));
            else if (k == "gap") s.gap(len(v));
            else if (k == "gapx") s.gapX(len(v));
            else if (k == "gapy") s.gapY(len(v));
            else if (k == "w") s.w(len(v));
            else if (k == "h") s.h(len(v));
            else if (k == "minw") s.minW(len(v));
            else if (k == "maxw") s.maxW(len(v));
            else if (k == "minh") s.minH(len(v));
            else if (k == "maxh") s.maxH(len(v));
            else if (k == "m") s.m(len(v));
            else if (k == "mt") s.mt(len(v));
            else if (k == "mr") s.mr(len(v));
            else if (k == "mb") s.mb(len(v));
            else if (k == "ml") s.ml(len(v));
            else if (k == "mx") s.mx(len(v));
            else if (k == "my") s.my(len(v));
            else if (k == "p") s.p(len(v));
            else if (k == "pt") s.pt(len(v));
            else if (k == "pr") s.pr(len(v));
            else if (k == "pb") s.pb(len(v));
            else if (k == "pl") s.pl(len(v));
            else if (k == "px") s.px(len(v));
            else if (k == "py") s.py(len(v));
            else if (k == "b") s.border(f);
            else if (k == "bt") s.borderT(f);
            else if (k == "br") s.borderR(f);
            else if (k == "bb") s.borderB(f);
            else if (k == "bl") s.borderL(f);
            else if (k == "top") s.top(len(v));
            else if (k == "right") s.right(len(v));
            else if (k == "bottom") s.bottom(len(v));
            else if (k == "left") s.left(len(v));
            else if (k == "text")
            {
                if (isText) *isText = true;
                if (text)
                {
                    text->words.clear();
                    const char* q = v.c_str();
                    while (*q != 0)
                    {
                        char* qe = nullptr;
                        text->words.push_back(std::strtof(q, &qe));
                        q = (*qe == ',') ? qe + 1 : qe;
                    }
                }
            }
            else if (k == "lh") { if (text) text->lh = f; }
            else return false;
        }
        return true;
    }
}

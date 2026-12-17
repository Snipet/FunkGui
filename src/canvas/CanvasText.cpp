#include <funkgui/canvas/Canvas.h>

#include <funkgui/text/TextFit.h>

#include "../text/FontsDetail.h"
#include "Finite.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

// Canvas::text in a loaded face (v0.29.0; canvas/Canvas.h, canvas/PrimList.h TextRun): the registry lays the glyphs out
// and places them in the dynamic atlas (src/text/Fonts.cpp); this file cuts them to the clip in force, as popClip cuts
// a text primitive, and records the run at its place in the order.

namespace funkgui
{
    namespace
    {
        uint32_t pack(Col c) noexcept
        {
            return static_cast<uint32_t>(c.r) | (static_cast<uint32_t>(c.g) << 8) | (static_cast<uint32_t>(c.b) << 16)
                 | (static_cast<uint32_t>(c.a) << 24);
        }

        // Canvas.cpp's countMissing: an undecodable sequence is listed as U+FFFD.
        void countMissing(void* ctx, uint32_t cp) noexcept
        {
            PrimList& l = *static_cast<PrimList*>(ctx);
            ++l.missingGlyphs;
            const uint32_t v = cp == 0 ? 0xFFFDu : cp;
            for (uint32_t& slot : l.missingFirst)
            {
                if (slot == v)
                    return;
                if (slot == 0)
                {
                    slot = v;
                    return;
                }
            }
        }

        // popClip's interpolation of a local coordinate at q between the quad's edges q0 and q1.
        float lerpAt(double q, float q0, float q1, float l0, float l1) noexcept
        {
            const double t = (q - static_cast<double>(q0)) / (static_cast<double>(q1) - static_cast<double>(q0));
            return static_cast<float>(static_cast<double>(l0) + (static_cast<double>(l1) - static_cast<double>(l0)) * t);
        }
    }

    void Canvas::textRun(const char* s, float x, float y, const TextStyle& st, Col c, Align align)
    {
        if (s == nullptr)
            return;
        if (align != Align::left)
        {
            const float w = text::width(atlas_, s, st);
            x -= (align == Align::centre) ? w * 0.5f : w;
        }
        std::vector<RunGlyph>& glyphs = list_.runGlyphs;
        const std::size_t first = glyphs.size();
        TextRun r;
        r.atlas = fonts::detail::layout(s, x, y, st, glyphs, &countMissing, &list_);
        if (glyphs.size() == first)
            return;                                      // nothing drawn (blank, or every codepoint missing)
        // v0.29.0: a glyph or a feather that is not finite (an overflow, px 0) refuses the call (canvas/Canvas.h).
        const float scale = st.px / FontAtlasSdf::kBasePx;
        const float aa = 1.0f / (list_.info.dpi * 2.0f * static_cast<float>(FontAtlasSdf::kSpread) * scale);
        bool finite = detail::allFinite(aa, st.weight, list_.info.textGamma);
        for (std::size_t i = first; i < glyphs.size() && finite; ++i)
        {
            const RunGlyph& g = glyphs[i];
            finite = detail::allFinite(g.x0, g.y0, g.x1, g.y1, g.u0, g.v0, g.u1, g.v1);
        }
        if (!finite)
        {
            glyphs.resize(first);
            reject();
            return;
        }

        // The clip in force: the innermost one that took effect (each is already the intersection of those around it).
        if (clipDepth_ > 0)
        {
            const Rect& clip = clips_[static_cast<std::size_t>(std::min(clipDepth_, kMaxClips) - 1)].r;
            const double cx0 = clip.x, cy0 = clip.y;
            const double cx1 = static_cast<double>(clip.x) + static_cast<double>(clip.w);
            const double cy1 = static_cast<double>(clip.y) + static_cast<double>(clip.h);
            std::size_t keep = first;
            for (std::size_t i = first; i < glyphs.size(); ++i)
            {
                const RunGlyph o = glyphs[i];
                RunGlyph g = o;
                const bool outside = !(g.x1 > cx0) || !(g.x0 < cx1) || !(g.y1 > cy0) || !(g.y0 < cy1);
                if (outside || clip.isEmpty())
                    continue;
                if (g.x0 < cx0)
                {
                    g.u0 = lerpAt(cx0, o.x0, o.x1, o.u0, o.u1);
                    g.x0 = static_cast<float>(cx0);
                }
                if (g.x1 > cx1)
                {
                    g.u1 = lerpAt(cx1, o.x0, o.x1, o.u0, o.u1);
                    g.x1 = static_cast<float>(cx1);
                }
                if (g.y0 < cy0)
                {
                    g.v0 = lerpAt(cy0, o.y0, o.y1, o.v0, o.v1);
                    g.y0 = static_cast<float>(cy0);
                }
                if (g.y1 > cy1)
                {
                    g.v1 = lerpAt(cy1, o.y0, o.y1, o.v0, o.v1);
                    g.y1 = static_cast<float>(cy1);
                }
                glyphs[keep++] = g;
            }
            glyphs.resize(keep);
            if (keep == first)
                return;                                  // clipped away: nothing recorded
            r.clip = clip;
            r.clipped = true;
        }

        float bx0 = glyphs[first].x0, by0 = glyphs[first].y0, bx1 = glyphs[first].x1, by1 = glyphs[first].y1;
        for (std::size_t i = first + 1; i < glyphs.size(); ++i)
        {
            bx0 = std::min(bx0, glyphs[i].x0);
            by0 = std::min(by0, glyphs[i].y0);
            bx1 = std::max(bx1, glyphs[i].x1);
            by1 = std::max(by1, glyphs[i].y1);
        }
        if (!detail::allFinite(bx1 - bx0, by1 - by0))
        {
            glyphs.resize(first);                        // v0.29.0: bounds that overflow (canvas/Canvas.h)
            reject();
            return;
        }
        r.at = static_cast<uint32_t>(list_.prims.size());
        r.shaderAt = static_cast<uint32_t>(list_.shaders.size());
        r.imageAt = static_cast<uint32_t>(list_.images.size());
        r.gradientAt = static_cast<uint32_t>(list_.gradients.size());
        r.first = static_cast<uint32_t>(first);
        r.count = static_cast<uint32_t>(glyphs.size() - first);
        r.font = st.font;
        r.colour = pack(c);
        r.weight = st.weight;
        r.aa = aa;
        r.gamma = list_.info.textGamma;
        r.bounds = { bx0, by0, bx1 - bx0, by1 - by0 };
        r.live = live_;
        r.tag = tag_;
        list_.textRuns.push_back(r);
    }
}

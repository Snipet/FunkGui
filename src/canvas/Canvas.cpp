#include <funkgui/canvas/Canvas.h>

#include <funkgui/canvas/Images.h>
#include <funkgui/text/TextFit.h>

#include "../text/FontsDetail.h"
#include "Finite.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The CPU recorder's HR half (02 §3.3): begin/end, the tag and live state, and HR's primitives with SdfCanvas.cpp's
// arithmetic kept expression for expression (the snapshot's gpu/SdfCanvas.cpp:95-260), so the six vertices
// canvas/Expand.h rebuilds from each Prim are bit-identical to the ones HR pushed for the same call
// (fg.canvas.expansion proves it per kind). HR's local-coordinate corners are (d0.x, d0.y), (e0.x, d0.y),
// (e0.x, e0.y), (d0.x, e0.y) for every kind, so a Prim stores the TL and BR corners and nothing is lost. G4's shapes
// (area, areaStrip, polyline, disc, dotted, axis) live in CanvasShapes.cpp and append through emit() as well.

namespace funkgui
{
    namespace
    {
        // HR SdfCanvas.cpp's pack(): RGBA8 as r | g<<8 | b<<16 | a<<24.
        uint32_t pack(Col c) noexcept
        {
            return static_cast<uint32_t>(c.r)
                 | (static_cast<uint32_t>(c.g) << 8)
                 | (static_cast<uint32_t>(c.b) << 16)
                 | (static_cast<uint32_t>(c.a) << 24);
        }

        bool isDigit(uint32_t cp) noexcept { return cp >= '0' && cp <= '9'; }

        // What an undecodable byte sequence is recorded as among the missing codepoints (0 marks an empty slot).
        constexpr uint32_t kReplacement = 0xFFFDu;

        void countMissing(PrimList& l, uint32_t cp) noexcept
        {
            ++l.missingGlyphs;
            const uint32_t v = cp == 0 ? kReplacement : cp;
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
    }

    Canvas::Canvas(const FontAtlasSdf& atlas) : atlas_(atlas) {}

    void Canvas::begin(const FrameInfo& info)
    {
        fonts::detail::frameBegin();                     // v0.29.0: the dynamic atlas is rebuilt here when full
        list_.clear();
        list_.info = info;
        clipDepth_ = 0;                                  // a clip left open by the last frame is dropped
        // HR begin(): a scale that is not a usable positive number draws at 1x instead of dividing by ~0.
        if (!(list_.info.dpi > 0.05f) || !std::isfinite(list_.info.dpi))   // v0.29.0: an infinite one too
            list_.info.dpi = 1.0f;
        if (!std::isfinite(list_.info.textGamma))
            list_.info.textGamma = 1.0f;                 // v0.29.0: else every glyph's gamma would be NaN
        callDepth_ = 0;
        refused_ = false;
    }

    const PrimList& Canvas::end()
    {
        while (clipDepth_ > 0)
            popClip();                                   // clips still open close here
        return list_;
    }

    // ---- v0.9.0: clipping -------------------------------------------------------------------------------------------

    void Canvas::pushClip(const Rect& r)
    {
        if (clipDepth_ >= kMaxClips)
        {
            ++clipDepth_;                                // ignored, and so is its pop
            return;
        }
        Rect c = r;
        if (!detail::finiteRect(r))
        {
            c = Rect{};                                  // v0.29.0: an empty clip (what a NaN clip always did)
            reject();
        }
        if (clipDepth_ > 0)
        {
            // Intersect with the enclosing clip, so a pop never has to look outwards.
            const Rect& o = clips_[static_cast<std::size_t>(clipDepth_ - 1)].r;
            const float x0 = std::max(c.x, o.x), y0 = std::max(c.y, o.y);
            const float x1 = std::min(c.right(), o.right()), y1 = std::min(c.bottom(), o.bottom());
            c = { x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) };
        }
        clips_[static_cast<std::size_t>(clipDepth_)] = { c, list_.prims.size() };
        ++clipDepth_;
    }

    void Canvas::popClip()
    {
        if (clipDepth_ <= 0)
            return;                                      // unmatched: nothing to close
        --clipDepth_;
        if (clipDepth_ >= kMaxClips)
            return;                                      // the matching push was ignored
        const Clip& clip = clips_[static_cast<std::size_t>(clipDepth_)];
        const double cx0 = clip.r.x, cy0 = clip.r.y;
        const double cx1 = static_cast<double>(clip.r.x) + static_cast<double>(clip.r.w);
        const double cy1 = static_cast<double>(clip.r.y) + static_cast<double>(clip.r.h);

        // One local coordinate at a quad position q between the quad's edges q0 and q1, where it runs from l0 to l1: the
        // interpolation the rasterisers do per sample, in double so the new corner is the nearest float to it.
        const auto lerpAt = [](double q, float q0, float q1, float l0, float l1) noexcept {
            const double t = (q - static_cast<double>(q0)) / (static_cast<double>(q1) - static_cast<double>(q0));
            return static_cast<float>(static_cast<double>(l0) + (static_cast<double>(l1) - static_cast<double>(l0)) * t);
        };

        // v0.19.0: the shader draws recorded inside this clip sit between its primitives; as those are dropped each
        // draw's position follows (it keeps the primitives before it that survive). They are the tail of the vector
        // whose `at` lies past clip.first (at never decreases along it); a draw at clip.first itself stays put.
        // v0.20.0: the image draws likewise.
        std::vector<ShaderDraw>& shaders = list_.shaders;
        std::size_t s = shaders.size();
        while (s > 0 && shaders[s - 1].at > clip.first)
            --s;
        std::vector<ImageDraw>& images = list_.images;
        std::size_t m = images.size();
        while (m > 0 && images[m - 1].at > clip.first)
            --m;
        // v0.29.0: the gradient draws likewise.
        std::vector<GradientDraw>& gradients = list_.gradients;
        std::size_t g = gradients.size();
        while (g > 0 && gradients[g - 1].at > clip.first)
            --g;
        // v0.29.0: the text runs likewise (their glyphs were cut when recorded).
        std::vector<TextRun>& runs = list_.textRuns;
        std::size_t t = runs.size();
        while (t > 0 && runs[t - 1].at > clip.first)
            --t;

        std::vector<Prim>& prims = list_.prims;
        std::size_t keep = clip.first;
        for (std::size_t i = clip.first; i < prims.size(); ++i)
        {
            for (; s < shaders.size() && shaders[s].at <= i; ++s)
                shaders[s].at = static_cast<uint32_t>(keep);
            for (; m < images.size() && images[m].at <= i; ++m)
                images[m].at = static_cast<uint32_t>(keep);
            for (; g < gradients.size() && gradients[g].at <= i; ++g)
                gradients[g].at = static_cast<uint32_t>(keep);
            for (; t < runs.size() && runs[t].at <= i; ++t)
                runs[t].at = static_cast<uint32_t>(keep);
            Prim p = prims[i];
            const bool outside = !(p.x1 > cx0) || !(p.x0 < cx1) || !(p.y1 > cy0) || !(p.y0 < cy1);
            if (outside || clip.r.isEmpty())
                continue;                                // wholly outside (or not finite): dropped
            if (p.x0 < cx0)
            {
                p.d0[0] = lerpAt(cx0, p.x0, p.x1, p.d0[0], p.e0[0]);
                p.x0 = static_cast<float>(cx0);
            }
            if (p.x1 > cx1)
            {
                p.e0[0] = lerpAt(cx1, prims[i].x0, p.x1, prims[i].d0[0], p.e0[0]);
                p.x1 = static_cast<float>(cx1);
            }
            if (p.y0 < cy0)
            {
                p.d0[1] = lerpAt(cy0, p.y0, p.y1, p.d0[1], p.e0[1]);
                p.y0 = static_cast<float>(cy0);
            }
            if (p.y1 > cy1)
            {
                p.e0[1] = lerpAt(cy1, prims[i].y0, p.y1, prims[i].d0[1], p.e0[1]);
                p.y1 = static_cast<float>(cy1);
            }
            prims[keep++] = p;
        }
        for (; s < shaders.size(); ++s)
            shaders[s].at = static_cast<uint32_t>(keep); // recorded after the clip's last primitive
        for (; m < images.size(); ++m)
            images[m].at = static_cast<uint32_t>(keep);
        for (; g < gradients.size(); ++g)
            gradients[g].at = static_cast<uint32_t>(keep);
        for (; t < runs.size(); ++t)
            runs[t].at = static_cast<uint32_t>(keep);
        prims.resize(keep);                              // shrinking keeps the capacity
    }

    bool Canvas::clipFor(const Rect& r, Rect& clip, bool& clipped) const noexcept
    {
        clipped = false;
        clip = {};
        if (clipDepth_ <= 0)
            return true;
        // The innermost clip that took effect: each is already intersected with the ones around it, and a push beyond
        // kMaxClips was ignored.
        const int top = std::min(clipDepth_, kMaxClips) - 1;
        const Rect& c = clips_[static_cast<std::size_t>(top)].r;
        const float x0 = std::max(r.x, c.x), y0 = std::max(r.y, c.y);
        const float x1 = std::min(r.right(), c.right()), y1 = std::min(r.bottom(), c.bottom());
        if (c.isEmpty() || !(x1 > x0) || !(y1 > y0))
            return false;                                // clipped away: nothing to draw
        clip = c;
        clipped = true;
        return true;
    }

    // ---- v0.19.0: shader draws --------------------------------------------------------------------------------------

    void Canvas::shader(uint32_t id, const Rect& r, const float* params, int nParams)
    {
        if (!detail::finiteRect(r))
        {
            reject();                                    // v0.29.0: counted (canvas/Canvas.h)
            return;
        }
        if (r.isEmpty())
            return;
        const int n = params == nullptr ? 0 : std::clamp(nParams, 0, ShaderDraw::kMaxParams);
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(params[i]))
            {
                reject();                                // v0.29.0: a parameter that is not finite
                return;
            }
        ShaderDraw d;
        if (!clipFor(r, d.clip, d.clipped))
            return;                                      // clipped away: nothing to draw, nothing recorded
        d.id = id;
        d.at = static_cast<uint32_t>(list_.prims.size());
        d.rect = r;
        d.live = live_;
        d.tag = tag_;
        for (int i = 0; i < n; ++i)
            d.params[i] = params[i];
        list_.shaders.push_back(d);
    }

    // ---- v0.20.0: images -------------------------------------------------------------------------------------------

    void Canvas::image(uint32_t id, const Rect& dst, float radius, float opacity, const Rect& uv)
    {
        if (!detail::finiteRect(dst))
        {
            reject();                                    // v0.29.0: counted (canvas/Canvas.h)
            return;
        }
        if (dst.isEmpty())
            return;
        // uv inside 0..1; a coordinate that is not finite makes it the whole picture.
        Rect u{ 0.0f, 0.0f, 1.0f, 1.0f };
        if (std::isfinite(uv.x) && std::isfinite(uv.y) && std::isfinite(uv.w) && std::isfinite(uv.h))
        {
            const float u0 = std::clamp(uv.x, 0.0f, 1.0f), v0 = std::clamp(uv.y, 0.0f, 1.0f);
            const float u1 = std::clamp(uv.x + uv.w, 0.0f, 1.0f), v1 = std::clamp(uv.y + uv.h, 0.0f, 1.0f);
            u = { u0, v0, u1 - u0, v1 - v0 };
        }
        if (u.isEmpty())
            return;
        if (!images::has(id))
        {
            ++list_.missingImages;                       // the registry has no such picture: nothing to draw
            return;
        }
        ImageDraw d;
        if (!clipFor(dst, d.clip, d.clipped))
            return;                                      // clipped away: nothing to draw, nothing recorded
        d.id = id;
        d.at = static_cast<uint32_t>(list_.prims.size());
        d.shaderAt = static_cast<uint32_t>(list_.shaders.size());
        d.dst = dst;
        d.uv = u;
        d.radius = std::isfinite(radius) && radius > 0.0f ? radius : 0.0f;
        d.opacity = std::isfinite(opacity) ? std::clamp(opacity, 0.0f, 1.0f) : 0.0f;
        d.live = live_;
        d.tag = tag_;
        list_.images.push_back(d);
    }

    int Canvas::clipDepth() const noexcept { return clipDepth_; }

    Canvas::ClipScope::ClipScope(Canvas& canvas, const Rect& r) : c(canvas) { c.pushClip(r); }

    Canvas::ClipScope::~ClipScope() { c.popClip(); }

    // ---- v0.29.0: refused calls (canvas/Canvas.h, "values that are not finite") -------------------------------------

    Canvas::Call::Call(Canvas& canvas) noexcept
        : c(canvas), first(canvas.list_.prims.size()), outer(canvas.callDepth_ == 0)
    {
        if (outer)
            c.refused_ = false;
        ++c.callDepth_;
    }

    Canvas::Call::~Call()
    {
        --c.callDepth_;
        if (!outer)
            return;
        std::vector<Prim>& prims = c.list_.prims;
        bool bad = c.refused_;
        for (std::size_t i = first; i < prims.size() && !bad; ++i)
            bad = !detail::finitePrim(prims[i]);
        c.refused_ = false;
        if (!bad)
            return;
        if (prims.size() > first)
            prims.resize(first);                         // shrinking keeps the capacity
        ++c.list_.rejected;
    }

    void Canvas::reject() noexcept
    {
        if (callDepth_ > 0)
            refused_ = true;
        else
            ++list_.rejected;
    }

    uint32_t Canvas::rejected() const noexcept { return list_.rejected; }

    Prim& Canvas::emit(PrimKind kind)
    {
        Prim& p = list_.prims.emplace_back();            // value-initialised: every field 0
        p.d2[2] = static_cast<float>(static_cast<uint8_t>(kind));
        p.d2[3] = live_ ? static_cast<float>(pflag::live) : 0.0f;
        p.tag = tag_;
        return p;
    }

    // ---- HR primitives (SdfCanvas.cpp:95-260) -----------------------------------------------------------------------

    void Canvas::rrect(float x, float y, float w, float h, float radius, Col fill, float borderW, Col border,
                       float softness)
    {
        const Call call(*this);
        rrect4(x, y, w, h, radius, radius, radius, radius, fill, borderW, border, softness);
    }

    void Canvas::rrect4(float x, float y, float w, float h, float rTL, float rTR, float rBR, float rBL, Col fill,
                        float borderW, Col border, float softness)
    {
        const Call call(*this);
        if (!detail::allFinite(x, y, w, h, rTL, rTR, rBR, rBL, borderW, softness))
        {
            reject();                                    // v0.29.0 (canvas/Canvas.h)
            return;
        }
        if (!(w > 0.0f) || !(h > 0.0f))
            return;

        const float hw = w * 0.5f, hh = h * 0.5f;
        const float pad = 1.5f + softness;               // AA / glow apron

        Prim& p = emit(PrimKind::rrect);
        p.c0 = pack(fill);
        p.c1 = pack(border);
        p.d0[2] = hw;
        p.d0[3] = hh;
        p.d1[0] = rTL;
        p.d1[1] = rTR;
        p.d1[2] = rBR;
        p.d1[3] = rBL;
        p.d2[0] = borderW;
        p.d2[1] = softness;
        // HR's corners: a = (x - pad, y - pad) local (-hw - pad, -hh - pad), c = (x + w + pad, y + h + pad) local
        // (hw + pad, hh + pad); b and d mix them.
        p.x0 = x - pad;
        p.y0 = y - pad;
        p.x1 = x + w + pad;
        p.y1 = y + h + pad;
        p.d0[0] = -hw - pad;
        p.d0[1] = -hh - pad;
        p.e0[0] = hw + pad;
        p.e0[1] = hh + pad;
    }

    void Canvas::hairlineH(float x, float y, float w, Col c)
    {
        const Call call(*this);
        const float dpi = list_.info.dpi;
        const float t = 1.0f / dpi;                      // one device px
        rrect(x, std::floor(y * dpi) / dpi, w, t, 0.0f, c);
    }

    void Canvas::hairlineV(float x, float y, float h, Col c)
    {
        const Call call(*this);
        const float dpi = list_.info.dpi;
        const float t = 1.0f / dpi;
        rrect(std::floor(x * dpi) / dpi, y, t, h, 0.0f, c);
    }

    void Canvas::segment(float x0, float y0, float x1, float y1, float width, Col c, float softness)
    {
        const Call call(*this);
        if (!detail::allFinite(x0, y0, x1, y1, width, softness))
        {
            reject();                                    // v0.29.0 (canvas/Canvas.h)
            return;
        }
        if (!(width > 0.0f))
            return;
        const float r = width * 0.5f;
        const float pad = 1.5f + softness;
        // The quad is the segment's bounding box grown by the radius and the AA apron; local coordinates are relative
        // to its centre, and the endpoints travel in d1 in that same frame (HR).
        const float bx0 = std::min(x0, x1) - r, bx1 = std::max(x0, x1) + r;
        const float by0 = std::min(y0, y1) - r, by1 = std::max(y0, y1) + r;
        const float cx = (bx0 + bx1) * 0.5f, cy = (by0 + by1) * 0.5f;
        const float hw = (bx1 - bx0) * 0.5f, hh = (by1 - by0) * 0.5f;

        Prim& p = emit(PrimKind::segment);
        p.c0 = pack(c);
        p.c1 = p.c0;
        p.d0[2] = hw;
        p.d0[3] = hh;
        p.d1[0] = x0 - cx;
        p.d1[1] = y0 - cy;
        p.d1[2] = x1 - cx;
        p.d1[3] = y1 - cy;
        p.d2[0] = r;
        p.d2[1] = softness;
        p.x0 = bx0 - pad;
        p.y0 = by0 - pad;
        p.x1 = bx1 + pad;
        p.y1 = by1 + pad;
        p.d0[0] = -hw - pad;
        p.d0[1] = -hh - pad;
        p.e0[0] = hw + pad;
        p.e0[1] = hh + pad;
    }

    float Canvas::snapY(float y) const
    {
        const float dpi = list_.info.dpi;
        return std::floor(y * dpi + 0.5f) / dpi;
    }

    float Canvas::snapX(float x) const
    {
        const float dpi = list_.info.dpi;
        return std::floor(x * dpi + 0.5f) / dpi;
    }

    float Canvas::textWidth(const char* utf8, const TextStyle& st) const
    {
        return text::width(atlas_, utf8, st);          // the one definition (text/TextFit.h), so the two never drift
    }

    float Canvas::capCentreTop(float centreY, const TextStyle& st) const
    {
        if (st.font != 0)
        {
            const text::TextMetrics m = text::metrics(atlas_, st);   // v0.29.0: the style's face
            return centreY - (m.ascent - m.capHeight * 0.5f);
        }
        const float scale = st.px / FontAtlasSdf::kBasePx;
        // Top of the em box such that the cap band straddles centreY.
        return centreY - (atlas_.ascent() - atlas_.capHeight() * 0.5f) * scale;
    }

    float Canvas::sharedBaselineTop(float otherTop, const TextStyle& other, const TextStyle& mine) const
    {
        if (other.font != 0 || mine.font != 0)
            return otherTop + text::metrics(atlas_, other).ascent - text::metrics(atlas_, mine).ascent;   // v0.29.0
        return otherTop + (other.px - mine.px) * (atlas_.ascent() / FontAtlasSdf::kBasePx);
    }

    void Canvas::text(const char* s, float x, float y, const TextStyle& st, Col c, Align align)
    {
        const Call call(*this);
        if (s != nullptr && !detail::allFinite(x, y, st.px, st.tracking, st.weight))
        {
            reject();                                    // v0.29.0 (canvas/Canvas.h), before anything is counted
            return;
        }
        if (st.font != 0)
        {
            textRun(s, x, y, st, c, align);              // v0.29.0: a loaded face (src/canvas/CanvasText.cpp)
            return;
        }
        if (s == nullptr || !atlas_.baked())
            return;                                      // HR: no font, no text (and nothing counted)

        const auto& f = atlas_;
        const float scale = st.px / FontAtlasSdf::kBasePx;

        if (align != Align::left)
        {
            const float w = textWidth(s, st);
            x -= (align == Align::centre) ? w * 0.5f : w;
        }

        // One physical pixel expressed in field units, given how far the distance range is being scaled at this size
        // (HR: computed here rather than from fwidth() in the shader).
        const float aa = 1.0f / (list_.info.dpi * 2.0f * static_cast<float>(FontAtlasSdf::kSpread) * scale);

        const float digit = f.maxDigitAdvance() * scale;
        const uint32_t col = pack(c);
        const float gamma = list_.info.textGamma;
        float pen = x;
        const float base = y + f.ascent() * scale;

        for (const char* p = s; *p != 0;)
        {
            const uint32_t cp = text::decodeUtf8(p);
            if (cp == ' ')
            {
                pen += f.spaceAdvance() * scale + st.tracking;
                continue;
            }

            const auto* g = f.glyph(cp);
            if (g == nullptr)
            {
                countMissing(list_, cp);                 // HR dropped it silently (A §2.5); the dump reports it
                continue;
            }

            const bool tab = st.tabular && isDigit(cp);
            const float adv = tab ? digit : g->advance * scale;
            // Tabular figures share one advance so columns of numbers do not shimmer; each glyph is centred in it.
            const float slot = tab ? (digit - g->advance * scale) * 0.5f : 0.0f;

            const float gx = pen + slot + g->bx * scale;
            const float gy = base + g->by * scale;
            const float gw = g->w * scale;
            const float gh = g->h * scale;

            Prim& q = emit(PrimKind::text);
            q.c0 = col;
            q.c1 = col;
            q.d1[0] = st.weight;
            q.d1[1] = aa;
            q.d1[2] = gamma;
            q.x0 = gx;
            q.y0 = gy;
            q.x1 = gx + gw;
            q.y1 = gy + gh;
            q.d0[0] = g->u0;
            q.d0[1] = g->v0;
            q.e0[0] = g->u1;
            q.e0[1] = g->v1;

            pen += adv + st.tracking;
        }
    }

    // ---- tag and live state -----------------------------------------------------------------------------------------

    void Canvas::setTag(Tag t) { tag_ = t; }
    Tag  Canvas::tag() const { return tag_; }
    void Canvas::setLive(bool on) { live_ = on; }
    bool Canvas::live() const { return live_; }

    Canvas::Scope::Scope(Canvas& canvas, Tag tag, bool live) : c(canvas), t(canvas.tag()), l(canvas.live())
    {
        c.setTag(tag);
        c.setLive(live);
    }

    Canvas::Scope::~Scope()
    {
        c.setTag(t);
        c.setLive(l);
    }

    float Canvas::dpi() const { return list_.info.dpi; }

    int Canvas::missingGlyphs() const { return static_cast<int>(list_.missingGlyphs); }
}

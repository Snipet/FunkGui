#include <funkgui/canvas/Canvas.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Finite.h"

// v0.29.0: gradients (Canvas::gradient, a side draw beside the primitives as image draws are) and box shadows
// (Canvas::shadow, one soft rrect in the main batch). canvas/Canvas.h states both; canvas/PrimList.h GradientDraw
// has the colour rule.

namespace funkgui
{
    namespace
    {
        // canvas/Gradient.h's sanitising: false when there is nothing to draw.
        bool sanitise(const Gradient& in, Gradient& g) noexcept
        {
            g = in;
            const auto kind = static_cast<uint8_t>(in.kind);
            if (kind < static_cast<uint8_t>(Gradient::Kind::linear) || kind > static_cast<uint8_t>(Gradient::Kind::diamond))
                return false;
            if (static_cast<uint8_t>(in.spread) > static_cast<uint8_t>(Gradient::Spread::reflect))
                g.spread = Gradient::Spread::pad;
            const int n = std::min(static_cast<int>(in.count), Gradient::kMaxStops);
            if (n <= 0)
                return false;
            g.count = static_cast<uint8_t>(n);
            float last = 0.0f;
            for (int i = 0; i < Gradient::kMaxStops; ++i)
            {
                if (i >= n)
                {
                    g.stops[i] = Gradient::Stop{};    // the unused ones are zero, so a recorded draw compares by value
                    continue;
                }
                float at = in.stops[i].at;
                at = std::isfinite(at) ? std::clamp(at, 0.0f, 1.0f) : last;
                if (i > 0 && at < last)
                    at = last;                        // CSS's fix-up: never below an earlier position
                g.stops[i].at = at;
                last = at;
            }
            if (!std::isfinite(g.angle))
                g.angle = 180.0f;
            if (!std::isfinite(g.cx))
                g.cx = 0.5f;
            if (!std::isfinite(g.cy))
                g.cy = 0.5f;
            if (!std::isfinite(g.rx))
                g.rx = 0.5f;
            if (!std::isfinite(g.ry))
                g.ry = 0.5f;
            constexpr float kLeast = 1.0f / 1024.0f;
            if (g.kind == Gradient::Kind::radial || g.kind == Gradient::Kind::diamond)
                if (g.rx < kLeast || g.ry < kLeast)
                {
                    g.rx = std::max(g.rx, kLeast);
                    g.ry = std::max(g.ry, kLeast);
                    g.spread = Gradient::Spread::pad;
                }
            if (g.stops[n - 1].at - g.stops[0].at < 1.0e-6f)
                g.spread = Gradient::Spread::pad;
            return true;
        }

        float radiusOf(float r, float most) noexcept
        {
            return std::isfinite(r) && r > 0.0f ? std::min(r, most) : 0.0f;
        }

        // CSS Backgrounds 3, "corner shaping" of a spread shadow: the radius grows by the spread, less when it is
        // smaller than the spread (so a sharp corner stays sharp); a negative spread shrinks it, never below 0.
        float spreadRadius(float r, float spread) noexcept
        {
            if (!(r > 0.0f))
                return 0.0f;
            if (spread >= 0.0f)
            {
                const float ratio = r / std::max(spread, 1.0e-30f);
                if (ratio >= 1.0f || spread == 0.0f)
                    return r + spread;
                const float k = ratio - 1.0f;
                return r + spread * (1.0f + k * k * k);
            }
            return std::max(0.0f, r + spread);
        }

        // 1 - smoothstep(-s, s, d), the rrect's coverage (fs_ui.sc), in double.
        double coverage(double d, double s) noexcept
        {
            const double t = std::clamp((d + s) / (2.0 * s), 0.0, 1.0);
            return 1.0 - t * t * (3.0 - 2.0 * t);
        }
    }

    void Canvas::gradient(const Rect& r, const Gradient& g, float radius, float opacity)
    {
        gradient(r, g, radius, radius, radius, radius, opacity);
    }

    void Canvas::gradient(const Rect& r, const Gradient& g, float rTL, float rTR, float rBR, float rBL, float opacity)
    {
        if (!detail::finiteRect(r))
        {
            reject();                                    // v0.29.0: counted (canvas/Canvas.h)
            return;
        }
        if (r.isEmpty())
            return;
        GradientDraw d;
        if (!sanitise(g, d.gradient))
            return;
        if (!clipFor(r, d.clip, d.clipped))
            return;                                      // clipped away: nothing to draw, nothing recorded
        d.at = static_cast<uint32_t>(list_.prims.size());
        d.shaderAt = static_cast<uint32_t>(list_.shaders.size());
        d.imageAt = static_cast<uint32_t>(list_.images.size());
        d.rect = r;
        const float most = std::min(r.w, r.h) * 0.5f;
        d.radii[0] = radiusOf(rTL, most);
        d.radii[1] = radiusOf(rTR, most);
        d.radii[2] = radiusOf(rBR, most);
        d.radii[3] = radiusOf(rBL, most);
        d.opacity = std::isfinite(opacity) ? std::clamp(opacity, 0.0f, 1.0f) : 0.0f;
        d.live = live_;
        d.tag = tag_;
        list_.gradients.push_back(d);
    }

    void Canvas::shadow(const Rect& box, float radius, float dx, float dy, float blur, float spread, Col colour)
    {
        shadow(box, radius, radius, radius, radius, dx, dy, blur, spread, colour);
    }

    void Canvas::shadow(const Rect& box, float rTL, float rTR, float rBR, float rBL, float dx, float dy, float blur,
                        float spread, Col colour)
    {
        const Call call(*this);
        if (!detail::finiteRect(box) || !detail::allFinite(dx, dy, blur, spread))
        {
            reject();                                    // v0.29.0: counted (canvas/Canvas.h)
            return;
        }
        if (!(blur >= 0.0f) || colour.a == 0)
            return;
        const float x = box.x - spread + dx, y = box.y - spread + dy;
        const float w = box.w + 2.0f * spread, h = box.h + 2.0f * spread;
        if (!(w > 0.0f) || !(h > 0.0f) || !(box.w > 0.0f) || !(box.h > 0.0f))
            return;
        const float sigma = blur * 0.5f;
        const float most = std::min(w, h) * 0.5f;
        const float least = std::min(kShadowCornerPerSigma * sigma, most);
        const auto corner = [&](float r) noexcept
        {
            const float boxR = std::isfinite(r) && r > 0.0f ? std::min(r, std::min(box.w, box.h) * 0.5f) : 0.0f;
            return std::min(std::max(spreadRadius(boxR, spread), least), most);
        };
        const float soft = kShadowSoftPerSigma * sigma;
        Col c = colour;
        if (sigma > 0.0f)
        {
            // The Gaussian's value at the box's centre against the rrect's own there (its distance is -min(hw, hh)).
            const double s2 = static_cast<double>(sigma) * std::sqrt(2.0);
            const double peak = std::erf(static_cast<double>(w) * 0.5 / s2) * std::erf(static_cast<double>(h) * 0.5 / s2);
            const double own = coverage(-static_cast<double>(most), static_cast<double>(soft));
            const double scale = own > 0.0 ? std::min(1.0, peak / own) : 1.0;
            c.a = static_cast<uint8_t>(std::lround(static_cast<double>(colour.a) * scale));
            if (c.a == 0)
                return;
        }
        rrect4(x, y, w, h, corner(rTL), corner(rTR), corner(rBR), corner(rBL), c, 0.0f, Col{}, soft);
    }
}

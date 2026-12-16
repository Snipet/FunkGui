#include <funkgui/canvas/FrameCompare.h>

#include <cstddef>
#include <cstring>

// sameDrawing (canvas/FrameCompare.h). Floats are compared by their bits through memcmp: exact, NaN-safe, and free of
// -Wfloat-equal, which a consumer's target may apply to FunkGui's sources. Prim is 84 bytes with no padding (Prim.h's
// static_assert), so a whole primitive vector is one memcmp; shader and image draws are compared field by field, which
// leaves out their tags and live flags (no sink draws them) and holds whatever their layout.

namespace funkgui
{
    namespace
    {
        template <typename T> bool sameBits(const T& a, const T& b) noexcept
        {
            return std::memcmp(&a, &b, sizeof(T)) == 0;
        }

        bool sameRect(const Rect& a, const Rect& b) noexcept
        {
            return sameBits(a.x, b.x) && sameBits(a.y, b.y) && sameBits(a.w, b.w) && sameBits(a.h, b.h);
        }

        bool sameShader(const ShaderDraw& a, const ShaderDraw& b) noexcept
        {
            return a.id == b.id && a.at == b.at && sameRect(a.rect, b.rect) && sameRect(a.clip, b.clip)
                && a.clipped == b.clipped && std::memcmp(a.params, b.params, sizeof a.params) == 0;
        }

        bool sameImage(const ImageDraw& a, const ImageDraw& b) noexcept
        {
            return a.id == b.id && a.at == b.at && a.shaderAt == b.shaderAt && sameRect(a.dst, b.dst)
                && sameRect(a.uv, b.uv) && sameBits(a.radius, b.radius) && sameBits(a.opacity, b.opacity)
                && sameRect(a.clip, b.clip) && a.clipped == b.clipped;
        }

        // v0.29.0. The gradient by its fields' bits (Gradient's operator== compares floats by value).
        bool sameGradient(const GradientDraw& a, const GradientDraw& b) noexcept
        {
            const Gradient& x = a.gradient;
            const Gradient& y = b.gradient;
            if (x.kind != y.kind || x.spread != y.spread || x.count != y.count || !sameBits(x.angle, y.angle)
                || !sameBits(x.cx, y.cx) || !sameBits(x.cy, y.cy) || !sameBits(x.rx, y.rx) || !sameBits(x.ry, y.ry))
                return false;
            for (int i = 0; i < x.count && i < Gradient::kMaxStops; ++i)
            {
                const Gradient::Stop& s = x.stops[i];
                const Gradient::Stop& t = y.stops[i];
                if (!sameBits(s.at, t.at) || s.col.r != t.col.r || s.col.g != t.col.g || s.col.b != t.col.b
                    || s.col.a != t.col.a)
                    return false;
            }
            return a.at == b.at && a.shaderAt == b.shaderAt && a.imageAt == b.imageAt && sameRect(a.rect, b.rect)
                && std::memcmp(a.radii, b.radii, sizeof a.radii) == 0 && sameBits(a.opacity, b.opacity)
                && sameRect(a.clip, b.clip) && a.clipped == b.clipped;
        }
    }

    bool sameDrawing(const PrimList& a, const PrimList& b) noexcept
    {
        const FrameInfo& x = a.info;
        const FrameInfo& y = b.info;
        if (x.logicalW != y.logicalW || x.logicalH != y.logicalH || !sameBits(x.dpi, y.dpi)
            || x.clear.r != y.clear.r || x.clear.g != y.clear.g || x.clear.b != y.clear.b || x.clear.a != y.clear.a
            || !sameBits(x.textGamma, y.textGamma))
            return false;
        if ((!a.shaders.empty() || !b.shaders.empty()) && !sameBits(x.seconds, y.seconds))
            return false;

        if (a.prims.size() != b.prims.size() || a.shaders.size() != b.shaders.size()
            || a.images.size() != b.images.size() || a.gradients.size() != b.gradients.size())
            return false;
        if (!a.prims.empty() && std::memcmp(a.prims.data(), b.prims.data(), a.prims.size() * sizeof(Prim)) != 0)
            return false;
        for (std::size_t i = 0; i < a.shaders.size(); ++i)
            if (!sameShader(a.shaders[i], b.shaders[i]))
                return false;
        for (std::size_t i = 0; i < a.images.size(); ++i)
            if (!sameImage(a.images[i], b.images[i]))
                return false;
        for (std::size_t i = 0; i < a.gradients.size(); ++i)
            if (!sameGradient(a.gradients[i], b.gradients[i]))
                return false;
        // v0.29.0: text runs and their glyphs (a RunGlyph has no padding: compared byte for byte).
        if (a.textRuns.size() != b.textRuns.size() || a.runGlyphs.size() != b.runGlyphs.size())
            return false;
        for (std::size_t i = 0; i < a.textRuns.size(); ++i)
        {
            const TextRun& r = a.textRuns[i];
            const TextRun& t = b.textRuns[i];
            if (r.at != t.at || r.shaderAt != t.shaderAt || r.imageAt != t.imageAt || r.gradientAt != t.gradientAt
                || r.first != t.first || r.count != t.count || r.font != t.font || r.colour != t.colour
                || !sameBits(r.weight, t.weight) || !sameBits(r.aa, t.aa) || !sameBits(r.gamma, t.gamma)
                || r.atlas != t.atlas || !sameRect(r.clip, t.clip) || r.clipped != t.clipped)
                return false;
        }
        if (!a.runGlyphs.empty()
            && std::memcmp(a.runGlyphs.data(), b.runGlyphs.data(), a.runGlyphs.size() * sizeof(RunGlyph)) != 0)
            return false;
        return true;
    }
}

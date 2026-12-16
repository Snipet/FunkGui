#pragma once

// A gradient (v0.29.0): what Canvas::gradient() fills a rounded rectangle with, and what a ui::Style's background may
// be. Plain data, trivially copyable, compared by value; no GPU and no allocation. canvas/PrimList.h GradientDraw
// states the colour rule every sink draws by; this is what the fields mean.
//
// The geometry is relative to the rectangle it fills (its box, w x h logical px), as CSS's gradients are, so one
// Gradient serves a box of any size. Each kind gives every point of the box a gradient parameter t:
// - linear: `angle` is CSS's, in degrees: 0 runs to the top, 90 to the right, 180 (the default) to the bottom. The
//   gradient line passes through the box's centre in the direction (sin a, -cos a) (y down) and its length is CSS's,
//   L = |w sin a| + |h cos a|, so t = 0 and t = 1 land on the corners the line points away from and towards:
//   t = dot(p - centre, direction) / L + 0.5.
// - radial: an ellipse centred at (cx, cy), fractions of the box's width and height, with radii rx and ry, fractions
//   of the box's width and height too (0.5, 0.5: the ellipse inscribed in the box). t = the length of
//   ((x - cx w) / (rx w), (y - cy h) / (ry h)): 0 at the centre, 1 on the ellipse. (CSS's default size is
//   farthest-corner; here the radii are always explicit.)
// - conic: around (cx, cy) (fractions of the box), t = the angle clockwise from `angle` degrees (0 is up, 90 is
//   right), in turns, 0..1; measured in logical px, so the angles are true angles on screen whatever the box's
//   aspect (CSS's). t is 0 at the centre itself.
// - diamond: as radial, with the distance |dx| / rx + |dy| / ry (in the box's fractions): straight-edged rings.
// Stops are positions along t with a colour; colours are interpolated in the stored (gamma-encoded) space with
// premultiplied alpha, as CSS does by default. Between two stops at one position the colour changes at once (a hard
// stop). Outside the first and last stop, `spread` decides: pad holds the end colours; repeat tiles the stops with the
// period last - first, starting at the first stop (CSS's repeating-*-gradient: stops 0 and 0.25 repeat four times
// along the line); reflect tiles them likewise, every other period mirrored (SVG's spreadMethod="reflect"). With
// stops at 0 and 1 the period is the whole line.
//
// What Canvas::gradient() makes of the fields (what it records, so every sink and the dump see only these):
// - a kind or spread outside its enum is none (nothing recorded) or pad; count is clamped to kMaxStops; count 0
//   records nothing, one stop is a flat colour;
// - a stop position is clamped to 0..1 (not finite: the previous stop's, 0 for the first), and one below an earlier
//   one is raised to the largest earlier position (CSS's fix-up), so the recorded stops ascend;
// - repeat and reflect with a period below 1e-6 (every stop at one position) pad instead;
// - an angle that is not finite is 180; a centre coordinate that is not finite is 0.5; a radius that is not finite
//   is 0.5, and one below 1 / 1024 is 1 / 1024 (and the spread is then pad: a degenerate ellipse is not tiled).
//
// Kind::none is "no gradient": a default-constructed Gradient, which draws nothing.

#include <funkgui/core/Col.h>

#include <cstdint>
#include <initializer_list>

namespace funkgui
{
    struct Gradient
    {
        enum class Kind : uint8_t { none, linear, radial, conic, diamond };
        enum class Spread : uint8_t { pad, repeat, reflect };

        static constexpr int kMaxStops = 8;

        struct Stop
        {
            float at = 0.0f;                         // 0..1 along the gradient (t)
            Col   col{};

            constexpr bool operator==(const Stop& o) const noexcept
            {
                return at == o.at && col.r == o.col.r && col.g == o.col.g && col.b == o.col.b && col.a == o.col.a;
            }
        };

        Kind    kind = Kind::none;
        Spread  spread = Spread::pad;
        uint8_t count = 0;                           // stops in use, 0..kMaxStops
        float   angle = 180.0f;                      // linear: the direction; conic: the start. Degrees
        float   cx = 0.5f, cy = 0.5f;                // radial, conic, diamond: the centre, fractions of the box
        float   rx = 0.5f, ry = 0.5f;                // radial, diamond: the radii, fractions of the box
        Stop    stops[kMaxStops]{};

        constexpr bool isNone() const noexcept { return kind == Kind::none || count == 0; }

        // Stops beyond kMaxStops are dropped. Two colours alone run from 0 to 1.
        static constexpr Gradient linear(float angleDeg, std::initializer_list<Stop> s)
        {
            Gradient g = make(Kind::linear, s);
            g.angle = angleDeg;
            return g;
        }
        static constexpr Gradient linear(float angleDeg, Col from, Col to)
        {
            return linear(angleDeg, { { 0.0f, from }, { 1.0f, to } });
        }
        static constexpr Gradient radial(std::initializer_list<Stop> s, float centreX = 0.5f, float centreY = 0.5f,
                                         float radiusX = 0.5f, float radiusY = 0.5f)
        {
            Gradient g = make(Kind::radial, s);
            g.cx = centreX; g.cy = centreY; g.rx = radiusX; g.ry = radiusY;
            return g;
        }
        static constexpr Gradient radial(Col inner, Col outer)
        {
            return radial({ { 0.0f, inner }, { 1.0f, outer } });
        }
        static constexpr Gradient conic(float startDeg, std::initializer_list<Stop> s, float centreX = 0.5f,
                                        float centreY = 0.5f)
        {
            Gradient g = make(Kind::conic, s);
            g.angle = startDeg; g.cx = centreX; g.cy = centreY;
            return g;
        }
        static constexpr Gradient diamond(std::initializer_list<Stop> s, float centreX = 0.5f, float centreY = 0.5f,
                                          float radiusX = 0.5f, float radiusY = 0.5f)
        {
            Gradient g = make(Kind::diamond, s);
            g.cx = centreX; g.cy = centreY; g.rx = radiusX; g.ry = radiusY;
            return g;
        }

        constexpr Gradient withSpread(Spread s) const noexcept
        {
            Gradient g = *this;
            g.spread = s;
            return g;
        }

        constexpr bool operator==(const Gradient& o) const noexcept
        {
            if (kind != o.kind || spread != o.spread || count != o.count || angle != o.angle
                || cx != o.cx || cy != o.cy || rx != o.rx || ry != o.ry)
                return false;
            for (int i = 0; i < count; ++i)
                if (!(stops[i] == o.stops[i]))
                    return false;
            return true;
        }

    private:
        static constexpr Gradient make(Kind k, std::initializer_list<Stop> s)
        {
            Gradient g;
            g.kind = k;
            for (const Stop& st : s)
            {
                if (g.count >= kMaxStops)
                    break;
                g.stops[g.count++] = st;
            }
            return g;
        }
    };
}

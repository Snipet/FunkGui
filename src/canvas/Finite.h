#pragma once

// v0.29.0: the recorder's finiteness tests (canvas/Canvas.h, "values that are not finite"). Private to src/canvas/.

#include <funkgui/canvas/Prim.h>
#include <funkgui/core/Geometry.h>

#include <cmath>

namespace funkgui::detail
{
    template <typename... F>
    inline bool allFinite(F... v) noexcept
    {
        return (std::isfinite(static_cast<float>(v)) && ...);
    }

    // A rectangle whose fields and right and bottom edges are finite.
    inline bool finiteRect(const Rect& r) noexcept
    {
        return allFinite(r.x, r.y, r.w, r.h, r.x + r.w, r.y + r.h);
    }

    // Every float a sink reads of p (the quad, the varyings): 0 * v is 0 for a finite v and NaN otherwise, so one
    // comparison of the sum answers for all eighteen.
    inline bool finitePrim(const Prim& p) noexcept
    {
        float z = 0.0f * p.x0 + 0.0f * p.y0 + 0.0f * p.x1 + 0.0f * p.y1;
        for (int i = 0; i < 4; ++i)
            z += 0.0f * p.d0[i] + 0.0f * p.d1[i] + 0.0f * p.d2[i];
        z += 0.0f * p.e0[0] + 0.0f * p.e0[1];
        return z == 0.0f;
    }
}

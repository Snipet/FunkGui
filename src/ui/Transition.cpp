// ui/Transition.h: the easing curves.

#include <funkgui/ui/Transition.h>

namespace funkgui::ui
{
    namespace
    {
        // One coordinate of a cubic bezier from (0, 0) to (1, 1) with control values p1, p2 at parameter s.
        float bez(float p1, float p2, float s) noexcept
        {
            const float u = 1.0f - s;
            return 3.0f * u * u * s * p1 + 3.0f * u * s * s * p2 + s * s * s;
        }

        float cubic(float x1, float y1, float x2, float y2, float x) noexcept
        {
            // x(s) is monotonic for 0 <= x1, x2 <= 1: bisection, 24 steps (2^-24 in s).
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 24; ++i)
            {
                const float mid = 0.5f * (lo + hi);
                if (bez(x1, x2, mid) < x)
                    lo = mid;
                else
                    hi = mid;
            }
            return bez(y1, y2, 0.5f * (lo + hi));
        }
    }

    float easeValue(Easing e, float t) noexcept
    {
        if (!(t > 0.0f))
            return 0.0f;
        if (t >= 1.0f)
            return 1.0f;
        switch (e)
        {
            case Easing::linear:    return t;
            case Easing::ease:      return cubic(0.25f, 0.1f, 0.25f, 1.0f, t);
            case Easing::easeIn:    return cubic(0.42f, 0.0f, 1.0f, 1.0f, t);
            case Easing::easeOut:   return cubic(0.0f, 0.0f, 0.58f, 1.0f, t);
            case Easing::easeInOut: return cubic(0.42f, 0.0f, 0.58f, 1.0f, t);
        }
        return t;
    }
}

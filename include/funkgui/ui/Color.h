#pragma once

// Colour helpers for funkgui::ui (v0.29.0): CSS-style ways to write a funkgui::Col (8-bit RGBA, gamma-encoded, straight
// alpha). All constexpr. Channel values from fractions are rounded to the nearest of 0..255 (x * 255 + 0.5, clamped).
//
//   rgb(0x3b82f6)            opaque, 0xRRGGBB
//   rgba(0x3b82f680)         0xRRGGBBAA
//   rgba(59, 130, 246, 0.5f) channels 0..255, alpha 0..1
//   hsl(217, 0.91f, 0.6f)    hue in degrees (any value: taken modulo 360), saturation and lightness 0..1 (CSS's hsl())
//   hsla(217, 0.91f, 0.6f, 0.5f)
//   transparent(), black(), white()

#include <funkgui/core/Col.h>

#include <cstdint>

namespace funkgui::ui
{
    namespace detail
    {
        constexpr uint8_t unit8(float f) noexcept
        {
            const float v = f * 255.0f + 0.5f;
            return static_cast<uint8_t>(!(v > 0.0f) ? 0.0f : (v >= 255.0f ? 255.0f : v));
        }

        constexpr uint8_t clamp8(int v) noexcept
        {
            return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
        }

        // CSS Color 4's hsl-to-rgb: f(n) = l - a * max(-1, min(k - 3, 9 - k, 1)), k = (n + h / 30) mod 12.
        constexpr float hslChannel(float n, float h, float s, float l) noexcept
        {
            float k = n + h / 30.0f;
            while (k >= 12.0f) k -= 12.0f;
            const float a = s * (l < 1.0f - l ? l : 1.0f - l);
            float m = k - 3.0f;
            if (9.0f - k < m) m = 9.0f - k;
            if (1.0f < m) m = 1.0f;
            if (m < -1.0f) m = -1.0f;
            return l - a * m;
        }

        constexpr float clamp01(float v) noexcept { return !(v > 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v); }
    }

    constexpr Col rgb(uint32_t hex) noexcept
    {
        return { static_cast<uint8_t>((hex >> 16) & 0xFFu), static_cast<uint8_t>((hex >> 8) & 0xFFu),
                 static_cast<uint8_t>(hex & 0xFFu), 255 };
    }

    constexpr Col rgba(uint32_t hex) noexcept
    {
        return { static_cast<uint8_t>((hex >> 24) & 0xFFu), static_cast<uint8_t>((hex >> 16) & 0xFFu),
                 static_cast<uint8_t>((hex >> 8) & 0xFFu), static_cast<uint8_t>(hex & 0xFFu) };
    }

    constexpr Col rgba(int r, int g, int b, float alpha01) noexcept
    {
        return { detail::clamp8(r), detail::clamp8(g), detail::clamp8(b), detail::unit8(alpha01) };
    }

    constexpr Col hsla(float hueDeg, float sat01, float light01, float alpha01) noexcept
    {
        float h = hueDeg;
        if (!(h == h) || h > 1.0e6f || h < -1.0e6f) h = 0.0f;       // NaN, infinite or absurd hue: 0
        while (h < 0.0f) h += 360.0f;
        while (h >= 360.0f) h -= 360.0f;
        const float s = detail::clamp01(sat01), l = detail::clamp01(light01);
        return { detail::unit8(detail::hslChannel(0.0f, h, s, l)), detail::unit8(detail::hslChannel(8.0f, h, s, l)),
                 detail::unit8(detail::hslChannel(4.0f, h, s, l)), detail::unit8(alpha01) };
    }

    constexpr Col hsl(float hueDeg, float sat01, float light01) noexcept { return hsla(hueDeg, sat01, light01, 1.0f); }

    constexpr Col transparent() noexcept { return { 0, 0, 0, 0 }; }
    constexpr Col black() noexcept       { return { 0, 0, 0, 255 }; }
    constexpr Col white() noexcept       { return { 255, 255, 255, 255 }; }
}

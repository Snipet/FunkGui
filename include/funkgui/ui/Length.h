#pragma once

// A CSS length for funkgui::ui (v0.29.0): logical px, a percentage, or `auto`. Plain data, trivially copyable, 8 bytes.
//
// A bare number is logical px wherever a Length is expected (`w(120)`, `gap(8.5f)`): the conversions from float and int
// are implicit on purpose. px(v), pct(v), auto_() and rems(v) (v × 16 px, CSS's default root font size) say it
// explicitly. What a percentage is a percentage *of* is the property's business (CSS's rules; see ui/Layout.h), and
// what `auto` means too: a size that comes from content, a margin that absorbs free space, an inset that is not set,
// a max size that is "none", a flex-basis that defers to the main size.
//
// Edges<T> holds four sides (top, right, bottom, left: CSS's order) and Corners<T> four corners (top-left, top-right,
// bottom-right, bottom-left: CSS's border-radius order).
//
// Inside a class that mixes in ui::Styled (an Element, a Style), the fluent setter px() (horizontal padding) hides the
// free function px(): write ui::px(v) there, or a bare number.

#include <cstdint>

namespace funkgui::ui
{
    struct Length
    {
        enum class Unit : uint8_t { px, percent, auto_ };

        float value = 0.0f;
        Unit  unit = Unit::px;

        constexpr Length() noexcept = default;
        constexpr Length(float v) noexcept : value(v), unit(Unit::px) {}                       // NOLINT: implicit px
        constexpr Length(double v) noexcept : value(static_cast<float>(v)), unit(Unit::px) {}  // NOLINT: implicit px
        constexpr Length(int v) noexcept : value(static_cast<float>(v)), unit(Unit::px) {}     // NOLINT: implicit px
        constexpr Length(float v, Unit u) noexcept : value(v), unit(u) {}

        static constexpr Length makeAuto() noexcept { return Length(0.0f, Unit::auto_); }

        constexpr bool isAuto() const noexcept    { return unit == Unit::auto_; }
        constexpr bool isPx() const noexcept      { return unit == Unit::px; }
        constexpr bool isPercent() const noexcept { return unit == Unit::percent; }

        // The length in px: a px value as is, a percentage of `base`; `fallback` for auto, and for a percentage of an
        // indefinite base (a NaN base, as ui/Layout.h passes one).
        constexpr float resolve(float base, float fallback) const noexcept
        {
            if (unit == Unit::px)
                return value;
            if (unit == Unit::percent && base == base)       // base == base: not NaN, constexpr-friendly
                return value * base / 100.0f;
            return fallback;
        }

        // Equal units and values (an auto's stored value is ignored).
        constexpr bool operator==(const Length& o) const noexcept
        {
            return unit == o.unit && (unit == Unit::auto_ || value == o.value);
        }
        constexpr bool operator!=(const Length& o) const noexcept { return !(*this == o); }

        // Arithmetic within one unit: a scalar multiple, and the sum or difference of two lengths of the same unit (auto
        // stays auto; px + percent is not a Length and gives the left operand unchanged: there is no calc()).
        constexpr Length operator*(float k) const noexcept { return unit == Unit::auto_ ? *this : Length(value * k, unit); }
        constexpr Length operator-() const noexcept { return unit == Unit::auto_ ? *this : Length(-value, unit); }
        constexpr Length operator+(const Length& o) const noexcept
        {
            return unit == o.unit && unit != Unit::auto_ ? Length(value + o.value, unit) : *this;
        }
        constexpr Length operator-(const Length& o) const noexcept { return *this + (-o); }
    };

    constexpr Length px(float v) noexcept   { return Length(v, Length::Unit::px); }
    constexpr Length pct(float v) noexcept  { return Length(v, Length::Unit::percent); }
    constexpr Length auto_() noexcept       { return Length::makeAuto(); }
    constexpr Length rems(float v) noexcept { return Length(v * 16.0f, Length::Unit::px); }

    template <class T>
    struct Edges
    {
        T top{}, right{}, bottom{}, left{};

        static constexpr Edges all(T v) noexcept { return { v, v, v, v }; }
        static constexpr Edges xy(T x, T y) noexcept { return { y, x, y, x }; }

        constexpr bool operator==(const Edges& o) const noexcept
        {
            return top == o.top && right == o.right && bottom == o.bottom && left == o.left;
        }
        constexpr bool operator!=(const Edges& o) const noexcept { return !(*this == o); }
    };

    template <class T>
    struct Corners
    {
        T topLeft{}, topRight{}, bottomRight{}, bottomLeft{};

        static constexpr Corners all(T v) noexcept { return { v, v, v, v }; }

        constexpr bool operator==(const Corners& o) const noexcept
        {
            return topLeft == o.topLeft && topRight == o.topRight && bottomRight == o.bottomRight
                && bottomLeft == o.bottomLeft;
        }
        constexpr bool operator!=(const Corners& o) const noexcept { return !(*this == o); }
    };
}

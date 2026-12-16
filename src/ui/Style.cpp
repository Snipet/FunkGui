// ui::Style: refine, inheritance, comparison and interpolation (include/funkgui/ui/Style.h).

#include <funkgui/text/TextFit.h>
#include <funkgui/ui/Style.h>

#include <bit>
#include <cmath>

namespace funkgui::ui
{
    namespace
    {
        // Every property and the field (or fields) that hold it. One table drives reset, refine, inheritFrom and
        // equals, so a property added to Prop is added here once.
#define FG_UI_PROPS(X)                                                                                              \
        X(display, layout.display) X(position, layout.position)                                                     \
        X(insetTop, layout.inset.top) X(insetRight, layout.inset.right) X(insetBottom, layout.inset.bottom)          \
        X(insetLeft, layout.inset.left) X(flexDirection, layout.flexDirection) X(flexWrap, layout.flexWrap)          \
        X(flexGrow, layout.flexGrow) X(flexShrink, layout.flexShrink) X(flexBasis, layout.flexBasis)                 \
        X(alignItems, layout.alignItems) X(alignSelf, layout.alignSelf) X(alignContent, layout.alignContent)         \
        X(justifyContent, layout.justifyContent) X(rowGap, layout.rowGap) X(columnGap, layout.columnGap)             \
        X(width, layout.width) X(height, layout.height) X(minWidth, layout.minWidth) X(minHeight, layout.minHeight)  \
        X(maxWidth, layout.maxWidth) X(maxHeight, layout.maxHeight) X(aspectRatio, layout.aspectRatio)               \
        X(marginTop, layout.margin.top) X(marginRight, layout.margin.right) X(marginBottom, layout.margin.bottom)    \
        X(marginLeft, layout.margin.left) X(paddingTop, layout.padding.top) X(paddingRight, layout.padding.right)    \
        X(paddingBottom, layout.padding.bottom) X(paddingLeft, layout.padding.left)                                 \
        X(borderTopWidth, layout.border.top) X(borderRightWidth, layout.border.right)                               \
        X(borderBottomWidth, layout.border.bottom) X(borderLeftWidth, layout.border.left)                           \
        X(overflowX, layout.overflowX) X(overflowY, layout.overflowY)                                               \
        X(borderTopColor, visual.borderColor.top) X(borderRightColor, visual.borderColor.right)                     \
        X(borderBottomColor, visual.borderColor.bottom) X(borderLeftColor, visual.borderColor.left)                 \
        X(borderTopLeftRadius, visual.borderRadius.topLeft) X(borderTopRightRadius, visual.borderRadius.topRight)   \
        X(borderBottomRightRadius, visual.borderRadius.bottomRight)                                                 \
        X(borderBottomLeftRadius, visual.borderRadius.bottomLeft)                                                   \
        X(background, visual.background) X(backgroundGradient, visual.backgroundGradient)                          \
        X(opacity, visual.opacity) X(zIndex, visual.zIndex) X(cursor, visual.cursor)                                \
        X(pointerEvents, visual.pointerEvents) X(visibility, visual.visibility)                                     \
        X(outlineWidth, visual.outlineWidth) X(outlineOffset, visual.outlineOffset)                                 \
        X(outlineColor, visual.outlineColor)                                                                        \
        X(color, text.color) X(fontSize, text.fontSize) X(fontWeight, text.fontWeight) X(fontId, text.fontId)        \
        X(letterSpacing, text.letterSpacing) X(lineHeight, text.lineHeight) X(textAlign, text.textAlign)             \
        X(whiteSpace, text.whiteSpace) X(textOverflow, text.textOverflow) X(tabularNums, text.tabularNums)         \
        X(translateX, visual.translateX) X(translateY, visual.translateY) X(transition, motion)

        template <class T>
        bool same(const T& a, const T& b) noexcept { return a == b; }
        bool same(const Col& a, const Col& b) noexcept
        {
            return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
        }
        bool same(float a, float b) noexcept { return a == b || (a != a && b != b); }

        void copyProp(Style& d, const Style& s, Prop p) noexcept
        {
            switch (p)
            {
#define FG_COPY(name, field) case Prop::name: d.field = s.field; break;
                FG_UI_PROPS(FG_COPY)
#undef FG_COPY
                case Prop::boxShadow:
                    d.visual.shadowCount = s.visual.shadowCount;
                    for (int i = 0; i < VisualProps::kMaxShadows; ++i)
                        d.visual.shadows[i] = s.visual.shadows[i];
                    break;
                case Prop::count: break;
            }
        }

        bool equalProp(const Style& a, const Style& b, Prop p) noexcept
        {
            switch (p)
            {
#define FG_EQ(name, field) case Prop::name: return same(a.field, b.field);
                FG_UI_PROPS(FG_EQ)
#undef FG_EQ
                case Prop::boxShadow:
                    if (a.visual.shadowCount != b.visual.shadowCount)
                        return false;
                    for (int i = 0; i < a.visual.shadowCount; ++i)
                        if (!(a.visual.shadows[i] == b.visual.shadows[i]))
                            return false;
                    return true;
                case Prop::count: break;
            }
            return true;
        }

        template <class F>
        void forEach(const PropSet& s, F&& f)
        {
            for (int w = 0; w < 2; ++w)
                for (uint64_t bits = s.bits[w]; bits != 0; bits &= bits - 1)
                    f(static_cast<Prop>(w * 64 + std::countr_zero(bits)));
        }

        const Style& defaults() noexcept
        {
            static const Style d{};
            return d;
        }

        // ---- lerp helpers ---------------------------------------------------------------------------------------

        float mixf(float a, float b, float t) noexcept { return a + (b - a) * t; }

        uint8_t round8(float v) noexcept
        {
            const float r = std::floor(v + 0.5f);
            return static_cast<uint8_t>(!(r > 0.0f) ? 0.0f : (r >= 255.0f ? 255.0f : r));
        }

        // Premultiplied interpolation: a transparent end contributes no colour, only alpha.
        Col mixCol(Col a, Col b, float t) noexcept
        {
            const float aa = static_cast<float>(a.a) / 255.0f, ba = static_cast<float>(b.a) / 255.0f;
            const float alpha = mixf(aa, ba, t);
            if (!(alpha > 0.0f))
                return { 0, 0, 0, 0 };
            auto ch = [&](uint8_t x, uint8_t y)
            {
                return round8(mixf(static_cast<float>(x) * aa, static_cast<float>(y) * ba, t) / alpha);
            };
            return { ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), round8(alpha * 255.0f) };
        }

        Length mixLen(const Length& a, const Length& b, float t) noexcept
        {
            if (a.unit == b.unit && !a.isAuto())
                return Length(mixf(a.value, b.value, t), a.unit);
            return t >= 0.5f ? b : a;
        }

        BoxShadow mixShadow(const BoxShadow& a, const BoxShadow& b, float t) noexcept
        {
            return { mixf(a.x, b.x, t), mixf(a.y, b.y, t), mixf(a.blur, b.blur, t), mixf(a.spread, b.spread, t),
                     mixCol(a.color, b.color, t) };
        }
    }

    void Style::reset(Prop p) noexcept
    {
        copyProp(*this, defaults(), p);
        unmark(p);
    }

    void Style::refine(const Style& over) noexcept
    {
        forEach(over.setMask, [&](Prop p) { copyProp(*this, over, p); });
        setMask = setMask | over.setMask;
    }

    bool Style::inherits(Prop p) noexcept
    {
        switch (p)
        {
            case Prop::color: case Prop::fontSize: case Prop::fontWeight: case Prop::fontId: case Prop::letterSpacing:
            case Prop::lineHeight: case Prop::textAlign: case Prop::whiteSpace: case Prop::tabularNums:
            case Prop::cursor: case Prop::pointerEvents: case Prop::visibility:
                return true;
            default:
                return false;
        }
    }

    bool Style::affectsLayout(Prop p) noexcept
    {
        if (static_cast<int>(p) <= static_cast<int>(Prop::overflowY))
            return true;
        switch (p)
        {
            case Prop::fontSize: case Prop::fontWeight: case Prop::fontId: case Prop::letterSpacing:
            case Prop::lineHeight: case Prop::whiteSpace: case Prop::tabularNums:
                return true;
            default:
                return false;
        }
    }

    void Style::inheritFrom(const Style& parent) noexcept
    {
        static constexpr Prop kInherited[] = { Prop::color, Prop::fontSize, Prop::fontWeight, Prop::fontId,
                                               Prop::letterSpacing, Prop::lineHeight, Prop::textAlign,
                                               Prop::whiteSpace, Prop::tabularNums, Prop::cursor,
                                               Prop::pointerEvents, Prop::visibility };
        for (Prop p : kInherited)
            if (!has(p))
                copyProp(*this, parent, p);
    }

    bool Style::equals(Prop p, const Style& o) const noexcept { return equalProp(*this, o, p); }

    bool Style::layoutEquals(const Style& o) const noexcept
    {
        for (int i = 0; i < kPropCount; ++i)
            if (affectsLayout(static_cast<Prop>(i)) && !equalProp(*this, o, static_cast<Prop>(i)))
                return false;
        return true;
    }

    bool Style::operator==(const Style& o) const noexcept
    {
        for (int i = 0; i < kPropCount; ++i)
            if (!equalProp(*this, o, static_cast<Prop>(i)))
                return false;
        return true;
    }

    Change Style::changes(const Style& o) const noexcept
    {
        Change c = Change::none;
        for (int i = 0; i < kPropCount; ++i)
        {
            const Prop p = static_cast<Prop>(i);
            if (!equalProp(*this, o, p))
            {
                if (affectsLayout(p))
                    return Change::layout;
                c = Change::paint;
            }
        }
        return c;
    }

    Style lerp(const Style& a, const Style& b, float t) noexcept
    {
        t = !(t > 0.0f) ? 0.0f : (t > 1.0f ? 1.0f : t);
        Style r = t >= 0.5f ? b : a;                           // every discrete property, at once
        r.setMask = a.setMask | b.setMask;

        // layout: numbers and same-unit lengths
        LayoutProps& L = r.layout;
        const LayoutProps &la = a.layout, &lb = b.layout;
        L.flexGrow = mixf(la.flexGrow, lb.flexGrow, t);
        L.flexShrink = mixf(la.flexShrink, lb.flexShrink, t);
        if (la.aspectRatio > 0.0f && lb.aspectRatio > 0.0f)
            L.aspectRatio = mixf(la.aspectRatio, lb.aspectRatio, t);
        L.flexBasis = mixLen(la.flexBasis, lb.flexBasis, t);
        L.width = mixLen(la.width, lb.width, t);
        L.height = mixLen(la.height, lb.height, t);
        L.minWidth = mixLen(la.minWidth, lb.minWidth, t);
        L.minHeight = mixLen(la.minHeight, lb.minHeight, t);
        L.maxWidth = mixLen(la.maxWidth, lb.maxWidth, t);
        L.maxHeight = mixLen(la.maxHeight, lb.maxHeight, t);
        L.rowGap = mixLen(la.rowGap, lb.rowGap, t);
        L.columnGap = mixLen(la.columnGap, lb.columnGap, t);
        L.inset = { mixLen(la.inset.top, lb.inset.top, t), mixLen(la.inset.right, lb.inset.right, t),
                    mixLen(la.inset.bottom, lb.inset.bottom, t), mixLen(la.inset.left, lb.inset.left, t) };
        L.margin = { mixLen(la.margin.top, lb.margin.top, t), mixLen(la.margin.right, lb.margin.right, t),
                     mixLen(la.margin.bottom, lb.margin.bottom, t), mixLen(la.margin.left, lb.margin.left, t) };
        L.padding = { mixLen(la.padding.top, lb.padding.top, t), mixLen(la.padding.right, lb.padding.right, t),
                      mixLen(la.padding.bottom, lb.padding.bottom, t), mixLen(la.padding.left, lb.padding.left, t) };
        L.border = { mixf(la.border.top, lb.border.top, t), mixf(la.border.right, lb.border.right, t),
                     mixf(la.border.bottom, lb.border.bottom, t), mixf(la.border.left, lb.border.left, t) };

        // visual
        VisualProps& V = r.visual;
        const VisualProps &va = a.visual, &vb = b.visual;
        V.borderColor = { mixCol(va.borderColor.top, vb.borderColor.top, t),
                          mixCol(va.borderColor.right, vb.borderColor.right, t),
                          mixCol(va.borderColor.bottom, vb.borderColor.bottom, t),
                          mixCol(va.borderColor.left, vb.borderColor.left, t) };
        V.borderRadius = { mixf(va.borderRadius.topLeft, vb.borderRadius.topLeft, t),
                           mixf(va.borderRadius.topRight, vb.borderRadius.topRight, t),
                           mixf(va.borderRadius.bottomRight, vb.borderRadius.bottomRight, t),
                           mixf(va.borderRadius.bottomLeft, vb.borderRadius.bottomLeft, t) };
        V.background = mixCol(va.background, vb.background, t);
        V.outlineWidth = mixf(va.outlineWidth, vb.outlineWidth, t);
        V.outlineOffset = mixf(va.outlineOffset, vb.outlineOffset, t);
        V.outlineColor = mixCol(va.outlineColor, vb.outlineColor, t);
        V.opacity = mixf(va.opacity, vb.opacity, t);
        V.translateX = mixf(va.translateX, vb.translateX, t);
        V.translateY = mixf(va.translateY, vb.translateY, t);
        {
            const Gradient &ga = va.backgroundGradient, &gb = vb.backgroundGradient;
            if (ga.kind == gb.kind && ga.count == gb.count && ga.spread == gb.spread && !ga.isNone())
            {
                Gradient& g = V.backgroundGradient;
                g = ga;
                g.angle = mixf(ga.angle, gb.angle, t);
                g.cx = mixf(ga.cx, gb.cx, t);
                g.cy = mixf(ga.cy, gb.cy, t);
                g.rx = mixf(ga.rx, gb.rx, t);
                g.ry = mixf(ga.ry, gb.ry, t);
                for (int i = 0; i < ga.count; ++i)
                {
                    g.stops[i].at = mixf(ga.stops[i].at, gb.stops[i].at, t);
                    g.stops[i].col = mixCol(ga.stops[i].col, gb.stops[i].col, t);
                }
            }
        }
        {
            const int n = va.shadowCount > vb.shadowCount ? va.shadowCount : vb.shadowCount;
            for (int i = 0; i < n; ++i)
            {
                BoxShadow sa = i < va.shadowCount ? va.shadows[i] : vb.shadows[i];
                BoxShadow sb = i < vb.shadowCount ? vb.shadows[i] : va.shadows[i];
                if (i >= va.shadowCount) sa.color = Col{ sb.color.r, sb.color.g, sb.color.b, 0 };
                if (i >= vb.shadowCount) sb.color = Col{ sa.color.r, sa.color.g, sa.color.b, 0 };
                V.shadows[i] = mixShadow(sa, sb, t);
            }
            V.shadowCount = static_cast<uint8_t>(n);
        }

        // text
        TextProps& X = r.text;
        X.color = mixCol(a.text.color, b.text.color, t);
        X.fontSize = mixf(a.text.fontSize, b.text.fontSize, t);
        X.fontWeight = mixf(a.text.fontWeight, b.text.fontWeight, t);
        X.letterSpacing = mixf(a.text.letterSpacing, b.text.letterSpacing, t);
        X.lineHeight = mixLen(a.text.lineHeight, b.text.lineHeight, t);
        return r;
    }

    namespace
    {
        // v if finite, else `fallback`; then clamped to lo..hi.
        float finiteIn(float v, float fallback, float lo, float hi) noexcept
        {
            if (!std::isfinite(v))
                v = fallback;
            return v < lo ? lo : (v > hi ? hi : v);
        }

        float usedFontSize(float v) noexcept
        {
            if (!std::isfinite(v) || v <= 0.0f)
                return Style::kDefaultFontSize;
            return finiteIn(v, Style::kDefaultFontSize, Style::kMinFontSize, Style::kMaxFontSize);
        }
    }

    TextStyle Style::textStyle() const noexcept
    {
        const float size = usedFontSize(text.fontSize);
        TextStyle t;
        t.px = size;
        t.tracking = finiteIn(text.letterSpacing, 0.0f, -kMaxFontSize, kMaxFontSize);
        t.weight = finiteIn(text.fontWeight, 0.0f, -1.0f, 1.0f);
        t.tabular = text.tabularNums;
        t.font = text.fontId;
        if (t.font != 0)
        {
            const float em = text::metrics(t).em;      // at px = fontSize
            if (em > 0.0f && std::isfinite(em))
                t.px = finiteIn(size * size / em, size, kMinFontSize, kMaxFontSize);
        }
        return t;
    }

    float Style::usedLineHeight(float normalPx) const noexcept
    {
        float v = text.lineHeight.resolve(usedFontSize(text.fontSize), normalPx);
        if (!std::isfinite(v))
            v = std::isfinite(normalPx) ? normalPx : 0.0f;
        return finiteIn(v, 0.0f, 0.0f, kMaxLineHeight);
    }

    bool Style::transitions(Prop p) noexcept
    {
        switch (p)
        {
            case Prop::borderTopColor: case Prop::borderRightColor: case Prop::borderBottomColor:
            case Prop::borderLeftColor: case Prop::borderTopLeftRadius: case Prop::borderTopRightRadius:
            case Prop::borderBottomRightRadius: case Prop::borderBottomLeftRadius: case Prop::background:
            case Prop::backgroundGradient: case Prop::opacity: case Prop::boxShadow: case Prop::outlineWidth:
            case Prop::outlineOffset: case Prop::outlineColor: case Prop::color: case Prop::translateX:
            case Prop::translateY:
                return true;
            default:
                return false;
        }
    }

    Style transitionLerp(const Style& from, const Style& to, float t, const PropSet& props) noexcept
    {
        Style r = to;
        if (props.empty())
            return r;
        const Style l = lerp(from, to, t);
        forEach(props, [&](Prop p)
        {
            if (Style::transitions(p))
                copyProp(r, l, p);
        });
        return r;
    }

#undef FG_UI_PROPS
}

#pragma once

// The CSS-like style of a funkgui::ui element (v0.29.0): every property as plain data, which of them were explicitly
// set, and the fluent GPUI/Tailwind-flavoured setters every styled thing shares (ui::Styled).
//
// Model
// - A Style holds every property in three groups: `layout` (what ui/Layout.h reads: the box model and flexbox),
//   `visual` (paint-only: colours, radii, gradient, opacity, shadows, z-index, cursor, pointer-events, visibility) and
//   `text` (the inherited text properties). The groups exist so that a setter's name never collides with a field: read
//   `style.layout.width`, write `style.w(120)`. Defaults are CSS's initial values, except as noted below.
// - `setMask` records which properties were explicitly set (one bit per ui::Prop; per side and per corner, so `pt(4)`
//   refines only the top padding). Every fluent setter marks what it writes; writing a field directly does not (call
//   mark() as well if it should count). A Style holds no heap memory and copying it is a memcpy of sizeof(Style).
// - refine(over) copies just the properties `over` set (and marks them): this one mechanism serves inline styles,
//   `:hover`/`:active` refinements and style-sheet rules, applied in cascade order. inheritFrom(parent) fills the
//   inherited properties this style did not set from the parent's (computed) values, as CSS's inheritance.
// - changes(other) classifies the difference between two computed styles: none, paint only, or layout-affecting;
//   layoutEquals() is the second half of that question. affectsLayout(P) says which properties are layout-affecting:
//   the whole `layout` group plus the text metrics (fontSize, fontWeight, fontId, letterSpacing, lineHeight,
//   whiteSpace, tabularNums: they change what a text leaf measures). Paint-only: the rest of `visual` and `text`.
// - lerp(a, b, t) interpolates two computed styles for a transition (see its comment).
//
// Choices (where CSS has no single answer or this library differs)
// - display is flex or none. There is no block layout: every element is a flex container. A Style's own default
//   flex-direction is row (CSS's initial value, and what ui/Layout.h lays out), but a ui::Element in a ui::View is
//   block-like: a column until something sets display (flex()), then a row unless flexCol() says otherwise (the rule
//   and its "a block's children do not shrink" corollary are in ui/Element.h).
// - position is relative (the default, so every element is the containing block of its absolute children, and inset
//   on a relative element offsets it visually as CSS's) or absolute.
// - FlexAlign is one enum for align-items, align-self, align-content and justify-content: `start`/`end` are CSS's
//   flex-start/flex-end. A value a property does not take is its `start` (stretch in justify-content is start, as
//   CSS); `autoAlign` is only for align-self (= the parent's align-items). `baseline` aligns as `start` (no baselines).
// - The max sizes' `none` is auto; min sizes' auto is CSS's automatic minimum (ui/Layout.h); a flex-basis of auto
//   defers to width/height; inset auto is "not set". aspectRatio is width / height of the border box; 0 is none.
// - borderColor is per side (one setter sets all four); its default is transparent (CSS's is currentColor). Border
//   widths are px only. Radii are px per corner; roundedFull() is 9999 px (a painter clamps to half the short side).
// - fontSize is FunkGui's TextStyle::px for the bundled face (13 by default, the type scale's body; CSS's is 16 and its
//   own unit) and the em (CSS's meaning) for a loaded face (textStyle()); fontWeight is TextStyle::weight, an SDF
//   threshold shift (0 regular; bold() sets kBoldWeight); fontId 0 is the bundled face, any other a face of
//   text/Fonts.h (TextStyle::font). A View's default face is its `font` token (ui/View.h).
//   lineHeight is a Length: auto is "normal" (the font's own), px is absolute, a percentage is of fontSize (so the
//   setter lineHeight(1.25f), a unitless multiplier as CSS's, stores pct(125)). textAlign uses funkgui::Align.
// - Inherited (CSS's list): color, fontSize, fontWeight, fontId, letterSpacing, lineHeight, textAlign, whiteSpace,
//   tabularNums, cursor, pointerEvents, visibility. textOverflow is not inherited (as CSS).
// - boxShadow is up to kMaxShadows shadows (outer only), painted first to last.
// - outline (UI-CORE addition): a ring outside the border box, outlineOffset px away from it (negative: inside), of
//   outlineWidth px in outlineColor, following the corner radii (each grown by the offset); width 0 (the default) is
//   none. It takes no space and is paint-only. ui::View draws its default keyboard-focus indication with it (a
//   `:focus-visible` rule below every sheet), so outlineNone() in any rule or refinement removes that.
// - translate (UI-COMPONENTS addition, CSS's `translate`): moves the element's box and its whole subtree by (x, y)
//   logical px when painted and hit-tested, after layout; it takes no space (paint-only), as CSS's transforms.
// - transition (UI-COMPONENTS addition; the field `motion`, as the setter is transition()): the TransitionSpec of
//   ui/Transition.h that paint changes of this element animate with; not inherited, paint-only. Style::transitions(P) lists what is interpolated.

#include <funkgui/canvas/Gradient.h>
#include <funkgui/core/Col.h>
#include <funkgui/panel/Input.h>
#include <funkgui/text/TextStyle.h>
#include <funkgui/ui/Length.h>
#include <funkgui/ui/Transition.h>

#include <cstdint>

namespace funkgui::ui
{
    enum class Display : uint8_t { flex, none };
    enum class Position : uint8_t { relative, absolute };
    enum class FlexDirection : uint8_t { row, column, rowReverse, columnReverse };
    enum class FlexWrap : uint8_t { nowrap, wrap, wrapReverse };
    enum class FlexAlign : uint8_t { autoAlign, start, end, center, stretch, baseline,
                                     spaceBetween, spaceAround, spaceEvenly };
    enum class Overflow : uint8_t { visible, hidden, scroll };
    enum class PointerEvents : uint8_t { autoEvents, none };
    enum class Visibility : uint8_t { visible, hidden };
    // normal: runs of white space collapse, lines wrap; nowrap: collapse, no wrapping; pre (FIX-UI): runs of spaces
    // and tabs are kept, lines break only at \n.
    enum class WhiteSpace : uint8_t { normal, nowrap, pre };
    enum class TextOverflow : uint8_t { clip, ellipsis };

    // How two computed styles differ (Style::changes).
    enum class Change : uint8_t { none, paint, layout };

    struct BoxShadow
    {
        float x = 0.0f, y = 0.0f, blur = 0.0f, spread = 0.0f;
        Col   color{ 0, 0, 0, 0 };

        constexpr bool operator==(const BoxShadow& o) const noexcept
        {
            return x == o.x && y == o.y && blur == o.blur && spread == o.spread && color.r == o.color.r
                && color.g == o.color.g && color.b == o.color.b && color.a == o.color.a;
        }
    };

    struct LayoutProps
    {
        Display       display = Display::flex;
        Position      position = Position::relative;
        FlexDirection flexDirection = FlexDirection::row;
        FlexWrap      flexWrap = FlexWrap::nowrap;
        FlexAlign     alignItems = FlexAlign::stretch;
        FlexAlign     alignSelf = FlexAlign::autoAlign;
        FlexAlign     alignContent = FlexAlign::stretch;      // CSS's normal, which is stretch in a flex container
        FlexAlign     justifyContent = FlexAlign::start;
        Overflow      overflowX = Overflow::visible;
        Overflow      overflowY = Overflow::visible;
        float         flexGrow = 0.0f;
        float         flexShrink = 1.0f;
        float         aspectRatio = 0.0f;                     // width / height; 0 = none
        Length        flexBasis = auto_();
        Length        width = auto_(), height = auto_();
        Length        minWidth = auto_(), minHeight = auto_();
        Length        maxWidth = auto_(), maxHeight = auto_(); // auto = none
        Length        rowGap{}, columnGap{};
        Edges<Length> inset = Edges<Length>::all(auto_());
        Edges<Length> margin{};
        Edges<Length> padding{};                               // auto is invalid here and counts as 0
        Edges<float>  border{};                                // border widths, px
    };

    struct VisualProps
    {
        static constexpr int kMaxShadows = 2;

        Edges<Col>    borderColor = Edges<Col>::all(Col{ 0, 0, 0, 0 });
        Corners<float> borderRadius{};
        Col           background{ 0, 0, 0, 0 };
        Gradient      backgroundGradient{};                    // Kind::none: none; painted over `background`
        float         opacity = 1.0f;
        BoxShadow     shadows[kMaxShadows]{};
        uint8_t       shadowCount = 0;
        Cursor        cursor = Cursor::normal;
        PointerEvents pointerEvents = PointerEvents::autoEvents;
        Visibility    visibility = Visibility::visible;
        int32_t       zIndex = 0;                              // 0 is CSS's auto
        float         outlineWidth = 0.0f;                     // px; 0: no outline
        float         outlineOffset = 0.0f;                    // px outside the border box (negative: inside)
        Col           outlineColor{ 0, 0, 0, 0 };
        float         translateX = 0.0f, translateY = 0.0f;   // px, paint-only (UI-COMPONENTS)
    };

    struct TextProps
    {
        Col          color{ 0, 0, 0, 255 };
        float        fontSize = 13.0f;
        float        fontWeight = 0.0f;
        float        letterSpacing = 0.0f;
        Length       lineHeight = auto_();                     // auto: normal; px; percent of fontSize
        uint16_t     fontId = 0;
        Align        textAlign = Align::left;
        WhiteSpace   whiteSpace = WhiteSpace::normal;
        TextOverflow textOverflow = TextOverflow::clip;
        bool         tabularNums = false;
    };

    // One bit per property; per side and per corner where CSS has longhands. Append only (the order is not ABI, but
    // keep groups together: layout, visual, text).
    enum class Prop : uint8_t
    {
        display, position, insetTop, insetRight, insetBottom, insetLeft,
        flexDirection, flexWrap, flexGrow, flexShrink, flexBasis,
        alignItems, alignSelf, alignContent, justifyContent, rowGap, columnGap,
        width, height, minWidth, minHeight, maxWidth, maxHeight, aspectRatio,
        marginTop, marginRight, marginBottom, marginLeft,
        paddingTop, paddingRight, paddingBottom, paddingLeft,
        borderTopWidth, borderRightWidth, borderBottomWidth, borderLeftWidth,
        overflowX, overflowY,
        borderTopColor, borderRightColor, borderBottomColor, borderLeftColor,
        borderTopLeftRadius, borderTopRightRadius, borderBottomRightRadius, borderBottomLeftRadius,
        background, backgroundGradient, opacity, boxShadow, zIndex, cursor, pointerEvents, visibility,
        outlineWidth, outlineOffset, outlineColor,
        color, fontSize, fontWeight, fontId, letterSpacing, lineHeight, textAlign, whiteSpace, textOverflow,
        tabularNums,
        translateX, translateY, transition,          // UI-COMPONENTS: paint-only, not inherited
        count
    };

    inline constexpr int kPropCount = static_cast<int>(Prop::count);

    struct PropSet
    {
        uint64_t bits[2]{};

        constexpr bool has(Prop p) const noexcept
        {
            const unsigned i = static_cast<unsigned>(p);
            return ((bits[i >> 6] >> (i & 63u)) & 1u) != 0;
        }
        constexpr void add(Prop p) noexcept
        {
            const unsigned i = static_cast<unsigned>(p);
            bits[i >> 6] |= uint64_t{ 1 } << (i & 63u);
        }
        constexpr void remove(Prop p) noexcept
        {
            const unsigned i = static_cast<unsigned>(p);
            bits[i >> 6] &= ~(uint64_t{ 1 } << (i & 63u));
        }
        constexpr bool empty() const noexcept { return bits[0] == 0 && bits[1] == 0; }
        constexpr PropSet operator|(const PropSet& o) const noexcept
        {
            PropSet r;
            r.bits[0] = bits[0] | o.bits[0];
            r.bits[1] = bits[1] | o.bits[1];
            return r;
        }
        constexpr bool operator==(const PropSet& o) const noexcept
        {
            return bits[0] == o.bits[0] && bits[1] == o.bits[1];
        }
    };

    // Internal: declares a fluent member as two ref-qualified overloads, `R& name params &` (whose body follows the
    // macro) and `R&& name params &&`, which calls the first on *this and returns it as an rvalue. So a chain on a named
    // object returns an lvalue reference (`row.child(…)` as before), and a chain on a temporary stays a temporary all the
    // way (`div().p(4).child(…)`): `child(Element)` and `return div()…;` then move the subtree instead of copying it.
    // `args` forwards `params` (moving by-value parameters).
#define FUNKGUI_UI_FLUENT(R, name, params, args)                                                                      \
    R&& name params && { return static_cast<R&&>(this->name args); }                                                  \
    R& name params &

    // The fluent setters, mixed in by CRTP: `struct Element : Styled<Element> { Style& styleRef(); … }`. Each writes
    // the property, marks it set on the host's Style and returns the host: D& on an lvalue, D&& on an rvalue
    // (FUNKGUI_UI_FLUENT above: a chain on a temporary moves, never copies). A length takes a bare number (logical px)
    // or a Length (ui::pct(50), ui::auto_()). Names follow GPUI/Tailwind: x is horizontal, y vertical; T R B L are
    // sides. Values are stored as given; ui/Layout.h and Style::textStyle() sanitise non-finite and absurd numbers.
    template <class D>
    struct Styled
    {
        static constexpr float kBoldWeight = 0.05f;           // TextStyle's "reads semibold"; what bold() sets

        // display, position
        FUNKGUI_UI_FLUENT(D, flex, (), ())                             { return set(Prop::display, lay().display, Display::flex); }
        FUNKGUI_UI_FLUENT(D, hidden, (), ())                           { return set(Prop::display, lay().display, Display::none); }
        FUNKGUI_UI_FLUENT(D, display, (Display v), (v))                { return set(Prop::display, lay().display, v); }
        FUNKGUI_UI_FLUENT(D, relative, (), ())                         { return set(Prop::position, lay().position, Position::relative); }
        FUNKGUI_UI_FLUENT(D, absolute, (), ())                         { return set(Prop::position, lay().position, Position::absolute); }
        FUNKGUI_UI_FLUENT(D, position, (Position v), (v))              { return set(Prop::position, lay().position, v); }
        FUNKGUI_UI_FLUENT(D, top, (Length v), (v))                     { return set(Prop::insetTop, lay().inset.top, v); }
        FUNKGUI_UI_FLUENT(D, right, (Length v), (v))                   { return set(Prop::insetRight, lay().inset.right, v); }
        FUNKGUI_UI_FLUENT(D, bottom, (Length v), (v))                  { return set(Prop::insetBottom, lay().inset.bottom, v); }
        FUNKGUI_UI_FLUENT(D, left, (Length v), (v))                    { return set(Prop::insetLeft, lay().inset.left, v); }
        FUNKGUI_UI_FLUENT(D, inset, (Length v), (v))                   { top(v); right(v); bottom(v); return left(v); }
        FUNKGUI_UI_FLUENT(D, inset, (Length t, Length r, Length b, Length l), (t, r, b, l)) { top(t); right(r); bottom(b); return left(l); }
        FUNKGUI_UI_FLUENT(D, insetX, (Length v), (v))                  { left(v); return right(v); }
        FUNKGUI_UI_FLUENT(D, insetY, (Length v), (v))                  { top(v); return bottom(v); }

        // flex container
        FUNKGUI_UI_FLUENT(D, flexDirection, (FlexDirection v), (v))    { return set(Prop::flexDirection, lay().flexDirection, v); }
        FUNKGUI_UI_FLUENT(D, flexRow, (), ())                          { return flexDirection(FlexDirection::row); }
        FUNKGUI_UI_FLUENT(D, flexCol, (), ())                          { return flexDirection(FlexDirection::column); }
        FUNKGUI_UI_FLUENT(D, flexRowReverse, (), ())                   { return flexDirection(FlexDirection::rowReverse); }
        FUNKGUI_UI_FLUENT(D, flexColReverse, (), ())                   { return flexDirection(FlexDirection::columnReverse); }
        FUNKGUI_UI_FLUENT(D, flexWrap, (), ())                         { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::wrap); }
        FUNKGUI_UI_FLUENT(D, flexWrapReverse, (), ())                  { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::wrapReverse); }
        FUNKGUI_UI_FLUENT(D, flexNowrap, (), ())                       { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::nowrap); }
        FUNKGUI_UI_FLUENT(D, flexWrap, (FlexWrap v), (v))              { return set(Prop::flexWrap, lay().flexWrap, v); }
        FUNKGUI_UI_FLUENT(D, alignItems, (FlexAlign v), (v))           { return set(Prop::alignItems, lay().alignItems, v); }
        FUNKGUI_UI_FLUENT(D, itemsStart, (), ())                       { return alignItems(FlexAlign::start); }
        FUNKGUI_UI_FLUENT(D, itemsCenter, (), ())                      { return alignItems(FlexAlign::center); }
        FUNKGUI_UI_FLUENT(D, itemsEnd, (), ())                         { return alignItems(FlexAlign::end); }
        FUNKGUI_UI_FLUENT(D, itemsStretch, (), ())                     { return alignItems(FlexAlign::stretch); }
        FUNKGUI_UI_FLUENT(D, itemsBaseline, (), ())                    { return alignItems(FlexAlign::baseline); }
        FUNKGUI_UI_FLUENT(D, justifyContent, (FlexAlign v), (v))       { return set(Prop::justifyContent, lay().justifyContent, v); }
        FUNKGUI_UI_FLUENT(D, justifyStart, (), ())                     { return justifyContent(FlexAlign::start); }
        FUNKGUI_UI_FLUENT(D, justifyCenter, (), ())                    { return justifyContent(FlexAlign::center); }
        FUNKGUI_UI_FLUENT(D, justifyEnd, (), ())                       { return justifyContent(FlexAlign::end); }
        FUNKGUI_UI_FLUENT(D, justifyBetween, (), ())                   { return justifyContent(FlexAlign::spaceBetween); }
        FUNKGUI_UI_FLUENT(D, justifyAround, (), ())                    { return justifyContent(FlexAlign::spaceAround); }
        FUNKGUI_UI_FLUENT(D, justifyEvenly, (), ())                    { return justifyContent(FlexAlign::spaceEvenly); }
        FUNKGUI_UI_FLUENT(D, alignContent, (FlexAlign v), (v))         { return set(Prop::alignContent, lay().alignContent, v); }
        FUNKGUI_UI_FLUENT(D, contentStart, (), ())                     { return alignContent(FlexAlign::start); }
        FUNKGUI_UI_FLUENT(D, contentCenter, (), ())                    { return alignContent(FlexAlign::center); }
        FUNKGUI_UI_FLUENT(D, contentEnd, (), ())                       { return alignContent(FlexAlign::end); }
        FUNKGUI_UI_FLUENT(D, contentStretch, (), ())                   { return alignContent(FlexAlign::stretch); }
        FUNKGUI_UI_FLUENT(D, contentBetween, (), ())                   { return alignContent(FlexAlign::spaceBetween); }
        FUNKGUI_UI_FLUENT(D, contentAround, (), ())                    { return alignContent(FlexAlign::spaceAround); }
        FUNKGUI_UI_FLUENT(D, contentEvenly, (), ())                    { return alignContent(FlexAlign::spaceEvenly); }
        FUNKGUI_UI_FLUENT(D, gap, (Length v), (v))                     { gapX(v); return gapY(v); }
        FUNKGUI_UI_FLUENT(D, gapX, (Length v), (v))                    { return set(Prop::columnGap, lay().columnGap, v); }  // between columns
        FUNKGUI_UI_FLUENT(D, gapY, (Length v), (v))                    { return set(Prop::rowGap, lay().rowGap, v); }        // between rows

        // flex item
        FUNKGUI_UI_FLUENT(D, alignSelf, (FlexAlign v), (v))            { return set(Prop::alignSelf, lay().alignSelf, v); }
        FUNKGUI_UI_FLUENT(D, selfAuto, (), ())                         { return alignSelf(FlexAlign::autoAlign); }
        FUNKGUI_UI_FLUENT(D, selfStart, (), ())                        { return alignSelf(FlexAlign::start); }
        FUNKGUI_UI_FLUENT(D, selfCenter, (), ())                       { return alignSelf(FlexAlign::center); }
        FUNKGUI_UI_FLUENT(D, selfEnd, (), ())                          { return alignSelf(FlexAlign::end); }
        FUNKGUI_UI_FLUENT(D, selfStretch, (), ())                      { return alignSelf(FlexAlign::stretch); }
        FUNKGUI_UI_FLUENT(D, selfBaseline, (), ())                     { return alignSelf(FlexAlign::baseline); }
        FUNKGUI_UI_FLUENT(D, grow, (float v = 1.0f), (v))              { return set(Prop::flexGrow, lay().flexGrow, v); }
        FUNKGUI_UI_FLUENT(D, grow0, (), ())                            { return grow(0.0f); }
        FUNKGUI_UI_FLUENT(D, shrink, (float v = 1.0f), (v))            { return set(Prop::flexShrink, lay().flexShrink, v); }
        FUNKGUI_UI_FLUENT(D, shrink0, (), ())                          { return shrink(0.0f); }
        FUNKGUI_UI_FLUENT(D, basis, (Length v), (v))                   { return set(Prop::flexBasis, lay().flexBasis, v); }
        FUNKGUI_UI_FLUENT(D, flex, (float g, float s, Length b), (g, s, b)) { grow(g); shrink(s); return basis(b); }   // CSS's flex shorthand
        FUNKGUI_UI_FLUENT(D, flex1, (), ())                            { return flex(1.0f, 1.0f, pct(0.0f)); }       // flex: 1 1 0%
        FUNKGUI_UI_FLUENT(D, flexAuto, (), ())                         { return flex(1.0f, 1.0f, auto_()); }         // flex: 1 1 auto
        FUNKGUI_UI_FLUENT(D, flexInitial, (), ())                      { return flex(0.0f, 1.0f, auto_()); }         // flex: 0 1 auto
        FUNKGUI_UI_FLUENT(D, flexNone, (), ())                         { return flex(0.0f, 0.0f, auto_()); }         // flex: none

        // sizes
        FUNKGUI_UI_FLUENT(D, w, (Length v), (v))                       { return set(Prop::width, lay().width, v); }
        FUNKGUI_UI_FLUENT(D, h, (Length v), (v))                       { return set(Prop::height, lay().height, v); }
        FUNKGUI_UI_FLUENT(D, size, (Length v), (v))                    { w(v); return h(v); }
        FUNKGUI_UI_FLUENT(D, size, (Length wv, Length hv), (wv, hv))   { w(wv); return h(hv); }
        FUNKGUI_UI_FLUENT(D, minW, (Length v), (v))                    { return set(Prop::minWidth, lay().minWidth, v); }
        FUNKGUI_UI_FLUENT(D, minH, (Length v), (v))                    { return set(Prop::minHeight, lay().minHeight, v); }
        FUNKGUI_UI_FLUENT(D, maxW, (Length v), (v))                    { return set(Prop::maxWidth, lay().maxWidth, v); }
        FUNKGUI_UI_FLUENT(D, maxH, (Length v), (v))                    { return set(Prop::maxHeight, lay().maxHeight, v); }
        FUNKGUI_UI_FLUENT(D, wFull, (), ())                            { return w(pct(100.0f)); }
        FUNKGUI_UI_FLUENT(D, hFull, (), ())                            { return h(pct(100.0f)); }
        FUNKGUI_UI_FLUENT(D, sizeFull, (), ())                         { wFull(); return hFull(); }
        FUNKGUI_UI_FLUENT(D, aspect, (float widthOverHeight), (widthOverHeight)) { return set(Prop::aspectRatio, lay().aspectRatio, widthOverHeight); }

        // padding, margin (auto margins absorb free space)
        FUNKGUI_UI_FLUENT(D, pt, (Length v), (v))                      { return set(Prop::paddingTop, lay().padding.top, v); }
        FUNKGUI_UI_FLUENT(D, pr, (Length v), (v))                      { return set(Prop::paddingRight, lay().padding.right, v); }
        FUNKGUI_UI_FLUENT(D, pb, (Length v), (v))                      { return set(Prop::paddingBottom, lay().padding.bottom, v); }
        FUNKGUI_UI_FLUENT(D, pl, (Length v), (v))                      { return set(Prop::paddingLeft, lay().padding.left, v); }
        FUNKGUI_UI_FLUENT(D, px, (Length v), (v))                      { pl(v); return pr(v); }
        FUNKGUI_UI_FLUENT(D, py, (Length v), (v))                      { pt(v); return pb(v); }
        FUNKGUI_UI_FLUENT(D, p, (Length v), (v))                       { px(v); return py(v); }
        FUNKGUI_UI_FLUENT(D, mt, (Length v), (v))                      { return set(Prop::marginTop, lay().margin.top, v); }
        FUNKGUI_UI_FLUENT(D, mr, (Length v), (v))                      { return set(Prop::marginRight, lay().margin.right, v); }
        FUNKGUI_UI_FLUENT(D, mb, (Length v), (v))                      { return set(Prop::marginBottom, lay().margin.bottom, v); }
        FUNKGUI_UI_FLUENT(D, ml, (Length v), (v))                      { return set(Prop::marginLeft, lay().margin.left, v); }
        FUNKGUI_UI_FLUENT(D, mx, (Length v), (v))                      { ml(v); return mr(v); }
        FUNKGUI_UI_FLUENT(D, my, (Length v), (v))                      { mt(v); return mb(v); }
        FUNKGUI_UI_FLUENT(D, m, (Length v), (v))                       { mx(v); return my(v); }
        FUNKGUI_UI_FLUENT(D, mxAuto, (), ())                           { return mx(auto_()); }
        FUNKGUI_UI_FLUENT(D, myAuto, (), ())                           { return my(auto_()); }
        FUNKGUI_UI_FLUENT(D, mAuto, (), ())                            { return m(auto_()); }
        FUNKGUI_UI_FLUENT(D, mtAuto, (), ())                           { return mt(auto_()); }
        FUNKGUI_UI_FLUENT(D, mrAuto, (), ())                           { return mr(auto_()); }
        FUNKGUI_UI_FLUENT(D, mbAuto, (), ())                           { return mb(auto_()); }
        FUNKGUI_UI_FLUENT(D, mlAuto, (), ())                           { return ml(auto_()); }

        // border (widths are layout; colours paint)
        FUNKGUI_UI_FLUENT(D, borderT, (float wv), (wv))                { return set(Prop::borderTopWidth, lay().border.top, wv); }
        FUNKGUI_UI_FLUENT(D, borderR, (float wv), (wv))                { return set(Prop::borderRightWidth, lay().border.right, wv); }
        FUNKGUI_UI_FLUENT(D, borderB, (float wv), (wv))                { return set(Prop::borderBottomWidth, lay().border.bottom, wv); }
        FUNKGUI_UI_FLUENT(D, borderL, (float wv), (wv))                { return set(Prop::borderLeftWidth, lay().border.left, wv); }
        FUNKGUI_UI_FLUENT(D, borderX, (float wv), (wv))                { borderL(wv); return borderR(wv); }
        FUNKGUI_UI_FLUENT(D, borderY, (float wv), (wv))                { borderT(wv); return borderB(wv); }
        FUNKGUI_UI_FLUENT(D, border, (float wv), (wv))                 { borderX(wv); return borderY(wv); }
        FUNKGUI_UI_FLUENT(D, borderColorT, (Col c), (c))               { return set(Prop::borderTopColor, vis().borderColor.top, c); }
        FUNKGUI_UI_FLUENT(D, borderColorR, (Col c), (c))               { return set(Prop::borderRightColor, vis().borderColor.right, c); }
        FUNKGUI_UI_FLUENT(D, borderColorB, (Col c), (c))               { return set(Prop::borderBottomColor, vis().borderColor.bottom, c); }
        FUNKGUI_UI_FLUENT(D, borderColorL, (Col c), (c))               { return set(Prop::borderLeftColor, vis().borderColor.left, c); }
        FUNKGUI_UI_FLUENT(D, borderColor, (Col c), (c))                { borderColorT(c); borderColorR(c); borderColorB(c); return borderColorL(c); }
        FUNKGUI_UI_FLUENT(D, border, (float wv, Col c), (wv, c))       { border(wv); return borderColor(c); }
        FUNKGUI_UI_FLUENT(D, borderT, (float wv, Col c), (wv, c))      { borderT(wv); return borderColorT(c); }
        FUNKGUI_UI_FLUENT(D, borderR, (float wv, Col c), (wv, c))      { borderR(wv); return borderColorR(c); }
        FUNKGUI_UI_FLUENT(D, borderB, (float wv, Col c), (wv, c))      { borderB(wv); return borderColorB(c); }
        FUNKGUI_UI_FLUENT(D, borderL, (float wv, Col c), (wv, c))      { borderL(wv); return borderColorL(c); }

        // corner radii, px
        FUNKGUI_UI_FLUENT(D, roundedTL, (float r), (r))                { return set(Prop::borderTopLeftRadius, vis().borderRadius.topLeft, r); }
        FUNKGUI_UI_FLUENT(D, roundedTR, (float r), (r))                { return set(Prop::borderTopRightRadius, vis().borderRadius.topRight, r); }
        FUNKGUI_UI_FLUENT(D, roundedBR, (float r), (r))                { return set(Prop::borderBottomRightRadius, vis().borderRadius.bottomRight, r); }
        FUNKGUI_UI_FLUENT(D, roundedBL, (float r), (r))                { return set(Prop::borderBottomLeftRadius, vis().borderRadius.bottomLeft, r); }
        FUNKGUI_UI_FLUENT(D, rounded, (float tl, float tr, float br, float bl), (tl, tr, br, bl)) { roundedTL(tl); roundedTR(tr); roundedBR(br); return roundedBL(bl); }
        FUNKGUI_UI_FLUENT(D, rounded, (float r), (r))                  { return rounded(r, r, r, r); }
        FUNKGUI_UI_FLUENT(D, roundedT, (float r), (r))                 { roundedTL(r); return roundedTR(r); }
        FUNKGUI_UI_FLUENT(D, roundedB, (float r), (r))                 { roundedBL(r); return roundedBR(r); }
        FUNKGUI_UI_FLUENT(D, roundedL, (float r), (r))                 { roundedTL(r); return roundedBL(r); }
        FUNKGUI_UI_FLUENT(D, roundedR, (float r), (r))                 { roundedTR(r); return roundedBR(r); }
        FUNKGUI_UI_FLUENT(D, roundedFull, (), ())                      { return rounded(9999.0f); }

        // paint
        FUNKGUI_UI_FLUENT(D, bg, (Col c), (c))                         { return set(Prop::background, vis().background, c); }
        FUNKGUI_UI_FLUENT(D, bg, (const Gradient& g), (g))             { return set(Prop::backgroundGradient, vis().backgroundGradient, g); }
        FUNKGUI_UI_FLUENT(D, opacity, (float v), (v))                  { return set(Prop::opacity, vis().opacity, v); }
        FUNKGUI_UI_FLUENT(D, shadow, (const BoxShadow& s), (s))
        {
            auto& v = vis();
            v.shadows[0] = s;
            v.shadowCount = 1;
            st().mark(Prop::boxShadow);
            return self();
        }
        FUNKGUI_UI_FLUENT(D, shadow, (float x, float y, float blur, Col c), (x, y, blur, c)) { return shadow(BoxShadow{ x, y, blur, 0.0f, c }); }
        FUNKGUI_UI_FLUENT(D, shadow, (float x, float y, float blur, float spread, Col c), (x, y, blur, spread, c)) { return shadow(BoxShadow{ x, y, blur, spread, c }); }
        // appends; beyond kMaxShadows it is dropped
        FUNKGUI_UI_FLUENT(D, addShadow, (const BoxShadow& s), (s))
        {
            auto& v = vis();
            if (v.shadowCount < VisualProps::kMaxShadows)
                v.shadows[v.shadowCount++] = s;
            st().mark(Prop::boxShadow);
            return self();
        }
        FUNKGUI_UI_FLUENT(D, shadowNone, (), ())                       { vis().shadowCount = 0; st().mark(Prop::boxShadow); return self(); }
        FUNKGUI_UI_FLUENT(D, z, (int32_t v), (v))                      { return set(Prop::zIndex, vis().zIndex, v); }
        FUNKGUI_UI_FLUENT(D, overflowX, (Overflow v), (v))             { return set(Prop::overflowX, lay().overflowX, v); }
        FUNKGUI_UI_FLUENT(D, overflowY, (Overflow v), (v))             { return set(Prop::overflowY, lay().overflowY, v); }
        FUNKGUI_UI_FLUENT(D, overflow, (Overflow v), (v))              { overflowX(v); return overflowY(v); }
        FUNKGUI_UI_FLUENT(D, overflowVisible, (), ())                  { return overflow(Overflow::visible); }
        FUNKGUI_UI_FLUENT(D, overflowHidden, (), ())                   { return overflow(Overflow::hidden); }
        FUNKGUI_UI_FLUENT(D, overflowScroll, (), ())                   { return overflow(Overflow::scroll); }
        FUNKGUI_UI_FLUENT(D, overflowXHidden, (), ())                  { return overflowX(Overflow::hidden); }
        FUNKGUI_UI_FLUENT(D, overflowXScroll, (), ())                  { return overflowX(Overflow::scroll); }
        FUNKGUI_UI_FLUENT(D, overflowYHidden, (), ())                  { return overflowY(Overflow::hidden); }
        FUNKGUI_UI_FLUENT(D, overflowYScroll, (), ())                  { return overflowY(Overflow::scroll); }
        FUNKGUI_UI_FLUENT(D, visibility, (Visibility v), (v))          { return set(Prop::visibility, vis().visibility, v); }
        FUNKGUI_UI_FLUENT(D, invisible, (), ())                        { return visibility(Visibility::hidden); }
        FUNKGUI_UI_FLUENT(D, visible, (), ())                          { return visibility(Visibility::visible); }
        FUNKGUI_UI_FLUENT(D, cursor, (Cursor c), (c))                  { return set(Prop::cursor, vis().cursor, c); }
        FUNKGUI_UI_FLUENT(D, pointerEvents, (PointerEvents v), (v))    { return set(Prop::pointerEvents, vis().pointerEvents, v); }
        FUNKGUI_UI_FLUENT(D, pointerEventsNone, (), ())                { return pointerEvents(PointerEvents::none); }
        FUNKGUI_UI_FLUENT(D, pointerEventsAuto, (), ())                { return pointerEvents(PointerEvents::autoEvents); }
        FUNKGUI_UI_FLUENT(D, outlineWidth, (float wv), (wv))           { return set(Prop::outlineWidth, vis().outlineWidth, wv); }
        FUNKGUI_UI_FLUENT(D, outlineOffset, (float v), (v))            { return set(Prop::outlineOffset, vis().outlineOffset, v); }
        FUNKGUI_UI_FLUENT(D, outlineColor, (Col c), (c))               { return set(Prop::outlineColor, vis().outlineColor, c); }
        FUNKGUI_UI_FLUENT(D, outline, (float wv, Col c), (wv, c))      { outlineWidth(wv); return outlineColor(c); }
        FUNKGUI_UI_FLUENT(D, outline, (float wv, Col c, float offset), (wv, c, offset)) { outline(wv, c); return outlineOffset(offset); }
        FUNKGUI_UI_FLUENT(D, outlineNone, (), ())                      { return outlineWidth(0.0f); }
        FUNKGUI_UI_FLUENT(D, translateX, (float v), (v))               { return set(Prop::translateX, vis().translateX, v); }
        FUNKGUI_UI_FLUENT(D, translateY, (float v), (v))               { return set(Prop::translateY, vis().translateY, v); }
        FUNKGUI_UI_FLUENT(D, translate, (float x, float y), (x, y))    { translateX(x); return translateY(y); }

        // transitions (ui/Transition.h): paint changes of this element animate over `seconds` after `delay`
        FUNKGUI_UI_FLUENT(D, transition, (float seconds, Easing e = Easing::ease, float delay = 0.0f), (seconds, e, delay))
        {
            return set(Prop::transition, st().motion, TransitionSpec{ seconds, delay, e });
        }
        FUNKGUI_UI_FLUENT(D, transitionNone, (), ())                   { return set(Prop::transition, st().motion, TransitionSpec{}); }

        // text (inherited, but textOverflow)
        FUNKGUI_UI_FLUENT(D, textColor, (Col c), (c))                  { return set(Prop::color, txt().color, c); }
        FUNKGUI_UI_FLUENT(D, textSize, (float v), (v))                 { return set(Prop::fontSize, txt().fontSize, v); }
        FUNKGUI_UI_FLUENT(D, fontWeight, (float v), (v))               { return set(Prop::fontWeight, txt().fontWeight, v); }
        FUNKGUI_UI_FLUENT(D, bold, (), ())                             { return fontWeight(kBoldWeight); }
        FUNKGUI_UI_FLUENT(D, fontNormal, (), ())                       { return fontWeight(0.0f); }
        FUNKGUI_UI_FLUENT(D, font, (uint16_t id), (id))                { return set(Prop::fontId, txt().fontId, id); }
        FUNKGUI_UI_FLUENT(D, tracking, (float v), (v))                 { return set(Prop::letterSpacing, txt().letterSpacing, v); }
        FUNKGUI_UI_FLUENT(D, lineHeight, (float multiplier), (multiplier)) { return set(Prop::lineHeight, txt().lineHeight, pct(multiplier * 100.0f)); }
        FUNKGUI_UI_FLUENT(D, lineHeightPx, (float v), (v))             { return set(Prop::lineHeight, txt().lineHeight, ui::px(v)); }
        FUNKGUI_UI_FLUENT(D, lineHeightNormal, (), ())                 { return set(Prop::lineHeight, txt().lineHeight, auto_()); }
        FUNKGUI_UI_FLUENT(D, textAlign, (Align a), (a))                { return set(Prop::textAlign, txt().textAlign, a); }
        FUNKGUI_UI_FLUENT(D, textLeft, (), ())                         { return textAlign(Align::left); }
        FUNKGUI_UI_FLUENT(D, textCenter, (), ())                       { return textAlign(Align::centre); }
        FUNKGUI_UI_FLUENT(D, textRight, (), ())                        { return textAlign(Align::right); }
        FUNKGUI_UI_FLUENT(D, whiteSpace, (WhiteSpace v), (v))          { return set(Prop::whiteSpace, txt().whiteSpace, v); }
        FUNKGUI_UI_FLUENT(D, nowrap, (), ())                           { return whiteSpace(WhiteSpace::nowrap); }
        FUNKGUI_UI_FLUENT(D, whitespaceNormal, (), ())                 { return whiteSpace(WhiteSpace::normal); }
        FUNKGUI_UI_FLUENT(D, textOverflow, (TextOverflow v), (v))      { return set(Prop::textOverflow, txt().textOverflow, v); }
        FUNKGUI_UI_FLUENT(D, ellipsis, (), ())                         { return textOverflow(TextOverflow::ellipsis); }
        FUNKGUI_UI_FLUENT(D, textClip, (), ())                         { return textOverflow(TextOverflow::clip); }
        FUNKGUI_UI_FLUENT(D, tabular, (bool on = true), (on))          { return set(Prop::tabularNums, txt().tabularNums, on); }

    private:
        D& self() { return static_cast<D&>(*this); }
        decltype(auto) st() { return static_cast<D&>(*this).styleRef(); }
        auto& lay() { return st().layout; }
        auto& vis() { return st().visual; }
        auto& txt() { return st().text; }

        template <class F, class V>
        D& set(Prop p, F& field, const V& v)
        {
            field = v;
            st().mark(p);
            return self();
        }
    };

    struct Style : Styled<Style>
    {
        LayoutProps layout{};
        VisualProps visual{};
        TextProps   text{};
        PropSet     setMask{};
        TransitionSpec motion{};                                // UI-COMPONENTS: the transition (Prop::transition)

        Style& styleRef() noexcept { return *this; }
        const Style& styleRef() const noexcept { return *this; }

        bool has(Prop p) const noexcept { return setMask.has(p); }
        void mark(Prop p) noexcept      { setMask.add(p); }
        void unmark(Prop p) noexcept    { setMask.remove(p); }
        // Puts P back to its default value and unmarks it.
        void reset(Prop p) noexcept;

        // Copies every property `over` set, and marks it set here. Later refinements win (call in cascade order).
        void refine(const Style& over) noexcept;
        // Fills each inherited property this style did not set from `parent` (a computed style); marks nothing.
        void inheritFrom(const Style& parent) noexcept;

        static bool inherits(Prop p) noexcept;
        static bool affectsLayout(Prop p) noexcept;
        // Interpolated by a transition (ui/Transition.h): the interpolable paint properties.
        static bool transitions(Prop p) noexcept;

        // Value comparisons (the set masks are ignored).
        bool equals(Prop p, const Style& o) const noexcept;
        bool layoutEquals(const Style& o) const noexcept;       // every affectsLayout property equal
        bool operator==(const Style& o) const noexcept;         // every property equal
        Change changes(const Style& o) const noexcept;          // layout if any layout property differs, else paint if
                                                                // any property differs, else none

        // The text properties as the recorder's TextStyle (px, tracking, weight, tabular, font). fontSize means:
        // - font 0 (the bundled face): TextStyle::px, ascent + descent, as before (13 is the type scale's body);
        // - a loaded face (text/Fonts.h): CSS's font-size, the em, so 16 is the em of a 16 px CSS font: px becomes
        //   fontSize * fontSize / text::metrics({fontSize, …, font}).em (about 1.21 × fontSize for Inter). A face that
        //   is not loaded keeps px = fontSize.
        // Every measurement and every paint of the UI layer goes through this, so they agree.
        // Always finite and sane, whatever was set: a non-finite or non-positive fontSize is the default 13, others are
        // clamped to kMinFontSize..kMaxFontSize (before the em conversion; the TextStyle's px is clamped the same way
        // after it); a non-finite letterSpacing or fontWeight is 0, and they are clamped to ±kMaxFontSize and ±1.
        TextStyle textStyle() const noexcept;

        // The line height in px; `normalPx` stands for auto ("normal": the font's own, which only the text layer knows).
        // A percentage is of the sanitised fontSize (above). Always finite, in 0..kMaxLineHeight: a result that is not
        // finite is `normalPx` (0 if that is not finite either); a negative one is 0.
        float usedLineHeight(float normalPx) const noexcept;

        static constexpr float kDefaultFontSize = 13.0f;
        static constexpr float kMinFontSize = 1.0f;
        static constexpr float kMaxFontSize = 2048.0f;
        static constexpr float kMaxLineHeight = 8192.0f;
    };

    // A computed style between a (t = 0) and b (t = 1), t clamped to 0..1, for transitions:
    // - interpolated: every colour (in premultiplied alpha, CSS's way, rounded to the nearest 8-bit value), opacity,
    //   corner radii, border widths, the outline's width, offset and colour, the shadows (pairwise; a shadow only one
    //   side has fades from/to its own colour at alpha 0), fontSize, fontWeight, letterSpacing, flexGrow, flexShrink,
    //   aspectRatio (when both are set), a background gradient of the same kind, spread and stop count (stop positions,
    //   colours and geometry), and every Length whose two values have the same unit and are not auto (sizes, insets,
    //   margins, paddings, gaps, basis, lineHeight).
    // - everything else (enums, zIndex, fontId, a Length whose units differ or that is auto, gradients of different
    //   shapes) is discrete and switches to b's value at t >= 0.5, as CSS's discrete animation.
    // The result's set mask is the union of a's and b's.
    Style lerp(const Style& a, const Style& b, float t) noexcept;

    // A transition's frame (UI-COMPONENTS): `to`, with each property in `props` that Style::transitions() names taken
    // from lerp(from, to, t). Everything else (layout, discrete paint properties, the rest) is `to`'s at once.
    Style transitionLerp(const Style& from, const Style& to, float t, const PropSet& props) noexcept;
}

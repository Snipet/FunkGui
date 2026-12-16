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
// - display is flex or none. There is no block: every element is a flex container (row by default, as CSS's flex);
//   stack vertically with flexCol().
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

    // The fluent setters, mixed in by CRTP: `struct Element : Styled<Element> { Style& styleRef(); … }`. Each writes
    // the property, marks it set on the host's Style and returns D&. A length takes a bare number (logical px) or a
    // Length (ui::pct(50), ui::auto_()). Names follow GPUI/Tailwind: x is horizontal, y vertical; T R B L are sides.
    template <class D>
    struct Styled
    {
        static constexpr float kBoldWeight = 0.05f;           // TextStyle's "reads semibold"; what bold() sets

        // display, position
        D& flex()                         { return set(Prop::display, lay().display, Display::flex); }
        D& hidden()                       { return set(Prop::display, lay().display, Display::none); }
        D& display(Display v)             { return set(Prop::display, lay().display, v); }
        D& relative()                     { return set(Prop::position, lay().position, Position::relative); }
        D& absolute()                     { return set(Prop::position, lay().position, Position::absolute); }
        D& position(Position v)           { return set(Prop::position, lay().position, v); }
        D& top(Length v)                  { return set(Prop::insetTop, lay().inset.top, v); }
        D& right(Length v)                { return set(Prop::insetRight, lay().inset.right, v); }
        D& bottom(Length v)               { return set(Prop::insetBottom, lay().inset.bottom, v); }
        D& left(Length v)                 { return set(Prop::insetLeft, lay().inset.left, v); }
        D& inset(Length v)                { top(v); right(v); bottom(v); return left(v); }
        D& inset(Length t, Length r, Length b, Length l) { top(t); right(r); bottom(b); return left(l); }
        D& insetX(Length v)               { left(v); return right(v); }
        D& insetY(Length v)               { top(v); return bottom(v); }

        // flex container
        D& flexDirection(FlexDirection v) { return set(Prop::flexDirection, lay().flexDirection, v); }
        D& flexRow()                      { return flexDirection(FlexDirection::row); }
        D& flexCol()                      { return flexDirection(FlexDirection::column); }
        D& flexRowReverse()               { return flexDirection(FlexDirection::rowReverse); }
        D& flexColReverse()               { return flexDirection(FlexDirection::columnReverse); }
        D& flexWrap()                     { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::wrap); }
        D& flexWrapReverse()              { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::wrapReverse); }
        D& flexNowrap()                   { return set(Prop::flexWrap, lay().flexWrap, FlexWrap::nowrap); }
        D& flexWrap(FlexWrap v)           { return set(Prop::flexWrap, lay().flexWrap, v); }
        D& alignItems(FlexAlign v)        { return set(Prop::alignItems, lay().alignItems, v); }
        D& itemsStart()                   { return alignItems(FlexAlign::start); }
        D& itemsCenter()                  { return alignItems(FlexAlign::center); }
        D& itemsEnd()                     { return alignItems(FlexAlign::end); }
        D& itemsStretch()                 { return alignItems(FlexAlign::stretch); }
        D& itemsBaseline()                { return alignItems(FlexAlign::baseline); }
        D& justifyContent(FlexAlign v)    { return set(Prop::justifyContent, lay().justifyContent, v); }
        D& justifyStart()                 { return justifyContent(FlexAlign::start); }
        D& justifyCenter()                { return justifyContent(FlexAlign::center); }
        D& justifyEnd()                   { return justifyContent(FlexAlign::end); }
        D& justifyBetween()               { return justifyContent(FlexAlign::spaceBetween); }
        D& justifyAround()                { return justifyContent(FlexAlign::spaceAround); }
        D& justifyEvenly()                { return justifyContent(FlexAlign::spaceEvenly); }
        D& alignContent(FlexAlign v)      { return set(Prop::alignContent, lay().alignContent, v); }
        D& contentStart()                 { return alignContent(FlexAlign::start); }
        D& contentCenter()                { return alignContent(FlexAlign::center); }
        D& contentEnd()                   { return alignContent(FlexAlign::end); }
        D& contentStretch()               { return alignContent(FlexAlign::stretch); }
        D& contentBetween()               { return alignContent(FlexAlign::spaceBetween); }
        D& contentAround()                { return alignContent(FlexAlign::spaceAround); }
        D& contentEvenly()                { return alignContent(FlexAlign::spaceEvenly); }
        D& gap(Length v)                  { gapX(v); return gapY(v); }
        D& gapX(Length v)                 { return set(Prop::columnGap, lay().columnGap, v); }  // between columns
        D& gapY(Length v)                 { return set(Prop::rowGap, lay().rowGap, v); }        // between rows

        // flex item
        D& alignSelf(FlexAlign v)         { return set(Prop::alignSelf, lay().alignSelf, v); }
        D& selfAuto()                     { return alignSelf(FlexAlign::autoAlign); }
        D& selfStart()                    { return alignSelf(FlexAlign::start); }
        D& selfCenter()                   { return alignSelf(FlexAlign::center); }
        D& selfEnd()                      { return alignSelf(FlexAlign::end); }
        D& selfStretch()                  { return alignSelf(FlexAlign::stretch); }
        D& selfBaseline()                 { return alignSelf(FlexAlign::baseline); }
        D& grow(float v = 1.0f)           { return set(Prop::flexGrow, lay().flexGrow, v); }
        D& grow0()                        { return grow(0.0f); }
        D& shrink(float v = 1.0f)         { return set(Prop::flexShrink, lay().flexShrink, v); }
        D& shrink0()                      { return shrink(0.0f); }
        D& basis(Length v)                { return set(Prop::flexBasis, lay().flexBasis, v); }
        D& flex(float g, float s, Length b) { grow(g); shrink(s); return basis(b); }   // CSS's flex shorthand
        D& flex1()                        { return flex(1.0f, 1.0f, pct(0.0f)); }       // flex: 1 1 0%
        D& flexAuto()                     { return flex(1.0f, 1.0f, auto_()); }         // flex: 1 1 auto
        D& flexInitial()                  { return flex(0.0f, 1.0f, auto_()); }         // flex: 0 1 auto
        D& flexNone()                     { return flex(0.0f, 0.0f, auto_()); }         // flex: none

        // sizes
        D& w(Length v)                    { return set(Prop::width, lay().width, v); }
        D& h(Length v)                    { return set(Prop::height, lay().height, v); }
        D& size(Length v)                 { w(v); return h(v); }
        D& size(Length wv, Length hv)     { w(wv); return h(hv); }
        D& minW(Length v)                 { return set(Prop::minWidth, lay().minWidth, v); }
        D& minH(Length v)                 { return set(Prop::minHeight, lay().minHeight, v); }
        D& maxW(Length v)                 { return set(Prop::maxWidth, lay().maxWidth, v); }
        D& maxH(Length v)                 { return set(Prop::maxHeight, lay().maxHeight, v); }
        D& wFull()                        { return w(pct(100.0f)); }
        D& hFull()                        { return h(pct(100.0f)); }
        D& sizeFull()                     { wFull(); return hFull(); }
        D& aspect(float widthOverHeight)  { return set(Prop::aspectRatio, lay().aspectRatio, widthOverHeight); }

        // padding, margin (auto margins absorb free space)
        D& pt(Length v)                   { return set(Prop::paddingTop, lay().padding.top, v); }
        D& pr(Length v)                   { return set(Prop::paddingRight, lay().padding.right, v); }
        D& pb(Length v)                   { return set(Prop::paddingBottom, lay().padding.bottom, v); }
        D& pl(Length v)                   { return set(Prop::paddingLeft, lay().padding.left, v); }
        D& px(Length v)                   { pl(v); return pr(v); }
        D& py(Length v)                   { pt(v); return pb(v); }
        D& p(Length v)                    { px(v); return py(v); }
        D& mt(Length v)                   { return set(Prop::marginTop, lay().margin.top, v); }
        D& mr(Length v)                   { return set(Prop::marginRight, lay().margin.right, v); }
        D& mb(Length v)                   { return set(Prop::marginBottom, lay().margin.bottom, v); }
        D& ml(Length v)                   { return set(Prop::marginLeft, lay().margin.left, v); }
        D& mx(Length v)                   { ml(v); return mr(v); }
        D& my(Length v)                   { mt(v); return mb(v); }
        D& m(Length v)                    { mx(v); return my(v); }
        D& mxAuto()                       { return mx(auto_()); }
        D& myAuto()                       { return my(auto_()); }
        D& mAuto()                        { return m(auto_()); }
        D& mtAuto()                       { return mt(auto_()); }
        D& mrAuto()                       { return mr(auto_()); }
        D& mbAuto()                       { return mb(auto_()); }
        D& mlAuto()                       { return ml(auto_()); }

        // border (widths are layout; colours paint)
        D& borderT(float wv)              { return set(Prop::borderTopWidth, lay().border.top, wv); }
        D& borderR(float wv)              { return set(Prop::borderRightWidth, lay().border.right, wv); }
        D& borderB(float wv)              { return set(Prop::borderBottomWidth, lay().border.bottom, wv); }
        D& borderL(float wv)              { return set(Prop::borderLeftWidth, lay().border.left, wv); }
        D& borderX(float wv)              { borderL(wv); return borderR(wv); }
        D& borderY(float wv)              { borderT(wv); return borderB(wv); }
        D& border(float wv)               { borderX(wv); return borderY(wv); }
        D& borderColorT(Col c)            { return set(Prop::borderTopColor, vis().borderColor.top, c); }
        D& borderColorR(Col c)            { return set(Prop::borderRightColor, vis().borderColor.right, c); }
        D& borderColorB(Col c)            { return set(Prop::borderBottomColor, vis().borderColor.bottom, c); }
        D& borderColorL(Col c)            { return set(Prop::borderLeftColor, vis().borderColor.left, c); }
        D& borderColor(Col c)             { borderColorT(c); borderColorR(c); borderColorB(c); return borderColorL(c); }
        D& border(float wv, Col c)        { border(wv); return borderColor(c); }
        D& borderT(float wv, Col c)       { borderT(wv); return borderColorT(c); }
        D& borderR(float wv, Col c)       { borderR(wv); return borderColorR(c); }
        D& borderB(float wv, Col c)       { borderB(wv); return borderColorB(c); }
        D& borderL(float wv, Col c)       { borderL(wv); return borderColorL(c); }

        // corner radii, px
        D& roundedTL(float r)             { return set(Prop::borderTopLeftRadius, vis().borderRadius.topLeft, r); }
        D& roundedTR(float r)             { return set(Prop::borderTopRightRadius, vis().borderRadius.topRight, r); }
        D& roundedBR(float r)             { return set(Prop::borderBottomRightRadius, vis().borderRadius.bottomRight, r); }
        D& roundedBL(float r)             { return set(Prop::borderBottomLeftRadius, vis().borderRadius.bottomLeft, r); }
        D& rounded(float tl, float tr, float br, float bl) { roundedTL(tl); roundedTR(tr); roundedBR(br); return roundedBL(bl); }
        D& rounded(float r)               { return rounded(r, r, r, r); }
        D& roundedT(float r)              { roundedTL(r); return roundedTR(r); }
        D& roundedB(float r)              { roundedBL(r); return roundedBR(r); }
        D& roundedL(float r)              { roundedTL(r); return roundedBL(r); }
        D& roundedR(float r)              { roundedTR(r); return roundedBR(r); }
        D& roundedFull()                  { return rounded(9999.0f); }

        // paint
        D& bg(Col c)                      { return set(Prop::background, vis().background, c); }
        D& bg(const Gradient& g)          { return set(Prop::backgroundGradient, vis().backgroundGradient, g); }
        D& opacity(float v)               { return set(Prop::opacity, vis().opacity, v); }
        D& shadow(const BoxShadow& s)
        {
            auto& v = vis();
            v.shadows[0] = s;
            v.shadowCount = 1;
            st().mark(Prop::boxShadow);
            return self();
        }
        D& shadow(float x, float y, float blur, Col c)              { return shadow(BoxShadow{ x, y, blur, 0.0f, c }); }
        D& shadow(float x, float y, float blur, float spread, Col c) { return shadow(BoxShadow{ x, y, blur, spread, c }); }
        D& addShadow(const BoxShadow& s)                           // appends; beyond kMaxShadows it is dropped
        {
            auto& v = vis();
            if (v.shadowCount < VisualProps::kMaxShadows)
                v.shadows[v.shadowCount++] = s;
            st().mark(Prop::boxShadow);
            return self();
        }
        D& shadowNone()                   { vis().shadowCount = 0; st().mark(Prop::boxShadow); return self(); }
        D& z(int32_t v)                   { return set(Prop::zIndex, vis().zIndex, v); }
        D& overflowX(Overflow v)          { return set(Prop::overflowX, lay().overflowX, v); }
        D& overflowY(Overflow v)          { return set(Prop::overflowY, lay().overflowY, v); }
        D& overflow(Overflow v)           { overflowX(v); return overflowY(v); }
        D& overflowVisible()              { return overflow(Overflow::visible); }
        D& overflowHidden()               { return overflow(Overflow::hidden); }
        D& overflowScroll()               { return overflow(Overflow::scroll); }
        D& overflowXHidden()              { return overflowX(Overflow::hidden); }
        D& overflowXScroll()              { return overflowX(Overflow::scroll); }
        D& overflowYHidden()              { return overflowY(Overflow::hidden); }
        D& overflowYScroll()              { return overflowY(Overflow::scroll); }
        D& visibility(Visibility v)       { return set(Prop::visibility, vis().visibility, v); }
        D& invisible()                    { return visibility(Visibility::hidden); }
        D& visible()                      { return visibility(Visibility::visible); }
        D& cursor(Cursor c)               { return set(Prop::cursor, vis().cursor, c); }
        D& pointerEvents(PointerEvents v) { return set(Prop::pointerEvents, vis().pointerEvents, v); }
        D& pointerEventsNone()            { return pointerEvents(PointerEvents::none); }
        D& pointerEventsAuto()            { return pointerEvents(PointerEvents::autoEvents); }
        D& outlineWidth(float wv)         { return set(Prop::outlineWidth, vis().outlineWidth, wv); }
        D& outlineOffset(float v)         { return set(Prop::outlineOffset, vis().outlineOffset, v); }
        D& outlineColor(Col c)            { return set(Prop::outlineColor, vis().outlineColor, c); }
        D& outline(float wv, Col c)       { outlineWidth(wv); return outlineColor(c); }
        D& outline(float wv, Col c, float offset) { outline(wv, c); return outlineOffset(offset); }
        D& outlineNone()                  { return outlineWidth(0.0f); }
        D& translateX(float v)            { return set(Prop::translateX, vis().translateX, v); }
        D& translateY(float v)            { return set(Prop::translateY, vis().translateY, v); }
        D& translate(float x, float y)    { translateX(x); return translateY(y); }

        // transitions (ui/Transition.h): paint changes of this element animate over `seconds` after `delay`
        D& transition(float seconds, Easing e = Easing::ease, float delay = 0.0f)
        {
            return set(Prop::transition, st().motion, TransitionSpec{ seconds, delay, e });
        }
        D& transitionNone()               { return set(Prop::transition, st().motion, TransitionSpec{}); }

        // text (inherited, but textOverflow)
        D& textColor(Col c)               { return set(Prop::color, txt().color, c); }
        D& textSize(float v)              { return set(Prop::fontSize, txt().fontSize, v); }
        D& fontWeight(float v)            { return set(Prop::fontWeight, txt().fontWeight, v); }
        D& bold()                         { return fontWeight(kBoldWeight); }
        D& fontNormal()                   { return fontWeight(0.0f); }
        D& font(uint16_t id)              { return set(Prop::fontId, txt().fontId, id); }
        D& tracking(float v)              { return set(Prop::letterSpacing, txt().letterSpacing, v); }
        D& lineHeight(float multiplier)   { return set(Prop::lineHeight, txt().lineHeight, pct(multiplier * 100.0f)); }
        D& lineHeightPx(float v)          { return set(Prop::lineHeight, txt().lineHeight, ui::px(v)); }
        D& lineHeightNormal()             { return set(Prop::lineHeight, txt().lineHeight, auto_()); }
        D& textAlign(Align a)             { return set(Prop::textAlign, txt().textAlign, a); }
        D& textLeft()                     { return textAlign(Align::left); }
        D& textCenter()                   { return textAlign(Align::centre); }
        D& textRight()                    { return textAlign(Align::right); }
        D& whiteSpace(WhiteSpace v)       { return set(Prop::whiteSpace, txt().whiteSpace, v); }
        D& nowrap()                       { return whiteSpace(WhiteSpace::nowrap); }
        D& whitespaceNormal()             { return whiteSpace(WhiteSpace::normal); }
        D& textOverflow(TextOverflow v)   { return set(Prop::textOverflow, txt().textOverflow, v); }
        D& ellipsis()                     { return textOverflow(TextOverflow::ellipsis); }
        D& textClip()                     { return textOverflow(TextOverflow::clip); }
        D& tabular(bool on = true)        { return set(Prop::tabularNums, txt().tabularNums, on); }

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
        TextStyle textStyle() const noexcept;

        // The line height in px; `normalPx` stands for auto ("normal": the font's own, which only the text layer knows).
        float usedLineHeight(float normalPx) const noexcept { return text.lineHeight.resolve(text.fontSize, normalPx); }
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

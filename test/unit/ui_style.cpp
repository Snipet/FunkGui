// FUNKGUI_TEST name=fg.ui.style timeout=120 gpu=0
//
// fg.ui.style: ui::Length (ui/Length.h), the colour helpers (ui/Color.h) and ui::Style with its fluent setters
// (ui/Style.h): Length's conversions, resolution and arithmetic; rgb/rgba/hsl; which property each setter writes and
// marks; refine order and per-side refinement; reset; CSS inheritance; changes()/layoutEquals(); lerp's interpolated
// and discrete properties; the Styled mixin on a host of its own. Spec rows only. The note style_bytes is
// sizeof(Style).

#include <funkgui/test/Harness.h>
#include <funkgui/ui/Color.h>
#include <funkgui/ui/Length.h>
#include <funkgui/ui/Style.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <type_traits>

namespace T = funkgui::test;
namespace ui = funkgui::ui;
using funkgui::Col;
using ui::Prop;
using ui::Style;

namespace
{
    int64_t rgba32(Col c) { return (int64_t{ c.r } << 24) | (int64_t{ c.g } << 16) | (int64_t{ c.b } << 8) | c.a; }

    // A host of the mixin that is not a Style (as an Element or a style-sheet rule is).
    struct Host : ui::Styled<Host>
    {
        Style s;
        Style& styleRef() { return s; }
    };

    // Exactly the properties in `want` are set.
    bool onlySet(const Style& s, std::initializer_list<Prop> want)
    {
        ui::PropSet expect;
        for (Prop p : want)
            expect.add(p);
        return s.setMask == expect;
    }

    static_assert(std::is_trivially_copyable_v<ui::Length>, "Length is plain data");
    static_assert(std::is_trivially_copyable_v<Style>, "Style copies as a memcpy");
    static_assert(ui::rgb(0x3b82f6).r == 0x3b && ui::rgb(0x3b82f6).b == 0xf6 && ui::rgb(0x3b82f6).a == 255,
                  "rgb is constexpr");
    static_assert(ui::hsl(0.0f, 1.0f, 0.5f).r == 255 && ui::hsl(0.0f, 1.0f, 0.5f).g == 0, "hsl is constexpr");
    static_assert(ui::pct(50).resolve(200.0f, 0.0f) == 100.0f, "Length::resolve is constexpr");
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.style", "", argc, argv);
    P.note("style_bytes", std::to_string(sizeof(Style)));

    // ---- Length ---------------------------------------------------------------------------------------------------
    {
        const ui::Length a = 12, b = 2.5f, c = 1.5;
        P.eq("length.int_is_px", a.isPx() && a.value == 12.0f, 1);
        P.eq("length.float_is_px", b.isPx() && b.value == 2.5f, 1);
        P.eq("length.double_is_px", c.isPx() && c.value == 1.5f, 1);
        P.eq("length.default_is_0px", ui::Length{}.isPx() && ui::Length{}.value == 0.0f, 1);
        P.eq("length.pct", ui::pct(25).isPercent(), 1);
        P.eq("length.auto", ui::auto_().isAuto(), 1);
        P.near("length.rems", ui::rems(1.5f).value, 24.0, 0.0);
        P.eq("length.eq", ui::px(3) == ui::Length(3), 1);
        P.eq("length.neq_unit", ui::px(3) == ui::pct(3), 0);
        P.eq("length.auto_eq_ignores_value", ui::Length(5.0f, ui::Length::Unit::auto_) == ui::auto_(), 1);
        P.near("length.resolve_px", ui::px(7).resolve(100.0f, -1.0f), 7.0, 0.0);
        P.near("length.resolve_pct", ui::pct(30).resolve(200.0f, -1.0f), 60.0, 0.0);
        P.near("length.resolve_auto_fallback", ui::auto_().resolve(200.0f, -1.0f), -1.0, 0.0);
        P.near("length.resolve_pct_of_nan_fallback", ui::pct(30).resolve(std::nanf(""), -1.0f), -1.0, 0.0);
        P.eq("length.sum_same_unit", ui::px(3) + ui::px(4) == ui::px(7), 1);
        P.eq("length.sum_mixed_keeps_left", ui::px(3) + ui::pct(4) == ui::px(3), 1);
        P.eq("length.diff", ui::pct(10) - ui::pct(4) == ui::pct(6), 1);
        P.eq("length.scale", ui::pct(10) * 2.0f == ui::pct(20), 1);
        P.eq("length.neg_auto_stays", (-ui::auto_()).isAuto(), 1);
        P.eq("edges.all", ui::Edges<int>::all(3) == ui::Edges<int>{ 3, 3, 3, 3 }, 1);
        P.eq("edges.xy", ui::Edges<int>::xy(1, 2) == ui::Edges<int>{ 2, 1, 2, 1 }, 1);
        P.eq("corners.all", ui::Corners<float>::all(2.0f).bottomLeft == 2.0f, 1);
    }

    // ---- colours --------------------------------------------------------------------------------------------------
    {
        P.eq("color.rgb", rgba32(ui::rgb(0x3b82f6)), 0x3b82f6ff);
        P.eq("color.rgba_hex", rgba32(ui::rgba(0x11223344)), 0x11223344);
        P.eq("color.rgba_channels", rgba32(ui::rgba(10, 20, 300, 0.5f)), (int64_t{ 10 } << 24) | (20 << 16) | (255 << 8) | 128);
        P.eq("color.rgba_alpha_clamped", ui::rgba(0, 0, 0, 2.0f).a, 255);
        P.eq("color.hsl_red", rgba32(ui::hsl(0, 1, 0.5f)), 0xff0000ff);
        P.eq("color.hsl_green_dark", rgba32(ui::hsl(120, 1, 0.25f)), 0x008000ff);     // CSS: hsl(120 100% 25%)
        P.eq("color.hsl_blue", rgba32(ui::hsl(240, 1, 0.5f)), 0x0000ffff);
        P.eq("color.hsl_grey", rgba32(ui::hsl(77, 0, 0.5f)), 0x808080ff);
        P.eq("color.hsl_hue_wraps", rgba32(ui::hsl(480, 1, 0.5f)), rgba32(ui::hsl(120, 1, 0.5f)));
        P.eq("color.hsl_negative_hue", rgba32(ui::hsl(-120, 1, 0.5f)), rgba32(ui::hsl(240, 1, 0.5f)));
        P.eq("color.hsla_alpha", ui::hsla(0, 1, 0.5f, 0.25f).a, 64);
        P.eq("color.transparent", rgba32(ui::transparent()), 0);
        P.eq("color.black", rgba32(ui::black()), 0x000000ff);
        P.eq("color.white", rgba32(ui::white()), 0xffffffffLL);
    }

    // ---- setters write and mark exactly their properties ------------------------------------------------------------
    {
        Style s;
        P.eq("set.default_empty", s.setMask.empty(), 1);
        s.w(120);
        P.eq("set.w", s.layout.width == ui::px(120) && onlySet(s, { Prop::width }), 1);
        Style p; p.p(4);
        P.eq("set.p_four_sides", onlySet(p, { Prop::paddingTop, Prop::paddingRight, Prop::paddingBottom, Prop::paddingLeft })
                                 && p.layout.padding == ui::Edges<ui::Length>::all(4), 1);
        Style px; px.px(ui::pct(5));
        P.eq("set.px_sides", onlySet(px, { Prop::paddingLeft, Prop::paddingRight }) && px.layout.padding.left == ui::pct(5), 1);
        Style m; m.mxAuto();
        P.eq("set.mx_auto", onlySet(m, { Prop::marginLeft, Prop::marginRight }) && m.layout.margin.right.isAuto(), 1);
        Style f; f.flex1();
        P.eq("set.flex1", onlySet(f, { Prop::flexGrow, Prop::flexShrink, Prop::flexBasis }) && f.layout.flexGrow == 1.0f
                          && f.layout.flexBasis == ui::pct(0), 1);
        Style g; g.gapX(3).gapY(5);
        P.eq("set.gaps", g.layout.columnGap == ui::px(3) && g.layout.rowGap == ui::px(5)
                         && onlySet(g, { Prop::columnGap, Prop::rowGap }), 1);
        Style d; d.flexCol().flexWrapReverse().itemsCenter().justifyBetween().contentEvenly().selfEnd();
        P.eq("set.flex_container", d.layout.flexDirection == ui::FlexDirection::column
                                   && d.layout.flexWrap == ui::FlexWrap::wrapReverse
                                   && d.layout.alignItems == ui::FlexAlign::center
                                   && d.layout.justifyContent == ui::FlexAlign::spaceBetween
                                   && d.layout.alignContent == ui::FlexAlign::spaceEvenly
                                   && d.layout.alignSelf == ui::FlexAlign::end, 1);
        Style a; a.absolute().inset(0).top(ui::pct(10)).z(3);
        P.eq("set.absolute", a.layout.position == ui::Position::absolute && a.layout.inset.top == ui::pct(10)
                             && a.layout.inset.left == ui::px(0) && a.visual.zIndex == 3, 1);
        Style sz; sz.sizeFull().minW(10).maxH(ui::pct(50)).aspect(1.5f);
        P.eq("set.sizes", sz.layout.width == ui::pct(100) && sz.layout.height == ui::pct(100)
                          && sz.layout.minWidth == ui::px(10) && sz.layout.maxHeight == ui::pct(50)
                          && sz.layout.aspectRatio == 1.5f, 1);
        Style b; b.border(2, ui::rgb(0xff0000)).borderL(5);
        P.eq("set.border", b.layout.border.left == 5.0f && b.layout.border.top == 2.0f
                           && rgba32(b.visual.borderColor.bottom) == 0xff0000ff
                           && b.has(Prop::borderTopColor) && !b.has(Prop::background), 1);
        Style r; r.rounded(8).roundedB(2);
        P.eq("set.radii", r.visual.borderRadius.topLeft == 8.0f && r.visual.borderRadius.bottomLeft == 2.0f
                          && r.visual.borderRadius.bottomRight == 2.0f, 1);
        Style full; full.roundedFull();
        P.eq("set.rounded_full", full.visual.borderRadius.topRight >= 9999.0f, 1);
        Style bg; bg.bg(ui::rgb(0x112233)).bg(funkgui::Gradient::linear(90, ui::black(), ui::white()));
        P.eq("set.bg_both", bg.has(Prop::background) && bg.has(Prop::backgroundGradient)
                            && bg.visual.backgroundGradient.kind == funkgui::Gradient::Kind::linear, 1);
        Style sh; sh.shadow(0, 4, 8, ui::rgba(0, 0, 0, 0.5f)).addShadow({ 0, 1, 2, 0, ui::black() }).addShadow({});
        P.eq("set.shadows", sh.visual.shadowCount == 2 && sh.visual.shadows[0].blur == 8.0f
                            && sh.visual.shadows[1].y == 1.0f && onlySet(sh, { Prop::boxShadow }), 1);
        Style o; o.opacity(0.5f).overflowYScroll().invisible().cursor(funkgui::Cursor::pointingHand).pointerEventsNone();
        P.eq("set.visual", o.visual.opacity == 0.5f && o.layout.overflowY == ui::Overflow::scroll
                           && o.layout.overflowX == ui::Overflow::visible
                           && o.visual.visibility == ui::Visibility::hidden
                           && o.visual.cursor == funkgui::Cursor::pointingHand
                           && o.visual.pointerEvents == ui::PointerEvents::none, 1);
        Style h; h.hidden();
        P.eq("set.hidden_is_display_none", h.layout.display == ui::Display::none && onlySet(h, { Prop::display }), 1);
        Style t; t.textColor(ui::white()).textSize(18).bold().font(2).tracking(0.5f).lineHeight(1.25f).textCenter()
                  .nowrap().ellipsis().tabular();
        P.eq("set.text", rgba32(t.text.color) == 0xffffffffLL && t.text.fontSize == 18.0f
                         && t.text.fontWeight == Style::kBoldWeight && t.text.fontId == 2
                         && t.text.letterSpacing == 0.5f && t.text.lineHeight == ui::pct(125)
                         && t.text.textAlign == funkgui::Align::centre && t.text.whiteSpace == ui::WhiteSpace::nowrap
                         && t.text.textOverflow == ui::TextOverflow::ellipsis && t.text.tabularNums, 1);
        P.near("set.line_height_px", Style{}.usedLineHeight(16.0f), 16.0, 0.0);
        P.near("set.line_height_mult", t.usedLineHeight(16.0f), 22.5, 1e-5);
        Style lp; lp.textSize(10).lineHeightPx(14);
        P.near("set.line_height_abs", lp.usedLineHeight(99.0f), 14.0, 0.0);
        const funkgui::TextStyle ts = t.textStyle();
        P.eq("set.text_style", ts.px == 18.0f && ts.tracking == 0.5f && ts.weight == Style::kBoldWeight && ts.tabular, 1);

        // The mixin on another host, and chaining returns the host.
        Host host;
        Host& same = host.flex().flexRow().gap(8).p(16).bg(ui::rgb(0x334155)).rounded(6);
        P.eq("mixin.returns_host", &same == &host, 1);
        P.eq("mixin.writes_host_style", host.s.layout.rowGap == ui::px(8) && host.s.visual.borderRadius.topLeft == 6.0f
                                        && host.s.has(Prop::display), 1);
    }

    // ---- refine, reset ----------------------------------------------------------------------------------------------
    {
        Style base;
        base.w(100).h(50).bg(ui::rgb(0x111111)).p(8);
        Style hover;
        hover.bg(ui::rgb(0x222222)).pt(2);
        Style active;
        active.bg(ui::rgb(0x333333));
        Style s = base;
        s.refine(hover);
        P.eq("refine.copies_set", rgba32(s.visual.background), 0x222222ff);
        P.eq("refine.keeps_unset", s.layout.width == ui::px(100), 1);
        P.eq("refine.per_side", s.layout.padding.top == ui::px(2) && s.layout.padding.left == ui::px(8), 1);
        s.refine(active);
        P.eq("refine.later_wins", rgba32(s.visual.background), 0x333333ff);
        Style rev = base;
        rev.refine(active);
        rev.refine(hover);
        P.eq("refine.order_matters", rgba32(rev.visual.background), 0x222222ff);
        P.eq("refine.mask_union", s.has(Prop::paddingTop) && s.has(Prop::width) && s.has(Prop::background), 1);
        Style none;
        Style untouched = base;
        untouched.refine(none);
        P.eq("refine.empty_is_noop", untouched == base && untouched.setMask == base.setMask, 1);
        s.reset(Prop::width);
        P.eq("reset.default_and_unmarked", s.layout.width.isAuto() && !s.has(Prop::width), 1);
        // a refinement that sets a value equal to the default still counts (it is explicit)
        Style def;
        def.opacity(1.0f);
        Style faded;
        faded.opacity(0.3f);
        faded.refine(def);
        P.near("refine.explicit_default", faded.visual.opacity, 1.0, 0.0);
    }

    // ---- inheritance ----------------------------------------------------------------------------------------------------
    {
        P.eq("inherits.color", Style::inherits(Prop::color), 1);
        P.eq("inherits.font_size", Style::inherits(Prop::fontSize), 1);
        P.eq("inherits.cursor", Style::inherits(Prop::cursor), 1);
        P.eq("inherits.visibility", Style::inherits(Prop::visibility), 1);
        P.eq("inherits.not_text_overflow", Style::inherits(Prop::textOverflow), 0);
        P.eq("inherits.not_background", Style::inherits(Prop::background), 0);
        P.eq("inherits.not_width", Style::inherits(Prop::width), 0);
        Style parent;
        parent.textColor(ui::rgb(0xabcdef)).textSize(20).ellipsis().bg(ui::rgb(0x010101)).cursor(funkgui::Cursor::grab);
        Style child;
        child.textSize(12);
        child.inheritFrom(parent);
        P.eq("inherit.fills_unset", rgba32(child.text.color), 0xabcdefff);
        P.near("inherit.keeps_set", child.text.fontSize, 12.0, 0.0);
        P.eq("inherit.not_non_inherited", child.text.textOverflow == ui::TextOverflow::clip
                                          && child.visual.background.a == 0, 1);
        P.eq("inherit.cursor", child.visual.cursor == funkgui::Cursor::grab, 1);
        P.eq("inherit.marks_nothing", !child.has(Prop::color) && child.has(Prop::fontSize), 1);
        // grandchild inherits the computed value through an unset child
        Style grand;
        grand.inheritFrom(child);
        P.near("inherit.through_chain", grand.text.fontSize, 12.0, 0.0);
    }

    // ---- changes, layoutEquals --------------------------------------------------------------------------------------
    {
        Style a;
        a.w(10).bg(ui::black());
        Style b = a;
        P.eq("changes.none", static_cast<int64_t>(a.changes(b)), static_cast<int64_t>(ui::Change::none));
        b.bg(ui::white());
        P.eq("changes.paint", static_cast<int64_t>(a.changes(b)), static_cast<int64_t>(ui::Change::paint));
        P.eq("changes.paint_layout_equal", a.layoutEquals(b), 1);
        b.pt(1);
        P.eq("changes.layout", static_cast<int64_t>(a.changes(b)), static_cast<int64_t>(ui::Change::layout));
        Style c = a;
        c.textSize(30);
        P.eq("changes.font_size_is_layout", static_cast<int64_t>(a.changes(c)), static_cast<int64_t>(ui::Change::layout));
        Style d = a;
        d.textColor(ui::white()).opacity(0.5f).z(2).cursor(funkgui::Cursor::crosshair).textRight();
        P.eq("changes.text_color_is_paint", static_cast<int64_t>(a.changes(d)), static_cast<int64_t>(ui::Change::paint));
        P.eq("affects.border_width", Style::affectsLayout(Prop::borderLeftWidth), 1);
        P.eq("affects.overflow", Style::affectsLayout(Prop::overflowX), 1);
        P.eq("affects.not_radius", Style::affectsLayout(Prop::borderTopLeftRadius), 0);
        P.eq("affects.not_shadow", Style::affectsLayout(Prop::boxShadow), 0);
        P.eq("affects.letter_spacing", Style::affectsLayout(Prop::letterSpacing), 1);
        Style e = a;
        e.mark(Prop::height);
        P.eq("equals.ignores_mask", e == a, 1);
        P.eq("equals.per_prop", a.equals(Prop::width, e) && !a.equals(Prop::background, b), 1);
    }

    // ---- lerp ------------------------------------------------------------------------------------------------------
    {
        Style a, b;
        a.bg(ui::rgb(0x000000)).opacity(0.0f).w(100).h(ui::pct(10)).rounded(0).border(0).flexRow()
         .shadow(0, 0, 0, ui::rgba(0, 0, 0, 0.0f)).textSize(10);
        b.bg(ui::rgb(0xffffff)).opacity(1.0f).w(200).h(50).rounded(8).border(2).flexCol()
         .shadow(0, 4, 8, ui::black()).textSize(20).pt(4);
        const Style m = ui::lerp(a, b, 0.5f);
        P.eq("lerp.color_mid", rgba32(m.visual.background), 0x808080ff);
        P.near("lerp.opacity", m.visual.opacity, 0.5, 1e-6);
        P.eq("lerp.same_unit_length", m.layout.width == ui::px(150), 1);
        P.eq("lerp.mixed_units_switch_at_half", m.layout.height == ui::px(50), 1);
        P.eq("lerp.mixed_units_before_half", ui::lerp(a, b, 0.49f).layout.height == ui::pct(10), 1);
        P.near("lerp.radius", m.visual.borderRadius.bottomLeft, 4.0, 1e-6);
        P.near("lerp.border_width", m.layout.border.top, 1.0, 1e-6);
        P.near("lerp.shadow_blur", m.visual.shadows[0].blur, 4.0, 1e-6);
        P.eq("lerp.discrete_at_half", m.layout.flexDirection == ui::FlexDirection::column, 1);
        P.eq("lerp.discrete_before_half", ui::lerp(a, b, 0.25f).layout.flexDirection == ui::FlexDirection::row, 1);
        P.near("lerp.font_size", m.text.fontSize, 15.0, 1e-6);
        P.eq("lerp.mask_union", m.has(Prop::paddingTop) && m.has(Prop::background), 1);
        P.eq("lerp.t0_is_a", ui::lerp(a, b, 0.0f) == a, 1);
        P.eq("lerp.t1_is_b", ui::lerp(a, b, 1.0f) == b, 1);
        P.eq("lerp.t_clamped", ui::lerp(a, b, 7.0f) == b, 1);
        // premultiplied: from transparent, the colour is b's at every t (no dark fringe), only alpha grows
        Style tr, red;
        tr.bg(ui::transparent());
        red.bg(ui::rgb(0xff0000));
        const Col q = ui::lerp(tr, red, 0.25f).visual.background;
        P.eq("lerp.premultiplied_from_transparent", rgba32(q), 0xff000040);
        // a shadow appearing fades in from transparent
        Style ns, ws;
        ws.shadow(0, 2, 4, ui::black());
        const Style ms = ui::lerp(ns, ws, 0.5f);
        P.eq("lerp.shadow_appears", ms.visual.shadowCount == 1 && ms.visual.shadows[0].color.a == 128
                                    && ms.visual.shadows[0].blur == 4.0f, 1);
        // gradients of one shape interpolate stop colours
        Style g1, g2;
        g1.bg(funkgui::Gradient::linear(0, ui::black(), ui::black()));
        g2.bg(funkgui::Gradient::linear(90, ui::white(), ui::white()));
        const Style mg = ui::lerp(g1, g2, 0.5f);
        P.near("lerp.gradient_angle", mg.visual.backgroundGradient.angle, 45.0, 1e-5);
        P.eq("lerp.gradient_stop", mg.visual.backgroundGradient.stops[1].col.r, 128);
    }

    // ---- outline ----------------------------------------------------------------------------------------------------
    {
        Style a;
        a.outline(2.0f, Col{ 255, 0, 0, 255 }, 3.0f);
        P.eq("outline.marks", onlySet(a, { Prop::outlineWidth, Prop::outlineColor, Prop::outlineOffset }), 1);
        P.eq("outline.paint_only", !Style::affectsLayout(Prop::outlineWidth) && !Style::inherits(Prop::outlineWidth), 1);
        Style b = a;
        b.outlineNone();
        P.eq("outline.none", b.visual.outlineWidth == 0.0f && b.has(Prop::outlineWidth), 1);
        P.eq("outline.changes_paint", a.changes(b) == ui::Change::paint, 1);
        P.near("outline.lerp", ui::lerp(a, b, 0.5f).visual.outlineWidth, 1.0, 1e-6);
        Style c;
        c.refine(a);
        P.eq("outline.refine", c.visual.outlineOffset == 3.0f && c.visual.outlineColor.r == 255, 1);
        c.reset(Prop::outlineWidth);
        P.eq("outline.reset", c.visual.outlineWidth == 0.0f && !c.has(Prop::outlineWidth), 1);
    }

    // ---- textStyle() and usedLineHeight() are finite and sane whatever was set ----------------------------------------
    {
        const float inf = INFINITY, nan = NAN;
        int k = 0;
        for (float v : { nan, inf, -inf, 0.0f, -4.0f })
        {
            Style s;
            s.textSize(v).tracking(nan).fontWeight(inf);
            const funkgui::TextStyle ts = s.textStyle();
            P.eq("text_sane.size_default." + std::to_string(k++),
                 ts.px == Style::kDefaultFontSize && ts.tracking == 0.0f && ts.weight == 0.0f, 1);
        }
        P.near("text_sane.size_clamped_hi", Style().textSize(1e9f).textStyle().px, Style::kMaxFontSize, 0.0);
        P.near("text_sane.size_clamped_lo", Style().textSize(0.01f).textStyle().px, Style::kMinFontSize, 0.0);
        P.near("text_sane.weight_clamped", Style().fontWeight(5.0f).textStyle().weight, 1.0, 0.0);
        P.near("text_sane.size_kept", Style().textSize(18).textStyle().px, 18.0, 0.0);
        P.near("text_sane.lh_inf_px", Style().lineHeightPx(inf).usedLineHeight(16.0f), 16.0, 0.0);
        P.near("text_sane.lh_inf_mult", Style().lineHeight(inf).usedLineHeight(16.0f), 16.0, 0.0);
        P.near("text_sane.lh_nan_size", Style().textSize(nan).lineHeight(2.0f).usedLineHeight(5.0f), 26.0, 1e-5);
        P.near("text_sane.lh_normal_nan", Style().usedLineHeight(nan), 0.0, 0.0);
        P.near("text_sane.lh_negative", Style().lineHeightPx(-3).usedLineHeight(16.0f), 0.0, 0.0);
        P.near("text_sane.lh_huge", Style().lineHeightPx(1e30f).usedLineHeight(16.0f), Style::kMaxLineHeight, 0.0);
    }

    return P.finish();
}

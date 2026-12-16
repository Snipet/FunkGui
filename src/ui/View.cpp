// ui::View: build, identity, cascade, layout, queries, commands, accessibility (include/funkgui/ui/View.h).
// Input is ViewEvents.cpp, painting and text ViewPaint.cpp.

#include "ViewImpl.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/core/Ease.h>
#include <funkgui/media/Picture.h>
#include <funkgui/media/Svg.h>
#include <funkgui/text/FontService.h>

#include <algorithm>
#include <cmath>

namespace funkgui::ui
{
    namespace
    {
        const detail::ElementData& emptyData()
        {
            static const detail::ElementData* d = new detail::ElementData();
            return *d;
        }

        float clampf(float v, float lo, float hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

        // The order refinements apply in (a later one wins).
        constexpr State kRefineOrder[] = { State::hover, State::focus, State::focusVisible, State::active,
                                           State::checked, State::selected, State::disabled };
    }

    // ---- Impl ---------------------------------------------------------------------------------------------------

    View::Impl::Impl(View& v, ViewOptions o)
        : self(v), opt(o), w(o.width > 0 ? o.width : 1), h(o.height > 0 ? o.height : 1), cx(v)
    {
        builtin.rule("*:focus-visible", [](Style& s, const Tokens& t) { s.outline(2.0f, t.color("focus"), 2.0f); });
        registerComponentStyles();
    }

    View::Impl::~Impl()
    {
        for (auto& [id, list] : userStates)
            for (UserState& u : list)
                u.destroy(u.p);
        userStates.clear();
    }

    uint32_t View::Impl::nodeById(std::string_view id) const
    {
        if (id.empty())
            return kNone;
        return byId.find(detail::nameHash(id));
    }

    uint32_t View::Impl::nodeByIdent(uint64_t ident) const
    {
        if (ident == 0)
            return kNone;
        return byIdent.find(ident);
    }

    bool View::Impl::chainHas(uint64_t ident, uint32_t n) const
    {
        for (uint32_t k = nodeByIdent(ident); k != kNone; k = nodes[k].parent)
            if (k == n)
                return true;
        return false;
    }

    Rect View::Impl::screenBorder(uint32_t n) const
    {
        const Node& d = nodes[n];
        return { d.border.x - d.shift.x, d.border.y - d.shift.y, d.border.w, d.border.h };
    }

    Rect View::Impl::screenContent(uint32_t n) const
    {
        const Node& d = nodes[n];
        return { d.content.x - d.shift.x, d.content.y - d.shift.y, d.content.w, d.content.h };
    }

    Point View::Impl::maxScroll(const Node& n) const
    {
        return { std::max(0.0f, n.scrollSize.w - n.padding.w), std::max(0.0f, n.scrollSize.h - n.padding.h) };
    }

    void View::Impl::clampScroll(Node& n) const
    {
        if (n.ret == nullptr)
            return;
        const Point m = maxScroll(n);
        const bool sx = n.displayed && n.computed.layout.overflowX != Overflow::visible;
        const bool sy = n.displayed && n.computed.layout.overflowY != Overflow::visible;
        n.ret->scrollX = sx ? clampf(n.ret->scrollX, 0.0f, m.x) : 0.0f;
        n.ret->scrollY = sy ? clampf(n.ret->scrollY, 0.0f, m.y) : 0.0f;
    }

    // ---- build and identity -------------------------------------------------------------------------------------

    void View::Impl::rebuild()
    {
        if (!attached || inBuild)
            return;
        dirtyBuild = false;
        dirtyStyle = false;
        ++generation;
        ++stats.builds;
        if (tipShown)                                // the tooltip's text as its element has it now
            if (const uint32_t k = nodeByIdent(tipIdent); k != kNone)
                tipText = nodes[k].el->tooltip;
        pendingOverlays.clear();
        inBuild = true;
        Element fresh = self.build(cx);
        inBuild = false;
        dirtyBuild = false;                          // an invalidate() inside build() asks for nothing more
        if (tipShown)
        {
            OverlayRec r;
            r.el = tooltipElement(tipText);
            r.opt.placement = Placement::below;
            r.opt.align = PlaceAlign::centre;
            r.opt.gap = 6.0f;
            r.anchorIdent = tipIdent;
            r.tooltip = true;
            pendingOverlays.push_back(std::move(r));
        }

        Element old = std::move(root);               // the old tree lives until the end of this function
        std::vector<OverlayRec> oldOverlays = std::move(overlays);
        root = std::move(fresh);
        overlays = std::move(pendingOverlays);
        pendingOverlays.clear();
        flatten();
        stats.nodes = static_cast<uint32_t>(nodes.size());
        for (auto it = tweens.begin(); it != tweens.end();)
            it = it->second.used != generation ? tweens.erase(it) : std::next(it);
        if (tipIdent != 0 && nodeByIdent(tipIdent) == kNone)
        {
            tipIdent = 0;
            if (tipShown)
            {
                tipShown = false;
                dirtyBuild = true;                   // again, without the tooltip of an element that went
            }
        }

        for (auto it = retained.begin(); it != retained.end();)
            it = it->second.seen != generation ? retained.erase(it) : std::next(it);
        for (auto it = userStates.begin(); it != userStates.end();)
        {
            if (!byId.contains(it->first))
            {
                for (UserState& u : it->second)
                    u.destroy(u.p);
                it = userStates.erase(it);
            }
            else
                ++it;
        }
        if (nodeByIdent(focusIdent) == kNone)
        {
            focusIdent = 0;
            focusVisible = false;
        }
        if (nodeByIdent(activeIdent) == kNone)
            activeIdent = 0;
        if (nodeByIdent(dragIdent) == kNone)
            dragIdent = 0;
        if (nodeByIdent(barIdent) == kNone)
            barIdent = 0;

        restyle(true);
        relayout();
        runCommands();
        trapFocus();
        updateA11y();
        animFull = false;
        for (uint32_t i : animNodes)
            animFull = animFull || (nodes[i].visible() && !(nodes[i].el->animPeriod > 0.0f));
        paintDirty = true;
    }

    void View::Impl::flatten()
    {
        const size_t expect = nodes.size() + 16;
        nodes.clear();
        byIdent.clear(expect);
        byId.clear(expect);
        hasSvg = false;
        animNodes.clear();
        scrollWatch.clear();
        uint64_t rootSeed = 0x726f6f74ull;
        uint16_t layerNow = 0;

        struct Frame
        {
            const detail::ElementData* d;
            uint32_t parent;
            uint32_t index;
            uint32_t anon;
        };
        // Depth-first, preorder, by recursion through a lambda (depth = the tree's depth).
        const auto add = [&](auto& self_, const detail::ElementData* d, uint32_t parent, uint32_t index,
                             uint32_t anon) -> uint32_t
        {
            const uint32_t i = static_cast<uint32_t>(nodes.size());
            nodes.emplace_back();
            Node& n = nodes.back();
            n.el = d != nullptr ? d : &emptyData();
            n.owner = this;
            n.parent = parent;
            n.index = index;
            n.idHash = n.el->idHash;

            n.layer = layerNow;
            const uint64_t parentIdent = parent == kNone ? rootSeed : nodes[parent].ident;
            uint64_t ident;
            if (n.el->idHash != 0)
                ident = detail::mix(0x69642d6e616d65ull, n.el->idHash);
            else if (n.el->keyHash != 0)
                ident = detail::mix(parentIdent, n.el->keyHash);
            else
                ident = detail::mix(detail::mix(parentIdent, detail::typeHashOf(*n.el)), anon);
            while (!byIdent.insert(ident, i))
                ident = detail::mix(ident, 0x647570ull);   // a repeated identity: the next occurrence's own
            nodes[i].ident = ident;
            if (nodes[i].el->idHash != 0)
                byId.insert(nodes[i].el->idHash, i); // the first occurrence answers queries
            if (nodes[i].el->kind == ElementKind::svg)
                hasSvg = true;
            Retained& r = retained[ident];
            nodes[i].fresh = r.seen == 0;
            r.seen = generation;
            nodes[i].ret = &r;
            if (nodes[i].el->animates)
                animNodes.push_back(i);
            if (nodes[i].el->hasHandlers && nodes[i].el->handlers && nodes[i].el->handlers->has(Element::Slot::scroll))
                scrollWatch.push_back(i);

            if (nodes[i].el->kind != ElementKind::div)
                return i;                            // leaves: children are ignored
            const auto& kids = nodes[i].el->children;
            uint32_t prev = kNone, k = 0, anonK = 0;
            for (const Element& c : kids)
            {
                const detail::ElementData* cd = c.data();
                const bool named = cd != nullptr && (cd->idHash != 0 || cd->keyHash != 0);
                const uint32_t ci = self_(self_, cd, i, k, named ? 0u : anonK);
                if (!named)
                    ++anonK;
                if (prev == kNone)
                    nodes[i].firstChild = ci;
                else
                    nodes[prev].next = ci;
                prev = ci;
                ++k;
            }
            nodes[i].childCount = k;
            return i;
        };
        add(add, root.data(), kNone, 0, 0);
        mainCount = static_cast<uint32_t>(nodes.size());
        for (size_t k = 0; k < overlays.size(); ++k)
        {
            rootSeed = detail::mix(0x6f7665726c6179ull, static_cast<uint64_t>(k));
            layerNow = static_cast<uint16_t>(k + 1);
            overlays[k].node = add(add, overlays[k].el.data(), kNone, 0, 0);
        }
    }

    // ---- tokens and the cascade -------------------------------------------------------------------------------

    void View::Impl::mergeTokens()
    {
        const uint64_t key = detail::mix(detail::mix(detail::mix(StyleSheet::defaults().tokens().revision(),
                                                                 StyleSheet::global().tokens().revision()),
                                                     sheet.tokens().revision()),
                                         static_cast<uint64_t>(themeIndex + 7));
        if (key == mergedFrom)
            return;
        mergedFrom = key;
        Tokens t;
        t.set("ground", theme_.ground).set("ink100", theme_.ink100).set("ink70", theme_.ink70);
        t.set("ink52", theme_.ink52).set("ink32", theme_.ink32).set("ink16", theme_.ink16);
        t.set("accent", theme_.accent).set("accentDim", theme_.accentDim).set("signal", theme_.signal);
        t.set("focus", theme_.accent);
        t.merge(StyleSheet::defaults().tokens());
        t.merge(StyleSheet::global().tokens());
        t.merge(sheet.tokens());
        merged = std::move(t);
    }

    const Style& View::Impl::layerStyle(int layer, const detail::SheetState& st, uint32_t rule)
    {
        const Rule& r = st.rules[rule];
        if (!r.function())
            return r.style();
        DynCache& dc = dyn[layer];
        if (dc.styles.size() < st.rules.size())
        {
            dc.styles.resize(st.rules.size());
            dc.stamp.resize(st.rules.size(), 0);
        }
        const uint64_t stamp = detail::mix(merged.revision(), st.rulesRevision);
        if (dc.stamp[rule] != stamp)
        {
            Style s = r.style();
            r.function()(s, merged);
            dc.styles[rule] = s;
            dc.stamp[rule] = stamp;
        }
        return dc.styles[rule];
    }

    uint32_t View::Impl::statesOf(uint32_t n) const
    {
        const Node& d = nodes[n];
        uint32_t s = 0;
        if (d.el->disabled) s |= stateBit(State::disabled);
        if (d.el->checked) s |= stateBit(State::checked);
        if (d.el->selected) s |= stateBit(State::selected);
        if (chainHas(hoverIdent, n)) s |= stateBit(State::hover);
        if (pressed && chainHas(activeIdent, n)) s |= stateBit(State::active);
        if (focusIdent != 0 && d.ident == focusIdent)
        {
            s |= stateBit(State::focus);
            if (focusVisible)
                s |= stateBit(State::focusVisible);
        }
        return s;
    }

    void View::Impl::restyle(bool afterBuild)
    {
        ++stats.restyles;
        mergeTokens();
        bool layoutChanged = afterBuild;
        match.resize(nodes.size());

        // The states: the element's own, then the hovered and pressed chains, then the focused element.
        for (Node& n : nodes)
        {
            n.states = 0;
            if (n.el->disabled) n.states |= stateBit(State::disabled);
            if (n.el->checked) n.states |= stateBit(State::checked);
            if (n.el->selected) n.states |= stateBit(State::selected);
        }
        for (uint32_t k = nodeByIdent(hoverIdent); k != kNone; k = nodes[k].parent)
            nodes[k].states |= stateBit(State::hover);
        if (pressed)
            for (uint32_t k = nodeByIdent(activeIdent); k != kNone; k = nodes[k].parent)
                nodes[k].states |= stateBit(State::active);
        if (const uint32_t f = nodeByIdent(focusIdent); f != kNone)
            nodes[f].states |= stateBit(State::focus) | (focusVisible ? stateBit(State::focusVisible) : 0u);

        Style base;
        base.text.color = theme_.ink100;
        base.text.fontId = static_cast<uint16_t>(merged.number("font", 0.0f));   // the View's default face
        transitioning = false;

        const detail::SheetState* layers[4] = { &builtin.state(), &StyleSheet::defaults().state(),
                                                &StyleSheet::global().state(), &sheet.state() };
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            Node& n = nodes[i];
            detail::MatchNode& m = match[i];
            m.type = detail::typeHashOf(*n.el);
            m.id = n.el->idHash;
            m.classes = n.el->classes.data();
            m.classCount = static_cast<uint32_t>(n.el->classes.size());
            m.states = n.states;
            m.index = n.index + 1;
            m.count = n.parent == kNone ? 1 : nodes[n.parent].childCount;
            m.parent = n.parent == kNone ? nullptr : &match[n.parent];

            matched.clear();
            for (int layer = 0; layer < 4; ++layer)
            {
                const detail::SheetState& st = *layers[layer];
                if (st.index.selectors.empty())
                    continue;
                collected.clear();
                st.index.collect(m, collected);
                for (uint32_t si : collected)
                {
                    const detail::Selector& sel = st.index.selectors[si];
                    const uint64_t key = (static_cast<uint64_t>(layer) << 56)
                                       | (static_cast<uint64_t>(sel.specificity) << 24) | sel.rule;
                    matched.push_back({ key, &layerStyle(layer, st, sel.rule) });
                }
            }
            if (matched.size() > 1)
                std::stable_sort(matched.begin(), matched.end(),
                                 [](const Matched& a, const Matched& b) { return a.key < b.key; });

            Style s;
            for (const Matched& mt : matched)
                s.refine(*mt.style);
            s.refine(n.el->style);
            if (!n.el->refinements.empty())
                for (State st : kRefineOrder)
                    if ((n.states & stateBit(st)) != 0)
                        for (const detail::Refinement& r : n.el->refinements)
                            if (r.state == st)
                                s.refine(r.style);
            n.blockLike = !s.has(Prop::flexDirection) && !s.has(Prop::display);
            if (!s.has(Prop::flexDirection))
                s.layout.flexDirection = n.blockLike ? FlexDirection::column : FlexDirection::row;
            // A block's children do not shrink: in a block-like parent an item keeps its height unless a layer set
            // flex-shrink (so a scrolling list of fixed rows overflows, as CSS's block layout would).
            if (n.parent != kNone && nodes[n.parent].blockLike && !s.has(Prop::flexShrink))
                s.layout.flexShrink = 0.0f;
            const PropSet ownMask = s.setMask;
            s.inheritFrom(n.parent == kNone ? base : nodes[n.parent].computed);
            if (s.motion.active() || n.ret->trans || (afterBuild && n.fresh && n.el->hasEnter))
                s = transitionOf(n, s, ownMask, afterBuild);
            if (!layoutChanged && !n.computed.layoutEquals(s))
                layoutChanged = true;
            n.computed = s;
        }
        if (!afterBuild)
        {
            if (layoutChanged)
                relayout();
            else
                place();
        }
        paintDirty = true;
    }

    // ---- layout -------------------------------------------------------------------------------------------------

    Size View::Impl::measureNode(void* ctx, float availW, MeasureMode wMode, float /*availH*/, MeasureMode /*hMode*/)
    {
        Node& n = *static_cast<Node*>(ctx);
        const detail::ElementData& d = *n.el;
        switch (d.kind)
        {
            case ElementKind::text:
            {
                const Impl& im = *n.owner;
                float maxW = 0.0f;
                uint32_t count = 0;
                const bool ellipsis = n.computed.text.textOverflow == TextOverflow::ellipsis;
                if (wMode == MeasureMode::undefined)
                {
                    im.wrapText(n, INFINITY, nullptr, maxW, count);
                    return { n.textMaxW, static_cast<float>(count) * n.lineH };
                }
                if (wMode == MeasureMode::atMost && availW <= 0.0f)
                {
                    const float minW = ellipsis ? n.textMinW : (n.computed.text.whiteSpace == WhiteSpace::nowrap
                                                                    ? n.textMaxW : n.textMinW);
                    im.wrapText(n, minW, nullptr, maxW, count);
                    return { minW, static_cast<float>(count) * n.lineH };
                }
                im.wrapText(n, availW, nullptr, maxW, count);
                const float wOut = wMode == MeasureMode::exactly ? availW : std::min(maxW, availW);
                return { wOut, static_cast<float>(count) * n.lineH };
            }
            case ElementKind::image:
            {
                const float iw = static_cast<float>(images::width(d.imageId));
                const float ih = static_cast<float>(images::height(d.imageId));
                if (!(iw > 0.0f) || !(ih > 0.0f))
                    return { 0.0f, 0.0f };
                if (wMode == MeasureMode::exactly && availW >= 0.0f && std::isfinite(availW))
                    return { availW, availW * ih / iw };
                if (wMode == MeasureMode::atMost && std::isfinite(availW) && availW < iw)
                {
                    const float wv = std::max(availW, 0.0f);
                    return { wv, wv * ih / iw };
                }
                return { iw, ih };
            }
            case ElementKind::svg:
            {
                if (d.svg == nullptr || !*d.svg)
                    return { 0.0f, 0.0f };
                const float iw = d.svg->document().width(), ih = d.svg->document().height();
                if (!(iw > 0.0f) || !(ih > 0.0f))
                    return { 0.0f, 0.0f };
                if (wMode == MeasureMode::exactly && availW >= 0.0f && std::isfinite(availW))
                    return { availW, availW * ih / iw };
                if (wMode == MeasureMode::atMost && std::isfinite(availW) && availW < iw)
                {
                    const float wv = std::max(availW, 0.0f);
                    return { wv, wv * ih / iw };
                }
                return { iw, ih };
            }
            default:
                if (d.measure)
                    return d.measure(availW, wMode);
                if (d.hasIntrinsic)
                    return { d.intrinsicW, d.intrinsicH };
                return { 0.0f, 0.0f };
        }
    }

    void View::Impl::relayout()
    {
        ++stats.layouts;
        layout.clear();
        layout.reserve(mainCount);
        words.clear();
        NodeId overlayRoot = kNoNode;
        if (mainCount < nodes.size())
        {
            overlayLayout.clear();
            LayoutProps rp;
            rp.width = static_cast<float>(w);
            rp.height = static_cast<float>(h);
            overlayRoot = overlayLayout.add(kNoNode, rp);
        }
        for (Node& n : nodes)
        {
            LayoutTree& lt = n.layer == 0 ? layout : overlayLayout;
            if (n.layer != 0 && n.parent == kNone)
            {
                // an overlay: absolutely positioned in the view; with a placement, laid out at (0, 0) and placed later
                LayoutProps lp = n.computed.layout;
                lp.position = Position::absolute;
                if (overlays[n.layer - 1u].opt.placement != Placement::none)
                    lp.inset = { Length(0.0f), auto_(), auto_(), Length(0.0f) };
                n.lay = lt.add(overlayRoot, lp);
            }
            else
                n.lay = lt.add(n.parent == kNone ? kNoNode : nodes[n.parent].lay, n.computed);
            const ElementKind k = n.el->kind;
            if (k == ElementKind::text)
                prepareText(n);
            if (k != ElementKind::div || n.el->measure || n.el->hasIntrinsic)
                if (n.childCount == 0)
                    lt.setMeasure(n.lay, &Impl::measureNode, &n);
        }
        layout.compute(static_cast<float>(w), static_cast<float>(h), opt.layoutGrid);
        if (overlayRoot != kNoNode)
            overlayLayout.compute(static_cast<float>(w), static_cast<float>(h), opt.layoutGrid);
        place();
    }

    void View::Impl::place()
    {
        lines.clear();
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            Node& n = nodes[i];
            const LayoutBox& b = (n.layer == 0 ? layout : overlayLayout).box(n.lay);
            n.displayed = b.displayed;
            Rect abs = b.absRect;
            if (n.layer != 0)
            {
                OverlayRec& ov = overlays[n.layer - 1u];
                if (n.parent == kNone)
                    ov.offset = placeOverlay(ov, abs);
                abs.x += ov.offset.x;
                abs.y += ov.offset.y;
            }
            n.border = abs;
            n.padding = { abs.x + b.paddingRect.x, abs.y + b.paddingRect.y, b.paddingRect.w, b.paddingRect.h };
            n.content = { abs.x + b.contentRect.x, abs.y + b.contentRect.y, b.contentRect.w, b.contentRect.h };
            n.scrollSize = b.scrollSize;
            clampScroll(n);
            const float tx = n.computed.visual.translateX, ty = n.computed.visual.translateY;
            if (n.parent == kNone)
            {
                n.shift = { -tx, -ty };
                n.opacity = clampf(n.computed.visual.opacity, 0.0f, 1.0f);
                n.clipDepth = 0;
                n.clipped = false;
                n.clip = {};
            }
            else
            {
                const Node& p = nodes[n.parent];
                n.shift = { p.shift.x + p.ret->scrollX - tx, p.shift.y + p.ret->scrollY - ty };
                n.opacity = p.opacity * clampf(n.computed.visual.opacity, 0.0f, 1.0f);
                n.clipDepth = p.clipDepth;
                n.clipped = p.clipped;
                n.clip = p.clip;
                if (p.clips())
                {
                    ++n.clipDepth;
                    if (n.clipDepth <= Canvas::kMaxClips)
                    {
                        const Rect pr{ p.padding.x - p.shift.x, p.padding.y - p.shift.y, p.padding.w, p.padding.h };
                        if (n.clipped)
                        {
                            const float x0 = std::max(n.clip.x, pr.x), y0 = std::max(n.clip.y, pr.y);
                            const float x1 = std::min(n.clip.right(), pr.right());
                            const float y1 = std::min(n.clip.bottom(), pr.bottom());
                            n.clip = { x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) };
                        }
                        else
                            n.clip = pr;
                        n.clipped = true;
                    }
                }
            }
            n.ret->bounds = screenBorder(i);
            if (n.el->kind == ElementKind::text && n.displayed)
                layoutText(n);
            if (n.el->kind == ElementKind::svg && n.displayed && n.el->svg != nullptr && *n.el->svg)
            {
                media::SvgPicture& sp = *n.el->svg;
                if (sp.document().usesCurrentColor())
                    sp.setTint(&n.computed.text.color);
                if (n.content.w > 0.0f && n.content.h > 0.0f)
                    sp.idFor(n.content.w, n.content.h, dpi);
            }
        }

        // Paint order: per parent, its children by (bucket, z-index), stable.
        order.resize(nodes.size());
        uint32_t cursor = 0;
        for (Node& n : nodes)
        {
            n.orderFirst = cursor;
            uint32_t k = 0;
            for (uint32_t c = n.firstChild; c != kNone; c = nodes[c].next)
                order[cursor + k++] = c;
            const auto rank = [this](uint32_t c)
            {
                const Style& s = nodes[c].computed;
                const int32_t z = s.visual.zIndex;
                const int bucket = z < 0 ? 0 : (z > 0 ? 3 : (s.layout.position == Position::absolute ? 2 : 1));
                return (static_cast<int64_t>(bucket) << 33) + static_cast<int64_t>(z);
            };
            bool sorted = true;
            for (uint32_t j = 1; j < k && sorted; ++j)
                sorted = rank(order[cursor + j - 1]) <= rank(order[cursor + j]);
            if (!sorted)
                std::stable_sort(order.begin() + cursor, order.begin() + cursor + k,
                                 [&](uint32_t a, uint32_t b) { return rank(a) < rank(b); });
            cursor += k;
        }
        paintDirty = true;
    }

    // ---- the cycle ----------------------------------------------------------------------------------------------

    void View::Impl::refresh()
    {
        if (dispatchDepth > 0 || inBuild || !attached)
            return;
        // A rebuild may run commands (a focus) whose handlers ask for another: a few rounds at most.
        for (int round = 0; round < 4; ++round)
        {
            checkScroll();
            if (handlerRan)
            {
                handlerRan = false;
                dirtyBuild = true;
            }
            if (dirtyBuild)
                rebuild();
            else if (dirtyStyle)
            {
                dirtyStyle = false;
                restyle(false);
            }
            else if (!commands.empty())
                runCommands();
            else
                break;
        }
    }

    void View::Impl::runCommands()
    {
        if (commands.empty() || inBuild)
            return;
        std::vector<Command> todo;
        todo.swap(commands);
        for (Command& c : todo)
        {
            if (c.kind == CommandKind::blur)
            {
                setFocus(kNone, false);
                continue;
            }
            const uint32_t n = byId.find(c.idHash);
            if (n == kNone)
            {
                if ((dirtyBuild || handlerRan) && c.tries == 0)
                {
                    ++c.tries;
                    commands.push_back(c);           // after the rebuild that is coming
                }
                continue;
            }
            switch (c.kind)
            {
                case CommandKind::focus:
                    setFocus(n, keyboardLast);
                    break;
                case CommandKind::scrollTo:
                {
                    Node& d = nodes[n];
                    d.ret->scrollX = c.x;
                    d.ret->scrollY = c.y;
                    place();
                    break;
                }
                case CommandKind::scrollIntoView:
                {
                    Rect r = nodes[n].border;        // layout space, unscrolled
                    for (uint32_t a = nodes[n].parent; a != kNone; a = nodes[a].parent)
                    {
                        Node& s = nodes[a];
                        if (!s.clips())
                            continue;
                        const Rect& p = s.padding;
                        float sx = s.ret->scrollX, sy = s.ret->scrollY;
                        if (r.w > p.w || r.x < p.x + sx)
                            sx = r.x - p.x;
                        else if (r.right() > p.x + sx + p.w)
                            sx = r.right() - p.x - p.w;
                        if (r.h > p.h || r.y < p.y + sy)
                            sy = r.y - p.y;
                        else if (r.bottom() > p.y + sy + p.h)
                            sy = r.bottom() - p.y - p.h;
                        s.ret->scrollX = sx;
                        s.ret->scrollY = sy;
                        clampScroll(s);
                        r.x -= s.ret->scrollX;
                        r.y -= s.ret->scrollY;
                    }
                    place();
                    break;
                }
                case CommandKind::blur:
                    break;
            }
        }
    }

    // ---- accessibility ------------------------------------------------------------------------------------------

    namespace
    {
        uint32_t a11yId(uint64_t ident) noexcept
        {
            const uint32_t v = static_cast<uint32_t>(ident ^ (ident >> 32)) & 0x7FFFFFFFu;
            return v == 0 ? 1u : v;
        }

        void gatherText(const std::vector<Node>& nodes, uint32_t n, std::string& out)
        {
            const Node& d = nodes[n];
            if (!d.displayed)
                return;
            if (d.el->kind == ElementKind::text && !d.el->text.empty())
            {
                if (!out.empty())
                    out.push_back(' ');
                out += d.el->text;
            }
            for (uint32_t c = d.firstChild; c != kNone; c = nodes[c].next)
                gatherText(nodes, c, out);
        }
    }

    void View::Impl::updateA11y()
    {
        uint64_t hsh = 0x9e37;
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            const Node& n = nodes[i];
            if (!n.displayed || !(n.el->hasRole || n.el->kind == ElementKind::text))
                continue;
            hsh = detail::mix(hsh, n.ident);
            const Rect r = screenBorder(i);
            hsh = detail::mix(hsh, static_cast<uint64_t>(static_cast<int64_t>(std::lround(r.x * 4.0f)))
                                       ^ (static_cast<uint64_t>(static_cast<int64_t>(std::lround(r.y * 4.0f))) << 20)
                                       ^ (static_cast<uint64_t>(static_cast<int64_t>(std::lround(r.w * 4.0f))) << 40));
            hsh = detail::mix(hsh, static_cast<uint64_t>(static_cast<int64_t>(std::lround(r.h * 4.0f))));
        }
        if (hsh != a11yHash)
        {
            a11yHash = hsh;
            ++a11yRev;
        }
    }

    // ---- View ---------------------------------------------------------------------------------------------------

    View::View(ViewOptions options) : impl_(std::make_unique<Impl>(*this, options)) {}
    View::~View() = default;

    void View::invalidate()
    {
        auto& im = *impl_;
        im.dirtyBuild = true;
        im.paintDirty = true;
    }

    void View::requestFrame() { impl_->frameRequested = true; }

    void View::flush()
    {
        auto& im = *impl_;
        if (im.dispatchDepth > 0 || im.inBuild)
            return;
        im.refresh();
    }

    StyleSheet& View::styleSheet() { return impl_->sheet; }

    void View::setStyleSheet(StyleSheet sheet)
    {
        impl_->sheet = std::move(sheet);
        impl_->dyn[3] = {};
    }

    bool View::isHovered(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n != kNone && impl_->chainHas(impl_->hoverIdent, n);
    }

    bool View::isActive(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n != kNone && impl_->pressed && impl_->chainHas(impl_->activeIdent, n);
    }

    bool View::isFocused(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n != kNone && impl_->focusIdent != 0 && impl_->nodes[n].ident == impl_->focusIdent;
    }

    bool View::isFocusVisible(std::string_view id) const { return isFocused(id) && impl_->focusVisible; }

    Point View::scrollOffset(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        if (n == kNone)
            return {};
        return { impl_->nodes[n].ret->scrollX, impl_->nodes[n].ret->scrollY };
    }

    Rect View::bounds(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n == kNone ? Rect{} : impl_->screenBorder(n);
    }

    const Style* View::computedStyle(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n == kNone ? nullptr : &impl_->nodes[n].computed;
    }

    std::string_view View::focusedId() const
    {
        const uint32_t n = impl_->nodeByIdent(impl_->focusIdent);
        return n == kNone ? std::string_view() : std::string_view(impl_->nodes[n].el->idName);
    }

    namespace
    {
        void pushCommand(View::Impl& im, Command c)
        {
            im.commands.push_back(c);
            if (!im.inBuild && im.attached)
                im.runCommands();
        }
    }

    void View::focus(std::string_view id)
    {
        pushCommand(*impl_, Command{ CommandKind::focus, detail::nameHash(id), 0.0f, 0.0f, 0 });
    }

    void View::blur() { pushCommand(*impl_, Command{ CommandKind::blur, 0, 0.0f, 0.0f, 0 }); }

    void View::scrollTo(std::string_view id, float x, float y)
    {
        pushCommand(*impl_, Command{ CommandKind::scrollTo, detail::nameHash(id), x, y, 0 });
    }

    void View::scrollIntoView(std::string_view id)
    {
        pushCommand(*impl_, Command{ CommandKind::scrollIntoView, detail::nameHash(id), 0.0f, 0.0f, 0 });
    }

    void* View::findState(std::string_view id, const void* type) const
    {
        const auto it = impl_->userStates.find(detail::nameHash(id));
        if (it == impl_->userStates.end())
            return nullptr;
        for (const UserState& u : it->second)
            if (u.type == type)
                return u.p;
        return nullptr;
    }

    void View::addState(std::string_view id, const void* type, void* p, void (*destroy)(void*))
    {
        impl_->userStates[detail::nameHash(id)].push_back(UserState{ type, p, destroy });
    }

    HostServices* View::host() const noexcept { return impl_->host; }
    const Theme& View::theme() const { return impl_->theme_; }
    Size View::viewSize() const { return { static_cast<float>(impl_->w), static_cast<float>(impl_->h) }; }
    BuildContext& View::context() noexcept { return impl_->cx; }
    const ViewOptions& View::options() const noexcept { return impl_->opt; }
    const ViewStats& View::stats() const noexcept { return impl_->stats; }

    double View::time() const noexcept { return impl_->time; }

    const Tokens& View::tokens() const
    {
        impl_->mergeTokens();
        return impl_->merged;
    }

    void View::attach(HostServices& host)
    {
        auto& im = *impl_;
        im.host = &host;
        im.attached = true;
        im.themeIndex = host.themeIndex();
        im.theme_ = Theme::byIndex(im.themeIndex);
        im.sheetRev[0] = StyleSheet::defaults().revision();
        im.sheetRev[1] = StyleSheet::global().revision();
        im.sheetRev[2] = im.sheet.revision();
        onAttach();
        im.dirtyBuild = true;
        im.refresh();
    }

    int View::width() const { return impl_->w; }
    int View::height() const { return impl_->h; }

    void View::tick(float dt)
    {
        auto& im = *impl_;
        im.frameRequested = false;
        if (im.host != nullptr)
        {
            const int idx = im.host->themeIndex();
            if (idx != im.themeIndex)
            {
                im.themeIndex = idx;
                im.theme_ = Theme::byIndex(idx);
                im.dirtyBuild = true;
            }
        }
        const uint64_t r0 = StyleSheet::defaults().revision(), r1 = StyleSheet::global().revision(),
                       r2 = im.sheet.revision();
        if (r0 != im.sheetRev[0] || r1 != im.sheetRev[1] || r2 != im.sheetRev[2])
        {
            im.sheetRev[0] = r0;
            im.sheetRev[1] = r1;
            im.sheetRev[2] = r2;
            im.dirtyBuild = true;
        }
        if (im.drawnDpi > 0.0f && im.drawnDpi != im.dpi)
        {
            im.dpi = im.drawnDpi;                    // svg() rasters for the frame's dpi
            if (im.hasSvg)
                im.place();
        }
        im.tickMedia(dt);
        im.advance(dt);
        im.inTick = true;
        ++im.dispatchDepth;                          // update() may call invalidate(): one rebuild after it
        update(dt);
        --im.dispatchDepth;
        im.inTick = false;
        im.refresh();
    }

    bool View::wantsFullRate() const
    {
        const auto& im = *impl_;
        return im.frameRequested || im.animating || im.transitioning || im.tweening || im.animFull;
    }
    bool View::needsDraw() const { return impl_->paintDirty || impl_->frameRequested; }

    bool View::resizable() const { return impl_->opt.resizable; }
    int View::minWidth() const { return impl_->opt.resizable ? std::max(1, impl_->opt.minWidth) : impl_->w; }
    int View::minHeight() const { return impl_->opt.resizable ? std::max(1, impl_->opt.minHeight) : impl_->h; }

    void View::resize(int w, int h)
    {
        auto& im = *impl_;
        if (w < 1 || h < 1 || (w == im.w && h == im.h))
            return;
        im.w = w;
        im.h = h;
        im.dirtyBuild = true;
        im.refresh();
    }

    uint32_t View::a11yRevision() const { return impl_->a11yRev; }

    void View::accessibility(std::vector<A11yItem>& out) const
    {
        const auto& im = *impl_;
        // For each node, the a11y id of the nearest ancestor item (0 = none), in preorder.
        std::vector<uint32_t> owner(im.nodes.size(), 0);
        std::vector<uint8_t> inRole(im.nodes.size(), 0);
        for (uint32_t i = 0; i < im.nodes.size(); ++i)
        {
            const Node& n = im.nodes[i];
            const uint32_t parentItem = n.parent == kNone ? 0 : owner[n.parent];
            const bool parentInRole = n.parent != kNone && inRole[n.parent] != 0;
            owner[i] = parentItem;
            inRole[i] = parentInRole ? 1 : 0;
            if (!n.displayed)
                continue;
            const bool listed = n.el->hasRole || (n.el->kind == ElementKind::text && !parentInRole
                                                  && !n.el->text.empty());
            if (!listed)
                continue;
            A11yItem it;
            it.id = a11yId(n.ident);
            it.parent = parentItem;
            it.role = n.el->hasRole ? n.el->role : A11yRole::staticText;
            it.bounds = im.screenBorder(i);
            if (!n.el->label.empty())
                it.title = n.el->label;
            else if (n.el->kind == ElementKind::text)
                it.title = n.el->text;
            else
                gatherText(im.nodes, i, it.title);
            it.value = n.el->a11yValue;
            if (n.el->hasRange)
            {
                it.v = n.el->v;
                it.lo = n.el->lo;
                it.hi = n.el->hi;
                it.step = n.el->step;
            }
            it.enabled = !n.el->disabled;
            it.readOnly = n.el->kind == ElementKind::text && !n.el->hasRole;
            it.visible = n.visible() && (!n.clipped || (it.bounds.right() > n.clip.x && it.bounds.x < n.clip.right()
                                                        && it.bounds.bottom() > n.clip.y
                                                        && it.bounds.y < n.clip.bottom()));
            it.checkable = n.el->checkedSet;
            it.checked = n.el->checked;
            out.push_back(std::move(it));
            owner[i] = a11yId(n.ident);
            if (n.el->hasRole)
                inRole[i] = 1;
        }
    }
}

// ui::View: build, identity, cascade, layout, queries, commands, accessibility (include/funkgui/ui/View.h).
// Input is ViewEvents.cpp, painting and text ViewPaint.cpp.

#include "ViewImpl.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/core/Ease.h>
#include <funkgui/media/Picture.h>
#include <funkgui/media/Svg.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/widgets/Scroll.h>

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

        // NaN-safe (FIX-UI-B #8): a NaN lands on lo.
        float clampf(float v, float lo, float hi) noexcept { return clampSafe(v, lo, hi); }

        // Scope guards (FIX-UI-B): a flag or counter set for a scope, restored when it ends, exceptions included.
        struct FlagScope
        {
            bool& f;
            explicit FlagScope(bool& flag) noexcept : f(flag) { f = true; }
            ~FlagScope() { f = false; }
            FlagScope(const FlagScope&) = delete;
            FlagScope& operator=(const FlagScope&) = delete;
        };

        struct RefusalScope
        {
            uint64_t* saved;
            explicit RefusalScope(uint64_t* counter) noexcept : saved(detail::buildRefusals())
            {
                detail::buildRefusals() = counter;
            }
            ~RefusalScope() { detail::buildRefusals() = saved; }
            RefusalScope(const RefusalScope&) = delete;
            RefusalScope& operator=(const RefusalScope&) = delete;
        };

        // Whether the inherited properties of two computed styles are equal.
        bool inheritedEqual(const Style& a, const Style& b) noexcept
        {
            for (int i = 0; i < kPropCount; ++i)
                if (Style::inherits(static_cast<Prop>(i)) && !a.equals(static_cast<Prop>(i), b))
                    return false;
            return true;
        }

        // Whether two computed styles differ in what places or bounds the paint (not the layout) of a subtree.
        bool paintGeometryDiffers(const Style& a, const Style& b) noexcept
        {
            static constexpr Prop kGeom[] = { Prop::opacity, Prop::translateX, Prop::translateY, Prop::visibility };
            for (Prop p : kGeom)
                if (!a.equals(p, b))
                    return true;
            const VisualProps& x = a.visual;
            const VisualProps& y = b.visual;
            if (x.shadowCount != y.shadowCount || x.outlineWidth != y.outlineWidth || x.outlineOffset != y.outlineOffset)
                return true;
            for (int i = 0; i < x.shadowCount && i < VisualProps::kMaxShadows; ++i)
                if (x.shadows[i].x != y.shadows[i].x || x.shadows[i].y != y.shadows[i].y
                    || x.shadows[i].blur != y.shadows[i].blur || x.shadows[i].spread != y.shadows[i].spread)
                    return true;
            return false;
        }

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
        unpinAllSvg();                               // (the pin table only: no picture is touched)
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
        n.ret->scrollX = sx && std::isfinite(m.x) ? clampf(n.ret->scrollX, 0.0f, m.x) : 0.0f;
        n.ret->scrollY = sy && std::isfinite(m.y) ? clampf(n.ret->scrollY, 0.0f, m.y) : 0.0f;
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
        Element fresh;
        {
            const FlagScope building(inBuild);       // reset even when build() throws
            const RefusalScope refusals(&stats.refusedRules);
            fresh = self.build(cx);
        }
        dirtyBuild = false;                          // an invalidate() inside build() asks for nothing more
        staleTree = false;                           // FIX-UI-D (#1): the tree being installed is the model's now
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
        // FIX-UI-B (#4): a state goes when no element carries its id and this build did not ask for it, so a
        // reference a build took stays valid for the handlers of the tree it built.
        for (auto it = userStates.begin(); it != userStates.end();)
        {
            if (!byId.contains(it->first))
            {
                auto& list = it->second;
                for (size_t k = list.size(); k > 0; --k)
                    if (list[k - 1].used != generation)
                    {
                        list[k - 1].destroy(list[k - 1].p);
                        list.erase(list.begin() + static_cast<std::ptrdiff_t>(k - 1));
                    }
                if (list.empty())
                {
                    it = userStates.erase(it);
                    continue;
                }
            }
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

        styleQueue.clear();
        restyle(true);
        relayout();
        runCommands();
        trapFocus();
        updateA11y();
        hoverStale = true;
        animFull = false;
        for (uint32_t i : animNodes)
            animFull = animFull || (!(nodes[i].el->animPeriod > 0.0f) && seen(i));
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
        tickNodes.clear();
        mediaNodes.clear();
        stats.tooDeep = 0;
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
                             uint32_t anon, int depth) -> uint32_t
        {
            const uint32_t i = static_cast<uint32_t>(nodes.size());
            nodes.emplace_back();
            Node& n = nodes.back();
            n.el = d != nullptr ? d : &emptyData();
            n.owner = this;
            n.parent = parent;
            n.index = index;
            n.idHash = n.el->idHash;
            n.disabled = n.el->disabled || (parent != kNone && nodes[parent].disabled);   // FIX-UI-C (#5): inherited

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
            nodes[i].mediaId = nodes[i].el->kind == ElementKind::image && nodes[i].el->anim == nullptr
                             ? nodes[i].el->imageId : 0u;
            if (nodes[i].el->kind == ElementKind::svg || nodes[i].el->anim != nullptr)
                mediaNodes.push_back(i);
            Retained& r = retained[ident];
            nodes[i].fresh = r.seen == 0;
            r.seen = generation;
            nodes[i].ret = &r;
            if (nodes[i].el->animates)
                animNodes.push_back(i);
            if (nodes[i].el->hasHandlers && nodes[i].el->handlers && nodes[i].el->handlers->has(Element::Slot::scroll))
                scrollWatch.push_back(i);
            if (nodes[i].el->hasHandlers && nodes[i].el->handlers && nodes[i].el->handlers->has(Element::Slot::tick))
                tickNodes.push_back(i);

            if (nodes[i].el->kind != ElementKind::div)
            {
                nodes[i].end = static_cast<uint32_t>(nodes.size());
                return i;                            // leaves: children are ignored
            }
            const auto& kids = nodes[i].el->children;
            if (depth + 1 >= kViewMaxDepth && !kids.empty())   // FIX-UI-C: the layout's levels, 0 .. kMaxDepth - 1
            {
                stats.tooDeep += static_cast<uint32_t>(kids.size());   // FIX-UI-B (#15): left out, with subtrees
                nodes[i].end = static_cast<uint32_t>(nodes.size());
                return i;
            }
            uint32_t prev = kNone, k = 0, anonK = 0;
            for (const Element& c : kids)
            {
                const detail::ElementData* cd = c.data();
                const bool named = cd != nullptr && (cd->idHash != 0 || cd->keyHash != 0);
                const uint32_t ci = self_(self_, cd, i, k, named ? 0u : anonK, depth + 1);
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
            nodes[i].end = static_cast<uint32_t>(nodes.size());
            return i;
        };
        add(add, root.data(), kNone, 0, 0, 0);
        mainCount = static_cast<uint32_t>(nodes.size());
        for (size_t k = 0; k < overlays.size(); ++k)
        {
            rootSeed = detail::mix(0x6f7665726c6179ull, static_cast<uint64_t>(k));
            layerNow = static_cast<uint16_t>(k + 1);
            overlays[k].node = add(add, overlays[k].el.data(), kNone, 0, 0, 1);   // under the overlay layout's root
        }
        // each node's children in paint order go at order[orderFirst ..): the child counts of the nodes before it
        order.resize(nodes.size());
        uint32_t cursor = 0;
        for (Node& n : nodes)
        {
            n.orderFirst = cursor;
            cursor += n.childCount;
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
        addComponentTokens(t);                       // FIX-UI-C (B2a #3): the derived ones answer too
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
        if (d.disabled) s |= stateBit(State::disabled);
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

    // The cascade for node i (its states already in n.states): match[i] filled, n.computed set. True when a layout
    // property changed.
    bool View::Impl::styleNode(uint32_t i, bool afterBuild)
    {
        const detail::SheetState* layers[4] = { &builtin.state(), &StyleSheet::defaults().state(),
                                                &StyleSheet::global().state(), &sheet.state() };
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
                                   | (static_cast<uint64_t>(sel.specificity) << 24) | sel.order;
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
        s.inheritFrom(n.parent == kNone ? rootBase : nodes[n.parent].computed);
        if (s.motion.active() || n.ret->trans || (afterBuild && n.fresh && n.el->hasEnter))
            s = transitionOf(n, s, ownMask, afterBuild);
        const bool layoutChanged = afterBuild || !n.computed.layoutEquals(s);
        n.computed = s;
        return layoutChanged;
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
            if (n.disabled) n.states |= stateBit(State::disabled);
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

        rootBase = Style();
        rootBase.text.color = theme_.ink100;
        // the View's default face: the `font` token when set, else ViewOptions::font (FIX-UI-C, B2a #2)
        const float face = merged.has("font") ? merged.number("font", 0.0f) : static_cast<float>(opt.font);
        rootBase.text.fontId = static_cast<uint16_t>(clampf(face, 0.0f, 65535.0f));
        transitioning = false;
        transitionMoving = false;
        styleQueue.clear();

        for (uint32_t i = 0; i < nodes.size(); ++i)
            if (styleNode(i, afterBuild))
                layoutChanged = true;
        stats.restyledNodes = static_cast<uint32_t>(nodes.size());
        if (!afterBuild)
        {
            if (layoutChanged)
                relayout();
            else
            {
                for (uint32_t i = 0; i < nodes.size(); ++i)
                {
                    sortChildren(i);
                    computeInk(i);
                }
                placeShifts(0, static_cast<uint32_t>(nodes.size()));
                syncMedia();
                // REVIEW-F follow-up: a sheet edit may move or hide boxes, or change pointer-events, without a layout:
                // hit-test the hover again (View.h "Input"; once per refresh like every layout's)
                hoverStaleLayout = true;
            }
        }
        paintDirty = true;
    }

    void View::Impl::queueChain(uint32_t from)
    {
        for (uint32_t k = from; k != kNone && k < nodes.size(); k = nodes[k].parent)
            styleQueue.push_back(k);
    }

    // FIX-UI-B (#14): restyles the queued nodes (whose states changed), their descendants where an inherited property
    // changed or a sheet has a stateful ancestor compound, and nothing else. A layout change lays out again; a paint
    // geometry change (opacity, translate, shadows, outline, visibility, z-index) updates that subtree's placement.
    void View::Impl::restyleSome()
    {
        if (styleQueue.empty() || nodes.empty())
            return;
        ++stats.restyles;
        mergeTokens();
        const detail::SheetIndex* idx[4] = { &builtin.state().index, &StyleSheet::defaults().state().index,
                                             &StyleSheet::global().state().index, &sheet.state().index };
        const bool desc = idx[0]->statefulAncestor || idx[1]->statefulAncestor || idx[2]->statefulAncestor
                       || idx[3]->statefulAncestor;
        enum : uint8_t { kQueued = 1, kForce = 2, kInherit = 4 };
        styleFlags.assign(nodes.size(), 0);
        uint32_t first = static_cast<uint32_t>(nodes.size());
        for (uint32_t q : styleQueue)
            if (q < nodes.size())
            {
                styleFlags[q] = kQueued;
                first = std::min(first, q);
            }
        styleQueue.clear();
        geomScratch.clear();
        sortScratch.clear();
        svgScratch.clear();
        bool layoutChanged = false;
        uint32_t count = 0;
        for (uint32_t i = first; i < nodes.size(); ++i)
        {
            Node& n = nodes[i];
            const uint8_t pf = n.parent != kNone ? styleFlags[n.parent] : 0;
            if ((styleFlags[i] & kQueued) == 0 && (pf & (kForce | kInherit)) == 0)
            {
                styleFlags[i] = 0;
                continue;
            }
            const uint32_t st = statesOf(i);
            const uint32_t changed = st ^ n.states;
            n.states = st;
            const Style old = n.computed;
            if (styleNode(i, false))
                layoutChanged = true;
            ++count;
            uint8_t f = 0;
            if ((pf & kForce) != 0)
                f |= kForce;
            else if (desc && changed != 0)
                for (const detail::SheetIndex* x : idx)
                    if (x->statefulAncestor && x->forcesDescendants(match[i], changed))
                    {
                        f |= kForce;
                        break;
                    }
            if (!inheritedEqual(old, n.computed))
                f |= kInherit;
            styleFlags[i] = f;
            if (paintGeometryDiffers(old, n.computed))
                geomScratch.push_back(i);
            else if (old.visual.pointerEvents != n.computed.visual.pointerEvents)
                hoverStaleLayout = true;             // FIX-UI-D (#7): what the pointer hits changed
            if (old.visual.zIndex != n.computed.visual.zIndex && n.parent != kNone)
                sortScratch.push_back(n.parent);
            if (n.el->kind == ElementKind::svg)
                svgScratch.push_back(i);
        }
        stats.restyledNodes = count;
        if (layoutChanged)
            relayout();
        else
        {
            for (uint32_t p : sortScratch)
                sortChildren(p);
            for (uint32_t g : geomScratch)
            {
                computeInk(g);
                placeShifts(g, nodes[g].end);
                growUp(g);
            }
            if (!geomScratch.empty())
            {
                // FIX-UI-D (#3): an anchor (or an ancestor of one) may have moved: the overlays are placed again, as
                // after a scroll; (#7) and the content moved under the pointer: hit-test the hover again
                if (mainCount < nodes.size())
                    placeShifts(mainCount, static_cast<uint32_t>(nodes.size()));
                hoverStaleLayout = true;
            }
            if (!svgScratch.empty())
            {
                // FIX-UI-D (#6): a placement of its own, so the variants of earlier placements are not pinned by the
                // picture's pass (only by the View's pins on what its elements show)
                mediaSeen.clear();
                for (uint32_t i : svgScratch)
                    if (media::SvgPicture* sp = nodes[i].el->svg;
                        sp != nullptr && std::find(mediaSeen.begin(), mediaSeen.end(), sp) == mediaSeen.end())
                    {
                        mediaSeen.push_back(sp);
                        sp->beginPlacement();
                    }
                for (uint32_t i : svgScratch)
                    syncMediaNode(i);
            }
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
        // FIX-UI-D (#4): the faces' metrics this layout measures with; (#7) the content may move under the pointer
        layoutFonts = fonts::generation();
        dirtyLayout = false;
        hoverStaleLayout = true;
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
        placeBoxes();
        laidOut = true;
    }

    void View::Impl::placeBoxes()
    {
        lines.clear();
        for (OverlayRec& ov : overlays)
            ov.offset = {};                          // placeShifts() places them
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            Node& n = nodes[i];
            const LayoutBox& b = (n.layer == 0 ? layout : overlayLayout).box(n.lay);
            n.displayed = b.displayed;
            const Rect abs = b.absRect;
            n.border = abs;
            n.padding = { abs.x + b.paddingRect.x, abs.y + b.paddingRect.y, b.paddingRect.w, b.paddingRect.h };
            n.content = { abs.x + b.contentRect.x, abs.y + b.contentRect.y, b.contentRect.w, b.contentRect.h };
            n.scrollSize = b.scrollSize;
            if (!finiteRect(n.border) || !finiteRect(n.padding) || !finiteRect(n.content))
                n.displayed = false;                 // FIX-UI-B (#9): a box that is not finite is not shown
            if (n.el->kind == ElementKind::text && n.displayed)
                layoutText(n);
            sortChildren(i);
            computeInk(i);
        }
        placeShifts(0, static_cast<uint32_t>(nodes.size()));
        syncMedia();
        paintDirty = true;
    }

    // Paint order: n's children by (bucket, z-index), stable, into order[orderFirst ..). orderFirst is the number of
    // children of the nodes before n (preorder), so it stays where it is when only one node's children are sorted.
    void View::Impl::sortChildren(uint32_t i)
    {
        Node& n = nodes[i];
        uint32_t k = 0;
        const uint32_t cursor = n.orderFirst;
        for (uint32_t c = n.firstChild; c != kNone; c = nodes[c].next)
            order[cursor + k++] = c;
        const auto rank = [this](uint32_t c)
        {
            const Style& st = nodes[c].computed;
            const int32_t z = st.visual.zIndex;
            const int bucket = z < 0 ? 0 : (z > 0 ? 3 : (st.layout.position == Position::absolute ? 2 : 1));
            return (static_cast<int64_t>(bucket) << 33) + static_cast<int64_t>(z);
        };
        bool sorted = true;
        for (uint32_t j = 1; j < k && sorted; ++j)
            sorted = rank(order[cursor + j - 1]) <= rank(order[cursor + j]);
        if (!sorted)
            std::stable_sort(order.begin() + cursor, order.begin() + cursor + k,
                             [&](uint32_t a, uint32_t b) { return rank(a) < rank(b); });
    }

    // What its own box paints beyond its border box, as edge extents (layout and style only, so a scroll does not
    // compute it again): inkExt, then placeShifts() makes the screen ink.
    void View::Impl::computeInk(uint32_t i)
    {
        Node& n = nodes[i];
        n.inkExt = Ink{};
        if (!n.displayed || !finiteRect(n.border))
            return;
        const Rect r{ 0.0f, 0.0f, n.border.w, n.border.h };
        n.ink = Ink::of(r);
        const VisualProps& v = n.computed.visual;
        for (int k = 0; k < v.shadowCount && k < VisualProps::kMaxShadows; ++k)
        {
            const BoxShadow& sh = v.shadows[k];
            const float g = std::fabs(sh.spread) + 1.5f * std::fabs(sh.blur) + 2.0f;
            n.ink.add(Ink::of({ r.x + sh.x, r.y + sh.y, r.w, r.h }, g));
        }
        if (v.outlineWidth > 0.0f)
            n.ink.add(Ink::of(r, std::fabs(v.outlineOffset) + v.outlineWidth + 1.0f));
        if (n.el->kind == ElementKind::text)
        {
            float lw = 0.0f;
            for (uint32_t k = 0; k < n.lineCount; ++k)
                lw = std::max(lw, lines[n.lineFirst + k].w);
            const float px = n.computed.textStyle().px;
            float gx = std::max(0.0f, lw - n.content.w) + (std::isfinite(px) ? px : 0.0f);
            float gy = std::max(0.0f, static_cast<float>(n.lineCount) * n.lineH - n.content.h)
                     + (std::isfinite(px) ? px : 0.0f);
            if (!std::isfinite(gx) || !std::isfinite(gy))
                gx = gy = 0.0f;
            n.ink.add(Ink::of({ r.x - gx, r.y - gy, r.w + 2.0f * gx, r.h + 2.0f * gy }));
        }
        else if (n.el->kind == ElementKind::canvas)
            n.ink.add(Ink::of(r, kCanvasInk));
        if (n.canScrollX() || n.canScrollY())
        {
            // FIX-UI-D (#9): its scrollbars' tracks (scrollbarGeometry), which leave the box when the padding box is
            // narrower (or lower) than a bar and its inset
            const Rect p{ n.padding.x - n.border.x, n.padding.y - n.border.y, n.padding.w, n.padding.h };
            const float bw = scroll::kBarW, in = scroll::kBarInset;
            if (n.canScrollY())
                n.ink.add(Ink::of({ p.right() - in - bw, p.y + in, bw, std::max(0.0f, p.h - 2.0f * in) }));
            if (n.canScrollX())
                n.ink.add(Ink::of({ p.x + in, p.bottom() - in - bw, std::max(0.0f, p.w - 2.0f * in), bw }));
        }
        n.inkExt = n.ink;
    }

    // Shifts (ancestors' scroll offsets and translates), clamped scroll offsets, opacity, clips, retained bounds and
    // ink of nodes [first, end), a preorder range whose nodes' parents are in it or placed already; then their sub
    // bounds. An overlay root in the range is placed beside its anchor again (its subtree's boxes moved with it).
    void View::Impl::placeShifts(uint32_t first, uint32_t end)
    {
        end = std::min(end, static_cast<uint32_t>(nodes.size()));
        // FIX-UI-C (REVIEW-C #2): the tree first, then the overlays in dependency order (an overlay anchored to an
        // element of another overlay is placed after that one), so an anchor inside an overlay has its place
        if (overlayPlaced.size() != overlays.size())
            overlayPlaced.assign(overlays.size(), 0);
        const uint32_t mainEnd = std::min(end, mainCount);
        if (first < mainEnd)
            placeRange(first, mainEnd);
        uint32_t o = std::max(first, mainCount);
        if (o < end)
        {
            if (nodes[o].parent != kNone)            // a range that starts inside an overlay: that part as it is
            {
                const uint32_t oroot = overlays[nodes[o].layer - 1u].node;
                const uint32_t stop = std::min(end, nodes[oroot].end);
                placeRange(o, stop);
                o = stop;
            }
            std::vector<uint32_t>& todo = sortScratch2;
            todo.clear();
            for (size_t k = 0; k < overlays.size(); ++k)
                if (overlays[k].node >= o && overlays[k].node < end)
                {
                    todo.push_back(static_cast<uint32_t>(k));
                    overlayPlaced[k] = 0;
                }
            // each overlay depends on at most one other (its anchor's); a cycle is cut where it is found
            std::vector<uint8_t>& mark = overlayMark;
            mark.assign(overlays.size(), 0);         // 0 new, 1 on the path, 2 placed
            const auto anchorLayer = [&](size_t k) -> int
            {
                const OverlayRec& r = overlays[k];
                uint32_t an = kNone;
                if (r.anchorIdent != 0)
                    an = nodeByIdent(r.anchorIdent);
                else if (!r.opt.anchorId.empty())
                    an = nodeById(r.opt.anchorId);
                if (an == kNone || an < mainCount || r.opt.placement == Placement::none)
                    return -1;
                const int l = static_cast<int>(nodes[an].layer) - 1;
                return l == static_cast<int>(k) ? -1 : l;
            };
            for (uint32_t k0 : todo)
            {
                uint32_t chain[64];
                int depth = 0;
                for (int k = static_cast<int>(k0); k >= 0 && mark[static_cast<size_t>(k)] == 0 && depth < 64;
                     k = anchorLayer(static_cast<size_t>(k)))
                {
                    mark[static_cast<size_t>(k)] = 1;
                    chain[depth++] = static_cast<uint32_t>(k);
                }
                for (int d = depth; d > 0; --d)     // the deepest dependency first
                {
                    const uint32_t k = chain[d - 1];
                    mark[k] = 2;
                    const uint32_t oroot = overlays[k].node;
                    if (oroot >= o && oroot < end)
                        placeRange(oroot, std::min(end, nodes[oroot].end));
                    overlayPlaced[k] = 1;
                }
            }
        }
        // sub bounds, children before parents
        for (uint32_t i = end; i > first; --i)
        {
            Node& n = nodes[i - 1];
            n.sub = n.ink;
            if (!n.displayed)
                continue;
            if (n.clipsChildren() && n.childCount > 0)
                n.sub.add(Ink::of({ n.padding.x - n.shift.x, n.padding.y - n.shift.y, n.padding.w, n.padding.h }));
            else
                for (uint32_t c = n.firstChild; c != kNone; c = nodes[c].next)
                    n.sub.add(nodes[c].sub);
        }
        paintDirty = true;
    }

    void View::Impl::placeRange(uint32_t first, uint32_t end)
    {
        for (uint32_t i = first; i < end; ++i)
        {
            Node& n = nodes[i];
            if (n.layer != 0 && n.parent == kNone)
            {
                OverlayRec& ov = overlays[n.layer - 1u];
                const Rect laid{ n.border.x - ov.offset.x, n.border.y - ov.offset.y, n.border.w, n.border.h };
                Point off = placeOverlay(ov, laid);
                if (!std::isfinite(off.x) || !std::isfinite(off.y))
                    off = {};
                const float dx = off.x - ov.offset.x, dy = off.y - ov.offset.y;
                ov.offset = off;
                if (dx != 0.0f || dy != 0.0f)
                    for (uint32_t k = i; k < n.end; ++k)
                    {
                        Node& d = nodes[k];
                        d.border.x += dx;
                        d.border.y += dy;
                        d.padding.x += dx;
                        d.padding.y += dy;
                        d.content.x += dx;
                        d.content.y += dy;
                    }
            }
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
            // screen ink: the extents moved by the shift
            n.ink = n.inkExt;
            if (!n.ink.empty())
            {
                const float ox = n.border.x - n.shift.x, oy = n.border.y - n.shift.y;
                n.ink = { n.ink.x0 + ox, n.ink.y0 + oy, n.ink.x1 + ox, n.ink.y1 + oy };
                if (!(std::isfinite(n.ink.x0) && std::isfinite(n.ink.y0) && std::isfinite(n.ink.x1)
                      && std::isfinite(n.ink.y1)))
                    n.ink = Ink{};
            }
        }
    }

    void View::Impl::growUp(uint32_t i)
    {
        for (uint32_t a = nodes[i].parent; a != kNone; a = nodes[a].parent)
        {
            if (nodes[a].clipsChildren())
                break;                               // its sub holds its padding box, which clips i's
            nodes[a].sub.add(nodes[i].sub);
        }
    }

    void View::Impl::afterScroll(uint32_t n)
    {
        placeShifts(n, nodes[n].end);
        growUp(n);
        if (mainCount < nodes.size())                // overlays may be anchored inside (FIX-UI-C: in overlays too)
            placeShifts(mainCount, static_cast<uint32_t>(nodes.size()));
        hoverStale = true;
    }

    // FIX-UI-B (#5, #6): the only place the View reads a picture: after a build, a layout or a restyle, and at a tick
    // whose dpi changed, never in draw(). Each svg element asks its SvgPicture for its own variant (its box at the
    // frame's dpi, its text colour when the document uses currentColor); every picture's variants of this placement
    // are pinned against eviction.
    // FIX-UI-D (#2): the variants this View's elements show are pinned (media::SvgPicture::pinVariant) for as long as
    // they show them, so another View's placement of the same picture (a second window) never trims them; a variant no
    // element shows any more is unpinned and can be trimmed (#6: the 8-variant bound holds whatever restyles).
    void View::Impl::syncMedia()
    {
        unpinAllSvg();                               // every svg node asks again below
        mediaSeen.clear();
        for (uint32_t i : mediaNodes)
        {
            media::SvgPicture* sp = nodes[i].el->svg;
            if (sp != nullptr && std::find(mediaSeen.begin(), mediaSeen.end(), sp) == mediaSeen.end())
            {
                mediaSeen.push_back(sp);
                sp->beginPlacement();
            }
        }
        for (uint32_t i : mediaNodes)
        {
            if (nodes[i].el->svg != nullptr)
                nodes[i].mediaId = 0;                // (its pin went with unpinAllSvg())
            syncMediaNode(i);
        }
    }

    void View::Impl::pinSvg(uint32_t oldId, uint32_t newId)
    {
        if (oldId == newId)
            return;
        if (newId != 0)
        {
            auto it = std::find_if(svgPins.begin(), svgPins.end(), [newId](const auto& p) { return p.first == newId; });
            if (it == svgPins.end())
            {
                svgPins.push_back({ newId, 1u });
                media::SvgPicture::pinVariant(newId);
            }
            else
                ++it->second;
        }
        if (oldId != 0)
        {
            auto it = std::find_if(svgPins.begin(), svgPins.end(), [oldId](const auto& p) { return p.first == oldId; });
            if (it != svgPins.end() && --it->second == 0)
            {
                media::SvgPicture::unpinVariant(oldId);
                *it = svgPins.back();
                svgPins.pop_back();
            }
        }
    }

    void View::Impl::unpinAllSvg()
    {
        for (const auto& p : svgPins)
            media::SvgPicture::unpinVariant(p.first);
        svgPins.clear();
    }

    // FIX-UI-D (#6): the colour an svg's currentColor raster is made with. While the colour it shows is moving in a
    // transition (its own, or an ancestor's it inherits), the transition's end colour: a raster per in-between colour
    // would rasterise (and upload) the icon every frame, so the icon takes its end colour when the colour starts to
    // move (the colour it shows otherwise).
    const Col* View::Impl::svgTint(uint32_t i) const
    {
        const Node& n = nodes[i];
        const Col& c = n.computed.text.color;
        const auto same = [](const Col& a, const Col& b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; };
        int guard = 0;
        for (uint32_t k = i; k != kNone && guard < kViewMaxDepth + 1; k = nodes[k].parent, ++guard)
        {
            const Node& d = nodes[k];
            if (!same(d.computed.text.color, c))
                break;                               // the colour comes from below this node
            if (d.ret != nullptr && d.ret->trans && d.ret->trans->running && d.ret->trans->props.has(Prop::color)
                && d.ret->trans->elapsed > static_cast<double>(d.ret->trans->delay))
                return &d.ret->trans->to.text.color;
        }
        return &c;
    }

    void View::Impl::syncMediaNode(uint32_t i)
    {
        Node& n = nodes[i];
        if (n.el->anim != nullptr)
        {
            n.mediaId = *n.el->anim ? n.el->anim->id() : 0u;
            return;
        }
        const uint32_t was = n.mediaId;
        n.mediaId = 0;
        media::SvgPicture* sp = n.el->svg;
        if (sp != nullptr && *sp && n.displayed && n.content.w > 0.0f && n.content.h > 0.0f)
        {
            const Col* tint = sp->document().usesCurrentColor() ? svgTint(i) : nullptr;
            n.mediaId = sp->idFor(n.content.w, n.content.h, dpi, tint);
            const Rect f = sp->fit(n.content);
            n.mediaFit = { f.x - n.content.x, f.y - n.content.y, f.w, f.h };
        }
        if (sp != nullptr)
            pinSvg(was, n.mediaId);
    }

    // ---- the cycle ----------------------------------------------------------------------------------------------

    // Not re-entrant (FIX-UI-B #1): every handler that runs from here (onScroll, a command's focus and blur, the focus
    // trap's, onLayout, mouse enter/leave of a hover hit-tested again, a measure callback, a rule's function) runs
    // while `refreshing` holds, so a flush() or resize() it makes cannot rebuild under it; what it asks for is done by
    // the next round.
    void View::Impl::refresh()
    {
        if (dispatchDepth > 0 || inBuild || !attached || refreshing)
            return;
        const FlagScope busy(refreshing);
        bool layoutHit = false;                      // FIX-UI-D (#7): a layout's hover hit test, once per refresh
        // A rebuild may run commands (a focus) whose handlers ask for another: a few rounds at most.
        for (int round = 0; round < 4; ++round)
        {
            if (!staleTree)                          // FIX-UI-D (#1): onScroll of a tree the model left: after the
                checkScroll();                       // rebuild (the next round)
            if (handlerRan)
            {
                handlerRan = false;
                dirtyBuild = true;
            }
            bool did = true;
            if (dirtyBuild)
                rebuild();
            else if (dirtyStyle)
            {
                dirtyStyle = false;
                restyle(false);
            }
            else if (!styleQueue.empty())
                restyleSome();
            else if (dirtyLayout && !nodes.empty())
            {
                // FIX-UI-D (#4): the faces measure otherwise now (fonts::generation()): words, lines and boxes again
                relayout();
                updateA11y();
            }
            else
                did = false;
            if (laidOut)
            {
                laidOut = false;
                self.onLayout();
            }
            // FIX-UI-B (#12): the content moved under the pointer (a build, a layout, a scroll): hover what is there now.
            // FIX-UI-D (#7): a layout or a restyle that moved boxes too, once per refresh (a :hover style that moves
            // its element from under the pointer would otherwise alternate with the next round's)
            const bool byLayout = hoverStaleLayout && !layoutHit;
            if (hoverStale || byLayout)
            {
                if (!hoverStale)
                    layoutHit = true;
                hoverStale = false;
                hoverStaleLayout = false;
                if (pointerInside && !nodes.empty())
                {
                    const uint64_t before = hoverIdent;
                    setHover(hitTest(pointer.x, pointer.y, false, nullptr, nullptr), nullptr);
                    did = did || hoverIdent != before;
                }
            }
            hoverStaleLayout = false;
            if (!did && !handlerRan && !dirtyBuild && !dirtyStyle && styleQueue.empty())
                break;
        }
    }

    // FIX-UI-B (#3): a command whose element is not in the tree waits for the next build, and is dropped (counted in
    // ViewStats::droppedCommands) when a build completed after the one it was given under and still has no such
    // element. A command given inside build() is for that build's tree.
    void View::Impl::runCommands()
    {
        if (commands.empty() || inBuild || runningCommands)
            return;                                  // (a command a handler gives here is run by the loop below)
        const FlagScope running(runningCommands);
        std::vector<Command>& todo = commandScratch;
        std::vector<Command>& keep = commandKeep;
        keep.clear();
        for (int round = 0; round < 8 && !commands.empty(); ++round)
        {
            todo.clear();
            todo.swap(commands);
            for (size_t ci = 0; ci < todo.size(); ++ci)
            {
                const Command c = todo[ci];
                if (c.kind == CommandKind::blur)
                {
                    setFocus(kNone, false);
                    continue;
                }
                const uint32_t n = byId.find(c.idHash);
                if (n == kNone)
                {
                    if (generation <= c.gen)
                        keep.push_back(c);               // after the build that is coming
                    else
                        ++stats.droppedCommands;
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
                        afterScroll(n);
                        break;
                    }
                    case CommandKind::scrollIntoView:
                    {
                        Rect r = nodes[n].border;        // layout space, unscrolled
                        uint32_t top = kNone;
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
                            top = a;
                        }
                        if (top != kNone)
                            afterScroll(top);
                        break;
                    }
                    case CommandKind::blur:
                        break;
                }
            }
        }
        todo.clear();
        // FIX-UI-D (#5): focus moves that focus/blur handlers keep asking for past the rounds above (a chain that does
        // not settle) are dropped and counted
        for (size_t k = commands.size(); k > 0; --k)
            if (commands[k - 1].kind == CommandKind::focus || commands[k - 1].kind == CommandKind::blur)
            {
                commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(k - 1));
                ++stats.droppedCommands;
            }
        commands.insert(commands.begin(), keep.begin(), keep.end());
        keep.clear();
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
        // FIX-UI-D (#1): from outside the View's own dispatch, build or refresh (a timer, a reply, another window), the
        // model may have dropped what this tree's callbacks capture: none runs until the rebuild (tick() and every
        // input event rebuild first; draw() leaves canvas() callbacks out; accessibility() answers the last values)
        if (im.dispatchDepth == 0 && !im.inBuild && !im.refreshing)
            im.staleTree = true;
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

    void View::setDefaultFont(uint16_t faceId)
    {
        auto& im = *impl_;
        if (im.opt.font == faceId)
            return;
        im.opt.font = faceId;
        im.dirtyBuild = true;                        // (text measures with it: a rebuild restyles and lays out)
        im.paintDirty = true;
    }

    uint16_t View::defaultFont() const noexcept { return impl_->opt.font; }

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

    // Inside build() the tree in force is the last one (the one being built is not laid out yet): its rectangle.
    Rect View::bounds(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n == kNone ? Rect{} : impl_->screenBorder(n);
    }

    Rect View::contentBounds(std::string_view id) const
    {
        const uint32_t n = impl_->nodeById(id);
        return n == kNone ? Rect{} : impl_->screenContent(n);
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
        // FIX-UI-B (#1, #3): a later focus or blur replaces one still waiting; the commands run at once under the
        // dispatch guard (their handlers may ask for a rebuild: it happens when the guard ends, never under them).
        void pushCommand(View::Impl& im, Command c)
        {
            c.gen = im.inBuild ? im.generation - 1u : im.generation;
            const bool focusKind = c.kind == CommandKind::focus || c.kind == CommandKind::blur;
            for (size_t k = im.commands.size(); k > 0; --k)
            {
                const Command& o = im.commands[k - 1];
                const bool same = focusKind ? (o.kind == CommandKind::focus || o.kind == CommandKind::blur)
                                            : (o.kind == c.kind && o.idHash == c.idHash);
                if (same)
                    im.commands.erase(im.commands.begin() + static_cast<std::ptrdiff_t>(k - 1));
            }
            im.commands.push_back(c);
            // FIX-UI-D (#5): given by a focus/blur handler while the focus changes: run when that change is over
            if (!im.inBuild && im.attached && im.focusDepth == 0)
            {
                im.beginDispatch();
                im.runCommands();
                im.endDispatch();
            }
        }
    }

    void View::focus(std::string_view id)
    {
        pushCommand(*impl_, Command{ CommandKind::focus, detail::nameHash(id), 0.0f, 0.0f, 0u });
    }

    void View::blur() { pushCommand(*impl_, Command{ CommandKind::blur, 0, 0.0f, 0.0f, 0u }); }

    void View::scrollTo(std::string_view id, float x, float y)
    {
        if (!std::isfinite(x) || !std::isfinite(y))
            return;                                  // FIX-UI-B (#8): refused
        pushCommand(*impl_, Command{ CommandKind::scrollTo, detail::nameHash(id), x, y, 0u });
    }

    void View::scrollIntoView(std::string_view id)
    {
        pushCommand(*impl_, Command{ CommandKind::scrollIntoView, detail::nameHash(id), 0.0f, 0.0f, 0u });
    }

    void* View::findState(std::string_view id, const void* type) const
    {
        const auto it = impl_->userStates.find(detail::nameHash(id));
        if (it == impl_->userStates.end())
            return nullptr;
        for (UserState& u : it->second)
            if (u.type == type)
            {
                u.used = impl_->generation;
                return u.p;
            }
        return nullptr;
    }

    void View::addState(std::string_view id, const void* type, void* p, void (*destroy)(void*))
    {
        impl_->userStates[detail::nameHash(id)].push_back(UserState{ type, p, destroy, impl_->generation });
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
        im.sheetRev[0] = StyleSheet::defaults().state().rulesRevision;
        im.sheetRev[1] = StyleSheet::global().state().rulesRevision;
        im.sheetRev[2] = im.sheet.state().rulesRevision;
        im.tokenRev[0] = StyleSheet::defaults().state().tokenRevision();
        im.tokenRev[1] = StyleSheet::global().state().tokenRevision();
        im.tokenRev[2] = im.sheet.state().tokenRevision();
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
        // FIX-UI-B (#13c): a rule edit restyles; a token change rebuilds (build() may read cx.tokens())
        detail::SheetState* states[3] = { &StyleSheet::defaults().state(), &StyleSheet::global().state(),
                                          &im.sheet.state() };
        for (int k = 0; k < 3; ++k)
        {
            detail::SheetState& st = *states[k];
            if (st.rulesRevision != im.sheetRev[k])
            {
                im.sheetRev[k] = st.rulesRevision;
                im.dirtyStyle = true;
            }
            if (st.tokenRevision() != im.tokenRev[k])
            {
                im.tokenRev[k] = st.tokenRevision();
                im.dirtyBuild = true;
            }
        }
        // FIX-UI-D (#4): the faces measure otherwise (a fallback set, a face unloaded, the atlas rebuilt): lay out again
        if (fonts::generation() != im.layoutFonts && !im.nodes.empty())
            im.dirtyLayout = true;
        const bool dpiChanged = im.drawnDpi > 0.0f && im.drawnDpi != im.dpi;
        if (dpiChanged)
            im.dpi = im.drawnDpi;                    // svg() rasters for the frame's dpi
        im.advance(dt);                              // (runs no callback: the time, transitions, tweens, tooltip)
        // FIX-UI-D (#1): a rebuild the application asked for from outside runs before the tick's callbacks, so no
        // onTick handler runs on a tree whose model went (after advance(), so transitions keep their timing)
        if (im.staleTree)
            im.refresh();
        im.inTick = true;
        ++im.dispatchDepth;                          // update() may call invalidate(): one rebuild after it
        if (!im.staleTree)                           // (a build() that threw keeps the old tree: still not current)
            im.runTickHandlers(dt);                  // FIX-UI-C: Element::onTick
        update(dt);
        --im.dispatchDepth;
        im.inTick = false;
        im.refresh();
        // FIX-UI-B (#5): the media after the rebuild, so no picture the application dropped (then invalidated) is
        // touched
        if (!im.refreshing && !im.inBuild && im.dispatchDepth == 0 && !im.dirtyBuild)
        {
            if (dpiChanged && im.hasSvg)
            {
                im.syncMedia();
                im.paintDirty = true;
            }
            im.tickMedia(dt);
        }
    }

    bool View::wantsFullRate() const
    {
        const auto& im = *impl_;
        // FIX-UI-C (#14): a transition that only waits out its delay does not ask (the idle ticks advance it)
        // FIX-UI-D (#1): and while a rebuild asked for from outside waits for the next tick (so a host ticks soon)
        return im.frameRequested || im.animating || im.transitionMoving || im.tweening || im.animFull || im.staleTree;
    }
    bool View::needsDraw() const { return impl_->paintDirty || impl_->frameRequested; }

    bool View::resizable() const { return impl_->opt.resizable; }
    // FIX-UI-B: 0 asks for the default minimum, the smaller of the opening size and kDefaultMinSize.
    int View::minWidth() const
    {
        const ViewOptions& o = impl_->opt;
        if (!o.resizable)
            return impl_->w;
        return o.minWidth > 0 ? o.minWidth : std::max(1, std::min(o.width, ViewOptions::kDefaultMinSize));
    }
    int View::minHeight() const
    {
        const ViewOptions& o = impl_->opt;
        if (!o.resizable)
            return impl_->h;
        return o.minHeight > 0 ? o.minHeight : std::max(1, std::min(o.height, ViewOptions::kDefaultMinSize));
    }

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
        auto& im = *impl_;
        // FIX-UI-D (#1): a11yValueFn runs only on a current tree, under the dispatch guard (it cannot rebuild under this
        // loop); while a rebuild the application asked for is pending (staleTree), each element answers the value its
        // function gave at the last listing (its static a11yValue when none was taken)
        const bool current = !im.staleTree && !im.inBuild && !im.refreshing;
        bool anyFn = false;
        for (const Node& n : im.nodes)
            anyFn = anyFn || static_cast<bool>(n.el->a11yValueFn);
        if (anyFn && current)
            im.a11yValues.clear();
        ++im.dispatchDepth;
        struct Guard
        {
            int& d;
            ~Guard() { --d; }
        } guard{ im.dispatchDepth };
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
            if (!n.el->a11yValueFn)
                it.value = n.el->a11yValue;
            else if (current)
            {
                it.value = n.el->a11yValueFn();      // FIX-UI-C: asked here only
                im.a11yValues[n.ident] = it.value;
            }
            else
            {
                const auto cached = im.a11yValues.find(n.ident);
                it.value = cached != im.a11yValues.end() ? cached->second : n.el->a11yValue;
            }
            if (n.el->hasRange)
            {
                it.v = n.el->v;
                it.lo = n.el->lo;
                it.hi = n.el->hi;
                it.step = n.el->step;
            }
            it.enabled = !n.disabled;
            it.readOnly = (n.el->kind == ElementKind::text && !n.el->hasRole) || n.el->a11yReadOnly;   // FIX-UI-D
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

// ui::LayoutTree: CSS flexbox (include/funkgui/ui/Layout.h). The steps follow CSS Flexible Box Layout Level 1 §9
// (numbered in the comments); sizes are border boxes unless named inner (content box) or outer (margin box).

#include <funkgui/ui/Layout.h>

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>

namespace funkgui::ui
{
    namespace
    {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInf = std::numeric_limits<float>::infinity();

        inline bool known(float v) noexcept { return v == v; }

        // max(lo, min(v, hi)): the minimum wins over the maximum, as CSS's.
        inline float clampSize(float v, float lo, float hi) noexcept
        {
            if (v > hi) v = hi;
            if (v < lo) v = lo;
            return v;
        }

        inline float maxf(float a, float b) noexcept { return a > b ? a : b; }
        inline float minf(float a, float b) noexcept { return a < b ? a : b; }

        inline bool isRow(FlexDirection d) noexcept
        {
            return d == FlexDirection::row || d == FlexDirection::rowReverse;
        }
        inline bool isReverse(FlexDirection d) noexcept
        {
            return d == FlexDirection::rowReverse || d == FlexDirection::columnReverse;
        }
        inline bool isScrollContainer(const LayoutProps& s) noexcept
        {
            return s.overflowX != Overflow::visible || s.overflowY != Overflow::visible;
        }

        // Padding and border as resolved against the containing block's width (percentages of NaN: 0).
        struct Box4
        {
            float pad[4];   // top right bottom left
            float bor[4];
            float pbX() const noexcept { return pad[1] + pad[3] + bor[1] + bor[3]; }
            float pbY() const noexcept { return pad[0] + pad[2] + bor[0] + bor[2]; }
        };

        Box4 resolveBox(const LayoutProps& s, float cbW) noexcept
        {
            Box4 b;
            b.pad[0] = maxf(0.0f, s.padding.top.resolve(cbW, 0.0f));
            b.pad[1] = maxf(0.0f, s.padding.right.resolve(cbW, 0.0f));
            b.pad[2] = maxf(0.0f, s.padding.bottom.resolve(cbW, 0.0f));
            b.pad[3] = maxf(0.0f, s.padding.left.resolve(cbW, 0.0f));
            b.bor[0] = maxf(0.0f, s.border.top);
            b.bor[1] = maxf(0.0f, s.border.right);
            b.bor[2] = maxf(0.0f, s.border.bottom);
            b.bor[3] = maxf(0.0f, s.border.left);
            return b;
        }

        inline float minOf(const Length& l, float base) noexcept { return maxf(0.0f, l.resolve(base, 0.0f)); }
        inline float maxOf(const Length& l, float base) noexcept { return l.resolve(base, kInf); }

        inline bool sameKey(float a, float b) noexcept { return a == b || (a != a && b != b); }

        // ---- sanitising (FIX-UI-A): no input can make the engine loop, overflow or return a non-finite number ------
        constexpr float kMaxPx = kMaxLayoutPx;
        constexpr float kMaxFactor = 1.0e7f;           // flex-grow / flex-shrink
        constexpr float kMinAspect = 1.0e-6f, kMaxAspect = 1.0e6f;

        // A finite v clamped to ±kMaxPx; `fallback` for NaN and ±inf.
        inline float finitePx(float v, float fallback = 0.0f) noexcept
        {
            if (!std::isfinite(v))
                return fallback;
            return v > kMaxPx ? kMaxPx : (v < -kMaxPx ? -kMaxPx : v);
        }
        // A size: finite and in 0..kMaxPx (NaN: 0).
        inline float sizePx(float v) noexcept
        {
            if (!(v > 0.0f))
                return 0.0f;
            return v > kMaxPx ? kMaxPx : v;
        }
        // A size that may be unknown (NaN stays NaN): finite values and +inf clamped to 0..kMaxPx.
        inline float clampKnown(float v) noexcept { return v == v ? sizePx(v) : v; }

        // A non-auto length with a non-finite value becomes `invalid` (the property's initial value); a finite value is
        // clamped to ±kMaxPx (a percentage too: ±1e7 % is as absurd).
        inline void fixLength(Length& l, Length invalid) noexcept
        {
            if (l.isAuto())
                return;
            if (!std::isfinite(l.value))
                l = invalid;
            else
                l.value = finitePx(l.value);
        }
        inline float fixFactor(float v) noexcept
        {
            if (!std::isfinite(v) || v < 0.0f)
                return 0.0f;
            return v > kMaxFactor ? kMaxFactor : v;
        }

        void sanitise(LayoutProps& s) noexcept
        {
            s.flexGrow = fixFactor(s.flexGrow);
            s.flexShrink = fixFactor(s.flexShrink);
            if (!std::isfinite(s.aspectRatio) || s.aspectRatio <= 0.0f)
                s.aspectRatio = 0.0f;
            else
                s.aspectRatio = s.aspectRatio < kMinAspect ? kMinAspect : (s.aspectRatio > kMaxAspect ? kMaxAspect : s.aspectRatio);
            const Length a = auto_(), zero{};
            for (Length* l : { &s.flexBasis, &s.width, &s.height, &s.minWidth, &s.minHeight, &s.maxWidth, &s.maxHeight,
                               &s.inset.top, &s.inset.right, &s.inset.bottom, &s.inset.left })
                fixLength(*l, a);
            for (Length* l : { &s.rowGap, &s.columnGap, &s.margin.top, &s.margin.right, &s.margin.bottom, &s.margin.left,
                               &s.padding.top, &s.padding.right, &s.padding.bottom, &s.padding.left })
                fixLength(*l, zero);
            for (float* f : { &s.border.top, &s.border.right, &s.border.bottom, &s.border.left })
                *f = finitePx(*f);
        }

        void clampEdges(Edges<float>& e, bool size) noexcept
        {
            for (float* f : { &e.top, &e.right, &e.bottom, &e.left })
                *f = size ? sizePx(*f) : finitePx(*f);
        }
        void clampRect(Rect& r) noexcept
        {
            r.x = finitePx(r.x);
            r.y = finitePx(r.y);
            r.w = sizePx(r.w);
            r.h = sizePx(r.h);
        }
    }

    // One layout question to a node. Sizes are border boxes.
    struct LayoutTree::Req
    {
        float knownW = kNaN, knownH = kNaN;   // imposed by the parent (already clamped); NaN: the node decides
        float availW = kInf;                  // for a fit-content width: 0 gives min-content, +inf max-content
        float cbW = kNaN, cbH = kNaN;         // the containing block's content size, for percentages (NaN: indefinite)
        bool  hDefinite = false;              // knownH counts as definite for the children's percentages
        bool  perform = false;                // place the children (else only the size is wanted)
        bool  contentH = false;               // the content height: ignore the node's height, min/max-height and
                                              // aspect ratio (a column item's automatic minimum, 4.5)
    };

    struct LayoutTree::Item
    {
        NodeId    node;
        float     margin[4];                  // top right bottom left, resolved; an auto margin is 0 here
        bool      autoMargin[4];
        float     size[2];                    // width/height properties, resolved (NaN: auto/indefinite)
        float     minS[2], maxS[2];           // NaN min: auto
        float     pb[2];
        float     aspect;
        float     grow, shrink;
        FlexAlign align;
        bool      scroll;
        bool      basisDefinite;              // the flex base size came from flex-basis or the main size property
        bool      crossAuto;                  // the cross size property is auto (stretch applies, 9.4 step 11)
        bool      frozen;
        float     basis, hypMain, minMain, maxMain, target, violation;
        float     crossPre;                   // column containers: the width before flexing
        float     hypCross, cross;
        float     mainPos, crossPos;
        float     mStart, mEnd, cStart, cEnd; // margins in logical directions (after auto margins are resolved)
    };

    struct LayoutTree::Line
    {
        uint32_t begin, end;                  // item indices (absolute in items_)
        float    cross, offset;
    };

    LayoutTree::LayoutTree() = default;
    LayoutTree::~LayoutTree() = default;
    LayoutTree::LayoutTree(LayoutTree&&) noexcept = default;
    LayoutTree& LayoutTree::operator=(LayoutTree&&) noexcept = default;

    void LayoutTree::clear() noexcept
    {
        nodes_.clear();
        dropped_ = 0;
    }

    void LayoutTree::reserve(size_t n) { nodes_.reserve(n); }

    NodeId LayoutTree::add(NodeId parent, const Style& style) { return add(parent, style.layout); }

    NodeId LayoutTree::add(NodeId parent, const LayoutProps& layout)
    {
        const NodeId id = static_cast<NodeId>(nodes_.size());
        nodes_.emplace_back();
        Node& n = nodes_.back();
        n.style = layout;
        sanitise(n.style);
        n.parent = parent;
        n.depth = parent != kNoNode ? nodes_[parent].depth + 1 : 0;
        n.dropped = n.depth >= static_cast<uint32_t>(kMaxDepth);
        if (n.dropped)
        {
            n.style.display = Display::none;        // beyond kMaxDepth: never laid out (Layout.h)
            ++dropped_;
        }
        if (parent != kNoNode)
        {
            Node& p = nodes_[parent];
            if (p.lastChild == kNoNode)
                p.firstChild = id;
            else
                nodes_[p.lastChild].next = id;
            p.lastChild = id;
            ++p.childCount;
        }
        return id;
    }

    void LayoutTree::setStyle(NodeId n, const LayoutProps& layout) noexcept
    {
        Node& node = nodes_[n];
        node.style = layout;
        sanitise(node.style);
        if (node.dropped)
            node.style.display = Display::none;
    }

    void LayoutTree::setMeasure(NodeId n, MeasureFn fn, void* ctx) noexcept
    {
        nodes_[n].measure = fn;
        nodes_[n].ctx = ctx;
    }

    void LayoutTree::touch(Node& node) noexcept
    {
        if (node.generation == generation_)
            return;
        node.generation = generation_;
        node.intrinsicValid = 0;
        node.cacheCount = node.cacheNext = node.measureCount = node.measureNext = 0;
    }

    Size LayoutTree::callMeasure(Node& node, float w, MeasureMode wm, float h, MeasureMode hm)
    {
        touch(node);
        for (int i = 0; i < node.measureCount; ++i)
        {
            const MeasureEntry& e = node.measures[i];
            if (e.hm != hm || !sameKey(e.h, h))
                continue;
            if (e.wm == wm && sameKey(e.w, w))
                return e.out;
            // A width the content chose itself, asked again as exact, has the same height (Layout.h's contract).
            if (wm == MeasureMode::exactly && e.wm != MeasureMode::exactly && e.out.w == w)
                return e.out;
        }
        ++measureCalls_;
        Size out = node.measure(node.ctx, w, wm, h, hm);
        out.w = sizePx(out.w);                      // a measure function's NaN, inf or negative answer: 0 / kMaxPx
        out.h = sizePx(out.h);
        MeasureEntry& e = node.measures[node.measureNext];
        e.w = w; e.h = h; e.wm = wm; e.hm = hm; e.out = out;
        node.measureNext = static_cast<uint8_t>((node.measureNext + 1) % kMeasureCacheSize);
        if (node.measureCount < kMeasureCacheSize)
            ++node.measureCount;
        return out;
    }

    // ---- intrinsic widths ----------------------------------------------------------------------------------------

    float LayoutTree::intrinsicWidth(NodeId n, bool maxContent)
    {
        Node& node = nodes_[n];
        touch(node);
        const uint8_t bit = maxContent ? 2u : 1u;
        if ((node.intrinsicValid & bit) != 0)
            return maxContent ? node.maxContentW : node.minContentW;

        const LayoutProps& s = node.style;
        const Box4 b = resolveBox(s, kNaN);
        float content = 0.0f;
        bool any = false;
        if (isRow(s.flexDirection))
        {
            // A row's intrinsic widths are the sums of its items' contributions (9.9.3; a multi-line container's
            // min-content width is the largest). Chromium's rule: not 9.9.1's flex fractions.
            const float gap = maxf(0.0f, s.columnGap.resolve(kNaN, 0.0f));
            const bool sum = maxContent || s.flexWrap == FlexWrap::nowrap;
            int count = 0;
            for (NodeId c = node.firstChild; c != kNoNode; c = nodes_[c].next)
            {
                const LayoutProps& cs = nodes_[c].style;
                if (cs.display == Display::none || cs.position == Position::absolute)
                    continue;
                const float w = rowItemContribution(c, rowItemIntrinsic(c), maxContent);
                content = sum ? content + w : maxf(content, w);
                any = true;
                ++count;
            }
            if (sum && count > 1)
                content += gap * static_cast<float>(count - 1);
        }
        else
        {
            for (NodeId c = node.firstChild; c != kNoNode; c = nodes_[c].next)
            {
                const LayoutProps& cs = nodes_[c].style;
                if (cs.display == Display::none || cs.position == Position::absolute)
                    continue;
                any = true;
                content = maxf(content, contributionWidth(c, maxContent));
            }
            // A column that wraps at a px height: its max-content width is its columns' (Chromium).
            if (maxContent && any)
                if (const float cw = columnWrapWidth(n); known(cw))
                    content = cw - b.pbX();
        }
        Node& nd = nodes_[n];
        if (!any && node.firstChild == kNoNode && nd.measure != nullptr)
        {
            const Size m = maxContent ? callMeasure(nd, kInf, MeasureMode::undefined, kInf, MeasureMode::undefined)
                                      : callMeasure(nd, 0.0f, MeasureMode::atMost, kInf, MeasureMode::undefined);
            content = maxf(0.0f, m.w);
        }
        const float w = content + b.pbX();
        (maxContent ? nd.maxContentW : nd.minContentW) = w;
        nd.intrinsicValid = static_cast<uint8_t>(nd.intrinsicValid | bit);
        return w;
    }

    // The width a column that wraps at a px height (or max-height) takes: each column as wide as its widest item, plus
    // gaps; the items' heights are their px flex-basis or height, else their content height at their max-content width.
    // It is the max-content width of such a column, and its width as a flex item of a column (fit-content does not
    // apply, as Chromium); its min-content width is its widest item's. NaN when the column does not wrap so.
    float LayoutTree::columnWrapWidth(NodeId n)
    {
        const LayoutProps& s = nodes_[n].style;
        if (isRow(s.flexDirection) || s.flexWrap == FlexWrap::nowrap || !(s.height.isPx() || s.maxHeight.isPx()))
            return kNaN;
        const Box4 b = resolveBox(s, kNaN);
        float content = 0.0f;
        const Node& node = nodes_[n];
        const float pby = b.pbY();
        const float limit = maxf(0.0f, (s.height.isPx() ? s.height.value : s.maxHeight.value) - pby);
        const float gapM = maxf(0.0f, s.rowGap.resolve(kNaN, 0.0f));
        const float gapC = maxf(0.0f, s.columnGap.resolve(kNaN, 0.0f));
        float used = 0.0f, lineW = 0.0f;
        bool first = true;
        for (NodeId c = node.firstChild; c != kNoNode; c = nodes_[c].next)
        {
            const LayoutProps& cs = nodes_[c].style;
            if (cs.display == Display::none || cs.position == Position::absolute)
                continue;
            const float outerW = contributionWidth(c, true);
            const float ml = cs.margin.left.isPx() ? cs.margin.left.value : 0.0f;
            const float mr = cs.margin.right.isPx() ? cs.margin.right.value : 0.0f;
            const float mt = cs.margin.top.isPx() ? cs.margin.top.value : 0.0f;
            const float mb = cs.margin.bottom.isPx() ? cs.margin.bottom.value : 0.0f;
            const Box4 cb = resolveBox(cs, kNaN);
            float hgt = cs.flexBasis.isPx() ? maxf(cs.flexBasis.value, cb.pbY()) : kNaN;
            if (!known(hgt) && cs.flexBasis.isAuto() && cs.height.isPx())
                hgt = cs.height.value;
            if (!known(hgt))
            {
                Req q;
                q.knownW = maxf(0.0f, outerW - ml - mr);
                q.availW = q.knownW;
                q.contentH = true;
                hgt = layoutNode(c, q).h;
            }
            const float lo = cs.minHeight.isPx() ? cs.minHeight.value : 0.0f;
            const float hi = cs.maxHeight.isPx() ? cs.maxHeight.value : kInf;
            const float outerH = maxf(clampSize(hgt, lo, hi), cb.pbY()) + mt + mb;
            if (!first && used + gapM + outerH > limit)
            {
                content += lineW + gapC;
                used = outerH;
                lineW = outerW;
            }
            else
            {
                used += (first ? 0.0f : gapM) + outerH;
                lineW = maxf(lineW, outerW);
            }
            first = false;
        }
        content += lineW;
        return content + b.pbX();
    }

    // What a row's intrinsic width needs of one item: its flex base size with an indefinite container (9.2.3), its
    // min/max main size (an auto min is the automatic minimum, 4.5), its flex factors, its margins.
    LayoutTree::RowItemIntrinsic LayoutTree::rowItemIntrinsic(NodeId c)
    {
        const LayoutProps& cs = nodes_[c].style;
        RowItemIntrinsic ri;
        const float pbx = resolveBox(cs, kNaN).pbX();
        ri.margins = (cs.margin.left.isPx() ? cs.margin.left.value : 0.0f)
                   + (cs.margin.right.isPx() ? cs.margin.right.value : 0.0f);
        float basis = cs.flexBasis.isPx() ? maxf(cs.flexBasis.value, pbx) : kNaN;
        if (!known(basis) && cs.flexBasis.isAuto())
        {
            if (cs.width.isPx())
                basis = cs.width.value;
            else if (cs.aspectRatio > 0.0f && cs.height.isPx())
                basis = cs.height.value * cs.aspectRatio;
        }
        if (!known(basis))
            basis = intrinsicWidth(c, true);
        ri.basis = basis;
        ri.hi = cs.maxWidth.isPx() ? cs.maxWidth.value : kInf;
        float lo;
        if (!cs.minWidth.isAuto())
            lo = cs.minWidth.isPx() ? cs.minWidth.value : 0.0f;
        else if (isScrollContainer(cs))
            lo = 0.0f;
        else
        {
            lo = minf(intrinsicWidth(c, false), ri.hi);
            if (cs.width.isPx())
                lo = minf(lo, cs.width.value);
        }
        ri.lo = maxf(lo, pbx);
        ri.grow = maxf(0.0f, cs.flexGrow);
        ri.shrink = maxf(0.0f, cs.flexShrink);
        return ri;
    }

    // 9.9.3 as Chromium has it: a row item's main-size min-/max-content contribution: its width property if fixed,
    // else its content size (the spec says the larger of the two), capped by a definite flex-basis if it cannot grow,
    // raised to it if it cannot shrink, clamped by its min/max main size; plus margins.
    float LayoutTree::rowItemContribution(NodeId c, const RowItemIntrinsic& ri, bool maxContent)
    {
        const LayoutProps& cs = nodes_[c].style;
        float v;
        if (cs.width.isPx())
            v = cs.width.value;
        else if (cs.width.isAuto() && cs.aspectRatio > 0.0f && cs.height.isPx())
            v = cs.height.value * cs.aspectRatio;
        else
            v = intrinsicWidth(c, maxContent);
        if (cs.flexBasis.isPx())                               // only a definite flex basis caps (Chromium)
        {
            if (ri.grow == 0.0f)
                v = minf(v, ri.basis);
            if (ri.shrink == 0.0f)
                v = maxf(v, ri.basis);
        }
        return clampSize(v, ri.lo, ri.hi) + ri.margins;
    }

    // A child's min-/max-content contribution to its parent's width: its width property if fixed (a percentage of the
    // parent's unknown width is auto here), else its content width; clamped by its min/max width; plus its margins.
    float LayoutTree::contributionWidth(NodeId c, bool maxContent)
    {
        const LayoutProps& s = nodes_[c].style;
        const Box4 b = resolveBox(s, kNaN);
        float w = s.width.isPx() ? s.width.value : kNaN;
        if (!known(w) && s.aspectRatio > 0.0f && s.height.isPx())
            w = s.height.value * s.aspectRatio;
        if (!known(w))
            w = intrinsicWidth(c, maxContent);
        const float lo = s.minWidth.isPx() ? s.minWidth.value : 0.0f;
        const float hi = s.maxWidth.isPx() ? s.maxWidth.value : kInf;
        w = maxf(clampSize(w, lo, hi), b.pbX());
        const float ml = s.margin.left.isPx() ? s.margin.left.value : 0.0f;
        const float mr = s.margin.right.isPx() ? s.margin.right.value : 0.0f;
        return w + ml + mr;
    }

    // ---- one node --------------------------------------------------------------------------------------------------

    Size LayoutTree::layoutNode(NodeId n, const Req& r)
    {
        Node& node = nodes_[n];
        touch(node);
        const float key[7] = { r.knownW, r.knownH, r.availW, r.cbW, r.cbH, 0.0f, 0.0f };
        const uint8_t flags = static_cast<uint8_t>((r.hDefinite ? 1u : 0u) | (r.contentH ? 2u : 0u));
        if (!r.perform)
            for (int i = 0; i < node.cacheCount; ++i)
            {
                const CacheEntry& e = node.cache[i];
                bool hit = e.flags == flags;
                for (int k = 0; hit && k < 5; ++k)
                    hit = sameKey(e.key[k], key[k]);
                if (hit)
                    return e.out;
            }

        bool leaf = true;
        for (NodeId c = node.firstChild; c != kNoNode; c = nodes_[c].next)
            leaf = false;
        Size out = leaf ? layoutLeaf(n, r) : layoutFlex(n, r);
        out.w = sizePx(out.w);
        out.h = sizePx(out.h);

        Node& nd = nodes_[n];
        CacheEntry& e = nd.cache[nd.cacheNext];
        std::memcpy(e.key, key, sizeof(key));
        e.flags = flags;
        e.out = out;
        nd.cacheNext = static_cast<uint8_t>((nd.cacheNext + 1) % kCacheSize);
        if (nd.cacheCount < kCacheSize)
            ++nd.cacheCount;
        return out;
    }

    Size LayoutTree::layoutLeaf(NodeId n, const Req& r)
    {
        Node& node = nodes_[n];
        const LayoutProps& s = node.style;
        const Box4 b = resolveBox(s, r.cbW);
        const float minW = minOf(s.minWidth, r.cbW), maxW = maxOf(s.maxWidth, r.cbW);
        const float minH = r.contentH ? 0.0f : minOf(s.minHeight, r.cbH);
        const float maxH = r.contentH ? kInf : maxOf(s.maxHeight, r.cbH);
        const float aspect = r.contentH ? 0.0f : s.aspectRatio;

        float h = r.knownH;
        if (!known(h) && !r.contentH)
        {
            h = s.height.resolve(r.cbH, kNaN);
            if (known(h))
                h = maxf(clampSize(h, minH, maxH), b.pbY());
        }
        float w = r.knownW;
        if (!known(w))
        {
            w = s.width.resolve(r.cbW, kNaN);
            if (!known(w) && known(h) && aspect > 0.0f)
                w = h * aspect;
            if (!known(w))
            {
                const float lo = intrinsicWidth(n, false), hi = intrinsicWidth(n, true);
                w = minf(maxf(r.availW, lo), hi);
            }
            w = maxf(clampSize(w, minW, maxW), b.pbX());
        }
        if (!known(h))
        {
            if (aspect > 0.0f)
                h = w / aspect;
            else
            {
                float content = 0.0f;
                Node& nd = nodes_[n];
                if (nd.measure != nullptr)
                    content = callMeasure(nd, maxf(0.0f, w - b.pbX()), MeasureMode::exactly, kInf,
                                          MeasureMode::undefined).h;
                h = content + b.pbY();
            }
            h = maxf(clampSize(h, minH, maxH), b.pbY());
        }
        w = sizePx(w);
        h = sizePx(h);
        if (r.perform)
        {
            LayoutBox& bx = nodes_[n].box;
            bx.border = { b.bor[0], b.bor[1], b.bor[2], b.bor[3] };
            bx.padding = { b.pad[0], b.pad[1], b.pad[2], b.pad[3] };
            bx.rect.w = w;
            bx.rect.h = h;
        }
        return { w, h };
    }

    // Pre-order over the subtree by the parent/sibling links: no recursion, no storage.
    void LayoutTree::hideSubtree(NodeId n) noexcept
    {
        NodeId c = n;
        for (;;)
        {
            nodes_[c].box = LayoutBox{};
            if (nodes_[c].firstChild != kNoNode)
            {
                c = nodes_[c].firstChild;
                continue;
            }
            while (c != n && nodes_[c].next == kNoNode)
                c = nodes_[c].parent;
            if (c == n)
                return;
            c = nodes_[c].next;
        }
    }

    // ---- a flex container --------------------------------------------------------------------------------------------

    Size LayoutTree::layoutFlex(NodeId n, const Req& r)
    {
        const LayoutProps& s = nodes_[n].style;
        const Box4 b = resolveBox(s, r.cbW);
        const float pbX = b.pbX(), pbY = b.pbY();
        const float minW = minOf(s.minWidth, r.cbW), maxW = maxOf(s.maxWidth, r.cbW);
        const float minH = r.contentH ? 0.0f : minOf(s.minHeight, r.cbH);
        const float maxH = r.contentH ? kInf : maxOf(s.maxHeight, r.cbH);
        const float aspect = r.contentH ? 0.0f : s.aspectRatio;

        // The container's own size: the width is always known before the items are laid out.
        float H = r.knownH;
        bool hDef = r.hDefinite && known(H);
        if (!known(H) && !r.contentH)
        {
            H = s.height.resolve(r.cbH, kNaN);
            if (known(H))
            {
                H = maxf(clampSize(H, minH, maxH), pbY);
                hDef = true;
            }
        }
        float W = r.knownW;
        if (!known(W))
        {
            W = s.width.resolve(r.cbW, kNaN);
            if (!known(W) && known(H) && aspect > 0.0f)
                W = H * aspect;
            if (!known(W))
                W = minf(maxf(r.availW, intrinsicWidth(n, false)), intrinsicWidth(n, true));
            W = maxf(clampSize(W, minW, maxW), pbX);
        }
        W = sizePx(W);
        if (!known(H) && aspect > 0.0f)
        {
            H = maxf(clampSize(W / aspect, minH, maxH), pbY);
            hDef = true;
        }
        H = clampKnown(H);

        const bool row = isRow(s.flexDirection);
        const bool reverse = isReverse(s.flexDirection);
        const bool wrap = s.flexWrap != FlexWrap::nowrap;
        const bool wrapReverse = s.flexWrap == FlexWrap::wrapReverse;
        const int m = row ? 0 : 1, c = 1 - m;

        const float innerW = maxf(0.0f, W - pbX);
        float innerH = known(H) ? maxf(0.0f, H - pbY) : kNaN;
        const float cbHForItems = hDef ? innerH : kNaN;
        const float gapMain = maxf(0.0f, (row ? s.columnGap : s.rowGap).resolve(row ? innerW : cbHForItems, 0.0f));
        const float gapCross = maxf(0.0f, (row ? s.rowGap : s.columnGap).resolve(row ? cbHForItems : innerW, 0.0f));

        // ---- 9.1: the flex items -----------------------------------------------------------------------------------
        const uint32_t base = static_cast<uint32_t>(items_.size());
        for (NodeId ch = nodes_[n].firstChild; ch != kNoNode; ch = nodes_[ch].next)
        {
            const LayoutProps& cs = nodes_[ch].style;
            if (cs.display == Display::none)
            {
                hideSubtree(ch);
                continue;
            }
            if (cs.position == Position::absolute)
                continue;
            Item it{};
            it.node = ch;
            const Length* mg[4] = { &cs.margin.top, &cs.margin.right, &cs.margin.bottom, &cs.margin.left };
            for (int k = 0; k < 4; ++k)
            {
                it.autoMargin[k] = mg[k]->isAuto();
                it.margin[k] = mg[k]->resolve(innerW, 0.0f);
            }
            const Box4 cb = resolveBox(cs, innerW);
            it.pb[0] = cb.pbX();
            it.pb[1] = cb.pbY();
            it.size[0] = cs.width.resolve(innerW, kNaN);
            it.size[1] = cs.height.resolve(cbHForItems, kNaN);
            it.minS[0] = cs.minWidth.isAuto() ? kNaN : minOf(cs.minWidth, innerW);
            it.minS[1] = cs.minHeight.isAuto() ? kNaN : minOf(cs.minHeight, cbHForItems);
            it.maxS[0] = maxOf(cs.maxWidth, innerW);
            it.maxS[1] = maxOf(cs.maxHeight, cbHForItems);
            it.aspect = cs.aspectRatio;
            if (it.aspect > 0.0f)
            {
                if (!known(it.size[0]) && known(it.size[1]))
                    it.size[0] = it.size[1] * it.aspect;
                else if (!known(it.size[1]) && known(it.size[0]))
                    it.size[1] = it.size[0] / it.aspect;
            }
            it.crossAuto = (row ? cs.height : cs.width).isAuto();
            it.grow = maxf(0.0f, cs.flexGrow);
            it.shrink = maxf(0.0f, cs.flexShrink);
            FlexAlign al = cs.alignSelf == FlexAlign::autoAlign ? s.alignItems : cs.alignSelf;
            if (al != FlexAlign::end && al != FlexAlign::center && al != FlexAlign::stretch)
                al = FlexAlign::start;
            it.align = al;
            it.scroll = isScrollContainer(cs);
            items_.push_back(it);
        }
        const uint32_t end = static_cast<uint32_t>(items_.size());

        // Margins in logical directions: main-start is the physical end under a reverse direction, cross-start under
        // wrap-reverse. Positions are computed logically and mirrored when the items are placed.
        auto physM = [](const Item& it, int axis, bool atEnd) { return axis == 0 ? it.margin[atEnd ? 1 : 3] : it.margin[atEnd ? 2 : 0]; };
        auto physA = [](const Item& it, int axis, bool atEnd) { return axis == 0 ? it.autoMargin[atEnd ? 1 : 3] : it.autoMargin[atEnd ? 2 : 0]; };
        auto mainStart = [&](const Item& it) { return physM(it, m, reverse); };
        auto mainEnd = [&](const Item& it) { return physM(it, m, !reverse); };
        auto mainAutoS = [&](const Item& it) { return physA(it, m, reverse); };
        auto mainAutoE = [&](const Item& it) { return physA(it, m, !reverse); };
        auto crossStartM = [&](const Item& it) { return physM(it, c, wrapReverse); };
        auto crossEndM = [&](const Item& it) { return physM(it, c, !wrapReverse); };
        auto crossAutoS = [&](const Item& it) { return physA(it, c, wrapReverse); };
        auto crossAutoE = [&](const Item& it) { return physA(it, c, !wrapReverse); };
        auto stretches = [&](const Item& it)
        {
            return it.align == FlexAlign::stretch && it.crossAuto && !crossAutoS(it) && !crossAutoE(it);
        };
        auto minCross = [&](const Item& it) { return known(it.minS[c]) ? it.minS[c] : 0.0f; };
        auto clampCross = [&](const Item& it, float v) { return maxf(clampSize(v, minCross(it), it.maxS[c]), it.pb[c]); };

        const float innerCrossKnown = row ? innerH : innerW;     // NaN for a row with an undecided height
        const float innerCrossDef = row ? cbHForItems : innerW;  // definite (for stretched sizes counting as definite)
        const float innerMainDef = row ? innerW : cbHForItems;

        // ---- 9.2.3: flex base size and hypothetical main size ---------------------------------------------------------
        for (uint32_t i = base; i < end; ++i)
        {
            Item it = items_[i];
            const LayoutProps& cs = nodes_[it.node].style;
            // A definite cross size for this item: its own, or a stretch of a definite single line.
            float crossDef = known(it.size[c]) ? clampCross(it, it.size[c]) : kNaN;
            if (!known(crossDef) && !wrap && stretches(it) && known(innerCrossDef))
                crossDef = maxf(clampSize(innerCrossDef - crossStartM(it) - crossEndM(it), minCross(it), it.maxS[c]),
                                it.pb[c]);
            // Columns: the width before flexing (stretched, fixed, or fit-content in the line).
            if (!row)
            {
                if (known(crossDef))
                    it.crossPre = crossDef;
                else if (const float cw = columnWrapWidth(it.node); known(cw) && !known(it.size[0]))
                    it.crossPre = clampCross(it, cw);
                else
                {
                    Req q;
                    q.availW = maxf(0.0f, innerW - it.margin[1] - it.margin[3]);
                    q.cbW = innerW;
                    q.cbH = cbHForItems;
                    it.crossPre = layoutNode(it.node, q).w;
                }
            }
            auto contentMain = [&](bool maxContent) -> float
            {
                if (row)
                    return intrinsicWidth(it.node, maxContent);
                Req q;
                q.contentH = true;
                q.knownW = it.crossPre;
                q.availW = it.crossPre;
                q.cbW = innerW;
                q.cbH = cbHForItems;
                return layoutNode(it.node, q).h;
            };
            auto transferred = [&](float cross) { return row ? cross * it.aspect : cross / it.aspect; };

            float basis = cs.flexBasis.isAuto() ? kNaN : cs.flexBasis.resolve(innerMainDef, kNaN);
            if (known(basis))
                basis = maxf(basis, it.pb[m]);
            if (!known(basis) && cs.flexBasis.isAuto())       // a percentage of an indefinite size is content
                basis = it.size[m];
            it.basisDefinite = known(basis);
            if (!known(basis) && it.aspect > 0.0f && known(crossDef))
                basis = transferred(crossDef);
            if (!known(basis))
                basis = contentMain(true);
            it.basis = basis;

            // 4.5: the automatic minimum size in the main axis.
            float minMain = it.minS[m];
            if (!known(minMain))
            {
                if (it.scroll)
                    minMain = 0.0f;
                else
                {
                    float content = (it.aspect > 0.0f && known(crossDef)) ? transferred(crossDef) : contentMain(false);
                    content = minf(content, it.maxS[m]);
                    minMain = known(it.size[m]) ? minf(it.size[m], content) : content;
                }
            }
            it.minMain = maxf(minMain, it.pb[m]);
            it.maxMain = it.maxS[m];
            it.hypMain = clampSize(basis, it.minMain, it.maxMain);
            items_[i] = it;
        }

        // ---- 9.3: lines -------------------------------------------------------------------------------------------
        float lineLimit = row ? innerW : innerH;
        if (!known(lineLimit))
            lineLimit = maxH < kInf ? maxf(0.0f, maxH - pbY) : kInf;
        const uint32_t lineBase = static_cast<uint32_t>(lines_.size());
        {
            uint32_t i = base;
            while (i < end || (i == base && lines_.size() == lineBase))
            {
                Line ln{ i, i, 0.0f, 0.0f };
                float used = 0.0f;
                while (i < end)
                {
                    const Item& it = items_[i];
                    const float outer = it.hypMain + mainStart(it) + mainEnd(it);
                    const float next = used + (i > ln.begin ? gapMain : 0.0f) + outer;
                    if (wrap && i > ln.begin && next > lineLimit)
                        break;
                    used = next;
                    ++i;
                }
                ln.end = i;
                lines_.push_back(ln);
                if (i == end)
                    break;
            }
        }
        const uint32_t lineEnd = static_cast<uint32_t>(lines_.size());
        const uint32_t lineCount = lineEnd - lineBase;

        // ---- 9.2.4: the main size when it is the content's (a column with an auto height) -----------------------------
        if (!row && !known(innerH))
        {
            float content = 0.0f;
            for (uint32_t l = lineBase; l < lineEnd; ++l)
            {
                float used = 0.0f;
                for (uint32_t i = lines_[l].begin; i < lines_[l].end; ++i)
                {
                    const Item& it = items_[i];
                    used += it.hypMain + mainStart(it) + mainEnd(it) + (i > lines_[l].begin ? gapMain : 0.0f);
                }
                content = maxf(content, used);
            }
            H = sizePx(maxf(clampSize(content + pbY, minH, maxH), pbY));
            innerH = maxf(0.0f, H - pbY);
        }
        const float innerMain = row ? innerW : innerH;

        // ---- 9.7: resolve the flexible lengths, line by line --------------------------------------------------------
        for (uint32_t l = lineBase; l < lineEnd; ++l)
        {
            const uint32_t b0 = lines_[l].begin, b1 = lines_[l].end;
            const float gaps = b1 > b0 ? gapMain * static_cast<float>(b1 - b0 - 1) : 0.0f;
            float sumHyp = gaps;
            for (uint32_t i = b0; i < b1; ++i)
                sumHyp += items_[i].hypMain + mainStart(items_[i]) + mainEnd(items_[i]);
            const bool growing = sumHyp < innerMain;
            for (uint32_t i = b0; i < b1; ++i)
            {
                Item& it = items_[i];
                it.target = it.hypMain;
                const float factor = growing ? it.grow : it.shrink;
                it.frozen = factor == 0.0f || (growing && it.basis > it.hypMain) || (!growing && it.basis < it.hypMain);
            }
            auto freeSpace = [&]()
            {
                float used = gaps;
                for (uint32_t i = b0; i < b1; ++i)
                {
                    const Item& it = items_[i];
                    used += (it.frozen ? it.target : it.basis) + mainStart(it) + mainEnd(it);
                }
                return innerMain - used;
            };
            const float initialFree = freeSpace();
            // CSS's loop freezes at least one item per round; with finite numbers (add() sanitises them) it ends in
            // at most (items + 1) rounds. The bound and the non-finite check make that hold whatever happens.
            const uint32_t maxRounds = (b1 - b0) + 2;
            for (uint32_t round = 0;; ++round)
            {
                if (round >= maxRounds || !std::isfinite(initialFree))
                {
                    for (uint32_t i = b0; i < b1; ++i)
                        if (!items_[i].frozen)
                        {
                            items_[i].target = std::isfinite(items_[i].target) ? items_[i].target : items_[i].hypMain;
                            items_[i].frozen = true;
                        }
                    break;
                }
                bool anyOpen = false;
                for (uint32_t i = b0; i < b1; ++i)
                    anyOpen = anyOpen || !items_[i].frozen;
                if (!anyOpen)
                    break;
                float remaining = freeSpace();
                float sumFactors = 0.0f;
                for (uint32_t i = b0; i < b1; ++i)
                    if (!items_[i].frozen)
                        sumFactors += growing ? items_[i].grow : items_[i].shrink;
                if (sumFactors < 1.0f)
                {
                    const float x = initialFree * sumFactors;
                    if (std::fabs(x) < std::fabs(remaining))
                        remaining = x;
                }
                if (growing)
                {
                    for (uint32_t i = b0; i < b1; ++i)
                    {
                        Item& it = items_[i];
                        if (!it.frozen)
                            it.target = sumFactors > 0.0f ? it.basis + remaining * (it.grow / sumFactors) : it.basis;
                    }
                }
                else
                {
                    float sumScaled = 0.0f;
                    for (uint32_t i = b0; i < b1; ++i)
                        if (!items_[i].frozen)
                            sumScaled += items_[i].shrink * (items_[i].basis - items_[i].pb[m]);
                    for (uint32_t i = b0; i < b1; ++i)
                    {
                        Item& it = items_[i];
                        if (it.frozen)
                            continue;
                        const float scaled = it.shrink * (it.basis - it.pb[m]);
                        it.target = sumScaled > 0.0f ? it.basis + remaining * (scaled / sumScaled) : it.basis;
                    }
                }
                float total = 0.0f;
                for (uint32_t i = b0; i < b1; ++i)
                {
                    Item& it = items_[i];
                    if (it.frozen)
                        continue;
                    if (!std::isfinite(it.target))
                        it.target = it.hypMain;
                    const float clamped = clampSize(it.target, it.minMain, it.maxMain);
                    it.violation = clamped - it.target;
                    it.target = clamped;
                    total += it.violation;
                }
                if (!std::isfinite(total))
                    total = 0.0f;                    // freezes every open item: their targets are finite
                for (uint32_t i = b0; i < b1; ++i)
                {
                    Item& it = items_[i];
                    if (it.frozen)
                        continue;
                    if (total == 0.0f || (total > 0.0f && it.violation > 0.0f) || (total < 0.0f && it.violation < 0.0f))
                        it.frozen = true;
                }
            }
        }

        // ---- 9.4: hypothetical cross sizes ---------------------------------------------------------------------------
        for (uint32_t i = base; i < end; ++i)
        {
            float hc;
            const Item snapshot = items_[i];
            if (!row)
                hc = snapshot.crossPre;
            else if (known(snapshot.size[1]))
                hc = maxf(clampSize(snapshot.size[1], known(snapshot.minS[1]) ? snapshot.minS[1] : 0.0f,
                                    snapshot.maxS[1]), snapshot.pb[1]);
            else
            {
                Req q;
                q.knownW = snapshot.target;
                q.availW = snapshot.target;
                q.cbW = innerW;
                q.cbH = cbHForItems;
                hc = layoutNode(snapshot.node, q).h;
            }
            items_[i].hypCross = hc;
        }

        // ---- 9.4 step 8: line cross sizes ----------------------------------------------------------------------------
        const float crossMinC = row ? maxf(0.0f, minH - pbY) : maxf(0.0f, minW - pbX);
        const float crossMaxC = row ? maxH - pbY : maxW - pbX;
        for (uint32_t l = lineBase; l < lineEnd; ++l)
        {
            Line& ln = lines_[l];
            if (!wrap && known(innerCrossKnown))
                ln.cross = innerCrossKnown;
            else
            {
                float mx = 0.0f;
                for (uint32_t i = ln.begin; i < ln.end; ++i)
                {
                    const Item& it = items_[i];
                    mx = maxf(mx, it.hypCross + crossStartM(it) + crossEndM(it));
                }
                ln.cross = !wrap ? clampSize(mx, crossMinC, crossMaxC) : mx;
            }
        }

        // The container's cross size when it is the content's (a row with an auto height).
        float innerCross = innerCrossKnown;
        if (!known(innerCross))
        {
            float sum = 0.0f;
            for (uint32_t l = lineBase; l < lineEnd; ++l)
                sum += lines_[l].cross + (l > lineBase ? gapCross : 0.0f);
            H = sizePx(maxf(clampSize(sum + pbY, minH, maxH), pbY));
            innerH = maxf(0.0f, H - pbY);
            innerCross = innerH;
        }

        // ---- 9.4 step 9 and 9.6: align-content ----------------------------------------------------------------------
        {
            float sum = 0.0f;
            for (uint32_t l = lineBase; l < lineEnd; ++l)
                sum += lines_[l].cross + (l > lineBase ? gapCross : 0.0f);
            float freeC = innerCross - sum;
            float lead = 0.0f, between = 0.0f;
            if (wrap)
            {
                const float L = static_cast<float>(lineCount);
                switch (s.alignContent)
                {
                    case FlexAlign::stretch:
                        if (freeC > 0.0f)
                            for (uint32_t l = lineBase; l < lineEnd; ++l)
                                lines_[l].cross += freeC / L;
                        break;
                    case FlexAlign::end: lead = freeC; break;
                    case FlexAlign::center: lead = freeC / 2.0f; break;
                    case FlexAlign::spaceBetween:
                        if (freeC > 0.0f && lineCount > 1) between = freeC / (L - 1.0f);
                        break;
                    // space-around/evenly fall back to `safe center`: overflowing, the lines start at the
                    // physical start (top/left), which is the logical end under wrap-reverse.
                    case FlexAlign::spaceAround:
                        if (freeC > 0.0f) { between = freeC / L; lead = between / 2.0f; }
                        else lead = wrapReverse ? freeC : 0.0f;
                        break;
                    case FlexAlign::spaceEvenly:
                        if (freeC > 0.0f) { between = freeC / (L + 1.0f); lead = between; }
                        else lead = wrapReverse ? freeC : 0.0f;
                        break;
                    default: break;
                }
            }
            float pos = lead;
            for (uint32_t l = lineBase; l < lineEnd; ++l)
            {
                lines_[l].offset = pos;
                pos += lines_[l].cross + gapCross + between;
            }
        }

        // ---- 9.4 step 11, 9.5, 9.6: used cross sizes, main and cross alignment ----------------------------------------
        for (uint32_t l = lineBase; l < lineEnd; ++l)
        {
            const Line ln = lines_[l];
            const uint32_t k = ln.end - ln.begin;
            float used = k > 0 ? gapMain * static_cast<float>(k - 1) : 0.0f;
            int autos = 0;
            for (uint32_t i = ln.begin; i < ln.end; ++i)
            {
                Item& it = items_[i];
                used += it.target + mainStart(it) + mainEnd(it);
                autos += (mainAutoS(it) ? 1 : 0) + (mainAutoE(it) ? 1 : 0);
            }
            float freeM = innerMain - used;
            const float perAuto = (autos > 0 && freeM > 0.0f) ? freeM / static_cast<float>(autos) : 0.0f;
            if (autos > 0 && freeM > 0.0f)
                freeM = 0.0f;
            float lead = 0.0f, between = 0.0f;
            const float K = static_cast<float>(k);
            switch (s.justifyContent)
            {
                case FlexAlign::end: lead = freeM; break;
                case FlexAlign::center: lead = freeM / 2.0f; break;
                case FlexAlign::spaceBetween:
                    if (freeM > 0.0f && k > 1) between = freeM / (K - 1.0f);
                    break;
                case FlexAlign::spaceAround:          // safe center, as align-content's
                    if (freeM > 0.0f) { between = freeM / K; lead = between / 2.0f; }
                    else lead = reverse ? freeM : 0.0f;
                    break;
                case FlexAlign::spaceEvenly:
                    if (freeM > 0.0f) { between = freeM / (K + 1.0f); lead = between; }
                    else lead = reverse ? freeM : 0.0f;
                    break;
                default: break;
            }
            float pos = lead;
            for (uint32_t i = ln.begin; i < ln.end; ++i)
            {
                Item& it = items_[i];
                const float ms = mainAutoS(it) ? perAuto : mainStart(it), me = mainAutoE(it) ? perAuto : mainEnd(it);
                it.mStart = ms;
                it.mEnd = me;
                pos += ms;
                it.mainPos = pos;
                pos += it.target + me + gapMain + between;

                // used cross size
                if (stretches(it))
                    it.cross = maxf(clampSize(ln.cross - crossStartM(it) - crossEndM(it), minCross(it), it.maxS[c]),
                                    it.pb[c]);
                else
                    it.cross = it.hypCross;

                float cs = crossStartM(it), ce = crossEndM(it);
                const bool caS = crossAutoS(it), caE = crossAutoE(it);
                const float freeC = ln.cross - (it.cross + cs + ce);
                float off;
                if (caS || caE)
                {
                    if (freeC > 0.0f)
                    {
                        if (caS && caE) { cs = freeC / 2.0f; ce = freeC / 2.0f; }
                        else if (caS) cs = freeC;
                        else ce = freeC;
                    }
                    off = 0.0f;
                }
                else
                {
                    switch (it.align)
                    {
                        case FlexAlign::end: off = freeC; break;
                        case FlexAlign::center: off = freeC / 2.0f; break;
                        default: off = 0.0f; break;
                    }
                }
                it.cStart = cs;
                it.cEnd = ce;
                it.crossPos = ln.offset + off + cs;
            }
        }

        // ---- the container's final size, and the items' places -------------------------------------------------------
        const float finalH = H;
        if (r.perform)
        {
            const float innerMainF = row ? innerW : innerH;
            const float innerCrossF = row ? innerH : innerW;
            const float startX = b.pad[3] + b.bor[3], startY = b.pad[0] + b.bor[0];
            for (uint32_t i = base; i < end; ++i)
            {
                const Item it = items_[i];
                const float mainSize = it.target, crossSize = it.cross;
                float pm = it.mainPos, pc = it.crossPos;
                if (reverse)
                    pm = innerMainF - pm - mainSize;
                if (wrapReverse)
                    pc = innerCrossF - pc - crossSize;
                const float x = (row ? pm : pc) + startX, y = (row ? pc : pm) + startY;
                const float w = row ? mainSize : crossSize, h = row ? crossSize : mainSize;
                Req q;
                q.knownW = w;
                q.knownH = h;
                q.availW = w;
                q.cbW = innerW;
                q.cbH = hDef ? innerH : kNaN;
                q.perform = true;
                // Is the height definite for the item's own children (9.8, as Chromium has it)? Its height property
                // if that is what it got; in a row, a stretched height (9.4 step 11); in a column,
                // the flexed height when the container's height is definite or the flex base size was (a definite
                // flex-basis, or a definite height under flex-basis: auto), not content.
                if (row)
                    q.hDefinite = known(it.size[1]) || stretches(it);
                else
                    q.hDefinite = hDef || it.basisDefinite;
                layoutNode(it.node, q);
                LayoutBox& bx = nodes_[it.node].box;
                const LayoutProps& cs = nodes_[it.node].style;
                float dx = 0.0f, dy = 0.0f;
                if (!cs.inset.left.isAuto()) dx = cs.inset.left.resolve(innerW, 0.0f);
                else if (!cs.inset.right.isAuto()) dx = -cs.inset.right.resolve(innerW, 0.0f);
                const float cbh = hDef ? innerH : kNaN;
                if (!cs.inset.top.isAuto()) dy = cs.inset.top.resolve(cbh, 0.0f);
                else if (!cs.inset.bottom.isAuto()) dy = -cs.inset.bottom.resolve(cbh, 0.0f);
                bx.rect = { x + dx, y + dy, w, h };
                // physical margins as used
                float mm[4];
                const float mS = reverse ? it.mEnd : it.mStart, mE = reverse ? it.mStart : it.mEnd;
                const float cS = wrapReverse ? it.cEnd : it.cStart, cE = wrapReverse ? it.cStart : it.cEnd;
                if (row) { mm[3] = mS; mm[1] = mE; mm[0] = cS; mm[2] = cE; }
                else     { mm[0] = mS; mm[2] = mE; mm[3] = cS; mm[1] = cE; }
                bx.margin = { mm[0], mm[1], mm[2], mm[3] };
            }

            LayoutBox& self = nodes_[n].box;
            self.border = { b.bor[0], b.bor[1], b.bor[2], b.bor[3] };
            self.padding = { b.pad[0], b.pad[1], b.pad[2], b.pad[3] };
            self.rect.w = W;
            self.rect.h = finalH;

            // absolute children
            for (NodeId ch = nodes_[n].firstChild; ch != kNoNode; ch = nodes_[ch].next)
            {
                const LayoutProps& cs = nodes_[ch].style;
                if (cs.display != Display::none && cs.position == Position::absolute)
                    layoutAbsolute(n, ch, W, finalH);
            }
        }

        items_.resize(base);
        lines_.resize(lineBase);
        return { W, finalH };
    }

    // ---- absolute children ---------------------------------------------------------------------------------------------

    void LayoutTree::layoutAbsolute(NodeId parent, NodeId child, float W, float H)
    {
        const LayoutProps& ps = nodes_[parent].style;
        const LayoutProps& s = nodes_[child].style;
        const LayoutBox& pb = nodes_[parent].box;
        const float bl = pb.border.left, bt = pb.border.top, br = pb.border.right, bb = pb.border.bottom;
        const float cbW = maxf(0.0f, W - bl - br), cbH = maxf(0.0f, H - bt - bb);

        float mg[4];
        bool am[4];
        const Length* ml[4] = { &s.margin.top, &s.margin.right, &s.margin.bottom, &s.margin.left };
        for (int k = 0; k < 4; ++k)
        {
            am[k] = ml[k]->isAuto();
            mg[k] = ml[k]->resolve(cbW, 0.0f);
        }
        const float left = s.inset.left.resolve(cbW, kNaN), right = s.inset.right.resolve(cbW, kNaN);
        const float top = s.inset.top.resolve(cbH, kNaN), bottom = s.inset.bottom.resolve(cbH, kNaN);
        const Box4 b = resolveBox(s, cbW);
        const float minW = minOf(s.minWidth, cbW), maxW = maxOf(s.maxWidth, cbW);
        const float minH = minOf(s.minHeight, cbH), maxH = maxOf(s.maxHeight, cbH);

        float h = s.height.resolve(cbH, kNaN);
        if (known(h))
            h = maxf(clampSize(h, minH, maxH), b.pbY());
        float w = s.width.resolve(cbW, kNaN);
        if (!known(w) && known(left) && known(right))
            w = cbW - left - right - mg[1] - mg[3];
        else if (!known(w) && known(h) && s.aspectRatio > 0.0f)
            w = h * s.aspectRatio;
        if (!known(w))
        {
            const float avail = maxf(0.0f, cbW - (known(left) ? left : 0.0f) - (known(right) ? right : 0.0f)
                                     - mg[1] - mg[3]);
            w = minf(maxf(avail, intrinsicWidth(child, false)), intrinsicWidth(child, true));
        }
        w = maxf(clampSize(w, minW, maxW), b.pbX());
        if (!known(h))
        {
            if (known(top) && known(bottom))
                h = cbH - top - bottom - mg[0] - mg[2];
            else if (s.aspectRatio > 0.0f)
                h = w / s.aspectRatio;
            else
            {
                Req q;
                q.knownW = w;
                q.availW = w;
                q.cbW = cbW;
                q.cbH = cbH;
                h = layoutNode(child, q).h;
            }
            h = maxf(clampSize(h, minH, maxH), b.pbY());
        }
        w = sizePx(w);
        h = sizePx(h);

        // auto margins between two insets share the free space
        if (known(left) && known(right) && (am[1] || am[3]))
        {
            const float free = cbW - left - right - w - mg[1] - mg[3];
            if (am[1] && am[3]) { mg[3] = maxf(0.0f, free / 2.0f); mg[1] = free - mg[3]; }
            else if (am[3]) mg[3] = free;
            else mg[1] = free;
        }
        if (known(top) && known(bottom) && (am[0] || am[2]))
        {
            const float free = cbH - top - bottom - h - mg[0] - mg[2];
            if (am[0] && am[2]) { mg[0] = maxf(0.0f, free / 2.0f); mg[2] = free - mg[0]; }
            else if (am[0]) mg[0] = free;
            else mg[2] = free;
        }

        // static position: as the flex container's sole item (CSS Flexbox 4.1)
        const bool row = isRow(ps.flexDirection), reverse = isReverse(ps.flexDirection);
        const bool wrapReverse = ps.flexWrap == FlexWrap::wrapReverse;
        const float cX = pb.padding.left + bl, cY = pb.padding.top + bt;
        const float cW = maxf(0.0f, W - pb.padding.left - pb.padding.right - bl - br);
        const float cH = maxf(0.0f, H - pb.padding.top - pb.padding.bottom - bt - bb);
        auto place = [](FlexAlign a, bool flip, float free) -> float
        {
            float f;
            switch (a)
            {
                case FlexAlign::end: f = free; break;
                case FlexAlign::center: case FlexAlign::spaceAround: case FlexAlign::spaceEvenly: f = free / 2.0f; break;
                default: f = 0.0f; break;
            }
            return flip ? free - f : f;
        };
        FlexAlign self = s.alignSelf == FlexAlign::autoAlign ? ps.alignItems : s.alignSelf;
        const float freeX = cW - w - mg[1] - mg[3], freeY = cH - h - mg[0] - mg[2];
        const float staticX = cX + mg[3] + (row ? place(ps.justifyContent, reverse, freeX) : place(self, wrapReverse, freeX));
        const float staticY = cY + mg[0] + (row ? place(self, wrapReverse, freeY) : place(ps.justifyContent, reverse, freeY));

        float x, y;
        if (known(left)) x = bl + left + mg[3];
        else if (known(right)) x = bl + cbW - right - mg[1] - w;
        else x = staticX;
        if (known(top)) y = bt + top + mg[0];
        else if (known(bottom)) y = bt + cbH - bottom - mg[2] - h;
        else y = staticY;

        Req q;
        q.knownW = w;
        q.knownH = h;
        q.availW = w;
        q.cbW = cbW;
        q.cbH = cbH;
        q.hDefinite = true;
        q.perform = true;
        layoutNode(child, q);
        LayoutBox& bx = nodes_[child].box;
        bx.rect = { x, y, w, h };
        bx.margin = { mg[0], mg[1], mg[2], mg[3] };
    }

    // ---- compute ------------------------------------------------------------------------------------------------------

    void LayoutTree::compute(float availW, float availH, float pixelScale)
    {
        availW = sizePx(availW);                    // NaN, negative: 0; +inf and beyond kMaxLayoutPx: kMaxLayoutPx
        availH = sizePx(availH);
        if (!std::isfinite(pixelScale) || pixelScale <= 0.0f)
            pixelScale = 0.0f;
        else if (pixelScale > kMaxPixelScale)
            pixelScale = kMaxPixelScale;
        ++generation_;
        if (generation_ == 0)
            ++generation_;
        measureCalls_ = 0;
        for (Node& nd : nodes_)
            nd.box = LayoutBox{};
        if (nodes_.empty())
            return;
        const NodeId root = 0;
        const LayoutProps& s = nodes_[root].style;  // nodes_ is not resized during compute(): references hold
        if (s.display == Display::none)
        {
            hideSubtree(root);
            return;
        }
        float mg[4];
        bool am[4];
        const Length* ml[4] = { &s.margin.top, &s.margin.right, &s.margin.bottom, &s.margin.left };
        for (int k = 0; k < 4; ++k)
        {
            am[k] = ml[k]->isAuto();
            mg[k] = ml[k]->resolve(availW, 0.0f);
        }
        const Box4 b = resolveBox(s, availW);
        Req q;
        q.cbW = availW;
        q.cbH = availH;
        q.availW = maxf(0.0f, availW - mg[1] - mg[3]);
        q.perform = true;
        if (s.width.isAuto() && !(s.aspectRatio > 0.0f && !s.height.isAuto()))
            q.knownW = maxf(clampSize(q.availW, minOf(s.minWidth, availW), maxOf(s.maxWidth, availW)), b.pbX());
        const Size sz = layoutNode(root, q);
        if (am[1] || am[3])
        {
            const float free = availW - sz.w - mg[1] - mg[3];
            if (free > 0.0f)
            {
                if (am[1] && am[3]) mg[3] = free / 2.0f;
                else if (am[3]) mg[3] = free;
            }
        }
        float dx = 0.0f, dy = 0.0f;
        if (!s.inset.left.isAuto()) dx = s.inset.left.resolve(availW, 0.0f);
        else if (!s.inset.right.isAuto()) dx = -s.inset.right.resolve(availW, 0.0f);
        if (!s.inset.top.isAuto()) dy = s.inset.top.resolve(availH, 0.0f);
        else if (!s.inset.bottom.isAuto()) dy = -s.inset.bottom.resolve(availH, 0.0f);
        LayoutBox& bx = nodes_[root].box;
        bx.rect = { mg[3] + dx, mg[0] + dy, sz.w, sz.h };
        bx.margin = { mg[0], mg[1], mg[2], mg[3] };
        finish(root, 0.0f, 0.0f, pixelScale, 0.0f, 0.0f);
    }

    namespace
    {
        inline float snap(float v, float scale) noexcept { return std::round(v * scale) / scale; }
    }

    // Absolute rectangles, the padding and content rectangles, pixel snapping and scroll extents, top-down then up.
    void LayoutTree::finish(NodeId n, float parentAbsX, float parentAbsY, float scale, float parentSnapX,
                            float parentSnapY)
    {
        LayoutBox& b = nodes_[n].box;
        b.displayed = true;
        const float ax = parentAbsX + b.rect.x, ay = parentAbsY + b.rect.y;   // unsnapped absolute origin
        const float w = b.rect.w, h = b.rect.h;
        if (scale > 0.0f)
        {
            const float L = snap(ax, scale), T = snap(ay, scale);
            const float R = snap(ax + w, scale), B = snap(ay + h, scale);
            auto inner = [&](float l, float t, float r, float bo)
            {
                const float il = snap(ax + l, scale), it = snap(ay + t, scale);
                const float ir = snap(ax + w - r, scale), ib = snap(ay + h - bo, scale);
                return Rect{ il - L, it - T, maxf(0.0f, ir - il), maxf(0.0f, ib - it) };
            };
            b.absRect = { L, T, R - L, B - T };
            b.rect = { L - parentSnapX, T - parentSnapY, R - L, B - T };
            b.paddingRect = inner(b.border.left, b.border.top, b.border.right, b.border.bottom);
            b.contentRect = inner(b.border.left + b.padding.left, b.border.top + b.padding.top,
                                  b.border.right + b.padding.right, b.border.bottom + b.padding.bottom);
        }
        else
        {
            b.absRect = { ax, ay, w, h };
            b.paddingRect = { b.border.left, b.border.top, maxf(0.0f, w - b.border.left - b.border.right),
                              maxf(0.0f, h - b.border.top - b.border.bottom) };
            b.contentRect = { b.border.left + b.padding.left, b.border.top + b.padding.top,
                              maxf(0.0f, w - b.border.left - b.border.right - b.padding.left - b.padding.right),
                              maxf(0.0f, h - b.border.top - b.border.bottom - b.padding.top - b.padding.bottom) };
        }
        const float sx = nodes_[n].box.absRect.x, sy = nodes_[n].box.absRect.y;
        for (NodeId c = nodes_[n].firstChild; c != kNoNode; c = nodes_[c].next)
            if (nodes_[c].style.display != Display::none)
                finish(c, ax, ay, scale, sx, sy);
        computeScroll(n);
        // Nothing beyond ±kMaxLayoutPx, nothing non-finite leaves the engine (the children were clamped already;
        // computeScroll read their clamped boxes).
        LayoutBox& o = nodes_[n].box;
        clampRect(o.rect);
        clampRect(o.absRect);
        clampRect(o.paddingRect);
        clampRect(o.contentRect);
        clampEdges(o.margin, false);
        clampEdges(o.border, true);
        clampEdges(o.padding, true);
        o.scrollSize.w = sizePx(o.scrollSize.w);
        o.scrollSize.h = sizePx(o.scrollSize.h);
        nodes_[n].visW = finitePx(nodes_[n].visW);
        nodes_[n].visH = finitePx(nodes_[n].visH);
    }

    void LayoutTree::computeScroll(NodeId n)
    {
        Node& node = nodes_[n];
        LayoutBox& b = node.box;
        const float padW = b.paddingRect.w, padH = b.paddingRect.h;
        float ew = padW, eh = padH;
        // visible overflow of the node itself, from its own border-box origin (for its parent's scroll extent)
        float vw = b.rect.w, vh = b.rect.h;
        const bool clips = isScrollContainer(node.style);
        for (NodeId c = node.firstChild; c != kNoNode; c = nodes_[c].next)
        {
            const Node& cn = nodes_[c];
            if (!cn.box.displayed)
                continue;
            const LayoutBox& cb = cn.box;
            const float x = cb.rect.x - b.paddingRect.x, y = cb.rect.y - b.paddingRect.y;
            float rx, ry;
            if (cn.style.position == Position::absolute)
            {
                rx = x + cb.rect.w;
                ry = y + cb.rect.h;
            }
            else
            {
                rx = x + cb.rect.w + cb.margin.right + b.padding.right;
                ry = y + cb.rect.h + cb.margin.bottom + b.padding.bottom;
            }
            ew = maxf(ew, maxf(rx, x + cn.visW));
            eh = maxf(eh, maxf(ry, y + cn.visH));
            if (!clips)
            {
                vw = maxf(vw, cb.rect.x + cn.visW);
                vh = maxf(vh, cb.rect.y + cn.visH);
            }
        }
        b.scrollSize = { ew, eh };
        node.visW = vw;
        node.visH = vh;
    }
}

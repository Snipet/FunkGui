#pragma once

// funkgui::ui's flexbox layout engine (v0.29.0): CSS Flexible Box Layout Level 1 over a tree the caller fills, with
// `box-sizing: border-box` always and no dependency. Chromium is the oracle (fg.ui.layout compares ≥ 150 trees with its
// getBoundingClientRect, tools/ui/layout-oracle.cjs).
//
// Use
//   LayoutTree t;                       // keep it: storage is reused, so a rebuild of the same shape allocates nothing
//   t.clear();
//   NodeId root = t.add(kNoNode, rootStyle);
//   NodeId a = t.add(root, styleA);     // children in document order
//   t.setMeasure(a, &measureText, &myText);
//   t.compute(800, 600);                // or compute(800, 600, 2.0f) to snap edges to a 2× pixel grid
//   const LayoutBox& b = t.box(a);
// The tree reads only the layout properties of each Style (Style::layout); add() copies them, so the Style need not
// outlive the call. NodeIds are dense, in add() order, from 0; the first node added is the root.
//
// What it does, CSS's way (a deviation says so)
// - Every node is a flex container (Style.h: no block); a node with no children is a leaf, sized by its measure
//   function (if any) plus padding and border. The root is a block-level box in the available space: width auto fills
//   it (less the root's margins), height auto is its content height; percentages of the root resolve against the
//   available space. Inline size first: a node's width is always known before its children are laid out (from its
//   width property, its parent's flex/stretch, or fit-content: min(max-content, max(min-content, available))), its
//   height comes from its content unless set.
// - Main/cross axes for row/column and their reverses; flex-basis (auto → width/height → content, a percentage of
//   an indefinite size is content); grow/shrink with min/max clamping and CSS's freeze loop (shrink scaled by the
//   inner base size); flex-wrap with lines, wrap-reverse and align-content; justify-content (start, center, end,
//   space-between/around/evenly; on negative free space between falls back to start and around/evenly to `safe
//   center`, i.e. the physical left/top, as Chromium; the same for align-content); align-items/align-self
//   (start, center, end, stretch); gaps; margins, auto margins absorbing free space before justify-content; padding
//   and border; percentages against the containing block's content box (margins and paddings against its width,
//   heights against a definite height only; definite as Chromium has 9.8: a fixed height, a stretched height in a row,
//   a column item's flexed height when the column's height is definite or the item's flex basis was); aspect-ratio
//   (of the border box, from a definite width or height, and into the flex base size and the automatic minimum; min
//   and max sizes are not transferred through it); position: absolute (out of flow, inset against the parent's padding
//   box, sized by both insets when given, else by content; with no inset its static position follows the parent's
//   justify-content and align-items, as CSS); position: relative's insets offset the box visually; display: none
//   (the node and its subtree get an empty box and `displayed == false`).
// - min-width/min-height: auto is CSS's automatic minimum size for flex items in the main axis (the content size
//   suggestion: the min-content size, capped by the specified size and the max size; 0 for a scroll container, i.e. an
//   overflow other than visible on either axis), and 0 in the cross axis. A text leaf in a shrinking row therefore
//   stops at its longest word, as in a browser.
// - Intrinsic widths (what fit-content and the automatic minimum need), as Chromium computes them: a row's max- or
//   min-content width is the sum of its items' contributions plus gaps (a wrapping row's min-content width is the
//   largest contribution); an item's contribution (9.9.3) is its px width, else its own content width, capped by a px
//   flex-basis if it cannot grow and raised to it if it cannot shrink, clamped by its min/max width (an auto min is
//   the automatic minimum), plus margins. A column's is its largest item's width (px width, else content width,
//   clamped, plus margins), except that a column wrapping at a px height or max-height is as wide as its columns.
//   A percentage width counts as auto there (it has nothing to resolve against yet).
// - overflow: hidden/scroll changes nothing but the automatic minimum (above): the content is laid out as with
//   visible, may overflow, and the node reports the extent in `scrollSize`.
// - Not implemented: baseline alignment (baseline aligns as start), `order`, visibility: collapse, margin collapsing
//   (there is no block layout), writing modes and direction: rtl, the `safe`/`unsafe` keywords; a column-wrap
//   container whose height is not px (a percentage, a stretch) takes its widest item's width where Chromium would
//   wrap its columns at that height first (the one case fg.ui.layout excludes).
// - Maths in float, deterministic (no FMA contraction: the library builds with -ffp-contract=off); Chromium lays out
//   in 1/64 px units, which the test tolerates where a value is not a multiple of 1/64.
//
// Measure functions: a leaf's content size, `measure(ctx, availW, wMode, availH, hMode)`, in content-box px (no padding
// or border). The engine asks three questions: (+inf, undefined): the max-content size (text on one line); (0, atMost):
// the min-content size (the width of the longest unbreakable run, and the height there; the result may be wider than
// 0); (w, exactly): the height at width w. (A host may answer atMost for any width as a block's fit-content would.)
// hMode is always undefined and availH +inf today: the height is the content's. Each distinct question is asked once
// per compute() (the last four per node are cached); an exact width equal to a width the function returned for another
// question reuses that answer, so the function must be consistent: measured exactly at a width it chose itself, the
// content takes the same height. measureCalls() counts the calls of the last compute().
//
// Pixel snapping: compute(w, h, scale) rounds every edge's absolute position (x · scale to the nearest integer, then /
// scale), Yoga's way: edges, not sizes, so neighbours that touch still touch and nothing gaps or overlaps. Without
// a scale (or scale <= 0) results stay fractional.

#include <funkgui/core/Geometry.h>
#include <funkgui/ui/Length.h>
#include <funkgui/ui/Style.h>

#include <cstdint>
#include <vector>

namespace funkgui::ui
{
    using NodeId = uint32_t;
    inline constexpr NodeId kNoNode = 0xFFFFFFFFu;

    struct Size
    {
        float w = 0.0f, h = 0.0f;
    };

    enum class MeasureMode : uint8_t { exactly, atMost, undefined };

    using MeasureFn = Size (*)(void* ctx, float availW, MeasureMode wMode, float availH, MeasureMode hMode);

    // A node's layout. Rectangles are border boxes unless named otherwise; every value in logical px.
    struct LayoutBox
    {
        Rect         rect;          // relative to the parent's border-box origin (the root's: to the available space)
        Rect         absRect;       // relative to the available space's origin (the root's containing block)
        Rect         paddingRect;   // relative to this box's own border-box origin
        Rect         contentRect;   // relative to this box's own border-box origin
        Edges<float> margin, border, padding;   // as resolved (an auto margin: the space it took)
        Size         scrollSize;    // the scrollable overflow's extent from the padding box's origin: at least the
                                    // padding box; in-flow children count with their margins, plus the end padding;
                                    // absolute children and the visible overflow of descendants with their border boxes
        bool         displayed = false;  // false: display: none (or inside it); everything else is 0
    };

    class LayoutTree
    {
    public:
        LayoutTree();
        ~LayoutTree();
        LayoutTree(LayoutTree&&) noexcept;
        LayoutTree& operator=(LayoutTree&&) noexcept;
        LayoutTree(const LayoutTree&) = delete;
        LayoutTree& operator=(const LayoutTree&) = delete;

        // Forgets every node; keeps the storage.
        void clear() noexcept;
        void reserve(size_t nodes);

        // Appends a node under `parent` (kNoNode for the root: once, first) after its existing children; copies
        // style.layout. Returns its id.
        NodeId add(NodeId parent, const Style& style);
        NodeId add(NodeId parent, const LayoutProps& layout);

        // Replaces a node's layout properties (before compute).
        void setStyle(NodeId n, const LayoutProps& layout) noexcept;
        void setMeasure(NodeId n, MeasureFn fn, void* ctx) noexcept;

        // Lays the tree out in availW × availH (logical px); pixelScale > 0 snaps edges to a grid of 1/pixelScale.
        void compute(float availW, float availH, float pixelScale = 0.0f);

        size_t size() const noexcept { return nodes_.size(); }
        const LayoutBox& box(NodeId n) const noexcept { return nodes_[n].box; }
        NodeId parent(NodeId n) const noexcept { return nodes_[n].parent; }
        NodeId firstChild(NodeId n) const noexcept { return nodes_[n].firstChild; }
        NodeId nextSibling(NodeId n) const noexcept { return nodes_[n].next; }

        // Calls to measure functions in the last compute() (for tests and profiling).
        uint32_t measureCalls() const noexcept { return measureCalls_; }

    private:
        struct Item;
        struct Line;
        struct Req;
        struct CacheEntry
        {
            float   key[7];
            uint8_t flags = 0;
            Size    out;
        };
        static constexpr int kCacheSize = 6;
        struct MeasureEntry
        {
            float       w = 0.0f, h = 0.0f;
            MeasureMode wm = MeasureMode::undefined, hm = MeasureMode::undefined;
            Size        out;
        };
        static constexpr int kMeasureCacheSize = 4;

        struct Node
        {
            LayoutProps  style;
            NodeId       parent = kNoNode, firstChild = kNoNode, lastChild = kNoNode, next = kNoNode;
            uint32_t     childCount = 0;
            MeasureFn    measure = nullptr;
            void*        ctx = nullptr;
            LayoutBox    box;
            // per-compute caches
            uint32_t     generation = 0;
            float        minContentW = 0.0f, maxContentW = 0.0f;
            float        visW = 0.0f, visH = 0.0f;   // visible overflow extent from the border-box origin
            uint8_t      intrinsicValid = 0;     // bit 0: min, bit 1: max
            uint8_t      cacheCount = 0, cacheNext = 0, measureCount = 0, measureNext = 0;
            CacheEntry   cache[kCacheSize];
            MeasureEntry measures[kMeasureCacheSize];
        };

        Size  layoutNode(NodeId n, const Req& r);
        Size  layoutFlex(NodeId n, const Req& r);
        Size  layoutLeaf(NodeId n, const Req& r);
        float intrinsicWidth(NodeId n, bool maxContent);
        float contributionWidth(NodeId child, bool maxContent);
        float columnWrapWidth(NodeId n);
        struct RowItemIntrinsic
        {
            float basis = 0.0f, lo = 0.0f, hi = 0.0f, grow = 0.0f, shrink = 0.0f, margins = 0.0f;
        };
        RowItemIntrinsic rowItemIntrinsic(NodeId child);
        float rowItemContribution(NodeId child, const RowItemIntrinsic& ri, bool maxContent);
        Size  callMeasure(Node& node, float w, MeasureMode wm, float h, MeasureMode hm);
        void  touch(Node& node) noexcept;
        void  hideSubtree(NodeId n) noexcept;
        void  layoutAbsolute(NodeId parent, NodeId child, float borderBoxW, float borderBoxH);
        void  finish(NodeId n, float parentAbsX, float parentAbsY, float scale, float parentSnapX, float parentSnapY);
        void  computeScroll(NodeId n);

        std::vector<Node> nodes_;
        std::vector<Item> items_;
        std::vector<Line> lines_;
        uint32_t generation_ = 0;
        uint32_t measureCalls_ = 0;
    };
}

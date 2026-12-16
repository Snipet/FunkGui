#pragma once

// Private: ui::View's retained tree and machinery, shared by View.cpp (build, style, layout, queries, a11y),
// ViewEvents.cpp (input) and ViewPaint.cpp (painting, text).

#include "ElementData.h"
#include "SheetIndex.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/ui/Layout.h>
#include <funkgui/ui/View.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    inline constexpr uint32_t kNone = 0xFFFFFFFFu;

    // FIX-UI-B (#15): elements nested deeper than this are not flattened (nor laid out, painted or hit-tested).
    // FIX-UI-C: the layout engine's own limit (ui::kMaxDepth, Layout.h), so the View and the layout agree.
    inline constexpr int kViewMaxDepth = kMaxDepth;

    // How far a canvas() callback is assumed to draw outside its element's border box (culling; View.h).
    inline constexpr float kCanvasInk = 32.0f;

    // A screen-space rectangle as edges; empty when x0 > x1 (FIX-UI-B: paint and hit culling).
    struct Ink
    {
        float x0 = 1.0f, y0 = 1.0f, x1 = 0.0f, y1 = 0.0f;
        bool empty() const noexcept { return !(x0 <= x1 && y0 <= y1); }
        void add(const Ink& o) noexcept
        {
            if (o.empty())
                return;
            if (empty())
            {
                *this = o;
                return;
            }
            x0 = x0 < o.x0 ? x0 : o.x0;
            y0 = y0 < o.y0 ? y0 : o.y0;
            x1 = x1 > o.x1 ? x1 : o.x1;
            y1 = y1 > o.y1 ? y1 : o.y1;
        }
        bool meets(const Ink& o) const noexcept
        {
            return !empty() && !o.empty() && x0 <= o.x1 && o.x0 <= x1 && y0 <= o.y1 && o.y0 <= y1;
        }
        bool contains(float x, float y) const noexcept { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
        static Ink of(const Rect& r, float grow = 0.0f) noexcept
        {
            Ink k{ r.x - grow, r.y - grow, r.x + r.w + grow, r.y + r.h + grow };
            if (!(std::isfinite(k.x0) && std::isfinite(k.y0) && std::isfinite(k.x1) && std::isfinite(k.y1)))
                return Ink{};
            return k;
        }
    };

    // The one clamp of src/ui (FIX-UI-B; REVIEW-A #8, REVIEW-C #9): NaN lands on lo, never passes through.
    inline float clampSafe(float v, float lo, float hi) noexcept { return v > lo ? (v < hi ? v : hi) : lo; }

    inline bool finiteRect(const Rect& r) noexcept
    {
        return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.w) && std::isfinite(r.h);
    }

    inline constexpr uint32_t stateBit(State s) noexcept { return 1u << static_cast<unsigned>(s); }

    // UI-COMPONENTS: a transition of an element's paint properties (ui/Transition.h).
    struct TransitionRec
    {
        Style    from{}, to{}, shown{};              // computed styles: where it started, its target, what it shows
        PropSet  props{};                            // what is interpolated
        PropSet  ownMask{};                          // the properties the element's own cascade set (the target's)
        double   elapsed = 0.0;
        float    seconds = 0.0f, delay = 0.0f;
        Easing   easing = Easing::ease;
        bool     running = false;
    };

    struct Retained
    {
        float    scrollX = 0.0f, scrollY = 0.0f;
        Rect     bounds{};
        uint32_t seen = 0;                           // the generation that last saw it
        // UI-COMPONENTS
        std::unique_ptr<TransitionRec> trans;
        float    reportedX = 0.0f, reportedY = 0.0f; // the scroll offset onScroll last reported
        int64_t  animStep = -1;                      // animate(period): the step last painted
    };

    // UI-COMPONENTS: an overlay of the current build (BuildContext::overlay).
    struct OverlayRec
    {
        Element        el;
        OverlayOptions opt;
        uint64_t       anchorIdent = 0;              // an element's identity (the tooltip's anchor), else opt's
        uint32_t       node = 0xFFFFFFFFu;           // its root node
        Point          offset{};                     // added to its layout boxes (placement)
        bool           tooltip = false;
    };

    // UI-COMPONENTS: BuildContext::tween / spring.
    struct TweenRec
    {
        float    value = 0.0f, from = 0.0f, to = 0.0f, vel = 0.0f;
        float    seconds = 0.0f, k = 0.0f, c = 0.0f;
        double   elapsed = 0.0;                      // a tween's time; a spring's age (FIX-UI-C: its lifetime cap)
        Easing   easing = Easing::easeInOut;
        bool     running = false, spring = false;
        uint32_t used = 0;                           // the generation that last asked for it
    };

    struct UserState
    {
        const void* type = nullptr;
        void*       p = nullptr;
        void (*destroy)(void*) = nullptr;
        uint32_t    used = 0;                        // FIX-UI-B (#4): the generation that last asked for it
    };

    struct Word
    {
        uint32_t start = 0, len = 0;                 // bytes into the element's text
        float    w = 0.0f;
        bool     breakBefore = false;                // a line feed precedes it (a paragraph's first word)
    };

    struct Line
    {
        uint32_t firstWord = 0, words = 0;
        float    w = 0.0f;
    };

    struct Node
    {
        const detail::ElementData* el = nullptr;
        View::Impl* owner = nullptr;
        uint32_t parent = kNone, firstChild = kNone, next = kNone, childCount = 0, index = 0;
        uint32_t end = 0;                            // FIX-UI-B: its subtree is nodes [this, end) (preorder)
        uint64_t ident = 0;
        uint64_t idHash = 0;
        uint32_t states = 0;
        Style    computed{};
        NodeId   lay = kNoNode;
        bool     displayed = false;
        bool     fresh = false;                      // UI-COMPONENTS: its identity is new in this build
        bool     disabled = false;                   // FIX-UI-C (REVIEW-C #5): its own disabled or an ancestor's
        uint16_t layer = 0;                          // UI-COMPONENTS: 0 the tree, k + 1 overlays[k]
        bool     blockLike = false;                  // no layer set its display or flex-direction
        Rect     border{}, padding{}, content{};    // view px, before any scrolling
        Size     scrollSize{};
        Point    shift{};                            // the scroll offsets of its ancestors, summed
        float    opacity = 1.0f;                     // effective
        int      clipDepth = 0;                      // clips in force over its content (ancestors' and its own)
        Rect     clip{};                             // the clip its own box is seen through (view px)
        bool     clipped = false;
        Retained* ret = nullptr;
        uint32_t orderFirst = 0;                     // its children in paint order: order[orderFirst .. + childCount)
        // text
        uint32_t wordFirst = 0, wordCount = 0;
        uint32_t lineFirst = 0, lineCount = 0;
        float    textMaxW = 0.0f, textMinW = 0.0f, lineH = 0.0f, gapW = 0.0f;
        bool     paragraphs = false;                 // the text has a line feed that breaks
        // FIX-UI-B: media read at placement (tick, layout), so draw() never touches a user-owned picture
        uint32_t mediaId = 0;
        Rect     mediaFit{};                         // the svg's drawn rectangle, relative to the content box
        // FIX-UI-B (#14): culling. ink: what its own box paints (shadows, outline, text overflow), screen px; sub: ink
        // and its descendants' (for an effective clip: ink and its padding box)
        Ink      ink{}, sub{}, inkExt{};

        bool canScrollX() const noexcept { return computed.layout.overflowX == Overflow::scroll; }
        bool canScrollY() const noexcept { return computed.layout.overflowY == Overflow::scroll; }
        bool clips() const noexcept
        {
            return computed.layout.overflowX != Overflow::visible || computed.layout.overflowY != Overflow::visible;
        }
        // Its clip is applied to its children (Canvas nests kMaxClips clips; deeper ones are ignored).
        bool clipsChildren() const noexcept { return clips() && clipDepth + 1 <= Canvas::kMaxClips; }
        // Visible: its own box and content paint (visibility is inherited).
        bool visible() const noexcept { return displayed && computed.visual.visibility == Visibility::visible; }
    };

    // A map from a non-zero 64-bit key to a node index, open addressing in one vector that keeps its capacity across
    // rebuilds (an unordered_map allocates per insert).
    class FlatIndex
    {
    public:
        void clear(size_t expected)
        {
            size_t cap = 16;
            while (cap < expected * 2)
                cap <<= 1;
            if (slots_.size() < cap)
                slots_.resize(cap);
            for (auto& s : slots_)
                s = { 0, 0 };
            size_ = 0;
        }
        uint32_t find(uint64_t key) const noexcept
        {
            if (key == 0 || slots_.empty())
                return 0xFFFFFFFFu;
            const size_t mask = slots_.size() - 1;
            for (size_t i = static_cast<size_t>(key) & mask;; i = (i + 1) & mask)
            {
                if (slots_[i].first == key)
                    return slots_[i].second;
                if (slots_[i].first == 0)
                    return 0xFFFFFFFFu;
            }
        }
        bool contains(uint64_t key) const noexcept { return find(key) != 0xFFFFFFFFu; }
        // false (and nothing changes) when the key is there already.
        bool insert(uint64_t key, uint32_t value)
        {
            if (slots_.empty() || (size_ + 1) * 2 > slots_.size())
                grow();
            const size_t mask = slots_.size() - 1;
            for (size_t i = static_cast<size_t>(key) & mask;; i = (i + 1) & mask)
            {
                if (slots_[i].first == key)
                    return false;
                if (slots_[i].first == 0)
                {
                    slots_[i] = { key, value };
                    ++size_;
                    return true;
                }
            }
        }

    private:
        void grow()
        {
            std::vector<std::pair<uint64_t, uint32_t>> old;
            old.swap(slots_);
            slots_.assign(old.empty() ? 16 : old.size() * 2, { 0, 0 });
            size_ = 0;
            for (const auto& s : old)
                if (s.first != 0)
                    insert(s.first, s.second);
        }
        std::vector<std::pair<uint64_t, uint32_t>> slots_;
        size_t size_ = 0;
    };

    enum class CommandKind : uint8_t { focus, blur, scrollTo, scrollIntoView };

    struct Command
    {
        CommandKind kind;
        uint64_t    idHash = 0;
        float       x = 0.0f, y = 0.0f;
        uint32_t    gen = 0;                         // FIX-UI-B (#3): kept unresolved until a build after this one
    };

    struct View::Impl
    {
        explicit Impl(View& v, ViewOptions o);
        ~Impl();

        View&         self;
        ViewOptions   opt;
        int           w, h;
        HostServices* host = nullptr;
        BuildContext  cx;
        StyleSheet    sheet;
        Theme         theme_ = Theme::graphite();
        int           themeIndex = -1;

        // the tree
        Element               root;
        std::vector<Node>     nodes;
        std::vector<detail::MatchNode> match;
        std::vector<uint32_t> order;
        LayoutTree            layout;
        std::vector<Word>     words;
        std::vector<Line>     lines;
        std::string           scratch;
        std::vector<char>     scratch2;

        // retained
        std::unordered_map<uint64_t, Retained> retained;
        FlatIndex byIdent;                           // identity -> node, this build
        FlatIndex byId;                              // id hash -> its first node, this build
        bool     hasSvg = false;
        std::unordered_map<uint64_t, std::vector<UserState>> userStates;
        uint32_t generation = 0;

        // interaction
        uint64_t hoverIdent = 0, activeIdent = 0, focusIdent = 0, dragIdent = 0;
        bool     focusVisible = false, keyboardLast = false;
        bool     pressed = false, dragging = false, dragTaken = false;
        PointerFields press{};
        Point    pointer{};
        bool     pointerInside = false;
        uint64_t barIdent = 0;                       // a scrollbar thumb being dragged
        bool     barVertical = false;
        float    barGrab = 0.0f;                     // pointer - thumb start, along the track
        uint64_t barHover = 0;
        bool     barHoverVertical = false;
        Point    filesAt{};
        bool     filesOver = false;
        float    dpi = 2.0f;                         // the dpi svg() rasters are made for (the last frame's)
        float    drawnDpi = 0.0f;                    // what the last draw() saw
        bool     animating = false;                  // an animated image in the tree is playing

        // UI-COMPONENTS: time, overlays, transitions, tweens, tooltips, scroll events, animate()d elements
        double   time = 0.0;
        std::vector<OverlayRec> overlays, pendingOverlays;
        LayoutTree overlayLayout;
        uint32_t mainCount = 0;                      // nodes [0, mainCount) are the tree, the rest overlays
        bool     transitioning = false;              // a transition runs (or waits out its delay)
        bool     transitionMoving = false;           // FIX-UI-C (REVIEW-C #14): one moves now (not only delays)
        uint64_t wheelIdent = 0;                     // FIX-UI-C: the element the smooth wheel sums are for
        float    wheelAccY = 0.0f, wheelAccX = 0.0f;
        std::unordered_map<uint64_t, TweenRec> tweens;
        bool     tweening = false;
        std::vector<uint32_t> animNodes, scrollWatch;
        std::vector<uint32_t> tickNodes;             // FIX-UI-C: elements with onTick
        bool     animFull = false;                   // an animate(0) element is displayed
        uint64_t tipIdent = 0;                       // the hovered element whose tooltip is pending or shown
        double   tipElapsed = 0.0;
        bool     tipShown = false, tipSuppressed = false;
        std::string tipText;
        std::unordered_map<uint64_t, uint64_t> trapSaved;   // a focus-trapping overlay's identity -> the focus before

        // flags
        bool     attached = false;
        bool     dirtyBuild = true, dirtyStyle = false;
        bool     paintDirty = true, frameRequested = false;
        int      dispatchDepth = 0;
        bool     inBuild = false, inTick = false, handlerRan = false;
        uint64_t sheetRev[3] = { 0, 0, 0 };        // rules revisions seen
        uint64_t tokenRev[3] = { 0, 0, 0 };        // FIX-UI-B: token revisions seen
        Tokens   merged;
        uint64_t mergedFrom = 0;                     // a hash of the revisions merged
        std::vector<Command> commands, commandScratch, commandKeep;
        bool     runningCommands = false;
        ViewStats stats;
        // FIX-UI-B
        bool     refreshing = false;                 // refresh() runs (it is not re-entrant)
        bool     laidOut = false;                    // a layout happened: onLayout() at the end of the round
        bool     hoverStale = false;                 // the content moved under the pointer: hit-test again
        std::vector<uint32_t> styleQueue;            // nodes whose states changed: restyleSome()
        std::vector<uint8_t>  styleFlags;
        std::vector<uint32_t> geomScratch, sortScratch, svgScratch;
        std::vector<uint32_t> sortScratch2;          // FIX-UI-C: overlays to place
        std::vector<uint8_t>  overlayPlaced, overlayMark;   // FIX-UI-C: placed in this placement (dependency order)
        std::vector<uint32_t> chainOld, chainNew, focusStops, tabScratch;
        std::vector<uint32_t> mediaNodes;            // image (animated) and svg nodes
        std::vector<const void*> mediaSeen;
        // FIX-UI-D
        bool     staleTree = false;                  // invalidate() came from outside the View's own dispatch, build
                                                     // or refresh (a timer, another window): until the rebuild, no
                                                     // callback stored on an element of this tree runs
        bool     dirtyLayout = false;                // fonts::generation() moved since the last layout (#4)
        uint64_t layoutFonts = 0;                    // fonts::generation() at the last layout
        bool     hoverStaleLayout = false;           // a layout or paint-geometry restyle moved content (#7)
        int      focusDepth = 0;                     // setFocus() runs its handlers: focus commands wait (#5)
        std::vector<std::pair<uint32_t, uint32_t>> svgPins;   // (variant id, nodes showing it): pinned (#2, #6)
        std::unordered_map<uint64_t, std::string> a11yValues; // a11yValueFn's last answer by identity (#1)
        Style    rootBase{};
        uint32_t focusOutlineNode = kNone;           // draw(): the focused node, whose outline paints after its layer                         // what the root inherits from

        // a11y
        uint32_t a11yRev = 1;
        uint64_t a11yHash = 0;

        // cascade scratch and caches
        struct Matched
        {
            uint64_t     key;                        // layer << 56 | specificity << 24 | rule order
            const Style* style;
        };
        std::vector<Matched>  matched;
        std::vector<uint32_t> collected;
        struct DynCache
        {
            std::vector<Style>    styles;
            std::vector<uint64_t> stamp;
        };
        DynCache dyn[4];
        StyleSheet builtin;                          // the View's built-in rules (focus-visible outline)

        // ---- View.cpp
        void     rebuild();
        void     flatten();
        void     restyle(bool afterBuild);
        void     relayout();
        void     placeBoxes();                       // after a layout: boxes, text lines, paint order, then the rest
        void     placeShifts(uint32_t first, uint32_t end);   // shifts, clamps, opacity, clips, bounds, ink, overlays
        void     placeRange(uint32_t first, uint32_t end);    // placeShifts' first pass over a preorder range
        void     afterScroll(uint32_t n);            // placeShifts for a scrolled container and the overlays
        void     sortChildren(uint32_t n);           // n's children in paint order
        void     computeInk(uint32_t i);
        void     growUp(uint32_t i);                 // ancestors' sub grown by i's
        void     syncMedia();                        // every media node's id (svg rasters for its box and tint)
        void     syncMediaNode(uint32_t i);
        void     pinSvg(uint32_t oldId, uint32_t newId);   // FIX-UI-D: svgPins follow a node's variant
        void     unpinAllSvg();
        const Col* svgTint(uint32_t i) const;        // FIX-UI-D (#6): the tint its raster is made with
        bool     styleNode(uint32_t i, bool afterBuild);   // the cascade for one node; true when its layout changed
        void     restyleSome();                      // the queued nodes, and what depends on them
        void     queueChain(uint32_t from);          // from and its ancestors into styleQueue
        void     refresh();                          // end of an event or tick: rebuild / restyle as needed
        void     runCommands();
        void     updateA11y();
        Style    transitionOf(Node& n, const Style& s, const PropSet& ownMask, bool afterBuild);
        void     advance(float dt);                  // transitions, tweens, tooltip, animate()d elements
        void     checkScroll();
        bool     seen(uint32_t i) const;             // FIX-UI-C: its paint can show (in view, not transparent)
        void     runTickHandlers(float dt);          // FIX-UI-C: Element::onTick
        void     trapFocus();
        int      topOverlay(bool (*pred)(const OverlayOptions&)) const;   // the topmost overlay matching, or -1
        bool     inOverlayAnchor(const OverlayRec& r, uint32_t n) const;
        Point    placeOverlay(const OverlayRec& r, const Rect& laidOut) const;   // the offset that places it
        void     wheelNotches(uint32_t target, MouseWheelEvent& we);   // FIX-UI-C: MouseWheelEvent::notches
        void     hideTip();                          // a press, a key, the wheel: hidden until the hover moves on
        void     dismissOutside(uint32_t target);    // a press at target: light-dismiss the overlays it is outside of
        bool     pressInside(uint32_t target, size_t layer) const;   // FIX-UI-C: target counts as inside that layer
        uint32_t overlayAnchor(size_t k) const;      // FIX-UI-C: overlays[k]'s anchor node (kNone: none)
        void     tabOrder(std::vector<uint32_t>& out) const;   // FIX-UI-C: nodes in Tab order (overlays after anchors)
        void     mergeTokens();
        const Style& layerStyle(int layer, const detail::SheetState& st, uint32_t rule);
        uint32_t nodeById(std::string_view id) const;
        uint32_t nodeByIdent(uint64_t ident) const;
        uint32_t statesOf(uint32_t n) const;
        bool     chainHas(uint64_t ident, uint32_t n) const;   // n is ident's node or an ancestor of it
        Rect     screenBorder(uint32_t n) const;
        Rect     screenContent(uint32_t n) const;
        void     clampScroll(Node& n) const;
        Point    maxScroll(const Node& n) const;

        // ---- ViewEvents.cpp
        uint32_t hitTest(float x, float y, bool forScrollbar, bool* onBar, bool* barVertical) const;
        void     setHover(uint32_t target, const PointerEvent* e);
        void     setFocus(uint32_t n, bool keyboard);
        bool     moveFocus(bool backwards);
        void     beginDispatch();
        void     endDispatch();
        template <class E>
        bool     bubble(uint32_t from, E& e, Element::Slot slot);
        bool     clickAt(uint32_t n, ClickEvent& e);
        bool     scrollBy(uint32_t from, float dx, float dy, bool smooth, bool wheel);
        uint32_t scrollbarAt(uint32_t from, float x, float y, bool& vertical) const;
        void     endPress();
        bool     scrollbarGeometry(uint32_t n, bool vertical, Rect& track, Rect& thumb) const;
        void     dragBar(float x, float y);

        // ---- ViewPaint.cpp
        void     prepareText(Node& n);
        void     wrapText(const Node& n, float width, std::vector<Line>* out, float& maxW, uint32_t& count) const;
        void     layoutText(Node& n);
        void     paint(Canvas& c, const Theme& th, uint32_t n, int clipDepth);
        void     paintBox(Canvas& c, const Node& n, const Rect& r, bool withOutline);
        void     paintOutline(Canvas& c, const Node& n, const Rect& r);
        void     paintFocusOutline(Canvas& c, uint16_t layer);
        void     paintText(Canvas& c, const Node& n, const Rect& content);
        void     paintImage(Canvas& c, const Node& n, const Rect& content);
        void     paintScrollbars(Canvas& c, const Theme& th, uint32_t n);
        void     paintSvg(Canvas& c, const Node& n, const Rect& content);
        void     tickMedia(float dt);
        static Size measureNode(void* ctx, float availW, MeasureMode wMode, float availH, MeasureMode hMode);
    };

    // Re-pointable when the PAINT card's Canvas::gradient and Canvas::shadow arrive.
    void paintGradient(Canvas& c, const Rect& r, const Gradient& g, const Corners<float>& radii, float opacity);
    void paintShadow(Canvas& c, const Rect& r, const BoxShadow& s, const Corners<float>& radii, float opacity);
    Col  faded(Col c, float opacity) noexcept;

    // Every font metric the UI layer reads, in px for the style's size and font: the bundled face from FontService's
    // atlas scaled by px / kBasePx (as before), a loaded face from text::metrics().
    struct FontMetrics
    {
        float ascent = 0.0f, descent = 0.0f, lineHeight = 0.0f, capHeight = 0.0f;
        float space = 0.0f;                          // the space's advance
    };
    FontMetrics fontMetrics(const TextStyle& ts) noexcept;
    const FontAtlasSdf& textAtlas() noexcept;        // the atlas text::width and text::fitEllipsis measure with

    // UI-COMPONENTS (src/ui/ComponentStyles.cpp): the components' default rules in StyleSheet::defaults(), once per
    // process (again after a clear()); every View's constructor calls it. And the tooltip's element.
    void registerComponentStyles();
    void addComponentTokens(Tokens& t);              // FIX-UI-C: the derived tokens not set (ui::componentTokens)
    Element tooltipElement(const std::string& text);
}

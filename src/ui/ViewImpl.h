#pragma once

// Private: ui::View's retained tree and machinery, shared by View.cpp (build, style, layout, queries, a11y),
// ViewEvents.cpp (input) and ViewPaint.cpp (painting, text).

#include "ElementData.h"
#include "SheetIndex.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/ui/Layout.h>
#include <funkgui/ui/View.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    inline constexpr uint32_t kNone = 0xFFFFFFFFu;

    inline constexpr uint32_t stateBit(State s) noexcept { return 1u << static_cast<unsigned>(s); }

    struct Retained
    {
        float    scrollX = 0.0f, scrollY = 0.0f;
        Rect     bounds{};
        uint32_t seen = 0;                           // the generation that last saw it
    };

    struct UserState
    {
        const void* type = nullptr;
        void*       p = nullptr;
        void (*destroy)(void*) = nullptr;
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
        uint64_t ident = 0;
        uint64_t idHash = 0;
        uint32_t states = 0;
        Style    computed{};
        NodeId   lay = kNoNode;
        bool     displayed = false;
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

        bool canScrollX() const noexcept { return computed.layout.overflowX == Overflow::scroll; }
        bool canScrollY() const noexcept { return computed.layout.overflowY == Overflow::scroll; }
        bool clips() const noexcept
        {
            return computed.layout.overflowX != Overflow::visible || computed.layout.overflowY != Overflow::visible;
        }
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
        int         tries = 0;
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

        // flags
        bool     attached = false;
        bool     dirtyBuild = true, dirtyStyle = false;
        bool     paintDirty = true, frameRequested = false;
        int      dispatchDepth = 0;
        bool     inBuild = false, inTick = false, handlerRan = false;
        uint64_t sheetRev[3] = { 0, 0, 0 };
        Tokens   merged;
        uint64_t mergedFrom = 0;                     // a hash of the revisions merged
        std::vector<Command> commands;
        ViewStats stats;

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
        void     place();                            // boxes, scroll clamps, shifts, clips, paint order, text lines
        void     refresh();                          // end of an event or tick: rebuild / restyle as needed
        void     runCommands();
        void     updateA11y();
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
        void     paintBox(Canvas& c, const Node& n, const Rect& r);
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

    // Every font metric the UI layer reads, in px for the style's size (and, once TextStyle names a font, its font):
    // the one place to re-point when text::metrics() arrives. Today FontService's atlas scaled by px / kBasePx.
    struct FontMetrics
    {
        float ascent = 0.0f, descent = 0.0f, lineHeight = 0.0f, capHeight = 0.0f;
        float space = 0.0f;                          // the space's advance
    };
    FontMetrics fontMetrics(const TextStyle& ts) noexcept;
    const FontAtlasSdf& textAtlas() noexcept;        // the atlas text::width and text::fitEllipsis measure with
}

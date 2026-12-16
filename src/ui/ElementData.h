#pragma once

// Private: what an Element holds (include/funkgui/ui/Element.h), read by the View (src/ui/View*.cpp). Pooled per
// thread: a destroyed Element's storage is cleared and reused by the next one made on that thread.
//
// The pool's bounds (FIX-UI-A): reset() keeps a buffer's capacity (a string's, a vector's) only up to kMaxKeptBuffer
// bytes and frees a larger one, so a text element that once held 50 MB does not keep it; the pool keeps at most
// kMaxPooled entries and at most kMaxPoolBytes bytes per thread (retainedBytes(): the struct, its buffers' capacities
// and its handler/enter blocks), and deletes what would exceed either. A rebuild of a tree of the same shape still
// allocates nothing while its elements fit: about kMaxPoolBytes / sizeof(ElementData) of them (tens of thousands).

#include <funkgui/ui/Element.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace funkgui::ui::detail
{
    // FNV-1a 64 of a name (types, ids, classes, string keys). 0 is never returned (0 means "none").
    inline uint64_t nameHash(std::string_view s) noexcept
    {
        uint64_t h = 1469598103934665603ull;
        for (char c : s)
        {
            h ^= static_cast<uint8_t>(c);
            h *= 1099511628211ull;
        }
        return h == 0 ? 1 : h;
    }

    inline uint64_t mix(uint64_t a, uint64_t b) noexcept
    {
        uint64_t h = a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2));
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdull;
        h ^= h >> 33;
        return h == 0 ? 1 : h;
    }

    struct Handlers
    {
        std::function<void(const ClickEvent&)>      click;
        std::function<void(const MouseEvent&)>      mouse[8];      // Slot::doubleClick .. mouseLeave
        std::function<void(const MouseWheelEvent&)> wheel;
        std::function<void(const KeyboardEvent&)>   keyDown, keyUp;
        std::function<void(const CompositionEvent&)> composition;
        std::function<void(const TextInputEvent&)>  textInput;
        std::function<void(const FocusEvent&)>      focus, blur;
        std::function<void(const DragEvent&)>       drag[3];       // start, drag, end
        std::function<void(const DropEvent&)>       files;
        std::function<void(const ScrollEvent&)>     scroll;        // UI-COMPONENTS
        std::function<void(const TickEvent&)>       tick;          // FIX-UI-C: Element::onTick
        A11yActionFn                                a11y;
        uint32_t                                    mask = 0;      // 1 << Slot for each handler set

        bool has(Element::Slot s) const noexcept { return (mask >> static_cast<unsigned>(s)) & 1u; }
        void clear() noexcept
        {
            click = nullptr;
            for (auto& m : mouse) m = nullptr;
            wheel = nullptr;
            keyDown = nullptr;
            keyUp = nullptr;
            composition = nullptr;
            textInput = nullptr;
            focus = nullptr;
            blur = nullptr;
            for (auto& d : drag) d = nullptr;
            files = nullptr;
            scroll = nullptr;
            tick = nullptr;
            a11y = nullptr;
            mask = 0;
        }
    };

    struct Refinement
    {
        State state;
        Style style;
    };

    // UI-COMPONENTS: an enter transition (Element::appear).
    struct EnterSpec
    {
        Style  from{};
        float  seconds = 0.0f;
        Easing easing = Easing::easeOut;
    };

    struct ElementData
    {
        ElementKind kind = ElementKind::div;
        Style       style{};
        uint64_t    typeHash = 0;                   // 0: the kind's own name
        uint64_t    idHash = 0;                     // 0: no id
        uint64_t    keyHash = 0;                    // 0: no key
        std::string typeName;                       // empty: the kind's own name
        std::string idName;
        std::vector<uint64_t> classes;              // hashes, in the order given (duplicates kept)
        std::string classText;                      // the names, space-separated (reading back)
        std::vector<Element> children;
        std::vector<Refinement> refinements;
        std::unique_ptr<Handlers> handlers;         // kept across reuse once allocated
        bool        hasHandlers = false;            // handlers holds something this time round
        bool        disabled = false, checked = false, checkedSet = false, selected = false;
        bool        focusable = false;
        bool        textInput = false, hasCaret = false;
        Rect        caret{};
        int         tabIndex = 0;
        bool        hasRole = false;
        A11yRole    role = A11yRole::staticText;
        std::string label, a11yValue;
        std::function<std::string()> a11yValueFn;   // FIX-UI-C: asked for only by View::accessibility()
        bool        a11yReadOnly = false;           // FIX-UI-D: A11yItem::readOnly
        bool        hasRange = false;
        double      v = 0.0, lo = 0.0, hi = 1.0, step = 0.0;
        // content
        std::string text;
        uint32_t    imageId = 0;
        media::AnimatedPicture* anim = nullptr;
        media::SvgPicture*      svg = nullptr;
        ObjectFit   fit = ObjectFit::fill;
        PaintFn     paint;
        MeasureFunc measure;
        bool        hasIntrinsic = false;
        float       intrinsicW = 0.0f, intrinsicH = 0.0f;
        // UI-COMPONENTS
        std::string tooltip;
        std::unique_ptr<EnterSpec> enter;           // kept across reuse once allocated
        bool        hasEnter = false;
        bool        animates = false;
        float       animPeriod = 0.0f;
        double      animOrigin = 0.0;

        void reset() noexcept;                      // back to a fresh div; buffers up to kMaxKeptBuffer bytes kept
        void copyFrom(const ElementData& o);        // everything but the children (copyTree copies those)
        Handlers& h();
    };

    inline constexpr size_t kMaxKeptBuffer = 4096;          // bytes of capacity a pooled buffer may keep
    inline constexpr size_t kMaxPooled = 1u << 16;          // entries per thread
    inline constexpr size_t kMaxPoolBytes = 32u << 20;      // retained bytes per thread (32 MiB)

    size_t retainedBytes(const ElementData& d) noexcept;     // what a pooled entry keeps (an estimate, deterministic)

    ElementData* acquire();                         // from the pool (or new)
    // Cleared and back to the pool (or deleted), with its whole subtree, iteratively: no recursion per level, and an
    // Element released while another release runs (one a destroyed handler captured) joins the same loop.
    void release(ElementData*) noexcept;
    // dst becomes a deep copy of src (children included), iteratively.
    void copyTree(ElementData& dst, const ElementData& src);

    // The Element's storage pointer, for the iterative release and copy.
    struct ElementAccess
    {
        static ElementData* take(Element& e) noexcept
        {
            ElementData* d = e.d_;
            e.d_ = nullptr;
            return d;
        }
    };

    const char* kindName(ElementKind k) noexcept;
    uint64_t kindHash(ElementKind k) noexcept;
    inline uint64_t typeHashOf(const ElementData& d) noexcept { return d.typeHash != 0 ? d.typeHash : kindHash(d.kind); }
}

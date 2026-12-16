#pragma once

// funkgui::ui's element tree (v0.29.0): Element, a builder value that a ui::View's build() returns, and the functions
// that make one: div(), text(), image(), svg(), canvas(), spacer().
//
//   div().flex().gap(8).p(12).bg(rgb(0x1e293b)).rounded(6)
//       .child(text("Name").textColor(rgb(0x94a3b8)))
//       .child(div().id("save").cls("btn primary").child("Save").onClick([this] { save(); }))
//
// Layout: block-like by default
// - An element that was never made a flex container stacks its children vertically and stretches them to its width:
//   a flex column, the nearest thing to CSS's (and GPUI's) `display: block`. flex() makes it a row container, exactly
//   as CSS's `display: flex` does, and flexCol()/flexRow() choose the direction explicitly.
// - The rule, applied to the computed style (inline style, refinements and every style sheet together): when no layer
//   set flex-direction, it is `row` if some layer set `display` (flex(), display(Display::flex), a rule's flex()) and
//   `column` otherwise. So `div()` is a column, `div().flex()` a row, `div().flex().flexCol()` a column, and a sheet's
//   `.toolbar { flex() }` makes its elements rows as CSS would. Items still flex: grow(), flex1(), basis() as CSS.
// - A block's children do not shrink: in such a block-like parent, a child whose flex-shrink no layer set gets 0 (a
//   list of fixed-height rows in a short scroll container overflows and scrolls, as blocks do; CSS's flex column would
//   squeeze the rows). In a flex() container items shrink as CSS's (shrink0() keeps one from it).
// - text(), image(), svg() and canvas() are leaves sized by their content (a measure function); children given to them
//   are ignored.
//
// Identity (what a View retains across rebuilds: hover, focus, scroll offsets, user state, last bounds)
// - id("name") is a global identity (and `#name` in style sheets): an element keeps its state wherever it moves in the
//   tree. Ids should be unique; a repeated one gets an identity of its own per occurrence (in document order).
// - key(int | string) identifies an element among its siblings (list items): reordering keyed siblings keeps each
//   one's state. An element with neither is identified by its type and its position among its siblings that have
//   neither, under its parent's identity.
// - Names (types, ids, classes) are compared by a 64-bit hash of their text.
//
// Lifetime: an Element is cheap to move (one pointer; the storage is pooled per thread and reused across rebuilds).
// Every builder method (and every Styled setter) has two ref-qualified overloads: on a named Element it returns
// Element&, on a temporary Element&& (FUNKGUI_UI_FLUENT, ui/Style.h). So idiomatic chains move and never copy:
// `parent.child(div().p(4).child(…))`, `return div()…;`, `auto e = div()…;` all move the subtree. Copying an Element
// (copy construction or assignment from a named one, children() of an lvalue range or of an initializer_list) copies
// the whole subtree, handlers included: deliberate, rarely wanted, counted by Element::deepCopies(). The one trap left:
// `return row.child(…);` on a named `row` returns Element& and so copies; write `row.child(…); return row;` or
// `return std::move(row).child(…);`. Copying and destroying a tree are iterative (no recursion per level), so any depth
// is safe there; a View lays out and paints only ui::kMaxDepth levels (ui/Layout.h). The handlers (std::function) and
// the canvas() callback live in the retained tree until the next rebuild: a handler may capture `this` of its View,
// and may trigger a rebuild (any handler that runs does): the View rebuilds once the dispatch of the event is over,
// never while a handler of the old tree runs.
//
// Handlers take the event by const reference (ui/Events.h), or nothing: onClick([this] { … }) and
// onClick([this](const ClickEvent& e) { … }) both work.

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/core/Theme.h>
#include <funkgui/ui/Events.h>
#include <funkgui/ui/Layout.h>
#include <funkgui/ui/Style.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace funkgui
{
    class Canvas;
}

namespace funkgui::media
{
    class Picture;
    class AnimatedPicture;
    class SvgPicture;
}

namespace funkgui::ui
{
    // funkgui's plain types, visible as ui::… too, so code that says only `using namespace funkgui::ui;` can write
    // bg(Gradient::linear(…)), Cursor::pointingHand, Align::centre. The same entities: no ambiguity with funkgui's.
    using funkgui::A11yAction;
    using funkgui::A11yRole;
    using funkgui::Align;
    using funkgui::Button;
    using funkgui::Canvas;
    using funkgui::Col;
    using funkgui::Cursor;
    using funkgui::Gradient;
    using funkgui::Key;
    using funkgui::Mods;
    using funkgui::Point;
    using funkgui::Rect;
    using funkgui::Theme;

    enum class ElementKind : uint8_t { div, text, image, canvas, svg };

    // How image() fits its picture in its content box (CSS's object-fit; scaleDown is `scale-down`).
    enum class ObjectFit : uint8_t { fill, contain, cover, none, scaleDown };

    // The interaction states, for refinements (Element::refine) and the selectors' pseudo-classes.
    enum class State : uint8_t { hover, active, focus, focusVisible, disabled, checked, selected };

    // What a canvas() callback is given beside the Canvas and its rectangle (the element's content box, view px).
    struct PaintInfo
    {
        const Theme* theme = nullptr;                // the frame's theme
        const Style* style = nullptr;                // the element's computed style
        Rect  border{};                              // its border box, view px
        float opacity = 1.0f;                        // the product of the opacities down to it: apply it to colours
        float dpi = 1.0f;                            // device px per logical px (Canvas::dpi)
        bool  hovered = false, active = false, focused = false, focusVisible = false;
        bool  disabled = false, checked = false, selected = false;
        double time = 0.0;                           // UI-COMPONENTS: the View's clock (View::time()), seconds
    };

    using PaintFn = std::function<void(Canvas&, const Rect& bounds, const PaintInfo&)>;

    // A leaf's content size in content-box px for an available width: availW and wMode as ui/Layout.h asks them
    // (+inf/undefined: max-content; 0/atMost: min-content; w/exactly or w/atMost: at that width). Be consistent:
    // measured exactly at a width it returned, the content must take the same height.
    using MeasureFunc = std::function<Size(float availW, MeasureMode wMode)>;

    using A11yActionFn = std::function<void(A11yAction, double value)>;

    namespace detail
    {
        struct ElementData;
        struct ElementAccess;

        template <class E, class F>
        std::function<void(const E&)> handler(F&& f)
        {
            using Fn = std::decay_t<F>;
            if constexpr (std::is_invocable_v<Fn&, const E&>)
                return std::function<void(const E&)>(std::forward<F>(f));
            else
            {
                static_assert(std::is_invocable_v<Fn&>, "a handler takes the event by const reference, or nothing");
                return [g = Fn(std::forward<F>(f))](const E&) mutable { g(); };
            }
        }
    }

    // Internal: FUNKGUI_UI_FLUENT (ui/Style.h) for a member template over one callable type F.
#define FUNKGUI_UI_FLUENT_F(R, name, params, args)                                                                    \
    template <class F> R&& name params && { return static_cast<R&&>(this->name args); }                               \
    template <class F> R& name params &

    class Element : public Styled<Element>
    {
    public:
        Element() noexcept = default;                // an empty div
        ~Element();
        Element(Element&& o) noexcept : d_(o.d_) { o.d_ = nullptr; }
        Element& operator=(Element&& o) noexcept;
        Element(const Element&);                     // a deep copy (counted by deepCopies())
        Element& operator=(const Element&);

        // Deep copies made on this thread so far: each copy construction or copy assignment from a non-empty Element
        // counts once, whatever the size of the subtree it copies (moves never count). For tests and profiling: an
        // idiomatic build() makes none.
        static uint64_t deepCopies() noexcept;

        // The inline style (Styled's setters write it).
        Style& styleRef();
        const Style& style() const;

        // ---- identity and selectors ------------------------------------------------------------------------------
        FUNKGUI_UI_FLUENT(Element, id, (std::string_view name), (name));
        FUNKGUI_UI_FLUENT(Element, key, (int64_t k), (k));
        FUNKGUI_UI_FLUENT(Element, key, (std::string_view k), (k));
        FUNKGUI_UI_FLUENT(Element, cls, (std::string_view classes), (classes));     // space-separated; adds to the classes already given
        FUNKGUI_UI_FLUENT(Element, type, (std::string_view name), (name));       // the type name selectors match (div, text, … or a component's)
        // :disabled; not focusable, no click, keys or drags. Inherited (FIX-UI-C, REVIEW-C #5; HTML's
        // fieldset[disabled]): every descendant of a disabled element is disabled too: it matches :disabled, leaves
        // the Tab order, takes no focus on a press, gets only the events a disabled element gets (Event::disabled
        // true) and is listed with enabled false. An overlay does not inherit from the element it is anchored to.
        FUNKGUI_UI_FLUENT(Element, disabled, (bool on = true), (on));
        FUNKGUI_UI_FLUENT(Element, checked, (bool on = true), (on));           // :checked; also makes its a11y item checkable
        FUNKGUI_UI_FLUENT(Element, selected, (bool on = true), (on));          // :selected

        // ---- children --------------------------------------------------------------------------------------------
        FUNKGUI_UI_FLUENT(Element, child, (Element e), (std::move(e)));
        FUNKGUI_UI_FLUENT(Element, child, (std::string_view textContent), (textContent));   // shorthand for child(text(textContent))
        FUNKGUI_UI_FLUENT(Element, childIf, (bool cond, Element e), (cond, std::move(e)))
        {
            return cond ? child(std::move(e)) : *this;
        }
        FUNKGUI_UI_FLUENT(Element, children, (std::initializer_list<Element> list), (list));   // copies (an initializer_list is const)
        // Any range of Elements: moves them out of an rvalue range (or a range that yields values), copies otherwise.
        template <class R>
            requires(!std::is_same_v<std::remove_cvref_t<R>, Element>
                     && requires(R& r) { std::begin(r); std::end(r); })
        Element&& children(R&& range) &&
        {
            return std::move(children(std::forward<R>(range)));
        }
        template <class R>
            requires(!std::is_same_v<std::remove_cvref_t<R>, Element>
                     && requires(R& r) { std::begin(r); std::end(r); })
        Element& children(R&& range) &
        {
            using Ref = decltype(*std::begin(range));
            for (auto&& e : range)
            {
                if constexpr (std::is_rvalue_reference_v<R&&> || !std::is_lvalue_reference_v<Ref>)
                    child(Element(std::move(e)));
                else
                    child(Element(e));
            }
            return *this;
        }
        // Runs f(*this) when cond holds: conditional chains without breaking the expression.
        template <class F>
        Element&& when(bool cond, F&& f) &&
        {
            return std::move(when(cond, std::forward<F>(f)));
        }
        template <class F>
        Element& when(bool cond, F&& f) &
        {
            if (cond)
                f(*this);
            return *this;
        }

        // ---- state refinements (GPUI's hover(|s| …)): f runs at once on an empty Style; what it sets is kept and
        // applied over the inline style while the state holds, in this order: hover, focus, focusVisible, active,
        // checked, selected, disabled (a later one wins).
        FUNKGUI_UI_FLUENT_F(Element, hover, (F&& f), (std::forward<F>(f))) { return refineWith(State::hover, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, active, (F&& f), (std::forward<F>(f))) { return refineWith(State::active, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, focus, (F&& f), (std::forward<F>(f))) { return refineWith(State::focus, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, focusVisible, (F&& f), (std::forward<F>(f))) { return refineWith(State::focusVisible, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, disabledStyle, (F&& f), (std::forward<F>(f))) { return refineWith(State::disabled, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, checkedStyle, (F&& f), (std::forward<F>(f))) { return refineWith(State::checked, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, selectedStyle, (F&& f), (std::forward<F>(f))) { return refineWith(State::selected, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT(Element, refine, (State s, const Style& over), (s, over));    // the same with a Style made elsewhere (refinements add up)

        // ---- events (ui/Events.h) --------------------------------------------------------------------------------
        FUNKGUI_UI_FLUENT_F(Element, onClick, (F&& f), (std::forward<F>(f))) { return bind<ClickEvent>(Slot::click, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onDoubleClick, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::doubleClick, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onContextMenu, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::contextMenu, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onMouseDown, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::mouseDown, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onMouseUp, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::mouseUp, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onMouseMove, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::mouseMove, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onMouseEnter, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::mouseEnter, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onMouseLeave, (F&& f), (std::forward<F>(f))) { return bind<MouseEvent>(Slot::mouseLeave, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onWheel, (F&& f), (std::forward<F>(f))) { return bind<MouseWheelEvent>(Slot::wheel, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onKeyDown, (F&& f), (std::forward<F>(f))) { return bind<KeyboardEvent>(Slot::keyDown, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onKeyUp, (F&& f), (std::forward<F>(f))) { return bind<KeyboardEvent>(Slot::keyUp, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onTextComposition, (F&& f), (std::forward<F>(f))) { return bind<CompositionEvent>(Slot::composition, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onTextInput, (F&& f), (std::forward<F>(f))) { return bind<TextInputEvent>(Slot::textInput, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onFocus, (F&& f), (std::forward<F>(f))) { return bind<FocusEvent>(Slot::focus, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onBlur, (F&& f), (std::forward<F>(f))) { return bind<FocusEvent>(Slot::blur, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onDragStart, (F&& f), (std::forward<F>(f))) { return bind<DragEvent>(Slot::dragStart, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onDrag, (F&& f), (std::forward<F>(f))) { return bind<DragEvent>(Slot::drag, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onDragEnd, (F&& f), (std::forward<F>(f))) { return bind<DragEvent>(Slot::dragEnd, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onFilesDropped, (F&& f), (std::forward<F>(f))) { return bind<DropEvent>(Slot::filesDropped, std::forward<F>(f)); }
        FUNKGUI_UI_FLUENT_F(Element, onScroll, (F&& f), (std::forward<F>(f))) { return bind<ScrollEvent>(Slot::scroll, std::forward<F>(f)); }
        // FIX-UI-C: called every tick while the element is displayed (Events.h TickEvent: asks for neither a rebuild
        // nor full rate by itself).
        FUNKGUI_UI_FLUENT_F(Element, onTick, (F&& f), (std::forward<F>(f))) { return bind<TickEvent>(Slot::tick, std::forward<F>(f)); }
        // An assistive technology's setValue, increment, decrement or showMenu on this element's item (press and
        // toggle click it; focus focuses it).
        FUNKGUI_UI_FLUENT(Element, onA11yAction, (A11yActionFn f), (std::move(f)));

        // ---- focus -----------------------------------------------------------------------------------------------
        // focusable(): in the Tab order (tabIndex 0). tabIndex(n): n > 0 comes first, ascending, then 0 in document
        // order; n < 0 is focusable by a click or focus() but skipped by Tab (HTML's rules). A disabled element is
        // never focusable. A press focuses the nearest focusable element under it, or clears the focus.
        FUNKGUI_UI_FLUENT(Element, focusable, (bool on = true), (on));
        FUNKGUI_UI_FLUENT(Element, tabIndex, (int n), (n));
        // textInput(): while this element has the focus the View asks the host for text input (Panel::wantsTextInput:
        // an input method, an on-screen keyboard); otherwise it answers false. caretRect(): where the caret is,
        // relative to the element's border box, for an input method's candidate window (Panel::textInputRect); the
        // element's border box when not given. Also makes the element focusable.
        FUNKGUI_UI_FLUENT(Element, textInput, (bool on = true), (on));
        FUNKGUI_UI_FLUENT(Element, caretRect, (const Rect& local), (local));

        // ---- accessibility ----------------------------------------------------------------------------------------
        // An element with a role is listed by View::accessibility() (title = label, or the text of its descendants);
        // a text() with no ancestor that has a role is listed as staticText.
        FUNKGUI_UI_FLUENT(Element, role, (A11yRole r), (r));
        FUNKGUI_UI_FLUENT(Element, label, (std::string text), (std::move(text)));
        FUNKGUI_UI_FLUENT(Element, a11yValue, (std::string text), (std::move(text)));
        // FIX-UI-C: the value without a copy per build: fn runs only when View::accessibility() lists the element (a
        // host asks after a11yRevision() changes or when an assistive technology reads it), never during a build or a
        // draw. It lives in the tree like a handler (until the next rebuild) and must only read: it may not change the
        // View or the application's model. Set, it is the value (a11yValue() is ignored).
        FUNKGUI_UI_FLUENT(Element, a11yValueFn, (std::function<std::string()> fn), (std::move(fn)));
        // FIX-UI-D (REVIEW-E F7): listed with A11yItem::readOnly (an editable role that cannot be edited now: a read-only
        // text field or editor). A text() without a role is read-only whatever this says.
        FUNKGUI_UI_FLUENT(Element, a11yReadOnly, (bool on = true), (on));
        FUNKGUI_UI_FLUENT(Element, a11yRange, (double v, double lo, double hi, double step = 0.0), (v, lo, hi, step));   // A11yItem's value interface

        // ---- UI-COMPONENTS: tooltips, enter transitions, animation ----------------------------------------------------
        // tooltip(): while the pointer rests on the element (or a descendant without a tooltip of its own) for the
        // `tooltipDelay` token's seconds (0.5 by default) the View shows the text in a `tooltip` element on its overlay
        // layer, below the element (above it when there is no room), kept inside the view; a press, a key, the wheel or
        // the pointer leaving hides it. Styled by the sheets' `tooltip` rules (ui/Components.h).
        FUNKGUI_UI_FLUENT(Element, tooltip, (std::string text), (std::move(text)));
        // appear(): an enter transition (ui/Transition.h). When the element is new in the tree, it starts at its style
        // refined by `from` (f runs at once on an empty Style; its paint properties count: opacity, translate, colours)
        // and transitions to its style over `seconds`. "New" is by identity (id(), key(), else type and position): an
        // element without an id or key is new again whenever a sibling before it comes or goes. A restyle while it
        // plays (a :hover) does not cut it short (v0.29.0). In a virtualList, rows are new whenever they scroll in: the
        // list plays a row's own appear() only for its first rows and for rows added at the end (Components.h).
        template <class F>
            requires std::is_invocable_v<F&, Style&>
        Element&& appear(float seconds, F&& f, Easing e = Easing::easeOut) &&
        {
            return std::move(appear(seconds, std::forward<F>(f), e));
        }
        template <class F>
            requires std::is_invocable_v<F&, Style&>
        Element& appear(float seconds, F&& f, Easing e = Easing::easeOut) &
        {
            Style st;
            f(st);
            return appear(seconds, st, e);
        }
        FUNKGUI_UI_FLUENT(Element, appear, (float seconds, const Style& from, Easing e = Easing::easeOut), (seconds, from, e));
        // animate(): the element's paint changes with time alone (a canvas() callback reading PaintInfo::time, a
        // blinking caret, a spinner). period 0: it repaints every tick and keeps wantsFullRate() true while displayed;
        // period > 0: it repaints whenever floor((View::time() - origin) / period) changes, without full rate (a caret
        // blinking at a host's idle rate).
        FUNKGUI_UI_FLUENT(Element, animate, (float period = 0.0f, double origin = 0.0), (period, origin));

        // ---- content ---------------------------------------------------------------------------------------------
        FUNKGUI_UI_FLUENT(Element, objectFit, (ObjectFit f), (f));            // image()
        FUNKGUI_UI_FLUENT(Element, imageId, (uint32_t id), (id));              // image(): the picture (canvas/Images.h)
        FUNKGUI_UI_FLUENT(Element, textContent, (std::string s), (std::move(s)));        // text(): its text
        FUNKGUI_UI_FLUENT(Element, paint, (PaintFn f), (std::move(f)));                  // canvas(): the callback
        FUNKGUI_UI_FLUENT(Element, measure, (MeasureFunc f), (std::move(f)));            // canvas() (and any leaf): its content size
        FUNKGUI_UI_FLUENT(Element, intrinsicSize, (float w, float h), (w, h));   // canvas(): a fixed content size (instead of measure())

        // ---- reading back (tests, components) ---------------------------------------------------------------------
        ElementKind kind() const;
        std::string_view idName() const;
        std::string_view typeName() const;
        const std::string& textValue() const;
        bool   hasClass(std::string_view name) const;
        size_t childCount() const;
        const Element& childAt(size_t i) const;

        detail::ElementData* data() const noexcept { return d_; }   // internal: the View reads the tree through it
        detail::ElementData& mut();                                 // internal: allocates the storage when absent

        enum class Slot : uint8_t
        {
            click, doubleClick, contextMenu, mouseDown, mouseUp, mouseMove, mouseEnter, mouseLeave, wheel, keyDown,
            textInput, focus, blur, dragStart, drag, dragEnd, filesDropped, keyUp, composition, scroll, tick, count
        };

    private:
        template <class E, class F>
        Element& bind(Slot s, F&& f)
        {
            return on(s, detail::handler<E>(std::forward<F>(f)));
        }
        template <class F>
        Element& refineWith(State s, F&& f)
        {
            Style st;
            f(st);
            return refine(s, st);
        }
        Element& on(Slot, std::function<void(const ClickEvent&)>);
        Element& on(Slot, std::function<void(const MouseEvent&)>);
        Element& on(Slot, std::function<void(const MouseWheelEvent&)>);
        Element& on(Slot, std::function<void(const KeyboardEvent&)>);
        Element& on(Slot, std::function<void(const CompositionEvent&)>);
        Element& on(Slot, std::function<void(const TextInputEvent&)>);
        Element& on(Slot, std::function<void(const FocusEvent&)>);
        Element& on(Slot, std::function<void(const DragEvent&)>);
        Element& on(Slot, std::function<void(const DropEvent&)>);
        Element& on(Slot, std::function<void(const ScrollEvent&)>);
        Element& on(Slot, std::function<void(const TickEvent&)>);

        friend struct detail::ElementAccess;
        detail::ElementData* d_ = nullptr;
    };

    // The element functions. Outside a ui::View (which has its own members of these names), write ui::text(…) when
    // `using namespace funkgui;` is also in force: funkgui::text is a namespace. ui::label(…) (ui/Components.h) is the
    // same text() under a name that never clashes, for free functions that build components.
    Element div();
    Element text(std::string content);
    Element image(uint32_t imageId);                 // a picture of funkgui::images; its texels are logical px
    // A media::Picture's picture (its id; the Picture must keep it registered while the element is drawn).
    Element image(const media::Picture& picture);
    // An animated picture (a GIF): the View advances it each tick while it is in the tree, repaints when its frame
    // changes and wants full rate while it plays. The element keeps a pointer: the AnimatedPicture must outlive every
    // build that uses it (until the next rebuild after it is dropped from the tree). One element per picture: two
    // elements over one AnimatedPicture show the same frame (it is advanced once per tick).
    Element image(media::AnimatedPicture& picture);
    // An SVG drawn sharp at its laid-out size and the frame's dpi (SvgPicture::idFor, called when the View lays out
    // and when the dpi changes; never in draw()), contained in the content box (xMidYMid meet). Its content size is
    // the document's in CSS px. A document that uses currentColor is tinted with the element's computed text colour.
    // The element keeps a pointer: the SvgPicture must outlive every build that uses it. The reference is non-const on
    // purpose: the View rasterises through it (SvgPicture::idFor and setTint update the picture's raster), so a const
    // overload would hide a mutation; a const helper that builds svg() elements takes the picture by non-const
    // reference (or a pointer member it does not own).
    Element svg(media::SvgPicture& picture);
    Element canvas(PaintFn paint);
    Element spacer();                                // flex: 1 1 0%

}

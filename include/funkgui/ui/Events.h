#pragma once

// The events a funkgui::ui element handles (v0.29.0; ui/Element.h's on…() setters, dispatched by ui::View).
//
// - Every event derives from ui::Event: stopPropagation() ends the bubbling after the handler that calls it (the
//   handlers of the current element still run: there is one per kind), preventDefault() cancels the View's default
//   action where there is one (a wheel's scrolling, Tab's focus move, Enter or Space clicking a focused element, a
//   key's text input). Both are callable on the `const&` a handler receives: the flags are the dispatcher's.
// - Positions: `local` is relative to the border box of the element whose handler runs (it changes as the event
//   bubbles), `view` to the View's origin; both logical px, with scrolling applied (what is under the pointer).
//   `bounds` is that element's border box in view px.
// - The names differ from funkgui's host structs (funkgui::WheelEvent, funkgui::KeyEvent) on purpose: code that says
//   `using namespace funkgui; using namespace funkgui::ui;` sees no ambiguity.

#include <funkgui/core/Geometry.h>
#include <funkgui/panel/Input.h>

#include <cstdint>
#include <string>
#include <vector>

namespace funkgui::ui
{
    class Event
    {
    public:
        Rect bounds{};                               // the current element's border box, view px
        bool disabled = false;                       // UI-COMPONENTS: the current element is disabled (only pointer
                                                     // moves, enter/leave and the wheel reach a disabled element)

        void stopPropagation() const noexcept { stopped_ = true; }
        void preventDefault() const noexcept { prevented_ = true; }
        bool propagationStopped() const noexcept { return stopped_; }
        bool defaultPrevented() const noexcept { return prevented_; }

    private:
        mutable bool stopped_ = false;
        mutable bool prevented_ = false;
    };

    // A pointer's place and buttons, shared by the pointer events.
    struct PointerFields
    {
        Point  local{}, view{};
        Mods   mods{};
        Button button = Button::left;
        int    clicks = 1;                           // 2 on the second press of a double click
    };

    // onClick: a left press and release on the element (the release over it or a descendant; a drag that a drag
    // handler took is no click), or Enter / Space on the focused element, or an accessibility press/toggle (then
    // keyboard is true and the positions are the element's centre). Bubbles.
    struct ClickEvent : Event, PointerFields
    {
        bool keyboard = false;                       // Enter, Space or an assistive technology, not a pointer
    };

    // onMouseDown/Up/Move, onDoubleClick, onContextMenu (a right press or a ctrl press: `popup`), onMouseEnter/Leave.
    // Enter and leave do not bubble (CSS's mouseenter/mouseleave): each element on the hovered chain gets its own.
    struct MouseEvent : Event, PointerFields
    {
        bool popup = false;
    };

    // onWheel: the host's wheel deltas (funkgui::WheelEvent: JUCE's units); bubbles before the View scrolls the nearest
    // scroll container that can still move (preventDefault() keeps it still).
    struct MouseWheelEvent : Event
    {
        Point local{}, view{};
        float dx = 0.0f, dy = 0.0f;
        bool  smooth = false;
        Mods  mods{};
        // FIX-UI-C (REVIEW-C #12): whole notches this event completes, for a control that steps (a slider): a notched
        // wheel's delta in notches (scroll::kWheelNotch each, at least one per event), and for smooth deltas the
        // View's running sum over the events that reached the same element (in kWheelNotch units; the remainder is
        // kept, and dropped when the wheel moves to another element or turns). Signs follow dy and dx.
        int   notches = 0, notchesX = 0;
    };

    // onKeyDown: every key the host sends, to the focused element first (the root when nothing has focus), bubbling.
    // onKeyUp: a key released (the desktop hosts only: Panel::keyUp), routed the same way.
    struct KeyboardEvent : Event
    {
        Key      key = Key::character;
        char32_t ch = 0;                             // the character for Key::character
        Mods     mods{};
        bool     repeat = false;                     // held and repeated by the system (desktop)
    };
    using KeyDownEvent = KeyboardEvent;
    using KeyUpEvent = KeyboardEvent;

    // onTextInput: a typed character (Key::character without cmd or ctrl, and Key::space as U+0020), after onKeyDown
    // and unless a key handler prevented its default. Bubbles from the focused element.
    struct TextInputEvent : Event
    {
        char32_t ch = 0;
        std::string utf8() const;                    // ch encoded as UTF-8
    };

    // onTextComposition: an input method's text in progress (funkgui::TextComposition: empty text = it ended), to the
    // focused element, bubbling. Committed text arrives as onTextInput.
    struct CompositionEvent : Event
    {
        std::string text;
        int cursor = -1, selection = -1;
    };

    // onFocus / onBlur: to the element alone (no bubbling). keyboard: Tab, Shift+Tab or a focus() while the last input
    // was the keyboard (that is when :focus-visible applies).
    struct FocusEvent : Event
    {
        bool keyboard = false;
    };

    // onDragStart / onDrag / onDragEnd: the pointer pressed on the element (or a descendant) and moved. The nearest
    // element from the pressed one up that has any drag handler owns the drag and gets all three (no bubbling), with
    // the pointer captured until the release. start* is where the press was, delta = view - startView.
    struct DragEvent : Event, PointerFields
    {
        Point startLocal{}, startView{}, delta{};
    };

    // onFilesDropped: files dropped from the desktop onto the element; bubbles. The View says it takes a drag of files
    // when any element in it has this handler.
    struct DropEvent : Event
    {
        Point local{}, view{};
        std::vector<std::string> paths;
    };

    // onScroll (UI-COMPONENTS): the element's scroll offset changed (the wheel, a scrollbar drag, scrollTo,
    // scrollIntoView, Tab, or a clamp after its content shrank). To the element alone, once the input event, tick or
    // command that moved it is over; `offset` is the new one (px scrolled, x and y). Like every handler it rebuilds the
    // View, which is how ui::virtualList builds the rows that came into view.
    struct ScrollEvent : Event
    {
        Point offset{};
    };

    // onTick (FIX-UI-C): the component tick hook. While an element with an onTick handler is displayed, the View calls
    // it once per tick, whatever the rate (before update() and the rebuild, under the dispatch guard: it may change
    // state, give commands, or call View::invalidate()). Unlike other handlers it neither rebuilds the View nor asks for
    // full rate by itself: call invalidate() when what it changed is read by build(), and View::requestFrame() on every
    // tick it needs the next one soon (an auto-scroll while a drag holds the pointer past an edge); a handler that only
    // keeps a clock up to date (a caret blink, repainted by Element::animate(period)) runs at the host's idle rate.
    // Not called for a disabled element. `dt` is the tick's own (not scaled by funkgui::ease::timeScale(): a drag's
    // auto-scroll still moves at time scale 0).
    struct TickEvent : Event
    {
        float  dt = 0.0f;                            // the tick's seconds (>= 0)
        double time = 0.0;                           // View::time() after this tick's dt
    };
}

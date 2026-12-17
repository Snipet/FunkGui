#pragma once

// Transitions and animation for funkgui::ui (v0.29.0): the easing curves, and the transition a style asks for.
// Everything moves with ui::View::tick(dt) only (no clock is read), so with a fixed dt a HeadlessHost settles in an
// exact number of frames.
//
// CSS-like transitions (Style.h's `transition`, set by Styled::transition(seconds, easing, delay) on an element, a
// state refinement or a style-sheet rule: `sheet.rule("button").transition(0.12f)`)
// - When an element's own computed paint properties change between two styles of it (a hover, a press, a focus, a class
//   or :checked flip after a rebuild, a token or theme swap), each interpolable paint property moves from the value it
//   shows now to the new one over `seconds`, after `delay`, along `easing`, as CSS's `transition: all`. The transition
//   is the one the NEW style names (CSS's rule); a style without one switches at once.
// - Interpolated (Style::transitions()): background colour and gradient, border colours, corner radii, opacity, box
//   shadows, the outline's width, offset and colour, the text colour, translate. Everything else switches at once:
//   discrete paint properties (cursor, z-index, visibility, pointer-events) and every layout-affecting property (sizes,
//   padding, margins, flex factors, borders' widths, font size and the other text metrics). A layout change is one
//   relayout, so hit-testing and scrolling stay exact; animate a size with BuildContext::tween() instead.
// - Inherited properties the element does not set itself (a text's colour from its button) are not transitioned on
//   their own: they follow the parent's value as it moves.
// - An interrupted transition starts from the value shown at that moment. A transition finishes on the tick at which
//   the time since it started (the sum of the ticks' dt, in double) reaches delay + seconds; that tick shows the end
//   value exactly. seconds and delay are multiplied by funkgui::ease::timeScale() (0: no animation).
// - While any transition moves, the View restyles each tick (no rebuild), wantsFullRate() is true and needsDraw() too.
//   While transitions only wait out their delays, nothing is restyled or repainted and
//   wantsFullRate() stays false: the ticks a host gives at its idle rate (12 a second in FunkGui's hosts) advance the
//   delay, and the tick that passes it starts the motion (at the progress the elapsed time gives) and the full rate.
// - Element::appear(seconds, from) is the enter transition: an element that is new in the tree (its identity was not
//   in the last build) starts at its style refined by `from` (paint properties) and transitions to its style. Exit
//   transitions (a removed element animating out) are not provided: a removed element is gone at the rebuild.
//   v0.29.0: a restyle while a transition moves (a :hover over an element that is appearing) keeps what was moving
//   moving, from the value shown: with a transition of the element's own, every property moving or changed restarts
//   over that transition; without one, what changed switches at once and the rest goes on with its own clock. One
//   that had a transition (its style before the change named one) and loses it, or keeps it while timeScale() is 0,
//   stops everything at once at the new style, an appear() included. A rebuild that only removes the transition
//   changes nothing that shows; the next change is then one of an element without one.
//
// Imperative values: BuildContext::tween(key, target, seconds, easing) and spring(key, target, …) (ui/View.h) return
// the animated value at each build and keep the View rebuilding while it moves.

#include <cstdint>

namespace funkgui::ui
{
    // CSS's named timing functions (cubic-bezier curves), plus linear.
    enum class Easing : uint8_t { linear, ease, easeIn, easeOut, easeInOut };

    // The eased progress for t in 0..1 (clamped): exactly 0 at 0 and exactly 1 at 1. The cubic-bezier curves are solved
    // for x by a fixed number of bisection steps (deterministic, the same on every platform).
    float easeValue(Easing e, float t) noexcept;

    // What Styled::transition() stores in Style::transition (plain data).
    struct TransitionSpec
    {
        float  seconds = 0.0f;                       // 0: no transition
        float  delay = 0.0f;
        Easing easing = Easing::ease;

        constexpr bool operator==(const TransitionSpec& o) const noexcept
        {
            return seconds == o.seconds && delay == o.delay && easing == o.easing;
        }
        constexpr bool active() const noexcept { return seconds > 0.0f || delay > 0.0f; }
    };
}

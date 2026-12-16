#pragma once

// ui::View (v0.29.0): a funkgui::Panel whose picture is an element tree (ui/Element.h) that a build() function
// returns, styled by style sheets (ui/StyleSheet.h), laid out by ui::LayoutTree and painted through the Canvas. It
// runs under every host unchanged: HeadlessHost (tests), DesktopHost, WebHost and JUCE's EditorHost.
//
//   class Counter final : public View
//   {
//       int count = 0;
//       Element build(BuildContext& cx) override
//       {
//           return div().p(16).gap(12).sizeFull().bg(cx.theme().ground)
//               .child(text("Count: " + std::to_string(count)).textSize(18))
//               .child(div().id("inc").px(12).py(6).rounded(6).bg(rgb(0x2563eb)).child("Increment")
//                          .onClick([this] { ++count; }));
//       }
//   };
//
// The cycle
// - build() runs once at attach() and then only when something asked for it: invalidate(), any element handler that
//   ran (the View rebuilds once the event's dispatch is over), a resize, a theme change (HostServices::themeIndex()),
//   a token change in a style sheet the View reads (its own, global(), defaults(); checked each tick: build() may read
//   cx.tokens()). A rule added or edited in one of those sheets restyles without a rebuild. invalidate() from anywhere
//   else takes effect at the next tick() or input event (flush() forces it). Between rebuilds nothing is rebuilt: a
//   hover, press or focus change restyles only the elements whose state changed (their descendants too when a sheet
//   has a selector with a state left of its last compound, `.row:hover .cell`, or an inherited property changed), and
//   lays out again only if a layout property changed; a scroll moves the scrolled subtree only. An idle View answers
//   needsDraw() false so hosts skip the frame; wantsFullRate() is true only while requestFrame() asked for the next
//   frame (animations) or an animated image plays.
// - tick(dt) checks the theme and the sheets, advances time, transitions and tweens, runs a pending rebuild that
//   invalidate() asked for from outside the View's own callbacks (FIX-UI-D: before any onTick handler, so none runs on
//   a tree whose model went), calls the onTick handlers and update(dt), then rebuilds if asked to, then advances media
//   (so nothing reads a picture the application dropped before invalidate()). draw() only reads the retained tree: it
//   never builds, lays out, changes state or reads a media object (the ids it draws were taken at the last tick or
//   layout).
// - Callbacks and the model (FIX-UI-D, REVIEW-F #1): drop a model object, then invalidate(); from then on no callback
//   stored on an element of the old tree runs. An invalidate() from outside the View's own dispatch (a timer, a reply,
//   another window's handler, App::post) marks the tree stale until the rebuild: the next tick() rebuilds before its
//   onTick handlers, every input event, command and a11y action rebuilds before it dispatches, accessibility() answers
//   each element's last a11yValueFn value (its a11yValue when none was taken) without calling it, a draw() leaves the
//   canvas() callbacks out and keeps needsDraw() true, and wantsFullRate() is true so the host ticks soon. Handlers of
//   one dispatch (one event's bubbling, one tick's onTick pass) all run on the tree that dispatch started with: a
//   handler must not free what a later handler of the same dispatch reads (invalidate() is enough for the next one).
// - No handler is ever freed while it runs (FIX-UI-B): every user callback the View calls (element handlers, a
//   command's or the focus trap's focus/blur, onDismiss, onScroll, a11y actions, canvas() and measure callbacks, rule
//   functions, onLayout) runs with the View marked busy, and a flush(), resize() or rebuild it asks for is done after
//   it returns. A build() that throws leaves the View usable (the exception propagates; the old tree stays).
// - Depth: the levels the layout engine lays out are kept, ui::kMaxDepth (128, ui/Layout.h; the root is level 0, an
//   overlay's root level 1); elements nested deeper are left out of the tree (not laid out, painted or hit-tested;
//   ViewStats::tooDeep counts them), so no tree pass recurses deeper than that on a small (e.g. a plug-in's) stack.
// - The root element is laid out in the View's logical size (its width and height default to auto: width fills the
//   View, height is its content's; use sizeFull() to fill both). Edges are snapped to whole logical px
//   (ViewOptions::layoutGrid).
// - The root inherits the text colour ink100 of the theme, and fontSize 13 (TextStyle's).
//
// Retained state is matched by element identity (ui/Element.h: id, key, else type and position): hover, press,
// focus, scroll offsets, the last bounds and user state (state<T>) survive rebuilds while their element exists, and
// are dropped when it disappears. A focused or pressed element that disappears loses focus or its press silently (no
// blur or mouse-up handler can run: its handlers are gone).
//
// Input (ui/Events.h for the events)
// - Hit-testing is the paint order reversed; an element with pointerEvents none or visibility hidden is not hit (its
//   children may be), and a clip (overflow hidden or scroll) hides what lies outside it. Hit boxes are border boxes
//   (rounded corners are not cut out).
// - Hover is the hovered element and its ancestors (CSS's :hover); onMouseEnter/Leave fire as the chain changes. When
//   the content moves under a pointer that is inside the View (a wheel scroll, a rebuild, a layout, a restyle that
//   moves boxes: translate, visibility), the hover is hit-tested again at once (a trackpad sends no move while it
//   scrolls). FIX-UI-D: after a layout or such a restyle, once per event or tick, so a :hover style that moves its
//   element from under the pointer settles (on the element now there) instead of alternating.
// - A left, middle or right press sets :active on the pressed element and its ancestors, focuses the nearest focusable
//   element from it up (or clears the focus), fires onMouseDown (and onContextMenu for a popup press) and captures the
//   pointer: moves go to the pressed element (onMouseMove) and, once it moves, to the drag owner (Events.h DragEvent)
//   until the release, which fires onMouseUp, onDragEnd, and onClick when the release is over the pressed element and
//   no drag owner took the gesture (left button only).
// - The wheel goes to the element under the pointer (onWheel, bubbling); unless prevented, the nearest scroll
//   container (overflow scroll) from there up that can still move in the wheel's direction scrolls
//   (funkgui::scroll::wheelPx with the container's line height as a row; Shift turns a vertical wheel horizontal).
//   Offsets are clamped to the content (Layout.h scrollSize); scrolling is immediate. A wheel delta or scrollTo()
//   coordinate that is not finite is ignored.
// - Keys go to the focused element (the root when none) and bubble. Unless prevented: Tab and Shift+Tab move the focus
//   in Tab order (Element::tabIndex), Enter and Space click a focused element that has onClick, and a typed character
//   becomes onTextInput. key() answers true when a handler stopped or prevented the event, a text-input handler ran,
//   or a default action happened, so a host keeps the other keys. keyUp() (desktop hosts) goes the same way to
//   onKeyUp. wantsTextInput() is true while the focused element has Element::textInput(); textInputRect() is its
//   caretRect() (else its border box); an input method's composition goes to onTextComposition.
// - Scroll containers draw a thin overlay scrollbar per scrollable axis whose content overflows (scroll.h's look); its
//   thumb can be dragged.
//
// Painting (document order; among siblings CSS's simple stacking: negative z-index, in-flow, absolutely positioned,
// positive z-index ascending; each child's subtree paints within it, there are no stacking contexts across levels)
// - A box paints its shadows, background colour, background gradient, border, outline, then its content and children.
//   A uniform border (one width and colour) is the rrect's own border, following the radii; sides that differ are four
//   edge rectangles and ignore the radii. Corner radii are clamped as Canvas::rrect4 clamps them.
// - opacity multiplies down the subtree into every colour's alpha (there is no offscreen group: overlapping children of
//   a translucent parent show through each other, where CSS would composite the group first). A canvas() callback is
//   given the product in PaintInfo::opacity.
// - overflow hidden or scroll clips the children to the padding box (a rectangle: rounded corners are not clipped),
//   snapped to device px. Canvas::kMaxClips (8) clips nest; a container deeper than that does not clip (Canvas ignores
//   the push), and hit-testing honours the same eight.
// - Text wraps at spaces and line feeds to the content width (whiteSpace nowrap: one line, a line feed is a space),
//   collapses runs of spaces, and does not break inside a word (a long word overflows). whiteSpace pre keeps every
//   space, breaks only at line feeds (a trailing one makes no empty line) and never at the width, and turns a tab into
//   the spaces that reach the next tab stop: stops every 8 space advances from the line's start (CSS's tab-size 8;
//   exact for a face whose space divides the stop, else to the nearest space). textAlign aligns each line;
//   lineHeight sets the line box (auto: the font's own); baselines sit on device px. textOverflow ellipsis cuts each
//   overflowing line with an ellipsis (text::fitEllipsis); a text with ellipsis can shrink to the ellipsis' width in a
//   flex row (CSS would also need overflow hidden or min-width 0). Measured with text::width through the style's
//   TextStyle.
// - Media: an image(AnimatedPicture&) in the tree is advanced by tick() (once per picture), repaints when its frame
//   changes and keeps wantsFullRate() true while it plays; svg(SvgPicture&) gets its raster from SvgPicture's
//   per-variant idFor(w, h, dpi, tint): each element its own variant (its content box at the frame's dpi, tinted
//   with its text colour when the document uses currentColor), so one SvgPicture in several elements of different
//   sizes and colours draws each correctly and rasterises each variant once. FIX-UI-D: while that colour moves in a
//   transition (the element's or an ancestor's it inherits), the raster takes the transition's end colour at once (no
//   raster per in-between colour); the variants a View shows are pinned for as long as it shows them
//   (SvgPicture::pinVariant), so a picture shown by several Views keeps each View's, and the rest stay within
//   SvgPicture::kMaxVariants. The View asks after a build, a layout,
//   a restyle of that element, and when the frame's dpi changes (the dpi the last draw() saw, taken at the next tick;
//   2 until a frame was drawn), never in draw() and never on a scroll. A picture must outlive the trees that show it:
//   drop it from your model, invalidate(), and destroy it after the next tick (or flush()).
// - image(): the picture fitted to the content box by objectFit (cropping through the image's uv), its corners the
//   top-left radius, at the inherited opacity. Its content size is the picture's texels as logical px.
// - The default keyboard-focus indication is an outline (Style::outline) from a built-in `*:focus-visible` rule: 2 px
//   in the `focus` token (the theme's accent), 2 px outside the border box. :focus-visible holds for focus gained by
//   the keyboard (Tab), not by a press. The focused element's outline (any outline it has) is painted after the rest
//   of its layer (the tree, or its overlay), so a later sibling does not cover it and an overflow-hidden ancestor
//   does not cut it: it is clipped only to its nearest clip grown by the outline's reach (and to the view). Other
//   elements' outlines paint with their box.
// - Culling: a subtree whose bounds (border boxes grown by shadows and outlines, text that overflows, children that
//   overflow an unclipped parent) miss the clip it is seen through or the view records nothing, and is not
//   hit-tested: a long list records its visible rows only. A canvas() callback is assumed to draw within 32 px of its
//   element's border box (outside that it may be culled with the element).
// - Cursor: the computed `cursor` (inherited) of the hovered element, or the pressed one during a press.
//
// Overlays (UI-COMPONENTS): BuildContext::overlay(element, options), called inside build(), puts an element on the
// View's overlay layer for that build: painted above the whole tree (in call order, the last on top; a tooltip above
// all), hit-tested before it, laid out on its own in the View's size as an absolutely positioned box (its insets are
// view px; with a placement, it is placed beside its anchor instead and kept inside the view). An overlay is part of
// the tree in every other way (identity, state, events, focus, styles, a11y; it has no parent, so it inherits from the
// root's defaults, not from the tree). OverlayOptions: light dismiss (a press outside it and outside its anchor, and
// Escape, call onDismiss) and a focus trap (Tab stays inside; when it opens the focus moves to its first focusable
// element, when it closes the focus goes back to where it was, if that element still exists). ui/Components.h builds
// tooltip, popover, modal and dialog on it.
// FIX-UI-C: an anchor may be an element of another overlay (a tooltip on a dialog's button, a popover in a popover):
// overlays are placed after the tree in dependency order (an anchor's overlay first, whatever order build() called
// them in). For light dismiss a press is inside an overlay when it hits it, or an overlay whose chain of anchors leads
// into it (a nested popover), or an overlay above it that has no anchor element; so a press in a nested popover keeps
// its parents open. In the Tab order an overlay's elements come right after its anchor's subtree (overlays without an
// anchor element after the whole tree); a focus trap keeps Tab inside its overlay and the overlays nested in it.
//
// Fonts (FIX-UI-D, REVIEW-F #4): when fonts::generation() moved since the last layout (a fallback set, a face
// unloaded, the atlas rebuilt), the next tick() lays the tree out again, so text measures with the faces as they are.
// Loading a face does not move it: a tree shows a face loaded later when a build names it.
// The root's (and each overlay's) inherited font is the `font` token (a face id of text/Fonts.h) when a sheet
// sets it, else the View's default face (ViewOptions::font, setDefaultFont(); 0, the bundled face, by default):
// `StyleSheet::global().set("font", float(fonts::find("Inter")))` sets a whole application's face, and
// `ViewOptions().defaultFont(id)` one View's in a way no token swap undoes.
// Element::font(id) and a rule's font(id) set a subtree's, inherited down as CSS's font-family.
//
// Time (UI-COMPONENTS): time() is the sum of every tick's dt; transitions (ui/Transition.h), tweens and springs, caret
// blinks and tooltip delays all advance with it. wantsFullRate() is also true while a transition, tween or spring
// moves (not while a transition only waits out its delay: FIX-UI-C), an animate(0) element can be seen (displayed,
// not transparent, inside the view and its clips, not wholly under an opaque overlay: FIX-UI-C; an animate(period)
// one repaints only then too).
//
// Accessibility: accessibility() lists every displayed element with a role (and text() not inside one) with a stable
// id (from its identity), its bounds, title (label, else its descendants' text), value, range, checked and enabled
// states. a11yAction press or toggle clicks the element, focus focuses it, and the rest go to onA11yAction (FIX-UI-C:
// showMenu on an element without one clicks it, so a select opens its menu at its own box). A value set with
// Element::a11yValueFn is asked for here, when accessibility() lists the element. Disabled is inherited (Element.h).

#include <funkgui/core/Geometry.h>
#include <funkgui/core/Theme.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/StyleSheet.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    class View;

    // Where an overlay goes (OverlayOptions::placement): beside its anchor, flipped to the other side when it does not
    // fit there and does on the other, then moved inside the view. none: where its own insets put it.
    enum class Placement : uint8_t { none, below, above, right, left };
    enum class PlaceAlign : uint8_t { start, centre, end };   // along the anchor's edge

    struct OverlayOptions
    {
        std::string anchorId{};                      // the element whose border box anchors it (after this build's layout)
        Rect        anchor{};                        // else this rectangle, view px
        Placement   placement = Placement::none;
        PlaceAlign  align = PlaceAlign::start;
        float       gap = 4.0f;                      // px between the anchor and the overlay
        bool        dismissOnEscape = false;         // Escape that no handler prevented calls onDismiss
        bool        dismissOnOutsidePress = false;   // a press outside it and its anchor calls onDismiss (the press
                                                     // goes on to what it hit)
        bool        trapFocus = false;               // Tab cycles inside; focus moves in when it opens, back when it closes
        std::function<void()> onDismiss{};
    };

    // Every member has a default, so designated initialisers name only what they change
    // (`ViewOptions{ .width = 1200, .height = 660, .minWidth = 420 }`), and the fluent form reads
    // `ViewOptions().size(1200, 660).minSize(420, 320)` (`.fixed()` for a View that is not resizable).
    // A plug-in editor (JUCE's EditorHost) takes resizable, the minimum and the size from here: set minWidth/minHeight
    // to the smallest size the layout still works at (and the host's EditorConfig maximum, if any), or fixed() for an
    // editor of one size.
    struct ViewOptions
    {
        static constexpr int kDefaultMinSize = 100;  // FIX-UI-B: what a minimum of 0 means (below)

        int   width = 640, height = 480;             // the logical size it opens at
        int   minWidth = 0, minHeight = 0;           // a resizable View's minimum (0: the smaller of the opening size
                                                     // and kDefaultMinSize px)
        bool  resizable = true;
        float layoutGrid = 1.0f;                     // edges snap to 1 / layoutGrid logical px (2: a 2x device grid;
                                                     // 0: unsnapped)
        uint16_t font = 0;                           // FIX-UI-C: the default face (text/Fonts.h id; 0 the bundled one),
                                                     // used when no sheet sets the `font` token; survives token swaps

        ViewOptions& size(int w, int h) noexcept { width = w; height = h; return *this; }
        ViewOptions& defaultFont(uint16_t faceId) noexcept { font = faceId; return *this; }
        ViewOptions& minSize(int w, int h) noexcept { minWidth = w; minHeight = h; return *this; }
        ViewOptions& fixed() noexcept { resizable = false; return *this; }
        ViewOptions& grid(float g) noexcept { layoutGrid = g; return *this; }
    };

    // What a View counts (tests, profiling). It counts work and times nothing: to time a rebuild, a hover or a draw,
    // measure the HeadlessHost call with std::chrono::steady_clock (README, "Testing an application").
    struct ViewStats
    {
        uint64_t builds = 0, restyles = 0, layouts = 0, draws = 0;
        uint32_t nodes = 0;                          // elements in the last build
        // FIX-UI-B
        uint64_t droppedCommands = 0;                // focus/scroll commands whose element no build after them had
        uint64_t refusedRules = 0;                   // StyleSheet::rule() calls refused inside build()
        uint32_t tooDeep = 0;                        // elements of the last build nested deeper than ui::kMaxDepth
                                                     // levels (128), left out with their subtrees
        uint32_t restyledNodes = 0;                  // nodes the last restyle computed (all after a build)
        uint32_t painted = 0, culled = 0;            // the last draw(): subtrees painted, subtrees skipped as unseen
    };

    namespace detail
    {
        // One distinct object per type: its address is the type's identity for state<T>(). Not const: a linker that
        // folds identical read-only data (MSVC /OPT:ICF, lld --icf=all) could give two types' constant tags one address
        // (REVIEW-A #16); writable data is never folded.
        template <class T>
        struct TypeTag
        {
            static inline char tag = 0;
        };
    }

    // The build() function's view of its View, and the way components reach it. It belongs to the View and lives as
    // long as it does, so a handler may capture it by reference. Every query and command is the View's own (below).
    class BuildContext
    {
    public:
        explicit BuildContext(View& v) noexcept : view_(&v) {}

        View&           view() const noexcept { return *view_; }
        const Theme&    theme() const;               // Theme::byIndex(host().themeIndex())
        int             themeIndex() const;
        Size            viewSize() const;            // the View's logical size
        HostServices&   host() const;                // menus, clipboard, file chooser, nowSeconds()
        StyleSheet&     sheet() const;               // the View's own sheet
        const Tokens&   tokens() const;              // the merged tokens (StyleSheet.h)

        bool  isHovered(std::string_view id) const;
        bool  isActive(std::string_view id) const;
        bool  isFocused(std::string_view id) const;
        bool  isFocusVisible(std::string_view id) const;
        Point scrollOffset(std::string_view id) const;
        Rect  bounds(std::string_view id) const;     // inside build(): the last layout's (one build late; View::onLayout)

        void focus(std::string_view id) const;
        void blur() const;
        void scrollTo(std::string_view id, float x, float y) const;
        void scrollIntoView(std::string_view id) const;
        void invalidate() const;
        void requestFrame() const;

        template <class T, class Init>
        T& state(std::string_view id, Init&& init) const;
        template <class T>
        T& state(std::string_view id) const;

        // ---- UI-COMPONENTS ------------------------------------------------------------------------------------------
        double time() const;                         // View::time()
        // Puts `e` on the overlay layer for this build (see the top). Only inside build(); ignored elsewhere.
        void   overlay(Element e, OverlayOptions o = {}) const;
        // The value of an animated number (see ui/Transition.h). The first call for a key answers `target` at once;
        // when a later build passes another target, the value moves from where it is to it over `seconds` along
        // `easing`, and the View rebuilds each tick until it lands (exactly on the target). A key not asked for in a
        // build is forgotten after it. Keys are the View's own namespace (not element ids).
        float  tween(std::string_view key, float target, float seconds, Easing easing = Easing::easeInOut) const;
        // The same with a damped spring (stiffness and damping per unit mass), advanced by its exact solution over each
        // tick (FIX-UI-C, REVIEW-C #4: stable for any parameters); it lands when within 1e-3 of the target at a speed
        // below 1e-3 per second, and then snaps to it. Stiffness is clamped to 0.01 .. 1e6 and damping to 0 .. 1e6
        // (a non-finite or negative one takes its default); damping 0 (no friction: it would never settle) lands at
        // once; a spring still moving 20 s after its last new target, or whose state stops being finite, snaps.
        float  spring(std::string_view key, float target, float stiffness = 170.0f, float damping = 26.0f) const;

    private:
        View* view_;
    };

    class View : public Panel
    {
    public:
        explicit View(ViewOptions options = {});
        ~View() override;
        View(const View&) = delete;
        View& operator=(const View&) = delete;

        // ---- what a View implements --------------------------------------------------------------------------------
        virtual Element build(BuildContext& cx) = 0;
        virtual void    update(float /*dt*/) {}      // every tick, before a pending rebuild
        virtual void    onAttach() {}                // once, after the host attached the View, before the first build
        // FIX-UI-B: after each layout (a build's, or a restyle that changed a layout property; not a scroll), outside
        // any handler. bounds() answer this layout here; a View whose build() shows a size may invalidate() here, once,
        // when what it showed differs (the rebuild then runs at once, in the same tick or event).
        virtual void    onLayout() {}

        // ---- requests ----------------------------------------------------------------------------------------------
        void invalidate();                           // rebuild after the current dispatch or tick, else at the next one
                                                     // (tick or event; FIX-UI-D: before its callbacks, see the top)
        void requestFrame();                         // wantsFullRate() and needsDraw() true until the next tick
        void flush();                                // a pending rebuild now (not inside build() or a dispatch)

        // ---- style -------------------------------------------------------------------------------------------------
        StyleSheet& styleSheet();                    // the View's own sheet (edits restyle at the next tick)
        void        setStyleSheet(StyleSheet sheet);
        // FIX-UI-C: the face the root inherits when no sheet sets the `font` token (ViewOptions::font; rebuilds). A
        // token swap that drops `font` falls back to it, so an application's face survives a theme change.
        void        setDefaultFont(uint16_t faceId);
        uint16_t    defaultFont() const noexcept;

        // ---- retained state by id (false, {} or nullptr when no element in the tree has the id) -------------------
        bool  isHovered(std::string_view id) const;
        bool  isActive(std::string_view id) const;
        bool  isFocused(std::string_view id) const;
        bool  isFocusVisible(std::string_view id) const;
        Point scrollOffset(std::string_view id) const;    // px scrolled, x and y
        Rect  bounds(std::string_view id) const;          // its border box at the last layout, view px (scrolled);
                                                          // inside build() still the last layout's
        // FIX-UI-D: its content box (the border box less border and padding, as the layout resolved them; what a
        // canvas() callback is given), in bounds()' coordinates; an empty rectangle when no element has the id.
        Rect  contentBounds(std::string_view id) const;
        const Style* computedStyle(std::string_view id) const;
        std::string_view focusedId() const;              // the focused element's id ("" when it has none)

        // ---- commands -------------------------------------------------------------------------------------------------
        // Applied at once when the id is in the tree. Otherwise kept until a build completes after the call (so
        // `focus("field")` in a handler that makes the field, or before invalidate(), finds it), and then dropped
        // (ViewStats::droppedCommands) if that build has no such element either. A focus or blur replaces one still
        // waiting; inside build() a command is for the tree being built. Their focus/blur handlers run as an event's
        // do: a rebuild they ask for happens after them.
        // When an invalidate() is needed (FIX-UI-C, B2b #6): a command changes the View's own state (focus, scroll
        // offsets) and restyles and repaints by itself; it never rebuilds unless a focus/blur/scroll handler it fires
        // runs. So: inside an element handler nothing more is needed (any handler that runs rebuilds). Outside one (a
        // timer, App::post, another window, update(), a menu or file-chooser callback you wrote, onTick): a command
        // whose element exists needs nothing; focus(id)/scrollTo(id) for an element that your model change has yet to
        // create needs invalidate() too, or it waits for some later build (and is dropped after it); and a change to
        // the model that build() reads needs invalidate() in every case (the View cannot see your model). A build()
        // that shows a focus or scroll offset (isFocused(), scrollOffset()) is rebuilt by the handler the command
        // fires, if the element has one; otherwise invalidate() after the command.
        // FIX-UI-D (REVIEW-F #5): a focus() or blur() from an onFocus/onBlur handler waits until the focus change that
        // ran the handler has fired both its events, then runs in order; a chain of them is bounded (8 rounds), and
        // what is still asked for after it is dropped (ViewStats::droppedCommands).
        void focus(std::string_view id);
        void blur();
        void scrollTo(std::string_view id, float x, float y);   // clamped; a coordinate that is not finite: ignored
        void scrollIntoView(std::string_view id);              // the least scrolling of every scroll ancestor

        // ---- user state: T, made from init (what T is constructible from, else a function returning a T) the first
        // time. One T per id and type. It is kept while an element with this id is in the tree at the end of a build,
        // or that build asked for it (state<T>(id) called during it): it is destroyed at the end of the first build
        // that neither has the element nor asks for it. So a reference taken in build() stays valid for every handler
        // of the tree that build made, even when no element carries the id (FIX-UI-B, REVIEW-A #4).
        template <class T, class Init>
        T& state(std::string_view id, Init&& init)
        {
            if (void* p = findState(id, &detail::TypeTag<T>::tag))
                return *static_cast<T*>(p);
            T* made;
            if constexpr (std::is_constructible_v<T, Init&&>)
                made = new T(std::forward<Init>(init));
            else
                made = new T(init());
            addState(id, &detail::TypeTag<T>::tag, made, [](void* q) { delete static_cast<T*>(q); });
            return *made;
        }
        template <class T>
        T& state(std::string_view id)
        {
            if (void* p = findState(id, &detail::TypeTag<T>::tag))
                return *static_cast<T*>(p);
            T* made = new T();
            addState(id, &detail::TypeTag<T>::tag, made, [](void* q) { delete static_cast<T*>(q); });
            return *made;
        }

        // ---- the rest ----------------------------------------------------------------------------------------------
        HostServices*      host() const noexcept;    // nullptr before attach()
        const Theme&       theme() const;
        Size               viewSize() const;
        BuildContext&      context() noexcept;
        const ViewOptions& options() const noexcept;
        const ViewStats&   stats() const noexcept;
        // The merged tokens (theme, defaults(), global(), its own sheet) with the components' derived tokens filled
        // in where no sheet set them (surface, border, inputBg, …: ui::componentTokens, Components.h), so application
        // code reads the colours the components draw with.
        const Tokens&      tokens() const;
        double             time() const noexcept;    // UI-COMPONENTS: seconds ticked (the sum of tick(dt)'s dt)
        // UI-COMPONENTS: what BuildContext's overlay(), tween() and spring() call (the same rules).
        void  overlay(Element e, OverlayOptions o = {});
        float tween(std::string_view key, float target, float seconds, Easing easing = Easing::easeInOut);
        float spring(std::string_view key, float target, float stiffness = 170.0f, float damping = 26.0f);

        // ---- Panel ---------------------------------------------------------------------------------------------------
        void     attach(HostServices&) override;
        int      width() const override;
        int      height() const override;
        void     tick(float dt) override;
        void     draw(Canvas&, const Theme&) override;
        bool     wantsFullRate() const override;
        bool     needsDraw() const override;
        void     pointerMove(const PointerEvent&) override;
        void     pointerExit() override;
        void     pointerDown(const PointerEvent&) override;
        void     pointerDrag(const PointerEvent&) override;
        void     pointerUp(const PointerEvent&) override;
        void     doubleClick(const PointerEvent&) override;
        bool     wheel(const WheelEvent&) override;
        bool     key(const KeyEvent&) override;
        void     keyUp(const KeyEvent&) override;
        bool     wantsTextInput() const override;
        Rect     textInputRect() const override;
        void     textComposition(const TextComposition&) override;
        Cursor   cursor() const override;
        void     accessibility(std::vector<A11yItem>&) const override;
        uint32_t a11yRevision() const override;
        void     a11yAction(uint32_t id, A11yAction, double value = 0) override;
        void     closeGestures() override;
        bool     filesInterest(const std::vector<std::string>&) const override;
        void     filesDropped(const std::vector<std::string>&) override;
        void     filesDragEnter(const std::vector<std::string>&, float x, float y) override;
        void     filesDragMove(float x, float y) override;
        void     filesDragExit() override;
        bool     resizable() const override;
        int      minWidth() const override;
        int      minHeight() const override;
        void     resize(int w, int h) override;

        struct Impl;

    protected:
        // The element functions as members, so that `text(…)` in a View's build() is never ambiguous with the namespace
        // funkgui::text (ui/Element.h).
        static Element div() { return ui::div(); }
        static Element text(std::string content) { return ui::text(std::move(content)); }
        static Element image(uint32_t imageId) { return ui::image(imageId); }
        static Element image(const media::Picture& p) { return ui::image(p); }
        static Element image(media::AnimatedPicture& p) { return ui::image(p); }
        static Element svg(media::SvgPicture& p) { return ui::svg(p); }
        static Element canvas(PaintFn paint) { return ui::canvas(std::move(paint)); }
        static Element spacer() { return ui::spacer(); }

    private:
        void* findState(std::string_view id, const void* type) const;
        void  addState(std::string_view id, const void* type, void* p, void (*destroy)(void*));

        std::unique_ptr<Impl> impl_;
    };

    // ---- BuildContext, inline ------------------------------------------------------------------------------------

    inline const Theme& BuildContext::theme() const { return view_->theme(); }
    inline Size BuildContext::viewSize() const { return view_->viewSize(); }
    inline HostServices& BuildContext::host() const { return *view_->host(); }
    inline int BuildContext::themeIndex() const { return view_->host() != nullptr ? view_->host()->themeIndex() : 0; }
    inline StyleSheet& BuildContext::sheet() const { return view_->styleSheet(); }
    inline const Tokens& BuildContext::tokens() const { return view_->tokens(); }
    inline bool BuildContext::isHovered(std::string_view id) const { return view_->isHovered(id); }
    inline bool BuildContext::isActive(std::string_view id) const { return view_->isActive(id); }
    inline bool BuildContext::isFocused(std::string_view id) const { return view_->isFocused(id); }
    inline bool BuildContext::isFocusVisible(std::string_view id) const { return view_->isFocusVisible(id); }
    inline Point BuildContext::scrollOffset(std::string_view id) const { return view_->scrollOffset(id); }
    inline Rect BuildContext::bounds(std::string_view id) const { return view_->bounds(id); }
    inline void BuildContext::focus(std::string_view id) const { view_->focus(id); }
    inline void BuildContext::blur() const { view_->blur(); }
    inline void BuildContext::scrollTo(std::string_view id, float x, float y) const { view_->scrollTo(id, x, y); }
    inline void BuildContext::scrollIntoView(std::string_view id) const { view_->scrollIntoView(id); }
    inline void BuildContext::invalidate() const { view_->invalidate(); }
    inline void BuildContext::requestFrame() const { view_->requestFrame(); }
    inline double BuildContext::time() const { return view_->time(); }
    inline void BuildContext::overlay(Element e, OverlayOptions o) const { view_->overlay(std::move(e), std::move(o)); }
    inline float BuildContext::tween(std::string_view key, float target, float seconds, Easing easing) const
    {
        return view_->tween(key, target, seconds, easing);
    }
    inline float BuildContext::spring(std::string_view key, float target, float stiffness, float damping) const
    {
        return view_->spring(key, target, stiffness, damping);
    }

    template <class T, class Init>
    T& BuildContext::state(std::string_view id, Init&& init) const
    {
        return view_->state<T>(id, std::forward<Init>(init));
    }

    template <class T>
    T& BuildContext::state(std::string_view id) const
    {
        return view_->state<T>(id);
    }
}

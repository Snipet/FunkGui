#pragma once

// funkgui::ui's ready-made components (v0.29.0): functions that return an Element (or, for overlays, put one on the
// View's overlay layer), built from div/text/canvas like any user code, styled by rules on their element types in
// StyleSheet::defaults() and themed through the sheets' tokens.
//
//   div().flex().flexCol().gap(12)
//       .child(textInput(cx, "name", name, [this](const std::string& s) { name = s; }, { .placeholder = "Name" }))
//       .child(checkbox("Remember me", remember, [this](bool on) { remember = on; }))
//       .child(div().flex().gap(8)
//                  .child(button("Cancel").cls("ghost").onClick([this] { close(); }))
//                  .child(button("Save").cls("primary").onClick([this] { save(); }).disabled(name.empty())));
//
// Conventions (every component)
// - Values are controlled: a component takes the current value and a callback that receives the new one
//   (`checkbox(label, checked, onChange)`), and never keeps the value itself. The application stores it where it likes
//   (a member, a model, a parameter); any handler that runs rebuilds the View, so the next build shows what the
//   callback stored, and a callback that refuses a change (stores nothing) leaves the component as it was. Buttons have
//   no value: chain Element::onClick. (Why not pointers: a value may live in a model or behind a parameter, nothing
//   outlives a build, and a test drives a component by its callback alone.)
// - The returned Element is the component's root: the caller chains anything on it, and what a component needs
//   (handlers, focus, a11y, :disabled) is on the root, so `.disabled()`, `.id()`, `.cls()`, `.tooltip()`, `.w()`,
//   inline styles and refinements all work afterwards. A disabled component takes no clicks, keys, drags or wheel and
//   leaves the Tab order; its default style is opacity 0.45.
//   Handlers are the exception: an element has one handler per kind, so an onClick chained on a component that has
//   its own (checkbox, toggle, radio, select, tabs' tabs) replaces it. A button() has none: chain yours.
// - Clicks bubble out of a component: its handlers never stop propagation, so a checkbox inside a row whose onClick
//   selects the row selects it too. Stop the click in a wrapper between them:
//   `div().onClick([](const ClickEvent& e) { e.stopPropagation(); }).child(checkbox(...))`.
// - Colour: the components use the `accent` token (the theme's: orange in graphite) and colours derived from it, not
//   a token of the application's own: StyleSheet::global().set("accent", rgb(0x2563eb)) recolours them all.
// - Components with internal state take the BuildContext and a stable `id` (their root's element id: state lives in
//   cx.state<T>(id) while an element with that id is in the tree): textInput, textArea, codeEditor, tabs, radioGroup,
//   virtualList, modal, dialog. The others are stateless functions of their arguments.
// - Keyboard: focusable ones are in the Tab order with the View's focus ring (`:focus-visible`); Enter and Space click
//   (the View's default), and each component adds the keys listed with it. Accessibility: each sets a role, a label
//   (its text) and a value or range, and answers the actions that make sense.
// - Free functions that build text call ui::text() (or label(), its synonym here, which no `using namespace` makes
//   ambiguous with the namespace funkgui::text).
//
// Styles (StyleSheet::defaults(), registered by the first ui::View made; override in global() or a View's sheet,
// whose rules come later in the cascade: `sheet.rule("button.primary").bg(rgb(0x2563eb))`)
// - Types: button, checkbox, radio, radiogroup, toggle, slider, progress, textinput, textarea (TextArea.h), codeeditor
//   (CodeEditor.h), select, tabs, tabbar, tab, tabpanel, separator, badge, virtuallist, tooltip, popover, modal (the
//   scrim), dialog.
// - Parts (classes): button-icon, checkbox-box, checkbox-mark, radio-ring, radio-dot, toggle-track, toggle-thumb,
//   slider-track, slider-fill, slider-thumb, progress-fill, textinput-field, select-value, select-chevron,
//   dialog-title, dialog-body, dialog-footer, virtuallist-content, virtuallist-rows, modal-content.
// - Variants: button.primary .ghost .danger, .sm .lg, .icon (iconButton); progress.indeterminate; separator.vertical;
//   badge.accent .danger .outline. States through :hover :active :focus :focus-visible :disabled :checked :selected.
// - Tokens read (the theme's: ground ink100 ink70 ink52 ink32 ink16 accent accentDim focus), and these, each derived
//   from the theme's when not set: surface, surfaceHover, surfaceActive (a control's fill), border, borderHover,
//   accentHover, onAccent (text on accent), danger, dangerHover, onDanger, inputBg, popoverBg, scrim, caret,
//   selection, selectionInactive, placeholder; numbers radius (6), controlHeight (28), tooltipDelay (0.5 s, read by
//   the View). The derived values are readable: View::tokens() / cx.tokens() answer them (componentTokens below).
// - The controls transition their paint changes in 0.12 s (Style::transition; ui/Transition.h).
//
// Sizes are logical px and were drawn for the bundled monospaced face at 13 px; nothing depends on it being monospaced.

#include <funkgui/panel/HostServices.h>
#include <funkgui/text/Highlighter.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/View.h>
#include <funkgui/widgets/TextEditor.h>

#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace funkgui::media
{
    class SvgPicture;
}

namespace funkgui::ui
{
    // ---- tokens --------------------------------------------------------------------------------------------------
    // FIX-UI-C (B2a #3): `t` with every derived component token it does not set filled in (surface, surfaceHover,
    // surfaceActive, border, borderHover, accentHover, onAccent, danger, dangerHover, onDanger, inputBg, popoverBg,
    // scrim, caret, selection, selectionInactive, placeholder; radius, controlHeight, tooltipDelay), each computed from
    // the theme's tokens as the default rules compute it: the one definition. View::tokens() already includes them.
    Tokens componentTokens(const Tokens& t);

    // ---- text ----------------------------------------------------------------------------------------------------
    // ui::text() under a name no `using namespace` makes ambiguous.
    Element label(std::string text);

    // ---- buttons -------------------------------------------------------------------------------------------------
    // A push button (type `button`, role button): chain onClick. Classes primary, ghost, danger; sm, lg.
    Element button(std::string label);
    // With a leading icon (an SVG: a document that uses currentColor takes the button's text colour).
    Element button(media::SvgPicture& icon, std::string label);
    // A square button showing only an icon (class `icon`); `a11yLabel` names it for assistive technologies.
    Element iconButton(media::SvgPicture& icon, std::string a11yLabel);

    // ---- choices -------------------------------------------------------------------------------------------------
    // A check box (role toggleButton, checkable). Click, Enter, Space or the a11y press toggle it: onChange(!checked).
    Element checkbox(std::string label, bool checked, std::function<void(bool)> onChange);
    // A switch (type `toggle`): the same contract as checkbox; its thumb slides (a translate transition).
    Element toggle(std::string label, bool on, std::function<void(bool)> onChange);
    // One radio button (role radioButton): a click selects it (onSelect), even when already selected.
    Element radio(std::string label, bool selected, std::function<void()> onSelect);
    // A group of radio buttons over an index (role radioGroup; root id `id`, buttons `id/0`, `id/1`, …). One Tab stop
    // (the selected button); the arrow keys select the previous or next one (wrapping) and move the focus with it. A
    // value outside 0..n-1 selects none: Down/Right then choose the first, Up/Left the last; onChange only ever gets an
    // index of `labels`, and never one with no labels. disabled() on the group disables every button (Element.h).
    Element radioGroup(BuildContext& cx, std::string_view id, int value, const std::vector<std::string>& labels,
                       std::function<void(int)> onChange);
    // The same over an enum (or any value type comparable with ==): the options in order. E is deduced from `value`
    // alone, so onChange may be a lambda (FIX-UI-C, REVIEW-C #10).
    template <class E>
    Element radioGroup(BuildContext& cx, std::string_view id, E value,
                       std::initializer_list<std::pair<E, std::string>> options,
                       std::type_identity_t<std::function<void(E)>> onChange)
    {
        std::vector<E> values;
        std::vector<std::string> labels;
        int index = -1;
        for (const auto& o : options)
        {
            if (o.first == value)
                index = static_cast<int>(values.size());
            values.push_back(o.first);
            labels.push_back(o.second);
        }
        return radioGroup(cx, id, index, labels,
                          [values, cb = std::move(onChange)](int i)
                          {
                              if (cb && i >= 0 && i < static_cast<int>(values.size()))
                                  cb(values[static_cast<size_t>(i)]);
                          });
    }

    // ---- values --------------------------------------------------------------------------------------------------
    struct SliderRange
    {
        float lo = 0.0f, hi = 1.0f;
        float step = 0.0f;                           // > 0: values snap to lo + k * step; 0: continuous
    };
    // A horizontal slider (role slider, a11yRange). A press on it sets the value there and drags it (the pointer is
    // captured); the thumb's centre travels the root's width less 8 px at each end. Keys: Left/Down and Right/Up one
    // step (step, or 1/100 of the range), Page Down/Up ten, Home/End the ends; the wheel one step per notched event,
    // and smooth deltas one per notch they add up to (MouseWheelEvent::notches); a11y increment, decrement and
    // setValue. onChange gets the new value (clamped, snapped) only when it differs.
    Element slider(float value, std::function<void(float)> onChange, SliderRange range = {});
    // A progress bar (role progressBar): value 0..1 (clamped).
    Element progress(float value);
    // An indeterminate one (class `indeterminate`): a segment sweeps across (it repaints every tick while displayed).
    Element progressIndeterminate();

    // ---- text ----------------------------------------------------------------------------------------------------
    struct TextInputOptions
    {
        std::string placeholder{};                   // shown in the `placeholder` token (ink32) while the text is empty
        bool        password = false;                // shown as bullets (an input method's composition too); no copy
                                                     // or cut; a double click selects it all, word keys go to its ends;
                                                     // its a11y value is empty
        int         maxLength = 0;                   // > 0: at most this many characters (code points)
        std::function<void(const std::string&)> onSubmit{};   // Enter
        std::string label{};                         // the a11y title (else the placeholder)
    };
    // A single-line text field (type `textinput`, role editableText, root id `id`, its text area `id` + "/field").
    // State in cx.state(id): caret, selection, scroll, undo. Text is UTF-8; the caret moves by code points.
    // - Pointer: a press puts the caret (Shift extends), a drag selects, a double click selects a word. Cursor::text.
    // - Keys: Left/Right (a word with Alt, or Ctrl where the command key is not Meta; the line's ends with Cmd on a Meta
    //   host), Home/End, Shift with any of them extends; Backspace/Delete (by word or to the line's end with the same
    //   modifiers); Cmd-A selects all, Cmd-C/X/V copy, cut and paste through HostServices (pasted text goes through
    //   the filter below), Cmd-Z undoes (typing and
    //   deleting coalesce), Cmd-Shift-Z and Cmd-Y redo; Enter calls onSubmit. Typed text arrives through onTextInput
    //   (it replaces the selection). Focus by Tab selects the whole text.
    // - Bytes in (FIX-TEXT): one filter for every way text enters the field (typed, pasted, composed by an input
    //   method, the application's value): "\r\n", '\r', '\n' and '\t' become a space, every other C0 control and DEL
    //   is dropped, and each invalid UTF-8 sequence becomes U+FFFD. The field's text is therefore always valid UTF-8
    //   on one line. A value the filter changes is shown filtered, reported filtered at the next edit, and not
    //   adopted again while the application passes the same value.
    // - Undo keeps what each edit removed and inserted (FIX-UI-C): at most 100 steps and 4 MiB of their text. A value
    //   the application passes that differs from the field's text is one undoable step; a value equal to the text
    //   before the last edit (the application refused it) drops that edit from the history. The application's answer
    //   to an edit in the build after it (a filtering onChange: a length cap, upper-casing, digits only) becomes that
    //   edit's step instead (from the text before the edit to the value), and its answer to an undo or redo is taken
    //   without a step (the redo steps are dropped), so undo always gets past such a filter (FIX-TEXT).
    // - Long text (FIX-UI-C): a build measures the text once (text::positions); a shown text over 512 bytes is painted
    //   from the code points in view only, so a repaint costs what the field shows.
    // - Colours: the text in the element's text colour, the caret in the `caret` token (else `accent`), the selection
    //   in `selection` (else `accentDim`); the selection shows only while the field has the focus (it is kept, and
    //   shows again, when the focus comes back).
    // - Input methods: the element asks the host for text input while focused (Element::textInput) and reports the
    //   caret (caretRect) for the candidate window; a composition in progress is drawn at the caret, underlined.
    // - The caret blinks (0.5 s on, 0.5 s off, from the last edit or move) while focused, repainting at that rate only
    //   (Element::animate), not at full rate. The text scrolls sideways to keep the caret in view.
    // - onChange gets the whole new text after each edit. The a11y value is read when accessibility asks
    //   (Element::a11yValueFn), not copied per build.
    Element textInput(BuildContext& cx, std::string_view id, const std::string& value,
                      std::function<void(const std::string&)> onChange, TextInputOptions options = {});

    // The multi-line fields have headers of their own (both in ui/Ui.h): ui/TextArea.h's textArea for prose (any
    // face, UTF-8, wrapping) and ui/CodeEditor.h's codeEditor, the monospaced code editor (funkgui::TextEditor).

    // ---- menus ---------------------------------------------------------------------------------------------------
    // A dropdown (type `select`, role comboBox) showing options[value]. A click, Enter, Space or the a11y showMenu opens
    // the host's menu (HostServices::showMenu) under it, at least as wide, with the current choice highlighted
    // (selectedId); choosing calls onChange(index) and rebuilds the View. The index is into the options the menu showed
    // and goes to the onChange of the build that opened it (a menu answered after a rebuild that changed the list still
    // reports what the user saw: map it through the list that build captured, not a live model, if the list can
    // change while a menu is open). While closed, Up/Down choose the previous or next option (with a value out of
    // range: the first or the last). Hosts without menus open nothing.
    Element select(BuildContext& cx, int value, std::vector<std::string> options, std::function<void(int)> onChange);
    // A handler for Element::onContextMenu that opens `items` at the pointer and calls onChoose(id) with the chosen
    // item's id (MenuItem ids > 0; nothing is called when the menu is dismissed).
    std::function<void(const MouseEvent&)> contextMenu(BuildContext& cx, std::vector<MenuItem> items,
                                                       std::function<void(int)> onChoose);

    // ---- structure -----------------------------------------------------------------------------------------------
    // A tab bar over `panel` (the active tab's content: the caller builds only that one). Root type `tabs`, id `id`;
    // the bar `tabbar`; each tab `tab`, id `id/<i>`, :selected when active (a11y radioButton, checked). One Tab stop;
    // Left/Right (and Home/End) select another tab and move the focus with it (an out-of-range `active` selects none:
    // Right then chooses the first, Left the last).
    // What survives a switch: with one `panel`, the inactive tabs' elements are not in the tree, so their retained
    // state goes at the switch (cx.state<T>, scroll offsets, a text field's caret, selection and undo, an editor);
    // the application's values (what onChange stored) are all that remain.
    // A segmented control (there is no other) is tabs() with an empty panel: tabs(cx, "filter", i, labels, cb, div()).
    Element tabs(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                 std::function<void(int)> onChange, Element panel);
    // FIX-UI-C: every tab's panel (panels[i] for labels[i]), all kept in the tree: each in its own `tabpanel` keyed by
    // its index, the inactive ones display: none (not laid out, painted, hit-tested, in the Tab order or listed for
    // accessibility). Every panel's retained state survives a switch (a text field's caret, selection and undo, scroll
    // offsets, cx.state), at the price of building every panel at each rebuild.
    Element tabs(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                 std::function<void(int)> onChange, std::vector<Element> panels);
    Element separator(bool vertical = false);        // a 1 px rule; vertical: class `vertical`, for rows
    Element badge(std::string text);                 // a small pill; classes accent, danger, outline

    // ---- lists ---------------------------------------------------------------------------------------------------
    // A vertical list of itemCount rows of itemHeight px, of which only those in view (plus `overscan` rows each way)
    // are built: row(index) is called for those alone, so a list of any length builds and scrolls in the same time.
    // Root type `virtuallist`, id `id`, overflowYScroll (give it a height: h(), flex1()); its child (class
    // `virtuallist-content`) is itemCount * itemHeight tall (at most kVirtualListMaxPx); the rows built are in one
    // block inside it (class `virtuallist-rows`), each keyed by its index (its retained state follows the index), full width,
    // itemHeight tall, placed relative to the first row built (FIX-UI-C: so rows stay exact far down a long list).
    // Scrolling rebuilds the View (an onScroll handler) so the rows that come into view are built. Until the list has
    // been laid out once, the View's height stands for its viewport.
    // appear() on a row (v0.29.0): a row is new to the tree each time it scrolls into view, so the list turns a row's
    // own appear() off when the row was already in the list (its index under the last build's itemCount) and is new
    // only because it scrolled in; the list's first rows and rows at or past the last itemCount (an item added at the
    // end) play it. An appear() on an element inside a row still replays as the row scrolls in, and rows are keyed by
    // index, so an item inserted above others does not appear: animate an addition from the model (cx.tween).
    // A row's own key() is replaced by its index; an id() inside a row must be unique among the rows built.
    // Long lists (FIX-UI-C, REVIEW-C #7): positions are computed in double. When itemCount * itemHeight exceeds
    // kVirtualListMaxPx the content stays that tall and the list keeps its place as a position in its rows (in its
    // state): the scrollbar's thumb spans the whole list (offsets map linearly onto the rows), the wheel moves the
    // rows by its usual distance, and rows stay exact up to itemCount = INT_MAX.
    inline constexpr double kVirtualListMaxPx = 4194304.0;   // 2^22 px: a float offset is exact to 1/2 px below it
    Element virtualList(BuildContext& cx, std::string_view id, int itemCount, float itemHeight,
                        const std::function<Element(int)>& row, int overscan = 4);

    // ---- overlays (ui/View.h "Overlays") -------------------------------------------------------------------------
    // `content` in a `popover` element beside the element with id `anchorId` (below by default, flipped and kept in
    // the view), fading in; a press outside it and its anchor, or Escape, calls onDismiss. Call it in build() while
    // the popover is open.
    void popover(BuildContext& cx, std::string_view anchorId, Element content, std::function<void()> onDismiss,
                 Placement placement = Placement::below);
    // A modal: a `modal` scrim (id `id`) over the whole view that takes every press below it, with `content` centred
    // on it (in a `modal-content` element); the focus is trapped inside (it moves to the first focusable element and
    // goes back where it was when the modal closes); Escape and a click on the scrim call onClose. Both fade in.
    void modal(BuildContext& cx, std::string_view id, Element content, std::function<void()> onClose);
    // A modal with a `dialog` panel: a title, a body and a footer (put the buttons in it; it is a right-aligned row).
    void dialog(BuildContext& cx, std::string_view id, std::string title, Element body, Element footer,
                std::function<void()> onClose);
}

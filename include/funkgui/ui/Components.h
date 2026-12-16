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
// - Components with internal state take the BuildContext and a stable `id` (their root's element id: state lives in
//   cx.state<T>(id) while an element with that id is in the tree): textInput, textArea, tabs, radioGroup, virtualList,
//   modal, dialog. The others are stateless functions of their arguments.
// - Keyboard: focusable ones are in the Tab order with the View's focus ring (`:focus-visible`); Enter and Space click
//   (the View's default), and each component adds the keys listed with it. Accessibility: each sets a role, a label
//   (its text) and a value or range, and answers the actions that make sense.
// - Free functions that build text call ui::text() (or label(), its synonym here, which no `using namespace` makes
//   ambiguous with the namespace funkgui::text).
//
// Styles (StyleSheet::defaults(), registered by the first ui::View made; override in global() or a View's sheet,
// whose rules come later in the cascade: `sheet.rule("button.primary").bg(rgb(0x2563eb))`)
// - Types: button, checkbox, radio, radiogroup, toggle, slider, progress, textinput, textarea, select, tabs, tabbar,
//   tab, tabpanel, separator, badge, virtuallist, tooltip, popover, modal (the scrim), dialog.
// - Parts (classes): button-icon, checkbox-box, checkbox-mark, radio-ring, radio-dot, toggle-track, toggle-thumb,
//   slider-track, slider-fill, slider-thumb, progress-fill, textinput-field, select-value, select-chevron,
//   dialog-title, dialog-body, dialog-footer, virtuallist-content, modal-content.
// - Variants: button.primary .ghost .danger, .sm .lg, .icon (iconButton); progress.indeterminate; separator.vertical;
//   badge.accent .danger .outline. States through :hover :active :focus :focus-visible :disabled :checked :selected.
// - Tokens read (the theme's: ground ink100 ink70 ink52 ink32 ink16 accent accentDim focus), and these, each derived
//   from the theme's when not set: surface, surfaceHover, surfaceActive (a control's fill), border, borderHover,
//   accentHover, onAccent (text on accent), danger, dangerHover, onDanger, inputBg, popoverBg, scrim; numbers radius
//   (6), controlHeight (28), tooltipDelay (0.5 s, read by the View).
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
#include <utility>
#include <vector>

namespace funkgui::media
{
    class SvgPicture;
}

namespace funkgui::ui
{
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
    // (the selected button); the arrow keys select the previous or next one (wrapping) and move the focus with it.
    Element radioGroup(BuildContext& cx, std::string_view id, int value, const std::vector<std::string>& labels,
                       std::function<void(int)> onChange);
    // The same over an enum (or any value type comparable with ==): the options in order.
    template <class E>
    Element radioGroup(BuildContext& cx, std::string_view id, E value,
                       std::initializer_list<std::pair<E, std::string>> options, std::function<void(E)> onChange)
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
    // step (step, or 1/100 of the range), Page Down/Up ten, Home/End the ends; the wheel one step per notch; a11y
    // increment, decrement and setValue. onChange gets the new value (clamped, snapped) only when it differs.
    Element slider(float value, std::function<void(float)> onChange, SliderRange range = {});
    // A progress bar (role progressBar): value 0..1 (clamped).
    Element progress(float value);
    // An indeterminate one (class `indeterminate`): a segment sweeps across (it repaints every tick while displayed).
    Element progressIndeterminate();

    // ---- text ----------------------------------------------------------------------------------------------------
    struct TextInputOptions
    {
        std::string placeholder{};                   // shown in ink32 while the text is empty
        bool        password = false;                // shown as bullets; no copy or cut
        int         maxLength = 0;                   // > 0: at most this many characters (code points)
        std::function<void(const std::string&)> onSubmit{};   // Enter
        std::string label{};                         // the a11y title (else the placeholder)
    };
    // A single-line text field (type `textinput`, role editableText, root id `id`, its text area `id` + "/field").
    // State in cx.state(id): caret, selection, scroll, undo. Text is UTF-8; the caret moves by code points.
    // - Pointer: a press puts the caret (Shift extends), a drag selects, a double click selects a word. Cursor::text.
    // - Keys: Left/Right (a word with Alt, or Ctrl where the command key is not Meta; the line's ends with Cmd on a Meta
    //   host), Home/End, Shift with any of them extends; Backspace/Delete (by word or to the line's end with the same
    //   modifiers); Cmd-A selects all, Cmd-C/X/V copy, cut and paste through HostServices (a pasted line break is a
    //   space), Cmd-Z undoes (typing coalesces), Cmd-Shift-Z and Cmd-Y redo; Enter calls onSubmit. Typed text arrives
    //   through onTextInput (it replaces the selection). Focus by Tab selects the whole text.
    // - Input methods: the element asks the host for text input while focused (Element::textInput) and reports the
    //   caret (caretRect) for the candidate window; a composition in progress is drawn at the caret, underlined.
    // - The caret blinks (0.5 s on, 0.5 s off, from the last edit or move) while focused, repainting at that rate only
    //   (Element::animate), not at full rate. The text scrolls sideways to keep the caret in view.
    // - onChange gets the whole new text after each edit.
    Element textInput(BuildContext& cx, std::string_view id, const std::string& value,
                      std::function<void(const std::string&)> onChange, TextInputOptions options = {});

    struct TextAreaOptions
    {
        TextEditorOptions editor{};                  // font, wrapping, line numbers, … (widgets/TextEditor.h)
        // Made once, when the editor is: a syntax highlighter (text/Highlighter.h), or none.
        std::function<std::unique_ptr<text::Highlighter>()> highlighter{};
        bool tabMovesFocus = false;                  // Tab leaves the editor (else it indents, as a code editor)
    };
    // The library's multi-line editor (funkgui::TextEditor) inside a View: a canvas() element (type `textarea`, id
    // `id`) that keeps the editor in cx.state(id), forwards the pointer, the wheel, the keys and the focus to it, and
    // draws it. The editor's own keys, undo, clipboard and highlighting apply (TextEditor.h). value is adopted when it
    // differs from the editor's text (one undoable step); onChange gets the text after each edit. No input-method
    // composition (TextEditor has none). textAreaEditor() reaches the editor itself (nullptr before the first build).
    Element textArea(BuildContext& cx, std::string_view id, const std::string& value,
                     std::function<void(const std::string&)> onChange, TextAreaOptions options = {});
    TextEditor* textAreaEditor(BuildContext& cx, std::string_view id);

    // ---- menus ---------------------------------------------------------------------------------------------------
    // A dropdown (type `select`, role comboBox) showing options[value]. A click, Enter, Space or the a11y showMenu opens
    // the host's menu (HostServices::showMenu) under it, at least as wide, with the current choice highlighted
    // (selectedId); choosing calls onChange(index) and rebuilds the View. While closed, Up/Down choose the previous or
    // next option. Hosts without menus open nothing.
    Element select(BuildContext& cx, int value, std::vector<std::string> options, std::function<void(int)> onChange);
    // A handler for Element::onContextMenu that opens `items` at the pointer and calls onChoose(id) with the chosen
    // item's id (MenuItem ids > 0; nothing is called when the menu is dismissed).
    std::function<void(const MouseEvent&)> contextMenu(BuildContext& cx, std::vector<MenuItem> items,
                                                       std::function<void(int)> onChoose);

    // ---- structure -----------------------------------------------------------------------------------------------
    // A tab bar over `panel` (the active tab's content: the caller builds only that one). Root type `tabs`, id `id`;
    // the bar `tabbar`; each tab `tab`, id `id/<i>`, :selected when active (a11y radioButton, checked). One Tab stop;
    // Left/Right (and Home/End) select another tab and move the focus with it.
    Element tabs(BuildContext& cx, std::string_view id, int active, const std::vector<std::string>& labels,
                 std::function<void(int)> onChange, Element panel);
    Element separator(bool vertical = false);        // a 1 px rule; vertical: class `vertical`, for rows
    Element badge(std::string text);                 // a small pill; classes accent, danger, outline

    // ---- lists ---------------------------------------------------------------------------------------------------
    // A vertical list of itemCount rows of itemHeight px, of which only those in view (plus `overscan` rows each way)
    // are built: row(index) is called for those alone, so a list of any length builds and scrolls in the same time.
    // Root type `virtuallist`, id `id`, overflowYScroll (give it a height: h(), flex1()); its child (class
    // `virtuallist-content`) is itemCount * itemHeight tall; each row is keyed by its index (its retained state follows
    // the index) and placed absolutely at index * itemHeight, full width, itemHeight tall. Scrolling rebuilds the View
    // (an onScroll handler) so the rows that come into view are built. Until the list has been laid out once, the
    // View's height stands for its viewport.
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

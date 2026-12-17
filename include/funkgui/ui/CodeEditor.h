#pragma once

// ui::codeEditor (v0.29.0): the monospaced code editor in a View: funkgui::TextEditor (widgets/TextEditor.h) with its
// syntax highlighting, line numbers, find, indent guides, bracket matching and minimap. ASCII-only today (the editor
// turns any other character into '?') and in the bundled monospaced face. For prose, notes or anything a person types
// in their own language use ui::textArea (ui/TextArea.h): any face, UTF-8, wrapping. Both come with <funkgui/ui/Ui.h>.
//
//   CodeEditorOptions o;
//   o.editor.blinkCaret = true;
//   o.highlighter = [] { return std::make_unique<text::KeywordHighlighter>(rules); };
//   codeEditor(cx, "script", script, [this](const std::string& s) { script = s; }, o).h(200);
//
// A canvas() element (type `codeeditor`, id `id`, role editableText, Cursor::text, Element::textInput()) that keeps the
// editor in cx.state(id), forwards the pointer, the wheel, the keys and the focus to it, and draws it. The editor's own
// keys, undo, clipboard and highlighting apply (TextEditor.h). No input-method composition (TextEditor has none).
// - Box: the editor's bounds are the element's content box (its border and padding inside the element's own), set
//   from the View's layout by each build, each forwarded event and the element's tick hook; the input method's
//   rectangle is the editor's caret. draw() changes no state: when the layout moved or resized the element since then
//   (a scroll, a restyle, the first frame), the editor is drawn in the box it is given and left as it was. A change of
//   fonts::generation() lays the editor out again.
// - Value: controlled (ui/Components.h). A value different from the text the editor last reported (or adopted) is
//   adopted as a new document: undo and redo are cleared (Cmd+Z never brings back what the application replaced), the
//   decorations and line marks are dropped, and the caret and the selection keep their line and column (clamped) and
//   the scroll its offset (clamped). onChange gets the whole text after each edit.
// - Options: `editor` is applied whenever it differs from what the editor has (toggling readOnly or lineNumbers
//   works on the next build); the highlighter is made once, with the editor.
// - Time: the caret blinks with `editor.blinkCaret` while focused, on the View's clock (View::time(), from tick()
//   only); the element repaints at each half period (Element::animate), not at full rate.
// - Colours: the View's tokens, not the host's Theme: ground, ink100, ink70, ink52, ink32, ink16, accent, accentDim
//   and signal (the theme's unless a sheet sets them), so a token swap restyles the editor; multiplied by the element's
//   opacity (a disabled editor fades with its rule; a palette's custom colours do not).
// - Highlighting colours: `palette` when given, else codeEditorPalette(tokens): TextEditor::defaultPalette() (inks of
//   the tokens above) with any of the tokens codeKeyword, codeType, codeComment, codeString, codeNumber, codeOperator,
//   codePreprocessor as fixed colours for KeywordHighlighter's styles. Without a highlighter the palette is not read.
// - Frame: the editor draws its own 1 px ink16 frame; `editor.frame = false` leaves it out, for a rule that styles
//   the element's border (`sheet.rule("codeeditor").border(1, ...).rounded(6)`).
//
// Styles (StyleSheet::defaults()): `codeeditor` minH 96, minW 160; :focus-visible no outline (the editor shows its
// focus); :disabled opacity 0.45.
//
// codeEditorWidget() reaches the editor itself (decorations, find, rehighlight(), geometry): nullptr before the field's
// first build. The pointer lives in cx.state(id): it is valid while an element with that id is in the tree (and
// until the end of the first build that neither has it nor asks for it, View.h); ask for it again in each build or
// handler rather than keeping it. Calling codeEditorWidget() in a build keeps the state alive like any cx.state().

#include <funkgui/text/Highlighter.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/StyleSheet.h>
#include <funkgui/ui/View.h>
#include <funkgui/widgets/TextEditor.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::ui
{
    struct CodeEditorOptions
    {
        TextEditorOptions editor{};                  // font, wrapping, line numbers, … (widgets/TextEditor.h)
        // Made once, when the editor is: a syntax highlighter (text/Highlighter.h), or none.
        std::function<std::unique_ptr<text::Highlighter>()> highlighter{};
        std::vector<text::HighlightStyle> palette{}; // empty: codeEditorPalette(the View's tokens)
        bool tabMovesFocus = false;                  // Tab leaves the editor (else it indents, as a code editor)
    };

    Element codeEditor(BuildContext& cx, std::string_view id, const std::string& value,
                       std::function<void(const std::string&)> onChange, CodeEditorOptions options = {});
    TextEditor* codeEditorWidget(BuildContext& cx, std::string_view id);

    // The default highlighting palette for these tokens (see the top).
    std::vector<text::HighlightStyle> codeEditorPalette(const Tokens& tokens);
}

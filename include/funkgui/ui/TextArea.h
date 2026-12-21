#pragma once

// ui::textArea (v0.29.0): the multi-line text field for prose. Any face (text/Fonts.h), UTF-8, soft wrapping, styled
// by the sheets like every other element: notes, descriptions, messages, a document's body. For source code use
// ui::codeEditor (ui/CodeEditor.h): the monospaced code editor (highlighting, line numbers, find, a minimap), which is
// ASCII-only today. Both come with <funkgui/ui/Ui.h>.
//
//   textArea(cx, "body", note.body, [this](const std::string& s) { note.body = s; },
//            { .placeholder = "Start writing...", .documentKey = std::to_string(note.id) })
//       .flex1();
//
// Conventions (ui/Components.h): the value is controlled (the application's string is the truth; onChange gets the
// whole text after each edit); internal state (caret, selection, scroll, undo, composition, blink) lives in
// cx.state(id), per document (documentKey below). The returned Element is the field itself: a canvas() leaf of type
// `textarea` (role editableText, Cursor::text, focusable, Element::textInput() unless read-only, a caretRect for
// the input method's candidate window). Chain .disabled(), .w(), .flex1(), .id()-free styles on it as on any element.
//
// The value contract
// - A value different from the text the field last reported (or adopted) is a new document: the field adopts it
//   without an undo step, clears undo and redo, clamps the caret and the selection into it (to caret stops) and ends
//   a press in progress (as any change of the text does: a drag after a double or triple press selects again only
//   after the next press). Only the paragraphs between the common prefix and suffix of the old text and the new one
//   are wrapped again, so an edit made in another view of the same document costs this one about what it cost there.
//   A value equal to what it reported changes nothing (one compare of the whole text per build). Every byte that
//   enters the field (typed, pasted, composed, adopted) goes through the paste filter (below: line ends, control
//   characters, invalid UTF-8; an input method's text also loses its line feeds): an adopted value is shown filtered
//   and reported filtered at the next edit; until then it is not reported, so a value the filter changes does not
//   loop.
// - documentKey: state (caret, selection, scroll, undo) is kept per key under the one element id, so an application
//   that shows one note at a time passes the note's id and each note keeps its own (a new key starts at offset 0,
//   scrolled to the top; a key shown again comes back as it was left). The most recently shown
//   `keepDocuments` documents (16 by default) are kept, the current one always; a document not shown drops its layout
//   cache at once and its whole state when it falls out of that list (least recently shown first). Each kept document
//   holds a copy of its text and at most `undoBytes` of undo and redo.
//
// Text
// - UTF-8 throughout; the caret is always on a code-point boundary. Caret stops: a code point followed by combining
//   marks (U+0300-036F, U+1AB0-1AFF, U+1DC0-1DFF, U+20D0-20FF, U+FE20-FE2F), variation selectors (U+FE00-FE0F,
//   U+E0100-E01EF) or a zero-width joiner (U+200D, with the code point after it) is one stop: Left/Right, a press, a
//   double press's word and Delete move, select or delete over it whole; Backspace deletes one code point (so an
//   accent can be taken off).
// - Hard breaks at '\n' (a paragraph each). Soft wrapping (wrap = true) at the content width, greedy, CSS's
//   `white-space: pre-wrap` as a browser's textarea does it: a line breaks after a run of spaces or tabs, the run
//   stays at the end of its line and hangs (it never causes a wrap and is not counted when aligning the line); a word
//   longer than the line breaks before the first caret stop that does not fit (at least one stop per line). A caret
//   at a soft-wrap boundary shows at the start of the next line, except after End, a press right of a line's end, or
//   Up/Down landing there (then at the end of the line above, as browsers do).
// - Tabs advance to the next multiple of tabSize space advances from the visual line's start (4 by default).
// - wrap = false: one line per paragraph, scrolled horizontally to keep the caret in view.
// - Font, size, line height, letter spacing, weight, colour and textAlign (left, centre, right per line) are the
//   element's computed style; lines sit on the line height (Style::usedLineHeight of text::metrics' line height), the
//   glyph box centred in it and its baseline on a device px.
//
// Editing
// - Typing, Enter (a newline; Ctrl+Enter, or Cmd+Enter where the command key is Meta, calls onSubmit when given),
//   Backspace/Delete (with Alt, or Ctrl where the command key is not Meta: a word; Cmd+Backspace on a Meta host: to
//   the visual line's start), Left/Right (a caret stop; a word with the same modifier; Cmd: the visual line's ends on a
//   Meta host), Up/Down (a visual line, keeping a goal x in px), Home/End (the visual line), Ctrl+Home/End or Cmd+Up/
//   Down on a Meta host (the document), Ctrl+Up/Down or Alt+Up/Down on a Meta host (the paragraph's start or end),
//   PageUp/PageDown (the field's height in lines, scrolling as much), Shift with any of them extends the selection;
//   select all (Cmd/Ctrl+A); Tab moves the focus unless tabInserts. A selection collapses to its start or end on
//   Left/Right (and Up/Down move from that end). Read-only: the moves, select all and copy only.
// - Pointer: a press places the caret (Shift extends), a drag selects (the pointer is captured; held above or below
//   the field it scrolls, 60 px/s plus 12 px/s per px of distance, advanced by the View's ticks through the
//   component tick hook, Element::onTick, so it moves at any ease::timeScale()), a double press selects a word and a triple
//   press a paragraph without its line feed (a drag after them extends by words or paragraphs). The wheel scrolls the
//   field while it can move, then the containers around it; a press on a scrollbar drags its thumb.
// - Clipboard through the host: copy, cut, paste. Pasted text keeps '\n' and tabs, turns "\r\n" and a lone '\r' into
//   '\n', drops every other C0 control and DEL, and replaces invalid UTF-8 with U+FFFD.
// - Undo/redo (Cmd/Ctrl+Z, Shift+Cmd/Ctrl+Z, Ctrl+Y): deltas (the removed and inserted bytes and the selections),
//   never whole texts. Typing coalesces into one step until the caret moves, another kind of edit happens or a space
//   follows a word; so does a run of Backspace or of Delete. Undo and redo together hold at most `undoBytes` bytes
//   (the strings plus 48 bytes a step): the oldest steps go first, the newest step is always kept.
// - Input-method composition (onTextComposition) is shown inline at the caret, underlined, in the caret's visual line
//   (the line is not re-wrapped while composing); committed text arrives as typing.
// - maxLength (code points) cuts insertions to fit; placeholder is shown (in the `placeholder` token, else ink32)
//   while the text is empty.
//
// Size and scrolling: the field scrolls vertically inside itself (and horizontally when wrap = false) with a thin
// scrollbar drawn as the View's scroll containers draw theirs (widgets/Scroll.h; its thumb can be dragged). The caret
// is kept in view after every edit and move. Its content height is `rows` lines, or with autoGrow its text's height
// between minRows and maxRows lines (0: no limit): the measure function answers layout, so a form reflows as the user
// types. A height that layout gives it (h(), flex, stretch) wins over both. Its intrinsic width is 0: size it with w(),
// flex or stretch (the default rule's minW is 160).
//
// Styles (StyleSheet::defaults(), registered with the other components' when the first View is made): `textarea`
// (inputBg, border, radius tokens; p 8, minW 160), :hover (borderHover), :focus (accent border, no focus ring),
// :disabled (opacity 0.45). Paint tokens: `caret` (else accent), `selection` (else accentDim) and `selectionInactive`
// (else ink16), `placeholder` (else ink32). Nothing reads the host's Theme.
//
// Cost: the wrapped layout is cached per document for (width, face, size, spacing, weight, tab size, wrap and
// fonts::generation(), so fallbacks set or a face unloaded re-wrap it) and an edit re-wraps only the paragraphs it
// touched; painting walks only the visible lines. A visual line of 256 bytes or more (a long line with wrap = false)
// keeps its caret stops until an edit touches it, and is painted from its visible part only, so a caret move or a
// frame does not depend on its length; a keystroke in it measures it again (linear in the line). A keystroke's cost is
// the paragraph's re-wrap plus a few copies or compares of the whole text that the value contract implies (the string
// the application stores and passes back): about memcpy speed. Measured in fg.ui.textarea and fg.ui.fixtext.review.

#include <funkgui/ui/Element.h>
#include <funkgui/ui/View.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::ui
{
    struct TextAreaOptions
    {
        std::string placeholder{};                   // shown while the text is empty
        std::string label{};                         // the a11y title (else the placeholder)
        std::string documentKey{};                   // state is kept per key (see the top)
        int    maxLength = 0;                        // > 0: at most this many code points
        int    rows = 3;                             // the content height in lines without autoGrow
        bool   autoGrow = false;                     // the height follows the text between minRows and maxRows
        int    minRows = 1;
        int    maxRows = 0;                          // 0: no limit
        bool   wrap = true;                          // false: no soft wrapping, horizontal scrolling
        bool   readOnly = false;                     // selectable and copyable; no edits, no caret, no text input
        bool   tabInserts = false;                   // Tab inserts '\t' (else it moves the focus)
        int    tabSize = 4;                          // a tab stop every tabSize space advances
        size_t undoBytes = size_t{ 2 } << 20;        // undo + redo bound per document (2 MiB)
        int    keepDocuments = 16;                   // documents whose state is kept (at least 1)
        std::function<void(const std::string&)> onSubmit{};   // Ctrl/Cmd+Enter
    };

    Element textArea(BuildContext& cx, std::string_view id, std::string_view value,
                     std::function<void(const std::string&)> onChange, TextAreaOptions options = {});

    // ---- reading the field back (tests, tools) --------------------------------------------------------------------

    // The current document's state of the field `id` as its last event or build left it (false when no field with
    // that id was built in the View). Offsets are bytes into the text, on code-point boundaries.
    struct TextAreaInfo
    {
        std::string text;
        int    caret = 0, anchor = 0;                // the selection is [min, max)
        bool   caretUpstream = false;                // shown at the end of the line above (a soft-wrap boundary)
        std::string composition;                     // an input method's text in progress
        float  scrollX = 0.0f, scrollY = 0.0f;       // px scrolled
        float  lineHeight = 0.0f;                    // px
        float  contentWidth = 0.0f;                  // the width the lines are wrapped at (0: not laid out yet)
        int    visualLines = 0, paragraphs = 0;
        std::vector<int> lineStarts;                 // the byte offset each visual line starts at (when asked)
        size_t undoSteps = 0, redoSteps = 0, undoBytes = 0;   // undoBytes: undo + redo, as bounded
        size_t documents = 0;                        // documents whose state is kept
        // The caret and selection as the field paints them, view px (scrolled): one rectangle per visual line the
        // selection covers (in the visible part of the field).
        Rect   caretRect{};
        std::vector<Rect> selectionRects;
        // Work counters (since the field's state was made): full layouts and paragraphs wrapped.
        uint64_t fullLayouts = 0, paragraphsWrapped = 0;
    };
    bool textAreaInfo(View& view, std::string_view id, TextAreaInfo& out, bool withLineStarts = false);

    // The field's measure function as layout calls it (ui/Layout.h's questions), for consistency checks.
    Size textAreaMeasure(View& view, std::string_view id, float availW, MeasureMode wMode);
}

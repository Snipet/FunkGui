#pragma once

// ui::markdown (v0.30.0): a Markdown document shown with the View's own elements: headings, paragraphs, lists, task
// lists, quotes, tables, highlighted code blocks, links and images, styled by the sheets like everything else, with a
// selection that runs across the whole of it. The text is parsed by text/Markdown.h (CommonMark and GitHub's tables,
// task lists, strikethrough and bare-URL links; no library). It comes with <funkgui/ui/Ui.h>.
//
//   div().id("page").p(24).overflowYScroll()
//       .child(markdown(cx, "readme", source, { .onLink = [this](const std::string& url) { open(url); },
//                                               .scrollId = "page" }));
//
// The three uses
// - A document: pass the same text each build. Nothing is parsed or laid out again (one compare of the text).
// - A live preview of an editor: pass the editor's text. An edit parses and lays out the blocks it touched; the others
//   keep their layout, their scroll offsets and the selection in them.
// - Text that streams in: pass what has arrived with `streaming = true`, and false once it is complete. Half-written
//   syntax at the end is shown as what it is about to be (text/Markdown.h), and a selection stays where it is while
//   the text grows.
//
// It scrolls nothing itself (but wide tables and code blocks, sideways): put it in a scroll container.
//
// Faces
// - Text is in the element's computed face (font(), else the View's default font). A TextStyle has one face, so bold,
//   italic and code each need one: MarkdownFonts takes the application's. One left at 0 is made: bold by the weight
//   (Style::bold()), italic by fonts::oblique() of the text's face (of `bold`, when given, for bold italic), and code
//   in the bundled monospaced face. Faces share a baseline and their em size, so they can be mixed in a line. What the
//   code's face has no glyph for (Chinese in a comment) is drawn in the text's.
//
// Links and tasks
// - onLink(url) runs on a click, or Enter on a focused link; without it links are coloured text. The URL is as it was
//   written, whatever its scheme (`javascript:`, `file:`): the application decides what it opens. A link shows its
//   title, else its URL, as its tooltip.
// - onTask(at, on) runs when a task's box is clicked: `at` is the byte of `source` between its brackets, so an editor's
//   preview stores source[at] = on ? 'x' : ' '. Without it the boxes are shown, not pressed.
//
// Images
// - image(url, alt) returns the element for an image, or std::nullopt for the alt text instead. It is asked for each
//   image of a paragraph that holds only images (linked ones too) on every build, so keep the pictures in the
//   application. An image among words shows its alt text. The component opens no file and no address itself.
//
// Code
// - A fenced block's info string names its language. `highlighter` answers with a highlighter for it, or null; when it
//   is not given, C-like names (c, cpp, java, js, ts, rust, go, swift, glsl, …) and script-like ones (python, sh, yaml,
//   toml, …) use KeywordHighlighter's two rule sets. It is asked once per block, and again when the block changes.
//   Colours are codeEditorPalette()'s (ui/CodeEditor.h).
// - copyButton puts a "Copy" button on each block, shown while the pointer is over it or the button has the focus.
//
// Raw HTML is shown as it is written; nothing interprets it.
//
// Selection
// - A drag selects across blocks, a double press a word, a triple press a block (a line of code), Shift+press extends;
//   Ctrl+A or Cmd+A, Ctrl+C or Cmd+C and Escape when the document has the focus (a press gives it; it is not in the Tab
//   order, its links and boxes are). A drag past the edge of `scrollId`'s element scrolls it. Copied text is plain: a
//   blank line between blocks, list markers when more than one block is selected, a tab between a table's cells.
//
// Styles (StyleSheet::defaults()): types markdown (the root: a column with the gap between blocks), mdheading (classes
// h1 to h6), mdparagraph, mdtext (the text in each of them), mdquote, mdlist (class loose), mditem, mdmarker, mdtask,
// mdcode, mdhtml, mdtable, mdrow (class header), mdcell, mdrule, mdlink, mdcopy, mdimages. A heading's size is
// `headingScale` times the text's, unless a rule sets textSize on it; bold comes from its rule. Two tokens are read
// when they are set: link (else accent) and codeBg (else surface); the others are the theme's and the derived ones.
//
// Cost: a build makes elements for the whole document, in view or not: about 0.2 ms per KB of text for a build with its
// styles and layout on a 2020s desktop core, so a chat's answer or a README is nothing and a book is best shown a
// chapter at a time. A leaf's wrapped lines are kept until its text, width or style changes, and only lines in the view
// are painted.

#include <funkgui/text/Highlighter.h>
#include <funkgui/text/Markdown.h>
#include <funkgui/ui/Element.h>
#include <funkgui/ui/View.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::ui
{
    // Faces (text/Fonts.h ids); 0: made from the text's face (see the top).
    struct MarkdownFonts
    {
        uint16_t bold = 0, italic = 0, boldItalic = 0;
        uint16_t mono = 0;                           // 0: the bundled monospaced face

        constexpr bool operator==(const MarkdownFonts&) const noexcept = default;
    };

    struct MarkdownOptions
    {
        MarkdownFonts fonts{};
        bool streaming = false;                      // the text is still arriving
        std::function<void(const std::string& url)> onLink{};
        std::function<void(size_t at, bool on)> onTask{};
        std::function<std::optional<Element>(const std::string& url, const std::string& alt)> image{};
        std::function<std::shared_ptr<const text::Highlighter>(std::string_view language)> highlighter{};
        bool copyButton = true;
        std::array<float, 6> headingScale{ 1.85f, 1.5f, 1.25f, 1.1f, 1.0f, 0.92f };
        std::string scrollId{};                      // the scroll container around it (a drag past its edge scrolls it)
    };

    Element markdown(BuildContext& cx, std::string_view id, std::string_view source, MarkdownOptions options = {});

    // ---- commands and reading back ----------------------------------------------------------------------------------
    // All answer for the element `id` as the last build made it, and do nothing (or answer "", false) when there is
    // none.

    // The document it shows: its blocks, for an outline of the headings, a word count.
    const text::MarkdownDocument* markdownDocument(View& view, std::string_view id);
    // The selected text as copying gives it.
    std::string markdownSelection(View& view, std::string_view id);
    void markdownSelectAll(View& view, std::string_view id);
    void markdownClearSelection(View& view, std::string_view id);

    // For tests and tools: where the text of the document is painted, in document order: a paragraph, a heading, a cell
    // or a code block each, its box in view px and its lines' text (without what wrapping hides).
    struct MarkdownTextInfo
    {
        std::string text;
        Rect bounds{};
        std::vector<std::string> lines;
    };
    std::vector<MarkdownTextInfo> markdownText(View& view, std::string_view id);
    // Leaves laid out (their text measured) since the element was made.
    uint64_t markdownLayouts(View& view, std::string_view id);
}

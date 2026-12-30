#pragma once

// Markdown, parsed (v0.30.0): CommonMark 0.31.2 with GitHub's tables, task lists, strikethrough and bare-URL links,
// read into plain C++ values. FunkGui's own parser: no library, no regular expressions, no recursion over the input.
// Core, JUCE-free, platform-neutral. ui::markdown (ui/Markdown.h) shows a document; this header is for code that wants
// the structure itself (an outline of the headings, a search index, a renderer of its own).
//
//   text::MarkdownDocument doc;
//   doc.update(source);
//   for (const auto& e : doc.blocks())
//       if (e.block->kind == text::MarkdownBlock::Kind::heading) ...
//
// The dialect
// - Every example of the CommonMark 0.31.2 specification gives the specification's HTML (tools/markdown/check_spec.py),
//   but the five that say a bare URL or address is not a link, which GitHub's autolinks make one.
// - Tables, task list items, strikethrough (one or two tildes) and extended autolinks (www., http://, https://, ftp://,
//   mailto: and e-mail addresses) follow the GitHub Flavored Markdown specification. Two deliberate differences: a row
//   with fewer cells than its table's header has only the cells it was given (GFM fills it with empty ones), and
//   GitHub's filter of dangerous HTML tags does not apply, because
// - raw HTML is data here: a block (htmlBlock) or inline (html) that holds the tags as they were written. Nothing
//   interprets them.
//
// A document that changes
// - update() compares the new source with the last one and parses only the top-level blocks the change can reach. An
//   edit in the middle of a long document, or text added at its end, costs the comparison (memory speed) plus about
//   two blocks; the other entries keep their `block` (the same pointer) and their `id`, so whoever caches what it made
//   of a block can go on using it. The result is always what a fresh parse of the whole source gives. A change to a
//   link reference definition also parses the blocks that name references again.
// - streaming (text that arrives in pieces: a chat reply, a log): what is only half there at the end of the source is
//   shown as what it is about to be, instead of flashing its punctuation: `**bold te` is bold text, an unclosed `code`
//   span is code, `[text](https://exa` is the link's text without a target, and a last line that so far holds only
//   the characters a block could start with (`-`, `##`, "```", `1.`, `|--`) waits until it says more. Pass
//   streaming = false once the text is complete: then it is parsed as it stands.
//
// Hostile input: any bytes are a document. The work and the memory are linear in the source, up to the logarithm of a
// table lookup: containers nest at most kMaxMarkdownDepth deep (a deeper `>` or list marker is text), a table has at
// most kMaxMarkdownColumns columns (a wider one is a paragraph), and a source longer than kMaxMarkdownBytes is cut at a
// line's end (truncated()). Link targets are given as written, whatever their scheme: check them before opening them.

#include <funkgui/text/TextStyle.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::text
{
    inline constexpr size_t kMaxMarkdownBytes = size_t{ 16 } << 20;
    inline constexpr int    kMaxMarkdownDepth = 32;          // block quotes, lists and list items, counted together
    inline constexpr int    kMaxMarkdownColumns = 128;

    // Where a link leads or where an image comes from: entities and backslash escapes resolved, nothing else changed
    // (no percent-encoding). A bare `www.` link gets "http://" and an e-mail address "mailto:", as in GFM.
    struct MarkdownLink
    {
        std::string url, title;
    };

    // A block's inline content is a flat list: an emphasis, strong, strike, link or image is an `enter` entry, its
    // content, and a `leave` entry of the same kind, always properly nested. The rest are leaves.
    struct MarkdownInline
    {
        enum class Kind : uint8_t { text, softBreak, hardBreak, code, html, emphasis, strong, strike, link, image };
        enum class Nest : uint8_t { leaf, enter, leave };

        Kind kind = Kind::text;
        Nest nest = Nest::leaf;
        std::string text;                                    // text, code, html
        std::shared_ptr<const MarkdownLink> link;            // on the `enter` of a link or an image
    };

    struct MarkdownBlock
    {
        // definitions: a paragraph that held only link reference definitions; it shows nothing.
        enum class Kind : uint8_t
        {
            paragraph, heading, codeBlock, htmlBlock, thematicBreak, quote, list, listItem, table, tableRow, tableCell,
            definitions
        };

        Kind kind = Kind::paragraph;
        bool ordered = false;                                // list
        bool tight = true;                                   // list: no blank line between its items
        bool header = false;                                 // tableRow (always the first) and its cells
        bool aligned = false;                                // tableCell: its column says `align` (`:--`, `:-:`, `--:`)
        Align align = Align::left;                           // tableCell
        int  level = 0;                                      // heading: 1 to 6. list, ordered: its first number
        int  task = -1;                                      // listItem: 0 `[ ]`, 1 `[x]`, -1 not a task
        size_t taskAt = 0;                                   // listItem with a task: the byte between the brackets,
                                                             // from the entry's `begin`
        std::string text;                                    // codeBlock, htmlBlock: the lines, each with its '\n'
        std::string info;                                    // codeBlock: what follows the opening fence (`cpp`)
        std::vector<MarkdownInline> inlines;                 // paragraph, heading, tableCell
        std::vector<MarkdownBlock>  children;                // quote, list, listItem, table, tableRow
    };

    class MarkdownDocument
    {
    public:
        // A top-level block: its bytes in source() run from `begin` to the next entry's (the blank lines after it
        // included). `id` is never 0 and unique in the document; it stays with the block while the text around it
        // changes, and an edited block keeps it.
        struct Entry
        {
            size_t   begin = 0, end = 0;
            uint64_t id = 0;
            std::shared_ptr<const MarkdownBlock> block;
        };

        MarkdownDocument();
        ~MarkdownDocument();
        MarkdownDocument(MarkdownDocument&&) noexcept;
        MarkdownDocument& operator=(MarkdownDocument&&) noexcept;

        // Makes this the document of `source` (copied). False when nothing changed.
        bool update(std::string_view source, bool streaming = false);

        const std::vector<Entry>& blocks() const noexcept;
        const std::string& source() const noexcept;          // the text parsed (without what streaming holds back)
        bool truncated() const noexcept;                     // it was longer than kMaxMarkdownBytes

        // Work done since the document was made (tests, profiling): lines read by the block parser, and blocks whose
        // inline content was parsed.
        struct Stats
        {
            uint64_t lines = 0, blocks = 0;
        };
        const Stats& stats() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}

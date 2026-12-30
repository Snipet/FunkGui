#pragma once

// Private to src/text: what the Markdown parser's two halves share (Markdown.cpp: blocks and the document;
// MarkdownInline.cpp: inline content, link reference definitions, entities).

#include <funkgui/text/Markdown.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace funkgui::text::md
{
    using LinkPtr = std::shared_ptr<const MarkdownLink>;
    using RefMap = std::unordered_map<std::string, LinkPtr>;     // by normalised label

    inline bool blank(char c) noexcept { return c == ' ' || c == '\t'; }
    inline bool space(char c) noexcept { return c == ' ' || (c >= '\t' && c <= '\r'); }
    inline bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
    inline bool alpha(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
    inline bool alnum(char c) noexcept { return alpha(c) || digit(c); }
    inline char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

    // `s` at `at` starts with `word` (lower case), in any case.
    bool startsWithCi(std::string_view s, size_t at, std::string_view word) noexcept;
    std::string_view trim(std::string_view s) noexcept;          // spaces, tabs and line ends

    // Backslash escapes and entities resolved, NUL bytes made U+FFFD.
    std::string unescape(std::string_view s);

    // The end of the HTML open tag, closing tag, comment, processing instruction, declaration or CDATA section that
    // starts at s[at] == '<', or npos. `tagsOnly`: an open or a closing tag only.
    size_t htmlEnd(std::string_view s, size_t at, bool tagsOnly) noexcept;

    // A link reference definition at the start of s: its end (0 when there is none), its normalised label and target.
    size_t parseDefinition(std::string_view s, std::string& label, MarkdownLink& out);

    struct InlineInput
    {
        std::string_view text;
        const RefMap*    refs = nullptr;
        bool             tail = false;       // the end of a streamed document: close what is open (text/Markdown.h)
    };
    // Appends to out. usesRefs is set when the text named a reference, defined or not.
    void parseInlines(const InlineInput& in, std::vector<MarkdownInline>& out, bool& usesRefs);
}

#pragma once

// Internal to FunkGui's sources (not installed, not API): what the recorder (src/canvas/CanvasText.cpp) and the text
// utilities (src/text/TextFit.cpp) need of the font registry (text/Fonts.h, src/text/Fonts.cpp) for a TextStyle whose
// font is not 0. Every function takes the registry's lock for its whole call.

#include <funkgui/canvas/PrimList.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace funkgui::fonts::detail
{
    // Canvas::begin(): rebuilds the dynamic atlas when a glyph did not fit it since the last call (text/Fonts.h).
    // Costs one relaxed atomic load when it has nothing to do.
    void frameBegin() noexcept;

    // text::width for st.font != 0: the bundled rule (advance * px / 48 + tracking per glyph, the widest digit's
    // advance for a tabular digit, nothing for a missing codepoint, no tracking after the last glyph) plus the face's
    // kerning between consecutive glyphs of one face. 0 for an unloaded face.
    float width(const char* utf8, const TextStyle& st) noexcept;

    // text::positions for st.font != 0 (text/TextFit.h).
    std::size_t positions(const char* utf8, const TextStyle& st, float* xs, std::size_t n) noexcept;

    // text::metrics for st.font != 0; all 0 for an unloaded face.
    text::TextMetrics metrics(const TextStyle& st) noexcept;

    // Lays out utf8 with its left edge at x and the top of its line box at yTop (the baseline at yTop + ascent), as
    // Canvas::text does for the bundled face, rasterising each glyph into the dynamic atlas the first time, and appends
    // one RunGlyph per drawn glyph to out (uncut). Each codepoint that draws nothing although it is not a space or
    // other blank (no face maps it, the face is not loaded, its outline was refused, or the atlas is full) is given to
    // missing(ctx, cp) (cp 0 for an undecodable sequence). Returns the atlas generation the glyphs' texels belong to.
    using MissingFn = void (*)(void* ctx, uint32_t codepoint);
    uint32_t layout(const char* utf8, float x, float yTop, const TextStyle& st, std::vector<RunGlyph>& out,
                    MissingFn missing, void* ctx);
}

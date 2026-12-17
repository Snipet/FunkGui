#pragma once

// Text measurement without a canvas (02 §5.8). width() is the one definition of a run's width: Canvas::textWidth and
// the detent-label fit rule (02 §8.3) use it, so what a probe measures is what the panel draws. It needs only a baked
// atlas (FontAtlasSdf::baked()); an unbaked atlas measures every run as 0 and fits nothing but the empty string.
//
// Measurement is HR's SdfCanvas::textWidth: per codepoint advance * px / 48 + tracking, the space advance for ' ', the
// widest digit's advance for digits of a tabular style, and no tracking after the last glyph. A codepoint the atlas
// does not hold adds nothing (it would draw nothing: HR skips it; the recorder counts it as a missing glyph).
//
// Typed text (preset names) is made printable by text::printable in text/LineEdit.h, with LineEdit (v0.6.0).

#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/TextStyle.h>

#include <cstddef>
#include <cstdint>

namespace funkgui::text
{
    // Decodes one UTF-8 codepoint at p and advances p past it (HR SdfCanvas.cpp:31-51). Malformed input (a stray
    // continuation byte, a lead byte whose continuation is missing, a 5- or 6-byte lead) returns 0 having consumed at
    // least one byte, so a loop over a bad string always ends. p must not point at the terminating NUL.
    uint32_t decodeUtf8(const char*& p) noexcept;

    // The run's advance width in logical px (== Canvas::textWidth). nullptr and "" measure 0.
    float width(const FontAtlasSdf&, const char* utf8, const TextStyle&) noexcept;

    // width(utf8) <= maxW.
    bool fits(const FontAtlasSdf&, const char* utf8, const TextStyle&, float maxW) noexcept;

    // v0.29.0: a style whose font is not 0 (text/Fonts.h) is measured in that face, whatever atlas is passed: its
    // glyphs' advances * px / 48 + tracking, the face's kerning between consecutive glyphs of one face (none next to a
    // tabular digit), fallback faces for what it lacks, a missing codepoint adding nothing, no tracking after the last
    // glyph (Canvas::text draws exactly this). An unloaded face measures 0. Font 0 is measured exactly as before.

    // Writes utf8 into out when it fits maxW. Otherwise writes the longest prefix of whole codepoints, with trailing
    // spaces removed, followed by U+2026 HORIZONTAL ELLIPSIS, whose width fits maxW (HR PresetPanel.cpp:81, which
    // faked the ellipsis with ".."); when not even the ellipsis alone fits, writes "". The text is also cut to fit the
    // buffer: n bytes including the NUL. Returns the number of source bytes kept (the whole strlen(utf8) when nothing
    // was cut, so a caller tests `== strlen`), or -1 when out is null or n == 0.
    int fitEllipsis(const FontAtlasSdf&, const char* utf8, const TextStyle&, float maxW, char* out, size_t n) noexcept;

    // ---- v0.29.0 additions -------------------------------------------------------------------------------------------

    // A style's vertical metrics in logical px (the style's px scales the face's numbers at the base size, 48):
    // ascent and descent (both >= 0; Canvas::text puts the baseline at yTop + ascent), lineHeight (ascent + descent +
    // the face's line gap; the bundled face: its atlas's lineHeight), capHeight and xHeight (from the outlines of 'H'
    // and 'x'), and em (the face's em square: px * unitsPerEm / (ascender - descender)). All 0 for an unloaded face
    // (and for font 0 when the atlas is not baked).
    struct TextMetrics
    {
        float ascent = 0.0f;
        float descent = 0.0f;
        float lineHeight = 0.0f;
        float capHeight = 0.0f;
        float xHeight = 0.0f;
        float em = 0.0f;
    };
    TextMetrics metrics(const FontAtlasSdf&, const TextStyle&) noexcept;
    // The same with the process-wide atlas (text/FontService.h) for font 0.
    TextMetrics metrics(const TextStyle&);

    // The pen after each codepoint of utf8 (tracking included), for a caret and for wrapping: xs[i] for codepoint i,
    // at most n written (xs may be null to count), and the number of codepoints returned. The width of the first k
    // codepoints is xs[k - 1] - tracking when that is > 0 (width()'s rule); a missing codepoint repeats the pen before
    // it. One pass, so measuring every prefix of a line costs one call.
    size_t positions(const FontAtlasSdf&, const char* utf8, const TextStyle&, float* xs, size_t n) noexcept;

    // v0.29.0: positions() with the face's kerning applied or not (kerning == false: every glyph at its advance alone,
    // for a specimen's "unkerned" row). Font 0 has no kerning: both give the same.
    size_t positions(const FontAtlasSdf&, const char* utf8, const TextStyle&, float* xs, size_t n,
                     bool kerning) noexcept;
}

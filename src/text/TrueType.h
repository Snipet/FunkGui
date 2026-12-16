#pragma once

// Internal to FunkGui's sources (not installed, not API): one TrueType or OpenType face read from untrusted bytes, for
// the font registry (src/text/Fonts.cpp, text/Fonts.h). stb_truetype (third_party/stb) is compiled in TrueType.cpp
// alone, inside a namespace and with internal linkage, and is used for two things only: a glyph's outline (TrueType
// quadratic or CFF Type 2 charstrings) and the rasterising of that outline into coverage. Everything stb_truetype
// would read on its own without a bound is read here instead, through bounds-checked readers: the table directory
// (and a TrueType Collection's header), the cmap, the horizontal metrics, the kerning (GPOS PairPos of the 'kern'
// feature, else the 'kern' table) and the CFF table's structure. A glyph's TrueType data (its contours, flags,
// coordinates and composite components, recursively) is walked with the same bounds before stb_truetype is given it.
//
// Not guarded (stated in text/Fonts.h): a CFF charstring's subroutine calls are limited in depth (10, stb_truetype's)
// but not in number, so a crafted CFF glyph can take long to outline; stb_truetype converts a composite component's
// transformed coordinates to 16 bits without checking the range (undefined behaviour in C++ for an out-of-range value,
// a wrapped or clamped coordinate on every platform FunkGui targets).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace funkgui::detail
{
    class TrueTypeFace
    {
    public:
        static constexpr std::size_t kMaxBytes = 64u << 20;    // a larger file is refused before it is read
        static constexpr int kMaxGlyphSide = 512;               // a glyph's cell at the base size, texels per side

        TrueTypeFace();
        ~TrueTypeFace();
        TrueTypeFace(const TrueTypeFace&) = delete;
        TrueTypeFace& operator=(const TrueTypeFace&) = delete;

        // Takes the bytes and checks them; false (with why) when they are not a face this can read: not sfnt or TTC,
        // faceIndex out of range, a table outside the file, a required table missing or too short, no Unicode cmap,
        // no outlines (glyf + loca, or CFF; CFF2 and bitmap-only fonts are refused), or vertical metrics that give no
        // height.
        bool open(std::vector<uint8_t> bytes, int faceIndex, std::string& why);

        int  glyphCount() const noexcept;
        int  unitsPerEm() const noexcept;
        int  ascender() const noexcept;                      // font units, > 0 (hhea, else OS/2 typo)
        int  descender() const noexcept;                     // font units, <= 0
        int  lineGap() const noexcept;                       // font units, >= 0
        int  capHeight() const noexcept;                     // OS/2 sCapHeight when the table has it, else 0
        int  xHeight() const noexcept;                       // OS/2 sxHeight likewise
        bool isCff() const noexcept;

        uint32_t glyphIndex(uint32_t codepoint) const noexcept;   // 0 when the face has none
        int      advance(uint32_t glyph) const noexcept;          // font units (hmtx), 0 out of range
        int      kerning(uint32_t left, uint32_t right) const noexcept;   // font units, added to left's advance

        // The glyph's outline at `scale` px per font unit, y down: its control-point bounds (x0, y0, x1, y1 in px
        // relative to the pen on the baseline). False when it has no outline (a space) or the outline was refused.
        bool bounds(uint32_t glyph, float scale, float& x0, float& y0, float& x1, float& y1) const;

        // Coverage (0..1, w x h, row-major from the top) of the outline at `scale`, with its bounds' left and top edges
        // pad texels inside the bitmap: w = ceil(x1 - x0) + 2 pad, h likewise (FontAtlasSdf's bake places the outline
        // so). 1 when drawn; 0 when the glyph has no outline (a space); -1 when its outline was refused (malformed, or a
        // side would exceed kMaxGlyphSide).
        int coverage(uint32_t glyph, float scale, int pad, std::vector<float>& cov, int& w, int& h, float& x0,
                      float& y0) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}

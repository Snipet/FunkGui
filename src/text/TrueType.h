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
// The work a glyph may cost is bounded before stb_truetype does it (the budgets below, text/Fonts.h states them and
// what they were measured against): a CFF glyph's charstring is first run by a replica of stb_truetype's interpreter
// that only counts (cffOps: the same bytes read by stb_truetype's own buffer functions, the same stack, the same
// subroutine calls and errors, no outline), and refused over kMaxCharstringOps; a TrueType glyph's points and
// components are counted through its composite tree; the outline's flattened edges and their length in texels are
// counted before stb_truetype's rasteriser runs (coverage() makes stbtt_Rasterize's two calls itself, with the checks
// between them, so what it draws is what stbtt_Rasterize draws). A glyph over a budget is refused: it is a missing
// glyph, and the face stays usable.
//
// Not guarded (stated in text/Fonts.h): stb_truetype converts a composite component's transformed coordinates to 16
// bits without checking the range (undefined behaviour in C++ for an out-of-range value, a wrapped or clamped
// coordinate on every platform FunkGui targets).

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

        // v0.29.0 budgets (text/Fonts.h gives the measurements behind each).
        static constexpr int64_t kMaxCharstringOps = 1 << 14;  // CFF: interpreter steps of one charstring pass
        static constexpr int     kMaxComponents = 128;          // TrueType: composite components, recursively
        static constexpr int64_t kMaxPoints = 1 << 14;          // TrueType: points, summed over the components
        static constexpr int64_t kMaxEdges = 1 << 14;           // flattened outline edges given to the rasteriser
        static constexpr int64_t kMaxEdgeSpan = 1 << 18;        // their summed |dx| + |dy| + 1, texels
        static constexpr int     kMaxKernSubtables = 1024;      // GPOS PairPos subtables kept; over it: no kerning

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

        // True when the face's GPOS 'kern' feature names more PairPos subtables than kMaxKernSubtables (after
        // removing repeats): kerning() is then 0 for every pair (the 'kern' table is not used instead).
        bool kerningOverBudget() const noexcept;

        // The family name from the name table (name ID 16, else 1; Windows Unicode, else Unicode, else Mac Roman's
        // ASCII), as UTF-8 of at most 255 bytes with control characters dropped; "" when the face has none. Read at open().
        const std::string& family() const noexcept;

        uint32_t glyphIndex(uint32_t codepoint) const noexcept;   // 0 when the face has none
        int      advance(uint32_t glyph) const noexcept;          // font units (hmtx), 0 out of range
        int      kerning(uint32_t left, uint32_t right) const noexcept;   // font units, added to left's advance

        // What a glyph costs, for the budgets' measurements (tools, tests): CFF interpreter steps of one pass (0 for
        // TrueType; -1 past kMaxCharstringOps), TrueType points and components (0 for CFF), the outline's vertices, and
        // at `scale` its flattened edges and their span in texels (both 0 when it has no outline). False when the
        // glyph is refused before stb_truetype sees it (a malformed TrueType glyph, or a CFF one over its budget).
        struct Cost
        {
            int64_t ops = 0, points = 0, components = 0, vertices = 0, edges = 0, span = 0;
        };
        bool cost(uint32_t glyph, float scale, Cost& out) const;

        // The glyph's outline at `scale` px per font unit, y down: its control-point bounds (x0, y0, x1, y1 in px
        // relative to the pen on the baseline). False when it has no outline (a space) or the outline was refused.
        bool bounds(uint32_t glyph, float scale, float& x0, float& y0, float& x1, float& y1) const;

        // Coverage (0..1, w x h, row-major from the top) of the outline at `scale`, with its bounds' left and top edges
        // pad texels inside the bitmap: w = ceil(x1 - x0) + 2 pad, h likewise (FontAtlasSdf's bake places the outline
        // so). 1 when drawn; 0 when the glyph has no outline (a space); -1 when its outline was refused (malformed, or a
        // side would exceed kMaxGlyphSide).
        // `slant` (v0.30.0) leans the outline to the right by that many units a unit of height, about the baseline,
        // before anything is measured (fonts::oblique()); 0 is the outline as it is.
        int coverage(uint32_t glyph, float scale, int pad, std::vector<float>& cov, int& w, int& h, float& x0,
                      float& y0, float slant = 0.0f) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}

#pragma once

// Loadable fonts (v0.29.0): TrueType and OpenType faces an application loads at run time, drawn beside the bundled
// face. A TextStyle whose `font` is 0 (the default) is the bundled monospaced face through FontAtlasSdf, exactly as
// before; any other value names a face of this registry, and Canvas::text records it as a text run
// (canvas/PrimList.h TextRun) that every sink draws.
//
// What a loaded face gives: proportional advances from its hmtx, kerning from its GPOS 'kern' feature (PairPos
// formats 1 and 2, the first glyph's XAdvance; of the default language of script DFLT, else latn) or else its legacy
// 'kern' table, any codepoint its cmap maps (formats 0, 4, 6, 12: the whole of Unicode), with fallback faces for the
// codepoints it lacks. What it does not give: shaping (no ligatures, no contextual forms, no Arabic or Indic joining,
// no combining-mark positioning, no bidirectional reordering: one codepoint is one glyph, left to right), vertical
// text, hinting, colour glyphs (COLR, sbix, CBDT, SVG: an emoji draws as its monochrome outline when the face has
// one) and CFF2 (variable OpenType) outlines. A variable TrueType face draws its default instance.
//
// Glyphs are single-channel signed distance fields at the bundled atlas's convention (FontAtlasSdf::kBasePx 48,
// kSpread 6, edge at 0.5), rasterised from the outline by stb_truetype (third_party/stb) into coverage and turned into
// a field by the bundled bake's own distance transform, so TextStyle::weight, the antialiasing and FrameInfo::textGamma
// act on them as on bundled text. TextStyle::px means what it means for the bundled face: the face's ascent plus
// descent (hhea, else OS/2's typographic values), not its em; text::metrics() gives the em in px for a style, so a
// CSS-style size s is px = s * style.px / metrics(style).em.
//
// The registry is process-wide, created on first use and never destroyed: every function here may be called from any
// thread. Recording text (Canvas::text with font != 0) rasterises each glyph the first time it is drawn, on the
// recording thread: about 0.05 to 0.3 ms per glyph at the base size (a Latin alphabet in 5 to 20 ms), once per process
// and atlas generation. prewarm() does it ahead of time.
//
// The locking rule (v0.29.0): one mutex guards the registry's state (ids, names, fallbacks, the per-face caches and the
// atlas), and nothing that depends on a font's bytes alone runs while it is held. load() and loadFile() read and check
// the file and measure 'H', 'x' and the digits before taking it (only to give the face its id); Canvas::text and
// prewarm() outline and rasterise each new glyph into a distance field outside it, taking it only to look glyphs up
// and to copy finished fields into the atlas (prewarm in chunks of 4096 codepoints); the measuring functions
// (text::width, positions, fitEllipsis, metrics) hold it for one walk of their text, which reads cached advances and
// kerning but never an outline. So a slow face (every glyph within the budgets below) slows only the thread that loads
// or draws it, and another thread measuring or drawing text in another face waits at most for one such walk or copy.
//
// The dynamic glyph atlas: one R8 texture for every loaded face, separate from the bundled atlas. It starts at
// atlasLimits().initial texels square (1024) and doubles, keeping every placed glyph at its texel position, up to
// atlasLimits().max (4096). A glyph that does not fit then is drawn as missing (PrimList::missingGlyphs counts it),
// is not tried again in that atlas generation, and marks the atlas full. The next Canvas::begin() (of any canvas)
// rebuilds the atlas empty under a new generation, and glyphs are rasterised again as they are drawn, unless the
// rebuild would not help (v0.29.0, the eviction rule): when the generation itself began with such a rebuild, ran
// short within 4 Canvas::begin() calls of it, and holds no glyph left undrawn in the last 4 begin() calls, what the
// frames draw does not fit the atlas: it is kept, its generation stays, each frame draws what fits and counts the rest
// as missing, until a glyph has gone 4 begin() calls undrawn (the text changed). So a frame that needs more glyphs than
// fit converges after one rebuild (its repeats record the same runs: PrimList::sameDrawing holds), and a cell larger
// than atlasLimits().max can hold is a missing glyph, never a full atlas. A recorded text run holds the generation its
// texel coordinates belong to; a sink skips a run of an older generation (it would sample the wrong glyphs), so a frame
// kept and drawn again after another canvas's begin() rebuilt the atlas loses its loaded-face text until it is recorded
// again. A frame draws at most as many distinct glyphs as fit the largest atlas (several thousand at 4096).
//
// Font bytes are untrusted: a file that is not a face this can read is refused with a reason, never a crash. The
// table directory, cmap, metrics, kerning tables, name table, CFF structure and every TrueType glyph (recursively
// through its composite components, at most 8 deep) are read with bounds; allocations are bounded before they are made
// (64 MiB a file, 512 texels a glyph side, 64 MiB an stb_truetype allocation, a fixed 8 KiB set for each list of
// indices the file gives), and load() also turns an allocation failure into a refusal where exceptions are enabled.
// The work is bounded too (v0.29.0, each budget against the largest need measured in 202 faces installed on a Linux
// machine: DejaVu, Liberation, Noto, FreeFont, Inter (TTF and OTF), Crimson Pro, IPA Gothic, WenQuanYi Zen Hei,
// Unifont (CFF, 57,000 glyphs), the URW base 35 (CFF) and others):
// - a CFF glyph's charstring may take 16,384 interpreter steps (operators and operands, subroutine calls included);
//   the most measured is 569;
// - a TrueType glyph may have 16,384 points (summed over its components; most measured 1,100) and 128 components
//   (most measured 21);
// - its outline, flattened at the base size, may have 16,384 edges (most measured 651) whose |dx| + |dy| + 1 sum to
//   262,144 texels (most measured 2,021): the rasteriser's work;
// - a face's GPOS 'kern' feature may name 1,024 PairPos subtables (repeats removed; most measured 42): over it the
//   face loads without kerning (FontInfo::kerningOff).
// A glyph over a budget is a missing glyph; the face stays usable. With every budget at its limit, loading a face and
// measuring and drawing a glyph take tens of milliseconds, not seconds. Not guarded: stb_truetype converts
// out-of-range composite coordinates to 16 bits unchecked (a wrapped coordinate).

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::fonts
{
    // The bundled face's id (TextStyle::font's default). It is not in this registry: has(0) is false.
    inline constexpr uint16_t kBundled = 0;

    // Loads a TrueType (.ttf), OpenType (.otf, CFF outlines) or collection (.ttc, face `faceIndex`) face from a copy of
    // the bytes and returns its id (1 or more), or 0 with *why (when given) saying why it was refused. `name` is what
    // find() knows it by ("" leaves it unnamed); a name already in use is taken over by the new face. Ids are never
    // reused in a process (65535 loads at most).
    uint16_t load(std::span<const uint8_t> ttfOrOtf, std::string_view name = {}, std::string* why = nullptr,
                  int faceIndex = 0);

    // load() of a file's bytes (media::readFile: a UTF-8 path, std::FILE, _wfopen on Windows; at most 64 MiB). 0 with *why when it cannot be read or loaded.
    uint16_t loadFile(const char* path, std::string_view name = {}, std::string* why = nullptr, int faceIndex = 0);

    // Best effort: the first of a list of well-known system UI faces that loads, named "system-ui" (Windows: Segoe UI,
    // Arial; macOS: SF Pro, Helvetica Neue, Helvetica, Arial; Linux: DejaVu Sans, Noto Sans, Liberation Sans, Inter,
    // Ubuntu, Cantarell), read with std::FILE from their usual paths; no platform API. The face already loaded under
    // that name when there is one. 0 (with *why) when none of them loads (a browser has no such files). Which file it
    // read: FontInfo::source.
    uint16_t loadSystemUi(std::string* why = nullptr);

    // Removes the face. Its id draws nothing from then on (text in it counts as missing glyphs) and is never given to
    // another face; its glyphs stay in the atlas, unused, until the atlas is next rebuilt. False when id is not loaded.
    bool unload(uint16_t id);

    bool     has(uint16_t id);                   // loaded now
    uint16_t find(std::string_view name);        // the loaded face of that name, or 0

    // Where a codepoint the face lacks is looked up: the face's own fallbacks in order, then the global list in order
    // (a face is never its own fallback; the fallbacks' fallbacks are not followed; unloaded ids are skipped). The
    // bundled face (0) cannot be a fallback: load its bytes (text/BundledFont.h) as a face to fall back on it.
    // A codepoint no face has is a missing glyph: it draws nothing, adds no width and is counted.
    void setFallbacks(uint16_t id, std::span<const uint16_t> fallbacks);
    void setGlobalFallbacks(std::span<const uint16_t> fallbacks);

    // v0.30.0: a slanted version of a face, for text that must lean when no italic face was loaded: the same outlines
    // sheared about the baseline (0.2 to the right a unit of height) before they are rasterised, with the face's
    // advances, kerning, metrics and fallbacks (setFallbacks on the face sets them for both; a fallback's glyphs stand
    // upright). `id` may be kBundled. The same id every time it is asked for one face; an oblique face is its own
    // oblique. It is a face like any other, unnamed; unloading the face it was made of unloads it too. 0 when `id` is not
    // loaded. A real italic, when there is one, is the better choice.
    uint16_t oblique(uint16_t id);

    // A face's numbers in its font units (FontInfo::unitsPerEm per em).
    struct FontInfo
    {
        std::string name;
        int  unitsPerEm = 0;
        int  ascender = 0;                       // > 0
        int  descender = 0;                      // <= 0
        int  lineGap = 0;                        // >= 0
        int  capHeight = 0;                      // the top of the outline of 'H' (else OS/2's sCapHeight, else 0)
        int  xHeight = 0;                        // of 'x' likewise (else OS/2's sxHeight, else 0)
        int  glyphCount = 0;
        bool cff = false;                        // CFF (PostScript) outlines rather than TrueType's
        // v0.29.0 additions.
        std::string family;                      // the font's family name (its name table: ID 16, else 1), as UTF-8
                                                 // (at most 255 bytes); the registry name when the font has none
        std::string source;                      // the file loadFile() / loadSystemUi() read it from; "" for load()
        bool kerningOff = false;                 // its kerning was over the budget above: drawn without kerning
    };
    bool info(uint16_t id, FontInfo& out);       // false when id is not loaded

    // Whether the face (with its fallbacks when asked) maps the codepoint to a glyph.
    bool hasGlyph(uint16_t id, uint32_t codepoint, bool withFallbacks = true);

    // Rasterises every glyph of utf8 (as Canvas::text would draw it in that face) into the atlas now, so the first
    // frame that draws them does not. Returns how many were added.
    int prewarm(uint16_t id, std::string_view utf8);

    // ---- the dynamic glyph atlas (sinks, tests, diagnostics) ----------------------------------------------------------

    struct AtlasLimits
    {
        int initial = 1024;                      // texels per side, a power of two 64..4096
        int max = 4096;                          // likewise, >= initial
    };
    // Sets the sizes (rounded up to powers of two, clamped as above) and empties the atlas under a new generation.
    // For tests and for applications that want a smaller ceiling; not for every frame.
    void setAtlasLimits(const AtlasLimits&);
    AtlasLimits atlasLimits();

    struct AtlasStats
    {
        int      side = 0;                       // texels per side now (0 before the first glyph)
        uint32_t generation = 0;                 // changes when the atlas is rebuilt (texel positions become invalid)
        uint64_t revision = 0;                   // changes whenever a texel or the size changes
        int      glyphs = 0;                     // placed in this generation
        uint32_t grows = 0, rebuilds = 0;        // over the process's life
        bool     full = false;                   // a glyph did not fit in this generation (the eviction rule above
                                                 // decides whether the next Canvas::begin() rebuilds)
        float    used = 0.0f;                    // fraction of the area below the packer's shelves
        uint64_t rasterised = 0;                 // v0.29.0: glyphs outlined and rasterised over the process's life
    };
    AtlasStats atlasStats();

    // A sink's copy of the atlas, brought up to date by syncAtlas(). A default-constructed one has seen nothing.
    struct AtlasUpload
    {
        // What the copy holds (in and out).
        int      side = 0;
        uint32_t generation = 0;
        uint64_t revision = 0;
        // What changed (out): the whole atlas (`whole`: side changed, a new generation, or a revision too old to
        // know), or the rectangle x, y, w, h of texels whose rows are in `pixels` (w * h bytes, row-major).
        bool whole = false;
        int  x = 0, y = 0, w = 0, h = 0;
        std::vector<uint8_t> pixels;
    };
    // False when nothing changed since what u describes; else fills the out fields and records the new state in u.
    bool syncAtlas(AtlasUpload& u);

    // ---- v0.29.0 addition: when a kept frame's text runs go stale (hosts) --------------------------------------------
    // A number that changes whenever a text run recorded before may no longer draw what a new recording would: the
    // atlas was rebuilt or emptied (a full atlas at Canvas::begin(), setAtlasLimits: the run's texels are gone, and
    // every sink draws it as nothing, counting it: BgfxSink::lastSkipped().staleTextRuns, WebGlSink::staleTextRuns()),
    // a face was unloaded (its text should now be missing) or fallbacks were set (another face may now draw a
    // codepoint). It never changes otherwise (not when glyphs are added or the atlas grows: those keep every texel).
    // One atomic read, no lock; any thread. 0 before any of those happened in the process.
    // The host's rule: a frame kept to be drawn again (an unchanged frame skipped, capture(), an exposed window) is
    // re-recorded when generation() changed since the frame was recorded, as when images::generation() changed.
    uint64_t generation() noexcept;
}

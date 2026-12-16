#include "TrueType.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

// The one translation unit that compiles stb_truetype (third_party/stb, unmodified; third_party/README.md), and the
// bounds-checked reading of everything around it (TrueType.h says which parts are stb_truetype's and which are read
// here).
//
// Collision-proof: STBTT_STATIC gives its functions internal linkage, and the header is included inside the namespace
// below, so its types (stbtt_fontinfo, stbtt_vertex, ...) are FunkGui's own and never meet another copy of stb_truetype
// in the process or in a consumer's target. Every C library function it would include a header for is defined first
// (STBTT_ifloor ... STBTT_memset), so nothing from the C library is declared inside the namespace. STBTT_assert is
// nothing: the asserts guard stb_truetype's own invariants, and the bounded buffers it reads CFF data through clamp
// rather than assert. STBTT_malloc refuses a request above kMaxAlloc (stb_truetype checks every allocation it makes).
// Its warnings are silenced around the include only.

namespace funkgui::detail::stbtt_alloc
{
    inline constexpr std::size_t kMaxAlloc = 64u << 20;

    inline void* allocate(std::size_t n) noexcept { return n == 0 || n > kMaxAlloc ? nullptr : std::malloc(n); }
}

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_ifloor(x) (static_cast<int>(std::floor(x)))
#define STBTT_iceil(x) (static_cast<int>(std::ceil(x)))
#define STBTT_sqrt(x) std::sqrt(x)
#define STBTT_pow(x, y) std::pow(x, y)
#define STBTT_fmod(x, y) std::fmod(x, y)
#define STBTT_cos(x) std::cos(x)
#define STBTT_acos(x) std::acos(x)
#define STBTT_fabs(x) std::fabs(x)
#define STBTT_malloc(x, u) ((void)(u), ::funkgui::detail::stbtt_alloc::allocate(static_cast<std::size_t>(x)))
#define STBTT_free(x, u) ((void)(u), std::free(x))
#define STBTT_assert(x) ((void)0)
#define STBTT_strlen(x) std::strlen(x)
#define STBTT_memcpy std::memcpy
#define STBTT_memset std::memset

#if defined(__clang__)
  #pragma clang diagnostic push
  #pragma clang diagnostic ignored "-Wunknown-warning-option"
  #pragma clang diagnostic ignored "-Wunused-function"
  #pragma clang diagnostic ignored "-Wunused-parameter"
  #pragma clang diagnostic ignored "-Wunused-but-set-variable"
  #pragma clang diagnostic ignored "-Wunused-variable"
  #pragma clang diagnostic ignored "-Wsign-compare"
  #pragma clang diagnostic ignored "-Wshadow"
  #pragma clang diagnostic ignored "-Wimplicit-fallthrough"
  #pragma clang diagnostic ignored "-Wcast-qual"
  #pragma clang diagnostic ignored "-Wcomma"
  #pragma clang diagnostic ignored "-Wold-style-cast"
  #pragma clang diagnostic ignored "-Wmissing-field-initializers"
  #pragma clang diagnostic ignored "-Wdouble-promotion"
  #pragma clang diagnostic ignored "-Wimplicit-int-float-conversion"
  #pragma clang diagnostic ignored "-Wimplicit-float-conversion"
  #pragma clang diagnostic ignored "-Wfloat-conversion"
  #pragma clang diagnostic ignored "-Wshorten-64-to-32"
  #pragma clang diagnostic ignored "-Wsign-conversion"
  #pragma clang diagnostic ignored "-Wconversion"
  #pragma clang diagnostic ignored "-Wextra-semi-stmt"
  #pragma clang diagnostic ignored "-Wzero-as-null-pointer-constant"
  #pragma clang diagnostic ignored "-Wcast-align"
  #pragma clang diagnostic ignored "-Wfloat-equal"
  #pragma clang diagnostic ignored "-Wmissing-prototypes"
  #pragma clang diagnostic ignored "-Wpedantic"
#elif defined(__GNUC__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wunused-but-set-variable"
  #pragma GCC diagnostic ignored "-Wunused-variable"
  #pragma GCC diagnostic ignored "-Wsign-compare"
  #pragma GCC diagnostic ignored "-Wshadow"
  #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
  #pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
  #pragma warning(push, 0)
#endif

namespace funkgui::detail::stbtt
{
#include "../../third_party/stb/stb_truetype.h"
}

#if defined(__clang__)
  #pragma clang diagnostic pop
#elif defined(__GNUC__)
  #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
  #pragma warning(pop)
#endif

namespace funkgui::detail
{
    namespace
    {
        // Big-endian reads of [base, base + size): a read that does not fit gives 0. Every offset is a uint64_t so
        // that a sum of two 32-bit offsets cannot wrap.
        struct Reader
        {
            const uint8_t* p = nullptr;
            uint64_t n = 0;

            bool has(uint64_t off, uint64_t len) const noexcept { return off <= n && len <= n - off; }
            uint32_t u8(uint64_t off) const noexcept { return has(off, 1) ? p[off] : 0u; }
            uint32_t u16(uint64_t off) const noexcept
            {
                return has(off, 2) ? (static_cast<uint32_t>(p[off]) << 8) | p[off + 1] : 0u;
            }
            int32_t s16(uint64_t off) const noexcept { return static_cast<int16_t>(static_cast<uint16_t>(u16(off))); }
            uint32_t u32(uint64_t off) const noexcept
            {
                return has(off, 4) ? (static_cast<uint32_t>(p[off]) << 24) | (static_cast<uint32_t>(p[off + 1]) << 16)
                                         | (static_cast<uint32_t>(p[off + 2]) << 8) | p[off + 3]
                                   : 0u;
            }
            Reader sub(uint64_t off, uint64_t len) const noexcept
            {
                if (!has(off, 0))
                    return {};
                return { p + off, std::min(len, n - off) };
            }
        };

        constexpr uint32_t tag(const char (&t)[5]) noexcept
        {
            return (static_cast<uint32_t>(static_cast<uint8_t>(t[0])) << 24)
                 | (static_cast<uint32_t>(static_cast<uint8_t>(t[1])) << 16)
                 | (static_cast<uint32_t>(static_cast<uint8_t>(t[2])) << 8) | static_cast<uint8_t>(t[3]);
        }

        struct Table
        {
            uint64_t off = 0, len = 0;
            bool present = false;
        };

        int bitCount(uint32_t v) noexcept { return std::popcount(v); }
    }

    struct TrueTypeFace::Impl
    {
        std::vector<uint8_t> bytes;
        Reader all;
        stbtt::stbtt_fontinfo info{};
        int numGlyphs = 0, upem = 0, asc = 0, desc = 0, gap = 0, cap = 0, xh = 0, numLong = 0;
        bool cff = false, locaLong = false;
        Table head, hhea, hmtx, maxp, loca, glyf, cmap, os2, gpos, kern, cffTable;

        // cmap: the chosen subtable, as a reader over it, its format, and whether it is a symbol cmap (U+F0xx).
        Reader map;
        uint32_t mapFormat = 0;
        bool symbol = false;

        // kerning: each 'kern' lookup's PairPos subtables (offsets in the GPOS table, extensions resolved), in lookup
        // order; or the 'kern' table's first subtable (format 0, horizontal).
        Reader gposR;
        std::vector<std::vector<uint32_t>> kernLookups;
        Reader kernPairs;                           // the pairs array of the 'kern' table, 6 bytes each
        uint32_t kernCount = 0;

        uint32_t lookup(uint32_t cp) const noexcept;
        int gposKern(uint32_t g1, uint32_t g2) const noexcept;
        int tableKern(uint32_t g1, uint32_t g2) const noexcept;
        bool glyphSafe(uint32_t glyph, int depth, int& components, int64_t& points) const noexcept;
        bool chooseCmap() noexcept;
        void prepareKerning() noexcept;
        bool prepareCff(std::string& why) noexcept;
        int shape(uint32_t glyph, stbtt::stbtt_vertex** out) const;
    };

    TrueTypeFace::TrueTypeFace() : impl_(std::make_unique<Impl>()) {}
    TrueTypeFace::~TrueTypeFace() = default;

    bool TrueTypeFace::open(std::vector<uint8_t> bytes, int faceIndex, std::string& why)
    {
        Impl& m = *impl_;
        m = Impl{};
        if (bytes.size() < 12)
        {
            why = "too short to be a font";
            return false;
        }
        if (bytes.size() > kMaxBytes)
        {
            why = "larger than 64 MiB";
            return false;
        }
        m.bytes = std::move(bytes);
        m.all = { m.bytes.data(), m.bytes.size() };
        const Reader& r = m.all;

        // A collection's header names each face's offset table.
        uint64_t start = 0;
        if (r.u32(0) == tag("ttcf"))
        {
            const uint32_t count = r.u32(8);
            if (faceIndex < 0 || static_cast<uint32_t>(faceIndex) >= count || !r.has(12 + 4ull * static_cast<uint64_t>(faceIndex), 4))
            {
                why = "the collection has no face " + std::to_string(faceIndex);
                return false;
            }
            start = r.u32(12 + 4ull * static_cast<uint64_t>(faceIndex));
        }
        else if (faceIndex != 0)
        {
            why = "not a collection: only face 0";
            return false;
        }
        const uint32_t version = r.u32(start);
        if (version != 0x00010000u && version != tag("true") && version != tag("OTTO"))
        {
            why = "not a TrueType or OpenType font";
            return false;
        }
        const uint32_t numTables = r.u16(start + 4);
        if (numTables == 0 || !r.has(start + 12, 16ull * numTables))
        {
            why = "the table directory is outside the file";
            return false;
        }
        Table cff2;
        for (uint32_t i = 0; i < numTables; ++i)
        {
            const uint64_t rec = start + 12 + 16ull * i;
            const uint32_t t = r.u32(rec);
            Table tb{ r.u32(rec + 8), r.u32(rec + 12), true };
            Table* dst = nullptr;
            if (t == tag("head")) dst = &m.head;
            else if (t == tag("hhea")) dst = &m.hhea;
            else if (t == tag("hmtx")) dst = &m.hmtx;
            else if (t == tag("maxp")) dst = &m.maxp;
            else if (t == tag("loca")) dst = &m.loca;
            else if (t == tag("glyf")) dst = &m.glyf;
            else if (t == tag("cmap")) dst = &m.cmap;
            else if (t == tag("OS/2")) dst = &m.os2;
            else if (t == tag("GPOS")) dst = &m.gpos;
            else if (t == tag("kern")) dst = &m.kern;
            else if (t == tag("CFF ")) dst = &m.cffTable;
            else if (t == tag("CFF2")) dst = &cff2;
            if (dst == nullptr)
                continue;
            if (!r.has(tb.off, tb.len))
            {
                why = "a table lies outside the file";
                return false;
            }
            if (!dst->present)
                *dst = tb;                                   // the first of a repeated tag, as stb_truetype finds
        }

        if (!m.head.present || m.head.len < 54 || !m.hhea.present || m.hhea.len < 36 || !m.maxp.present
            || m.maxp.len < 6 || !m.hmtx.present || !m.cmap.present)
        {
            why = "a required table (head, hhea, maxp, hmtx, cmap) is missing or too short";
            return false;
        }
        m.upem = static_cast<int>(r.u16(m.head.off + 18));
        if (m.upem < 16 || m.upem > 16384)
        {
            why = "unitsPerEm outside 16..16384";
            return false;
        }
        const int32_t locFormat = r.s16(m.head.off + 50);
        m.numGlyphs = static_cast<int>(r.u16(m.maxp.off + 4));
        m.numLong = std::min(static_cast<int>(r.u16(m.hhea.off + 34)), m.numGlyphs);
        if (m.numGlyphs < 1 || m.numLong < 1 || m.hmtx.len < 4ull * static_cast<uint64_t>(m.numLong))
        {
            why = "no glyphs, or horizontal metrics that do not fit their table";
            return false;
        }

        // Vertical metrics: hhea, else OS/2's typographic ones.
        m.asc = r.s16(m.hhea.off + 4);
        m.desc = r.s16(m.hhea.off + 6);
        m.gap = r.s16(m.hhea.off + 8);
        if (m.os2.present && m.os2.len >= 78 && !(m.asc - m.desc > 0))
        {
            m.asc = r.s16(m.os2.off + 68);
            m.desc = r.s16(m.os2.off + 70);
            m.gap = r.s16(m.os2.off + 72);
        }
        if (m.desc > 0)
            m.desc = -m.desc;                                // a few fonts store the descender positive
        if (!(m.asc > 0) || !(m.asc - m.desc > 0))
        {
            why = "vertical metrics that give no height";
            return false;
        }
        m.gap = std::max(m.gap, 0);
        if (m.os2.present && m.os2.len >= 90 && r.u16(m.os2.off) >= 2)
        {
            m.xh = std::max(r.s16(m.os2.off + 86), 0);
            m.cap = std::max(r.s16(m.os2.off + 88), 0);
        }

        // Outlines: glyf + loca, or CFF.
        stbtt::stbtt_fontinfo& info = m.info;
        info.data = m.bytes.data();
        info.fontstart = static_cast<int>(start);
        info.numGlyphs = m.numGlyphs;
        info.head = static_cast<int>(m.head.off);
        info.hhea = static_cast<int>(m.hhea.off);
        info.hmtx = static_cast<int>(m.hmtx.off);
        info.kern = 0;                                       // kerning is read here (gposKern, tableKern)
        info.gpos = 0;
        info.svg = 0;
        info.vhea = info.vmtx = 0;
        info.cff = stbtt::stbtt__new_buf(nullptr, 0);
        info.charstrings = info.gsubrs = info.subrs = info.fontdicts = info.fdselect = info.cff;
        if (m.glyf.present && m.loca.present)
        {
            if (locFormat != 0 && locFormat != 1)
            {
                why = "an unknown loca format";
                return false;
            }
            m.locaLong = locFormat == 1;
            if (m.loca.len < static_cast<uint64_t>(m.numGlyphs + 1) * (m.locaLong ? 4u : 2u))
            {
                why = "the loca table is shorter than the glyph count";
                return false;
            }
            info.loca = static_cast<int>(m.loca.off);
            info.glyf = static_cast<int>(m.glyf.off);
            info.indexToLocFormat = locFormat;
        }
        else if (m.cffTable.present)
        {
            m.cff = true;
            if (!m.prepareCff(why))
            {
                if (why.empty())
                    why = "a CFF table without glyphs";
                return false;
            }
        }
        else
        {
            why = cff2.present ? "CFF2 (variable OpenType) outlines are not supported" : "the font has no outlines";
            return false;
        }

        if (!m.chooseCmap())
        {
            why = "no Unicode cmap subtable of a format FunkGui reads (0, 4, 6, 12)";
            return false;
        }
        m.prepareKerning();
        return true;
    }

    // ---- CFF: stb_truetype's own initialisation, run on a buffer of the table's real length --------------------------

    namespace
    {
        // A CFF INDEX stb_truetype will index into: offSize 1..4, its count + 1 offsets starting at 1, never decreasing,
        // the last within the buffer, so that no lookup computes an end before its start (an int overflow in
        // stb_truetype's stbtt__cff_index_get) or reaches past the data. An empty buffer (no INDEX) passes.
        bool indexOk(const stbtt::stbtt__buf& b) noexcept
        {
            if (b.size == 0)
                return true;
            const Reader r{ b.data, static_cast<uint64_t>(b.size) };
            const uint32_t count = r.u16(0);
            if (count == 0)
                return true;
            const uint32_t offSize = r.u8(2);
            if (offSize < 1 || offSize > 4 || !r.has(3, static_cast<uint64_t>(count + 1) * offSize))
                return false;
            const uint64_t dataStart = 3 + static_cast<uint64_t>(count + 1) * offSize - 1;
            uint64_t prev = 0;
            for (uint32_t i = 0; i <= count; ++i)
            {
                uint64_t v = 0;
                for (uint32_t k = 0; k < offSize; ++k)
                    v = (v << 8) | r.u8(3 + static_cast<uint64_t>(i) * offSize + k);
                if ((i == 0 && v != 1) || v < prev || dataStart + v > r.n || v > 0x7FFFFFFFu)
                    return false;
                prev = v;
            }
            return true;
        }
    }

    bool TrueTypeFace::Impl::prepareCff(std::string& why) noexcept
    {
        // stb_truetype's stbtt_InitFont_internal reads the CFF table through a buffer it gives 512 MiB, whatever the
        // table's length; every read below is the same sequence through stb_truetype's own bounded-buffer functions,
        // over the table's actual bytes, so nothing lies outside it.
        using namespace stbtt;
        stbtt__buf b = stbtt__new_buf(bytes.data() + cffTable.off, static_cast<std::size_t>(cffTable.len));
        info.cff = b;
        stbtt_uint32 cstype = 2, charstrings = 0, fdarrayoff = 0, fdselectoff = 0;
        stbtt__buf_skip(&b, 2);
        stbtt__buf_seek(&b, stbtt__buf_get8(&b));            // hdrsize
        stbtt__cff_get_index(&b);                            // name INDEX
        stbtt__buf topdictidx = stbtt__cff_get_index(&b);
        if (!indexOk(topdictidx) || stbtt__cff_index_count(&topdictidx) < 1)
        {
            why = "a CFF table without a usable Top DICT";
            return false;
        }
        stbtt__buf topdict = stbtt__cff_index_get(topdictidx, 0);
        stbtt__cff_get_index(&b);                            // string INDEX
        info.gsubrs = stbtt__cff_get_index(&b);
        stbtt__dict_get_ints(&topdict, 17, 1, &charstrings);
        stbtt__dict_get_ints(&topdict, 0x100 | 6, 1, &cstype);
        stbtt__dict_get_ints(&topdict, 0x100 | 36, 1, &fdarrayoff);
        stbtt__dict_get_ints(&topdict, 0x100 | 37, 1, &fdselectoff);
        info.subrs = stbtt__get_subrs(b, topdict);
        if (cstype != 2 || charstrings == 0 || charstrings >= static_cast<stbtt_uint32>(b.size))
        {
            why = "a CFF table without Type 2 charstrings";
            return false;
        }
        if (fdarrayoff != 0)
        {
            if (fdselectoff == 0 || fdarrayoff >= static_cast<stbtt_uint32>(b.size)
                || fdselectoff >= static_cast<stbtt_uint32>(b.size))
            {
                why = "a CID-keyed CFF table without a usable FDSelect";
                return false;
            }
            stbtt__buf_seek(&b, static_cast<int>(fdarrayoff));
            info.fontdicts = stbtt__cff_get_index(&b);
            info.fdselect = stbtt__buf_range(&b, static_cast<int>(fdselectoff), b.size - static_cast<int>(fdselectoff));
        }
        stbtt__buf_seek(&b, static_cast<int>(charstrings));
        info.charstrings = stbtt__cff_get_index(&b);
        if (info.charstrings.size == 0)
        {
            why = "a CFF table whose CharStrings INDEX is empty or outside it";
            return false;
        }
        if (!indexOk(info.gsubrs) || !indexOk(info.subrs) || !indexOk(info.fontdicts)
            || !indexOk(info.charstrings))
        {
            why = "a malformed CFF INDEX";
            return false;
        }
        // A glyph past the charstrings is one stb_truetype would look up past the INDEX's offsets.
        numGlyphs = std::min(numGlyphs, static_cast<int>(stbtt__cff_index_count(&info.charstrings)));
        info.numGlyphs = numGlyphs;
        if (fdarrayoff != 0)
        {
            // Every font dict FDSelect names must be in the FDArray (stb_truetype indexes it unchecked).
            const Reader fs{ info.fdselect.data, static_cast<uint64_t>(info.fdselect.size) };
            const uint32_t dicts = static_cast<uint32_t>(stbtt__cff_index_count(&info.fontdicts));
            const uint32_t format = fs.u8(0);
            bool ok = format == 0 || format == 3;
            if (format == 0)
                for (int g = 0; ok && g < numGlyphs; ++g)
                    ok = fs.has(1 + static_cast<uint64_t>(g), 1) && fs.u8(1 + static_cast<uint64_t>(g)) < dicts;
            else if (format == 3)
            {
                const uint32_t ranges = fs.u16(1);
                ok = fs.has(3, 3ull * ranges + 2);
                for (uint32_t i = 0; ok && i < ranges; ++i)
                    ok = fs.u8(5 + 3ull * i) < dicts;
            }
            // And each font dict's local subroutines are an INDEX stb_truetype can index.
            for (uint32_t d = 0; ok && d < dicts; ++d)
                ok = indexOk(stbtt__get_subrs(info.cff, stbtt__cff_index_get(info.fontdicts, static_cast<int>(d))));
            if (!ok)
            {
                why = "a CID-keyed CFF table whose FDSelect or font dicts are malformed";
                return false;
            }
        }
        return numGlyphs > 0;
    }

    // ---- cmap ----------------------------------------------------------------------------------------------------------

    bool TrueTypeFace::Impl::chooseCmap() noexcept
    {
        const Reader c = all.sub(cmap.off, cmap.len);
        const uint32_t n = c.u16(2);
        int best = 0;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint32_t platform = c.u16(4 + 8ull * i), encoding = c.u16(6 + 8ull * i);
            const uint32_t off = c.u32(8 + 8ull * i);
            const uint32_t format = c.u16(off);
            if (!c.has(off, 4))
                continue;
            int score = 0;
            const bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
            if (unicode && format == 12)
                score = 5;
            else if (unicode && format == 4)
                score = 4;
            else if (unicode && (format == 6 || format == 0))
                score = 3;
            else if (platform == 3 && encoding == 0 && (format == 4 || format == 6 || format == 0))
                score = 1;                                   // a symbol font: U+F000 + byte
            if (score <= best)
                continue;
            best = score;
            mapFormat = format;
            symbol = score == 1;
            // A subtable's own length field bounds it (32-bit for format 12, 16-bit for the others).
            const uint64_t len = format == 12 ? c.u32(off + 4) : c.u16(off + 2);
            map = c.sub(off, len);
        }
        return best > 0;
    }

    uint32_t TrueTypeFace::Impl::lookup(uint32_t cp) const noexcept
    {
        uint32_t g = 0;
        const Reader& t = map;
        if (mapFormat == 12)
        {
            uint64_t lo = 0, hi = std::min<uint64_t>(t.u32(12), t.n >= 16 ? (t.n - 16) / 12 : 0);
            while (lo < hi)
            {
                const uint64_t mid = (lo + hi) / 2, at = 16 + 12 * mid;
                const uint32_t s = t.u32(at), e = t.u32(at + 4);
                if (cp < s)
                    hi = mid;
                else if (cp > e)
                    lo = mid + 1;
                else
                {
                    const uint64_t v = static_cast<uint64_t>(t.u32(at + 8)) + (cp - s);
                    g = v < 0xFFFFFFFFu ? static_cast<uint32_t>(v) : 0u;
                    break;
                }
            }
        }
        else if (mapFormat == 4)
        {
            if (cp > 0xFFFFu)
                return 0;
            const uint64_t segs = std::min<uint64_t>(t.u16(6) / 2, t.n >= 16 ? (t.n - 16) / 8 : 0);
            const uint64_t ends = 14, starts = 16 + 2 * segs, deltas = 16 + 4 * segs, ranges = 16 + 6 * segs;
            uint64_t lo = 0, hi = segs;
            while (lo < hi)                                  // the first segment whose end >= cp
            {
                const uint64_t mid = (lo + hi) / 2;
                if (t.u16(ends + 2 * mid) < cp)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            if (lo >= segs)
                return 0;
            const uint32_t s = t.u16(starts + 2 * lo);
            if (cp < s)
                return 0;
            const uint32_t delta = t.u16(deltas + 2 * lo), ro = t.u16(ranges + 2 * lo);
            if (ro == 0)
                g = (cp + delta) & 0xFFFFu;
            else
            {
                const uint32_t raw = t.u16(ranges + 2 * lo + ro + 2ull * (cp - s));
                g = raw == 0 ? 0u : ((raw + delta) & 0xFFFFu);
            }
        }
        else if (mapFormat == 6)
        {
            const uint32_t first = t.u16(6), count = t.u16(8);
            if (cp >= first && cp - first < count)
                g = t.u16(10 + 2ull * (cp - first));
        }
        else if (mapFormat == 0)
        {
            if (cp < 256)
                g = t.u8(6 + cp);
        }
        return g < static_cast<uint32_t>(numGlyphs) ? g : 0u;
    }

    // ---- kerning -------------------------------------------------------------------------------------------------------

    namespace
    {
        // The coverage index of glyph g in the Coverage table at off, or -1.
        int64_t coverageIndex(const Reader& t, uint64_t off, uint32_t g) noexcept
        {
            const uint32_t format = t.u16(off);
            if (format == 1)
            {
                uint64_t lo = 0, hi = t.u16(off + 2);
                while (lo < hi)
                {
                    const uint64_t mid = (lo + hi) / 2;
                    const uint32_t v = t.u16(off + 4 + 2 * mid);
                    if (!t.has(off + 4 + 2 * mid, 2))
                        return -1;
                    if (g < v)
                        hi = mid;
                    else if (g > v)
                        lo = mid + 1;
                    else
                        return static_cast<int64_t>(mid);
                }
            }
            else if (format == 2)
            {
                uint64_t lo = 0, hi = t.u16(off + 2);
                while (lo < hi)
                {
                    const uint64_t mid = (lo + hi) / 2, rec = off + 4 + 6 * mid;
                    if (!t.has(rec, 6))
                        return -1;
                    const uint32_t s = t.u16(rec), e = t.u16(rec + 2);
                    if (g < s)
                        hi = mid;
                    else if (g > e)
                        lo = mid + 1;
                    else
                        return static_cast<int64_t>(t.u16(rec + 4)) + (g - s);
                }
            }
            return -1;
        }

        // The class of glyph g in the ClassDef table at off (0 when unlisted).
        uint32_t classOf(const Reader& t, uint64_t off, uint32_t g) noexcept
        {
            const uint32_t format = t.u16(off);
            if (format == 1)
            {
                const uint32_t first = t.u16(off + 2), count = t.u16(off + 4);
                if (g >= first && g - first < count)
                    return t.u16(off + 6 + 2ull * (g - first));
            }
            else if (format == 2)
            {
                uint64_t lo = 0, hi = t.u16(off + 2);
                while (lo < hi)
                {
                    const uint64_t mid = (lo + hi) / 2, rec = off + 4 + 6 * mid;
                    if (!t.has(rec, 6))
                        return 0;
                    const uint32_t s = t.u16(rec), e = t.u16(rec + 2);
                    if (g < s)
                        hi = mid;
                    else if (g > e)
                        lo = mid + 1;
                    else
                        return t.u16(rec + 4);
                }
            }
            return 0;
        }

        // One PairPos subtable at off: whether it applies to (g1, g2) and the first glyph's XAdvance adjustment.
        bool pairPos(const Reader& t, uint64_t off, uint32_t g1, uint32_t g2, int& value) noexcept
        {
            value = 0;
            const uint32_t format = t.u16(off);
            const int64_t ci = coverageIndex(t, off + t.u16(off + 2), g1);
            if (ci < 0)
                return false;
            const uint32_t vf1 = t.u16(off + 4), vf2 = t.u16(off + 6);
            const uint64_t size1 = 2ull * static_cast<uint64_t>(bitCount(vf1 & 0xFFu));
            const uint64_t size2 = 2ull * static_cast<uint64_t>(bitCount(vf2 & 0xFFu));
            const bool hasX = (vf1 & 0x4u) != 0;
            const uint64_t xAt = 2ull * static_cast<uint64_t>(bitCount(vf1 & 0x3u));
            if (format == 1)
            {
                if (static_cast<uint64_t>(ci) >= t.u16(off + 8))
                    return false;
                const uint64_t set = off + t.u16(off + 10 + 2 * static_cast<uint64_t>(ci));
                const uint64_t rec = 2 + size1 + size2;
                uint64_t lo = 0, hi = t.u16(set);
                while (lo < hi)
                {
                    const uint64_t mid = (lo + hi) / 2, at = set + 2 + rec * mid;
                    if (!t.has(at, rec))
                        return false;
                    const uint32_t second = t.u16(at);
                    if (g2 < second)
                        hi = mid;
                    else if (g2 > second)
                        lo = mid + 1;
                    else
                    {
                        value = hasX ? t.s16(at + 2 + xAt) : 0;
                        return true;
                    }
                }
                return false;
            }
            if (format == 2)
            {
                const uint32_t c1 = classOf(t, off + t.u16(off + 8), g1), c2 = classOf(t, off + t.u16(off + 10), g2);
                const uint32_t n1 = t.u16(off + 12), n2 = t.u16(off + 14);
                if (c1 >= n1 || c2 >= n2)
                    return true;                             // malformed: applies, with nothing
                const uint64_t at = off + 16 + (static_cast<uint64_t>(c1) * n2 + c2) * (size1 + size2);
                value = hasX ? t.s16(at + xAt) : 0;
                return true;
            }
            return false;
        }
    }

    void TrueTypeFace::Impl::prepareKerning() noexcept
    {
        if (gpos.present)
        {
            gposR = all.sub(gpos.off, gpos.len);
            const Reader& t = gposR;
            if (t.u16(0) == 1)
            {
                const uint64_t scripts = t.u16(4), features = t.u16(6), lookups = t.u16(8);
                // The features of the default language of script DFLT, else latn, else the first script; all of them
                // when there is no script list.
                std::vector<uint32_t> featureIdx;
                if (scripts != 0)
                {
                    const uint32_t ns = t.u16(scripts);
                    uint64_t chosen = 0;
                    for (const uint32_t want : { tag("DFLT"), tag("latn") })
                    {
                        for (uint32_t i = 0; i < ns && chosen == 0; ++i)
                            if (t.u32(scripts + 2 + 6ull * i) == want)
                                chosen = scripts + t.u16(scripts + 2 + 6ull * i + 4);
                        if (chosen != 0)
                            break;
                    }
                    if (chosen == 0 && ns > 0)
                        chosen = scripts + t.u16(scripts + 2 + 4);
                    const uint32_t langSys = chosen != 0 ? t.u16(chosen) : 0u;
                    if (langSys != 0)
                    {
                        const uint64_t ls = chosen + langSys;
                        const uint32_t nf = t.u16(ls + 4);
                        for (uint32_t i = 0; i < nf; ++i)
                            featureIdx.push_back(t.u16(ls + 6 + 2ull * i));
                    }
                }
                else
                {
                    const uint32_t nf = t.u16(features);
                    for (uint32_t i = 0; i < nf; ++i)
                        featureIdx.push_back(i);
                }
                std::vector<uint32_t> lookupIdx;
                const uint32_t nFeatures = t.u16(features);
                for (const uint32_t fi : featureIdx)
                {
                    if (fi >= nFeatures || t.u32(features + 2 + 6ull * fi) != tag("kern"))
                        continue;
                    const uint64_t f = features + t.u16(features + 2 + 6ull * fi + 4);
                    const uint32_t nl = t.u16(f + 2);
                    for (uint32_t i = 0; i < nl; ++i)
                        lookupIdx.push_back(t.u16(f + 4 + 2ull * i));
                }
                std::sort(lookupIdx.begin(), lookupIdx.end());
                lookupIdx.erase(std::unique(lookupIdx.begin(), lookupIdx.end()), lookupIdx.end());
                const uint32_t nLookups = t.u16(lookups);
                for (const uint32_t li : lookupIdx)
                {
                    if (li >= nLookups)
                        continue;
                    const uint64_t l = lookups + t.u16(lookups + 2 + 2ull * li);
                    const uint32_t type = t.u16(l), nSub = t.u16(l + 4);
                    if (type != 2 && type != 9)
                        continue;
                    std::vector<uint32_t> subs;
                    for (uint32_t s = 0; s < nSub; ++s)
                    {
                        uint64_t st = l + t.u16(l + 6 + 2ull * s);
                        if (type == 9)
                        {
                            if (t.u16(st) != 1 || t.u16(st + 2) != 2)
                                continue;
                            st += t.u32(st + 4);
                        }
                        if (t.has(st, 16) && st <= 0xFFFFFFFFu)
                            subs.push_back(static_cast<uint32_t>(st));
                    }
                    if (!subs.empty())
                        kernLookups.push_back(std::move(subs));
                }
            }
        }
        if (kernLookups.empty() && kern.present)
        {
            const Reader t = all.sub(kern.off, kern.len);
            // stb_truetype's rule: the first subtable, horizontal, format 0.
            if (t.u16(0) == 0 && t.u16(2) >= 1 && t.u16(8) == 1)
            {
                kernCount = static_cast<uint32_t>(std::min<uint64_t>(t.u16(10), t.n >= 18 ? (t.n - 18) / 6 : 0));
                kernPairs = t.sub(18, 6ull * kernCount);
            }
        }
    }

    int TrueTypeFace::Impl::gposKern(uint32_t g1, uint32_t g2) const noexcept
    {
        int sum = 0;
        for (const std::vector<uint32_t>& lookupSubs : kernLookups)
            for (const uint32_t st : lookupSubs)
            {
                int v = 0;
                if (pairPos(gposR, st, g1, g2, v))
                {
                    sum += v;                                // a lookup applies once: its first subtable that does
                    break;
                }
            }
        return sum;
    }

    int TrueTypeFace::Impl::tableKern(uint32_t g1, uint32_t g2) const noexcept
    {
        const uint32_t needle = (g1 << 16) | g2;
        uint64_t lo = 0, hi = kernCount;
        while (lo < hi)
        {
            const uint64_t mid = (lo + hi) / 2;
            const uint32_t straw = kernPairs.u32(6 * mid);
            if (needle < straw)
                hi = mid;
            else if (needle > straw)
                lo = mid + 1;
            else
                return kernPairs.s16(6 * mid + 4);
        }
        return 0;
    }

    // ---- glyf: the reads stb_truetype makes, made first with bounds ---------------------------------------------------

    bool TrueTypeFace::Impl::glyphSafe(uint32_t glyph, int depth, int& components, int64_t& points) const noexcept
    {
        if (glyph >= static_cast<uint32_t>(numGlyphs))
            return true;                                     // stb_truetype draws nothing for it
        uint64_t g1 = 0, g2 = 0;
        if (locaLong)
        {
            g1 = all.u32(loca.off + 4ull * glyph);
            g2 = all.u32(loca.off + 4ull * glyph + 4);
        }
        else
        {
            g1 = 2ull * all.u16(loca.off + 2ull * glyph);
            g2 = 2ull * all.u16(loca.off + 2ull * glyph + 2);
        }
        if (g1 == g2)
            return true;                                     // no outline
        if (g1 > g2 || g2 > glyf.len || g2 - g1 < 10)
            return false;
        const Reader t = all.sub(glyf.off + g1, g2 - g1);
        const int32_t contours = t.s16(0);
        if (contours > 0)
        {
            const uint64_t nc = static_cast<uint64_t>(contours);
            if (!t.has(10, 2 * nc + 2))
                return false;
            uint32_t prev = 0;
            for (uint64_t j = 0; j < nc; ++j)                // end points strictly increasing (stb walks them so)
            {
                const uint32_t e = t.u16(10 + 2 * j);
                if (j > 0 && e <= prev)
                    return false;
                prev = e;
            }
            const uint64_t n = 1ull + prev;
            points -= static_cast<int64_t>(n);
            if (points < 0)
                return false;
            uint64_t at = 10 + 2 * nc;
            at += 2 + t.u16(at);                             // the instructions
            uint64_t xBytes = 0, yBytes = 0;
            uint32_t flags = 0, repeat = 0;
            for (uint64_t i = 0; i < n; ++i)
            {
                if (repeat == 0)
                {
                    if (!t.has(at, 1))
                        return false;
                    flags = t.u8(at++);
                    if ((flags & 8u) != 0)
                    {
                        if (!t.has(at, 1))
                            return false;
                        repeat = t.u8(at++);
                    }
                }
                else
                    --repeat;
                xBytes += (flags & 2u) != 0 ? 1u : ((flags & 16u) != 0 ? 0u : 2u);
                yBytes += (flags & 4u) != 0 ? 1u : ((flags & 32u) != 0 ? 0u : 2u);
            }
            return t.has(at, xBytes + yBytes);
        }
        if (contours == 0)
            return true;
        if (depth >= 8)
            return false;
        uint64_t at = 10;
        for (bool more = true; more;)
        {
            if (--components < 0 || !t.has(at, 4))
                return false;
            const uint32_t flags = t.u16(at), child = t.u16(at + 2);
            at += 4;
            if ((flags & 2u) != 0)
                at += (flags & 1u) != 0 ? 4u : 2u;
            if ((flags & 8u) != 0)
                at += 2;
            else if ((flags & 0x40u) != 0)
                at += 4;
            else if ((flags & 0x80u) != 0)
                at += 8;
            if (!t.has(at, 0) || !glyphSafe(child, depth + 1, components, points))
                return false;
            more = (flags & 0x20u) != 0;
        }
        return true;
    }

    int TrueTypeFace::Impl::shape(uint32_t glyph, stbtt::stbtt_vertex** out) const
    {
        *out = nullptr;
        if (glyph >= static_cast<uint32_t>(numGlyphs))
            return 0;
        if (!cff)
        {
            int components = 256;
            int64_t points = 1 << 18;
            if (!glyphSafe(glyph, 0, components, points))
                return -1;
        }
        return stbtt::stbtt_GetGlyphShape(&info, static_cast<int>(glyph), out);
    }

    // ---- the public half -----------------------------------------------------------------------------------------------

    int  TrueTypeFace::glyphCount() const noexcept { return impl_->numGlyphs; }
    int  TrueTypeFace::unitsPerEm() const noexcept { return impl_->upem; }
    int  TrueTypeFace::ascender() const noexcept { return impl_->asc; }
    int  TrueTypeFace::descender() const noexcept { return impl_->desc; }
    int  TrueTypeFace::lineGap() const noexcept { return impl_->gap; }
    int  TrueTypeFace::capHeight() const noexcept { return impl_->cap; }
    int  TrueTypeFace::xHeight() const noexcept { return impl_->xh; }
    bool TrueTypeFace::isCff() const noexcept { return impl_->cff; }

    uint32_t TrueTypeFace::glyphIndex(uint32_t cp) const noexcept
    {
        const Impl& m = *impl_;
        if (m.numGlyphs == 0)
            return 0;
        uint32_t g = m.lookup(cp);
        if (g == 0 && m.symbol && cp < 0x100u)
            g = m.lookup(0xF000u + cp);
        return g;
    }

    int TrueTypeFace::advance(uint32_t glyph) const noexcept
    {
        const Impl& m = *impl_;
        if (glyph >= static_cast<uint32_t>(m.numGlyphs))
            return 0;
        const uint32_t i = std::min(glyph, static_cast<uint32_t>(m.numLong - 1));
        return static_cast<int>(m.all.u16(m.hmtx.off + 4ull * i));
    }

    int TrueTypeFace::kerning(uint32_t left, uint32_t right) const noexcept
    {
        const Impl& m = *impl_;
        if (left >= static_cast<uint32_t>(m.numGlyphs) || right >= static_cast<uint32_t>(m.numGlyphs))
            return 0;
        return m.kernLookups.empty() ? m.tableKern(left, right) : m.gposKern(left, right);
    }

    namespace
    {
        // The control-point bounds of n vertices, font units, y up.
        bool vertexBounds(const stbtt::stbtt_vertex* v, int n, float& x0, float& y0, float& x1, float& y1) noexcept
        {
            if (v == nullptr || n <= 0)
                return false;
            float a = 0, b = 0, c = 0, d = 0;
            bool any = false;
            const auto add = [&](float x, float y) {
                if (!any)
                {
                    a = c = x;
                    b = d = y;
                    any = true;
                    return;
                }
                a = std::min(a, x);
                c = std::max(c, x);
                b = std::min(b, y);
                d = std::max(d, y);
            };
            for (int i = 0; i < n; ++i)
            {
                add(v[i].x, v[i].y);
                if (v[i].type == stbtt::STBTT_vcurve || v[i].type == stbtt::STBTT_vcubic)
                    add(v[i].cx, v[i].cy);
                if (v[i].type == stbtt::STBTT_vcubic)
                    add(v[i].cx1, v[i].cy1);
            }
            if (!any || !(c > a || d > b))
                return false;
            x0 = a;
            y0 = b;
            x1 = c;
            y1 = d;
            return true;
        }
    }

    bool TrueTypeFace::bounds(uint32_t glyph, float scale, float& x0, float& y0, float& x1, float& y1) const
    {
        stbtt::stbtt_vertex* v = nullptr;
        const int n = impl_->shape(glyph, &v);
        float a = 0, b = 0, c = 0, d = 0;
        const bool ok = vertexBounds(v, n, a, b, c, d);
        if (v != nullptr)
            std::free(v);
        if (!ok || !(scale > 0.0f) || !std::isfinite(scale))
            return false;
        x0 = a * scale;
        x1 = c * scale;
        y0 = -d * scale;                                     // y down
        y1 = -b * scale;
        return std::isfinite(x0) && std::isfinite(x1) && std::isfinite(y0) && std::isfinite(y1);
    }

    int TrueTypeFace::coverage(uint32_t glyph, float scale, int pad, std::vector<float>& cov, int& w, int& h,
                                float& x0, float& y0) const
    {
        stbtt::stbtt_vertex* v = nullptr;
        const int n = impl_->shape(glyph, &v);
        struct Free
        {
            stbtt::stbtt_vertex* p;
            ~Free() { std::free(p); }
        } release{ v };
        if (n < 0)
            return -1;                                       // refused before stb_truetype saw it
        float a = 0, b = 0, c = 0, d = 0;
        if (!vertexBounds(v, n, a, b, c, d))
            return 0;
        if (!(scale > 0.0f) || !std::isfinite(scale))
            return -1;
        const float bx0 = a * scale, bx1 = c * scale, by0 = -d * scale, by1 = -b * scale;
        const float fw = std::ceil(bx1 - bx0) + 2.0f * static_cast<float>(pad);
        const float fh = std::ceil(by1 - by0) + 2.0f * static_cast<float>(pad);
        if (!(fw >= 1.0f && fh >= 1.0f && fw <= static_cast<float>(kMaxGlyphSide)
              && fh <= static_cast<float>(kMaxGlyphSide)))
            return -1;
        w = static_cast<int>(fw);
        h = static_cast<int>(fh);
        std::vector<uint8_t> bits(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
        stbtt::stbtt__bitmap bmp;
        bmp.w = w;
        bmp.h = h;
        bmp.stride = w;
        bmp.pixels = bits.data();
        // x' = x scale + shift, y' = -y scale + shift (invert): the bounds' left and top edges land pad texels in.
        stbtt::stbtt_Rasterize(&bmp, 0.35f, v, n, scale, scale, static_cast<float>(pad) - bx0,
                               static_cast<float>(pad) - by0, 0, 0, 1, nullptr);
        cov.resize(bits.size());
        for (std::size_t i = 0; i < bits.size(); ++i)
            cov[i] = static_cast<float>(bits[i]) * (1.0f / 255.0f);
        x0 = bx0;
        y0 = by0;
        return 1;
    }
}

#include <funkgui/text/Fonts.h>

#include "FontsDetail.h"
#include "SdfField.h"
#include "TrueType.h"

#include <funkgui/media/Bitmap.h>
#include <funkgui/text/BundledFont.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <utility>

// The font registry and the dynamic glyph atlas (text/Fonts.h). One mutex guards the registry's state (the faces' ids,
// names, fallbacks and caches, and the atlas); what needs none of it runs outside the lock (text/Fonts.h states the
// rule): reading a face's file (TrueTypeFace::open and the 'H', 'x' and digit measurements), and outlining and
// rasterising a glyph into its distance field. A face's immutable part (FaceData) is shared, so a thread rasterising one
// of its glyphs outside the lock keeps it alive while another thread unloads the face.
//
// Glyph metrics are kept at the base size (FontAtlasSdf::kBasePx, "base px"): a face's scale maps its font units to
// base px so that its ascent + descent is 48, as the bundled bake's JUCE font height is; a style draws them at
// px / 48. A glyph's cell is the bundled bake's: the outline's bounds plus kSpread + 1 texels a side, its field the
// bake's (coverage where the edge crosses a texel, else the distance transform's distance minus half a texel, mapped
// to 0.5 + d / (2 kSpread) and truncated to a byte).

namespace funkgui::fonts
{
    namespace
    {
        constexpr float kBase = FontAtlasSdf::kBasePx;
        constexpr int   kSpread = FontAtlasSdf::kSpread;
        constexpr int   kPad = kSpread + 1;
        constexpr std::size_t kKernCacheMax = 1u << 16;
        constexpr std::size_t kCmapCacheMax = 1u << 16;   // v0.29.0: a face's codepoint cache is cleared past this
        constexpr std::size_t kDirtyRing = 1024;
        constexpr std::size_t kBatch = 32;                // glyphs rasterised outside the lock between two locks
        constexpr uint32_t kKeepFrames = 4;               // text/Fonts.h: the atlas's eviction rule
        constexpr std::size_t kPrewarmChunk = 4096;       // codepoints walked per lock by prewarm()

        bool isDigit(uint32_t cp) noexcept { return cp >= '0' && cp <= '9'; }

        // Codepoints that draw nothing by nature: a glyph without an outline there is no missing glyph.
        bool isBlank(uint32_t cp) noexcept
        {
            return cp == ' ' || cp == '\t' || cp == 0xA0u || (cp >= 0x2000u && cp <= 0x200Fu) || cp == 0x202Fu
                || cp == 0x205Fu || cp == 0x3000u || cp == 0xFEFFu || cp == 0x2028u || cp == 0x2029u;
        }

        // A Unicode scalar value: what a cmap can map. text::decodeUtf8 also returns surrogates and values up to
        // U+1FFFFF (font 0's frozen decoder); a loaded face treats those as missing without looking them up.
        bool isScalar(uint32_t cp) noexcept { return cp <= 0x10FFFFu && !(cp >= 0xD800u && cp <= 0xDFFFu); }

        struct Glyph
        {
            float    advance = 0.0f;                 // base px
            float    w = 0.0f, h = 0.0f;             // the cell, texels == base px
            float    bx = 0.0f, by = 0.0f;           // the cell's top-left from the pen on the baseline, base px
            int      sx = 0, sy = 0;                 // the cell's texel position in the atlas
            uint32_t gen = 0;                        // the atlas generation it was placed in (0: not placed)
            uint32_t slot = 0;                       // its index in Atlas::lastUsed (when placed in gen)
            uint32_t failGen = 0;                    // the generation in which it did not fit (not tried again in it)
            int8_t   outline = 2;                    // 1 drawn, 0 none (blank), -1 refused, 2 not looked at yet,
                                                     // 3 larger than limits.max can ever hold (until the limits change)
        };

        // What a face is, read once from its file outside the lock and never changed: shared by the registry and by
        // any thread rasterising one of its glyphs.
        struct FaceData
        {
            funkgui::detail::TrueTypeFace tt;
            float scale = 0.0f;                      // base px per font unit
            float ascent = 0.0f, descent = 0.0f, lineGap = 0.0f, capHeight = 0.0f, xHeight = 0.0f, em = 0.0f;
            float maxDigit = 0.0f;                   // base px
            int   capUnits = 0, xUnits = 0;
            std::string source;                      // the file it was read from ("" for bytes)
        };

        struct Face
        {
            uint16_t id = 0;
            std::string name;
            std::shared_ptr<const FaceData> d;
            std::vector<uint16_t> fallbacks;
            float slant = 0.0f;                              // v0.30.0: oblique()'s lean; 0 for every other face
            uint16_t oblique = 0;                            // v0.30.0: the leaning face made of this one
            std::unordered_map<uint32_t, uint32_t> cmap;     // codepoint -> glyph (0: none); cleared past its cap
            std::unordered_map<uint32_t, Glyph> glyphs;      // at most the face's glyph count
            std::unordered_map<uint64_t, float> kern;        // (left << 32 | right) -> base px; cleared past its cap

            uint32_t glyphFor(uint32_t cp)
            {
                if (!isScalar(cp))
                    return 0;
                const auto it = cmap.find(cp);
                if (it != cmap.end())
                    return it->second;
                if (cmap.size() >= kCmapCacheMax)
                    cmap.clear();
                const uint32_t g = d->tt.glyphIndex(cp);
                cmap.emplace(cp, g);
                return g;
            }

            Glyph& glyph(uint32_t g)
            {
                const auto it = glyphs.find(g);
                if (it != glyphs.end())
                    return it->second;
                Glyph& gl = glyphs[g];
                gl.advance = static_cast<float>(d->tt.advance(g)) * d->scale;
                return gl;
            }

            float kerning(uint32_t left, uint32_t right)
            {
                const uint64_t key = (static_cast<uint64_t>(left) << 32) | right;
                const auto it = kern.find(key);
                if (it != kern.end())
                    return it->second;
                if (kern.size() >= kKernCacheMax)
                    kern.clear();
                const float v = static_cast<float>(d->tt.kerning(left, right)) * d->scale;
                kern.emplace(key, v);
                return v;
            }
        };

        struct Box
        {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        };

        // A glyph's distance field made outside the lock, waiting to be placed.
        struct Raster
        {
            std::shared_ptr<const FaceData> d;
            uint16_t face = 0;
            uint32_t glyph = 0;
            float    slant = 0.0f;                   // v0.30.0: the face's
            int      result = 0;                     // TrueTypeFace::coverage's: 1 drawn, 0 no outline, -1 refused
            int      w = 0, h = 0;
            float    x0 = 0.0f, y0 = 0.0f;
            std::vector<uint8_t> field;              // w * h bytes
        };

        struct Atlas
        {
            AtlasLimits limits{};
            int side = 0;
            std::vector<uint8_t> px;
            uint32_t generation = 1;
            uint64_t revision = 0;
            struct Shelf
            {
                int y = 0, h = 0, x = 0;
            };
            std::vector<Shelf> shelves;
            int nextY = 1;
            int glyphs = 0;
            uint32_t grows = 0, rebuilds = 0;
            std::deque<std::pair<uint64_t, Box>> dirty;   // (revision, texels) of each placement since ringBase
            uint64_t ringBase = 0;                   // the revision the ring starts after
            // v0.29.0 (the eviction rule, text/Fonts.h): the frame each placed glyph was last drawn in, by slot; the
            // frame this generation began in and whether a rebuild began it; whether (and since which frame) a glyph
            // did not fit in it.
            std::vector<uint32_t> lastUsed;
            uint32_t bornFrame = 0;
            bool     bornByRebuild = false;
            bool     shortage = false;
            uint32_t shortFrame = 0;

            void reset(bool keepSide, uint32_t frame, bool byRebuild)
            {
                if (!keepSide)
                    side = 0;
                std::fill(px.begin(), px.end(), uint8_t{ 0 });
                if (!keepSide)
                    px.clear();
                shelves.clear();
                nextY = 1;
                glyphs = 0;
                ++generation;
                ++revision;
                dirty.clear();
                ringBase = revision;
                lastUsed.clear();
                bornFrame = frame;
                bornByRebuild = byRebuild;
                shortage = false;
                shortFrame = 0;
            }

            void grow()
            {
                const int to = side * 2;
                std::vector<uint8_t> n(static_cast<std::size_t>(to) * static_cast<std::size_t>(to), 0);
                for (int y = 0; y < side; ++y)
                    std::copy_n(px.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(side),
                                static_cast<std::size_t>(side),
                                n.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(to));
                px = std::move(n);
                side = to;
                ++grows;
                ++revision;
                dirty.clear();
                ringBase = revision;
            }

            // A w x h cell's top-left texel, growing the atlas when it must: 1 placed, 0 no room left at limits.max,
            // -1 larger than limits.max can ever hold.
            int place(int w, int h, int& ox, int& oy)
            {
                if (w + 2 > limits.max || h + 2 > limits.max)
                    return -1;
                if (side == 0)
                {
                    side = limits.initial;
                    px.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
                    ++revision;
                    dirty.clear();
                    ringBase = revision;
                }
                for (;;)
                {
                    // The lowest shelf that takes it without wasting more than a quarter of its height.
                    Shelf* best = nullptr;
                    for (Shelf& s : shelves)
                        if (s.h >= h && s.h <= h + h / 4 + 2 && s.x + w + 1 <= side && (best == nullptr || s.h < best->h))
                            best = &s;
                    if (best == nullptr && nextY + h + 1 <= side)
                    {
                        shelves.push_back({ nextY, h, 1 });
                        nextY += h + 1;
                        best = &shelves.back();
                    }
                    if (best == nullptr)
                        for (Shelf& s : shelves)   // any shelf it fits, however tall
                            if (s.h >= h && s.x + w + 1 <= side && (best == nullptr || s.h < best->h))
                                best = &s;
                    if (best != nullptr)
                    {
                        ox = best->x;
                        oy = best->y;
                        best->x += w + 1;
                        return 1;
                    }
                    if (side * 2 > limits.max)
                        return 0;
                    grow();
                }
            }

            void wrote(const Box& b)
            {
                ++revision;
                dirty.emplace_back(revision, b);
                while (dirty.size() > kDirtyRing)
                {
                    ringBase = dirty.front().first;
                    dirty.pop_front();
                }
            }
        };

        struct Registry
        {
            std::mutex m;
            std::vector<std::unique_ptr<Face>> faces;        // by id; [0] is always empty (the bundled face)
            uint32_t nextId = 1;
            std::vector<uint16_t> global;
            uint16_t bundledOblique = 0;                     // v0.30.0: oblique(kBundled)
            Atlas atlas;

            Face* face(uint16_t id)
            {
                return id < faces.size() ? faces[id].get() : nullptr;
            }
        };

        // A glyph did not fit the atlas: the next frameBegin() looks at the eviction rule. Outside the registry, so
        // that a process that never loads a face (a plug-in) never makes the registry: Canvas::begin() reads only this
        // and the frame counter.
        std::atomic<bool> gFull{ false };

        // v0.29.0: Canvas::begin() calls (of any canvas), the atlas's clock for its eviction rule.
        std::atomic<uint32_t> gFrame{ 0 };

        // v0.29.0: fonts::generation(); outside the registry for the same reason (a plug-in that never loads a face).
        std::atomic<uint64_t> gGeneration{ 0 };
        void stale() noexcept { gGeneration.fetch_add(1, std::memory_order_relaxed); }

        // v0.29.0: AtlasStats::rasterised.
        std::atomic<uint64_t> gRasterised{ 0 };

        Registry& registry()
        {
            // Never destroyed (the HR idiom of FontService): a plug-in binary is unloaded while statics are torn down
            // in an order nothing here controls.
            static Registry* const r = new Registry();
            return *r;
        }

        int powerOfTwoAtLeast(int v, int lo, int hi) noexcept
        {
            int p = lo;
            while (p < v && p < hi)
                p *= 2;
            return p;
        }

        // The glyph of cp: the face's, else its fallbacks', else the global list's. False when none has it.
        bool resolve(Registry& r, Face& primary, uint32_t cp, Face*& face, uint32_t& glyph)
        {
            face = nullptr;
            glyph = 0;
            if (!isScalar(cp))
                return false;
            if ((glyph = primary.glyphFor(cp)) != 0)
            {
                face = &primary;
                return true;
            }
            for (const auto* list : { &primary.fallbacks, &r.global })
                for (const uint16_t id : *list)
                {
                    Face* f = r.face(id);
                    if (f == nullptr || f == &primary)
                        continue;
                    if ((glyph = f->glyphFor(cp)) != 0)
                    {
                        face = f;
                        return true;
                    }
                }
            glyph = 0;
            return false;
        }

        // The atlas could not take a glyph this generation (text/Fonts.h's eviction rule).
        void shortage(Atlas& a) noexcept
        {
            if (!a.shortage)
            {
                a.shortage = true;
                a.shortFrame = gFrame.load(std::memory_order_relaxed);
            }
            gFull.store(true, std::memory_order_relaxed);
        }

        // Whether the glyph must be rasterised before it can be drawn in this generation.
        bool needsRaster(const Atlas& a, const Glyph& g) noexcept
        {
            if (g.outline == 1)
                return g.gen != a.generation && g.failGen != a.generation;
            return g.outline == 2 && g.failGen != a.generation;
        }

        // Outside the lock: the glyph's coverage and the bundled bake's field (src/juce/FontAtlasBake.cpp), texel for
        // texel.
        void rasterise(Raster& j)
        {
            gRasterised.fetch_add(1, std::memory_order_relaxed);
            std::vector<float> cov;
            j.result = j.d->tt.coverage(j.glyph, j.d->scale, kPad, cov, j.w, j.h, j.x0, j.y0, j.slant);
            if (j.result != 1)
                return;
            const int w = j.w, h = j.h;
            const std::size_t area = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
            std::vector<float> dIn(area), dOut(area);
            for (std::size_t i = 0; i < area; ++i)
            {
                const bool inside = cov[i] > 0.5f;
                dIn[i] = inside ? funkgui::detail::kSdfInf : 0.0f;
                dOut[i] = inside ? 0.0f : funkgui::detail::kSdfInf;
            }
            funkgui::detail::sdfEdt2d(dIn, w, h);
            funkgui::detail::sdfEdt2d(dOut, w, h);
            j.field.resize(area);
            for (std::size_t i = 0; i < area; ++i)
            {
                const float cv = cov[i];
                float sd;
                if (cv > 0.004f && cv < 0.996f)
                    sd = cv - 0.5f;
                else
                {
                    const bool inside = cv > 0.5f;
                    const float d = std::sqrt(inside ? dIn[i] : dOut[i]);
                    sd = (inside ? 1.0f : -1.0f) * (d - 0.5f);
                }
                const float n = 0.5f + sd / (2.0f * static_cast<float>(kSpread));
                j.field[i] = static_cast<uint8_t>(std::clamp(n, 0.0f, 1.0f) * 255.0f);
            }
        }

        // Under the lock: places what rasterise() made. True when this call placed the glyph.
        bool install(Registry& r, Raster& j)
        {
            Atlas& a = r.atlas;
            Face* f = r.face(j.face);
            if (f == nullptr || f->d != j.d)
                return false;                                // unloaded meanwhile
            Glyph& g = f->glyph(j.glyph);
            if (!needsRaster(a, g))
                return false;                                // another thread placed (or refused) it meanwhile
            if (j.result != 1)
            {
                g.outline = static_cast<int8_t>(j.result);
                return false;
            }
            int ox = 0, oy = 0;
            const int placed = a.place(j.w, j.h, ox, oy);
            if (placed < 0)
            {
                g.outline = 3;                               // can never fit: missing, never "full"
                return false;
            }
            if (placed == 0)
            {
                g.failGen = a.generation;                    // not tried again in this generation
                shortage(a);
                return false;
            }
            for (int y = 0; y < j.h; ++y)
                std::memcpy(a.px.data() + static_cast<std::size_t>(oy + y) * static_cast<std::size_t>(a.side)
                                + static_cast<std::size_t>(ox),
                            j.field.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(j.w),
                            static_cast<std::size_t>(j.w));
            a.wrote({ ox, oy, ox + j.w, oy + j.h });
            ++a.glyphs;
            g.w = static_cast<float>(j.w);
            g.h = static_cast<float>(j.h);
            g.bx = j.x0 - static_cast<float>(kPad);
            g.by = j.y0 - static_cast<float>(kPad);
            g.sx = ox;
            g.sy = oy;
            g.gen = a.generation;
            g.outline = 1;
            g.slot = static_cast<uint32_t>(a.lastUsed.size());
            a.lastUsed.push_back(gFrame.load(std::memory_order_relaxed));
            return true;
        }

        // One codepoint's place in a line: what every walk below shares (TextFit's rule for the bundled face, with
        // kerning and fallback faces).
        struct Step
        {
            uint32_t cp = 0;
            Face*    face = nullptr;                 // null: missing (adds nothing)
            uint32_t glyph = 0;
            Glyph*   g = nullptr;
            float    penBefore = 0.0f;               // where the glyph's slot starts (kerning applied)
            float    slot = 0.0f;                    // a tabular digit's centring inside its slot
            float    advance = 0.0f;                 // the slot's width (without tracking)
        };

        // The walk's state, one codepoint at a time (so that fitEllipsis can branch it at every cut).
        struct Walker
        {
            Registry* r = nullptr;
            Face* primary = nullptr;
            const TextStyle* st = nullptr;
            bool kerning = true;
            float scale = 0.0f;
            float pen = 0.0f;
            Face* prevFace = nullptr;
            uint32_t prevGlyph = 0;
            bool prevTab = false;

            Walker(Registry& reg, Face& f, const TextStyle& style, float x, bool kern = true)
                : r(&reg), primary(&f), st(&style), kerning(kern), scale(style.px / kBase), pen(x)
            {
            }

            // Decodes the codepoint at p (not the NUL) and advances p past it.
            Step step(const char*& p)
            {
                Step s;
                s.cp = text::decodeUtf8(p);
                if (s.cp == 0 || !resolve(*r, *primary, s.cp, s.face, s.glyph))
                {
                    if (s.cp == ' ')
                    {
                        // A face without a space: a quarter of an em, as a space usually is.
                        s.penBefore = pen;
                        s.advance = primary->d->em * 0.25f * scale;
                        pen += s.advance + st->tracking;
                    }
                    s.face = nullptr;
                    prevFace = nullptr;
                    return s;
                }
                s.g = &s.face->glyph(s.glyph);
                const bool tab = st->tabular && isDigit(s.cp);
                if (kerning && prevFace == s.face && !tab && !prevTab)
                    pen += s.face->kerning(prevGlyph, s.glyph) * scale;
                s.penBefore = pen;
                if (tab)
                {
                    const float digit = s.face->d->maxDigit * scale;
                    s.advance = digit;
                    s.slot = (digit - s.g->advance * scale) * 0.5f;
                }
                else
                    s.advance = s.g->advance * scale;
                pen += s.advance + st->tracking;
                prevFace = s.face;
                prevGlyph = s.glyph;
                prevTab = tab;
                return s;
            }
        };

        // Calls fn(step) for each codepoint of utf8 in a style of primary; returns the pen after the last one
        // (tracking included).
        template <typename Fn>
        float walk(Registry& r, Face& primary, const char* utf8, const TextStyle& st, float x, Fn&& fn,
                   bool kerning = true)
        {
            Walker w(r, primary, st, x, kerning);
            for (const char* p = utf8; *p != 0;)
                fn(w.step(p));
            return w.pen;
        }

        // Under the lock: from *p, the glyphs (each once) that must be rasterised before utf8 can be drawn in
        // primary, at most kBatch of them; *p is left where the next call goes on (at the NUL when the text is done).
        void collect(Registry& r, Face& primary, const char*& p, std::vector<Raster>& out)
        {
            const Atlas& a = r.atlas;
            while (*p != 0 && out.size() < kBatch)
            {
                const uint32_t cp = text::decodeUtf8(p);
                Face* f = nullptr;
                uint32_t gi = 0;
                if (cp == 0 || !resolve(r, primary, cp, f, gi))
                    continue;
                const Glyph& g = f->glyph(gi);
                if (!needsRaster(a, g))
                    continue;
                bool listed = false;
                for (const Raster& j : out)
                    listed = listed || (j.face == f->id && j.glyph == gi);
                if (listed)
                    continue;
                Raster j;
                j.d = f->d;
                j.face = f->id;
                j.glyph = gi;
                j.slant = f->slant;
                out.push_back(std::move(j));
            }
        }

        // Rasterises (outside the lock, kBatch glyphs at a time) every glyph utf8 needs in face id, placing each under
        // the lock; returns how many were placed. The lock is not held on return.
        int prepare(Registry& r, uint16_t id, const char* utf8)
        {
            int added = 0;
            const char* p = utf8;
            std::vector<Raster> jobs;
            jobs.reserve(kBatch);
            while (*p != 0)
            {
                jobs.clear();
                {
                    const std::lock_guard<std::mutex> lock(r.m);
                    Face* f = r.face(id);
                    if (f == nullptr)
                        return added;
                    collect(r, *f, p, jobs);
                }
                if (jobs.empty())
                    break;
                for (Raster& j : jobs)
                    rasterise(j);
                const std::lock_guard<std::mutex> lock(r.m);
                for (Raster& j : jobs)
                    added += install(r, j) ? 1 : 0;
            }
            return added;
        }

        // A face from the bytes, read outside the lock; the lock is taken only to give it an id.
        uint16_t add(Registry& r, std::vector<uint8_t> bytes, std::string_view name, std::string* why, int faceIndex,
                     std::string source)
        {
            std::string reason;
            auto d = std::make_shared<FaceData>();
            if (!d->tt.open(std::move(bytes), faceIndex, reason))
            {
                if (why != nullptr)
                    *why = reason;
                return 0;
            }
            const funkgui::detail::TrueTypeFace& tt = d->tt;
            const float height = static_cast<float>(tt.ascender() - tt.descender());
            d->scale = kBase / height;
            d->ascent = static_cast<float>(tt.ascender()) * d->scale;
            d->descent = static_cast<float>(-tt.descender()) * d->scale;
            d->lineGap = static_cast<float>(tt.lineGap()) * d->scale;
            d->em = static_cast<float>(tt.unitsPerEm()) * d->scale;
            // Cap and x heights from the outlines of 'H' and 'x' (the bundled bake measures them so), else OS/2's.
            const auto top = [&tt](uint32_t cp, int os2) {
                float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                const uint32_t g = tt.glyphIndex(cp);
                if (g != 0 && tt.bounds(g, 1.0f, x0, y0, x1, y1) && y0 < 0.0f)
                    return static_cast<int>(std::lround(-y0));
                return os2;
            };
            d->capUnits = top('H', tt.capHeight());
            d->xUnits = top('x', tt.xHeight());
            d->capHeight = d->capUnits > 0 ? static_cast<float>(d->capUnits) * d->scale : d->ascent * 0.72f;
            d->xHeight = d->xUnits > 0 ? static_cast<float>(d->xUnits) * d->scale : d->ascent * 0.52f;
            d->maxDigit = 0.0f;
            for (uint32_t c = '0'; c <= '9'; ++c)
                if (const uint32_t g = tt.glyphIndex(c); g != 0)
                    d->maxDigit = std::max(d->maxDigit, static_cast<float>(tt.advance(g)) * d->scale);
            if (!(d->maxDigit > 0.0f))
                d->maxDigit = kBase * 0.55f;
            d->source = std::move(source);

            auto f = std::make_unique<Face>();
            f->d = std::move(d);
            if (!name.empty())
                f->name = std::string(name);
            const std::lock_guard<std::mutex> lock(r.m);
            if (r.nextId > 0xFFFFu)
            {
                if (why != nullptr)
                    *why = "no font ids left (65535 loads in this process)";
                return 0;
            }
            const auto id = static_cast<uint16_t>(r.nextId);
            if (r.faces.size() <= id)
                r.faces.resize(static_cast<std::size_t>(id) + 1);    // may throw: before anything changed
            ++r.nextId;
            f->id = id;
            if (!name.empty())
                for (auto& other : r.faces)
                    if (other != nullptr && other->name == name)
                        other->name.clear();             // the new face takes the name over
            r.faces[id] = std::move(f);
            return id;
        }

        // Under the lock: the leaning face made of `of` (null: of the bundled face), or 0.
        uint16_t& obliqueOf(Registry& r, Face* of) noexcept { return of != nullptr ? of->oblique : r.bundledOblique; }

        // add() with what it may throw (an allocation the sizes it was given cannot make) turned into a refusal. The
        // sizes are bounded before anything is allocated (text/Fonts.h), so this is the last line, not the first: a
        // build without exceptions (Emscripten's default) never gets here.
        uint16_t addSafely(Registry& r, std::vector<uint8_t> bytes, std::string_view name, std::string* why,
                           int faceIndex, std::string source)
        {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            try
            {
                return add(r, std::move(bytes), name, why, faceIndex, std::move(source));
            }
            catch (const std::bad_alloc&)
            {
                if (why != nullptr)
                    *why = "out of memory while reading the font";
            }
            catch (const std::length_error&)
            {
                if (why != nullptr)
                    *why = "the font asks for more memory than can be allocated";
            }
            return 0;
#else
            return add(r, std::move(bytes), name, why, faceIndex, std::move(source));
#endif
        }
    }

    uint16_t load(std::span<const uint8_t> bytes, std::string_view name, std::string* why, int faceIndex)
    {
        Registry& r = registry();
        if (bytes.size() > funkgui::detail::TrueTypeFace::kMaxBytes)
        {
            if (why != nullptr)
                *why = "larger than 64 MiB";
            return 0;
        }
        if (bytes.size() < 12)
        {
            if (why != nullptr)
                *why = "too short to be a font";
            return 0;
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try
        {
            return addSafely(r, std::vector<uint8_t>(bytes.begin(), bytes.end()), name, why, faceIndex, {});
        }
        catch (const std::bad_alloc&)
        {
            if (why != nullptr)
                *why = "out of memory while reading the font";
            return 0;
        }
#else
        return addSafely(r, std::vector<uint8_t>(bytes.begin(), bytes.end()), name, why, faceIndex, {});
#endif
    }

    uint16_t loadFile(const char* path, std::string_view name, std::string* why, int faceIndex)
    {
        std::vector<uint8_t> bytes;
        std::string reason;
        if (!media::readFile(path, bytes, &reason, funkgui::detail::TrueTypeFace::kMaxBytes))
        {
            if (why != nullptr)
                *why = reason;
            return 0;
        }
        return addSafely(registry(), std::move(bytes), name, why, faceIndex, path != nullptr ? path : "");
    }

    uint16_t loadSystemUi(std::string* why)
    {
        if (const uint16_t have = find("system-ui"); have != 0)
            return have;
        struct Candidate
        {
            const char* path;
            int face;
        };
        static constexpr Candidate kCandidates[] = {
#if defined(_WIN32)
            { "C:\\Windows\\Fonts\\segoeui.ttf", 0 },
            { "C:\\Windows\\Fonts\\arial.ttf", 0 },
#elif defined(__APPLE__)
            { "/System/Library/Fonts/SFNS.ttf", 0 },
            { "/System/Library/Fonts/HelveticaNeue.ttc", 0 },
            { "/System/Library/Fonts/Helvetica.ttc", 0 },
            { "/System/Library/Fonts/Supplemental/Arial.ttf", 0 },
            { "/Library/Fonts/Arial.ttf", 0 },
#else
            { "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0 },
            { "/usr/share/fonts/TTF/DejaVuSans.ttf", 0 },
            { "/usr/share/fonts/dejavu/DejaVuSans.ttf", 0 },
            { "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", 0 },
            { "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", 0 },
            { "/usr/share/fonts/noto/NotoSans-Regular.ttf", 0 },
            { "/usr/share/fonts/google-noto/NotoSans-Regular.ttf", 0 },
            { "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", 0 },
            { "/usr/share/fonts/liberation/LiberationSans-Regular.ttf", 0 },
            { "/usr/share/fonts/opentype/inter/Inter-Regular.otf", 0 },
            { "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf", 0 },
            { "/usr/share/fonts/cantarell/Cantarell-Regular.otf", 0 },
#endif
        };
        std::string last = "no system UI font file was found";
        for (const Candidate& c : kCandidates)
        {
            std::string reason;
            const uint16_t id = loadFile(c.path, "system-ui", &reason, c.face);
            if (id != 0)
                return id;
            last = reason;
        }
        if (why != nullptr)
            *why = last;
        return 0;
    }

    bool unload(uint16_t id)
    {
        Registry& r = registry();
        std::unique_ptr<Face> gone, leaning;                 // destroyed after the lock is released
        {
            const std::lock_guard<std::mutex> lock(r.m);
            if (r.face(id) == nullptr)
                return false;
            gone = std::move(r.faces[id]);
            if (r.face(gone->oblique) != nullptr)            // v0.30.0: the face made of it goes with it
                leaning = std::move(r.faces[gone->oblique]);
            if (gone->slant != 0.0f)                         // it was made of another one, which can make it again
            {
                if (r.bundledOblique == id)
                    r.bundledOblique = 0;
                for (auto& f : r.faces)
                    if (f != nullptr && f->oblique == id)
                        f->oblique = 0;
            }
            stale();                                         // v0.29.0: its recorded text is now stale
        }
        return true;
    }

    uint16_t oblique(uint16_t id)
    {
        Registry& r = registry();
        constexpr float kSlant = 0.2f;                       // about 11 degrees, a usual oblique's
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            {
                const std::lock_guard<std::mutex> lock(r.m);
                Face* of = id == kBundled ? nullptr : r.face(id);
                if (id != kBundled && of == nullptr)
                    return 0;
                if (of != nullptr && of->slant != 0.0f)
                    return id;
                if (const uint16_t have = obliqueOf(r, of); have != 0)
                    return have;
                if (of != nullptr)
                {
                    if (r.nextId > 0xFFFFu)
                        return 0;
                    auto f = std::make_unique<Face>();
                    f->d = of->d;
                    f->slant = kSlant;
                    f->fallbacks = of->fallbacks;
                    const auto made = static_cast<uint16_t>(r.nextId);
                    if (r.faces.size() <= made)
                        r.faces.resize(static_cast<std::size_t>(made) + 1);
                    ++r.nextId;
                    f->id = made;
                    r.faces[made] = std::move(f);
                    of->oblique = made;                      // `of` is owned by its slot, which resize() moved
                    return made;
                }
            }
            // The bundled face is not in the registry: its bytes, read outside the lock, make a face of their own.
            const auto* p = static_cast<const uint8_t*>(BundledFont::data());
            const uint16_t made = load(std::span<const uint8_t>(p, BundledFont::size()));
            if (made == 0)
                return 0;
            uint16_t extra = 0;
            {
                const std::lock_guard<std::mutex> lock(r.m);
                Face* f = r.face(made);
                if (r.bundledOblique == 0 && f != nullptr)
                {
                    f->slant = kSlant;                       // nothing was drawn in it yet: no one else has its id
                    r.bundledOblique = made;
                    return made;
                }
                extra = made;                                // another thread made it meanwhile
            }
            unload(extra);
        }
        return 0;
    }

    bool has(uint16_t id)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        return r.face(id) != nullptr;
    }

    uint16_t find(std::string_view name)
    {
        if (name.empty())
            return 0;
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        for (const auto& f : r.faces)
            if (f != nullptr && f->name == name)
                return f->id;
        return 0;
    }

    void setFallbacks(uint16_t id, std::span<const uint16_t> fallbacks)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        if (Face* f = r.face(id))
        {
            f->fallbacks.assign(fallbacks.begin(), fallbacks.end());
            if (Face* o = r.face(f->oblique))
                o->fallbacks = f->fallbacks;                 // v0.30.0
            stale();                                         // v0.29.0
        }
    }

    void setGlobalFallbacks(std::span<const uint16_t> fallbacks)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        r.global.assign(fallbacks.begin(), fallbacks.end());
        stale();                                             // v0.29.0
    }

    bool info(uint16_t id, FontInfo& out)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        const Face* f = r.face(id);
        if (f == nullptr)
            return false;
        const FaceData& d = *f->d;
        out.name = f->name;
        out.unitsPerEm = d.tt.unitsPerEm();
        out.ascender = d.tt.ascender();
        out.descender = d.tt.descender();
        out.lineGap = d.tt.lineGap();
        out.capHeight = d.capUnits;
        out.xHeight = d.xUnits;
        out.glyphCount = d.tt.glyphCount();
        out.cff = d.tt.isCff();
        out.family = d.tt.family().empty() ? f->name : d.tt.family();
        out.source = d.source;
        out.kerningOff = d.tt.kerningOverBudget();
        return true;
    }

    bool hasGlyph(uint16_t id, uint32_t codepoint, bool withFallbacks)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        Face* f = r.face(id);
        if (f == nullptr)
            return false;
        if (!withFallbacks)
            return f->glyphFor(codepoint) != 0;
        Face* got = nullptr;
        uint32_t g = 0;
        return resolve(r, *f, codepoint, got, g);
    }

    int prewarm(uint16_t id, std::string_view utf8)
    {
        Registry& r = registry();
        // v0.29.0: in chunks of whole codepoints, each walked under the lock separately, and every glyph rasterised
        // outside it.
        int added = 0;
        std::string chunk;
        std::size_t at = 0;
        while (at < utf8.size())
        {
            std::size_t end = at, count = 0;
            while (end < utf8.size() && count < kPrewarmChunk)
            {
                ++end;
                while (end < utf8.size() && (static_cast<unsigned char>(utf8[end]) & 0xC0u) == 0x80u)
                    ++end;
                ++count;
            }
            chunk.assign(utf8.substr(at, end - at));             // NUL-terminated for the walk
            const std::size_t nul = chunk.find('\0');
            if (nul != std::string::npos)
                chunk.resize(nul);                               // the walk stops at a NUL, as before
            added += prepare(r, id, chunk.c_str());
            if (nul != std::string::npos)
                break;
            at = end;
        }
        return added;
    }

    void setAtlasLimits(const AtlasLimits& limits)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        AtlasLimits l;
        l.max = powerOfTwoAtLeast(std::clamp(limits.max, 64, 4096), 64, 4096);
        l.initial = std::min(powerOfTwoAtLeast(std::clamp(limits.initial, 64, 4096), 64, 4096), l.max);
        r.atlas.limits = l;
        r.atlas.reset(false, gFrame.load(std::memory_order_relaxed), false);
        for (auto& f : r.faces)                              // a glyph too large for the old limits may fit now
            if (f != nullptr)
                for (auto& [gi, g] : f->glyphs)
                    if (g.outline == 3)
                        g.outline = 2;
        stale();                                             // v0.29.0
        gFull.store(false, std::memory_order_relaxed);
    }

    AtlasLimits atlasLimits()
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        return r.atlas.limits;
    }

    AtlasStats atlasStats()
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        const Atlas& a = r.atlas;
        AtlasStats s;
        s.side = a.side;
        s.generation = a.generation;
        s.revision = a.revision;
        s.glyphs = a.glyphs;
        s.grows = a.grows;
        s.rebuilds = a.rebuilds;
        s.full = a.shortage;
        s.rasterised = gRasterised.load(std::memory_order_relaxed);
        s.used = a.side > 0 ? static_cast<float>(a.nextY) / static_cast<float>(a.side) : 0.0f;
        return s;
    }

    bool syncAtlas(AtlasUpload& u)
    {
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        const Atlas& a = r.atlas;
        u.whole = false;
        u.x = u.y = u.w = u.h = 0;
        u.pixels.clear();
        if (u.side == a.side && u.generation == a.generation && u.revision == a.revision)
            return false;
        Box b{ 0, 0, a.side, a.side };
        if (u.side == a.side && u.generation == a.generation && u.revision >= a.ringBase && u.revision < a.revision)
        {
            b = { a.side, a.side, 0, 0 };
            for (const auto& [rev, box] : a.dirty)
                if (rev > u.revision)
                {
                    b.x0 = std::min(b.x0, box.x0);
                    b.y0 = std::min(b.y0, box.y0);
                    b.x1 = std::max(b.x1, box.x1);
                    b.y1 = std::max(b.y1, box.y1);
                }
            if (b.x1 <= b.x0 || b.y1 <= b.y0)
                b = { 0, 0, 0, 0 };
        }
        else
            u.whole = true;
        u.side = a.side;
        u.generation = a.generation;
        u.revision = a.revision;
        u.x = b.x0;
        u.y = b.y0;
        u.w = b.x1 - b.x0;
        u.h = b.y1 - b.y0;
        u.pixels.resize(static_cast<std::size_t>(u.w) * static_cast<std::size_t>(u.h));
        for (int y = 0; y < u.h; ++y)
            std::copy_n(a.px.data() + static_cast<std::size_t>(u.y + y) * static_cast<std::size_t>(a.side)
                            + static_cast<std::size_t>(u.x),
                        static_cast<std::size_t>(u.w),
                        u.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(u.w));
        return true;
    }

    // ---- the recorder's and the text utilities' half (FontsDetail.h) -------------------------------------------------

    uint64_t generation() noexcept { return gGeneration.load(std::memory_order_relaxed); }

    namespace detail
    {
        void frameBegin() noexcept
        {
            const uint32_t frame = gFrame.fetch_add(1, std::memory_order_relaxed) + 1;
            if (!gFull.load(std::memory_order_relaxed))
                return;
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            if (!gFull.load(std::memory_order_relaxed))
                return;
            gFull.store(false, std::memory_order_relaxed);
            Atlas& a = r.atlas;
            if (!a.shortage)
                return;
            // text/Fonts.h's eviction rule: no rebuild when the generation began with a rebuild and ran short within
            // kKeepFrames of it while every glyph in it was drawn in the last kKeepFrames frames (what the frames
            // draw does not fit: a rebuild would make the same atlas again).
            if (a.bornByRebuild && a.shortFrame - a.bornFrame <= kKeepFrames)
            {
                bool evictable = false;
                for (const uint32_t u : a.lastUsed)
                    if (frame - u > kKeepFrames)
                    {
                        evictable = true;
                        break;
                    }
                if (!evictable)
                    return;
            }
            a.reset(true, frame, true);
            ++a.rebuilds;
            stale();                                         // v0.29.0
        }

        float width(const char* utf8, const TextStyle& st) noexcept
        {
            if (utf8 == nullptr)
                return 0.0f;
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            Face* f = r.face(st.font);
            if (f == nullptr)
                return 0.0f;
            const float pen = walk(r, *f, utf8, st, 0.0f, [](const Step&) {});
            return pen > 0.0f ? pen - st.tracking : 0.0f;
        }

        std::size_t positions(const char* utf8, const TextStyle& st, float* xs, std::size_t n, bool kerning) noexcept
        {
            if (utf8 == nullptr)
                return 0;
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            Face* f = r.face(st.font);
            std::size_t count = 0;
            if (f == nullptr)
            {
                for (const char* p = utf8; *p != 0; ++count)
                {
                    text::decodeUtf8(p);
                    if (xs != nullptr && count < n)
                        xs[count] = 0.0f;
                }
                return count;
            }
            float pen = 0.0f;
            walk(
                r, *f, utf8, st, 0.0f,
                [&](const Step& s) {
                    if (s.face != nullptr || s.cp == ' ')
                        pen = s.penBefore + s.advance + st.tracking;
                    if (xs != nullptr && count < n)
                        xs[count] = pen;
                    ++count;
                },
                kerning);
            return count;
        }

        long ellipsisKeep(const char* utf8, std::size_t len, const TextStyle& st, float maxW, std::size_t n,
                          const char* ellipsis, std::size_t ellipsisBytes) noexcept
        {
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            Face* f = r.face(st.font);
            // text::fitEllipsis's candidates in one pass (TextFit.cpp says why it is the same answer): the walk's
            // state at each cut, branched over the ellipsis. An unloaded face measures every candidate 0.
            long best = -1;
            Face dummy;
            Walker w(r, f != nullptr ? *f : dummy, st, 0.0f);
            Walker atKeep = w;
            std::size_t keepOff = 0;
            for (const char* p = utf8;;)
            {
                const auto off = static_cast<std::size_t>(p - utf8);
                if (off >= len)
                    break;
                if ((off == 0 || (static_cast<unsigned char>(utf8[off]) & 0xC0u) != 0x80u)
                    && keepOff + ellipsisBytes < n)
                {
                    float width = 0.0f;
                    if (f != nullptr)
                    {
                        Walker c = atKeep;
                        for (const char* e = ellipsis; *e != 0;)
                            c.step(e);
                        width = c.pen > 0.0f ? c.pen - st.tracking : 0.0f;
                    }
                    if (width <= maxW)
                        best = static_cast<long>(keepOff);
                }
                const bool space = *p == ' ';
                if (f != nullptr)
                    w.step(p);
                else
                    text::decodeUtf8(p);
                if (!space)
                {
                    atKeep = w;
                    keepOff = static_cast<std::size_t>(p - utf8);
                }
            }
            return best;
        }

        text::TextMetrics metrics(const TextStyle& st) noexcept
        {
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            text::TextMetrics m;
            const Face* f = r.face(st.font);
            if (f == nullptr)
                return m;
            const FaceData& d = *f->d;
            const float scale = st.px / kBase;
            m.ascent = d.ascent * scale;
            m.descent = d.descent * scale;
            m.lineHeight = (d.ascent + d.descent + d.lineGap) * scale;
            m.capHeight = d.capHeight * scale;
            m.xHeight = d.xHeight * scale;
            m.em = d.em * scale;
            return m;
        }

        uint32_t layout(const char* utf8, float x, float yTop, const TextStyle& st, std::vector<RunGlyph>& out,
                        MissingFn missing, void* ctx)
        {
            Registry& r = registry();
            std::vector<uint32_t> lost;                      // missing codepoints, reported once the walk stands
            // The walk runs under the lock; when it meets a glyph not yet rasterised it is abandoned, every glyph the
            // text needs is rasterised outside the lock (prepare), and it runs again (a text whose glyphs are all in
            // the atlas: one walk, as before). After three rounds what is still not there is missing.
            for (int round = 0;; ++round)
            {
                {
                    const std::lock_guard<std::mutex> lock(r.m);
                    Atlas& a = r.atlas;
                    Face* f = r.face(st.font);
                    if (utf8 == nullptr)
                        return a.generation;
                    if (f == nullptr)
                    {
                        // An unloaded face draws nothing: every codepoint that is not blank is missing.
                        for (const char* p = utf8; *p != 0;)
                        {
                            const uint32_t cp = text::decodeUtf8(p);
                            if (!isBlank(cp) && missing != nullptr)
                                missing(ctx, cp);
                        }
                        return a.generation;
                    }
                    const uint32_t frame = gFrame.load(std::memory_order_relaxed);
                    const float scale = st.px / kBase;
                    const float base = yTop + f->d->ascent * scale;
                    const std::size_t first = out.size();
                    bool again = false;
                    lost.clear();
                    walk(r, *f, utf8, st, x, [&](const Step& s) {
                        if (again)
                            return;
                        if (s.face == nullptr)
                        {
                            if (s.cp != ' ')
                                lost.push_back(s.cp);
                            return;
                        }
                        Glyph& g = *s.g;
                        if (!(g.outline == 1 && g.gen == a.generation))
                        {
                            if (needsRaster(a, g) && round < 3)
                            {
                                again = true;
                                return;
                            }
                            // No outline (a space, a blank): nothing to draw, nothing missing. Refused, too large,
                            // no room (this generation), or taken away by another thread meanwhile: missing.
                            if (g.outline != 0)
                                lost.push_back(s.cp);
                            if (g.failGen == a.generation)
                                shortage(a);
                            return;
                        }
                        a.lastUsed[g.slot] = frame;
                        RunGlyph q;
                        q.x0 = s.penBefore + s.slot + g.bx * scale;
                        q.y0 = base + g.by * scale;
                        q.x1 = q.x0 + g.w * scale;
                        q.y1 = q.y0 + g.h * scale;
                        q.u0 = static_cast<float>(g.sx);
                        q.v0 = static_cast<float>(g.sy);
                        q.u1 = static_cast<float>(g.sx) + g.w;
                        q.v1 = static_cast<float>(g.sy) + g.h;
                        q.font = s.face->id;
                        q.glyph = s.glyph;
                        out.push_back(q);
                    });
                    if (!again)
                    {
                        if (missing != nullptr)
                            for (const uint32_t cp : lost)
                                missing(ctx, cp);
                        return a.generation;
                    }
                    out.resize(first);
                }
                prepare(r, st.font, utf8);
            }
        }
    }
}

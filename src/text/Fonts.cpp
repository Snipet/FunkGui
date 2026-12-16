#include <funkgui/text/Fonts.h>

#include "FontsDetail.h"
#include "SdfField.h"
#include "TrueType.h"

#include <funkgui/media/Bitmap.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

// The font registry and the dynamic glyph atlas (text/Fonts.h). One mutex guards everything below; the recorder, the
// measuring functions and the sinks' syncAtlas() each hold it for one call.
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
        constexpr std::size_t kDirtyRing = 1024;

        bool isDigit(uint32_t cp) noexcept { return cp >= '0' && cp <= '9'; }

        // Codepoints that draw nothing by nature: a glyph without an outline there is no missing glyph.
        bool isBlank(uint32_t cp) noexcept
        {
            return cp == ' ' || cp == '\t' || cp == 0xA0u || (cp >= 0x2000u && cp <= 0x200Fu) || cp == 0x202Fu
                || cp == 0x205Fu || cp == 0x3000u || cp == 0xFEFFu || cp == 0x2028u || cp == 0x2029u;
        }

        struct Glyph
        {
            float    advance = 0.0f;                 // base px
            float    w = 0.0f, h = 0.0f;             // the cell, texels == base px
            float    bx = 0.0f, by = 0.0f;           // the cell's top-left from the pen on the baseline, base px
            int      sx = 0, sy = 0;                 // the cell's texel position in the atlas
            uint32_t gen = 0;                        // the atlas generation it was placed in (0: not placed)
            int8_t   outline = 2;                    // 1 drawn, 0 none (blank), -1 refused, 2 not looked at yet
        };

        struct Face
        {
            uint16_t id = 0;
            std::string name;
            funkgui::detail::TrueTypeFace tt;
            float scale = 0.0f;                      // base px per font unit
            float ascent = 0.0f, descent = 0.0f, lineGap = 0.0f, capHeight = 0.0f, xHeight = 0.0f, em = 0.0f;
            float maxDigit = 0.0f;                   // base px
            int   capUnits = 0, xUnits = 0;
            std::vector<uint16_t> fallbacks;
            std::unordered_map<uint32_t, uint32_t> cmap;     // codepoint -> glyph (0: none)
            std::unordered_map<uint32_t, Glyph> glyphs;
            std::unordered_map<uint64_t, float> kern;        // (left << 32 | right) -> base px

            uint32_t glyphFor(uint32_t cp)
            {
                const auto it = cmap.find(cp);
                if (it != cmap.end())
                    return it->second;
                const uint32_t g = tt.glyphIndex(cp);
                cmap.emplace(cp, g);
                return g;
            }

            Glyph& glyph(uint32_t g)
            {
                const auto it = glyphs.find(g);
                if (it != glyphs.end())
                    return it->second;
                Glyph& gl = glyphs[g];
                gl.advance = static_cast<float>(tt.advance(g)) * scale;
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
                const float v = static_cast<float>(tt.kerning(left, right)) * scale;
                kern.emplace(key, v);
                return v;
            }
        };

        struct Box
        {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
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

            void reset(bool keepSide)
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

            // A w x h cell's top-left texel, growing the atlas when it must; false when it cannot fit at limits.max.
            bool place(int w, int h, int& ox, int& oy)
            {
                if (side == 0)
                {
                    side = limits.initial;
                    px.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
                    ++revision;
                    dirty.clear();
                    ringBase = revision;
                }
                if (w + 2 > limits.max || h + 2 > limits.max)
                    return false;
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
                        return true;
                    }
                    if (side * 2 > limits.max)
                        return false;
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
            Atlas atlas;
            std::vector<float> cov;                          // scratch for one glyph
            std::vector<float> dIn, dOut;

            Face* face(uint16_t id)
            {
                return id < faces.size() ? faces[id].get() : nullptr;
            }
        };

        // A glyph did not fit the atlas: the next frameBegin() rebuilds it. Outside the registry, so that a process that
        // never loads a face (a plug-in) never makes the registry: Canvas::begin() reads only this.
        std::atomic<bool> gFull{ false };

        // v0.29.0: fonts::generation(); outside the registry for the same reason (a plug-in that never loads a face).
        std::atomic<uint64_t> gGeneration{ 0 };
        void stale() noexcept { gGeneration.fetch_add(1, std::memory_order_relaxed); }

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
            face = nullptr;
            glyph = 0;
            return false;
        }

        // Rasterises the glyph into the atlas when it is not in this generation. 1 placed, 0 no outline, -1 refused,
        // -2 the atlas is full.
        int ensure(Registry& r, Face& f, uint32_t gi, Glyph& g)
        {
            Atlas& a = r.atlas;
            if (g.outline == 1 && g.gen == a.generation)
                return 1;
            if (g.outline == 0 || g.outline == -1)
                return g.outline;
            int w = 0, h = 0;
            float x0 = 0.0f, y0 = 0.0f;
            const int c = f.tt.coverage(gi, f.scale, kPad, r.cov, w, h, x0, y0);
            if (c != 1)
            {
                g.outline = static_cast<int8_t>(c);
                return c;
            }
            int ox = 0, oy = 0;
            if (!a.place(w, h, ox, oy))
            {
                g.outline = 2;                               // looked at again after the rebuild
                gFull.store(true, std::memory_order_relaxed);
                return -2;
            }

            // The bundled bake's field (src/juce/FontAtlasBake.cpp), texel for texel.
            const std::size_t area = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
            r.dIn.resize(area);
            r.dOut.resize(area);
            for (std::size_t i = 0; i < area; ++i)
            {
                const bool inside = r.cov[i] > 0.5f;
                r.dIn[i] = inside ? funkgui::detail::kSdfInf : 0.0f;
                r.dOut[i] = inside ? 0.0f : funkgui::detail::kSdfInf;
            }
            funkgui::detail::sdfEdt2d(r.dIn, w, h);
            funkgui::detail::sdfEdt2d(r.dOut, w, h);
            for (int y = 0; y < h; ++y)
            {
                uint8_t* row = a.px.data() + static_cast<std::size_t>(oy + y) * static_cast<std::size_t>(a.side)
                             + static_cast<std::size_t>(ox);
                for (int x = 0; x < w; ++x)
                {
                    const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w)
                                        + static_cast<std::size_t>(x);
                    const float cv = r.cov[i];
                    float sd;
                    if (cv > 0.004f && cv < 0.996f)
                        sd = cv - 0.5f;
                    else
                    {
                        const bool inside = cv > 0.5f;
                        const float d = std::sqrt(inside ? r.dIn[i] : r.dOut[i]);
                        sd = (inside ? 1.0f : -1.0f) * (d - 0.5f);
                    }
                    const float n = 0.5f + sd / (2.0f * static_cast<float>(kSpread));
                    row[x] = static_cast<uint8_t>(std::clamp(n, 0.0f, 1.0f) * 255.0f);
                }
            }
            a.wrote({ ox, oy, ox + w, oy + h });
            ++a.glyphs;
            g.w = static_cast<float>(w);
            g.h = static_cast<float>(h);
            g.bx = x0 - static_cast<float>(kPad);
            g.by = y0 - static_cast<float>(kPad);
            g.sx = ox;
            g.sy = oy;
            g.gen = a.generation;
            g.outline = 1;
            return 1;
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

        // Calls fn(step) for each codepoint of utf8 in a style of primary; returns the pen after the last one
        // (tracking included).
        template <typename Fn>
        float walk(Registry& r, Face& primary, const char* utf8, const TextStyle& st, float x, Fn&& fn)
        {
            const float scale = st.px / kBase;
            float pen = x;
            Face* prevFace = nullptr;
            uint32_t prevGlyph = 0;
            bool prevTab = false;
            for (const char* p = utf8; *p != 0;)
            {
                Step s;
                s.cp = text::decodeUtf8(p);
                if (s.cp == 0 || !resolve(r, primary, s.cp, s.face, s.glyph))
                {
                    if (s.cp == ' ')
                    {
                        // A face without a space: a quarter of an em, as a space usually is.
                        s.penBefore = pen;
                        s.advance = primary.em * 0.25f * scale;
                        pen += s.advance + st.tracking;
                    }
                    s.face = nullptr;
                    prevFace = nullptr;
                    fn(s);
                    continue;
                }
                s.g = &s.face->glyph(s.glyph);
                const bool tab = st.tabular && isDigit(s.cp);
                if (prevFace == s.face && !tab && !prevTab)
                    pen += s.face->kerning(prevGlyph, s.glyph) * scale;
                s.penBefore = pen;
                if (tab)
                {
                    const float digit = s.face->maxDigit * scale;
                    s.advance = digit;
                    s.slot = (digit - s.g->advance * scale) * 0.5f;
                }
                else
                    s.advance = s.g->advance * scale;
                pen += s.advance + st.tracking;
                prevFace = s.face;
                prevGlyph = s.glyph;
                prevTab = tab;
                fn(s);
            }
            return pen;
        }

        // A face from the bytes (the registry's lock held by the caller).
        uint16_t add(Registry& r, std::vector<uint8_t> bytes, std::string_view name, std::string* why, int faceIndex)
        {
            std::string reason;
            auto f = std::make_unique<Face>();
            if (!f->tt.open(std::move(bytes), faceIndex, reason))
            {
                if (why != nullptr)
                    *why = reason;
                return 0;
            }
            if (r.nextId > 0xFFFFu)
            {
                if (why != nullptr)
                    *why = "no font ids left (65535 loads in this process)";
                return 0;
            }
            const funkgui::detail::TrueTypeFace& tt = f->tt;
            const float height = static_cast<float>(tt.ascender() - tt.descender());
            f->scale = kBase / height;
            f->ascent = static_cast<float>(tt.ascender()) * f->scale;
            f->descent = static_cast<float>(-tt.descender()) * f->scale;
            f->lineGap = static_cast<float>(tt.lineGap()) * f->scale;
            f->em = static_cast<float>(tt.unitsPerEm()) * f->scale;
            // Cap and x heights from the outlines of 'H' and 'x' (the bundled bake measures them so), else OS/2's.
            const auto top = [&tt](uint32_t cp, int os2) {
                float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                const uint32_t g = tt.glyphIndex(cp);
                if (g != 0 && tt.bounds(g, 1.0f, x0, y0, x1, y1) && y0 < 0.0f)
                    return static_cast<int>(std::lround(-y0));
                return os2;
            };
            f->capUnits = top('H', tt.capHeight());
            f->xUnits = top('x', tt.xHeight());
            f->capHeight = f->capUnits > 0 ? static_cast<float>(f->capUnits) * f->scale : f->ascent * 0.72f;
            f->xHeight = f->xUnits > 0 ? static_cast<float>(f->xUnits) * f->scale : f->ascent * 0.52f;
            f->maxDigit = 0.0f;
            for (uint32_t c = '0'; c <= '9'; ++c)
                if (const uint32_t g = tt.glyphIndex(c); g != 0)
                    f->maxDigit = std::max(f->maxDigit, static_cast<float>(tt.advance(g)) * f->scale);
            if (!(f->maxDigit > 0.0f))
                f->maxDigit = kBase * 0.55f;

            const auto id = static_cast<uint16_t>(r.nextId++);
            f->id = id;
            if (!name.empty())
            {
                for (auto& other : r.faces)
                    if (other != nullptr && other->name == name)
                        other->name.clear();             // the new face takes the name over
                f->name = std::string(name);
            }
            if (r.faces.size() <= id)
                r.faces.resize(static_cast<std::size_t>(id) + 1);
            r.faces[id] = std::move(f);
            return id;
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
        std::vector<uint8_t> copy(bytes.begin(), bytes.end());
        const std::lock_guard<std::mutex> lock(r.m);
        return add(r, std::move(copy), name, why, faceIndex);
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
        Registry& r = registry();
        const std::lock_guard<std::mutex> lock(r.m);
        return add(r, std::move(bytes), name, why, faceIndex);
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
        const std::lock_guard<std::mutex> lock(r.m);
        if (r.face(id) == nullptr)
            return false;
        r.faces[id].reset();
        stale();                                             // v0.29.0: its recorded text is now stale
        return true;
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
        out.name = f->name;
        out.unitsPerEm = f->tt.unitsPerEm();
        out.ascender = f->tt.ascender();
        out.descender = f->tt.descender();
        out.lineGap = f->tt.lineGap();
        out.capHeight = f->capUnits;
        out.xHeight = f->xUnits;
        out.glyphCount = f->tt.glyphCount();
        out.cff = f->tt.isCff();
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
        const std::string s(utf8);                           // NUL-terminated for the walk
        const std::lock_guard<std::mutex> lock(r.m);
        Face* f = r.face(id);
        if (f == nullptr)
            return 0;
        int added = 0;
        TextStyle st;
        walk(r, *f, s.c_str(), st, 0.0f, [&](const Step& step) {
            if (step.face == nullptr)
                return;
            const bool before = step.g->outline == 1 && step.g->gen == r.atlas.generation;
            if (ensure(r, *step.face, step.glyph, *step.g) == 1 && !before)
                ++added;
        });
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
        r.atlas.reset(false);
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
        s.full = gFull.load(std::memory_order_relaxed);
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
            if (!gFull.load(std::memory_order_relaxed))
                return;
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            if (!gFull.load(std::memory_order_relaxed))
                return;
            r.atlas.reset(true);
            ++r.atlas.rebuilds;
            stale();                                         // v0.29.0
            gFull.store(false, std::memory_order_relaxed);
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

        std::size_t positions(const char* utf8, const TextStyle& st, float* xs, std::size_t n) noexcept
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
            walk(r, *f, utf8, st, 0.0f, [&](const Step& s) {
                if (s.face != nullptr || s.cp == ' ')
                    pen = s.penBefore + s.advance + st.tracking;
                if (xs != nullptr && count < n)
                    xs[count] = pen;
                ++count;
            });
            return count;
        }

        text::TextMetrics metrics(const TextStyle& st) noexcept
        {
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            text::TextMetrics m;
            const Face* f = r.face(st.font);
            if (f == nullptr)
                return m;
            const float scale = st.px / kBase;
            m.ascent = f->ascent * scale;
            m.descent = f->descent * scale;
            m.lineHeight = (f->ascent + f->descent + f->lineGap) * scale;
            m.capHeight = f->capHeight * scale;
            m.xHeight = f->xHeight * scale;
            m.em = f->em * scale;
            return m;
        }

        uint32_t layout(const char* utf8, float x, float yTop, const TextStyle& st, std::vector<RunGlyph>& out,
                        MissingFn missing, void* ctx)
        {
            Registry& r = registry();
            const std::lock_guard<std::mutex> lock(r.m);
            Face* f = r.face(st.font);
            if (utf8 == nullptr)
                return r.atlas.generation;
            if (f == nullptr)
            {
                // An unloaded face draws nothing: every codepoint that is not blank is missing.
                for (const char* p = utf8; *p != 0;)
                {
                    const uint32_t cp = text::decodeUtf8(p);
                    if (!isBlank(cp) && missing != nullptr)
                        missing(ctx, cp);
                }
                return r.atlas.generation;
            }
            const float scale = st.px / kBase;
            const float base = yTop + f->ascent * scale;
            walk(r, *f, utf8, st, x, [&](const Step& s) {
                if (s.face == nullptr)
                {
                    if (s.cp != ' ' && missing != nullptr)
                        missing(ctx, s.cp);
                    return;
                }
                const int got = ensure(r, *s.face, s.glyph, *s.g);
                if (got != 1)
                {
                    // Refused or no room: missing. No outline (a space, a blank): nothing to draw, nothing missing.
                    if (got != 0 && missing != nullptr)
                        missing(ctx, s.cp);
                    return;
                }
                const Glyph& g = *s.g;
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
            return r.atlas.generation;
        }
    }
}

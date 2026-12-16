#include <funkgui/canvas/PrimList.h>

#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/Tags.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <funkgui/core/CLocale.h>                        // fprintfC, strtofC: the C locale on macOS and Linux

// Dump v2 (02 §3.8), a superset of the snapshot's SdfCanvas::end() dump (v1, gpu/SdfCanvas.cpp:290-319), and the tag
// name registry (canvas/Tags.h) it spells tags with.
//
//   funkgui-dump 2
//   clear 16171a
//   view 960 640 dpi 2 theme 0 frame 61 dt 0.0166666675 clock fixed fps 0.0 rate full seconds 1.0166 gamma 0.714285731
//   glyphs missing 0
//   overflow 3                                            (only when FrameInfo::overflows > 0)
//   axis LEVEL x 556 748 -42 6 lin y 332 140 -42 6 lin    (one per AxisRec; "-" for an absent axis)
//   p 38.5 38.5 57.5 49.5  c0 ffe4eaec c1 ffe4eaec  d0 -9.5 -5.5 8 4  e0 9.5 5.5  d1 0 0 0 0  d2 0 0 0 0  t SLOT_LABEL
//   shader 7 at 1  rect 10 20 200 100  clip -  params 0.5 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0  live 0  t SLOT_LABEL
//   image 3 at 1 shader 1  dst 10 20 64 48  uv 0 0.125 1 0.75  radius 6  opacity 1  clip -  live 0  t SLOT_LABEL
//   images missing 2                                      (only when PrimList::missingImages > 0, after "glyphs")
//   rejected 3                                            (v0.29.0: only when PrimList::rejected > 0, after those)
//
// v0.29.0, gradient draws (Canvas::gradient): a "gradient" line at its place in drawing order (drawSteps), whose
// "at", "shader" and "image" fields the parser holds to the "p", "shader" and "image" lines before it:
//   gradient at 1 shader 0 image 1  rect 10 20 200 100  radii 6 6 6 6  opacity 1  linear pad  angle 90  centre 0.5 0.5
//     radius 0.5 0.5  stops 2 0 ff0000ff 1 0000ffff  clip -  live 0  t SLOT_LABEL                      (one line)
// Its fields: the rect x y w h, the radii tl tr br bl, the opacity, the kind (linear, radial, conic, diamond) and the
// spread (pad, repeat, reflect), every geometry field whatever the kind (angle, centre cx cy, radius rx ry), the stop
// count and each stop's position and colour (rrggbbaa), the clip x y w h or "-", live 0 or 1, and the tag. The parser
// refuses what Canvas::gradient never records (an empty rect, no stops or more than 8, positions outside 0..1 or
// descending, a corner radius below 0 or over half the shorter side, a radial or diamond radius below 1/1024, repeat or
// reflect over stops that span less than 1e-6, an opacity outside 0..1, a clip that is empty or misses the rect,
// anything not finite). A dump without gradient draws is byte for byte what v0.28.0 wrote.
//
// v0.29.0, text runs (Canvas::text in a loaded face): a "text" line at its place in drawing order, whose "at", "shader",
// "image" and "gradient" fields the parser holds to the lines of each kind before it, followed by exactly its glyph
// count of "tg" lines (and "tg" lines nowhere else):
//   text at 1 shader 0 image 0 gradient 0  font 2  colour ffe4eaec  weight 0 aa 0.0347 gamma 1  atlas 1  glyphs 2
//     clip -  live 0  t SLOT_LABEL                                                                         (one line)
//   tg 10 20 18.5 31  uv 1 1 9.5 12  font 2 glyph 36
// The text line's fields: the face (>= 1), the colour as a "p" line's c0, the weight, the feather and the gamma, the
// atlas generation, the glyph count (>= 1), the clip x y w h or "-", live and the tag; a glyph's: its quad x0 y0 x1 y1
// (logical px), its texels u0 v0 u1 v1 in the atlas, its face and its glyph index. Consecutive runs one draw step
// apart are written one after another. A run's bounds are not written: the parser takes the union of its quads, as
// Canvas does. A dump without text runs is byte for byte what it was.
//
// v0.20.0, image draws (Canvas::image): an "image" line at its place in drawing order (canvas/Expand.h drawSteps):
// among the "p" lines by `at`, among the "shader" lines by `shader` (its shaderAt), both of which the parser holds to
// the lines of each kind before it. Its fields: the picture id, the dst x y w h, the uv x y w h, the radius, the
// opacity, the clip x y w h or "-", live 0 or 1, and the tag as on a "p" line. A dump without image draws and without
// missed pictures is byte for byte what v0.19.0 wrote.
//
// v0.19.0, shader draws (Canvas::shader): a "shader" line is written before the "p" line of prims[at] (after the last
// "p" line when at == prims.size()), so the dump reads in drawing order; "at" says the position again, and the parser
// holds it to the number of "p" lines before it. Its fields: the program id (decimal), the rect x y w h, the clip
// x y w h or "-", all 16 params, live 0 or 1, and the tag as on a "p" line. A dump without shader draws is byte for
// byte what v0.18.0 wrote.
//
// Choices where 02 §3.8 is silent (G3):
// - Floats are "%.9g" everywhere (an exact float round trip) except fps, which keeps HR's "%.1f" (a measurement).
// - The view line also carries "seconds S gamma G" (FrameInfo::seconds, ::textGamma), so a v2 dump holds the whole
//   FrameInfo; HR's sscanf("view %f %f dpi %f") reads the unchanged prefix. The clock is fixed, displaylink or timer.
// - A tag is written by name, or as its decimal number when it has none (an unregistered product tag). A parsed name
//   that matches no FunkGui or registered name becomes tag 0: names are metadata, and a FunkGui tool must still read a
//   product's dump. A malformed name ([A-Z0-9_]+ is the grammar) is a parse error.
// - An undecodable UTF-8 sequence is listed among the missing codepoints as U+FFFD (Canvas).
// - Numbers are written and read in the C locale whatever the process locale is.
// - parseText is strict: a v2 dump must start with "funkgui-dump 2"; without that line it is read as HR's v1 (clear,
//   view and p lines only). Unknown keywords, fields or view keys, a p line with other than 20 fields (+ "t NAME"), a
//   repeated header line, or a missing clear or view line make it return false (with `out` cleared).

namespace funkgui
{
    // ---- tag names --------------------------------------------------------------------------------------------------

    namespace
    {
        struct TagRegistry
        {
            std::vector<TagName> names;                  // product tags (>= tags::firstProduct), in registration order
        };

        TagRegistry& registry()
        {
            // Never destroyed (HR idiom): a plug-in binary is unloaded while statics are torn down in an order nothing
            // here controls.
            static TagRegistry* const r = new TagRegistry();
            return *r;
        }

        bool validTagName(std::string_view s) noexcept
        {
            if (s.empty())
                return false;
            for (const char c : s)
                if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
                    return false;
            return true;
        }
    }

    // Ignored (so that every dump name reads back as the tag it was written for): a tag in FunkGui's range, a null or
    // unspellable name, and a name FunkGui or another product tag already uses.
    void registerTagNames(std::span<const TagName> names)
    {
        auto& reg = registry().names;
        for (const TagName& n : names)
        {
            if (n.tag < tags::firstProduct || n.name == nullptr || !validTagName(n.name))
                continue;
            const Tag owner = tagFromName(n.name);
            if (owner != tags::none && owner != n.tag)
                continue;
            bool replaced = false;
            for (TagName& have : reg)
                if (have.tag == n.tag)
                {
                    have.name = n.name;
                    replaced = true;
                }
            if (!replaced)
                reg.push_back(n);
        }
    }

    const char* tagName(Tag t)
    {
        if (t == tags::none)
            return nullptr;
        if (t <= tags::lastFunkGui)
        {
            for (const TagName& n : kFunkGuiTagNames)
                if (n.tag == t)
                    return n.name;
            return nullptr;
        }
        for (const TagName& n : registry().names)
            if (n.tag == t)
                return n.name;
        return nullptr;
    }

    Tag tagFromName(const char* name)
    {
        if (name == nullptr || *name == 0)
            return tags::none;
        for (const TagName& n : kFunkGuiTagNames)
            if (std::strcmp(n.name, name) == 0)
                return n.tag;
        for (const TagName& n : registry().names)
            if (std::strcmp(n.name, name) == 0)
                return n.tag;
        return tags::none;
    }

    // ---- PrimList ---------------------------------------------------------------------------------------------------

    void PrimList::clear()
    {
        info = FrameInfo{};
        prims.clear();
        axes.clear();
        shaders.clear();
        images.clear();
        missingImages = 0;
        gradients.clear();
        textRuns.clear();
        runGlyphs.clear();
        rejected = 0;
        missingGlyphs = 0;
        std::fill(std::begin(missingFirst), std::end(missingFirst), 0u);
    }

    namespace
    {
        const char* clockName(const FrameInfo& i) noexcept
        {
            return i.fixedClock ? "fixed" : (i.displayLinked ? "displaylink" : "timer");
        }

        double dbl(float v) noexcept { return static_cast<double>(v); }

        // A tag as the dump spells it: its name, or its decimal number.
        std::string tagText(Tag t)
        {
            if (const char* n = tagName(t))
                return n;
            return std::to_string(static_cast<unsigned>(t));
        }

        bool writeAxis(std::FILE* f, const char* axisName, bool has, const AxisMap& m)
        {
            if (!has)
                return fprintfC(f, " %s -", axisName) >= 0;
            return fprintfC(f, " %s %.9g %.9g %.9g %.9g %s", axisName, dbl(m.px0), dbl(m.px1), dbl(m.v0),
                             dbl(m.v1), m.log ? "log" : "lin") >= 0;
        }

        // v0.19.0: one "shader" line (the file comment has its grammar).
        bool writeShader(std::FILE* f, const ShaderDraw& s)
        {
            bool ok = fprintfC(f, "shader %u at %u  rect %.9g %.9g %.9g %.9g  clip", static_cast<unsigned>(s.id),
                               static_cast<unsigned>(s.at), dbl(s.rect.x), dbl(s.rect.y), dbl(s.rect.w),
                               dbl(s.rect.h)) >= 0;
            if (s.clipped)
                ok = ok && fprintfC(f, " %.9g %.9g %.9g %.9g", dbl(s.clip.x), dbl(s.clip.y), dbl(s.clip.w),
                                    dbl(s.clip.h)) >= 0;
            else
                ok = ok && fprintfC(f, " -") >= 0;
            ok = ok && fprintfC(f, "  params") >= 0;
            for (const float v : s.params)
                ok = ok && fprintfC(f, " %.9g", dbl(v)) >= 0;
            ok = ok && fprintfC(f, "  live %d", s.live ? 1 : 0) >= 0;
            if (s.tag != tags::none)
                ok = ok && fprintfC(f, "  t %s", tagText(s.tag).c_str()) >= 0;
            return ok && fprintfC(f, "\n") >= 0;
        }

        // v0.20.0: one "image" line (the file comment has its grammar).
        bool writeImage(std::FILE* f, const ImageDraw& m)
        {
            bool ok = fprintfC(f, "image %u at %u shader %u  dst %.9g %.9g %.9g %.9g  uv %.9g %.9g %.9g %.9g  "
                                  "radius %.9g  opacity %.9g  clip",
                               static_cast<unsigned>(m.id), static_cast<unsigned>(m.at),
                               static_cast<unsigned>(m.shaderAt), dbl(m.dst.x), dbl(m.dst.y), dbl(m.dst.w),
                               dbl(m.dst.h), dbl(m.uv.x), dbl(m.uv.y), dbl(m.uv.w), dbl(m.uv.h), dbl(m.radius),
                               dbl(m.opacity)) >= 0;
            if (m.clipped)
                ok = ok && fprintfC(f, " %.9g %.9g %.9g %.9g", dbl(m.clip.x), dbl(m.clip.y), dbl(m.clip.w),
                                    dbl(m.clip.h)) >= 0;
            else
                ok = ok && fprintfC(f, " -") >= 0;
            ok = ok && fprintfC(f, "  live %d", m.live ? 1 : 0) >= 0;
            if (m.tag != tags::none)
                ok = ok && fprintfC(f, "  t %s", tagText(m.tag).c_str()) >= 0;
            return ok && fprintfC(f, "\n") >= 0;
        }
    }

    namespace
    {
        constexpr const char* kKindNames[] = { "none", "linear", "radial", "conic", "diamond" };
        constexpr const char* kSpreadNames[] = { "pad", "repeat", "reflect" };

        // v0.29.0: one "gradient" line (the file comment has its grammar).
        bool writeGradient(std::FILE* f, const GradientDraw& d)
        {
            const Gradient& g = d.gradient;
            const auto kind = static_cast<unsigned>(g.kind), spread = static_cast<unsigned>(g.spread);
            bool ok = fprintfC(f, "gradient at %u shader %u image %u  rect %.9g %.9g %.9g %.9g  radii %.9g %.9g %.9g %.9g"
                                  "  opacity %.9g  %s %s  angle %.9g  centre %.9g %.9g  radius %.9g %.9g  stops %u",
                               static_cast<unsigned>(d.at), static_cast<unsigned>(d.shaderAt),
                               static_cast<unsigned>(d.imageAt), dbl(d.rect.x), dbl(d.rect.y), dbl(d.rect.w),
                               dbl(d.rect.h), dbl(d.radii[0]), dbl(d.radii[1]), dbl(d.radii[2]), dbl(d.radii[3]),
                               dbl(d.opacity), kind < 5 ? kKindNames[kind] : "none",
                               spread < 3 ? kSpreadNames[spread] : "pad", dbl(g.angle), dbl(g.cx), dbl(g.cy),
                               dbl(g.rx), dbl(g.ry), static_cast<unsigned>(g.count)) >= 0;
            for (int i = 0; i < g.count && i < Gradient::kMaxStops; ++i)
                ok = ok && fprintfC(f, " %.9g %02x%02x%02x%02x", dbl(g.stops[i].at), g.stops[i].col.r,
                                    g.stops[i].col.g, g.stops[i].col.b, g.stops[i].col.a) >= 0;
            ok = ok && fprintfC(f, "  clip") >= 0;
            if (d.clipped)
                ok = ok && fprintfC(f, " %.9g %.9g %.9g %.9g", dbl(d.clip.x), dbl(d.clip.y), dbl(d.clip.w),
                                    dbl(d.clip.h)) >= 0;
            else
                ok = ok && fprintfC(f, " -") >= 0;
            ok = ok && fprintfC(f, "  live %d", d.live ? 1 : 0) >= 0;
            if (d.tag != tags::none)
                ok = ok && fprintfC(f, "  t %s", tagText(d.tag).c_str()) >= 0;
            return ok && fprintfC(f, "\n") >= 0;
        }
    }

    namespace
    {
        // v0.29.0: one "text" line and its "tg" lines (the file comment has the grammar).
        bool writeRun(std::FILE* f, const TextRun& r, const std::vector<RunGlyph>& glyphs)
        {
            bool ok = fprintfC(f, "text at %u shader %u image %u gradient %u  font %u  colour %08x  weight %.9g aa %.9g "
                                  "gamma %.9g  atlas %u  glyphs %u  clip",
                               static_cast<unsigned>(r.at), static_cast<unsigned>(r.shaderAt),
                               static_cast<unsigned>(r.imageAt), static_cast<unsigned>(r.gradientAt),
                               static_cast<unsigned>(r.font), static_cast<unsigned>(r.colour), dbl(r.weight),
                               dbl(r.aa), dbl(r.gamma), static_cast<unsigned>(r.atlas),
                               static_cast<unsigned>(r.count)) >= 0;
            if (r.clipped)
                ok = ok && fprintfC(f, " %.9g %.9g %.9g %.9g", dbl(r.clip.x), dbl(r.clip.y), dbl(r.clip.w),
                                    dbl(r.clip.h)) >= 0;
            else
                ok = ok && fprintfC(f, " -") >= 0;
            ok = ok && fprintfC(f, "  live %d", r.live ? 1 : 0) >= 0;
            if (r.tag != tags::none)
                ok = ok && fprintfC(f, "  t %s", tagText(r.tag).c_str()) >= 0;
            ok = ok && fprintfC(f, "\n") >= 0;
            for (uint32_t i = 0; ok && i < r.count && static_cast<std::size_t>(r.first) + i < glyphs.size(); ++i)
            {
                const RunGlyph& g = glyphs[static_cast<std::size_t>(r.first) + i];
                ok = fprintfC(f, "tg %.9g %.9g %.9g %.9g  uv %.9g %.9g %.9g %.9g  font %u glyph %u\n", dbl(g.x0),
                              dbl(g.y0), dbl(g.x1), dbl(g.y1), dbl(g.u0), dbl(g.v0), dbl(g.u1), dbl(g.v1),
                              static_cast<unsigned>(g.font), static_cast<unsigned>(g.glyph)) >= 0;
            }
            return ok;
        }
    }

    bool PrimList::writeText(std::FILE* f) const
    {
        if (f == nullptr)
            return false;
        bool ok = true;
        const auto put = [&ok](int rc) { ok = ok && rc >= 0; };

        put(fprintfC(f, "funkgui-dump 2\n"));
        put(fprintfC(f, "clear %02x%02x%02x\n", info.clear.r, info.clear.g, info.clear.b));
        put(fprintfC(f,
                     "view %d %d dpi %.9g theme %d frame %u dt %.9g clock %s fps %.1f rate %s seconds %.9g "
                     "gamma %.9g\n",
                     info.logicalW, info.logicalH, dbl(info.dpi), info.theme, static_cast<unsigned>(info.frame),
                     dbl(info.dt), clockName(info), dbl(info.fps), info.fullRate ? "full" : "idle", dbl(info.seconds),
                     dbl(info.textGamma)));

        put(fprintfC(f, "glyphs missing %u", static_cast<unsigned>(missingGlyphs)));
        for (const uint32_t cp : missingFirst)
            if (cp != 0)
                put(fprintfC(f, " U+%04X", static_cast<unsigned>(cp)));
        put(fprintfC(f, "\n"));

        if (missingImages > 0)                           // v0.20.0: only a frame that missed a picture has it
            put(fprintfC(f, "images missing %u\n", static_cast<unsigned>(missingImages)));
        if (rejected > 0)                                // v0.29.0: only a frame that refused a call has it
            put(fprintfC(f, "rejected %u\n", static_cast<unsigned>(rejected)));

        if (info.overflows > 0)
            put(fprintfC(f, "overflow %u\n", static_cast<unsigned>(info.overflows)));

        for (const AxisRec& a : axes)
        {
            put(fprintfC(f, "axis %s", tagText(a.tag).c_str()));
            ok = ok && writeAxis(f, "x", a.hasX, a.x) && writeAxis(f, "y", a.hasY, a.y);
            put(fprintfC(f, "\n"));
        }

        // In drawing order (canvas/Expand.h drawSteps): runs of "p" lines, with each shader draw (v0.19.0) and image
        // draw (v0.20.0) at its place between them. Without either, every "p" line in order, as before.
        std::vector<DrawStep> steps;
        drawSteps(*this, steps);
        for (const DrawStep& step : steps)
        {
            if (step.kind == DrawStep::Kind::shader)
            {
                ok = ok && writeShader(f, shaders[step.first]);
                continue;
            }
            if (step.kind == DrawStep::Kind::image)
            {
                ok = ok && writeImage(f, images[step.first]);
                continue;
            }
            if (step.kind == DrawStep::Kind::gradient)
            {
                ok = ok && writeGradient(f, gradients[step.first]);   // v0.29.0
                continue;
            }
            if (step.kind == DrawStep::Kind::text)
            {
                for (uint32_t k = step.first; k < step.first + step.count; ++k)
                    ok = ok && writeRun(f, textRuns[k], runGlyphs);   // v0.29.0
                continue;
            }
            for (std::size_t i = step.first; i < static_cast<std::size_t>(step.first) + step.count; ++i)
            {
                const Prim& p = prims[i];
                put(fprintfC(f,
                             "p %.9g %.9g %.9g %.9g  c0 %08x c1 %08x  d0 %.9g %.9g %.9g %.9g  e0 %.9g %.9g  "
                             "d1 %.9g %.9g %.9g %.9g  d2 %.9g %.9g %.9g %.9g",
                             dbl(p.x0), dbl(p.y0), dbl(p.x1), dbl(p.y1), static_cast<unsigned>(p.c0),
                             static_cast<unsigned>(p.c1), dbl(p.d0[0]), dbl(p.d0[1]), dbl(p.d0[2]), dbl(p.d0[3]),
                             dbl(p.e0[0]), dbl(p.e0[1]), dbl(p.d1[0]), dbl(p.d1[1]), dbl(p.d1[2]), dbl(p.d1[3]),
                             dbl(p.d2[0]), dbl(p.d2[1]), dbl(p.d2[2]), dbl(p.d2[3])));
                if (p.tag != tags::none)
                    put(fprintfC(f, "  t %s", tagText(p.tag).c_str()));
                put(fprintfC(f, "\n"));
                if (!ok)
                    return false;
            }
        }
        return ok && std::fflush(f) == 0 && std::ferror(f) == 0;
    }

    // ---- parser -----------------------------------------------------------------------------------------------------

    namespace
    {
        bool isSpace(char c) noexcept { return c == ' ' || c == '\t'; }

        // The whitespace-separated tokens of one line.
        void tokenize(std::string_view line, std::vector<std::string_view>& out)
        {
            out.clear();
            size_t i = 0;
            while (i < line.size())
            {
                while (i < line.size() && isSpace(line[i]))
                    ++i;
                const size_t b = i;
                while (i < line.size() && !isSpace(line[i]))
                    ++i;
                if (i > b)
                    out.push_back(line.substr(b, i - b));
            }
        }

        // A token as a float, the whole token, in the C locale (strtof's grammar: "nan", "inf" and hex floats too).
        bool toFloat(std::string_view t, float& v)
        {
            char buf[64];
            if (t.empty() || t.size() >= sizeof buf || isSpace(t.front()))
                return false;
            std::memcpy(buf, t.data(), t.size());
            buf[t.size()] = 0;
            char* end = nullptr;
            v = strtofC(buf, &end);
            return end == buf + t.size();
        }

        // An unsigned decimal of at most `maxDigits` digits (no sign, no spaces).
        bool toUnsigned(std::string_view t, uint64_t& v, size_t maxDigits = 10)
        {
            if (t.empty() || t.size() > maxDigits)
                return false;
            v = 0;
            for (const char c : t)
            {
                if (c < '0' || c > '9')
                    return false;
                v = v * 10u + static_cast<uint64_t>(c - '0');
            }
            return true;
        }

        bool toInt(std::string_view t, int& v)
        {
            bool neg = false;
            if (!t.empty() && t.front() == '-')
            {
                neg = true;
                t.remove_prefix(1);
            }
            uint64_t u = 0;
            if (!toUnsigned(t, u, 10) || u > 2147483647u)
                return false;
            v = neg ? -static_cast<int>(u) : static_cast<int>(u);
            return true;
        }

        bool toU32(std::string_view t, uint32_t& v)
        {
            uint64_t u = 0;
            if (!toUnsigned(t, u, 10) || u > 0xFFFFFFFFu)
                return false;
            v = static_cast<uint32_t>(u);
            return true;
        }

        // 1..maxDigits hex digits, nothing else.
        bool toHex(std::string_view t, uint32_t& v, size_t maxDigits)
        {
            if (t.empty() || t.size() > maxDigits)
                return false;
            v = 0;
            for (const char c : t)
            {
                uint32_t n = 0;
                if (c >= '0' && c <= '9')      n = static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') n = static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') n = static_cast<uint32_t>(c - 'A' + 10);
                else return false;
                v = (v << 4) | n;
            }
            return true;
        }

        // A logical size: v2 writes "%d", HR's v1 "%g" of a float holding an integer.
        bool toSize(std::string_view t, int& v)
        {
            float f = 0.0f;
            if (!toFloat(t, f) || !(f >= 0.0f) || !(f <= 1.0e6f) || std::floor(f) < f)
                return false;
            v = static_cast<int>(f);
            return true;
        }

        // "NAME" or a decimal number. An unknown well-formed name is tag 0 (see the file comment).
        bool toTag(std::string_view t, Tag& tag)
        {
            if (!t.empty() && t.front() >= '0' && t.front() <= '9')
            {
                uint64_t u = 0;
                if (!toUnsigned(t, u, 5) || u > 0xFFFFu)
                    return false;
                tag = static_cast<Tag>(u);
                return true;
            }
            if (!validTagName(t))
                return false;
            const std::string name(t);
            tag = tagFromName(name.c_str());
            return true;
        }

        bool parseView(const std::vector<std::string_view>& tk, FrameInfo& info)
        {
            if (tk.size() < 3 || !toSize(tk[1], info.logicalW) || !toSize(tk[2], info.logicalH))
                return false;
            bool haveDpi = false;
            uint32_t seen = 0;                           // one bit per key: each at most once
            for (size_t i = 3; i < tk.size(); i += 2)
            {
                if (i + 1 >= tk.size())
                    return false;
                const std::string_view k = tk[i], v = tk[i + 1];
                const auto once = [&seen](uint32_t bit)
                {
                    const bool firstTime = (seen & bit) == 0;
                    seen |= bit;
                    return firstTime;
                };
                if (k == "dpi")
                {
                    if (!once(1u << 0) || !toFloat(v, info.dpi))
                        return false;
                    haveDpi = true;
                }
                else if (k == "theme")   { if (!once(1u << 1) || !toInt(v, info.theme)) return false; }
                else if (k == "frame")   { if (!once(1u << 2) || !toU32(v, info.frame)) return false; }
                else if (k == "dt")      { if (!once(1u << 3) || !toFloat(v, info.dt)) return false; }
                else if (k == "fps")     { if (!once(1u << 4) || !toFloat(v, info.fps)) return false; }
                else if (k == "seconds") { if (!once(1u << 5) || !toFloat(v, info.seconds)) return false; }
                else if (k == "gamma")   { if (!once(1u << 6) || !toFloat(v, info.textGamma)) return false; }
                else if (k == "clock")
                {
                    if (!once(1u << 7))
                        return false;
                    if (v == "fixed")            { info.fixedClock = true;  info.displayLinked = false; }
                    else if (v == "displaylink") { info.fixedClock = false; info.displayLinked = true; }
                    else if (v == "timer")       { info.fixedClock = false; info.displayLinked = false; }
                    else return false;
                }
                else if (k == "rate")
                {
                    if (!once(1u << 8))
                        return false;
                    if (v == "full")      info.fullRate = true;
                    else if (v == "idle") info.fullRate = false;
                    else return false;
                }
                else
                    return false;
            }
            return haveDpi;
        }

        bool parseAxisPart(const std::vector<std::string_view>& tk, size_t& i, std::string_view name, bool& has,
                           AxisMap& m)
        {
            if (i >= tk.size() || tk[i] != name)
                return false;
            ++i;
            if (i < tk.size() && tk[i] == "-")
            {
                has = false;
                m = AxisMap{};
                ++i;
                return true;
            }
            if (i + 5 > tk.size() || !toFloat(tk[i], m.px0) || !toFloat(tk[i + 1], m.px1) || !toFloat(tk[i + 2], m.v0)
                || !toFloat(tk[i + 3], m.v1))
                return false;
            if (tk[i + 4] == "log")      m.log = true;
            else if (tk[i + 4] == "lin") m.log = false;
            else return false;
            has = true;
            i += 5;
            return true;
        }

        bool parseAxis(const std::vector<std::string_view>& tk, AxisRec& a)
        {
            if (tk.size() < 2 || !toTag(tk[1], a.tag))
                return false;
            size_t i = 2;
            return parseAxisPart(tk, i, "x", a.hasX, a.x) && parseAxisPart(tk, i, "y", a.hasY, a.y) && i == tk.size();
        }

        bool parsePrim(const std::vector<std::string_view>& tk, Prim& p)
        {
            // p x0 y0 x1 y1 c0 H c1 H d0 a b c d e0 a b d1 a b c d d2 a b c d [t NAME]: 27 or 29 tokens.
            if (tk.size() != 27 && tk.size() != 29)
                return false;
            p = Prim{};
            const auto floats = [&tk](size_t at, float* v, int n)
            {
                for (int k = 0; k < n; ++k)
                    if (!toFloat(tk[at + static_cast<size_t>(k)], v[k]))
                        return false;
                return true;
            };
            float xy[4] = {};
            if (!floats(1, xy, 4) || tk[5] != "c0" || !toHex(tk[6], p.c0, 8) || tk[7] != "c1" || !toHex(tk[8], p.c1, 8)
                || tk[9] != "d0" || !floats(10, p.d0, 4) || tk[14] != "e0" || !floats(15, p.e0, 2) || tk[17] != "d1"
                || !floats(18, p.d1, 4) || tk[22] != "d2" || !floats(23, p.d2, 4))
                return false;
            p.x0 = xy[0];
            p.y0 = xy[1];
            p.x1 = xy[2];
            p.y1 = xy[3];
            if (tk.size() == 29 && (tk[27] != "t" || !toTag(tk[28], p.tag)))
                return false;
            return true;
        }

        // v0.19.0: shader ID at N  rect X Y W H  clip (X Y W H | -)  params P0..P15  live (0|1)  [t NAME]
        bool parseShader(const std::vector<std::string_view>& tk, ShaderDraw& s)
        {
            s = ShaderDraw{};
            size_t i = 0;
            const auto word = [&tk, &i](std::string_view w) { return i < tk.size() && tk[i++] == w; };
            const auto floats = [&tk, &i](float* v, int n)
            {
                for (int k = 0; k < n; ++k)
                    if (i >= tk.size() || !toFloat(tk[i++], v[k]))
                        return false;
                return true;
            };
            const auto u32 = [&tk, &i](uint32_t& v) { return i < tk.size() && toU32(tk[i++], v); };
            float r[4] = {};
            if (!word("shader") || !u32(s.id) || !word("at") || !u32(s.at) || !word("rect") || !floats(r, 4)
                || !word("clip"))
                return false;
            s.rect = { r[0], r[1], r[2], r[3] };
            if (i < tk.size() && tk[i] == "-")
                ++i;
            else
            {
                float c[4] = {};
                if (!floats(c, 4))
                    return false;
                s.clip = { c[0], c[1], c[2], c[3] };
                s.clipped = true;
            }
            if (!word("params") || !floats(s.params, ShaderDraw::kMaxParams) || !word("live") || i >= tk.size())
                return false;
            if (tk[i] == "1")
                s.live = true;
            else if (tk[i] != "0")
                return false;
            ++i;
            if (i < tk.size() && (!word("t") || i >= tk.size() || !toTag(tk[i++], s.tag)))
                return false;
            return i == tk.size();
        }

        // v0.20.0: image ID at N shader S  dst X Y W H  uv U V W H  radius R  opacity O  clip (X Y W H | -)
        //          live (0|1)  [t NAME]
        // What Canvas::image never records is refused: a dst or uv that is not finite or not > 0 wide and high, a uv
        // outside 0..1 (to rounding), a radius below 0 and an opacity outside 0..1.
        bool parseImage(const std::vector<std::string_view>& tk, ImageDraw& m)
        {
            m = ImageDraw{};
            size_t i = 0;
            const auto word = [&tk, &i](std::string_view w) { return i < tk.size() && tk[i++] == w; };
            const auto floats = [&tk, &i](float* v, int n)
            {
                for (int k = 0; k < n; ++k)
                    if (i >= tk.size() || !toFloat(tk[i++], v[k]) || !std::isfinite(v[k]))
                        return false;
                return true;
            };
            const auto u32 = [&tk, &i](uint32_t& v) { return i < tk.size() && toU32(tk[i++], v); };
            float d[4] = {}, u[4] = {};
            if (!word("image") || !u32(m.id) || !word("at") || !u32(m.at) || !word("shader") || !u32(m.shaderAt)
                || !word("dst") || !floats(d, 4) || !word("uv") || !floats(u, 4) || !word("radius")
                || !floats(&m.radius, 1) || !word("opacity") || !floats(&m.opacity, 1) || !word("clip"))
                return false;
            m.dst = { d[0], d[1], d[2], d[3] };
            m.uv = { u[0], u[1], u[2], u[3] };
            // Canvas stores uv as x and w = right - x of edges clamped to 0..1, so x + w may round past 1 by an ulp.
            constexpr float kRounding = 1.0e-6f;
            const bool uvInside = u[0] >= 0.0f && u[1] >= 0.0f && u[0] + u[2] <= 1.0f + kRounding
                                  && u[1] + u[3] <= 1.0f + kRounding;
            if (m.dst.isEmpty() || m.uv.isEmpty() || !uvInside || m.radius < 0.0f || m.opacity < 0.0f
                || m.opacity > 1.0f)
                return false;
            if (i < tk.size() && tk[i] == "-")
                ++i;
            else
            {
                float c[4] = {};
                if (!floats(c, 4))
                    return false;
                m.clip = { c[0], c[1], c[2], c[3] };
                m.clipped = true;
            }
            if (!word("live") || i >= tk.size())
                return false;
            if (tk[i] == "1")
                m.live = true;
            else if (tk[i] != "0")
                return false;
            ++i;
            if (i < tk.size() && (!word("t") || i >= tk.size() || !toTag(tk[i++], m.tag)))
                return false;
            return i == tk.size();
        }

        // v0.29.0: the "gradient" line (the file comment has its grammar).
        bool parseGradient(const std::vector<std::string_view>& tk, GradientDraw& d)
        {
            d = GradientDraw{};
            size_t i = 0;
            const auto word = [&tk, &i](std::string_view w) { return i < tk.size() && tk[i++] == w; };
            const auto floats = [&tk, &i](float* v, int n)
            {
                for (int k = 0; k < n; ++k)
                    if (i >= tk.size() || !toFloat(tk[i++], v[k]) || !std::isfinite(v[k]))
                        return false;
                return true;
            };
            const auto u32 = [&tk, &i](uint32_t& v) { return i < tk.size() && toU32(tk[i++], v); };
            const auto named = [&tk, &i](const char* const* names, int count, int& out)
            {
                if (i >= tk.size())
                    return false;
                for (int k = 0; k < count; ++k)
                    if (tk[i] == names[k])
                    {
                        out = k;
                        ++i;
                        return true;
                    }
                return false;
            };
            Gradient& g = d.gradient;
            float r[4] = {}, centre[2] = {}, radius[2] = {};
            int kind = 0, spread = 0;
            uint32_t count = 0;
            if (!word("gradient") || !word("at") || !u32(d.at) || !word("shader") || !u32(d.shaderAt)
                || !word("image") || !u32(d.imageAt) || !word("rect") || !floats(r, 4) || !word("radii")
                || !floats(d.radii, 4) || !word("opacity") || !floats(&d.opacity, 1)
                || !named(kKindNames, 5, kind) || kind == 0 || !named(kSpreadNames, 3, spread) || !word("angle")
                || !floats(&g.angle, 1) || !word("centre") || !floats(centre, 2) || !word("radius")
                || !floats(radius, 2) || !word("stops") || !u32(count) || count == 0
                || count > static_cast<uint32_t>(Gradient::kMaxStops))
                return false;
            d.rect = { r[0], r[1], r[2], r[3] };
            g.kind = static_cast<Gradient::Kind>(kind);
            g.spread = static_cast<Gradient::Spread>(spread);
            g.cx = centre[0];
            g.cy = centre[1];
            g.rx = radius[0];
            g.ry = radius[1];
            g.count = static_cast<uint8_t>(count);
            for (uint32_t k = 0; k < count; ++k)
            {
                Gradient::Stop& st = g.stops[k];
                uint32_t rgba = 0;
                if (!floats(&st.at, 1) || i >= tk.size() || tk[i].size() != 8 || !toHex(tk[i++], rgba, 8)
                    || st.at < 0.0f || st.at > 1.0f || (k > 0 && st.at < g.stops[k - 1].at))
                    return false;
                st.col = Col{ static_cast<uint8_t>(rgba >> 24), static_cast<uint8_t>(rgba >> 16),
                              static_cast<uint8_t>(rgba >> 8), static_cast<uint8_t>(rgba) };
            }
            // What Canvas::gradient records (CanvasPaint.cpp): corner radii within half the shorter side (the same
            // float arithmetic), a radial or diamond radius of at least 1/1024 of the box, repeat/reflect only when the
            // stops span at least 1e-6, an opacity in 0..1.
            constexpr float kLeastRadius = 1.0f / 1024.0f;
            const float most = std::min(d.rect.w, d.rect.h) * 0.5f;
            const bool round = g.kind == Gradient::Kind::radial || g.kind == Gradient::Kind::diamond;
            if (d.rect.isEmpty() || d.opacity < 0.0f || d.opacity > 1.0f || !word("clip"))
                return false;
            for (const float radiusAt : d.radii)
                if (radiusAt < 0.0f || radiusAt > most)
                    return false;
            if (round && (g.rx < kLeastRadius || g.ry < kLeastRadius))
                return false;
            if (g.spread != Gradient::Spread::pad && g.stops[count - 1].at - g.stops[0].at < 1.0e-6f)
                return false;
            if (i < tk.size() && tk[i] == "-")
                ++i;
            else
            {
                // A clip the draw overlaps, as Canvas::clipFor records one (anything else draws nothing and is not
                // recorded).
                float c[4] = {};
                if (!floats(c, 4))
                    return false;
                d.clip = { c[0], c[1], c[2], c[3] };
                d.clipped = true;
                const float x0 = std::max(d.rect.x, d.clip.x), y0 = std::max(d.rect.y, d.clip.y);
                const float x1 = std::min(d.rect.right(), d.clip.right());
                const float y1 = std::min(d.rect.bottom(), d.clip.bottom());
                if (d.clip.isEmpty() || !(x1 > x0) || !(y1 > y0))
                    return false;
            }
            if (!word("live") || i >= tk.size())
                return false;
            if (tk[i] == "1")
                d.live = true;
            else if (tk[i] != "0")
                return false;
            ++i;
            if (i < tk.size() && (!word("t") || i >= tk.size() || !toTag(tk[i++], d.tag)))
                return false;
            return i == tk.size();
        }

        // v0.29.0: the "text" line (the file comment has its grammar); its glyph count in `count`.
        bool parseRun(const std::vector<std::string_view>& tk, TextRun& r, uint32_t& count)
        {
            r = TextRun{};
            size_t i = 0;
            const auto word = [&tk, &i](std::string_view w) { return i < tk.size() && tk[i++] == w; };
            const auto floats = [&tk, &i](float* v, int n)
            {
                for (int k = 0; k < n; ++k)
                    if (i >= tk.size() || !toFloat(tk[i++], v[k]) || !std::isfinite(v[k]))
                        return false;
                return true;
            };
            const auto u32 = [&tk, &i](uint32_t& v) { return i < tk.size() && toU32(tk[i++], v); };
            uint32_t font = 0;
            if (!word("text") || !word("at") || !u32(r.at) || !word("shader") || !u32(r.shaderAt) || !word("image")
                || !u32(r.imageAt) || !word("gradient") || !u32(r.gradientAt) || !word("font") || !u32(font)
                || font == 0 || font > 0xFFFFu || !word("colour") || i >= tk.size() || tk[i].size() != 8
                || !toHex(tk[i++], r.colour, 8) || !word("weight") || !floats(&r.weight, 1) || !word("aa")
                || !floats(&r.aa, 1) || !word("gamma") || !floats(&r.gamma, 1) || !word("atlas") || !u32(r.atlas)
                || !word("glyphs") || !u32(count) || count == 0 || !word("clip"))
                return false;
            r.font = static_cast<uint16_t>(font);
            if (i < tk.size() && tk[i] == "-")
                ++i;
            else
            {
                float c[4] = {};
                if (!floats(c, 4))
                    return false;
                r.clip = { c[0], c[1], c[2], c[3] };
                r.clipped = true;
            }
            if (!word("live") || i >= tk.size())
                return false;
            if (tk[i] == "1")
                r.live = true;
            else if (tk[i] != "0")
                return false;
            ++i;
            if (i < tk.size() && (!word("t") || i >= tk.size() || !toTag(tk[i++], r.tag)))
                return false;
            return i == tk.size();
        }

        // v0.29.0: one "tg" line.
        bool parseRunGlyph(const std::vector<std::string_view>& tk, RunGlyph& g)
        {
            g = RunGlyph{};
            float v[8] = {};
            uint32_t font = 0;
            if (tk.size() != 14 || tk[0] != "tg" || tk[5] != "uv" || tk[10] != "font" || tk[12] != "glyph"
                || !toU32(tk[11], font) || font == 0 || font > 0xFFFFu || !toU32(tk[13], g.glyph))
                return false;
            for (int k = 0; k < 8; ++k)
                if (!toFloat(tk[static_cast<size_t>(k < 4 ? 1 + k : 2 + k)], v[k]) || !std::isfinite(v[k]))
                    return false;
            g.x0 = v[0];
            g.y0 = v[1];
            g.x1 = v[2];
            g.y1 = v[3];
            g.u0 = v[4];
            g.v0 = v[5];
            g.u1 = v[6];
            g.v1 = v[7];
            g.font = static_cast<uint16_t>(font);
            return true;
        }

        bool parseGlyphs(const std::vector<std::string_view>& tk, PrimList& out)
        {
            if (tk.size() < 3 || tk.size() > 3 + std::size(out.missingFirst) || tk[1] != "missing"
                || !toU32(tk[2], out.missingGlyphs))
                return false;
            for (size_t i = 3; i < tk.size(); ++i)
            {
                const std::string_view u = tk[i];
                uint32_t cp = 0;
                // v0.29.0: up to U+1FFFFF, what Canvas has always recorded for a 4-byte sequence beyond Unicode
                // (text::decodeUtf8 returns its 21 bits); the writer is frozen, so the reader takes what it writes.
                if (u.size() < 6 || u.substr(0, 2) != "U+" || !toHex(u.substr(2), cp, 6) || cp == 0 || cp > 0x1FFFFFu)
                    return false;
                out.missingFirst[i - 3] = cp;
            }
            return true;
        }

        bool parseLines(std::string_view text, PrimList& out)
        {
            enum : uint32_t { kClear = 1u << 0, kView = 1u << 1, kGlyphs = 1u << 2, kOverflow = 1u << 3,
                              kImages = 1u << 4, kRejected = 1u << 5 };
            uint32_t seen = 0;
            bool v2 = false, first = true;
            uint32_t runGlyphsLeft = 0;                  // v0.29.0: "tg" lines the last "text" line still expects
            std::vector<std::string_view> tk;
            tk.reserve(32);

            size_t pos = 0;
            while (pos <= text.size())
            {
                size_t nl = text.find('\n', pos);
                if (nl == std::string_view::npos)
                    nl = text.size();
                std::string_view line = text.substr(pos, nl - pos);
                pos = nl + 1;
                if (!line.empty() && line.back() == '\r')
                    line.remove_suffix(1);
                tokenize(line, tk);
                if (tk.empty())
                    continue;

                const std::string_view k = tk[0];
                if (runGlyphsLeft > 0 || k == "tg")
                {
                    // v0.29.0: a text run's glyphs, right after its "text" line and nowhere else.
                    RunGlyph g;
                    if (runGlyphsLeft == 0 || !parseRunGlyph(tk, g))
                        return false;
                    out.runGlyphs.push_back(g);
                    if (--runGlyphsLeft == 0)
                    {
                        // The union of the run's quads, as Canvas computes it.
                        TextRun& r = out.textRuns.back();
                        const RunGlyph& g0 = out.runGlyphs[r.first];
                        float x0 = g0.x0, y0 = g0.y0, x1 = g0.x1, y1 = g0.y1;
                        for (std::size_t q = r.first + 1u; q < out.runGlyphs.size(); ++q)
                        {
                            x0 = std::min(x0, out.runGlyphs[q].x0);
                            y0 = std::min(y0, out.runGlyphs[q].y0);
                            x1 = std::max(x1, out.runGlyphs[q].x1);
                            y1 = std::max(y1, out.runGlyphs[q].y1);
                        }
                        r.bounds = { x0, y0, x1 - x0, y1 - y0 };
                    }
                    continue;
                }
                if (first)
                {
                    first = false;
                    if (k == "funkgui-dump")
                    {
                        if (tk.size() != 2 || tk[1] != "2")
                            return false;                // another version
                        v2 = true;
                        continue;
                    }
                }
                if (k == "p")
                {
                    Prim p;
                    if (!parsePrim(tk, p))
                        return false;
                    out.prims.push_back(p);
                }
                else if (k == "clear")
                {
                    uint32_t rgb = 0;
                    if ((seen & kClear) != 0 || tk.size() != 2 || tk[1].size() != 6 || !toHex(tk[1], rgb, 6))
                        return false;
                    seen |= kClear;
                    out.info.clear = Col{ static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>((rgb >> 8) & 0xFFu),
                                          static_cast<uint8_t>(rgb & 0xFFu), 255 };
                }
                else if (k == "view")
                {
                    if ((seen & kView) != 0 || !parseView(tk, out.info))
                        return false;
                    seen |= kView;
                }
                else if (v2 && k == "glyphs")
                {
                    if ((seen & kGlyphs) != 0 || !parseGlyphs(tk, out))
                        return false;
                    seen |= kGlyphs;
                }
                else if (v2 && k == "overflow")
                {
                    if ((seen & kOverflow) != 0 || tk.size() != 2 || !toU32(tk[1], out.info.overflows))
                        return false;
                    seen |= kOverflow;
                }
                else if (v2 && k == "axis")
                {
                    AxisRec a;
                    if (!parseAxis(tk, a))
                        return false;
                    out.axes.push_back(a);
                }
                else if (v2 && k == "shader")
                {
                    ShaderDraw s;
                    if (!parseShader(tk, s) || s.at != out.prims.size())
                        return false;
                    out.shaders.push_back(s);
                }
                else if (v2 && k == "image")
                {
                    ImageDraw m;
                    if (!parseImage(tk, m) || m.at != out.prims.size() || m.shaderAt != out.shaders.size())
                        return false;
                    out.images.push_back(m);
                }
                else if (v2 && k == "gradient")
                {
                    GradientDraw d;
                    if (!parseGradient(tk, d) || d.at != out.prims.size() || d.shaderAt != out.shaders.size()
                        || d.imageAt != out.images.size())
                        return false;
                    out.gradients.push_back(d);
                }
                else if (v2 && k == "text")
                {
                    TextRun r;
                    uint32_t count = 0;
                    if (!parseRun(tk, r, count) || r.at != out.prims.size() || r.shaderAt != out.shaders.size()
                        || r.imageAt != out.images.size() || r.gradientAt != out.gradients.size()
                        || count > (1u << 24))
                        return false;
                    r.first = static_cast<uint32_t>(out.runGlyphs.size());
                    r.count = count;
                    out.textRuns.push_back(r);
                    runGlyphsLeft = count;
                }
                else if (v2 && k == "images")
                {
                    // "images missing N", N > 0 (a frame that missed none has no such line)
                    if ((seen & kImages) != 0 || tk.size() != 3 || tk[1] != "missing"
                        || !toU32(tk[2], out.missingImages) || out.missingImages == 0)
                        return false;
                    seen |= kImages;
                }
                else if (v2 && k == "rejected")
                {
                    // v0.29.0: "rejected N", N > 0 (a frame that refused no call has no such line)
                    if ((seen & kRejected) != 0 || tk.size() != 2 || !toU32(tk[1], out.rejected) || out.rejected == 0)
                        return false;
                    seen |= kRejected;
                }
                else
                    return false;
            }
            return runGlyphsLeft == 0 && (seen & kClear) != 0 && (seen & kView) != 0;
        }
    }

    bool PrimList::parseText(std::string_view text, PrimList& out)
    {
        out.clear();
        if (parseLines(text, out))
            return true;
        out.clear();
        return false;
    }
}

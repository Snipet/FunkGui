// The one translation unit that compiles nanosvg (third_party/nanosvg, unmodified; third_party/README.md), and
// SvgDocument (media/Svg.h) over it.
//
// Collision-proof: NANOSVG_CPLUSPLUS and NANOSVGRAST_CPLUSPLUS drop nanosvg's extern "C" blocks, and the whole
// implementation is included inside an unnamed namespace, so every one of its functions, types and globals (its named
// colour table is not static upstream) has internal linkage: another copy of nanosvg in the process or in the
// consumer's target never meets this one. The C headers nanosvg includes are included first, at global scope, so that
// their include guards keep them out of the namespace. Its warnings are silenced around the include only.

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Svg.h>

#include "Detail.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define NANOSVG_CPLUSPLUS
#define NANOSVGRAST_CPLUSPLUS
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION

#if defined(__clang__)
  #pragma clang diagnostic push
  #pragma clang diagnostic ignored "-Wunknown-warning-option"
  #pragma clang diagnostic ignored "-Wunused-function"
  #pragma clang diagnostic ignored "-Wunused-parameter"
  #pragma clang diagnostic ignored "-Wunused-variable"
  #pragma clang diagnostic ignored "-Wunused-but-set-variable"
  #pragma clang diagnostic ignored "-Wsign-compare"
  #pragma clang diagnostic ignored "-Wshadow"
  #pragma clang diagnostic ignored "-Wmissing-field-initializers"
  #pragma clang diagnostic ignored "-Wimplicit-fallthrough"
  #pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wunused-variable"
  #pragma GCC diagnostic ignored "-Wunused-but-set-variable"
  #pragma GCC diagnostic ignored "-Wsign-compare"
  #pragma GCC diagnostic ignored "-Wshadow"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
  #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
  #pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
  #pragma warning(push, 0)
#endif

namespace
{
#include "../../third_party/nanosvg/nanosvg.h"
#include "../../third_party/nanosvg/nanosvgrast.h"
}

#if defined(__clang__)
  #pragma clang diagnostic pop
#elif defined(__GNUC__)
  #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
  #pragma warning(pop)
#endif

namespace funkgui::media
{
    using detail::setWhy;

    namespace
    {
        constexpr float kMinSize = 1e-4f, kMaxSize = 1e6f;  // the intrinsic size's bounds, CSS px
        constexpr float kMaxPixelCoord = 1e6f;               // a shape beyond this, once scaled, is left out
        constexpr float kMaxGradientXform = 1e12f;
        constexpr double kMaxDashes = 10000.0;

        bool finite(float v) noexcept { return std::isfinite(v); }

        unsigned int rgbOf(unsigned int c) noexcept { return c & 0x00ffffffu; }

        // The colour stored for currentColor while parsing: one of these that the text does not hold already.
        constexpr const char* kSentinels[] = { "#fe01fd", "#fd02fe", "#01fe02", "#02fd01", "#fc03fb" };

        unsigned int parseHex(const char* hex) noexcept     // "#rrggbb" as nanosvg stores it: r | g << 8 | b << 16
        {
            const unsigned long v = std::strtoul(hex + 1, nullptr, 16);
            return static_cast<unsigned int>(((v >> 16) & 0xff) | (v & 0xff00) | ((v & 0xff) << 16));
        }

        std::string lower(std::string_view s)
        {
            std::string r(s);
            for (char& c : r)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return r;
        }

        // A paint's colour slot (a solid paint's colour or a gradient stop's) with the colour as parsed.
        struct Slot
        {
            unsigned int* at;
            unsigned int  parsed;
        };

        // ---- The rasterisation budget (media/Svg.h kMaxSvgWork) --------------------------------------------------
        // nanosvg rasterises shape by shape, its fill and its stroke each a pass: the pass flattens every cubic into
        // edges (halving it until it is flat to 0.5 px, at most 1024 pieces; a stroke adds both sides and each corner's
        // join, a round one ncap pieces, and each open end's cap), sorts them, then walks every row of the raster in
        // 5 sub-scanlines: it steps every active edge, inserts each new edge by a linear walk of the x-sorted active
        // list, and clears and blends a row of the raster. The estimate, in edge steps, at the largest raster the
        // document can be asked for (its longer side images::kMaxSide px):
        //   per pass: rows * (2 + width / 512)                  the rows (each a memset and 5 empty sub-scanlines)
        //           + 5 * rows / kBands * sum_b A_b              stepping: A_b the edges active in band b of kBands
        //           + sum_b new_b * A_b                          inserting: new_b the edges that start in band b
        //           + 16 * edges                                 flattening, sorting
        // with A_b counted from each cubic's vertical extent (its control points, a stroke's half width added): 2 for
        // a fill, 4 for a stroke (both sides); the counts are upper bounds (curves are estimated high). Measured on a
        // 4-core Linux container under load 12, documents just under 2^27: 0.5 to 0.65 s of CPU for one 4096-px raster
        // (thousands of shapes; a fan of crossing edges), 0.2 to 0.3 s for curve-heavy and round-joined wide strokes,
        // of which about 0.1 s is any 4096 x 4096 raster's own clearing and conversion.
        constexpr int    kBands = 64;
        constexpr double kSubsamples = 5.0;                 // nanosvgrast.h NSVG__SUBSAMPLES
        constexpr double kTessTol = 0.25;                   // nanosvgrast.h r->tessTol
        constexpr double kMaxFlatten = 1024.0;              // nanosvgrast.h: no subdivision past level 10

        // How many edges nanosvg flattens one cubic into at `scale` px per unit: it splits in halves until the control
        // points lie within 0.5 px of the chord, each split dividing that distance by about 4.
        double flattenCount(const float* p, double scale) noexcept
        {
            const double dx = static_cast<double>(p[6]) - p[0], dy = static_cast<double>(p[7]) - p[1];
            const double chord = std::hypot(dx, dy);
            double dev = 0.0;
            if (chord > 1e-9)
                dev = (std::fabs((p[2] - static_cast<double>(p[6])) * dy - (p[3] - static_cast<double>(p[7])) * dx)
                       + std::fabs((p[4] - static_cast<double>(p[6])) * dy - (p[5] - static_cast<double>(p[7])) * dx))
                      / chord;
            else
                dev = std::hypot(static_cast<double>(p[2]) - p[0], static_cast<double>(p[3]) - p[1])
                      + std::hypot(static_cast<double>(p[4]) - p[0], static_cast<double>(p[5]) - p[1]);
            dev *= scale;
            double n = 1.0;
            while (dev >= 0.5 && n < kMaxFlatten)
            {
                dev *= 0.25;
                n *= 2.0;
            }
            return n;
        }

        // nanosvgrast.h nsvg__curveDivs(lineWidth / 2, pi, tessTol): the pieces of a round join or cap.
        double roundDivs(double halfWidthPx) noexcept
        {
            if (!(halfWidthPx > 0.0))
                return 2.0;
            const double da = std::acos(halfWidthPx / (halfWidthPx + kTessTol)) * 2.0;
            const double divs = da > 0.0 ? std::ceil(3.14159265358979323846 / da) : 1e9;
            return std::max(2.0, divs);
        }
    }

    struct SvgDocument::Impl
    {
        NSVGimage*      image = nullptr;
        NSVGrasterizer* rast = nullptr;
        float w = 0.0f, h = 0.0f;
        double work = 0.0;                           // the rasterisation estimate (kMaxSvgWork)
        bool  current = false;                       // the text names currentColor
        unsigned int sentinel = 0;                   // what currentColor was parsed as (rgb)
        std::vector<Slot> slots;
        std::mutex mutex;

        ~Impl()
        {
            if (rast != nullptr)
                nsvgDeleteRasterizer(rast);
            if (image != nullptr)
                nsvgDelete(image);
        }
    };

    namespace
    {
        // Makes the parsed image safe to rasterise at any scale (media/Svg.h parse()).
        void sanitise(SvgDocument::Impl& d)
        {
            for (NSVGshape* s = d.image->shapes; s != nullptr; s = s->next)
            {
                bool ok = finite(s->opacity) && finite(s->bounds[0]) && finite(s->bounds[1]) && finite(s->bounds[2])
                          && finite(s->bounds[3]);
                double perimeter = 0.0;
                for (NSVGpath* p = s->paths; p != nullptr && ok; p = p->next)
                {
                    for (int i = 0; i < p->npts * 2; ++i)
                        if (!finite(p->pts[i]))
                        {
                            ok = false;
                            break;
                        }
                    for (int i = 1; ok && i < p->npts; ++i)
                        perimeter += std::hypot(static_cast<double>(p->pts[i * 2]) - p->pts[i * 2 - 2],
                                                static_cast<double>(p->pts[i * 2 + 1]) - p->pts[i * 2 - 1]);
                }
                if (!ok)
                {
                    s->flags = static_cast<unsigned char>(s->flags & ~NSVG_FLAGS_VISIBLE);
                    continue;
                }
                if (!finite(s->strokeWidth) || s->strokeWidth < 0.0f)
                    s->strokeWidth = 0.0f;
                {
                    // A stroke whose half width is the diagonal of the box holding the canvas and the shape covers
                    // every canvas pixel from any of its points: wider draws the same pixels, with more join pieces.
                    const double ux0 = std::min(0.0, static_cast<double>(s->bounds[0]));
                    const double uy0 = std::min(0.0, static_cast<double>(s->bounds[1]));
                    const double ux1 = std::max(static_cast<double>(d.w), static_cast<double>(s->bounds[2]));
                    const double uy1 = std::max(static_cast<double>(d.h), static_cast<double>(s->bounds[3]));
                    const double most = 2.0 * std::hypot(ux1 - ux0, uy1 - uy0);
                    if (static_cast<double>(s->strokeWidth) > most)
                        s->strokeWidth = static_cast<float>(most);
                }
                if (!finite(s->miterLimit) || s->miterLimit < 1.0f)
                    s->miterLimit = 4.0f;
                if (!finite(s->strokeDashOffset))
                    s->strokeDashOffset = 0.0f;
                if (s->strokeDashCount > 0)
                {
                    double sum = 0.0;
                    bool dashOk = s->strokeDashCount <= 8;
                    for (int i = 0; dashOk && i < s->strokeDashCount; ++i)
                    {
                        dashOk = finite(s->strokeDashArray[i]) && s->strokeDashArray[i] >= 0.0f;
                        sum += s->strokeDashArray[i];
                    }
                    if ((s->strokeDashCount & 1) != 0)
                        sum *= 2.0;
                    if (!dashOk || !(sum > 0.0) || !std::isfinite(sum) || perimeter / sum > kMaxDashes)
                        s->strokeDashCount = 0;
                }
                for (NSVGpaint* paint : { &s->fill, &s->stroke })
                {
                    if (paint->type != NSVG_PAINT_LINEAR_GRADIENT && paint->type != NSVG_PAINT_RADIAL_GRADIENT)
                        continue;
                    NSVGgradient* g = paint->gradient;
                    // nanosvg sets the focus of a radial gradient only: a linear one's fx/fy are uninitialised memory.
                    if (g != nullptr && paint->type == NSVG_PAINT_LINEAR_GRADIENT)
                        g->fx = g->fy = 0.0f;
                    bool gOk = g != nullptr && finite(g->fx) && finite(g->fy);
                    for (int i = 0; gOk && i < 6; ++i)
                        gOk = finite(g->xform[i]) && std::fabs(g->xform[i]) <= kMaxGradientXform;
                    if (g != nullptr)
                        for (int i = 0; i < g->nstops; ++i)
                            if (!finite(g->stops[i].offset))
                                g->stops[i].offset = 0.0f;
                    if (!gOk)
                    {
                        const unsigned int c = g != nullptr && g->nstops > 0 ? g->stops[0].color : 0u;
                        free(g);
                        paint->type = NSVG_PAINT_COLOR;
                        paint->color = c;
                    }
                }
            }
            // The rasterisation estimate at the largest raster (see kBands above).
            const double scale = static_cast<double>(images::kMaxSide) / std::max<double>(d.w, d.h);
            const double rows = static_cast<double>(d.h) * scale, cols = static_cast<double>(d.w) * scale;
            const double rowCost = 2.0 + cols / 512.0;
            double work = 0.0;
            std::vector<double> active(kBands + 1), fresh(kBands);
            for (NSVGshape* s = d.image->shapes; s != nullptr; s = s->next)
            {
                if ((s->flags & NSVG_FLAGS_VISIBLE) == 0)
                    continue;
                for (int pass = 0; pass < 2; ++pass)
                {
                    const bool stroke = pass == 1;
                    if (!stroke && s->fill.type == NSVG_PAINT_NONE)
                        continue;
                    if (stroke && (s->stroke.type == NSVG_PAINT_NONE || !(s->strokeWidth * scale > 0.01)))
                        continue;
                    std::fill(active.begin(), active.end(), 0.0);
                    std::fill(fresh.begin(), fresh.end(), 0.0);
                    const double half = stroke ? s->strokeWidth * 0.5 : 0.0;
                    const double divs = roundDivs(half * scale);
                    const double joinEdges = stroke ? (s->strokeLineJoin == NSVG_JOIN_ROUND ? 2.0 * divs : 4.0) : 0.0;
                    const double capEdges = stroke ? (s->strokeLineCap == NSVG_CAP_ROUND ? 2.0 * divs : 4.0) : 0.0;
                    const double crossings = stroke ? 4.0 : 2.0;
                    double edges = 0.0;
                    for (NSVGpath* p = s->paths; p != nullptr; p = p->next)
                    {
                        for (int i = 0; i + 3 < p->npts; i += 3)
                        {
                            const float* c = p->pts + static_cast<std::size_t>(i) * 2u;
                            const double f = flattenCount(c, scale);
                            const double e = stroke ? 2.0 * f + joinEdges : f;
                            const double y0 = std::min({ c[1], c[3], c[5], c[7] }) - half;
                            const double y1 = std::max({ c[1], c[3], c[5], c[7] }) + half;
                            edges += e;
                            if (y1 < 0.0 || y0 > d.h)
                                continue;                    // above or below the raster: never active
                            const int b0 = static_cast<int>(std::clamp(y0 / d.h * kBands, 0.0, kBands - 1.0));
                            const int b1 = static_cast<int>(std::clamp(y1 / d.h * kBands, 0.0, kBands - 1.0));
                            active[static_cast<std::size_t>(b0)] += crossings;
                            active[static_cast<std::size_t>(b1) + 1] -= crossings;
                            fresh[static_cast<std::size_t>(b0)] += e;
                        }
                        if (stroke && !p->closed)
                            edges += 2.0 * capEdges;
                    }
                    if (stroke && s->strokeDashCount > 0)
                    {
                        // Every dash is an open piece with two caps (sanitise() keeps at most 10000 repeats).
                        double sum = 0.0, perimeter = 0.0;
                        for (int i = 0; i < s->strokeDashCount; ++i)
                            sum += s->strokeDashArray[i];
                        for (NSVGpath* p = s->paths; p != nullptr; p = p->next)
                            for (int i = 1; i < p->npts; ++i)
                                perimeter += std::hypot(static_cast<double>(p->pts[i * 2]) - p->pts[i * 2 - 2],
                                                        static_cast<double>(p->pts[i * 2 + 1]) - p->pts[i * 2 - 1]);
                        if (sum > 0.0)
                            edges += (perimeter / sum + 1.0) * s->strokeDashCount * (2.0 * capEdges + 4.0);
                    }
                    double a = 0.0, stepping = 0.0, inserting = 0.0;
                    for (int b = 0; b < kBands; ++b)
                    {
                        a += active[static_cast<std::size_t>(b)];
                        stepping += a;
                        inserting += fresh[static_cast<std::size_t>(b)] * a;
                    }
                    work += rows * rowCost + kSubsamples * rows / kBands * stepping + inserting + 64.0 * edges;
                }
            }
            d.work = work;

            // The colour slots, as parsed, for rasterise()'s tint.
            for (NSVGshape* s = d.image->shapes; s != nullptr; s = s->next)
                for (NSVGpaint* paint : { &s->fill, &s->stroke })
                {
                    if (paint->type == NSVG_PAINT_COLOR)
                        d.slots.push_back({ &paint->color, paint->color });
                    else if ((paint->type == NSVG_PAINT_LINEAR_GRADIENT || paint->type == NSVG_PAINT_RADIAL_GRADIENT)
                             && paint->gradient != nullptr)
                        for (int i = 0; i < paint->gradient->nstops; ++i)
                            d.slots.push_back({ &paint->gradient->stops[i].color, paint->gradient->stops[i].color });
                }
        }
    }

    SvgDocument::SvgDocument() = default;
    SvgDocument::~SvgDocument() = default;
    SvgDocument::SvgDocument(SvgDocument&&) noexcept = default;
    SvgDocument& SvgDocument::operator=(SvgDocument&&) noexcept = default;

    SvgDocument SvgDocument::parse(std::string_view text, std::string* why)
    {
        SvgDocument doc;
        if (text.size() >= 3 && std::memcmp(text.data(), "\xEF\xBB\xBF", 3) == 0)
            text.remove_prefix(3);
        if (text.size() > kMaxSvgBytes)
        {
            setWhy(why, "the SVG is larger than " + std::to_string(kMaxSvgBytes) + " bytes");
            return doc;
        }
        if (text.find('<') == std::string_view::npos)
        {
            setWhy(why, "not an SVG document");
            return doc;
        }
        auto impl = std::make_unique<Impl>();

        // currentColor becomes a sentinel colour the text does not use, recognised again by rasterise().
        std::string src(text.data(), text.size());
        if (std::memchr(src.data(), 0, src.size()) != nullptr)
            src.resize(std::strlen(src.c_str()));            // nanosvg reads up to the first NUL
        const std::string low = lower(src);
        if (low.find("currentcolor") != std::string::npos)
        {
            const char* pick = kSentinels[0];
            for (const char* c : kSentinels)
                if (low.find(c) == std::string::npos)
                {
                    pick = c;
                    break;
                }
            impl->current = true;
            impl->sentinel = parseHex(pick);
            std::string out;
            out.reserve(src.size());
            std::size_t at = 0;
            for (std::size_t k = low.find("currentcolor"); k != std::string::npos; k = low.find("currentcolor", at))
            {
                out.append(src, at, k - at);
                out.append(pick);
                at = k + 12;
            }
            out.append(src, at, std::string::npos);
            src = std::move(out);
        }

        // SVG's default preserveAspectRatio is xMidYMid meet; nanosvg's is none (it stretches a viewBox to width and
        // height). The root element without one gets the default written into it.
        {
            std::size_t k = 0;
            while ((k = src.find("<svg", k)) != std::string::npos)
            {
                const char next = k + 4 < src.size() ? src[k + 4] : '\0';
                if (next == ' ' || next == '\t' || next == '\n' || next == '\r' || next == '>' || next == '/')
                    break;
                k += 4;
            }
            if (k != std::string::npos)
            {
                std::size_t end = k + 4;
                char quote = 0;
                for (; end < src.size(); ++end)
                {
                    const char c = src[end];
                    if (quote != 0)
                        quote = c == quote ? 0 : quote;
                    else if (c == '"' || c == '\'')
                        quote = c;
                    else if (c == '>')
                        break;
                }
                if (std::string_view(src).substr(k, end - k).find("preserveAspectRatio") == std::string_view::npos)
                    src.insert(k + 4, " preserveAspectRatio=\"xMidYMid meet\"");
            }
        }

        impl->image = nsvgParse(src.data(), "px", 96.0f);
        if (impl->image == nullptr)
        {
            setWhy(why, "cannot parse the SVG");
            return doc;
        }
        const float w = impl->image->width, h = impl->image->height;
        if (!finite(w) || !finite(h) || w < kMinSize || h < kMinSize || w > kMaxSize || h > kMaxSize)
        {
            setWhy(why, "the SVG has no usable size (width, height or viewBox)");
            return doc;
        }
        impl->w = w;
        impl->h = h;
        sanitise(*impl);
        if (!(impl->work <= static_cast<double>(kMaxSvgWork)))
        {
            char line[160];
            std::snprintf(line, sizeof line,
                          "the SVG is too complex to rasterise (an estimated %.3g edge steps at %d px; at most %.3g)",
                          impl->work, images::kMaxSide, static_cast<double>(kMaxSvgWork));
            setWhy(why, line);
            return doc;
        }
        doc.impl_ = std::move(impl);
        return doc;
    }

    SvgDocument SvgDocument::parse(std::span<const uint8_t> bytes, std::string* why)
    {
        return parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), why);
    }

    SvgDocument SvgDocument::fromFile(const char* utf8Path, std::string* why)
    {
        std::vector<uint8_t> bytes;
        if (!readFile(utf8Path, bytes, why, kMaxSvgBytes))
            return {};
        return parse(std::span<const uint8_t>(bytes), why);
    }

    float SvgDocument::width() const noexcept { return impl_ ? impl_->w : 0.0f; }
    float SvgDocument::height() const noexcept { return impl_ ? impl_->h : 0.0f; }
    bool  SvgDocument::usesCurrentColor() const noexcept { return impl_ && impl_->current; }
    double SvgDocument::estimatedWork() const noexcept { return impl_ ? impl_->work : 0.0; }

    Rect SvgDocument::fit(const Rect& box) const noexcept
    {
        if (!impl_ || !(box.w > 0.0f) || !(box.h > 0.0f))
            return box;
        const float s = std::min(box.w / impl_->w, box.h / impl_->h);
        const float w = impl_->w * s, h = impl_->h * s;
        return { box.x + (box.w - w) * 0.5f, box.y + (box.h - h) * 0.5f, w, h };
    }

    bool SvgDocument::rasterise(int wPx, int hPx, Bitmap& out, const Col* tint, Tint mode, std::string* why) const
    {
        out = Bitmap{};
        if (!impl_)
        {
            setWhy(why, "no SVG document");
            return false;
        }
        if (wPx < 1 || hPx < 1 || wPx > images::kMaxSide || hPx > images::kMaxSide)
        {
            setWhy(why, "a raster size outside 1.." + std::to_string(images::kMaxSide));
            return false;
        }
        Impl& d = *impl_;
        const std::lock_guard<std::mutex> lock(d.mutex);
        if (d.rast == nullptr)
            d.rast = nsvgCreateRasterizer();
        if (d.rast == nullptr)
        {
            setWhy(why, "out of memory");
            return false;
        }

        // The colours for this raster, from those parsed.
        unsigned int tintRgb = 0u;
        if (tint != nullptr)
            tintRgb = static_cast<unsigned int>(tint->r) | (static_cast<unsigned int>(tint->g) << 8)
                      | (static_cast<unsigned int>(tint->b) << 16);
        for (const Slot& s : d.slots)
        {
            unsigned int c = s.parsed;
            const bool isCurrent = d.current && rgbOf(c) == d.sentinel;
            const bool replace = tint != nullptr ? (mode == Tint::everything || isCurrent) : isCurrent;
            if (replace)
            {
                unsigned int a = c >> 24;
                if (tint != nullptr)
                    a = (a * tint->a + 127u) / 255u;
                c = (a << 24) | tintRgb;                 // no tint: currentColor is black
            }
            *s.at = c;
        }

        // xMidYMid meet, and the shapes that would land too far out left out for this raster only.
        const float s = std::min(static_cast<float>(wPx) / d.w, static_cast<float>(hPx) / d.h);
        const float tx = (static_cast<float>(wPx) - d.w * s) * 0.5f, ty = (static_cast<float>(hPx) - d.h * s) * 0.5f;
        std::vector<NSVGshape*> hidden;
        for (NSVGshape* sh = d.image->shapes; sh != nullptr; sh = sh->next)
        {
            if ((sh->flags & NSVG_FLAGS_VISIBLE) == 0)
                continue;
            bool far = sh->strokeWidth * s > kMaxPixelCoord;
            for (int i = 0; i < 4 && !far; ++i)
                far = std::fabs(sh->bounds[i] * s + ((i & 1) != 0 ? ty : tx)) > kMaxPixelCoord;
            if (far)
            {
                sh->flags = static_cast<unsigned char>(sh->flags & ~NSVG_FLAGS_VISIBLE);
                hidden.push_back(sh);
            }
        }
        out.w = wPx;
        out.h = hPx;
        out.rgba.assign(static_cast<std::size_t>(wPx) * static_cast<std::size_t>(hPx) * 4u, 0);
        nsvgRasterize(d.rast, d.image, tx, ty, s, out.rgba.data(), wPx, hPx, wPx * 4);
        for (NSVGshape* sh : hidden)
            sh->flags = static_cast<unsigned char>(sh->flags | NSVG_FLAGS_VISIBLE);
        return true;
    }
}

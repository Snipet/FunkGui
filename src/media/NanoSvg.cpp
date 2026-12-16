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
    }

    struct SvgDocument::Impl
    {
        NSVGimage*      image = nullptr;
        NSVGrasterizer* rast = nullptr;
        float w = 0.0f, h = 0.0f;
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

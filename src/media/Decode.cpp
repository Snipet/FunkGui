// funkgui::media decoding (media/Bitmap.h): sniffing, the caps, the box-filter fit, file reading and GIF animations.
// The vendored decoders are reached through Detail.h only.

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Bitmap.h>
#include <funkgui/media/Svg.h>

#include "Detail.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace funkgui::media
{
    namespace detail
    {
        void setWhy(std::string* why, const std::string& text)
        {
            if (why != nullptr)
                *why = text;
        }

        void fittedSize(int w, int h, int maxSide, int& outW, int& outH) noexcept
        {
            outW = w;
            outH = h;
            if (w < 1 || h < 1 || maxSide < 1 || (w <= maxSide && h <= maxSide))
                return;
            const double scale = static_cast<double>(maxSide) / static_cast<double>(std::max(w, h));
            if (w >= h)
            {
                outW = maxSide;
                outH = std::max(1, static_cast<int>(std::lround(static_cast<double>(h) * scale)));
            }
            else
            {
                outH = maxSide;
                outW = std::max(1, static_cast<int>(std::lround(static_cast<double>(w) * scale)));
            }
            outW = std::min(outW, maxSide);
            outH = std::min(outH, maxSide);
        }

        namespace
        {
            // One source row, box-filtered horizontally into the destination texels xa <= x < xb (4 premultiplied
            // doubles each, acc[0] for xa) and added to acc with weight wy.
            void addRow(const uint8_t* row, int w, int nw, int xa, int xb, double wy, std::vector<double>& acc)
            {
                const double sx = static_cast<double>(w) / static_cast<double>(nw);
                for (int x = xa; x < xb; ++x)
                {
                    const double x0 = sx * x, x1 = sx * (x + 1);
                    int i0 = static_cast<int>(std::floor(x0));
                    const int i1 = std::min(w, static_cast<int>(std::ceil(x1)));
                    double r = 0.0, g = 0.0, b = 0.0, a = 0.0;
                    for (; i0 < i1; ++i0)
                    {
                        const double cover = std::min(x1, static_cast<double>(i0 + 1))
                                             - std::max(x0, static_cast<double>(i0));
                        if (cover <= 0.0)
                            continue;
                        const uint8_t* t = row + static_cast<std::size_t>(i0) * 4u;
                        const double ta = t[3] * cover;
                        r += t[0] * ta;
                        g += t[1] * ta;
                        b += t[2] * ta;
                        a += ta;
                    }
                    double* d = acc.data() + static_cast<std::size_t>(x - xa) * 4u;
                    d[0] += r * wy;
                    d[1] += g * wy;
                    d[2] += b * wy;
                    d[3] += a * wy;
                }
            }

            uint8_t byteOf(double v) noexcept
            {
                const double r = std::floor(v + 0.5);
                return static_cast<uint8_t>(r <= 0.0 ? 0.0 : r >= 255.0 ? 255.0 : r);
            }
        }

        void resample(const uint8_t* src, int w, int h, int nw, int nh, Bitmap& out)
        {
            out.w = nw;
            out.h = nh;
            out.rgba.assign(static_cast<std::size_t>(nw) * static_cast<std::size_t>(nh) * 4u, 0);
            resampleRegion(src, w, h, 0, 0, nw, nh, out);
        }

        void resampleRegion(const uint8_t* src, int w, int h, int ox0, int oy0, int ox1, int oy1, Bitmap& out)
        {
            const int nw = out.w, nh = out.h;
            ox0 = std::max(ox0, 0);
            oy0 = std::max(oy0, 0);
            ox1 = std::min(ox1, nw);
            oy1 = std::min(oy1, nh);
            if (ox1 <= ox0 || oy1 <= oy0)
                return;
            const double sy = static_cast<double>(h) / static_cast<double>(nh);
            const double area = sy * (static_cast<double>(w) / static_cast<double>(nw));
            std::vector<double> acc(static_cast<std::size_t>(ox1 - ox0) * 4u);
            for (int y = oy0; y < oy1; ++y)
            {
                std::fill(acc.begin(), acc.end(), 0.0);
                const double y0 = sy * y, y1 = sy * (y + 1);
                const int j1 = std::min(h, static_cast<int>(std::ceil(y1)));
                for (int j = static_cast<int>(std::floor(y0)); j < j1; ++j)
                {
                    const double cover = std::min(y1, static_cast<double>(j + 1))
                                         - std::max(y0, static_cast<double>(j));
                    if (cover > 0.0)
                        addRow(src + static_cast<std::size_t>(j) * static_cast<std::size_t>(w) * 4u, w, nw, ox0, ox1,
                               cover, acc);
                }
                uint8_t* d = out.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(nw) * 4u;
                for (int x = ox0; x < ox1; ++x)
                {
                    const double* s = acc.data() + static_cast<std::size_t>(x - ox0) * 4u;
                    uint8_t* t = d + static_cast<std::size_t>(x) * 4u;
                    const double a = s[3];                   // the sum of alpha * coverage (alpha in 0..255)
                    if (a <= 0.0)
                    {
                        t[0] = t[1] = t[2] = t[3] = 0;       // fully transparent: 0 0 0 0
                        continue;
                    }
                    for (int c = 0; c < 3; ++c)
                        t[c] = byteOf(s[c] / a);
                    t[3] = byteOf(a / area);
                }
            }
        }
    }

    using detail::setWhy;

    const char* formatName(Format f) noexcept
    {
        switch (f)
        {
            case Format::png:  return "png";
            case Format::jpeg: return "jpeg";
            case Format::gif:  return "gif";
            case Format::bmp:  return "bmp";
            case Format::pnm:  return "pnm";
            case Format::svg:  return "svg";
            case Format::unknown: break;
        }
        return "unknown";
    }

    Format sniff(std::span<const uint8_t> b) noexcept
    {
        const auto starts = [&](const char* sig, std::size_t n) {
            return b.size() >= n && std::memcmp(b.data(), sig, n) == 0;
        };
        if (starts("\x89PNG\r\n\x1a\n", 8))
            return Format::png;
        if (b.size() >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF)
            return Format::jpeg;
        if (starts("GIF87a", 6) || starts("GIF89a", 6))
            return Format::gif;
        if (starts("BM", 2))
            return Format::bmp;
        if (b.size() >= 3 && b[0] == 'P' && (b[1] == '5' || b[1] == '6')
            && (b[2] == ' ' || b[2] == '\t' || b[2] == '\n' || b[2] == '\r'))
            return Format::pnm;
        std::size_t i = starts("\xEF\xBB\xBF", 3) ? 3u : 0u;
        while (i < b.size() && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r'))
            ++i;
        if (i < b.size() && b[i] == '<')
        {
            const std::size_t end = std::min<std::size_t>(b.size(), 4096u);
            for (std::size_t k = i; k + 4 <= end; ++k)
                if (std::memcmp(b.data() + k, "<svg", 4) == 0)
                    return Format::svg;
        }
        return Format::unknown;
    }

    namespace
    {
        bool decodeSvg(std::span<const uint8_t> bytes, Bitmap& out, std::string* why)
        {
            const SvgDocument doc = SvgDocument::parse(bytes, why);
            if (!doc)
                return false;
            const double W = doc.width(), H = doc.height();
            int w = std::max(1, static_cast<int>(std::ceil(W - 1e-3)));
            int h = std::max(1, static_cast<int>(std::ceil(H - 1e-3)));
            if (w > images::kMaxSide || h > images::kMaxSide)
            {
                const double s = static_cast<double>(images::kMaxSide) / std::max(W, H);
                w = std::clamp(static_cast<int>(std::lround(W * s)), 1, images::kMaxSide);
                h = std::clamp(static_cast<int>(std::lround(H * s)), 1, images::kMaxSide);
            }
            return doc.rasterise(w, h, out, nullptr, Tint::currentColor, why);
        }

        bool checkSize(int w, int h, std::string* why)
        {
            if (w < 1 || h < 1)
            {
                setWhy(why, "the picture has no size");
                return false;
            }
            if (w > kMaxDecodeSide || h > kMaxDecodeSide
                || static_cast<int64_t>(w) * static_cast<int64_t>(h) > kMaxDecodePixels)
            {
                setWhy(why, "the picture is too large (" + std::to_string(w) + " x " + std::to_string(h)
                                + "; at most " + std::to_string(kMaxDecodeSide) + " a side and "
                                + std::to_string(kMaxDecodePixels) + " pixels)");
                return false;
            }
            return true;
        }

        // ---- A GIF's structure, walked without decoding (the frames' rectangles and disposals, the size, the loops)
        struct GifFrameScan
        {
            int x = 0, y = 0, w = 0, h = 0;                  // the frame's rectangle, clipped to the canvas
            int dispose = 0;                                 // its disposal (stb_image keeps the last one given)
        };

        struct GifScan
        {
            int w = 0, h = 0, frames = 0, loops = 1;
            std::vector<GifFrameScan> frame;                 // the first kMaxAnimationFrames
        };

        GifScan scanGif(std::span<const uint8_t> b)
        {
            GifScan r;
            if (b.size() < 13)
                return r;
            r.w = b[6] | (b[7] << 8);
            r.h = b[8] | (b[9] << 8);
            std::size_t p = 13;
            if ((b[10] & 0x80) != 0)
                p += 3u * (2u << (b[10] & 7));
            int dispose = 0;
            // Skips sub-blocks from p; false when the data ends first.
            const auto skipBlocks = [&](std::size_t& q) {
                while (q < b.size())
                {
                    const std::size_t n = b[q++];
                    if (n == 0)
                        return true;
                    q += n;
                }
                return false;
            };
            while (p < b.size())
            {
                const uint8_t tag = b[p++];
                if (tag == 0x3B)
                    break;
                if (tag == 0x21)
                {
                    if (p >= b.size())
                        break;
                    const uint8_t label = b[p++];
                    if (label == 0xFF && p + 12 <= b.size() && b[p] == 11
                        && (std::memcmp(b.data() + p + 1, "NETSCAPE2.0", 11) == 0
                            || std::memcmp(b.data() + p + 1, "ANIMEXTS1.0", 11) == 0))
                    {
                        const std::size_t q = p + 12;
                        if (q + 4 <= b.size() && b[q] >= 3 && b[q + 1] == 1)
                        {
                            const int n = b[q + 2] | (b[q + 3] << 8);
                            r.loops = n == 0 ? 0 : n + 1;
                        }
                    }
                    if (label == 0xF9 && p + 1 < b.size() && b[p] == 4)
                        dispose = (b[p + 1] & 0x1c) >> 2;        // as stb_image reads a graphic control extension
                    if (!skipBlocks(p))
                        break;
                }
                else if (tag == 0x2C)
                {
                    if (p + 9 > b.size())
                        break;
                    GifFrameScan f;
                    const int x = b[p] | (b[p + 1] << 8), y = b[p + 2] | (b[p + 3] << 8);
                    const int w = b[p + 4] | (b[p + 5] << 8), h = b[p + 6] | (b[p + 7] << 8);
                    f.x = std::min(x, r.w);
                    f.y = std::min(y, r.h);
                    f.w = std::min(w, r.w - f.x);
                    f.h = std::min(h, r.h - f.y);
                    f.dispose = dispose;
                    const uint8_t flags = b[p + 8];
                    p += 9;
                    if ((flags & 0x80) != 0)
                        p += 3u * (2u << (flags & 7));
                    ++p;                                     // the LZW minimum code size
                    if (p > b.size())
                        break;
                    if (r.frames < kMaxAnimationFrames)
                        r.frame.push_back(f);
                    ++r.frames;
                    if (!skipBlocks(p))
                        break;
                }
                else
                    break;
            }
            return r;
        }

        // ---- The work of decoding a GIF's frames (media/Bitmap.h kMaxAnimationWork) -------------------------------
        // The canvas pixels touched: stb_image clears the canvas for the first frame, then each frame disposes of the
        // previous one's rectangle (when it asks to be restored) and draws its own; the copy kept for "restore to
        // previous" follows the same rectangles; a kept frame is copied (fw x fh texels) and, when scaled, resampled
        // where the canvas changed since the previous kept frame: each changed rectangle widened to the destination
        // texels it touches, all of their source texels read. Each row of a rectangle also counts kRowWork.
        struct GifPlan
        {
            int fw = 0, fh = 0, step = 1, frames = 1;        // frame size, decimation, frames read
            double work = 0.0;
        };

        // The destination texels [o0, o1) whose box (detail::resample, the same arithmetic) reads any of the source
        // texels [s0, s1) of a side n scaled to m: texel o reads floor(o * n / m) .. ceil((o + 1) * n / m) - 1.
        void touched(int s0, int s1, int n, int m, int& o0, int& o1) noexcept
        {
            const double k = static_cast<double>(m) / static_cast<double>(n);
            const double sx = static_cast<double>(n) / static_cast<double>(m);
            o0 = std::clamp(static_cast<int>(std::floor(s0 * k)) - 1, 0, m);
            o1 = std::clamp(static_cast<int>(std::ceil(s1 * k)) + 1, 0, m);
            while (o0 < o1 && std::min(n, static_cast<int>(std::ceil(sx * (o0 + 1)))) <= s0)
                ++o0;
            while (o1 > o0 && static_cast<int>(std::floor(sx * (o1 - 1))) >= s1)
                --o1;
        }

        // A row of a rectangle costs about as much as 64 of its pixels besides them (a row is a cache and TLB miss on
        // a large canvas: a rectangle one pixel wide is all rows).
        constexpr double kRowWork = 64.0;

        double resampleWork(const GifFrameScan& r, int w, int h, int fw, int fh) noexcept
        {
            if (r.w <= 0 || r.h <= 0)
                return 0.0;
            int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
            touched(r.x, r.x + r.w, w, fw, x0, x1);
            touched(r.y, r.y + r.h, h, fh, y0, y1);
            const double sx = static_cast<double>(w) / fw, sy = static_cast<double>(h) / fh;
            const double rows = static_cast<double>(y1 - y0) * (std::ceil(sy) + 1.0);
            return static_cast<double>(x1 - x0) * (std::ceil(sx) + 1.0) * rows + rows * kRowWork;
        }

        // The work of reading the first `frames` frames with this frame size and step.
        double gifWork(const GifScan& scan, int frames, int fw, int fh, int step)
        {
            const double canvas = static_cast<double>(scan.w) * scan.h;
            const bool scaled = fw != scan.w || fh != scan.h;
            bool restores = false;
            for (int i = 0; i < frames && i < static_cast<int>(scan.frame.size()); ++i)
                restores = restores || scan.frame[static_cast<std::size_t>(i)].dispose == 3;
            double work = canvas * (restores ? 2.0 : 1.0);    // the first frame's clear (and copy)
            for (int i = 0; i < frames; ++i)
            {
                const GifFrameScan none;
                const bool scanned = i < static_cast<int>(scan.frame.size());
                const GifFrameScan& f = scanned ? scan.frame[static_cast<std::size_t>(i)] : none;
                const GifFrameScan* prev = i > 0 && i - 1 < static_cast<int>(scan.frame.size())
                                               ? &scan.frame[static_cast<std::size_t>(i - 1)] : nullptr;
                const bool disposes = prev != nullptr && (prev->dispose == 2 || prev->dispose == 3);
                double changed = static_cast<double>(f.w) * f.h + static_cast<double>(f.h) * kRowWork;
                if (disposes)
                    changed += static_cast<double>(prev->w) * prev->h + static_cast<double>(prev->h) * kRowWork;
                work += changed * (restores ? 2.0 : 1.0);
                if (scaled)
                {
                    const bool same = disposes && prev->x == f.x && prev->y == f.y && prev->w == f.w && prev->h == f.h;
                    work += resampleWork(f, scan.w, scan.h, fw, fh);
                    if (disposes && !same)
                        work += resampleWork(*prev, scan.w, scan.h, fw, fh);
                }
                if (i % step == 0)
                    work += static_cast<double>(fw) * fh;    // the kept frame's copy
            }
            if (scaled)
                work += canvas;                              // the first kept frame, resampled whole
            return work;
        }

        // The frame size and step for `frames` frames under the texel cap (media/Bitmap.h): fit kMaxSide, then scale
        // down to the cap but not below kMinAnimationSide, then keep every k-th frame.
        GifPlan planGif(const GifScan& scan, int frames, int64_t cap)
        {
            GifPlan g;
            g.frames = frames;
            int fw = 0, fh = 0;
            detail::fittedSize(scan.w, scan.h, images::kMaxSide, fw, fh);
            const auto total = [&](int w, int h, int n) { return static_cast<int64_t>(w) * h * n; };
            if (total(fw, fh, frames) > cap)
            {
                const double f = std::sqrt(static_cast<double>(cap) / static_cast<double>(total(fw, fh, frames)));
                int side = std::max(kMinAnimationSide, static_cast<int>(std::floor(std::max(fw, fh) * f)));
                side = std::min(side, std::max(fw, fh));
                detail::fittedSize(scan.w, scan.h, side, fw, fh);
                while (side > kMinAnimationSide && total(fw, fh, frames) > cap)
                    detail::fittedSize(scan.w, scan.h, --side, fw, fh);
            }
            while (fw * fh > 1 && total(fw, fh, 1) > cap)                // even one frame is too many: smaller still
                detail::fittedSize(scan.w, scan.h, std::max(1, std::max(fw, fh) - 1), fw, fh);
            int step = 1;
            while (total(fw, fh, (frames + step - 1) / step) > cap)
                ++step;
            g.fw = fw;
            g.fh = fh;
            g.step = step;
            return g;
        }

        // The frames read: all of them (up to kMaxAnimationFrames) when their work fits kMaxAnimationWork, else as
        // many from the start as fit (fewer frames never make the frame size or the step smaller).
        GifPlan planFrames(const GifScan& scan, int64_t cap)
        {
            const int n = std::clamp(scan.frames, 1, kMaxAnimationFrames);
            GifPlan plan = planGif(scan, n, cap);
            plan.work = gifWork(scan, n, plan.fw, plan.fh, plan.step);
            if (plan.work <= static_cast<double>(kMaxAnimationWork))
                return plan;
            int lo = 1, hi = n;                              // the most frames whose work fits: lo fits, hi + 1 not
            while (lo < hi)
            {
                const int mid = lo + (hi - lo + 1) / 2;
                const GifPlan p = planGif(scan, mid, cap);
                if (gifWork(scan, mid, p.fw, p.fh, p.step) <= static_cast<double>(kMaxAnimationWork))
                    lo = mid;
                else
                    hi = mid - 1;
            }
            plan = planGif(scan, lo, cap);
            plan.work = gifWork(scan, lo, plan.fw, plan.fh, plan.step);
            return plan;
        }

        int clampDelay(int ms) noexcept { return ms <= 10 ? 100 : ms; }
    }

    bool decode(std::span<const uint8_t> bytes, Bitmap& out, std::string* why)
    {
        out = Bitmap{};
        const Format f = sniff(bytes);
        if (f == Format::unknown)
        {
            setWhy(why, bytes.empty() ? "no data" : "unrecognised format (not PNG, JPEG, GIF, BMP, PNM or SVG)");
            return false;
        }
        if (f == Format::svg)
            return decodeSvg(bytes, out, why);
        int w = 0, h = 0;
        if (!detail::stbInfo(bytes, w, h))
        {
            setWhy(why, std::string("cannot read the ") + formatName(f) + " header");
            return false;
        }
        if (!checkSize(w, h, why))
            return false;
        const double perPixel = detail::stbPeakBytesPerPixel(bytes);
        if (static_cast<double>(w) * h * perPixel > static_cast<double>(kMaxDecodeBytes))
        {
            char text[48];
            std::snprintf(text, sizeof text, "%.4g", perPixel);
            setWhy(why, "the picture is too large to decode (" + std::to_string(w) + " x " + std::to_string(h)
                            + " at " + text + " bytes a pixel while decoding; at most "
                            + std::to_string(kMaxDecodeBytes) + " bytes)");
            return false;
        }
        if (!detail::stbDecode(bytes, out, why))
            return false;
        if (out.w != w || out.h != h)                        // header and data disagree: never trust either
        {
            out = Bitmap{};
            setWhy(why, "the picture's size changed while decoding");
            return false;
        }
        return true;
    }

    bool readFile(const char* utf8Path, std::vector<uint8_t>& out, std::string* why, std::size_t maxBytes)
    {
        out.clear();
        if (utf8Path == nullptr || *utf8Path == 0)
        {
            setWhy(why, "no path");
            return false;
        }
#if defined(_WIN32)
        const std::string s(utf8Path);
        const std::filesystem::path p(std::u8string(s.begin(), s.end()));
        std::FILE* f = ::_wfopen(p.c_str(), L"rb");
#else
        std::FILE* f = std::fopen(utf8Path, "rb");
#endif
        if (f == nullptr)
        {
            setWhy(why, std::string("cannot open ") + utf8Path);
            return false;
        }
        std::vector<uint8_t> data;
        std::vector<uint8_t> chunk(65536);                   // on the heap: Emscripten's stack is 64 KB
        bool ok = true;
        for (;;)
        {
            const std::size_t n = std::fread(chunk.data(), 1, chunk.size(), f);
            if (n > 0)
            {
                if (data.size() + n > maxBytes)
                {
                    setWhy(why, std::string(utf8Path) + " is larger than " + std::to_string(maxBytes) + " bytes");
                    ok = false;
                    break;
                }
                data.insert(data.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n));
            }
            if (n < chunk.size())
            {
                if (std::ferror(f) != 0)
                {
                    setWhy(why, std::string("cannot read ") + utf8Path);
                    ok = false;
                }
                break;
            }
        }
        std::fclose(f);
        if (ok)
            out = std::move(data);
        return ok;
    }

    bool decodeFile(const char* utf8Path, Bitmap& out, std::string* why)
    {
        out = Bitmap{};
        std::vector<uint8_t> bytes;
        return readFile(utf8Path, bytes, why) && decode(bytes, out, why);
    }

    Bitmap fitted(const Bitmap& in, int maxSide)
    {
        int nw = 0, nh = 0;
        detail::fittedSize(in.w, in.h, maxSide, nw, nh);
        if (in.empty() || (nw == in.w && nh == in.h))
            return in;
        Bitmap out;
        detail::resample(in.rgba.data(), in.w, in.h, nw, nh, out);
        return out;
    }

    bool planAnimation(std::span<const uint8_t> bytes, AnimationPlan& out, std::string* why, int64_t maxTexels)
    {
        out = AnimationPlan{};
        if (sniff(bytes) != Format::gif)
        {
            setWhy(why, "not a GIF");
            return false;
        }
        const GifScan scan = scanGif(bytes);
        if (!checkSize(scan.w, scan.h, why))
            return false;
        const GifPlan plan = planFrames(scan, std::max<int64_t>(1, maxTexels));
        out.framesInFile = scan.frames;
        out.framesRead = plan.frames;
        out.framesKept = (plan.frames + plan.step - 1) / plan.step;
        out.frameW = plan.fw;
        out.frameH = plan.fh;
        out.step = plan.step;
        out.work = plan.work;
        return true;
    }

    bool decodeAnimation(std::span<const uint8_t> bytes, Animation& out, std::string* why, int64_t maxTexels)
    {
        out = Animation{};
        if (sniff(bytes) != Format::gif)
        {
            Bitmap b;
            if (!decode(bytes, b, why))
                return false;
            out.sourceW = b.w;
            out.sourceH = b.h;
            out.sourceFrames = 1;
            int fw = 0, fh = 0;
            detail::fittedSize(b.w, b.h, images::kMaxSide, fw, fh);
            while (maxTexels > 0 && fw * fh > 1 && static_cast<int64_t>(fw) * fh > maxTexels)
                detail::fittedSize(b.w, b.h, std::max(1, std::max(fw, fh) - 1), fw, fh);
            out.frames.push_back(fw == b.w && fh == b.h ? std::move(b) : fitted(b, std::max(fw, fh)));
            out.delaysMs.push_back(0);
            out.loops = 1;
            return true;
        }

        const GifScan scan = scanGif(bytes);
        if (!checkSize(scan.w, scan.h, why))
            return false;
        const int64_t cap = std::max<int64_t>(1, maxTexels);
        const GifPlan plan = planFrames(scan, cap);
        const int n = plan.frames, fw = plan.fw, fh = plan.fh, step = plan.step;
        const auto total = [](int w, int h, int frames) { return static_cast<int64_t>(w) * h * frames; };
        const bool restores = std::any_of(scan.frame.begin(), scan.frame.begin() + std::min<std::ptrdiff_t>(
                                                                    n, static_cast<std::ptrdiff_t>(scan.frame.size())),
                                          [](const GifFrameScan& f) { return f.dispose == 3; });

        out.sourceW = scan.w;
        out.sourceH = scan.h;
        out.loops = scan.loops;
        int index = 0;
        int64_t pendingDelay = 0;                            // the last kept frame's delay and the dropped ones'
        std::vector<detail::GifRect> dirty;                  // canvas changed since the last kept frame
        const auto flushDelay = [&] {
            if (!out.delaysMs.empty())
                out.delaysMs.back() = static_cast<int>(std::min<int64_t>(pendingDelay, kMaxAnimationDelayMs));
        };
        const auto onFrame = [&](const uint8_t* rgba, int w, int h, int delayMs, const detail::GifRect* changed,
                                 int count) {
            const int at = index++;
            const int delay = clampDelay(delayMs);
            if (w != scan.w || h != scan.h)
                return false;                                    // never trust a size the scan did not see
            for (int i = 0; i < count; ++i)
            {
                const detail::GifRect& c = changed[i];
                const bool inside = std::any_of(dirty.begin(), dirty.end(), [&c](const detail::GifRect& d) {
                    return c.x >= d.x && c.y >= d.y && c.x + c.w <= d.x + d.w && c.y + c.h <= d.y + d.h;
                });
                if (!inside)
                    dirty.push_back(c);
            }
            if (at % step != 0)
            {
                pendingDelay += delay;
                return at + 1 < n;
            }
            if (total(fw, fh, static_cast<int>(out.frames.size()) + 1) > cap)
                return false;                                    // more frames than the scan counted
            flushDelay();
            Bitmap b;
            if (fw == w && fh == h)
            {
                b.w = w;
                b.h = h;
                b.rgba.assign(rgba, rgba + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
            }
            else if (out.frames.empty())
                detail::resample(rgba, w, h, fw, fh, b);
            else
            {
                // The previous kept frame, resampled again only where the canvas changed since: each texel exactly
                // what resampling the whole canvas would make.
                b = out.frames.back();
                for (const detail::GifRect& r : dirty)
                {
                    if (r.w <= 0 || r.h <= 0)
                        continue;
                    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
                    touched(r.x, r.x + r.w, w, fw, x0, x1);
                    touched(r.y, r.y + r.h, h, fh, y0, y1);
                    detail::resampleRegion(rgba, w, h, x0, y0, x1, y1, b);
                }
            }
            dirty.clear();
            out.frames.push_back(std::move(b));
            out.delaysMs.push_back(delay);
            pendingDelay = delay;
            return at + 1 < n;
        };
        const bool ok = detail::stbGifFrames(bytes, n, restores, onFrame, why);
        flushDelay();
        out.sourceFrames = index;
        if (!ok || out.frames.empty())
        {
            if (ok)
                setWhy(why, "the GIF has no frames");
            out = Animation{};
            return false;
        }
        return true;
    }
}

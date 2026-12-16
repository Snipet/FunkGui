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
            // One source row, box-filtered horizontally into nw premultiplied texels (4 doubles each) and added to acc
            // with weight wy.
            void addRow(const uint8_t* row, int w, int nw, double wy, std::vector<double>& acc)
            {
                const double sx = static_cast<double>(w) / static_cast<double>(nw);
                for (int x = 0; x < nw; ++x)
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
                    double* d = acc.data() + static_cast<std::size_t>(x) * 4u;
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
            const double sy = static_cast<double>(h) / static_cast<double>(nh);
            const double area = sy * (static_cast<double>(w) / static_cast<double>(nw));
            std::vector<double> acc(static_cast<std::size_t>(nw) * 4u);
            for (int y = 0; y < nh; ++y)
            {
                std::fill(acc.begin(), acc.end(), 0.0);
                const double y0 = sy * y, y1 = sy * (y + 1);
                const int j1 = std::min(h, static_cast<int>(std::ceil(y1)));
                for (int j = static_cast<int>(std::floor(y0)); j < j1; ++j)
                {
                    const double cover = std::min(y1, static_cast<double>(j + 1))
                                         - std::max(y0, static_cast<double>(j));
                    if (cover > 0.0)
                        addRow(src + static_cast<std::size_t>(j) * static_cast<std::size_t>(w) * 4u, w, nw, cover, acc);
                }
                uint8_t* d = out.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(nw) * 4u;
                for (int x = 0; x < nw; ++x)
                {
                    const double* s = acc.data() + static_cast<std::size_t>(x) * 4u;
                    const double a = s[3];                   // the sum of alpha * coverage (alpha in 0..255)
                    if (a <= 0.0)
                        continue;                            // fully transparent: 0 0 0 0
                    for (int c = 0; c < 3; ++c)
                        d[x * 4 + c] = byteOf(s[c] / a);
                    d[x * 4 + 3] = byteOf(a / area);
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

        // ---- A GIF's structure, walked without decoding (the frame count, the size, the loop count) ----------------
        struct GifScan
        {
            int w = 0, h = 0, frames = 0, loops = 1;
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
                    if (!skipBlocks(p))
                        break;
                }
                else if (tag == 0x2C)
                {
                    if (p + 9 > b.size())
                        break;
                    const uint8_t flags = b[p + 8];
                    p += 9;
                    if ((flags & 0x80) != 0)
                        p += 3u * (2u << (flags & 7));
                    ++p;                                     // the LZW minimum code size
                    if (p > b.size())
                        break;
                    ++r.frames;
                    if (!skipBlocks(p))
                        break;
                }
                else
                    break;
            }
            return r;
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
            while (maxTexels > 0 && fw > 1 && static_cast<int64_t>(fw) * fh > maxTexels)
                detail::fittedSize(b.w, b.h, std::max(fw, fh) - 1, fw, fh);
            out.frames.push_back(fw == b.w && fh == b.h ? std::move(b) : fitted(b, std::max(fw, fh)));
            out.delaysMs.push_back(0);
            out.loops = 1;
            return true;
        }

        const GifScan scan = scanGif(bytes);
        if (!checkSize(scan.w, scan.h, why))
            return false;
        const int n = std::clamp(scan.frames, 1, kMaxAnimationFrames);
        const int64_t cap = std::max<int64_t>(1, maxTexels);

        // The frame size and the decimation step (media/Bitmap.h): fit kMaxSide, then scale down to the cap but not
        // below kMinAnimationSide, then keep every k-th frame.
        int fw = 0, fh = 0;
        detail::fittedSize(scan.w, scan.h, images::kMaxSide, fw, fh);
        const auto total = [&](int w, int h, int frames) { return static_cast<int64_t>(w) * h * frames; };
        if (total(fw, fh, n) > cap)
        {
            const double f = std::sqrt(static_cast<double>(cap) / static_cast<double>(total(fw, fh, n)));
            int side = std::max(kMinAnimationSide, static_cast<int>(std::floor(std::max(fw, fh) * f)));
            side = std::min(side, std::max(fw, fh));
            detail::fittedSize(scan.w, scan.h, side, fw, fh);
            while (side > kMinAnimationSide && total(fw, fh, n) > cap)
                detail::fittedSize(scan.w, scan.h, --side, fw, fh);
        }
        while (fw * fh > 1 && total(fw, fh, 1) > cap)                // even one frame is too many: smaller still
            detail::fittedSize(scan.w, scan.h, std::max(1, std::max(fw, fh) - 1), fw, fh);
        int step = 1;
        while (total(fw, fh, (n + step - 1) / step) > cap)
            ++step;

        out.sourceW = scan.w;
        out.sourceH = scan.h;
        out.loops = scan.loops;
        int index = 0;
        const auto onFrame = [&](const uint8_t* rgba, int w, int h, int delayMs) {
            const int at = index++;
            const int delay = clampDelay(delayMs);
            if (w != scan.w || h != scan.h)
                return false;                                    // never trust a size the scan did not see
            if (at % step != 0)
            {
                if (!out.delaysMs.empty())
                    out.delaysMs.back() += delay;
                return true;
            }
            if (total(fw, fh, static_cast<int>(out.frames.size()) + 1) > cap)
                return false;                                    // more frames than the scan counted
            Bitmap b;
            if (fw == w && fh == h)
            {
                b.w = w;
                b.h = h;
                b.rgba.assign(rgba, rgba + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
            }
            else
                detail::resample(rgba, w, h, fw, fh, b);
            out.frames.push_back(std::move(b));
            out.delaysMs.push_back(delay);
            return true;
        };
        const bool ok = detail::stbGifFrames(bytes, kMaxAnimationFrames, onFrame, why);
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

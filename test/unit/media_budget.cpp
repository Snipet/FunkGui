// FUNKGUI_TEST name=fg.media.budget timeout=300 gpu=0
//
// fg.media.budget (v0.29.0; media/Bitmap.h "Hostile input", media/Svg.h kMaxSvgWork): the work and memory bounds
// against the inputs an adversary would send, each built here at a small size (no file, nothing near the caps is
// decoded: Emscripten runs this under node with little memory), and the proof that ordinary input decodes exactly as
// before. Spec rows only.
//
// - gif.*: a GIF whose frames cost little each but whose canvas is huge (8192 x 8192, 4096 one-pixel frames: about
//   an hour before kMaxAnimationWork) is planned within the budget with every frame kept, in milliseconds; one whose
//   every frame redraws the whole huge canvas is cut to the few frames that fit; the tiny-frame GIF at 2048 x 2048
//   decodes in bounded time (minutes before); frames resampled where the canvas changed are bit for bit the whole
//   canvas resampled, with every disposal (restore to previous included, checked against a compositor written here
//   from stb_image's rules) and with decimation; dropped frames' delays add up in 64 bits and clamp at
//   kMaxAnimationDelayMs.
// - still.*: the texel cap shrinks a 1 x N or N x 1 picture too.
// - peak.*: a 16-bit, an interlaced and a progressive picture whose decoding would pass kMaxDecodeBytes are refused
//   from their header, before anything is allocated; an 8-bit one at kMaxDecodePixels is not (natively only).
// - svg.*: many canvas-high curves, a fan of crossing edges, thousands of shapes and a wide round-joined stroke:
//   refused in milliseconds over kMaxSvgWork, accepted below it; absurd stroke widths narrowed (same pixels); every
//   fixture far below the budget.

#include "media_fixtures.h"

#include <funkgui/media/Bitmap.h>
#include <funkgui/media/Svg.h>
#include <funkgui/test/Harness.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace M = funkgui::media;
namespace F = media_fixtures;

namespace
{
    using Bytes = std::vector<uint8_t>;

    double secondsSince(std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    void put16(Bytes& b, int v)
    {
        b.push_back(static_cast<uint8_t>(v & 0xff));
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
    }

    void put32(Bytes& b, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }

    // ---- GIFs ---------------------------------------------------------------------------------------------------------
    // A palette of 4 (black, red, green, blue), background index 0. Each frame's pixels are LZW-coded with a clear
    // code before every pixel, so that the code width stays 3 bits (what any decoder reads; no compression).
    constexpr uint8_t kPalette[4][3] = { { 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 } };

    struct GifFrame
    {
        int x = 0, y = 0, w = 1, h = 1;
        int dispose = 0;                             // 0..3
        int delayCs = 2;
        int transparent = -1;                        // the transparent index, or -1
        std::vector<uint8_t> index;                  // w * h palette indices; empty: a pattern from the position
    };

    uint8_t patternAt(int i, int x, int y) { return static_cast<uint8_t>((x * 3 + y * 5 + i) % 4); }

    Bytes gif(int W, int H, const std::vector<GifFrame>& frames)
    {
        Bytes b = { 'G', 'I', 'F', '8', '9', 'a' };
        put16(b, W);
        put16(b, H);
        b.push_back(0x81);                           // a global table of 4 entries
        b.push_back(0);
        b.push_back(0);
        for (const auto& c : kPalette)
            b.insert(b.end(), c, c + 3);
        const char* app = "NETSCAPE2.0";
        b.insert(b.end(), { 0x21, 0xFF, 11 });
        b.insert(b.end(), app, app + 11);
        b.insert(b.end(), { 3, 1, 0, 0, 0 });
        int fi = 0;
        for (const GifFrame& f : frames)
        {
            b.insert(b.end(), { 0x21, 0xF9, 4,
                                static_cast<uint8_t>((f.dispose << 2) | (f.transparent >= 0 ? 1 : 0)) });
            put16(b, f.delayCs);
            b.push_back(static_cast<uint8_t>(f.transparent >= 0 ? f.transparent : 0));
            b.push_back(0);
            b.push_back(0x2C);
            put16(b, f.x);
            put16(b, f.y);
            put16(b, f.w);
            put16(b, f.h);
            b.push_back(0);
            b.push_back(2);                          // LZW minimum code size
            Bytes data;
            uint32_t acc = 0;
            int bits = 0;
            const auto code = [&](uint32_t c) {
                acc |= c << bits;
                bits += 3;
                while (bits >= 8)
                {
                    data.push_back(static_cast<uint8_t>(acc & 0xff));
                    acc >>= 8;
                    bits -= 8;
                }
            };
            for (int y = 0; y < f.h; ++y)
                for (int x = 0; x < f.w; ++x)
                {
                    code(4);                             // clear
                    code(f.index.empty() ? patternAt(fi, x, y)
                                         : f.index[static_cast<std::size_t>(y) * static_cast<std::size_t>(f.w)
                                                   + static_cast<std::size_t>(x)]);
                }
            code(5);                                     // end of information
            if (bits > 0)
                data.push_back(static_cast<uint8_t>(acc & 0xff));
            for (std::size_t at = 0; at < data.size(); at += 255)
            {
                const std::size_t n = std::min<std::size_t>(255, data.size() - at);
                b.push_back(static_cast<uint8_t>(n));
                b.insert(b.end(), data.begin() + static_cast<std::ptrdiff_t>(at),
                         data.begin() + static_cast<std::ptrdiff_t>(at + n));
            }
            b.push_back(0);
            ++fi;
        }
        b.push_back(0x3B);
        return b;
    }

    // stb_image's compositing (media/Bitmap.h decodeAnimation): the first frame clears to transparent, or to the
    // background colour when it has no transparent index; a frame's disposal applies over its rectangle when the next
    // frame starts (2: the background, or transparent when the frame had a transparent index; 3: the last frame that
    // did not ask for 3, or the background before there is one); a transparent index leaves its pixel alone.
    std::vector<M::Bitmap> composite(int W, int H, const std::vector<GifFrame>& frames)
    {
        std::vector<M::Bitmap> out;
        std::vector<uint8_t> canvas(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 4u, 0), saved;
        const auto px = [&](std::vector<uint8_t>& c, int x, int y) {
            return c.data()
                   + (static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u;
        };
        for (std::size_t i = 0; i < frames.size(); ++i)
        {
            const GifFrame& f = frames[i];
            if (i == 0 && f.transparent < 0)
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                    {
                        uint8_t* p = px(canvas, x, y);
                        p[0] = kPalette[0][0];
                        p[1] = kPalette[0][1];
                        p[2] = kPalette[0][2];
                        p[3] = 255;
                    }
            if (i > 0)
            {
                const GifFrame& p = frames[i - 1];
                int dispose = p.dispose;
                if (dispose == 3 && saved.empty())
                    dispose = 2;
                for (int y = p.y; y < p.y + p.h && (dispose == 2 || dispose == 3); ++y)
                    for (int x = p.x; x < p.x + p.w; ++x)
                    {
                        uint8_t* d = px(canvas, x, y);
                        if (dispose == 3)
                        {
                            const uint8_t* s = px(saved, x, y);
                            d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = s[3];
                        }
                        else if (p.transparent < 0)
                            d[0] = kPalette[0][0], d[1] = kPalette[0][1], d[2] = kPalette[0][2], d[3] = 255;
                        else
                            d[0] = d[1] = d[2] = d[3] = 0;
                    }
            }
            for (int y = 0; y < f.h; ++y)
                for (int x = 0; x < f.w; ++x)
                {
                    const uint8_t idx = f.index.empty()
                                            ? patternAt(static_cast<int>(i), x, y)
                                            : f.index[static_cast<std::size_t>(y) * static_cast<std::size_t>(f.w)
                                                      + static_cast<std::size_t>(x)];
                    if (idx == f.transparent)
                        continue;
                    uint8_t* d = px(canvas, f.x + x, f.y + y);
                    d[0] = kPalette[idx][0], d[1] = kPalette[idx][1], d[2] = kPalette[idx][2], d[3] = 255;
                }
            M::Bitmap b;
            b.w = W;
            b.h = H;
            b.rgba = canvas;
            out.push_back(std::move(b));
            if (f.dispose != 3)
                saved = canvas;
        }
        return out;
    }

    // A deterministic mix of rectangles, disposals and transparency (xorshift32).
    std::vector<GifFrame> mixedFrames(int W, int H, int n, uint32_t seed)
    {
        std::vector<GifFrame> v;
        uint32_t s = seed;
        const auto next = [&s]() {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            return s;
        };
        for (int i = 0; i < n; ++i)
        {
            GifFrame f;
            f.w = 1 + static_cast<int>(next() % static_cast<uint32_t>(W / 2));
            f.h = 1 + static_cast<int>(next() % static_cast<uint32_t>(H / 2));
            f.x = static_cast<int>(next() % static_cast<uint32_t>(W - f.w + 1));
            f.y = static_cast<int>(next() % static_cast<uint32_t>(H - f.h + 1));
            f.dispose = static_cast<int>(next() % 4u);
            f.delayCs = 1 + static_cast<int>(next() % 20u);
            f.transparent = next() % 3u == 0 ? static_cast<int>(next() % 4u) : -1;
            v.push_back(std::move(f));
        }
        v[0].x = v[0].y = 0;                         // the first frame covers the canvas
        v[0].w = W;
        v[0].h = H;
        return v;
    }

    bool same(const M::Bitmap& a, const M::Bitmap& b) { return a.w == b.w && a.h == b.h && a.rgba == b.rgba; }

    // ---- Still pictures -----------------------------------------------------------------------------------------------
    Bytes bmp(int w, int h)                          // 24-bit, bottom-up, a pattern
    {
        const int row = (w * 3 + 3) / 4 * 4;
        Bytes b = { 'B', 'M' };
        put32(b, static_cast<uint32_t>(54 + row * h));
        put32(b, 0);
        put32(b, 54);
        put32(b, 40);
        put32(b, static_cast<uint32_t>(w));
        put32(b, static_cast<uint32_t>(h));
        put16(b, 1);
        put16(b, 24);
        put32(b, 0);
        put32(b, static_cast<uint32_t>(row * h));
        put32(b, 2835);
        put32(b, 2835);
        put32(b, 0);
        put32(b, 0);
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
                b.insert(b.end(), { static_cast<uint8_t>(x * 7 + y), static_cast<uint8_t>(y * 3), 200 });
            for (int k = w * 3; k < row; ++k)
                b.push_back(0);
        }
        return b;
    }

    void putBE32(Bytes& b, uint32_t v)
    {
        for (int i = 3; i >= 0; --i)
            b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }

    // A PNG header (IHDR) with a token IDAT: enough for its size and kind to be read, never enough to decode.
    Bytes pngHeader(int w, int h, int depth, int colour, int interlace)
    {
        Bytes b = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        putBE32(b, 13);
        b.insert(b.end(), { 'I', 'H', 'D', 'R' });
        putBE32(b, static_cast<uint32_t>(w));
        putBE32(b, static_cast<uint32_t>(h));
        b.insert(b.end(), { static_cast<uint8_t>(depth), static_cast<uint8_t>(colour), 0, 0,
                            static_cast<uint8_t>(interlace) });
        putBE32(b, 0);                               // CRC (stb_image does not check it)
        putBE32(b, 2);
        b.insert(b.end(), { 'I', 'D', 'A', 'T', 0x78, 0x01 });
        putBE32(b, 0);
        putBE32(b, 0);
        b.insert(b.end(), { 'I', 'E', 'N', 'D' });
        putBE32(b, 0);
        return b;
    }

    // A JPEG's SOI and frame header (SOF), progressive or baseline, components 1:1 or 4:2:0, then EOI.
    Bytes jpegHeader(int w, int h, bool progressive, int components, bool subsampled)
    {
        Bytes b = { 0xFF, 0xD8, 0xFF, static_cast<uint8_t>(progressive ? 0xC2 : 0xC0) };
        const int len = 8 + 3 * components;
        b.insert(b.end(), { static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len & 0xff), 8,
                            static_cast<uint8_t>(h >> 8), static_cast<uint8_t>(h & 0xff),
                            static_cast<uint8_t>(w >> 8), static_cast<uint8_t>(w & 0xff),
                            static_cast<uint8_t>(components) });
        for (int c = 0; c < components; ++c)
            b.insert(b.end(), { static_cast<uint8_t>(c + 1),
                                static_cast<uint8_t>(c == 0 && subsampled ? 0x22 : 0x11), 0 });
        b.insert(b.end(), { 0xFF, 0xD9 });
        return b;
    }

    // ---- SVG documents ------------------------------------------------------------------------------------------------
    std::string svgOf(int side, const std::string& body)
    {
        return "<svg xmlns='http://www.w3.org/2000/svg' width='" + std::to_string(side) + "' height='"
               + std::to_string(side) + "'>" + body + "</svg>";
    }

    std::string curves(int k, const char* paint)      // k canvas-high cubics in one path (the reviewer's bomb)
    {
        std::string d = "M0 0";
        for (int i = 0; i < k / 2; ++i)
            d += "c4096 0 4096 4096 0 4096c-4096 0-4096-4096 0-4096";
        return svgOf(4096, "<path d='" + d + "' " + paint + "/>");
    }

    std::string fan(int k)                            // k thin triangles that all cross each other
    {
        std::string d;
        for (int i = 0; i < k; ++i)
        {
            const int x = i * 4096 / k;
            d += "M" + std::to_string(x) + " 0L" + std::to_string(4096 - x) + " 4096L" + std::to_string(4097 - x)
                 + " 4096Z";
        }
        return svgOf(4096, "<path d='" + d + "' fill='#000'/>");
    }

    std::string rects(int k)                          // k one-pixel shapes
    {
        std::string s;
        for (int i = 0; i < k; ++i)
            s += "<rect x='" + std::to_string(i % 4096) + "' y='" + std::to_string(i / 4096)
                 + "' width='1' height='1'/>";
        return svgOf(4096, s);
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.media.budget", "", argc, argv);

    // ---- gif ----------------------------------------------------------------------------------------------------------
    {
        // The reviewer's bomb: 8192 x 8192, 4096 frames of one pixel, each disposed to the background. Only planned
        // (decoding it needs the 256 MB canvas): every frame is kept, at 64 px, for little work.
        std::vector<GifFrame> tiny(4096);
        for (int i = 0; i < 4096; ++i)
        {
            tiny[static_cast<std::size_t>(i)].x = i % 8192;
            tiny[static_cast<std::size_t>(i)].dispose = 2;
            tiny[static_cast<std::size_t>(i)].index = { 1 };
        }
        const Bytes bomb = gif(8192, 8192, tiny);
        M::AnimationPlan plan;
        std::string why;
        auto t0 = std::chrono::steady_clock::now();
        const bool planned = M::planAnimation(bomb, plan, &why);
        const double planSeconds = secondsSince(t0);
        std::printf("INFO     tiny-frame bomb (%zu bytes): read %d kept %d at %d x %d, work %.3g (budget %.3g), "
                    "planned in %.3f s\n", bomb.size(), plan.framesRead, plan.framesKept, plan.frameW, plan.frameH,
                    plan.work, static_cast<double>(M::kMaxAnimationWork), planSeconds);
        P.eq("gif.tiny_frames.planned", planned, 1);
        P.eq("gif.tiny_frames.all_kept", plan.framesRead == 4096 && plan.framesKept == 4096 && plan.step == 1, 1);
        P.eq("gif.tiny_frames.size", plan.frameW == 64 && plan.frameH == 64, 1);
        P.le("gif.tiny_frames.work_in_budget", plan.work, static_cast<double>(M::kMaxAnimationWork));
        // What v0.29.0's first decoder did: every frame a pass over the whole canvas (64 Mpx).
        P.ge("gif.tiny_frames.whole_canvas_work_was_over", 4096.0 * 8192.0 * 8192.0,
             64.0 * static_cast<double>(M::kMaxAnimationWork));
        P.le("gif.tiny_frames.plan_seconds", planSeconds, 2.0);

        // Every frame the whole 8192 x 8192 canvas: read only as far as fits.
        // Not encoded pixel by pixel (64 Mpx a frame): one pixel of data, which stb_image takes as a short frame.
        Bytes big = gif(8192, 8192, std::vector<GifFrame>(4096, GifFrame{}));
        {
            // Patch each descriptor's size to the whole canvas: the bytes after 0x2C are x, y, w, h (little-endian).
            int patched = 0;
            for (std::size_t i = 0; i + 9 < big.size(); ++i)
                if (big[i] == 0x2C && big[i - 1] == 0 && big[i - 8] == 0x21 && big[i - 7] == 0xF9)
                {
                    big[i + 5] = 0x00, big[i + 6] = 0x20, big[i + 7] = 0x00, big[i + 8] = 0x20;   // 8192
                    ++patched;
                }
            P.eq("gif.whole_frames.patched", patched, 4096);
        }
        t0 = std::chrono::steady_clock::now();
        const bool plannedWhole = M::planAnimation(big, plan, &why);
        std::printf("INFO     whole-canvas bomb: read %d of %d, kept %d at %d x %d, work %.3g\n", plan.framesRead,
                    plan.framesInFile, plan.framesKept, plan.frameW, plan.frameH, plan.work);
        P.eq("gif.whole_frames.planned", plannedWhole && plan.framesInFile == 4096, 1);
        P.eq("gif.whole_frames.cut", plan.framesRead >= 1 && plan.framesRead <= 8, 1);
        P.le("gif.whole_frames.work_in_budget", plan.work, static_cast<double>(M::kMaxAnimationWork));
        P.le("gif.whole_frames.plan_seconds", secondsSince(t0), 2.0);

        // The tiny-frame bomb at 2048 x 2048, decoded: before, each frame copied and resampled the whole canvas
        // (4096 x 4 Mpx twice: minutes); now only where it changed.
        std::vector<GifFrame> tiny2048(4096);
        for (int i = 0; i < 4096; ++i)
        {
            tiny2048[static_cast<std::size_t>(i)].x = i % 2048;
            tiny2048[static_cast<std::size_t>(i)].y = (i * 7) % 2048;
            tiny2048[static_cast<std::size_t>(i)].dispose = 1 + i % 3;
            tiny2048[static_cast<std::size_t>(i)].index = { static_cast<uint8_t>(1 + i % 3) };
        }
        const Bytes bomb2048 = gif(2048, 2048, tiny2048);
        M::Animation a;
        const int64_t cap2048 = int64_t{ 1024 } * 64 * 64;
        t0 = std::chrono::steady_clock::now();
        const bool decoded = M::decodeAnimation(bomb2048, a, &why, cap2048);
        const double decodeSeconds = secondsSince(t0);
        M::planAnimation(bomb2048, plan, &why, cap2048);
        std::printf("INFO     2048 x 2048 tiny-frame GIF: %zu frames kept of %d read (step %d), work %.3g, decoded in "
                    "%.3f s\n", a.frames.size(), a.sourceFrames, plan.step, plan.work, decodeSeconds);
        P.eq("gif.tiny_frames_2048.decoded", decoded && a.sourceFrames == 4096
                                                 && static_cast<int>(a.frames.size()) == plan.framesKept
                                                 && a.frames[0].w == 64, 1);
        P.le("gif.tiny_frames_2048.seconds", decodeSeconds, 10.0);

        // Incremental resampling and the incremental copy for "restore to previous": every frame against the
        // compositor above (unscaled) and against the whole canvas resampled (scaled, and decimated).
        const int W = 96, H = 80, N = 60;
        const std::vector<GifFrame> frames = mixedFrames(W, H, N, 0x9e3779b9u);
        const std::vector<M::Bitmap> want = composite(W, H, frames);
        const Bytes mixed = gif(W, H, frames);
        M::Animation full;
        const bool fullOk = M::decodeAnimation(mixed, full, &why);
        int bad = fullOk && full.frames.size() == want.size() ? 0 : -1;
        for (std::size_t i = 0; bad >= 0 && i < want.size(); ++i)
            bad += same(full.frames[i], want[i]) ? 0 : 1;
        P.eq("gif.mixed.composited", bad, 0);
        int delaysOk = fullOk ? 1 : 0;
        for (std::size_t i = 0; fullOk && i < frames.size(); ++i)
        {
            const int cs = frames[i].delayCs;
            delaysOk &= full.delaysMs[i] == (cs <= 1 ? 100 : cs * 10) ? 1 : 0;
        }
        P.eq("gif.mixed.delays", delaysOk, 1);
        for (const int64_t cap : { int64_t{ 60 } * 64 * 54, int64_t{ 30 } * 64 * 54, int64_t{ 7 } * 64 * 54 })
        {
            M::Animation s;
            const bool ok = M::decodeAnimation(mixed, s, &why, cap) && fullOk && !s.frames.empty();
            M::planAnimation(mixed, plan, &why, cap);
            int wrong = ok ? 0 : -1;
            for (std::size_t k = 0; ok && k < s.frames.size(); ++k)
            {
                const M::Bitmap whole = M::fitted(full.frames[k * static_cast<std::size_t>(plan.step)],
                                                  std::max(plan.frameW, plan.frameH));
                wrong += same(s.frames[k], whole) ? 0 : 1;
            }
            int sums = ok ? 1 : 0;
            for (std::size_t k = 0; ok && k < s.frames.size(); ++k)
            {
                int64_t sum = 0;
                for (std::size_t j = k * static_cast<std::size_t>(plan.step);
                     j < std::min(full.delaysMs.size(), (k + 1) * static_cast<std::size_t>(plan.step)); ++j)
                    sum += full.delaysMs[j];
                sums &= s.delaysMs[k] == sum ? 1 : 0;
            }
            const std::string key = "gif.mixed.cap_" + std::to_string(cap);
            std::printf("INFO     cap %lld: %zu frames of %d x %d, step %d\n", static_cast<long long>(cap),
                        s.frames.size(), plan.frameW, plan.frameH, plan.step);
            P.eq(key + ".scaled", ok && plan.frameW < W && s.frames[0].w == plan.frameW, 1);
            P.eq(key + ".resampled_exactly", wrong, 0);
            P.eq(key + ".delays_summed", sums, 1);
        }

        // Delays: 4096 frames of 655.35 s kept as one frame sum to more than an int holds.
        std::vector<GifFrame> slow(4096);
        for (GifFrame& f : slow)
        {
            f.delayCs = 65535;
            f.index = { 2 };
        }
        const Bytes slowGif = gif(64, 64, slow);
        M::Animation d;
        const bool slowOk = M::decodeAnimation(slowGif, d, &why, 64 * 64);
        P.eq("gif.delays.decoded", slowOk && d.frames.size() == 1 && d.sourceFrames == 4096, 1);
        P.eq("gif.delays.clamped", slowOk && !d.delaysMs.empty() ? d.delaysMs[0] : -1, M::kMaxAnimationDelayMs);

        // The fixtures still plan and decode as before (fg.media.decode has their texels).
        P.eq("gif.fixture.plan", M::planAnimation(F::gif_big, plan, &why) && plan.framesRead == plan.framesInFile
                                     && plan.work <= static_cast<double>(M::kMaxAnimationWork), 1);
        P.eq("gif.plan_refuses_png", M::planAnimation(F::png_rgb, plan, &why), 0);
    }

    // ---- still --------------------------------------------------------------------------------------------------------
    {
        std::string why;
        for (const auto& [w, h] : { std::pair{ 1, 4096 }, std::pair{ 4096, 1 }, std::pair{ 1, 300 } })
        {
            const Bytes b = bmp(w, h);
            const std::string key = "still." + std::to_string(w) + "x" + std::to_string(h);
            for (const int64_t cap : { int64_t{ 100 }, int64_t{ 1 } })
            {
                M::Animation a;
                const bool ok = M::decodeAnimation(b, a, &why, cap);
                const int64_t texels = ok && a.frames.size() == 1 ? int64_t{ a.frames[0].w } * a.frames[0].h : -1;
                P.eq(key + ".cap_" + std::to_string(cap) + ".decoded", ok && a.sourceW == w && a.sourceH == h, 1);
                P.le(key + ".cap_" + std::to_string(cap) + ".texels", static_cast<double>(texels),
                     static_cast<double>(cap));
                P.ge(key + ".cap_" + std::to_string(cap) + ".some", static_cast<double>(texels), 1.0);
            }
            M::Animation a;
            P.eq(key + ".uncapped_whole", M::decodeAnimation(b, a, &why) && a.frames[0].w == w && a.frames[0].h == h,
                 1);
        }
    }

    // ---- peak ---------------------------------------------------------------------------------------------------------
    {
        const auto refusedEarly = [&](const Bytes& b, const char* key) {
            M::Bitmap out;
            std::string why;
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok = M::decode(b, out, &why);
            const double s = secondsSince(t0);
            std::printf("INFO     %s: %s (%.4f s)\n", key, why.c_str(), s);
            P.eq(std::string(key) + ".refused", !ok && out.empty()
                                                    && why.find("too large to decode") != std::string::npos, 1);
            P.le(std::string(key) + ".seconds", s, 0.5);
        };
        refusedEarly(pngHeader(8192, 8192, 16, 6, 0), "peak.png16_8192");                // 16 B/px: 1 GB
        refusedEarly(pngHeader(5800, 5800, 16, 6, 0), "peak.png16_over_32mpx");
        refusedEarly(pngHeader(7400, 7400, 8, 6, 1), "peak.png8_interlaced");             // 14 B/px
        refusedEarly(pngHeader(5000, 5000, 16, 2, 1), "peak.png16_interlaced");           // 28 B/px
        refusedEarly(jpegHeader(6600, 6600, true, 3, false), "peak.jpeg_progressive_444");
        refusedEarly(jpegHeader(6000, 6000, true, 4, false), "peak.jpeg_progressive_cmyk");
        // Under the bound: not refused for its size (the token data then fails to decode, natively only: stb_image
        // may reserve the rows first, which node's memory need not hold).
#if !defined(__EMSCRIPTEN__)
        const auto notForSize = [&](const Bytes& b, const char* key) {
            M::Bitmap out;
            std::string why;
            const bool ok = M::decode(b, out, &why);
            std::printf("INFO     %s: %s\n", key, ok ? "decoded" : why.c_str());
            P.eq(std::string(key) + ".not_refused_for_size", why.find("too large") == std::string::npos, 1);
        };
        notForSize(pngHeader(8192, 8192, 8, 6, 0), "peak.png8_8192");
        notForSize(pngHeader(5792, 5792, 16, 6, 0), "peak.png16_32mpx");
        notForSize(jpegHeader(7680, 7680, true, 3, true), "peak.jpeg_progressive_420_59mpx");
        notForSize(jpegHeader(8192, 8192, false, 4, false), "peak.jpeg_baseline_cmyk_64mpx");
#endif
        // Ordinary pictures decode as ever (fg.media.decode checks their texels).
        M::Bitmap out;
        P.eq("peak.fixture_png16", M::decode(F::png_gray16, out) && !out.empty(), 1);
        P.eq("peak.fixture_interlaced", M::decode(F::png_interlaced, out) && !out.empty(), 1);
        P.eq("peak.fixture_progressive", M::decode(F::jpeg_progressive, out) && !out.empty(), 1);
        P.eq("peak.bound", M::kMaxDecodeBytes == M::kMaxDecodePixels * 8 ? 1 : 0, 1);
    }

    // ---- svg ----------------------------------------------------------------------------------------------------------
    {
        const auto refusedFast = [&](const std::string& text, const char* key) {
            std::string why;
            const auto t0 = std::chrono::steady_clock::now();
            const M::SvgDocument doc = M::SvgDocument::parse(text, &why);
            const double s = secondsSince(t0);
            std::printf("INFO     %s (%zu bytes): %s (%.4f s)\n", key, text.size(), why.c_str(), s);
            P.eq(std::string(key) + ".refused", !doc && why.find("too complex") != std::string::npos, 1);
            P.le(std::string(key) + ".seconds", s, 1.0);
        };
        const auto accepted = [&](const std::string& text, const char* key) {
            std::string why;
            const M::SvgDocument doc = M::SvgDocument::parse(text, &why);
            std::printf("INFO     %s (%zu bytes): work %.3g\n", key, text.size(), doc.estimatedWork());
            M::Bitmap b;
            P.eq(std::string(key) + ".accepted", static_cast<bool>(doc) && doc.estimatedWork() > 0.0
                                                     && doc.estimatedWork() <= static_cast<double>(M::kMaxSvgWork)
                                                     && doc.rasterise(64, 64, b), 1);
        };
        refusedFast(curves(2000, "fill='#000' stroke='#f00' stroke-width='40'"), "svg.curves_2000");
        refusedFast(curves(2000, "fill='#000'"), "svg.curves_2000_fill");
        refusedFast(curves(1000, "fill='none' stroke='#f00' stroke-width='40'"), "svg.curves_1000_stroke");
        accepted(curves(100, "fill='#000'"), "svg.curves_100_fill");
        refusedFast(fan(4000), "svg.fan_4000");
        accepted(fan(500), "svg.fan_500");
        refusedFast(rects(4000), "svg.shapes_4000");
        accepted(rects(1000), "svg.shapes_1000");
        // A round-joined stroke 1e6 wide: narrowed to twice the diagonal of canvas and shape, the same pixels.
        const std::string wide = svgOf(100, "<path d='M10 10 L90 10 L90 90 L10 90' fill='none' stroke='#f00' "
                                            "stroke-width='1000000' stroke-linejoin='round' stroke-linecap='round'/>");
        const std::string fit = svgOf(100, "<path d='M10 10 L90 10 L90 90 L10 90' fill='none' stroke='#f00' "
                                           "stroke-width='282' stroke-linejoin='round' stroke-linecap='round'/>");
        accepted(wide, "svg.wide_stroke");
        const M::SvgDocument w1 = M::SvgDocument::parse(wide), w2 = M::SvgDocument::parse(fit);
        M::Bitmap b1, b2;
        const bool both = w1 && w2 && w1.rasterise(50, 50, b1) && w2.rasterise(50, 50, b2);
        int covered = both ? 0 : -1;
        for (std::size_t i = 3; both && i < b1.rgba.size(); i += 4)
            covered += b1.rgba[i] == 255 && b1.rgba[i - 3] == 255 ? 1 : 0;
        P.eq("svg.wide_stroke.covers_canvas", covered, 50 * 50);
        P.eq("svg.wide_stroke.as_any_covering_width", both && same(b1, b2), 1);
        double most = 0.0;
        for (const auto& f : F::all)
            if (M::sniff(f.bytes) == M::Format::svg)
            {
                const M::SvgDocument doc = M::SvgDocument::parse(f.bytes);
                most = std::max(most, doc ? doc.estimatedWork() : 1e30);
            }
        std::printf("INFO     fixtures: the most work %.3g\n", most);
        P.le("svg.fixtures_far_below", most, static_cast<double>(M::kMaxSvgWork) / 64.0);
    }

    return P.finish();
}

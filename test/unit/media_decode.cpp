// FUNKGUI_TEST name=fg.media.decode timeout=300 gpu=0
//
// fg.media.decode (v0.29.0; media/Bitmap.h): sniffing and decoding every format of the vendored decoders, fitted() and
// GIF animations. Plain C++ with no GPU, no file: the fixtures are bytes (test/unit/media_fixtures.h, written by
// tools/media/make_fixtures.py, whose pattern functions are repeated here). Every configuration, natively and under
// node. Spec rows only.
//
// - sniff.*: each fixture's format by its first bytes; text and bytes that are no format; formatName.
// - png.* / bmp.* / pnm.*: exact texels (RGB, RGBA, palette with tRNS, 16-bit grey's high byte, Adam7 interlaced).
// - jpeg.*: baseline and progressive within a tolerance of the 8 x 8 blocks' colours.
// - gif.*: decode() takes the first frame; decodeAnimation(): frame count, the clamped delays, the loop counts
//   (forever, "twice" = 3 plays, none = once), the composited texels of every frame (transparency over the cleared
//   canvas, restore to background, restore to previous), a still picture as one frame, the texel cap (decimation
//   with the delays summed, scaling to a lower cap).
// - fitted.*: an exact 2 x 2 box, premultiplied averaging (no bleed), fractional coverage, the aspect, a copy when it
//   fits.
// - caps.*: headers that claim more than kMaxDecodeSide / kMaxDecodePixels are refused before decoding.

#include "media_fixtures.h"

#include <funkgui/media/Bitmap.h>
#include <funkgui/test/Harness.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace M = funkgui::media;
namespace F = media_fixtures;

namespace
{
    struct Rgba
    {
        int r, g, b, a;
    };

    Rgba at(const M::Bitmap& b, int x, int y)
    {
        const uint8_t* p = b.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(b.w)
                                            + static_cast<std::size_t>(x)) * 4u;
        return { p[0], p[1], p[2], p[3] };
    }

    bool is(const M::Bitmap& b, int x, int y, Rgba want, int tol = 0)
    {
        if (x < 0 || y < 0 || x >= b.w || y >= b.h)
            return false;
        const Rgba g = at(b, x, y);
        const bool ok = std::abs(g.r - want.r) <= tol && std::abs(g.g - want.g) <= tol && std::abs(g.b - want.b) <= tol
                        && std::abs(g.a - want.a) <= tol;
        if (!ok)
            std::printf("INFO     (%d, %d) = %d %d %d %d, want %d %d %d %d (tol %d)\n", x, y, g.r, g.g, g.b, g.a, want.r,
                        want.g, want.b, want.a, tol);
        return ok;
    }

    // tools/media/make_fixtures.py's patterns.
    Rgba rgbPattern(int x, int y) { return { x * 36 % 256, y * 50 % 256, (x + y) * 20 % 256, 255 }; }
    Rgba rgbaPattern(int x, int y)
    {
        return { x * 40 % 256, 255 - y * 60, (x * y * 17) % 256, (x * 40 + y * 10 + 15) % 256 };
    }

    // Every texel of b against f(x, y); the count of those that differ.
    template <typename Fn> int mismatches(const M::Bitmap& b, int w, int h, Fn f, int tol = 0)
    {
        if (b.w != w || b.h != h || b.empty())
            return -1;
        int bad = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (!is(b, x, y, f(x, y), tol) && ++bad > 4)
                    return bad;
        return bad;
    }

    M::Bitmap make(int w, int h, std::vector<Rgba> texels)
    {
        M::Bitmap b;
        b.w = w;
        b.h = h;
        for (const Rgba& t : texels)
            for (const int c : { t.r, t.g, t.b, t.a })
                b.rgba.push_back(static_cast<uint8_t>(c));
        return b;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.media.decode", "", argc, argv);

    // ---- sniff --------------------------------------------------------------------------------------------------------
    {
        const struct
        {
            const char* key;
            std::span<const uint8_t> bytes;
            M::Format want;
        } rows[] = {
            { "sniff.png", F::png_rgb, M::Format::png },           { "sniff.png_interlaced", F::png_interlaced, M::Format::png },
            { "sniff.jpeg", F::jpeg_baseline, M::Format::jpeg },   { "sniff.jpeg_progressive", F::jpeg_progressive, M::Format::jpeg },
            { "sniff.gif", F::gif_anim_forever, M::Format::gif },  { "sniff.bmp", F::bmp_rgb, M::Format::bmp },
            { "sniff.pnm", F::pnm_p6, M::Format::pnm },            { "sniff.svg", F::svg_shapes, M::Format::svg },
            { "sniff.svg_xml_prolog", F::svg_path, M::Format::svg },
        };
        for (const auto& r : rows)
            P.eq(r.key, static_cast<int>(M::sniff(r.bytes)), static_cast<int>(r.want));
        const std::string bom = "\xEF\xBB\xBF  \n<svg width='1' height='1'/>";
        P.eq("sniff.svg_bom", static_cast<int>(M::sniff({ reinterpret_cast<const uint8_t*>(bom.data()), bom.size() })),
             static_cast<int>(M::Format::svg));
        const std::string html = "<html><body>no</body></html>", text = "hello", riff = "RIFF\x10\0\0\0WEBPVP8 ";
        const auto sp = [](const std::string& s) { return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
        P.eq("sniff.html_is_unknown", static_cast<int>(M::sniff(sp(html))), static_cast<int>(M::Format::unknown));
        P.eq("sniff.text_is_unknown", static_cast<int>(M::sniff(sp(text))), static_cast<int>(M::Format::unknown));
        P.eq("sniff.webp_is_unknown", static_cast<int>(M::sniff(sp(riff))), static_cast<int>(M::Format::unknown));
        P.eq("sniff.empty_is_unknown", static_cast<int>(M::sniff({})), static_cast<int>(M::Format::unknown));
        P.eq("sniff.short_png_is_unknown", static_cast<int>(M::sniff(F::png_rgb.first(4))), static_cast<int>(M::Format::unknown));
        P.eq("sniff.names", std::string(M::formatName(M::Format::jpeg)) == "jpeg"
                                && std::string(M::formatName(M::Format::svg)) == "svg"
                                && std::string(M::formatName(M::Format::unknown)) == "unknown", 1);
        M::Bitmap b;
        std::string why;
        P.eq("sniff.unknown_refused", M::decode(sp(text), b, &why) == false && b.empty() && !why.empty(), 1);
        std::printf("INFO     unknown: %s\n", why.c_str());
    }

    // ---- lossless formats: exact texels -------------------------------------------------------------------------------
    {
        M::Bitmap b;
        std::string why;
        P.eq("png.rgb", M::decode(F::png_rgb, b, &why) ? mismatches(b, 7, 5, rgbPattern) : -2, 0);
        P.eq("png.rgba", M::decode(F::png_rgba, b, &why) ? mismatches(b, 6, 4, rgbaPattern) : -2, 0);
        const Rgba pal[4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 250, 250, 250, 128 } };
        P.eq("png.palette_trns", M::decode(F::png_palette, b, &why)
                                     ? mismatches(b, 5, 3, [&](int x, int y) { return pal[(x + y) % 4]; }) : -2, 0);
        P.eq("png.gray16_high_byte", M::decode(F::png_gray16, b, &why) ? mismatches(b, 4, 3, [](int x, int y) {
                                         const int v = ((x * 16411 + y * 5003) % 65536) >> 8;
                                         return Rgba{ v, v, v, 255 };
                                     }) : -2, 0);
        P.eq("png.interlaced", M::decode(F::png_interlaced, b, &why) ? mismatches(b, 9, 9, rgbPattern) : -2, 0);
        P.eq("bmp.rgb", M::decode(F::bmp_rgb, b, &why) ? mismatches(b, 5, 3, rgbPattern) : -2, 0);
        P.eq("pnm.p6", M::decode(F::pnm_p6, b, &why) ? mismatches(b, 3, 2, rgbPattern) : -2, 0);
    }

    // ---- JPEG: within a tolerance --------------------------------------------------------------------------------------
    {
        const Rgba blocks[4] = { { 200, 40, 40, 255 }, { 40, 200, 40, 255 }, { 40, 40, 200, 255 }, { 220, 220, 60, 255 } };
        const auto want = [&](int x, int y) { return blocks[(y / 8) * 2 + x / 8]; };
        M::Bitmap b;
        P.eq("jpeg.baseline", M::decode(F::jpeg_baseline, b) ? mismatches(b, 16, 16, want, 6) : -2, 0);
        P.eq("jpeg.progressive", M::decode(F::jpeg_progressive, b) ? mismatches(b, 16, 16, want, 6) : -2, 0);
    }

    // ---- GIF -----------------------------------------------------------------------------------------------------------
    {
        const Rgba clear{ 0, 0, 0, 0 }, red{ 255, 0, 0, 255 }, green{ 0, 255, 0, 255 }, blue{ 0, 0, 255, 255 },
                   white{ 255, 255, 255, 255 };
        // The frames as composited (tools/media/make_fixtures.py anim_frames).
        const auto f0 = [&](int x, int y) { return x == 0 && y == 0 ? clear : red; };
        const auto f1 = [&](int x, int y) {
            if (y >= 1 && y <= 2 && x >= 2 && x <= 4 && !(x == 3 && y == 1))
                return green;
            return f0(x, y);
        };
        const auto f2 = [&](int x, int y) {
            if (x >= 5 && x <= 6 && y >= 3 && y <= 4)
                return blue;
            if (y >= 1 && y <= 2 && x >= 2 && x <= 4)
                return clear;                                    // frame 1 restored to the (transparent) background
            return f0(x, y);
        };
        const auto f3 = [&](int x, int y) {
            if (y == 5)
                return white;
            if (x >= 5 && x <= 6 && y >= 3 && y <= 4)
                return red;                                      // frame 2 restored to the previous picture
            return f2(x, y);
        };
        const auto f4 = [&](int x, int y) { return x == 7 && y == 0 ? blue : f3(x, y); };

        M::Bitmap first;
        P.eq("gif.decode_first_frame", M::decode(F::gif_anim_forever, first) ? mismatches(first, 8, 6, f0) : -2, 0);

        M::Animation a;
        std::string why;
        const bool ok = M::decodeAnimation(F::gif_anim_forever, a, &why);
        if (!ok)
            std::printf("INFO     %s\n", why.c_str());
        P.eq("gif.anim_decoded", ok, 1);
        P.eq("gif.frame_count", static_cast<int64_t>(a.frames.size()), 5);
        P.eq("gif.source_frames", a.sourceFrames, 5);
        P.eq("gif.source_size", a.sourceW * 1000 + a.sourceH, 8006);
        const int delays[5] = { 100, 100, 250, 100, 20 };
        bool delaysOk = a.delaysMs.size() == 5;
        for (std::size_t i = 0; delaysOk && i < 5; ++i)
            delaysOk = a.delaysMs[i] == delays[i];
        P.eq("gif.delays_clamped", delaysOk, 1);
        P.eq("gif.loops_forever", a.loops, 0);
        if (a.frames.size() == 5)
        {
            P.eq("gif.frame0", mismatches(a.frames[0], 8, 6, f0), 0);
            P.eq("gif.frame1_transparent_pixel", mismatches(a.frames[1], 8, 6, f1), 0);
            P.eq("gif.frame2_restore_background", mismatches(a.frames[2], 8, 6, f2), 0);
            P.eq("gif.frame3_restore_previous", mismatches(a.frames[3], 8, 6, f3), 0);
            P.eq("gif.frame4", mismatches(a.frames[4], 8, 6, f4), 0);
        }
        M::Animation twice, once;
        P.eq("gif.loops_twice_is_three_plays", M::decodeAnimation(F::gif_anim_twice, twice) ? twice.loops : -1, 3);
        P.eq("gif.no_netscape_plays_once", M::decodeAnimation(F::gif_anim_once, once) ? once.loops : -1, 1);

        M::Animation still;
        P.eq("gif.still_is_one_frame", M::decodeAnimation(F::png_rgb, still) && still.frames.size() == 1
                                           && still.loops == 1 && still.delaysMs.size() == 1
                                           && mismatches(still.frames[0], 7, 5, rgbPattern) == 0, 1);

        // The cap: 10 frames of 96 x 64. A cap of 3 frames at 64 x 43 (kMinAnimationSide) keeps that size and every
        // 4th frame, the dropped delays (frame i: (i + 1) * 10 ms, the first clamped to 100) added to the frame before.
        M::Animation big;
        P.eq("gif.cap_decoded", M::decodeAnimation(F::gif_big, big, &why, 64 * 43 * 3), 1);
        P.eq("gif.cap_decimated_frames", static_cast<int64_t>(big.frames.size()), 3);
        P.eq("gif.cap_min_side", big.frames.empty() ? 0 : big.frames[0].w * 1000 + big.frames[0].h, 64043);
        P.eq("gif.cap_source_frames", big.sourceFrames, 10);
        P.eq("gif.cap_delays_summed", big.delaysMs.size() == 3 && big.delaysMs[0] == 190 && big.delaysMs[1] == 260
                                          && big.delaysMs[2] == 190, 1);
        const Rgba pal[4] = { red, green, blue, white };
        // (frames 0, 4 and 8: (i % 4) + 1 is red for each.)
        P.eq("gif.cap_kept_frames", big.frames.size() == 3 && is(big.frames[0], 10, 10, pal[0])
                                        && is(big.frames[1], 10, 10, pal[0]) && is(big.frames[2], 10, 10, pal[0]), 1);
        M::Animation all;
        P.eq("gif.uncapped_all_frames", M::decodeAnimation(F::gif_big, all) && all.frames.size() == 10
                                            && all.frames[1].w == 96 && all.frames[1].h == 64 && is(all.frames[1], 0, 0, green)
                                            && is(all.frames[3], 95, 63, white), 1);
        // A cap above the minimum: every frame kept, scaled by sqrt(cap / total) to 79 x 53 (10 * 79 * 53 <= cap).
        M::Animation scaled;
        P.eq("gif.cap_scaled", M::decodeAnimation(F::gif_big, scaled, nullptr, 10 * 80 * 53)
                                   && scaled.frames.size() == 10 && scaled.frames[0].w == 79 && scaled.frames[0].h == 53
                                   && is(scaled.frames[2], 40, 30, blue) && scaled.delaysMs[9] == 100, 1);
    }

    // ---- fitted -------------------------------------------------------------------------------------------------------
    {
        const M::Bitmap four = make(4, 2, { { 0, 0, 0, 255 }, { 100, 50, 0, 255 }, { 10, 10, 10, 255 }, { 30, 30, 30, 255 },
                                            { 200, 100, 0, 255 }, { 100, 50, 0, 255 }, { 50, 50, 50, 255 }, { 70, 70, 70, 255 } });
        const M::Bitmap half = M::fitted(four, 2);
        P.eq("fitted.box_2x2", half.w == 2 && half.h == 1 && is(half, 0, 0, { 100, 50, 0, 255 }) && is(half, 1, 0, { 40, 40, 40, 255 }), 1);
        const M::Bitmap mixed = make(2, 2, { { 255, 0, 0, 255 }, { 0, 255, 0, 0 }, { 0, 255, 0, 0 }, { 255, 0, 0, 255 } });
        P.eq("fitted.premultiplied_no_bleed", is(M::fitted(mixed, 1), 0, 0, { 255, 0, 0, 128 }), 1);
        const M::Bitmap three = make(3, 1, { { 0, 0, 0, 255 }, { 150, 150, 150, 255 }, { 30, 60, 90, 255 } });
        const M::Bitmap two = M::fitted(three, 2);
        P.eq("fitted.fractional_coverage", two.w == 2 && two.h == 1 && is(two, 0, 0, { 50, 50, 50, 255 })
                                               && is(two, 1, 0, { 70, 90, 110, 255 }), 1);
        M::Bitmap wide;
        wide.w = 1000;
        wide.h = 3;
        wide.rgba.assign(1000u * 3u * 4u, 200);
        const M::Bitmap w2 = M::fitted(wide, 100);
        P.eq("fitted.aspect_and_min_side", w2.w * 1000 + w2.h, 100 * 1000 + 1);
        P.eq("fitted.uniform_stays", is(w2, 50, 0, { 200, 200, 200, 200 }), 1);
        const M::Bitmap same = M::fitted(three, 3);
        P.eq("fitted.copy_when_it_fits", same.w == 3 && same.rgba == three.rgba, 1);
        P.eq("fitted.empty", M::fitted(M::Bitmap{}, 4).empty(), 1);
    }

    // ---- caps: headers claiming too much are refused before decoding ------------------------------------------------
    {
        // PNG IHDR at bytes 16..23 (width, height big-endian); stb_image does not check the CRC.
        std::vector<uint8_t> png(F::png_rgb.begin(), F::png_rgb.end());
        const auto setBe = [&](std::size_t at, uint32_t v) {
            png[at] = static_cast<uint8_t>(v >> 24);
            png[at + 1] = static_cast<uint8_t>(v >> 16);
            png[at + 2] = static_cast<uint8_t>(v >> 8);
            png[at + 3] = static_cast<uint8_t>(v);
        };
        setBe(16, 16000);
        setBe(20, 16000);
        M::Bitmap b;
        std::string why;
        P.eq("caps.png_too_many_pixels", M::decode(png, b, &why) == false && b.empty(), 1);
        std::printf("INFO     %s\n", why.c_str());
        setBe(16, 100000);
        setBe(20, 1);
        P.eq("caps.png_side_too_long", M::decode(png, b, &why) == false && b.empty(), 1);
        std::printf("INFO     %s\n", why.c_str());
        std::vector<uint8_t> gif(F::gif_anim_forever.begin(), F::gif_anim_forever.end());
        gif[6] = gif[7] = gif[8] = gif[9] = 0xFF;                // 65535 x 65535
        M::Animation a;
        P.eq("caps.gif_too_large", M::decodeAnimation(gif, a, &why) == false && a.frames.empty(), 1);
        P.eq("caps.gif_first_frame_too_large", M::decode(gif, b) == false, 1);
    }

    return P.finish();
}

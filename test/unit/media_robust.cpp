// FUNKGUI_TEST name=fg.media.robust timeout=600 gpu=0
//
// fg.media.robust (v0.29.0; media/Bitmap.h "Hostile input"): every fixture (test/unit/media_fixtures.h) cut at many
// lengths and with bytes flipped by a deterministic PRNG (xorshift32, fixed seeds), plus each format's magic followed by
// random bytes, goes through decode(), decodeAnimation() and (for SVG) SvgDocument::parse() and rasterise(). Each must
// return false or a sane result: a size within the caps, as many texels as the size says, frames of one size within
// the texel cap with a delay each. A crash, a hang (the timeout) or an over-allocation fails the test. Every
// configuration, natively and under node. Spec rows only: per fixture, the count of insane results (0) and, as an
// INFO line, how many inputs decoded.

#include "media_fixtures.h"

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Bitmap.h>
#include <funkgui/media/Svg.h>
#include <funkgui/test/Harness.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace T = funkgui::test;
namespace M = funkgui::media;
namespace F = media_fixtures;

namespace
{
    struct Rng
    {
        uint32_t s;
        uint32_t next() noexcept
        {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            return s;
        }
        uint32_t below(uint32_t n) noexcept { return n == 0 ? 0 : next() % n; }
    };

    bool sane(const M::Bitmap& b)
    {
        return b.w >= 1 && b.h >= 1 && b.w <= M::kMaxDecodeSide && b.h <= M::kMaxDecodeSide
               && static_cast<int64_t>(b.w) * b.h <= M::kMaxDecodePixels
               && b.rgba.size() == static_cast<std::size_t>(b.w) * static_cast<std::size_t>(b.h) * 4u;
    }

    struct Tally
    {
        int inputs = 0, decoded = 0, animated = 0, svgs = 0, insane = 0;
    };

    void run(std::span<const uint8_t> in, Tally& t)
    {
        ++t.inputs;
        M::Bitmap b;
        std::string why;
        if (M::decode(in, b, &why))
        {
            ++t.decoded;
            t.insane += sane(b) ? 0 : 1;
        }
        else if (!b.empty() || why.empty())
            ++t.insane;                                          // a failure leaves out empty and says why
        M::Animation a;
        if (M::decodeAnimation(in, a))
        {
            ++t.animated;
            bool ok = !a.frames.empty() && a.frames.size() == a.delaysMs.size() && a.loops >= 0;
            int64_t texels = 0;
            for (const M::Bitmap& f : a.frames)
            {
                ok = ok && sane(f) && f.w == a.frames[0].w && f.h == a.frames[0].h && f.w <= funkgui::images::kMaxSide
                     && f.h <= funkgui::images::kMaxSide;
                texels += static_cast<int64_t>(f.w) * f.h;
            }
            for (const int d : a.delaysMs)
                ok = ok && d >= 0;
            ok = ok && texels <= M::kMaxAnimationTexels;
            t.insane += ok ? 0 : 1;
        }
        if (M::sniff(in) == M::Format::svg)
        {
            const M::SvgDocument doc = M::SvgDocument::parse(in);
            if (doc)
            {
                ++t.svgs;
                M::Bitmap r;
                const bool ok = doc.width() > 0.0f && doc.height() > 0.0f && doc.rasterise(48, 48, r) && sane(r)
                                && r.w == 48 && doc.rasterise(3, 200, r) && r.h == 200;
                t.insane += ok ? 0 : 1;
            }
        }
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.media.robust", "", argc, argv);
    const int mutants = P.quick() ? 40 : 1000;
    const int maxCuts = P.quick() ? 200 : 2000;
    Tally total;
    uint32_t seed = 0x9e3779b9u;
    for (const F::Named& fx : F::all)
    {
        Tally t;
        const std::size_t n = fx.bytes.size();
        // Truncated: every length when short, else maxCuts lengths spread over the file.
        const std::size_t step = n <= static_cast<std::size_t>(maxCuts) ? 1u : n / static_cast<std::size_t>(maxCuts);
        for (std::size_t len = 0; len < n; len += step)
        {
            const std::vector<uint8_t> cut(fx.bytes.begin(), fx.bytes.begin() + static_cast<std::ptrdiff_t>(len));
            run(cut, t);
        }
        // Flipped: 1..8 bytes xored with a non-zero value; half the mutants also cut at a random length.
        Rng rng{ seed += 0x6d2b79f5u };
        for (int m = 0; m < mutants; ++m)
        {
            std::vector<uint8_t> v(fx.bytes.begin(), fx.bytes.end());
            const int flips = 1 + static_cast<int>(rng.below(8));
            for (int f = 0; f < flips; ++f)
                v[rng.below(static_cast<uint32_t>(v.size()))] ^= static_cast<uint8_t>(1u + rng.below(255));
            if ((m & 1) != 0)
                v.resize(1u + rng.below(static_cast<uint32_t>(v.size())));
            run(v, t);
        }
        std::printf("INFO     %-18s inputs %5d decoded %5d animations %5d svgs %5d insane %d\n", fx.name, t.inputs,
                    t.decoded, t.animated, t.svgs, t.insane);
        P.eq(std::string("robust.") + fx.name, t.insane, 0);
        total.inputs += t.inputs;
        total.insane += t.insane;
    }

    // Each format's magic, then random bytes.
    {
        const std::string_view magics[] = { std::string_view("\x89PNG\r\n\x1a\n", 8), std::string_view("\xFF\xD8\xFF", 3),
                                            "GIF89a", "GIF87a", "BM", "P6\n", "P5 ", "<svg ", "<?xml?><svg>" };
        Tally t;
        Rng rng{ 0x12345678u };
        for (const std::string_view magic : magics)
            for (int i = 0; i < mutants; ++i)
            {
                std::vector<uint8_t> v(magic.begin(), magic.end());
                const uint32_t extra = rng.below(i % 3 == 0 ? 64u : 2048u);
                for (uint32_t k = 0; k < extra; ++k)
                    v.push_back(static_cast<uint8_t>(rng.next() >> 24));
                run(v, t);
            }
        std::printf("INFO     magic+random       inputs %5d decoded %5d animations %5d svgs %5d insane %d\n", t.inputs,
                    t.decoded, t.animated, t.svgs, t.insane);
        P.eq("robust.magic_random", t.insane, 0);
        total.inputs += t.inputs;
    }
    P.ge("robust.inputs", total.inputs, P.quick() ? 1000 : 10000);
    return P.finish();
}

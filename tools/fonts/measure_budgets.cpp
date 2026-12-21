// tools/fonts/measure_budgets.py's measuring half (not part of the build): per face, what its glyphs need of the
// budgets in src/text/TrueType.h, and the CFF step count cross-check against stb_truetype's own interpreter.
#include "TrueType.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace funkgui::detail
{
    long long csops();                               // stb_truetype's counting-pass steps so far (TrueTypeCounted.cpp)
}

int main(int argc, char** argv)
{
    using funkgui::detail::TrueTypeFace;
    long long mismatches = 0, checked = 0;
    TrueTypeFace::Cost all{};
    for (int a = 1; a < argc; ++a)
    {
        std::ifstream in(argv[a], std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
        TrueTypeFace f;
        std::string why;
        if (!f.open(bytes, 0, why))
        {
            std::printf("refused %s: %s\n", argv[a], why.c_str());
            continue;
        }
        const float scale = 48.0f / static_cast<float>(f.ascender() - f.descender());
        TrueTypeFace::Cost mx{};
        int refused = 0;
        for (int g = 0; g < f.glyphCount(); ++g)
        {
            TrueTypeFace::Cost c;
            const long long before = funkgui::detail::csops();
            const bool ok = f.cost(static_cast<uint32_t>(g), scale, c);
            const long long steps = funkgui::detail::csops() - before;
            if (f.isCff() && ok)
            {
                ++checked;
                if (steps != c.ops && ++mismatches <= 20)
                    std::printf("MISMATCH %s glyph %d: cffOps %lld, stb_truetype %lld\n", argv[a], g,
                                static_cast<long long>(c.ops), steps);
            }
            const bool over = !ok || c.edges > TrueTypeFace::kMaxEdges || c.span > TrueTypeFace::kMaxEdgeSpan;
            refused += over ? 1 : 0;
            if (over)
                continue;
            mx.ops = std::max(mx.ops, c.ops);
            mx.points = std::max(mx.points, c.points);
            mx.components = std::max(mx.components, c.components);
            mx.vertices = std::max(mx.vertices, c.vertices);
            mx.edges = std::max(mx.edges, c.edges);
            mx.span = std::max(mx.span, c.span);
        }
        all.ops = std::max(all.ops, mx.ops);
        all.points = std::max(all.points, mx.points);
        all.components = std::max(all.components, mx.components);
        all.vertices = std::max(all.vertices, mx.vertices);
        all.edges = std::max(all.edges, mx.edges);
        all.span = std::max(all.span, mx.span);
        std::printf("%-3s steps %6lld points %6lld components %4lld vertices %6lld edges %6lld span %8lld refused %d "
                    "kerning over cap %d glyphs %6d '%s' %s\n",
                    f.isCff() ? "CFF" : "TT", static_cast<long long>(mx.ops), static_cast<long long>(mx.points),
                    static_cast<long long>(mx.components), static_cast<long long>(mx.vertices),
                    static_cast<long long>(mx.edges), static_cast<long long>(mx.span), refused,
                    static_cast<int>(f.kerningOverBudget()), f.glyphCount(), f.family().c_str(), argv[a]);
    }
    std::printf("largest: steps %lld points %lld components %lld vertices %lld edges %lld span %lld\n",
                static_cast<long long>(all.ops), static_cast<long long>(all.points),
                static_cast<long long>(all.components), static_cast<long long>(all.vertices),
                static_cast<long long>(all.edges), static_cast<long long>(all.span));
    std::printf("CFF cross-check: %lld glyphs, %lld where cffOps and stb_truetype differ\n", checked, mismatches);
    return mismatches == 0 ? 0 : 1;
}

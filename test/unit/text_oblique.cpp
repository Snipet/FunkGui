// FUNKGUI_TEST name=fg.text.oblique timeout=120 gpu=0
//
// fg.text.oblique (v0.30.0, text/Fonts.h oblique()): the slanted version of a face, for a loaded one and for the
// bundled one. Plain C++ with no GPU: every configuration. Spec rows only.
//
// - id.*: the same id each time, an oblique face its own oblique, 0 for a face that is not loaded, unnamed.
// - same.*: advances, kerning, metrics and fallbacks are the face's.
// - lean.*: the drawn outline leans to the right by 0.2 a unit of height; the upright face's glyphs keep every texel.
// - life.*: unloading either face.

#include "text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace T = funkgui::test;
namespace fonts = funkgui::fonts;
namespace fx = text_fixtures;
using funkgui::TextStyle;

namespace
{
    TextStyle style(uint16_t font, float px = 48.0f)
    {
        TextStyle s;
        s.px = px;
        s.font = font;
        return s;
    }

    // One glyph drawn at the base size: its field and where its cell is from the pen on the baseline.
    struct Drawn
    {
        std::vector<uint8_t> field;
        int w = 0, h = 0;
        float x = 0.0f;
        bool ok = false;

        // The middle of the ink on a row, from the pen.
        float centre(int row) const
        {
            float a = -1.0f, b = -1.0f;
            for (int i = 0; i < w; ++i)
                if (field[static_cast<std::size_t>(row) * static_cast<std::size_t>(w) + static_cast<std::size_t>(i)] >= 128)
                {
                    a = a < 0.0f ? static_cast<float>(i) : a;
                    b = static_cast<float>(i) + 1.0f;
                }
            return x + 0.5f * (a + b);
        }
    };

    // The glyph of `s` rasterised alone in an empty atlas, so that the whole of the ink in the atlas is its own.
    Drawn draw(uint16_t font, const char* s)
    {
        Drawn d;
        fonts::setAtlasLimits({ 256, 256 });
        funkgui::Canvas c(funkgui::FontService::get().atlas());
        funkgui::FrameInfo info;
        info.logicalW = 200;
        info.logicalH = 100;
        c.begin(info);
        c.text(s, 100, 10, style(font), funkgui::Col{ 255, 255, 255, 255 });
        const funkgui::PrimList& l = c.end();
        fonts::AtlasUpload u;
        if (l.textRuns.size() != 1 || l.runGlyphs.size() != 1 || !fonts::syncAtlas(u) || !u.whole)
            return d;
        int x0 = u.w, y0 = u.h, x1 = 0, y1 = 0;
        for (int y = 0; y < u.h; ++y)
            for (int x = 0; x < u.w; ++x)
                if (u.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(u.w) + static_cast<std::size_t>(x)] >= 128)
                {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x + 1);
                    y1 = std::max(y1, y + 1);
                }
        d.w = x1 - x0;
        d.h = y1 - y0;
        d.ok = d.w > 0 && d.h > 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                d.field.push_back(u.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(u.w) + static_cast<std::size_t>(x)]);
        return d;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.text.oblique", "", argc, argv);
    const uint16_t latin = fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "latin");
    const uint16_t symbols = fonts::load({ fx::symbolsOtf, sizeof fx::symbolsOtf }, "symbols");
    const Drawn upright = draw(latin, "l");

    // ---- id ---------------------------------------------------------------------------------------------------------
    const uint16_t lean = fonts::oblique(latin);
    P.eq("id.made", lean != 0 && lean != latin && fonts::has(lean), 1);
    P.eq("id.same_again", fonts::oblique(latin) == lean, 1);
    P.eq("id.of_itself", fonts::oblique(lean) == lean, 1);
    P.eq("id.another_face", fonts::oblique(symbols) != lean && fonts::oblique(symbols) != 0, 1);
    P.eq("id.not_loaded", fonts::oblique(60000), 0);
    P.eq("id.unnamed", fonts::find("latin") == latin, 1);
    const uint16_t bundled = fonts::oblique(fonts::kBundled);
    P.eq("id.bundled", bundled != 0 && fonts::has(bundled) && fonts::oblique(fonts::kBundled) == bundled
                           && fonts::oblique(bundled) == bundled, 1);

    // ---- same -------------------------------------------------------------------------------------------------------
    const char* text = "Wave Toy AV 1,234";
    P.eq("same.width", funkgui::text::width(funkgui::FontService::get().atlas(), text, style(lean, 13.0f)) == funkgui::text::width(funkgui::FontService::get().atlas(), text, style(latin, 13.0f)), 1);
    const auto a = funkgui::text::metrics(style(lean, 13.0f)), b = funkgui::text::metrics(style(latin, 13.0f));
    P.eq("same.metrics", a.ascent == b.ascent && a.descent == b.descent && a.em == b.em && a.xHeight == b.xHeight, 1);
    P.near("same.bundled_width", funkgui::text::width(funkgui::FontService::get().atlas(), text, style(bundled, 13.0f)),
           funkgui::text::width(funkgui::FontService::get().atlas(), text, style(fonts::kBundled, 13.0f)), 0.5);
    const uint16_t chain[] = { symbols };
    fonts::setFallbacks(latin, chain);
    P.eq("same.fallbacks", fonts::hasGlyph(lean, 0x2192), 1);
    fonts::setFallbacks(latin, {});
    P.eq("same.fallbacks_cleared", fonts::hasGlyph(lean, 0x2192), 0);

    // ---- lean -------------------------------------------------------------------------------------------------------
    for (const uint16_t id : { lean, fonts::oblique(symbols) })
    {
        const bool cff = id != lean;
        const char* glyph = cff ? "|" : "l";
        if (cff && !fonts::hasGlyph(id, '|'))
            continue;
        const Drawn d = draw(id, glyph);
        P.eq(cff ? "lean.cff_drawn" : "lean.drawn", d.ok, 1);
        if (d.ok)
            P.near(cff ? "lean.cff_slope" : "lean.slope",
                   static_cast<double>(d.centre(2) - d.centre(d.h - 3)) / static_cast<double>(d.h - 5), 0.2, 0.03);
    }
    const Drawn again = draw(latin, "l");
    P.eq("lean.upright_unchanged", upright.ok && again.ok && upright.field == again.field && upright.w == again.w, 1);
    P.near("lean.upright_slope", static_cast<double>(again.centre(2) - again.centre(again.h - 3)), 0.0, 0.01);
    const Drawn mono = draw(bundled, "|");
    P.eq("lean.bundled_drawn", mono.ok, 1);
    if (mono.ok)
        P.near("lean.bundled_slope",
               static_cast<double>(mono.centre(2) - mono.centre(mono.h - 3)) / static_cast<double>(mono.h - 5), 0.2, 0.03);

    // ---- life -------------------------------------------------------------------------------------------------------
    P.eq("life.unload_oblique", fonts::unload(lean) && !fonts::has(lean) && fonts::has(latin), 1);
    const uint16_t second = fonts::oblique(latin);
    P.eq("life.made_again", second != 0 && second != lean, 1);
    P.eq("life.unload_base", fonts::unload(latin) && !fonts::has(second) && fonts::oblique(latin) == 0
                                 && fonts::oblique(second) == 0, 1);
    P.eq("life.unload_bundled", fonts::unload(bundled) && fonts::oblique(fonts::kBundled) != 0
                                    && fonts::oblique(fonts::kBundled) != bundled, 1);
    fonts::unload(symbols);
    fonts::setAtlasLimits({});
    return P.finish();
}

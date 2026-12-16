// FUNKGUI_TEST name=fg.text.fonts timeout=300 gpu=0
//
// fg.text.fonts (v0.29.0, text/Fonts.h and the text/TextFit.h additions): loaded faces measured against the numbers
// fontTools reads from the same bytes (tools/fonts/make_fixtures.py wrote them into text_fixtures.h with the faces:
// `latin`, TrueType outlines with GPOS kerning, and `symbols`, CFF outlines). Plain C++ with no GPU: every
// configuration. Spec rows only.
//
// - load.*: load / find / has / info / unload, names taken over, loadFile from the sandbox, bad files refused with a
//   reason.
// - robust.*: truncated and byte-flipped faces (a deterministic sweep) are refused or drawn, never a crash.
// - glyph.* / advance.* / kern.*: cmap, hmtx and GPOS kerning as fontTools reads them; text::width of each.
// - width.* / fit.* / metrics.* / positions.*: text::width, fits, fitEllipsis, metrics and positions for a loaded face
//   (tracking, tabular digits, UTF-8 beyond ASCII), and for font 0 exactly the bundled rule as before.
// - fallback.*: a face's own fallbacks, the global list, hasGlyph, a codepoint no face has.
// - missing.*: Canvas::text counts what it cannot draw (no face has it, an unloaded face).
// - atlas.*: growth keeps texel positions, a full atlas counts missing glyphs and is rebuilt at the next begin() under a
//   new generation, syncAtlas's whole and partial uploads and their pixels.

#include "text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fonts = funkgui::fonts;
namespace fx = text_fixtures;
using funkgui::TextStyle;

namespace
{
    std::span<const uint8_t> latinBytes() { return { fx::latinTtf, sizeof fx::latinTtf }; }
    std::span<const uint8_t> symbolsBytes() { return { fx::symbolsOtf, sizeof fx::symbolsOtf }; }

    TextStyle style(uint16_t font, float px = 48.0f, float tracking = 0.0f, bool tabular = false)
    {
        TextStyle s;
        s.px = px;
        s.tracking = tracking;
        s.tabular = tabular;
        s.font = font;
        return s;
    }

    std::string utf8(uint32_t cp)
    {
        std::string s;
        if (cp < 0x80)
            s += static_cast<char>(cp);
        else if (cp < 0x800)
        {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        else
        {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        return s;
    }

    // The bundled rule (text/TextFit.h, HR SdfCanvas::textWidth) written out again: font 0 must still measure so.
    float bundledWidth(const funkgui::FontAtlasSdf& f, const char* s, const TextStyle& st)
    {
        const float scale = st.px / funkgui::FontAtlasSdf::kBasePx;
        float w = 0.0f;
        for (const char* p = s; *p != 0;)
        {
            const uint32_t cp = funkgui::text::decodeUtf8(p);
            if (cp == ' ')
                w += f.spaceAdvance() * scale + st.tracking;
            else if (st.tabular && cp >= '0' && cp <= '9')
                w += f.maxDigitAdvance() * scale + st.tracking;
            else if (const auto* g = f.glyph(cp))
                w += g->advance * scale + st.tracking;
        }
        return w > 0.0f ? w - st.tracking : 0.0f;
    }

    // A spec row with a note of what was seen.
    bool check(T::Probe& P, std::string_view key, bool ok, const std::string& what)
    {
        std::printf("INFO     %.*s: %s\n", static_cast<int>(key.size()), key.data(), what.c_str());
        return P.eq(key, ok, 1);
    }

    uint32_t rng = 0x12345678u;
    uint32_t next()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.text.fonts", "", argc, argv);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    const float latinScale = 48.0f / static_cast<float>(fx::latinAscender - fx::latinDescender);
    const float symbolsScale = 48.0f / static_cast<float>(fx::symbolsAscender - fx::symbolsDescender);

    // ---- load --------------------------------------------------------------------------------------------------------
    std::string why;
    const uint16_t latin = fonts::load(latinBytes(), "inter-latin", &why);
    check(P, "load.latin", latin != 0, "id " + std::to_string(latin) + " " + why);
    const uint16_t symbols = fonts::load(symbolsBytes(), "inter-symbols", &why);
    check(P, "load.symbols", symbols != 0 && symbols != latin, "id " + std::to_string(symbols) + " " + why);
    P.eq("load.has", fonts::has(latin) && fonts::has(symbols) && !fonts::has(0) && !fonts::has(60000), 1);
    P.eq("load.find", fonts::find("inter-latin") == latin && fonts::find("inter-symbols") == symbols
                          && fonts::find("nothing") == 0 && fonts::find("") == 0, 1);
    {
        fonts::FontInfo a, b;
        const bool ok = fonts::info(latin, a) && fonts::info(symbols, b);
        P.eq("load.info", ok, 1);
        P.eq("load.info.latin", a.unitsPerEm == fx::latinUnitsPerEm && a.ascender == fx::latinAscender
                                    && a.descender == fx::latinDescender && a.lineGap == fx::latinLineGap
                                    && a.glyphCount == fx::latinGlyphCount && !a.cff && a.name == "inter-latin", 1);
        P.eq("load.info.latin_cap", a.capHeight, fx::latinCapHeight);
        P.eq("load.info.latin_x", a.xHeight, fx::latinXHeight);
        P.eq("load.info.symbols", b.unitsPerEm == fx::symbolsUnitsPerEm && b.glyphCount == fx::symbolsGlyphCount
                                      && b.cff && b.capHeight == fx::symbolsCapHeight, 1);
        fonts::FontInfo none;
        P.eq("load.info.unknown", fonts::info(60000, none), 0);
    }
    {
        // A name in use is taken over; unload frees the id for good.
        const uint16_t again = fonts::load(latinBytes(), "inter-latin");
        P.eq("load.name_taken_over", again != 0 && fonts::find("inter-latin") == again, 1);
        P.eq("load.unload", fonts::unload(again) && !fonts::has(again) && !fonts::unload(again), 1);
        P.eq("load.unload.find", fonts::find("inter-latin"), 0);
        const uint16_t third = fonts::load(latinBytes(), "inter-latin");
        P.eq("load.ids_not_reused", third > again, 1);
        fonts::unload(third);
    }
    {
        // loadFile from the sandbox (std::FILE only).
        std::FILE* f = std::fopen("latin.ttf", "wb");
        const bool wrote = f != nullptr && std::fwrite(fx::latinTtf, 1, sizeof fx::latinTtf, f) == sizeof fx::latinTtf;
        if (f != nullptr)
            std::fclose(f);
        const uint16_t fromFile = wrote ? fonts::loadFile("latin.ttf", "from-file", &why) : 0;
        check(P, "load.file", fromFile != 0, why);
        fonts::unload(fromFile);
        why.clear();
        P.eq("load.file.missing", fonts::loadFile("no-such-file.ttf", {}, &why) == 0 && !why.empty(), 1);
    }
    {
        const uint8_t junk[64] = { 1, 2, 3 };
        why.clear();
        P.eq("load.refuse.junk", fonts::load(std::span<const uint8_t>(junk, sizeof junk), {}, &why) == 0
                                     && !why.empty(), 1);
        why.clear();
        P.eq("load.refuse.empty", fonts::load({}, {}, &why) == 0 && !why.empty(), 1);
        P.eq("load.refuse.face_index", fonts::load(latinBytes(), {}, &why, 1) == 0, 1);
        std::printf("INFO     a junk file is refused: %s\n", why.c_str());
    }
    {
        // Best effort: whatever this machine has.
        const uint16_t sys = fonts::loadSystemUi(&why);
        std::printf("INFO     loadSystemUi: %s\n", sys != 0 ? "loaded" : ("none: " + why).c_str());
        P.eq("load.system_ui.idempotent", sys == fonts::loadSystemUi(), 1);
    }

    // ---- robust ------------------------------------------------------------------------------------------------------
    {
        int loaded = 0, refused = 0, drawnGlyphs = 0;
        const auto tryFace = [&](const std::vector<uint8_t>& bytes) {
            const uint16_t id = fonts::load(bytes, {});
            if (id == 0)
            {
                ++refused;
                return;
            }
            ++loaded;
            drawnGlyphs += fonts::prewarm(id, "Hamburgefonstiv AVTo 019 \xe2\x80\xa6\xe2\x86\x92");
            (void)funkgui::text::width(atlas, "Wave Toy \xe2\x80\x9c" "fox\xe2\x80\x9d", style(id, 13.0f));
            (void)funkgui::text::metrics(atlas, style(id, 13.0f));
            fonts::unload(id);
        };
        fonts::setAtlasLimits({ 1024, 1024 });
        for (const std::span<const uint8_t> face : { latinBytes(), symbolsBytes() })
        {
            const std::vector<uint8_t> whole(face.begin(), face.end());
            for (std::size_t n = 0; n < whole.size(); n += (n < 1024 ? 7 : 211))
                tryFace(std::vector<uint8_t>(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n)));
            for (int i = 0; i < 400; ++i)
            {
                std::vector<uint8_t> b = whole;
                const int flips = 1 + static_cast<int>(next() % 8);
                for (int k = 0; k < flips; ++k)
                {
                    // Bias towards the table directory and the tables' headers, where offsets and counts live.
                    const std::size_t at = (next() % 4 == 0) ? next() % std::min<std::size_t>(b.size(), 512)
                                                             : next() % b.size();
                    b[at] = static_cast<uint8_t>(next());
                }
                tryFace(b);
            }
            fonts::setAtlasLimits({ 1024, 1024 });         // empties what the sweep drew
        }
        std::printf("INFO     robustness sweep: %d faces loaded (and drawn: %d glyphs), %d refused\n", loaded,
                    drawnGlyphs, refused);
        check(P, "robust.no_crash", true, std::to_string(loaded) + " loaded, " + std::to_string(refused) + " refused");
        P.ge("robust.some_refused", refused, 100);
        fonts::setAtlasLimits({});
    }

    // ---- glyph, advance, kern ----------------------------------------------------------------------------------------
    {
        int glyphOk = 0, advOk = 0, n = 0;
        std::string bad;
        for (const fx::Advance& a : fx::latinAdvances)
        {
            ++n;
            const bool has = fonts::hasGlyph(latin, a.cp, false);
            if (has == (a.glyph != 0))
                ++glyphOk;
            else
                bad += " U+" + std::to_string(a.cp);
            if (a.glyph == 0 || a.cp == ' ')
            {
                ++advOk;
                continue;
            }
            const float w = funkgui::text::width(atlas, utf8(a.cp).c_str(), style(latin));
            const float want = static_cast<float>(a.advance) * latinScale;
            if (std::fabs(w - want) <= 1e-4f * std::max(1.0f, want))
                ++advOk;
            else
                bad += " adv(U+" + std::to_string(a.cp) + ")=" + std::to_string(w) + "/" + std::to_string(want);
        }
        check(P, "glyph.cmap", glyphOk == n, std::to_string(glyphOk) + " of " + std::to_string(n) + bad);
        check(P, "advance.hmtx", advOk == n, std::to_string(advOk) + " of " + std::to_string(n));
        for (const fx::Advance& a : fx::symbolsAdvances)
            if (a.glyph != 0 && a.cp == 0x2192)
                P.near("advance.cff", funkgui::text::width(atlas, utf8(a.cp).c_str(), style(symbols)),
                       static_cast<double>(a.advance) * symbolsScale, 1e-3);

        int kernOk = 0, kernN = 0, nonZero = 0;
        std::string kbad;
        const auto advOf = [&](uint32_t cp) {
            for (const fx::Advance& a : fx::latinAdvances)
                if (a.cp == cp)
                    return a.advance;
            return -1;
        };
        for (const fx::Kern& k : fx::latinKerns)
        {
            const int a = advOf(k.left), b = advOf(k.right);
            if (a < 0 || b < 0)
                continue;
            ++kernN;
            nonZero += k.value != 0 ? 1 : 0;
            const std::string pair = utf8(k.left) + utf8(k.right);
            const float w = funkgui::text::width(atlas, pair.c_str(), style(latin));
            const float want = static_cast<float>(a + b + k.value) * latinScale;
            if (std::fabs(w - want) <= 1e-3f)
                ++kernOk;
            else if (kbad.size() < 300)
                kbad += " " + pair + "=" + std::to_string(w) + "/" + std::to_string(want);
        }
        check(P, "kern.gpos", kernOk == kernN && kernN >= 20,
               std::to_string(kernOk) + " of " + std::to_string(kernN) + " pairs (" + std::to_string(nonZero)
                   + " kerned)" + kbad);
    }

    // ---- width, fit, metrics, positions -----------------------------------------------------------------------------
    {
        // Font 0: the bundled rule, unchanged.
        const char* samples[] = { "Hello, world", "0123 456", " a  b ", "\xe2\x80\xa6\xc3\xa9\x78", "", "\xff\xfe" };
        bool same = true;
        for (const char* s : samples)
            for (const TextStyle& st : { TextStyle{ 13.0f, 0.0f, 0.0f, false }, TextStyle{ 11.0f, 0.5f, 0.05f, true },
                                         TextStyle{ 22.0f, -0.25f, 0.0f, false } })
                same = same && funkgui::text::width(atlas, s, st) == bundledWidth(atlas, s, st);
        P.eq("width.font0_unchanged", same, 1);
        const funkgui::text::TextMetrics m0 = funkgui::text::metrics(atlas, TextStyle{ 24.0f });
        P.eq("metrics.font0", m0.ascent == atlas.ascent() * 0.5f && m0.descent == atlas.descent() * 0.5f
                                  && m0.lineHeight == atlas.lineHeight() * 0.5f
                                  && m0.capHeight == atlas.capHeight() * 0.5f && m0.xHeight == atlas.xHeight() * 0.5f,
             1);
        P.in("metrics.font0_em", m0.em, 24.0f / 1.4f, 24.0f / 1.2f);   // JetBrains Mono: (1020 + 300) / 1000

        // A loaded face.
        const TextStyle s13 = style(latin, 13.0f);
        const funkgui::text::TextMetrics m = funkgui::text::metrics(atlas, s13);
        const float k = 13.0f / static_cast<float>(fx::latinAscender - fx::latinDescender);
        P.near("metrics.ascent", m.ascent, fx::latinAscender * k, 1e-4);
        P.near("metrics.descent", m.descent, -fx::latinDescender * k, 1e-4);
        P.near("metrics.line_height", m.lineHeight, (fx::latinAscender - fx::latinDescender + fx::latinLineGap) * k,
               1e-4);
        P.near("metrics.cap_height", m.capHeight, fx::latinCapHeight * k, 1e-3);
        P.near("metrics.x_height", m.xHeight, fx::latinXHeight * k, 1e-3);
        P.near("metrics.em", m.em, fx::latinUnitsPerEm * k, 1e-4);
        P.eq("metrics.process_atlas", funkgui::text::metrics(s13).em == m.em, 1);
        const funkgui::text::TextMetrics gone = funkgui::text::metrics(atlas, style(60000, 13.0f));
        P.eq("metrics.unloaded", gone.ascent == 0.0f && gone.em == 0.0f, 1);

        const char* sentence = "The quick brown fox \xe2\x80\x94 \xe2\x80\x9cjumps\xe2\x80\x9d over 1,234 lazy dogs\xe2\x80\xa6";
        const float w = funkgui::text::width(atlas, sentence, s13);
        P.in("width.sentence", w, 150.0f, 320.0f);
        P.eq("width.null_empty", funkgui::text::width(atlas, nullptr, s13) == 0.0f
                                     && funkgui::text::width(atlas, "", s13) == 0.0f, 1);
        P.eq("width.unloaded", funkgui::text::width(atlas, "abc", style(60000, 13.0f)) == 0.0f, 1);
        // Tracking: once between every two glyphs.
        const float tracked = funkgui::text::width(atlas, "abc", style(latin, 13.0f, 2.0f));
        P.near("width.tracking", tracked, funkgui::text::width(atlas, "abc", s13) + 4.0f, 1e-4);
        // Tabular digits: every digit takes the widest digit's slot, so "1111" and "0000" measure alike.
        const float t1 = funkgui::text::width(atlas, "1111", style(latin, 13.0f, 0.0f, true));
        const float t0 = funkgui::text::width(atlas, "0000", style(latin, 13.0f, 0.0f, true));
        P.eq("width.tabular", t1 == t0 && funkgui::text::width(atlas, "1111", s13) < t1, 1);

        // positions: one pass, the last pen minus the tracking is the width.
        std::vector<float> xs(64, -1.0f);
        const std::size_t n = funkgui::text::positions(atlas, sentence, style(latin, 13.0f, 1.0f), xs.data(),
                                                       xs.size());
        P.eq("positions.count", static_cast<int64_t>(n), 51);
        P.near("positions.last", xs[n - 1] - 1.0f, funkgui::text::width(atlas, sentence, style(latin, 13.0f, 1.0f)),
               1e-3);
        bool rising = true;
        for (std::size_t i = 1; i < n; ++i)
            rising = rising && xs[i] >= xs[i - 1];
        P.eq("positions.rising", rising, 1);
        std::vector<float> xs0(16);
        const std::size_t n0 = funkgui::text::positions(atlas, "Hi there", TextStyle{ 13.0f }, xs0.data(), 16);
        P.eq("positions.font0", n0 == 8 && xs0[7] == funkgui::text::width(atlas, "Hi there", TextStyle{ 13.0f }), 1);

        // fits and fitEllipsis.
        P.eq("fit.fits", funkgui::text::fits(atlas, sentence, s13, w) && !funkgui::text::fits(atlas, sentence, s13, w - 0.5f),
             1);
        char out[128];
        const int kept = funkgui::text::fitEllipsis(atlas, sentence, s13, 80.0f, out, sizeof out);
        const std::string cut(out);
        const bool ends = cut.size() >= 3 && cut.compare(cut.size() - 3, 3, "\xe2\x80\xa6") == 0;
        P.eq("fit.ellipsis", kept > 0 && kept < static_cast<int>(std::strlen(sentence)) && ends
                                 && funkgui::text::width(atlas, out, s13) <= 80.0f, 1);
        // One more codepoint would not have fitted.
        std::string longer(sentence, static_cast<std::size_t>(kept));
        const char* p = sentence + kept;
        funkgui::text::decodeUtf8(p);
        longer.assign(sentence, static_cast<std::size_t>(p - sentence));
        while (!longer.empty() && longer.back() == ' ')
            longer.pop_back();
        longer += "\xe2\x80\xa6";
        P.eq("fit.ellipsis_longest", funkgui::text::width(atlas, longer.c_str(), s13) > 80.0f
                                         || longer.size() <= cut.size(), 1);
        P.eq("fit.whole", funkgui::text::fitEllipsis(atlas, "Short", s13, 200.0f, out, sizeof out) == 5
                              && std::string(out) == "Short", 1);
    }

    // ---- fallback ----------------------------------------------------------------------------------------------------
    {
        const TextStyle st = style(latin);
        const float a = funkgui::text::width(atlas, "a", st), b = funkgui::text::width(atlas, "b", st);
        P.eq("fallback.none", fonts::hasGlyph(latin, 0x2192) == false
                                  && funkgui::text::width(atlas, "a\xe2\x86\x92" "b", st) == a + b, 1);
        const uint16_t chain[] = { symbols };
        fonts::setFallbacks(latin, chain);
        float arrow = 0.0f;
        for (const fx::Advance& s : fx::symbolsAdvances)
            if (s.cp == 0x2192)
                arrow = static_cast<float>(s.advance) * symbolsScale;
        P.eq("fallback.own", fonts::hasGlyph(latin, 0x2192) && !fonts::hasGlyph(latin, 0x2192, false), 1);
        P.near("fallback.own.width", funkgui::text::width(atlas, "a\xe2\x86\x92" "b", st), a + arrow + b, 1e-3);
        fonts::setFallbacks(latin, {});
        fonts::setGlobalFallbacks(chain);
        P.near("fallback.global.width", funkgui::text::width(atlas, "a\xe2\x86\x92" "b", st), a + arrow + b, 1e-3);
        P.eq("fallback.global.has", fonts::hasGlyph(latin, 0x20AC), 1);
        P.eq("fallback.nobody", fonts::hasGlyph(latin, 0x2603), 0);
        fonts::setGlobalFallbacks({});
        P.eq("fallback.cleared", fonts::hasGlyph(latin, 0x2192), 0);
    }

    // ---- missing -----------------------------------------------------------------------------------------------------
    {
        funkgui::Canvas c(atlas);
        funkgui::FrameInfo info;
        info.logicalW = 200;
        info.logicalH = 100;
        c.begin(info);
        c.text("a\xe2\x98\x83" "b\xe2\x86\x92", 10, 10, style(latin, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        const funkgui::PrimList& l = c.end();
        P.eq("missing.count", l.missingGlyphs, 2);
        P.eq("missing.first", l.missingFirst[0] == 0x2603 && l.missingFirst[1] == 0x2192, 1);
        P.eq("missing.drawn", l.textRuns.size() == 1 && l.runGlyphs.size() == 2 && l.prims.empty(), 1);
        c.begin(info);
        c.text("x y", 10, 10, style(60000, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        P.eq("missing.unloaded", c.end().missingGlyphs == 2 && c.end().textRuns.empty(), 1);
        c.begin(info);
        c.text("   ", 10, 10, style(latin, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        P.eq("missing.blank", c.end().missingGlyphs == 0 && c.end().textRuns.empty(), 1);
    }

    // ---- atlas -------------------------------------------------------------------------------------------------------
    {
        const auto t0 = std::chrono::steady_clock::now();
        fonts::setAtlasLimits({});
        const int ascii = fonts::prewarm(latin, " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`"
                                                "abcdefghijklmnopqrstuvwxyz{|}~");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("INFO     rasterising printable ASCII (%d glyphs) took %.1f ms (%.3f ms a glyph)\n", ascii, ms,
                    ms / std::max(ascii, 1));
        P.eq("atlas.prewarm", ascii, 94);
        P.eq("atlas.prewarm_again", fonts::prewarm(latin, "ABC"), 0);
        fonts::AtlasStats s = fonts::atlasStats();
        P.eq("atlas.initial", s.side == 1024 && s.glyphs == 94 && !s.full, 1);

        // syncAtlas: whole, then nothing, then only what changed.
        fonts::AtlasUpload u;
        P.eq("atlas.sync.whole", fonts::syncAtlas(u) && u.whole && u.w == 1024 && u.h == 1024
                                     && u.pixels.size() == 1024u * 1024u, 1);
        P.eq("atlas.sync.nothing", fonts::syncAtlas(u), 0);
        fonts::prewarm(latin, "\xc3\xa9");                   // one new glyph
        const bool partial = fonts::syncAtlas(u);
        P.eq("atlas.sync.partial", partial && !u.whole && u.w > 0 && u.w < 128 && u.h > 0 && u.h < 128
                                       && u.pixels.size() == static_cast<std::size_t>(u.w) * u.h, 1);
        fonts::AtlasUpload fresh;
        fonts::syncAtlas(fresh);
        bool match = true;
        for (int y = 0; y < u.h; ++y)
            match = match && std::memcmp(u.pixels.data() + static_cast<std::size_t>(y) * u.w,
                                         fresh.pixels.data() + static_cast<std::size_t>(u.y + y) * 1024u + u.x,
                                         static_cast<std::size_t>(u.w)) == 0;
        P.eq("atlas.sync.pixels", match, 1);
        bool inked = false;
        for (const uint8_t v : u.pixels)
            inked = inked || v > 128;
        P.eq("atlas.sync.inked", inked, 1);

        // Growth keeps every placed glyph's texels; a full atlas counts missing glyphs, then begin() rebuilds it.
        fonts::setAtlasLimits({ 64, 256 });
        const uint32_t gen0 = fonts::atlasStats().generation;
        funkgui::Canvas c(atlas);
        funkgui::FrameInfo info;
        info.logicalW = 400;
        info.logicalH = 100;
        c.begin(info);
        c.text("AB", 0, 0, style(latin, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        const fonts::AtlasStats before = fonts::atlasStats();
        fonts::AtlasUpload a0;
        fonts::syncAtlas(a0);
        const std::vector<uint8_t> small = a0.pixels;
        c.text("CDEFGHIJ", 0, 20, style(latin, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        const fonts::AtlasStats grown = fonts::atlasStats();
        fonts::AtlasUpload a1;
        fonts::syncAtlas(a1);
        // Every texel the earlier glyphs wrote is where it was (new glyphs may fill the old area's free space).
        bool kept = before.side > 0 && grown.side > before.side && a1.pixels.size() == std::size_t(grown.side) * grown.side;
        for (int y = 0; kept && y < before.side; ++y)
            for (int x = 0; kept && x < before.side; ++x)
            {
                const uint8_t was = small[static_cast<std::size_t>(y) * before.side + x];
                kept = was == 0 || a1.pixels[static_cast<std::size_t>(y) * grown.side + x] == was;
            }
        P.eq("atlas.grow", grown.grows > before.grows && grown.generation == gen0, 1);
        P.eq("atlas.grow.keeps_texels", kept, 1);
        P.eq("atlas.grow.upload_whole", a1.whole, 1);
        c.text("KLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", 0, 40, style(latin, 13.0f),
               funkgui::Col{ 255, 255, 255, 255 });
        const funkgui::PrimList& full = c.end();
        const fonts::AtlasStats f = fonts::atlasStats();
        P.eq("atlas.full", f.full && f.side == 256 && full.missingGlyphs > 0, 1);
        const uint32_t runGen = full.textRuns.empty() ? 0 : full.textRuns.front().atlas;
        std::printf("INFO     a 256-texel atlas held %d glyphs; %u codepoints missing\n", f.glyphs,
                    static_cast<unsigned>(full.missingGlyphs));
        c.begin(info);                                        // the rebuild
        const fonts::AtlasStats r = fonts::atlasStats();
        P.eq("atlas.rebuild", r.rebuilds == f.rebuilds + 1 && r.generation != runGen && !r.full && r.glyphs == 0
                                  && r.side == 256, 1);
        c.text("AB", 0, 0, style(latin, 13.0f), funkgui::Col{ 255, 255, 255, 255 });
        P.eq("atlas.rebuild.redrawn", c.end().textRuns.size() == 1 && c.end().textRuns[0].atlas == r.generation
                                          && fonts::atlasStats().glyphs == 2, 1);
        P.eq("atlas.limits", fonts::atlasLimits().initial == 64 && fonts::atlasLimits().max == 256, 1);
        fonts::setAtlasLimits({ 100, 5000 });
        P.eq("atlas.limits.rounded", fonts::atlasLimits().initial == 128 && fonts::atlasLimits().max == 4096, 1);
        fonts::setAtlasLimits({});
    }
    fonts::unload(latin);
    fonts::unload(symbols);
    return P.finish();
}

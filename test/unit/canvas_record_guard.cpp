// FUNKGUI_TEST name=fg.canvas.guard timeout=300 gpu=0
//
// fg.canvas.guard (v0.29.0, canvas/Canvas.h "values that are not finite"): the recorder as the last line of defence.
// Plain C++ with no GPU: every configuration. Spec rows only.
//   refuse.<call>.<slot>   that argument NaN, +inf or -inf: the call records nothing and counts one in rejected
//   sanitised.<call>       the arguments the header sanitises (radius, opacity, uv, gradient geometry, shadow radii,
//                          area's stroke width): what is recorded is finite
//   huge.*                 every argument 1e30, -1e30, FLT_MAX, -FLT_MAX in turn: everything recorded is finite (an
//                          overflowing call is refused), and SoftRaster rasterises it in bounded time
//   clip.*                 a clip that is not finite is an empty clip: nothing inside it recorded, one counted
//   frame.*                the well-formed scene with every hostile call between its calls records, dumps and
//                          rasterises exactly as the scene alone (but for the dump's "rejected" line), and the
//                          dump's "rejected N" line goes through parseText
//   begin.*                a dpi or textGamma that is not finite is 1

#include "canvas_guard_storm.h"
#include "text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
using funkgui::Canvas;
using funkgui::Col;
using funkgui::FrameInfo;
using funkgui::PrimList;

namespace
{
    constexpr int kW = 320, kH = 200;

    FrameInfo frame(float dpi = 1.0f)
    {
        FrameInfo f;
        f.logicalW = kW;
        f.logicalH = kH;
        f.dpi = dpi;
        f.clear = Col{ 20, 22, 26, 255 };
        f.textGamma = 1.0f;
        f.fixedClock = true;
        return f;
    }

    std::string dumpOf(const PrimList& l)
    {
        std::FILE* f = std::tmpfile();
        if (f == nullptr)
            return {};
        l.writeText(f);
        std::string s;
        std::rewind(f);
        char buf[4096];
        std::size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            s.append(buf, n);
        std::fclose(f);
        return s;
    }

    std::string withoutLine(std::string s, const std::string& prefix)
    {
        const std::size_t at = s.find("\n" + prefix);
        if (at == std::string::npos)
            return s;
        const std::size_t end = s.find('\n', at + 1);
        s.erase(at, end - at);
        return s;
    }

    // A call's name as a key: lower case, anything else an underscore ("text (run)" -> "text_run").
    std::string keyOf(const char* name)
    {
        std::string k;
        for (const char* p = name; *p != 0; ++p)
        {
            const char c = *p >= 'A' && *p <= 'Z' ? static_cast<char>(*p - 'A' + 'a') : *p;
            const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
            if (alnum)
                k += c;
            else if (!k.empty() && k.back() != '_')
                k += '_';
        }
        while (!k.empty() && k.back() == '_')
            k.pop_back();
        return k;
    }

    // A spec row: 1 when the claim holds, printed with what it claims.
    void claim(T::Probe& P, const std::string& key, bool ok, const std::string& what)
    {
        std::printf("%s %s: %s\n", ok ? "CLAIM   " : "FAILED  ", key.c_str(), what.c_str());
        P.eq(key, ok ? 1 : 0, 1);
    }

    double secondsSince(std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.canvas.guard", "", argc, argv);

    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    namespace fx = text_fixtures;
    const uint16_t face = funkgui::fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin");
    P.eq("setup.face", face != 0, 1);
    std::vector<uint8_t> px(4u * 4u * 4u, 200);
    funkgui::images::set(guardstorm::kPicture, 4, 4, px.data());

    Canvas canvas(atlas);
    const float bad[] = { guardstorm::kNaN, guardstorm::kInf, -guardstorm::kInf };
    const char* badName[] = { "nan", "+inf", "-inf" };

    // ---- refuse.* and sanitised.*: one call at a time
    int refusedRows = 0;
    for (const guardstorm::Call& call : guardstorm::calls())
    {
        bool sanitisedFinite = true;
        for (int s = 0; s < call.slots; ++s)
        {
            const bool sanitised = (call.sanitised & (1u << s)) != 0;
            bool all = true;
            std::string what;
            for (int k = 0; k < 3; ++k)
            {
                canvas.begin(frame());
                call.run(canvas, s, bad[k], face);
                const PrimList& l = canvas.end();
                if (sanitised)
                {
                    sanitisedFinite = sanitisedFinite && guardstorm::allFinite(l);
                    continue;
                }
                const bool ok = guardstorm::recordedNothing(l) && l.rejected == 1 && canvas.rejected() == 1;
                if (!ok)
                    what += std::string(" ") + badName[k] + ": " + std::to_string(l.prims.size()) + " prims, "
                          + std::to_string(l.rejected) + " rejected;";
                all = all && ok;
            }
            if (sanitised)
                continue;
            // The bundled-face text call with a font face would be the run path: skip what the call ignores.
            claim(P, "refuse." + keyOf(call.name) + "." + std::to_string(s), all,
                   "argument " + std::to_string(s) + " not finite: nothing recorded, one rejected" + what);
            ++refusedRows;
        }
        if (call.sanitised != 0)
            claim(P, "sanitised." + keyOf(call.name), sanitisedFinite,
                   "a sanitised argument not finite records only finite numbers");
        // The call as given records something and refuses nothing.
        canvas.begin(frame());
        call.run(canvas, -1, 0.0f, face);
        const PrimList& l = canvas.end();
        claim(P, "given." + keyOf(call.name), !guardstorm::recordedNothing(l) && l.rejected == 0,
               "the call with its own arguments records and refuses nothing");
    }
    std::printf("NOTE     %d refusal rows over %zu calls\n", refusedRows, guardstorm::calls().size());

    // ---- huge.*: finite extremes
    {
        canvas.begin(frame(2.0f));
        const auto t0 = std::chrono::steady_clock::now();
        guardstorm::huge(canvas, face);
        const PrimList& l = canvas.end();
        const double recordS = secondsSince(t0);
        std::printf("NOTE     huge storm: %zu prims, %zu shader, %zu image, %zu gradient draws, %zu runs, %u rejected, "
                    "recorded in %.3f s\n",
                    l.prims.size(), l.shaders.size(), l.images.size(), l.gradients.size(), l.textRuns.size(),
                    static_cast<unsigned>(l.rejected), recordS);
        claim(P, "huge.finite", guardstorm::allFinite(l), "every number recorded from huge arguments is finite");
        claim(P, "huge.overflow_refused", l.rejected > 0, "calls whose quads overflow FLT_MAX are refused");
        const auto t1 = std::chrono::steady_clock::now();
        const funkgui::Image img = funkgui::rasterise(l, atlas, 2);
        const double rasterS = secondsSince(t1);
        std::printf("NOTE     huge storm rasterised (%d x %d, 2 x 2 samples) in %.3f s\n", img.w, img.h, rasterS);
        claim(P, "huge.raster", img.w == 2 * kW && img.h == 2 * kH, "SoftRaster draws the frame");
        P.le("huge.raster_seconds", rasterS, 60.0);
    }

    // ---- clip.*
    {
        canvas.begin(frame());
        canvas.pushClip(funkgui::Rect{ 0, 0, guardstorm::kInf, 100 });
        canvas.rrect(10, 10, 30, 30, 4, Col{ 200, 200, 200, 255 });
        canvas.image(guardstorm::kPicture, funkgui::Rect{ 10, 50, 20, 20 });
        canvas.popClip();
        canvas.rrect(50, 10, 30, 30, 4, Col{ 200, 200, 200, 255 });
        const PrimList& l = canvas.end();
        claim(P, "clip.empty", l.prims.size() == 1 && l.images.empty() && l.rejected == 1,
               "a clip that is not finite drops what is drawn inside it and counts one");
        canvas.begin(frame());
        canvas.pushClip(funkgui::Rect{ 3.0e38f, 0, 3.0e38f, 100 });   // its right edge overflows
        canvas.rrect(10, 10, 30, 30, 4, Col{ 200, 200, 200, 255 });
        canvas.popClip();
        claim(P, "clip.overflow", canvas.end().prims.empty() && canvas.rejected() == 1,
               "a clip whose right edge overflows is an empty clip, counted");
    }

    // ---- begin.*
    {
        FrameInfo f = frame();
        f.dpi = guardstorm::kInf;
        f.textGamma = guardstorm::kNaN;
        canvas.begin(f);
        canvas.text("dpi", 10, 10, funkgui::TextStyle{ 14.0f }, Col{ 255, 255, 255, 255 });
        const PrimList& l = canvas.end();
        claim(P, "begin.sanitised", l.info.dpi == 1.0f && l.info.textGamma == 1.0f && !l.prims.empty()
                                      && guardstorm::allFinite(l),
               "an infinite dpi and a NaN textGamma are taken as 1");
    }

    // ---- frame.*: the scene with and without the storm between its calls
    {
        canvas.begin(frame(2.0f));
        guardstorm::scene(canvas, face, [](Canvas&) {});
        const PrimList clean = canvas.end();
        canvas.begin(frame(2.0f));
        guardstorm::scene(canvas, face, [face](Canvas& c) { guardstorm::nonFinite(c, face); });
        const PrimList stormy = canvas.end();
        std::printf("NOTE     scene: %zu prims, %zu gradient draws, %zu runs; with the storm %u calls refused\n",
                    clean.prims.size(), clean.gradients.size(), clean.textRuns.size(),
                    static_cast<unsigned>(stormy.rejected));
        const std::string a = dumpOf(clean), b = dumpOf(stormy);
        claim(P, "frame.rejected", stormy.rejected > 1000 && clean.rejected == 0, "the storm was refused call by call");
        claim(P, "frame.dump", !a.empty() && a == withoutLine(b, "rejected "),
               "the dump with the storm is the dump without it but for its \"rejected\" line");
        claim(P, "frame.dump_line", b.find("\nrejected " + std::to_string(stormy.rejected) + "\n") != std::string::npos
                                      && a.find("\nrejected") == std::string::npos,
               "\"rejected N\" is written when N > 0 only");
        PrimList parsed;
        claim(P, "frame.parse", PrimList::parseText(b, parsed) && parsed.rejected == stormy.rejected
                                  && dumpOf(parsed) == b,
               "the dump with a \"rejected\" line parses and writes back the same");
        std::string zero = a;
        const std::size_t glyphs = zero.find("\nglyphs missing");
        if (glyphs != std::string::npos)
            zero.insert(zero.find('\n', glyphs + 1) + 1, "rejected 0\n");
        PrimList refused, accepted;
        std::string one = zero;
        one.replace(one.find("rejected 0"), 10, "rejected 1");
        claim(P, "frame.parse_refuses", glyphs != std::string::npos && !PrimList::parseText(zero, refused)
                                          && PrimList::parseText(one, accepted) && accepted.rejected == 1,
               "\"rejected 0\" is refused, \"rejected 1\" read");
        const funkgui::Image ia = funkgui::rasterise(clean, atlas, 2), ib = funkgui::rasterise(stormy, atlas, 2);
        claim(P, "frame.raster", ia.w > 0 && ia.w == ib.w && ia.h == ib.h && ia.rgba == ib.rgba,
               "SoftRaster draws the stormy frame byte for byte as the clean one");
        funkgui::writePng(ia, "canvas-guard-scene.png");
    }

    funkgui::images::remove(guardstorm::kPicture);
    funkgui::fonts::unload(face);
    return P.finish();
}

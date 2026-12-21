// FUNKGUI_TEST name=fg.text.ellipsis timeout=600 gpu=0
//
// fg.text.ellipsis (v0.29.0): text::fitEllipsis's one-pass search (it measured every candidate from the start: O(n^2))
// against the old search, kept here as it was, over 10,000 random strings, widths and buffer sizes in the bundled face
// (font 0, whose results are frozen: bit for bit) and in a loaded face (kerning, fallbacks, missing codepoints), with
// malformed UTF-8, spaces, tabular digits and tracking of both signs; its time on 20,000 characters; and the API
// additions the fonts example asked for: positions() without kerning, FontInfo's family, source and kerningOff.
// JUCE-free and GPU-free (fg.textfit, which pins font 0's results against HR's numbers, needs JUCE). Spec rows only.

#include "text_fixtures.h"

#include <funkgui/test/Harness.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/text/TextStyle.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fonts = funkgui::fonts;
namespace text = funkgui::text;
namespace fx = text_fixtures;
using funkgui::FontAtlasSdf;
using funkgui::TextStyle;

namespace
{
    constexpr char   kEllipsis[] = "\xE2\x80\xA6";
    constexpr size_t kEllipsisBytes = sizeof(kEllipsis) - 1;

    // text::fitEllipsis as it was before v0.29.0 (src/text/TextFit.cpp at v0.28.0, plus the loaded-face dispatch of
    // fits()): every cut from the longest down, each measured whole.
    int oldFitEllipsis(const FontAtlasSdf& f, const char* utf8, const TextStyle& st, float maxW, char* out, size_t n)
    {
        if (out == nullptr || n == 0)
            return -1;
        out[0] = 0;
        if (utf8 == nullptr)
            return 0;
        const size_t len = std::strlen(utf8);
        if (len < n && text::fits(f, utf8, st, maxW))
        {
            std::memcpy(out, utf8, len + 1);
            return static_cast<int>(len);
        }
        size_t end = len;
        while (end > 0)
        {
            do
                --end;
            while (end > 0 && (static_cast<unsigned char>(utf8[end]) & 0xC0u) == 0x80u);
            size_t keep = end;
            while (keep > 0 && utf8[keep - 1] == ' ')
                --keep;
            if (keep + kEllipsisBytes >= n)
                continue;
            std::memcpy(out, utf8, keep);
            std::memcpy(out + keep, kEllipsis, kEllipsisBytes + 1);
            if (text::fits(f, out, st, maxW))
                return static_cast<int>(keep);
        }
        out[0] = 0;
        return 0;
    }

    uint32_t rng = 0x9E3779B9u;
    uint32_t next()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }

    // Pieces a random string is made of: letters (kerning pairs among them), spaces, digits, accented and other
    // multi-byte codepoints, one the faces lack, the ellipsis itself, and malformed sequences.
    const char* const kPieces[] = { "A", "V", "T", "o", "y", "a", "W", "e", ".", ",", " ", " ", "  ", "0", "1", "7",
                                    "\xC3\xA9", "\xE2\x80\x94", "\xE2\x80\xA6", "\xE4\xB8\xAD", "\xF0\x9F\x98\x80",
                                    "\x80", "\xBF", "\xC3", "\xE2\x80", "\xF7\xBF\xBF\xBF", "\xED\xA0\x80", "\xFF",
                                    "\xC0\x80", "AVATAR", "Toyota", "WAVE" };
}

int main(int argc, char** argv)
{
    T::Probe P("fg.text.ellipsis", "", argc, argv);
    const FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    std::string why;
    const uint16_t latin = fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin", &why);
    P.eq("load.latin", latin != 0, 1);

    // ---- the one-pass search against the old one -------------------------------------------------------------------
    {
        const int rounds = P.quick() ? 1000 : 10000;
        int same[2] = { 0, 0 }, cut[2] = { 0, 0 }, shown = 0;
        for (int i = 0; i < rounds; ++i)
        {
            std::string s;
            const int pieces = static_cast<int>(next() % 24);
            for (int k = 0; k < pieces; ++k)
                s += kPieces[next() % (sizeof kPieces / sizeof kPieces[0])];
            for (int face = 0; face < 2; ++face)
            {
                TextStyle st;
                st.font = face == 0 ? uint16_t(0) : latin;
                st.px = 6.0f + static_cast<float>(next() % 400) * 0.1f;
                st.tracking = static_cast<float>(static_cast<int>(next() % 61) - 30) * 0.1f;
                st.tabular = (next() & 1u) != 0;
                const float full = text::width(atlas, s.c_str(), st);
                const float maxW = (next() % 8 == 0) ? -1.0f : full * static_cast<float>(next() % 1200) / 1000.0f;
                const size_t n = 1 + next() % (s.size() + 8);
                std::vector<char> a(n + 1, 'x'), b(n + 1, 'x');
                const int ka = oldFitEllipsis(atlas, s.c_str(), st, maxW, a.data(), n);
                const int kb = text::fitEllipsis(atlas, s.c_str(), st, maxW, b.data(), n);
                if (ka == kb && std::strcmp(a.data(), b.data()) == 0)
                    ++same[face];
                else if (shown++ < 5)
                    std::printf("INFO     differs (face %d): '%s' maxW %.9g n %zu: old %d '%s', new %d '%s'\n", face,
                                s.c_str(), static_cast<double>(maxW), n, ka, a.data(), kb, b.data());
                cut[face] += ka >= 0 && static_cast<size_t>(ka) < s.size() ? 1 : 0;
            }
        }
        std::printf("INFO     %d random cases a face; cut: font 0 %d, loaded %d\n", rounds, cut[0], cut[1]);
        P.eq("random.font0.same", same[0], rounds);
        P.eq("random.loaded.same", same[1], rounds);
    }

    // ---- 20,000 characters -----------------------------------------------------------------------------------------
    {
        const std::string s(20000, 'a');
        std::vector<char> out(s.size() + 16);
        for (int face = 0; face < 2; ++face)
        {
            TextStyle st;
            st.font = face == 0 ? uint16_t(0) : latin;
            const auto t = std::chrono::steady_clock::now();
            const int kept = text::fitEllipsis(atlas, s.c_str(), st, 100.0f, out.data(), out.size());
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            std::printf("INFO     fitEllipsis of 20,000 characters, %s: %.2f ms (kept %d)\n",
                        face == 0 ? "font 0" : "loaded face", ms, kept);
            P.le(face == 0 ? "time.font0_ms" : "time.loaded_ms", ms, 200.0);     // 0.85 s and 3.4 s before
        }
    }

    // ---- positions without kerning -----------------------------------------------------------------------------------
    {
        TextStyle st;
        st.font = latin;
        st.px = 48.0f;
        float kerned[8] = {}, plain[8] = {};
        const size_t a = text::positions(atlas, "AVATAR", st, kerned, 8, true);
        const size_t b = text::positions(atlas, "AVATAR", st, plain, 8, false);
        float sum = 0.0f;
        for (const char c : std::string("AVATAR"))
        {
            const char one[2] = { c, 0 };
            sum += text::width(atlas, one, st);
        }
        float same[8] = {};
        text::positions(atlas, "AVATAR", st, same, 8);
        bool equalDefault = true;
        for (int i = 0; i < 6; ++i)
            equalDefault = equalDefault && same[i] == kerned[i];
        std::printf("INFO     AVATAR at 48 px: kerned %.3f, unkerned %.3f, sum of advances %.3f\n",
                    static_cast<double>(kerned[5]), static_cast<double>(plain[5]), static_cast<double>(sum));
        P.eq("positions.unkerned", a == 6 && b == 6 && equalDefault && plain[5] > kerned[5], 1);
        P.near("positions.unkerned.advances", plain[5], sum, 1e-3);
        TextStyle bundled;
        float f0a[8] = {}, f0b[8] = {};
        text::positions(atlas, "AVATAR", bundled, f0a, 8, false);
        text::positions(atlas, "AVATAR", bundled, f0b, 8);
        P.eq("positions.font0_unchanged", std::memcmp(f0a, f0b, sizeof f0a) == 0, 1);
    }

    // ---- FontInfo additions ------------------------------------------------------------------------------------------
    {
        fonts::FontInfo i;
        P.eq("info.family", fonts::info(latin, i) && i.family == "Inter" && i.source.empty() && !i.kerningOff, 1);
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "fg_text_ellipsis_face.ttf";
        if (std::FILE* f = std::fopen(file.string().c_str(), "wb"))
        {
            std::fwrite(fx::latinTtf, 1, sizeof fx::latinTtf, f);
            std::fclose(f);
        }
        const uint16_t fromFile = fonts::loadFile(file.string().c_str(), "from-file", &why);
        fonts::FontInfo j;
        P.eq("info.source", fromFile != 0 && fonts::info(fromFile, j) && j.source == file.string()
                                && j.family == "Inter" && j.name == "from-file", 1);
        fonts::unload(fromFile);
        std::error_code ec;
        std::filesystem::remove(file, ec);
        // A face without a name table is known by its registry name.
        std::vector<uint8_t> b(fx::latinTtf, fx::latinTtf + sizeof fx::latinTtf);
        for (uint32_t r = 0, n = (uint32_t(b[4]) << 8) | b[5]; r < n; ++r)
            if (std::memcmp(b.data() + 12 + 16 * r, "name", 4) == 0)
                std::memcpy(b.data() + 12 + 16 * r, "nam_", 4);
        const uint16_t nameless = fonts::load(b, "nameless");
        fonts::FontInfo k;
        P.eq("info.family.fallback", nameless != 0 && fonts::info(nameless, k) && k.family == "nameless", 1);
        fonts::unload(nameless);
        // loadSystemUi names its file when it finds one (none in a browser or a bare container).
        std::string sysWhy;
        const uint16_t sys = fonts::loadSystemUi(&sysWhy);
        fonts::FontInfo s;
        const bool sysOk = sys == 0 || (fonts::info(sys, s) && !s.source.empty() && !s.family.empty());
        std::printf("INFO     loadSystemUi: %s\n", sys != 0 ? (s.source + " (" + s.family + ")").c_str() : sysWhy.c_str());
        P.eq("info.system_ui_source", sysOk, 1);
    }

    fonts::unload(latin);
    return P.finish();
}

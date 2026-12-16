#include <funkgui/text/TextFit.h>

#include "FontsDetail.h"
#include "TrueType.h"

#include <funkgui/text/BundledFont.h>
#include <funkgui/text/FontService.h>

#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace funkgui::text
{
    namespace
    {
        constexpr char   kEllipsis[] = "\xE2\x80\xA6";          // U+2026 HORIZONTAL ELLIPSIS
        constexpr size_t kEllipsisBytes = sizeof(kEllipsis) - 1;

        constexpr bool isDigit(uint32_t cp) noexcept { return cp >= '0' && cp <= '9'; }
    }

    uint32_t decodeUtf8(const char*& p) noexcept
    {
        // HR SdfCanvas.cpp:31-51. char is signed on arm64, so each byte is read as unsigned: passing a raw char to
        // glyph() turned every byte of a multi-byte sequence negative and dropped it.
        const auto b0 = static_cast<unsigned char>(*p++);
        if (b0 < 0x80u)
            return b0;

        int extra = 0;
        uint32_t cp = 0;
        if ((b0 & 0xE0u) == 0xC0u)      { extra = 1; cp = b0 & 0x1Fu; }
        else if ((b0 & 0xF0u) == 0xE0u) { extra = 2; cp = b0 & 0x0Fu; }
        else if ((b0 & 0xF8u) == 0xF0u) { extra = 3; cp = b0 & 0x07u; }
        else return 0;

        for (int i = 0; i < extra; ++i)
        {
            const auto b = static_cast<unsigned char>(*p);
            if ((b & 0xC0u) != 0x80u)
                return 0;                                // also stops at the NUL, which is never consumed
            cp = (cp << 6) | (b & 0x3Fu);
            ++p;
        }
        return cp;
    }

    namespace
    {
        // One codepoint of HR SdfCanvas::textWidth's walk (width()'s loop body, shared with fitEllipsis so that both
        // make the same float operations in the same order).
        inline void bundledStep(const FontAtlasSdf& f, const TextStyle& st, float scale, float digit, const char*& p,
                                float& w) noexcept
        {
            const uint32_t cp = decodeUtf8(p);
            if (cp == ' ')
            {
                w += f.spaceAdvance() * scale + st.tracking;
                return;
            }
            if (st.tabular && isDigit(cp))
            {
                w += digit + st.tracking;
                return;
            }
            if (const auto* g = f.glyph(cp))
                w += g->advance * scale + st.tracking;
        }
    }

    float width(const FontAtlasSdf& f, const char* utf8, const TextStyle& st) noexcept
    {
        if (st.font != 0)
            return fonts::detail::width(utf8, st);       // v0.29.0: a loaded face (text/Fonts.h)
        if (utf8 == nullptr || !f.baked())
            return 0.0f;

        // HR SdfCanvas::textWidth, operation for operation.
        const float scale = st.px / FontAtlasSdf::kBasePx;
        const float digit = f.maxDigitAdvance() * scale;
        float w = 0.0f;
        for (const char* p = utf8; *p != 0;)
            bundledStep(f, st, scale, digit, p, w);
        // Tracking is trailing space after the last glyph; excluding it keeps centred and right-aligned runs
        // optically correct.
        return w > 0.0f ? w - st.tracking : 0.0f;
    }

    bool fits(const FontAtlasSdf& f, const char* utf8, const TextStyle& st, float maxW) noexcept
    {
        return width(f, utf8, st) <= maxW;
    }

    // v0.29.0 (the security review: it was O(n^2), measuring every candidate from the start): one pass. The rule is
    // unchanged: the answer is the longest cut `end` (a codepoint boundary: 0, or a byte that is not a continuation
    // byte, before strlen) whose `keep` (end without the spaces before it) fits the buffer and whose prefix + U+2026
    // fits maxW. keep never decreases as end grows, and whether a cut qualifies depends on keep alone, so the longest
    // qualifying cut is the one with the largest qualifying keep: a forward pass that remembers the last qualifying
    // keep finds it. A candidate is measured by branching the walk's state at keep over the ellipsis: decodeUtf8
    // never reads past a byte that is not a continuation byte (keep is one, as is the ellipsis's lead), so the prefix
    // decodes into the same codepoints alone and inside the string, and the sum is the same float operations in the
    // same order as width(prefix + ellipsis): the result is bit for bit the old search's.
    int fitEllipsis(const FontAtlasSdf& f, const char* utf8, const TextStyle& st, float maxW, char* out,
                    size_t n) noexcept
    {
        if (out == nullptr || n == 0)
            return -1;
        out[0] = 0;
        if (utf8 == nullptr)
            return 0;

        const size_t len = std::strlen(utf8);
        if (len < n && fits(f, utf8, st, maxW))
        {
            std::memcpy(out, utf8, len + 1);
            return static_cast<int>(len);
        }

        long best = -1;
        if (st.font != 0)
            best = fonts::detail::ellipsisKeep(utf8, len, st, maxW, n, kEllipsis, kEllipsisBytes);
        else
        {
            const bool baked = f.baked();
            const float scale = st.px / FontAtlasSdf::kBasePx;
            const float digit = baked ? f.maxDigitAdvance() * scale : 0.0f;
            float w = 0.0f, atKeep = 0.0f;
            size_t keep = 0;
            for (const char* p = utf8;;)
            {
                const auto off = static_cast<size_t>(p - utf8);
                if (off >= len)
                    break;
                if ((off == 0 || (static_cast<unsigned char>(utf8[off]) & 0xC0u) != 0x80u) && keep + kEllipsisBytes < n)
                {
                    float c = atKeep;
                    if (baked)
                        for (const char* e = kEllipsis; *e != 0;)
                            bundledStep(f, st, scale, digit, e, c);
                    const float cw = baked && c > 0.0f ? c - st.tracking : 0.0f;
                    if (cw <= maxW)
                        best = static_cast<long>(keep);
                }
                const bool space = *p == ' ';
                if (baked)
                    bundledStep(f, st, scale, digit, p, w);
                else
                    decodeUtf8(p);
                if (!space)
                {
                    atKeep = w;
                    keep = static_cast<size_t>(p - utf8);
                }
            }
        }
        if (best < 0)
        {
            out[0] = 0;
            return 0;
        }
        const auto k = static_cast<size_t>(best);
        std::memcpy(out, utf8, k);
        std::memcpy(out + k, kEllipsis, kEllipsisBytes + 1);
        return static_cast<int>(k);
    }

    // ---- v0.29.0 -----------------------------------------------------------------------------------------------------

    namespace
    {
        // The bundled face's em as a fraction of its ascent + descent (the atlas's base height), from its own hhea and
        // head; JUCE's font height is hhea's ascender - descender. 0 when the embedded face cannot be read.
        float bundledEmPerHeight() noexcept
        {
            static const float ratio = []() noexcept {
                funkgui::detail::TrueTypeFace face;
                std::string why;
                const auto* p = static_cast<const uint8_t*>(BundledFont::data());
                if (p == nullptr || !face.open(std::vector<uint8_t>(p, p + BundledFont::size()), 0, why))
                    return 0.0f;
                return static_cast<float>(face.unitsPerEm())
                     / static_cast<float>(face.ascender() - face.descender());
            }();
            return ratio;
        }
    }

    TextMetrics metrics(const FontAtlasSdf& f, const TextStyle& st) noexcept
    {
        if (st.font != 0)
            return fonts::detail::metrics(st);
        TextMetrics m;
        if (!f.baked())
            return m;
        const float scale = st.px / FontAtlasSdf::kBasePx;
        m.ascent = f.ascent() * scale;
        m.descent = f.descent() * scale;
        m.lineHeight = f.lineHeight() * scale;
        m.capHeight = f.capHeight() * scale;
        m.xHeight = f.xHeight() * scale;
        m.em = st.px * bundledEmPerHeight();
        return m;
    }

    TextMetrics metrics(const TextStyle& st)
    {
        if (st.font != 0)
            return fonts::detail::metrics(st);
        return metrics(FontService::get().atlas(), st);
    }

    size_t positions(const FontAtlasSdf& f, const char* utf8, const TextStyle& st, float* xs, size_t n,
                     bool kerning) noexcept
    {
        if (st.font != 0)
            return fonts::detail::positions(utf8, st, xs, n, kerning);
        return positions(f, utf8, st, xs, n);            // the bundled face has no kerning
    }

    size_t positions(const FontAtlasSdf& f, const char* utf8, const TextStyle& st, float* xs, size_t n) noexcept
    {
        if (st.font != 0)
            return fonts::detail::positions(utf8, st, xs, n);
        if (utf8 == nullptr)
            return 0;
        // width()'s walk, the pen kept after each codepoint.
        const bool baked = f.baked();
        const float scale = st.px / FontAtlasSdf::kBasePx;
        const float digit = baked ? f.maxDigitAdvance() * scale : 0.0f;
        float pen = 0.0f;
        size_t count = 0;
        for (const char* p = utf8; *p != 0; ++count)
        {
            const uint32_t cp = decodeUtf8(p);
            if (baked)
            {
                if (cp == ' ')
                    pen += f.spaceAdvance() * scale + st.tracking;
                else if (st.tabular && isDigit(cp))
                    pen += digit + st.tracking;
                else if (const auto* g = f.glyph(cp))
                    pen += g->advance * scale + st.tracking;
            }
            if (xs != nullptr && count < n)
                xs[count] = pen;
        }
        return count;
    }
}

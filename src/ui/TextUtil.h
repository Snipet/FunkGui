#pragma once

// Private to src/ui: UTF-8 stepping, caret stops and word classes over std::string, and the filters bytes go through
// on their way into a field (sanitize: textArea; sanitizeLine: textInput). Shared by the text components (TextArea.cpp;
// ComponentText.cpp uses the filters). Offsets are bytes; every function clamps an offset past the end to the end.

#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace funkgui::ui::textutil
{

    inline bool cont(char c) noexcept { return (static_cast<uint8_t>(c) & 0xC0u) == 0x80u; }

    inline size_t prevCp(const std::string& s, size_t i) noexcept
    {
        if (i == 0)
            return 0;
        if (i > s.size())
            return s.size();
        --i;
        while (i > 0 && cont(s[i]))
            --i;
        return i;
    }

    inline size_t nextCp(const std::string& s, size_t i) noexcept
    {
        const size_t n = s.size();
        if (i >= n)
            return n;
        ++i;
        while (i < n && cont(s[i]))
            ++i;
        return i;
    }

    inline size_t boundary(const std::string& s, size_t i) noexcept
    {
        i = std::min(i, s.size());
        while (i > 0 && i < s.size() && cont(s[i]))
            --i;
        return i;
    }

    inline uint32_t cpAt(const std::string& s, size_t i) noexcept
    {
        if (i >= s.size())
            return 0;
        const char* p = s.data() + i;
        return funkgui::text::decodeUtf8(p);
    }

    inline size_t cpCount(std::string_view s) noexcept
    {
        size_t n = 0;
        for (char c : s)
            n += cont(c) ? 0 : 1;
        return n;
    }

    // A code point that joins the one before it into one caret stop: combining marks, variation selectors, and a
    // zero-width joiner (which also binds the code point after it).
    inline bool extending(uint32_t c) noexcept
    {
        return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF)
            || (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xFE00 && c <= 0xFE0F)
            || (c >= 0xE0100 && c <= 0xE01EF) || c == 0x200D;
    }

    inline bool isStop(const std::string& s, size_t i) noexcept
    {
        if (i == 0 || i >= s.size())
            return true;
        if (cont(s[i]))
            return false;
        if (s[i - 1] == '\n')
            return true;
        if (extending(cpAt(s, i)))
            return false;
        return cpAt(s, prevCp(s, i)) != 0x200D;
    }

    inline size_t nextStop(const std::string& s, size_t i) noexcept
    {
        i = nextCp(s, i);
        while (i < s.size() && !isStop(s, i))
            i = nextCp(s, i);
        return i;
    }

    inline size_t prevStop(const std::string& s, size_t i) noexcept
    {
        i = prevCp(s, i);
        while (i > 0 && !isStop(s, i))
            i = prevCp(s, i);
        return i;
    }

    inline size_t stopFloor(const std::string& s, size_t i) noexcept
    {
        i = boundary(s, i);
        while (i > 0 && !isStop(s, i))
            i = prevCp(s, i);
        return i;
    }

    inline size_t stopCeil(const std::string& s, size_t i) noexcept
    {
        i = boundary(s, i);
        while (i < s.size() && !isStop(s, i))
            i = nextCp(s, i);
        return i;
    }

    // 0 blank (space, tab), 1 word (letters, digits, '_', any non-ASCII), 2 punctuation, 3 a line feed (its own
    // class, so word moves and a double press stop at line ends).
    inline int classAt(const std::string& s, size_t i) noexcept
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '\n')
            return 3;
        if (c == ' ' || c == '\t')
            return 0;
        if (c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
            return 1;
        return 2;
    }

    inline size_t wordLeft(const std::string& s, size_t i) noexcept
    {
        while (i > 0 && classAt(s, prevCp(s, i)) == 0)
            i = prevCp(s, i);
        if (i == 0)
            return 0;
        const int k = classAt(s, prevCp(s, i));
        if (k == 3)
            return prevCp(s, i);
        while (i > 0 && classAt(s, prevCp(s, i)) == k)
            i = prevCp(s, i);
        return i;
    }

    inline size_t wordRight(const std::string& s, size_t i) noexcept
    {
        const size_t n = s.size();
        while (i < n && classAt(s, i) == 0)
            i = nextCp(s, i);
        if (i >= n)
            return n;
        const int k = classAt(s, i);
        if (k == 3)
            return i + 1;
        while (i < n && classAt(s, i) == k)
            i = nextCp(s, i);
        return i;
    }

    // The run of one class at offset i (a double press): [a, b); at a line's end, the run before it. Both ends are
    // caret stops (FIX-TEXT, REVIEW-E F6: punctuation followed by a combining mark is one stop, never split), and an
    // offset past the end is the end.
    inline void wordAt(const std::string& s, size_t i, size_t& a, size_t& b) noexcept
    {
        const size_t n = s.size();
        i = stopFloor(s, i);
        a = b = i;
        if (n == 0)
            return;
        size_t at = i < n ? i : prevCp(s, i);
        if (s[at] == '\n' && at > 0 && s[at - 1] != '\n')
            at = prevCp(s, at);
        const int k = classAt(s, at);
        if (k == 3)
            return;
        a = at;
        b = nextCp(s, at);
        while (a > 0 && classAt(s, prevCp(s, a)) == k)
            a = prevCp(s, a);
        while (b < n && classAt(s, b) == k)
            b = nextCp(s, b);
        a = stopFloor(s, a);
        b = stopCeil(s, b);
    }

    inline void appendUtf8(std::string& out, uint32_t c)
    {
        if (c < 0x80)
            out.push_back(static_cast<char>(c));
        else if (c < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else if (c < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (c >> 12)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (c >> 18)));
            out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }

    // The paste and adoption filter: keeps '\n' and '\t', turns "\r\n" and '\r' into '\n', drops the other C0
    // controls and DEL, replaces each malformed sequence (a stray continuation, a truncated, overlong or surrogate
    // sequence, > U+10FFFF) with U+FFFD. Returns whether anything changed.
    inline bool sanitize(std::string_view in, std::string& out)
    {
        out.clear();
        out.reserve(in.size());
        bool changed = false;
        const size_t n = in.size();
        size_t i = 0;
        while (i < n)
        {
            const unsigned char c = static_cast<unsigned char>(in[i]);
            if (c < 0x80)
            {
                ++i;
                if (c == '\r')
                {
                    out.push_back('\n');
                    if (i < n && in[i] == '\n')
                        ++i;
                    changed = true;
                }
                else if ((c < 0x20 && c != '\n' && c != '\t') || c == 0x7F)
                    changed = true;
                else
                    out.push_back(static_cast<char>(c));
                continue;
            }
            size_t len = 0;
            uint32_t cp = 0, lo = 0;
            if (c >= 0xC2 && c <= 0xDF)
            {
                len = 2;
                cp = c & 0x1Fu;
                lo = 0x80;
            }
            else if (c >= 0xE0 && c <= 0xEF)
            {
                len = 3;
                cp = c & 0x0Fu;
                lo = 0x800;
            }
            else if (c >= 0xF0 && c <= 0xF4)
            {
                len = 4;
                cp = c & 0x07u;
                lo = 0x10000;
            }
            bool ok = len > 0 && i + len <= n;
            for (size_t k = 1; ok && k < len; ++k)
            {
                const unsigned char d = static_cast<unsigned char>(in[i + k]);
                if ((d & 0xC0u) != 0x80u)
                    ok = false;
                else
                    cp = (cp << 6) | (d & 0x3Fu);
            }
            ok = ok && cp >= lo && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF);
            if (ok)
            {
                out.append(in.data() + i, len);
                i += len;
            }
            else
            {
                appendUtf8(out, 0xFFFD);
                changed = true;
                ++i;
                while (i < n && (static_cast<unsigned char>(in[i]) & 0xC0u) == 0x80u)
                    ++i;
            }
        }
        return changed;
    }

    // FIX-TEXT (REVIEW-E F2, F5): textInput's one rule for bytes entering it (typed, pasted, composed, adopted from the
    // application): sanitize() above, then each '\n' and '\t' becomes a space (one line). Returns whether anything
    // changed.
    inline bool sanitizeLine(std::string_view in, std::string& out)
    {
        bool changed = sanitize(in, out);
        for (char& c : out)
            if (c == '\n' || c == '\t')
            {
                c = ' ';
                changed = true;
            }
        return changed;
    }
}

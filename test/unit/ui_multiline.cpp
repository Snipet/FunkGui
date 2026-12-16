// FUNKGUI_TEST name=fg.ui.multiline timeout=300 gpu=0
//
// fg.ui.multiline: ui::multilineInput (ui/MultilineInput.h) through HeadlessHost, in the bundled monospaced face (where
// line breaks are computable by hand) and in the embedded Inter subset (text_fixtures.h). Typing and the value
// contract, UTF-8 (2-, 3-, 4-byte sequences, combining marks, invalid input), soft wrapping (spaces, long words,
// hanging trailing spaces, tabs, resize, wrap off), visual-line navigation with a goal x, Home/End and the upstream
// caret, word and document moves, selection rectangles across wrapped lines, the pointer (press, drag, double and
// triple press, shift, auto-scroll), the clipboard, undo/redo (coalescing, the byte bound, cleared by adoption),
// documentKey, composition, read-only and disabled, auto-grow feeding layout with measure-consistency rows, scrolling
// and the caret kept in view, the caret rect, a11y, a seeded robustness run of 10,000 operations against a plain
// std::u32string model, and the costs at 1 kB, 100 kB and 1 MB. Writes PNGs (both themes, both faces, a selection
// across wrapped lines, the composition underline, a notes-app-shaped pane). Spec rows only.

#include "text_fixtures.h"
#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextFit.h>
#include <funkgui/ui/Components.h>
#include <funkgui/ui/MultilineInput.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <string>
#include <vector>

// Allocation counting (the rest frames must not allocate): the global operator new replaced, as C++ allows a program
// to. GCC sees free() of what operator new returned once both are inlined: the pair is ours, so that is right.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
namespace
{
    std::atomic<uint64_t> gAllocs{ 0 };
}
void* operator new(std::size_t n)
{
    ++gAllocs;
    if (void* p = std::malloc(n > 0 ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept
{
    ++gAllocs;
    return std::malloc(n > 0 ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return ::operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }

namespace T = funkgui::test;
namespace fx = text_fixtures;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using funkgui::Key;
using funkgui::KeyEvent;
using uitest::FnView;

namespace
{
    // ---- helpers ------------------------------------------------------------------------------------------------

    std::string utf8(std::u32string_view s)
    {
        std::string out;
        for (char32_t c : s)
        {
            const uint32_t u = static_cast<uint32_t>(c);
            if (u < 0x80)
                out.push_back(static_cast<char>(u));
            else if (u < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (u >> 6)));
                out.push_back(static_cast<char>(0x80 | (u & 0x3F)));
            }
            else if (u < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (u >> 12)));
                out.push_back(static_cast<char>(0x80 | ((u >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (u & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0 | (u >> 18)));
                out.push_back(static_cast<char>(0x80 | ((u >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((u >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (u & 0x3F)));
            }
        }
        return out;
    }

    bool validUtf8(const std::string& s)
    {
        size_t i = 0;
        while (i < s.size())
        {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
            if (len == 0 || i + len > s.size())
                return false;
            for (size_t k = 1; k < len; ++k)
                if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
                    return false;
            i += len;
        }
        return true;
    }

    bool onBoundary(const std::string& s, int i)
    {
        return i >= 0 && static_cast<size_t>(i) <= s.size()
            && (static_cast<size_t>(i) == s.size() || (static_cast<unsigned char>(s[static_cast<size_t>(i)]) & 0xC0) != 0x80);
    }

    void type(View& v, std::u32string_view s)
    {
        for (char32_t c : s)
        {
            KeyEvent k;
            k.key = c == U' ' ? Key::space : Key::character;
            k.ch = c;
            v.key(k);
        }
    }

    void press(View& v, Key key, funkgui::Mods m = {})
    {
        KeyEvent k;
        k.key = key;
        k.mods = m;
        v.key(k);
    }

    void chord(View& v, char32_t c, bool shift = false)
    {
        KeyEvent k;
        k.key = Key::character;
        k.ch = c;
        k.mods.ctrl = true;                          // the hosts below say the command key is not Meta
        k.mods.shift = shift;
        v.key(k);
    }

    funkgui::Mods mods(bool shift, bool ctrl = false, bool alt = false)
    {
        funkgui::Mods m;
        m.shift = shift;
        m.ctrl = ctrl;
        m.alt = alt;
        return m;
    }

    MultilineInfo info(View& v, std::string_view id = "f", bool lines = false)
    {
        MultilineInfo i;
        multilineInfo(v, id, i, lines);
        return i;
    }

    std::string starts(const MultilineInfo& i)
    {
        std::string s;
        for (int k : i.lineStarts)
            s += (s.empty() ? "" : ",") + std::to_string(k);
        return s;
    }

    // A View with one field: value, options and the field's inline width; layout unsnapped.
    struct One
    {
        std::string value;
        int changes = 0;
        MultilineOptions opt;
        float width = 200.0f;
        bool disabled = false;
        std::function<void(Element&)> extra;
        FnView v;
        One(std::string initial, MultilineOptions o, float w, int themeH = 300)
            : value(std::move(initial)), opt(std::move(o)), width(w),
              v([this](BuildContext& cx)
                {
                    Element f = multilineInput(cx, "f", value, [this](const std::string& s) { value = s; ++changes; }, opt);
                    f.p(0).border(0.0f).w(width).minW(0).disabled(disabled);
                    if (extra)
                        extra(f);
                    return div().p(10).child(std::move(f)).child(div().id("after").focusable().h(10));
                },
                ViewOptions{ 400, themeH, 0, 0, true, 0.0f })
        {
        }
    };

    // ---- the robustness model: a std::u32string with the same operations ----------------------------------------

    bool mExt(char32_t c)
    {
        return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF)
            || (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xFE00 && c <= 0xFE0F)
            || (c >= 0xE0100 && c <= 0xE01EF) || c == 0x200D;
    }

    int mClass(char32_t c)
    {
        if (c == U'\n')
            return 3;
        if (c == U' ' || c == U'\t')
            return 0;
        if (c >= 0x80 || c == U'_' || (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z'))
            return 1;
        return 2;
    }

    struct Model
    {
        enum Kind { none, typing, back, fwd, other };
        struct Entry
        {
            std::u32string before;
            size_t bc = 0, ba = 0;
            std::u32string after;
            size_t ac = 0;
            bool lastWs = false;
        };
        std::u32string t;
        size_t caret = 0, anchor = 0;
        std::vector<Entry> undo, redo;
        Kind last = none;
        std::u32string clip;

        bool stop(size_t i) const
        {
            if (i == 0 || i >= t.size())
                return true;
            if (t[i - 1] == U'\n')
                return true;
            if (mExt(t[i]))
                return false;
            return t[i - 1] != 0x200D;
        }
        size_t nextStop(size_t i) const
        {
            i = std::min(i + 1, t.size());
            while (i < t.size() && !stop(i))
                ++i;
            return i;
        }
        size_t prevStop(size_t i) const
        {
            i = i > 0 ? i - 1 : 0;
            while (i > 0 && !stop(i))
                --i;
            return i;
        }
        size_t floorStop(size_t i) const
        {
            while (i > 0 && !stop(i))
                --i;
            return i;
        }
        size_t ceilStop(size_t i) const
        {
            while (i < t.size() && !stop(i))
                ++i;
            return i;
        }
        size_t wordLeft(size_t i) const
        {
            while (i > 0 && mClass(t[i - 1]) == 0)
                --i;
            if (i == 0)
                return 0;
            const int k = mClass(t[i - 1]);
            if (k == 3)
                return i - 1;
            while (i > 0 && mClass(t[i - 1]) == k)
                --i;
            return i;
        }
        size_t wordRight(size_t i) const
        {
            while (i < t.size() && mClass(t[i]) == 0)
                ++i;
            if (i >= t.size())
                return t.size();
            const int k = mClass(t[i]);
            if (k == 3)
                return i + 1;
            while (i < t.size() && mClass(t[i]) == k)
                ++i;
            return i;
        }
        bool sel() const { return caret != anchor; }
        size_t lo() const { return std::min(caret, anchor); }
        size_t hi() const { return std::max(caret, anchor); }

        void edit(size_t from, size_t to, const std::u32string& ins, Kind k)
        {
            if (ins.empty() && from == to)
                return;
            bool co = false;
            if (!sel() && k == last && !undo.empty() && k != other)
            {
                if (k == typing)
                {
                    const bool ws = ins[0] == U' ' || ins[0] == U'\t' || ins[0] == U'\n';
                    co = !(ws && !undo.back().lastWs);
                }
                else
                    co = true;
            }
            redo.clear();
            if (!co)
                undo.push_back({ t, caret, anchor, {}, 0, false });
            t.replace(from, to - from, ins);
            caret = anchor = from + ins.size();
            undo.back().after = t;
            undo.back().ac = caret;
            if (k == typing)
            {
                const char32_t e = ins.back();
                undo.back().lastWs = e == U' ' || e == U'\t' || e == U'\n';
            }
            last = k;
        }
        void move(size_t to, bool extend)
        {
            caret = to;
            if (!extend)
                anchor = caret;
            last = none;
        }
        void doUndo()
        {
            if (undo.empty())
                return;
            Entry e = undo.back();
            undo.pop_back();
            t = e.before;
            caret = e.bc;
            anchor = e.ba;
            redo.push_back(e);
            last = none;
        }
        void doRedo()
        {
            if (redo.empty())
                return;
            Entry e = redo.back();
            redo.pop_back();
            t = e.after;
            caret = anchor = e.ac;
            undo.push_back(e);
            last = none;
        }
        size_t byteOf(size_t cp) const { return utf8(std::u32string_view(t).substr(0, cp)).size(); }
    };

    std::string jsonMs(double ms)
    {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.4f", ms);
        return buf;
    }

    double msSince(std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }

    // Prose of about `bytes` bytes: words, paragraphs of about 400 bytes.
    std::string prose(size_t bytes, uint32_t seed)
    {
        static const char* words[] = { "the", "quick", "brown", "fox", "jumps", "over", "lazy", "dog", "while",
                                        "a", "gentle", "breeze", "carries", "notes", "across", "quiet", "fields",
                                        "of", "early", "summer", "and", "everything", "seems", "possible" };
        std::mt19937 rng(seed);
        std::string s;
        size_t para = 0;
        while (s.size() < bytes)
        {
            const char* w = words[rng() % (sizeof words / sizeof *words)];
            s += w;
            para += std::char_traits<char>::length(w) + 1;
            if (para > 400)
            {
                s += ".\n";
                para = 0;
            }
            else
                s += ' ';
        }
        s.resize(bytes);
        return s;
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.multiline", "", argc, argv);
    std::string why;
    const uint16_t inter = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "inter-latin", &why);
    P.eq("font.loaded", inter != 0, 1);
    const funkgui::FontAtlasSdf& atlas = funkgui::FontService::get().atlas();
    funkgui::TextStyle bundled;                      // the root's fontSize 13 in the bundled face
    const float A = funkgui::text::width(atlas, "a", bundled);   // the monospaced advance
    const float LH = funkgui::text::metrics(bundled).lineHeight;
    P.ge("face.advance", A, 1.0);
    P.near("face.monospaced", funkgui::text::width(atlas, "aaaaaaaaaa", bundled), 10.0 * A, 1e-3);

    // ---- typing, Enter, the reported value, a11y, the caret rect ----------------------------------------------------
    {
        One o("", MultilineOptions{ .placeholder = "Write here", .label = "Body" }, 200.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        P.eq("type.wants_text_unfocused", o.v.wantsTextInput(), 0);
        const Rect b = o.v.bounds("f");
        host.click(b.x + 5, b.y + 5);
        P.eq("type.focused", o.v.isFocused("f"), 1);
        P.eq("type.wants_text", o.v.wantsTextInput(), 1);
        P.eq("type.cursor", static_cast<int>(host.cursor()), static_cast<int>(funkgui::Cursor::text));
        type(o.v, U"Hello");
        press(o.v, Key::enter);
        type(o.v, U"World");
        P.eq("type.value", o.value == "Hello\nWorld", 1);
        P.eq("type.changes", o.changes, 11);
        MultilineInfo i = info(o.v);
        P.eq("type.caret", i.caret, 11);
        P.eq("type.lines", i.visualLines, 2);
        P.near("type.line_height", i.lineHeight, LH, 1e-3);
        const Rect ir = o.v.textInputRect();
        P.near("type.caret_rect_x", ir.x, b.x + 5.0f * A, 0.01);
        P.near("type.caret_rect_y", ir.y, b.y + LH, 0.01);
        P.near("type.caret_rect_h", ir.h, LH, 0.01);
        P.near("type.info_caret_x", i.caretRect.x, ir.x, 0.01);
        const auto items = host.accessibility();
        const funkgui::A11yItem* it = nullptr;
        for (const auto& x : items)
            if (x.title == "Body")
                it = &x;
        P.eq("a11y.item", it != nullptr, 1);
        P.eq("a11y.role", it != nullptr && it->role == funkgui::a11yrole::editableText, 1);
        P.eq("a11y.value", it != nullptr && it->value == "Hello\nWorld", 1);
        // rows: 3 lines of content by default
        P.near("size.rows", b.h, 3.0 * LH, 0.01);
        // Ctrl+Enter submits only when asked
        press(o.v, Key::enter, mods(false, true));
        P.eq("type.ctrl_enter_no_newline", o.value == "Hello\nWorld", 1);
        // the default style: the type's rule from StyleSheet::defaults()
        FnView s([](BuildContext& cx) { return div().p(10).child(multilineInput(cx, "f", "x", nullptr)); },
                 ViewOptions{ 400, 200, 0, 0, true, 0.0f });
        HeadlessHost h2(s, 0, 1.0f);
        h2.tick(1);
        const Style* cs = s.computedStyle("f");
        P.eq("style.registered", cs != nullptr && cs->layout.minWidth == Length(160), 1);
        P.eq("style.radius", cs != nullptr && cs->visual.borderRadius.topLeft == 6.0f, 1);
    }

    // ---- placeholder, maxLength, submit ------------------------------------------------------------------------------
    {
        std::string submitted;
        One o("", MultilineOptions{ .placeholder = "Say", .maxLength = 5,
                                    .onSubmit = [&](const std::string& s) { submitted = s; } },
              200.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        host.draw();
        const funkgui::PrimList& l0 = host.draw();
        P.ge("placeholder.drawn", uitest::textPrims(l0), 3);
        o.v.focus("f");
        type(o.v, U"abcdefg");
        P.eq("maxlen.cut", o.value == "abcde", 1);
        press(o.v, Key::left);
        type(o.v, U"é");
        P.eq("maxlen.full", o.value == "abcde", 1);
        press(o.v, Key::backspace);
        type(o.v, U"éé");
        P.eq("maxlen.code_points", o.value == "abc\xC3\xA9" "e", 1);
        press(o.v, Key::enter, mods(false, true));
        P.eq("submit.ctrl_enter", submitted == o.value, 1);
    }

    // ---- UTF-8: 2-, 3-, 4-byte sequences, combining marks, invalid input ---------------------------------------------
    {
        One o("", {}, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        type(o.v, U"aé€\U0001F600b");       // a é € 😀 b: 1 + 2 + 3 + 4 + 1 bytes
        P.eq("utf8.bytes", static_cast<int>(o.value.size()), 11);
        press(o.v, Key::left);
        P.eq("utf8.left_1", info(o.v).caret, 10);
        press(o.v, Key::left);
        P.eq("utf8.left_4byte", info(o.v).caret, 6);
        press(o.v, Key::left);
        P.eq("utf8.left_3byte", info(o.v).caret, 3);
        press(o.v, Key::left);
        P.eq("utf8.left_2byte", info(o.v).caret, 1);
        press(o.v, Key::del);
        P.eq("utf8.delete_2byte", o.value == "a\xE2\x82\xAC\xF0\x9F\x98\x80" "b", 1);
        press(o.v, Key::right, mods(true));
        P.eq("utf8.shift_right", info(o.v).anchor == 1 && info(o.v).caret == 4, 1);
        // combining: e + U+0301 is one stop; Backspace takes the mark only, Delete the whole cluster
        chord(o.v, U'a');
        type(o.v, U"xéy");
        P.eq("comb.value", o.value == "xe\xCC\x81y", 1);
        press(o.v, Key::left);
        press(o.v, Key::left);
        P.eq("comb.left_over_cluster", info(o.v).caret, 1);
        press(o.v, Key::right);
        P.eq("comb.right_over_cluster", info(o.v).caret, 4);
        press(o.v, Key::backspace);
        P.eq("comb.backspace_mark", o.value == "xey", 1);
        type(o.v, U"́");
        press(o.v, Key::left);
        press(o.v, Key::del);
        P.eq("comb.delete_cluster", o.value == "xy", 1);
        // a joiner binds both sides: woman ZWJ laptop
        chord(o.v, U'a');
        type(o.v, U"\U0001F469‍\U0001F4BB!");
        press(o.v, Key::left);
        press(o.v, Key::left);
        P.eq("zwj.one_stop", info(o.v).caret, 0);
        // invalid UTF-8 pasted: replaced, never split
        chord(o.v, U'a');
        host.setClipboard(std::string("ok\xC3(\xE2\x82\xF0\x9F\x98\x80\x80\xFFz", 13));
        chord(o.v, U'v');
        P.eq("paste.invalid_valid", validUtf8(o.value), 1);
        P.eq("paste.invalid_value", o.value == "ok\xEF\xBF\xBD(\xEF\xBF\xBD\xF0\x9F\x98\x80\xEF\xBF\xBD\xEF\xBF\xBDz", 1);
        // control characters dropped, \r\n and \r normalised, tabs and \n kept
        chord(o.v, U'a');
        host.setClipboard(std::string("a\r\nb\rc\td\x01\x7F" "e\n", 12));
        chord(o.v, U'v');
        P.eq("paste.controls", o.value == "a\nb\nc\tde\n", 1);
        // an adopted value is filtered too, and reported only when edited
        o.value = std::string("p\r\nq\xFF", 5);
        o.v.invalidate();
        host.tick(1);
        P.eq("adopt.filtered_shown", info(o.v).text == "p\nq\xEF\xBF\xBD", 1);
        P.eq("adopt.raw_kept", o.value.size(), 5);
        host.tick(2);
        P.eq("adopt.no_loop", info(o.v).undoSteps, 0);
    }

    // ---- wrapping in the bundled face (exact breaks) ---------------------------------------------------------------
    {
        One o("aaaa bbbb cccc", {}, 10.0f * A);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        P.eq("wrap.words", starts(info(o.v, "f", true)) == "0,10", 1);
        P.near("wrap.width", info(o.v).contentWidth, 10.0 * A, 1e-3);
        o.value = "abcdefghijklmnopqrstuvwxy";
        o.v.invalidate();
        host.tick(1);
        P.eq("wrap.long_word", starts(info(o.v, "f", true)) == "0,10,20", 1);
        o.value = "aaaa      bbbb";               // six spaces hang at the first line's end
        o.v.invalidate();
        host.tick(1);
        P.eq("wrap.trailing_spaces_hang", starts(info(o.v, "f", true)) == "0,10", 1);
        o.value = "aaaaaaaaa bb";                 // 9 + space fits exactly; "bb" wraps
        o.v.invalidate();
        host.tick(1);
        P.eq("wrap.exact_fit", starts(info(o.v, "f", true)) == "0,10", 1);
        o.value = "aa bb\n\ncc dd ee ff";
        o.v.invalidate();
        host.tick(1);
        MultilineInfo i = info(o.v, "f", true);
        P.eq("wrap.hard_breaks", starts(i) == "0,6,7,16", 1);
        P.eq("wrap.paragraphs", i.paragraphs, 3);
        // tabs: stops every 4 advances from the visual line's start
        o.value = "a\tb\tc";
        o.v.invalidate();
        host.tick(1);
        o.v.focus("f");
        press(o.v, Key::end, mods(false, true));
        host.tick(1);
        P.near("tab.stops", info(o.v).caretRect.x - o.v.bounds("f").x, 9.0 * A, 1e-3);
        // a resize re-wraps
        o.value = "aaaa bbbb cccc dddd";
        o.width = 15.0f * A;
        o.v.invalidate();
        host.tick(1);
        P.eq("wrap.resize_15", starts(info(o.v, "f", true)) == "0,15", 1);
        o.width = 5.0f * A;
        o.v.invalidate();
        host.tick(1);
        P.eq("wrap.resize_5", starts(info(o.v, "f", true)) == "0,5,10,15", 1);
        // wrap off: one line per paragraph, scrolled to the caret
        o.opt.wrap = false;
        o.value = "abcdefghijklmnopqrstuvwxyz\nshort";
        o.width = 10.0f * A;
        o.v.invalidate();
        host.tick(1);
        i = info(o.v, "f", true);
        P.eq("nowrap.lines", starts(i) == "0,27", 1);
        press(o.v, Key::home, mods(false, true));
        press(o.v, Key::end);
        host.tick(1);
        i = info(o.v);
        P.near("nowrap.scrolled", i.scrollX, 26.0 * A + 2.0f - 10.0f * A, 1e-2);
        P.le("nowrap.caret_in_view", i.caretRect.x, o.v.bounds("f").right());
    }

    // ---- navigation: visual lines with a goal x, Home/End upstream, words, document, pages -------------------------
    {
        // lines: "aaaa bbbb " | "cccc dddd " | "e" ; "xy" ; "mmmmmmmmmm"  (starts 0, 10, 20, 22, 25)
        One o("aaaa bbbb cccc dddd e\nxy\nmmmmmmmmmm", {}, 10.0f * A);
        o.opt.rows = 4;
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        MultilineInfo i = info(o.v, "f", true);
        P.eq("nav.lines", starts(i) == "0,10,20,22,25", 1);
        press(o.v, Key::home, mods(false, true));
        press(o.v, Key::right);
        press(o.v, Key::right);
        press(o.v, Key::right);
        P.eq("nav.right", info(o.v).caret, 3);
        press(o.v, Key::down);
        P.eq("nav.down_same_x", info(o.v).caret, 13);
        press(o.v, Key::down);
        P.eq("nav.down_short_line", info(o.v).caret, 21);   // "e": its end is nearest to x 3
        press(o.v, Key::down);
        P.eq("nav.down_shorter", info(o.v).caret, 24);      // "xy": its end
        press(o.v, Key::down);
        P.eq("nav.goal_kept", info(o.v).caret, 28);         // back to x 3 on "mmmmmmmmmm"
        press(o.v, Key::up);
        press(o.v, Key::up);
        press(o.v, Key::up);
        P.eq("nav.up_goal", info(o.v).caret, 13);
        press(o.v, Key::end);
        i = info(o.v);
        P.eq("nav.end_soft_upstream", i.caret == 20 && i.caretUpstream, 1);
        P.near("nav.end_shown_on_line", i.caretRect.y - o.v.bounds("f").y + i.scrollY, LH, 1e-3);
        press(o.v, Key::home);
        P.eq("nav.home_visual", info(o.v).caret, 10);
        press(o.v, Key::end, mods(true));
        i = info(o.v);
        P.eq("nav.shift_end", i.anchor == 10 && i.caret == 20, 1);
        press(o.v, Key::right, mods(false, true));
        P.eq("nav.word_right", info(o.v).caret, 21);        // from 20 over "e"
        press(o.v, Key::right, mods(false, true));
        P.eq("nav.word_right_line_feed", info(o.v).caret, 22);
        press(o.v, Key::left, mods(false, true));
        P.eq("nav.word_left_line_feed", info(o.v).caret, 21);
        press(o.v, Key::left, mods(false, true));
        P.eq("nav.word_left", info(o.v).caret, 20);
        press(o.v, Key::end, mods(false, true));
        P.eq("nav.doc_end", info(o.v).caret, static_cast<int>(o.value.size()));
        press(o.v, Key::home, mods(true, true));
        i = info(o.v);
        P.eq("nav.doc_home_extends", i.caret == 0 && i.anchor == static_cast<int>(o.value.size()), 1);
        press(o.v, Key::right);
        P.eq("nav.collapse_right", info(o.v).caret, static_cast<int>(o.value.size()));
        press(o.v, Key::home, mods(false, true));
        press(o.v, Key::pageDown);
        P.eq("nav.page_down", info(o.v).caret, 22);        // 4 rows: 3 lines down
        press(o.v, Key::pageUp);
        P.eq("nav.page_up", info(o.v).caret, 0);
        press(o.v, Key::down, mods(false, true));
        P.eq("nav.paragraph_down", info(o.v).caret, 21);
        press(o.v, Key::down, mods(false, true));
        P.eq("nav.paragraph_down2", info(o.v).caret, 24);
        press(o.v, Key::up, mods(false, true));
        P.eq("nav.paragraph_up", info(o.v).caret, 22);
        // word delete, line delete
        press(o.v, Key::home, mods(false, true));
        press(o.v, Key::del, mods(false, true));
        P.eq("del.word", o.value.rfind(" bbbb", 0) == 0, 1);
        press(o.v, Key::backspace, mods(false, false, true));
        P.eq("del.word_none_before", o.value.rfind(" bbbb", 0) == 0, 1);

        // the selection painted across wrapped lines: [2, 12) of "aaaa bbbb |cccc"
        One s("aaaa bbbb cccc", {}, 10.0f * A);
        HeadlessHost hs(s.v, 0, 1.0f);
        hs.setCommandKeyIsMeta(false);
        hs.tick(1);
        s.v.focus("f");
        press(s.v, Key::home, mods(false, true));
        press(s.v, Key::right);
        press(s.v, Key::right);
        for (int k = 0; k < 10; ++k)
            press(s.v, Key::right, mods(true));
        i = info(s.v);
        const Rect fb = s.v.bounds("f");
        P.eq("sel.rects", static_cast<int>(i.selectionRects.size()), 2);
        if (i.selectionRects.size() == 2)
        {
            P.eq("sel.rect0", uitest::same(i.selectionRects[0], { fb.x + 2 * A, fb.y, 8 * A, LH }, 1e-3f), 1);
            P.eq("sel.rect1", uitest::same(i.selectionRects[1], { fb.x, fb.y + LH, 2 * A, LH }, 1e-3f), 1);
        }
        const funkgui::PrimList& l = hs.draw();
        const funkgui::Col selCol = s.v.tokens().color("accentDim");
        const std::vector<Rect> drawn = uitest::rrects(l, selCol);
        P.eq("sel.painted", static_cast<int>(drawn.size()), 2);
        // the painted rectangles are the reported ones, cut to the field's clip (the canvas stores clipped prims, so
        // compare within the 1.5 px apron the reconstruction takes off)
        bool inside = drawn.size() == 2;
        for (size_t k = 0; inside && k < drawn.size(); ++k)
        {
            const Rect& d = drawn[k];
            const Rect& w = i.selectionRects[k];
            inside = d.x >= w.x - 0.01f && d.y >= w.y - 0.01f && d.right() <= w.right() + 0.01f
                  && d.bottom() <= w.bottom() + 0.01f && d.w >= w.w - 1.6f && d.h >= w.h - 1.6f;
        }
        P.eq("sel.painted_geometry", inside, 1);
        // a selected line feed paints a space-wide block
        s.value = "ab\ncd";
        s.v.invalidate();
        hs.tick(1);
        chord(s.v, U'a');
        i = info(s.v);
        P.eq("sel.line_feed_block", i.selectionRects.size() == 2 && std::fabs(i.selectionRects[0].w - 3 * A) < 1e-3f, 1);
    }

    // ---- the pointer: press, drag, double and triple press, shift, auto-scroll -------------------------------------
    {
        std::string text;
        for (int k = 0; k < 30; ++k)
            text += "line " + std::to_string(k) + (k < 29 ? "\n" : "");
        One o(text, {}, 20.0f * A);
        o.opt.rows = 5;
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        const Rect b = o.v.bounds("f");
        host.click(b.x + 2.2f * A, b.y + 1.5f * LH);
        P.eq("ptr.focus", o.v.isFocused("f"), 1);
        P.eq("ptr.click", info(o.v).caret, 7 + 2);          // line 1 starts at 7
        host.click(b.x + 4.0f * A, b.y + 2.5f * LH, mods(true));
        MultilineInfo i = info(o.v);
        P.eq("ptr.shift_click", i.anchor == 9 && i.caret == 18, 1);
        host.drag(b.x + 1.0f * A, b.y + 0.5f * LH, b.x + 3.0f * A, b.y + 3.5f * LH);
        i = info(o.v);
        P.eq("ptr.drag", i.anchor == 1 && i.caret == 24, 1);
        host.doubleClick(b.x + 1.4f * A, b.y + 0.5f * LH);
        i = info(o.v);
        P.eq("ptr.double_word", i.anchor == 0 && i.caret == 4, 1);
        funkgui::PointerEvent pe;
        pe.x = b.x + 1.0f * A;
        pe.y = b.y + 1.5f * LH;
        pe.clicks = 3;
        o.v.pointerMove(pe);
        o.v.pointerDown(pe);
        o.v.pointerUp(pe);
        i = info(o.v);
        P.eq("ptr.triple_paragraph", i.anchor == 7 && i.caret == 13, 1);
        // auto-scroll: hold the pointer below the field
        host.click(b.x + 1.0f * A, b.y + 0.5f * LH);
        host.press(b.x + 1.0f * A, b.y + 0.5f * LH);
        host.moveTo(b.x + 1.0f * A, b.bottom() + 30.0f, 4);
        const float s0 = info(o.v).scrollY;
        host.tick(30);
        i = info(o.v);
        P.ge("ptr.autoscroll_moved", i.scrollY - s0, 3.0 * LH);
        P.eq("ptr.autoscroll_selects", i.anchor == 1 && i.caret > 30, 1);
        P.eq("ptr.autoscroll_wants_rate", o.v.wantsFullRate(), 1);
        host.release();
        const float s1 = info(o.v).scrollY;
        host.tick(10);
        P.near("ptr.autoscroll_stops", info(o.v).scrollY, s1, 1e-4);
        // the wheel scrolls the field; at its end it lets the containers scroll
        o.v.blur();
        host.tick(1);
        const float s2 = info(o.v).scrollY;
        host.wheel(b.centreX(), b.centreY(), 50.0f / 256.0f);
        P.near("wheel.up", info(o.v).scrollY, std::max(0.0f, s2 - 3.0f * LH), 1e-3);
        // a press on the scrollbar track drags the thumb, not the caret
        const int caretBefore = info(o.v).caret;
        host.drag(b.right() - 4.0f, b.y + 2.0f, b.right() - 4.0f, b.bottom() - 2.0f, 6);
        i = info(o.v);
        P.near("bar.drag_to_end", i.scrollY, 30.0f * LH - 5.0f * LH, 0.5);
        P.eq("bar.caret_kept", i.caret, caretBefore);
    }

    // ---- clipboard, undo/redo, coalescing, the byte bound -----------------------------------------------------------
    {
        One o("", {}, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        type(o.v, U"hello world");
        P.eq("undo.coalesced_steps", info(o.v).undoSteps, 2);
        chord(o.v, U'z');
        P.eq("undo.word", o.value == "hello", 1);
        chord(o.v, U'z');
        P.eq("undo.all", o.value.empty(), 1);
        chord(o.v, U'z', true);
        chord(o.v, U'y');
        P.eq("redo", o.value == "hello world", 1);
        P.eq("redo.caret", info(o.v).caret, 11);
        press(o.v, Key::backspace);
        press(o.v, Key::backspace);
        press(o.v, Key::backspace);
        P.eq("undo.backspace_run", info(o.v).undoSteps, 3);
        chord(o.v, U'z');
        P.eq("undo.backspace_run_back", o.value == "hello world", 1);
        // clipboard
        press(o.v, Key::home, mods(false, true));
        press(o.v, Key::right, mods(true, true));
        chord(o.v, U'c');
        P.eq("clip.copy", host.log.lastCopy == "hello", 1);
        chord(o.v, U'x');
        P.eq("clip.cut", o.value == " world" && host.log.lastCopy == "hello", 1);
        press(o.v, Key::end, mods(false, true));
        host.setClipboard("\r\nline\r\n");
        chord(o.v, U'v');
        P.eq("clip.paste_keeps_newlines", o.value == " world\nline\n", 1);
        chord(o.v, U'z');
        P.eq("clip.paste_undo", o.value == " world", 1);
        // undo holds deltas: a 1 MB document typed in costs bytes per step, not copies of the text
        One big(prose(1u << 20, 7), {}, 300.0f);
        HeadlessHost hb(big.v, 0, 1.0f);
        hb.setCommandKeyIsMeta(false);
        hb.tick(1);
        big.v.focus("f");
        for (int k = 0; k < 50; ++k)
        {
            type(big.v, U"x");
            press(big.v, Key::left);
        }
        MultilineInfo bi = info(big.v);
        P.eq("undo.deltas_steps", bi.undoSteps, 50);
        P.le("undo.deltas_bytes", static_cast<double>(bi.undoBytes), 50.0 * 64.0);
        // the bound: steps are dropped oldest first, the newest always kept
        One small("", MultilineOptions{ .undoBytes = 400 }, 300.0f);
        HeadlessHost hs(small.v, 0, 1.0f);
        hs.setCommandKeyIsMeta(false);
        hs.tick(1);
        small.v.focus("f");
        std::string chunk(100, 'q');
        for (int k = 0; k < 10; ++k)
        {
            hs.setClipboard(chunk);
            chord(small.v, U'v');
        }
        MultilineInfo si = info(small.v);
        P.le("bound.bytes", static_cast<double>(si.undoBytes), 400.0);
        P.eq("bound.steps", si.undoSteps, 2);
        hs.setClipboard(std::string(1000, 'w'));
        chord(small.v, U'v');
        si = info(small.v);
        P.eq("bound.newest_kept", si.undoSteps == 1 && si.undoBytes > 400, 1);
        chord(small.v, U'z');
        P.eq("bound.newest_undoes", small.value.size(), 1000);
        // adoption clears undo, without a step and without onChange
        const int before = small.changes;
        small.value = "a new document";
        small.v.invalidate();
        hs.tick(1);
        si = info(small.v);
        P.eq("adopt.undo_cleared", si.undoSteps == 0 && si.redoSteps == 0 && si.undoBytes == 0, 1);
        P.eq("adopt.no_change_callback", small.changes, before);
        P.eq("adopt.caret_clamped", si.caret <= static_cast<int>(small.value.size()) && si.anchor <= si.caret, 1);
        chord(small.v, U'z');
        P.eq("adopt.undo_nothing", small.value == "a new document", 1);
    }

    // ---- documentKey: state per document --------------------------------------------------------------------------
    {
        std::vector<std::string> docs = { "first document\nwith two lines", "second", "third" };
        size_t shown = 0;
        int keep = 16;
        FnView v([&](BuildContext& cx)
                 {
                     MultilineOptions o;
                     o.documentKey = std::to_string(shown);
                     o.keepDocuments = keep;
                     return div().p(10).child(multilineInput(cx, "body", docs[shown],
                                                             [&](const std::string& s) { docs[shown] = s; }, o)
                                                  .w(300));
                 },
                 ViewOptions{ 400, 200, 0, 0, true, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        v.focus("body");
        press(v, Key::end, mods(false, true));
        type(v, U"!");
        P.eq("doc.edit_first", docs[0] == "first document\nwith two lines!", 1);
        shown = 1;
        v.invalidate();
        host.tick(1);
        MultilineInfo i = info(v, "body");
        P.eq("doc.switch_value", i.text == "second" && i.undoSteps == 0, 1);
        P.eq("doc.switch_caret_own", i.caret, 0);
        type(v, U"2nd ");
        shown = 0;
        v.invalidate();
        host.tick(1);
        i = info(v, "body");
        P.eq("doc.back_caret_kept", i.caret, static_cast<int>(docs[0].size()));
        P.eq("doc.back_undo_kept", i.undoSteps, 1);
        chord(v, U'z');
        P.eq("doc.back_undo_works", docs[0] == "first document\nwith two lines", 1);
        P.eq("doc.count", info(v, "body").documents, 2);
        // a document changed elsewhere while not shown is adopted (undo cleared)
        docs[1] = "changed elsewhere";
        shown = 1;
        v.invalidate();
        host.tick(1);
        i = info(v, "body");
        P.eq("doc.changed_elsewhere", i.text == "changed elsewhere" && i.undoSteps == 0, 1);
        // the bound on kept documents
        keep = 2;
        shown = 2;
        v.invalidate();
        host.tick(1);
        P.eq("doc.bounded", info(v, "body").documents, 2);
        shown = 0;
        v.invalidate();
        host.tick(1);
        P.eq("doc.evicted_lru_fresh", info(v, "body").undoSteps, 0);
    }

    // ---- composition ------------------------------------------------------------------------------------------------
    {
        One o("ab", {}, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        press(o.v, Key::right);
        funkgui::TextComposition tc;
        tc.text = "xyz";
        tc.cursor = 1;
        o.v.textComposition(tc);
        host.tick(1);
        MultilineInfo i = info(o.v);
        P.eq("ime.shown_not_value", i.composition == "xyz" && o.value == "ab", 1);
        const funkgui::PrimList& l = host.draw();
        const funkgui::Col ink = o.v.computedStyle("f")->text.color;
        int underline = 0;
        for (const Rect& r : uitest::rrects(l, ink))
            underline += std::fabs(r.h - 1.0f) < 0.05f && std::fabs(r.w - 3.0f * A) < 0.05f ? 1 : 0;
        P.eq("ime.underline", underline, 1);
        type(o.v, U"日");
        i = info(o.v);
        P.eq("ime.commit", o.value == "a\xE6\x97\xA5" "b" && i.composition.empty(), 1);
        tc.text = "q";
        o.v.textComposition(tc);
        o.v.blur();
        host.tick(1);
        P.eq("ime.cleared_on_blur", info(o.v).composition.empty(), 1);
    }

    // ---- read-only and disabled ---------------------------------------------------------------------------------------
    {
        One o("read only text", MultilineOptions{ .readOnly = true }, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        const Rect b = o.v.bounds("f");
        host.click(b.x + 2, b.y + 2);
        P.eq("ro.focusable", o.v.isFocused("f"), 1);
        P.eq("ro.no_text_input", o.v.wantsTextInput(), 0);
        type(o.v, U"zz");
        press(o.v, Key::backspace);
        press(o.v, Key::enter);
        P.eq("ro.no_edit", o.value == "read only text" && o.changes == 0, 1);
        press(o.v, Key::right, mods(true, true));
        chord(o.v, U'c');
        P.eq("ro.copy", host.log.lastCopy == "read", 1);
        chord(o.v, U'x');
        chord(o.v, U'v');
        P.eq("ro.no_cut_paste", o.value == "read only text", 1);

        One d("disabled", {}, 300.0f);
        d.disabled = true;
        HeadlessHost hd(d.v, 0, 1.0f);
        hd.tick(1);
        const Rect db = d.v.bounds("f");
        hd.click(db.x + 2, db.y + 2);
        P.eq("disabled.not_focused", d.v.isFocused("f"), 0);
        P.near("disabled.opacity", d.v.computedStyle("f")->visual.opacity, 0.45, 1e-6);
        hd.keys("tab");
        P.eq("disabled.not_in_tab_order", d.v.isFocused("f"), 0);
    }

    // ---- auto-grow feeds layout; measure consistency -----------------------------------------------------------------
    {
        std::string val = "one";
        FnView v([&](BuildContext& cx)
                 {
                     MultilineOptions o;
                     o.autoGrow = true;
                     o.minRows = 2;
                     o.maxRows = 5;
                     return div().p(10).gap(4)
                         .child(multilineInput(cx, "f", val, [&](const std::string& s) { val = s; }, o).w(200).p(4))
                         .child(div().id("below").h(20));
                 },
                 ViewOptions{ 300, 400, 0, 0, true, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        v.focus("f");
        const float h0 = v.bounds("f").h;
        P.near("grow.min_rows", h0, 2.0f * LH + 8.0f + 2.0f, 1.01);
        const float y0 = v.bounds("below").y;
        press(v, Key::end, mods(false, true));
        press(v, Key::enter);
        P.near("grow.still_min", v.bounds("below").y, y0, 1e-3);
        press(v, Key::enter);
        P.near("grow.three", v.bounds("below").y - y0, LH, 1.01);
        press(v, Key::enter);
        press(v, Key::enter);
        press(v, Key::enter);
        P.near("grow.capped", v.bounds("f").h, 5.0f * LH + 8.0f + 2.0f, 1.01);
        P.near("grow.caret_in_view", info(v).scrollY, 1.0f * LH, 1.01);
        // measure: the three questions, and the same height measured exactly at a width it returned
        const Size mx = multilineMeasure(v, "f", INFINITY, MeasureMode::undefined);
        const Size mn = multilineMeasure(v, "f", 0.0f, MeasureMode::atMost);
        const Size ex = multilineMeasure(v, "f", 190.0f, MeasureMode::exactly);
        P.eq("measure.max_content", mx.w == 0.0f && mx.h == 2.0f * info(v).lineHeight, 1);
        P.eq("measure.min_content", mn.w == 0.0f && mn.h == mx.h, 1);
        const Size back = multilineMeasure(v, "f", mx.w, MeasureMode::exactly);
        P.eq("measure.consistent_intrinsic", back.h == mx.h, 1);
        const Size ex2 = multilineMeasure(v, "f", ex.w, MeasureMode::exactly);
        P.eq("measure.consistent_exact", ex2.w == ex.w && ex2.h == ex.h, 1);
        const Size am = multilineMeasure(v, "f", 190.0f, MeasureMode::atMost);
        P.eq("measure.at_most_is_exact", am.w == 190.0f && am.h == ex.h, 1);
        // a narrow width wraps the long text: taller, still capped
        val = "a long line of words that will need to wrap at a narrow width";
        v.invalidate();
        host.tick(1);
        const Size narrow = multilineMeasure(v, "f", 60.0f, MeasureMode::exactly);
        const Size wide = multilineMeasure(v, "f", 1000.0f, MeasureMode::exactly);
        P.eq("measure.width_matters", narrow.h > wide.h && narrow.h <= 5.0f * info(v).lineHeight, 1);
        const Size narrow2 = multilineMeasure(v, "f", 60.0f, MeasureMode::exactly);
        P.eq("measure.repeatable", narrow2.h == narrow.h, 1);
        // shrinking back
        chord(v, U'a');
        press(v, Key::backspace);
        host.tick(1);
        P.near("grow.shrinks", v.bounds("below").y, y0, 1e-3);
    }

    // ---- scrolling: the caret kept in view -------------------------------------------------------------------------
    {
        std::string text;
        for (int k = 0; k < 20; ++k)
            text += "row" + std::to_string(k) + "\n";
        One o(text, {}, 200.0f);
        o.opt.rows = 3;
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        press(o.v, Key::end, mods(false, true));
        MultilineInfo i = info(o.v);
        P.near("scroll.to_end", i.scrollY, 21.0f * LH - 3.0f * LH, 1e-3);
        const Rect b = o.v.bounds("f");
        P.eq("scroll.caret_inside", i.caretRect.y >= b.y - 0.01f && i.caretRect.bottom() <= b.bottom() + 0.01f, 1);
        press(o.v, Key::up);
        press(o.v, Key::up);
        press(o.v, Key::up);
        i = info(o.v);
        P.near("scroll.follows_up", i.scrollY, 17.0f * LH, 1e-3);
        P.near("scroll.textinputrect", o.v.textInputRect().y, i.caretRect.y, 1e-3);
        type(o.v, U"x");
        P.near("scroll.edit_in_view", info(o.v).scrollY, 17.0f * LH, 1e-3);
        // only the visible lines are painted
        const funkgui::PrimList& l = host.draw();
        P.le("scroll.visible_lines_only", uitest::textPrims(l), 6 * 5);
        // the blink repaints without rebuilding: on, off, on over a second of idle ticks (after the focus transition)
        host.settle(120);
        host.draw();
        const uint64_t builds = o.v.stats().builds;
        int drawsWanted = 0;
        for (int k = 0; k < 60; ++k)
        {
            host.tick(1, 1.0f / 60.0f);
            if (o.v.needsDraw())
            {
                ++drawsWanted;
                host.draw();
            }
        }
        P.eq("blink.no_rebuild", static_cast<int64_t>(o.v.stats().builds - builds), 0);
        P.in("blink.repaints", drawsWanted, 2, 3);
        P.eq("blink.not_full_rate", o.v.wantsFullRate(), 0);
    }

    // ---- the robustness run: 10,000 seeded operations against the model -------------------------------------------
    {
        std::string value;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(multilineInput(cx, "f", value, [&](const std::string& s) { value = s; })
                                                  .w(9.0f * A).minW(0).p(0).border(0.0f));
                 },
                 ViewOptions{ 300, 300, 0, 0, true, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        v.focus("f");
        Model m;
        std::mt19937 rng(20261216u);
        static const char32_t alphabet[] = { U'a', U'b', U'z', U' ', U' ', U'.', U'_', U'7', 0x00E9, 0x20AC,
                                             0x1F600, 0x0301, 0x200D, 0x65E5, 0xFE0F };
        int bad = 0, firstBad = -1;
        bool okUtf8 = true, okBoundary = true;
        for (int op = 0; op < 10000; ++op)
        {
            const int r = static_cast<int>(rng() % 100);
            if (r < 40)
            {
                const char32_t c = alphabet[rng() % (sizeof alphabet / sizeof *alphabet)];
                type(v, std::u32string(1, c));
                m.edit(m.lo(), m.hi(), std::u32string(1, c), Model::typing);
            }
            else if (r < 45)
            {
                press(v, Key::enter);
                m.edit(m.lo(), m.hi(), U"\n", Model::typing);
            }
            else if (r < 52)
            {
                press(v, Key::backspace);
                if (m.sel())
                    m.edit(m.lo(), m.hi(), U"", Model::other);
                else if (m.caret > 0)
                    m.edit(m.caret - 1, m.caret, U"", Model::back);
            }
            else if (r < 57)
            {
                press(v, Key::del);
                if (m.sel())
                    m.edit(m.lo(), m.hi(), U"", Model::other);
                else if (m.caret < m.t.size())
                    m.edit(m.caret, m.nextStop(m.caret), U"", Model::fwd);
            }
            else if (r < 67)
            {
                const bool right = rng() % 2 == 0, shift = rng() % 3 == 0;
                press(v, right ? Key::right : Key::left, mods(shift));
                if (m.sel() && !shift)
                    m.move(m.floorStop(right ? m.hi() : m.lo()), false);
                else
                    m.move(right ? m.nextStop(m.caret) : m.prevStop(m.caret), shift);
            }
            else if (r < 72)
            {
                const bool right = rng() % 2 == 0, shift = rng() % 2 == 0;
                press(v, right ? Key::right : Key::left, mods(shift, true));
                m.move(right ? m.ceilStop(m.wordRight(m.caret)) : m.floorStop(m.wordLeft(m.caret)), shift);
            }
            else if (r < 74)
            {
                chord(v, U'a');
                m.anchor = 0;
                m.caret = m.t.size();
                m.last = Model::none;
            }
            else if (r < 80)
            {
                chord(v, U'z');
                m.doUndo();
            }
            else if (r < 84)
            {
                chord(v, U'y');
                m.doRedo();
            }
            else if (r < 88)
            {
                chord(v, U'c');
                if (m.sel())
                    m.clip = m.t.substr(m.lo(), m.hi() - m.lo());
            }
            else if (r < 91)
            {
                chord(v, U'x');
                if (m.sel())
                {
                    m.clip = m.t.substr(m.lo(), m.hi() - m.lo());
                    m.edit(m.lo(), m.hi(), U"", Model::other);
                }
            }
            else if (r < 95)
            {
                chord(v, U'v');
                if (!m.clip.empty())
                    m.edit(m.lo(), m.hi(), m.clip, Model::other);
            }
            else
            {
                // a paste from elsewhere: tabs, a CRLF, a stray control
                std::u32string s;
                const int len = 1 + static_cast<int>(rng() % 6);
                for (int k = 0; k < len; ++k)
                    s += alphabet[rng() % (sizeof alphabet / sizeof *alphabet)];
                s += U"\t\r\n";
                host.setClipboard(utf8(s) + "\x02");
                s.pop_back();
                s.pop_back();
                s += U"\n";
                m.clip = s;
                chord(v, U'v');
                m.edit(m.lo(), m.hi(), s, Model::other);
            }
            MultilineInfo i = info(v);
            okUtf8 = okUtf8 && validUtf8(value) && value == i.text;
            okBoundary = okBoundary && onBoundary(i.text, i.caret) && onBoundary(i.text, i.anchor);
            const bool agree = utf8(m.t) == value && static_cast<int>(m.byteOf(m.caret)) == i.caret
                            && static_cast<int>(m.byteOf(m.anchor)) == i.anchor;
            if (!agree)
            {
                ++bad;
                if (firstBad < 0)
                {
                    firstBad = op;
                    std::printf("model disagrees at op %d (r=%d): impl caret %d anchor %d len %zu, model caret %zu "
                                "anchor %zu len %zu\n",
                                op, r, i.caret, i.anchor, value.size(), m.byteOf(m.caret), m.byteOf(m.anchor),
                                utf8(m.t).size());
                }
                break;
            }
            if (op % 500 == 0)
                host.draw();
        }
        P.eq("robust.valid_utf8", okUtf8, 1);
        P.eq("robust.boundaries", okBoundary, 1);
        P.eq("robust.model_agrees", bad, 0);
        P.ge("robust.text_grew", static_cast<double>(value.size()), 1.0);
    }

    // ---- Inter: proportional wrapping, the caret by positions ------------------------------------------------------
    {
        StyleSheet sheet;
        sheet.set("font", static_cast<float>(inter));
        std::string val = "The quick brown fox jumps over the lazy dog, again and again.";
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(multilineInput(cx, "f", val, [&](const std::string& s) { val = s; })
                                                  .w(160).textSize(14).lineHeight(1.5f));
                 },
                 ViewOptions{ 300, 200, 0, 0, true, 1.0f });
        v.setStyleSheet(std::move(sheet));
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        const funkgui::TextStyle ts = v.computedStyle("f")->textStyle();
        P.eq("inter.font", ts.font, inter);
        MultilineInfo i = info(v, "f", true);
        P.near("inter.line_height", i.lineHeight, 21.0, 1e-3);
        P.ge("inter.wraps", i.visualLines, 3);
        bool fits = true;
        for (size_t k = 0; k < i.lineStarts.size(); ++k)
        {
            const size_t a = static_cast<size_t>(i.lineStarts[k]);
            const size_t b = k + 1 < i.lineStarts.size() ? static_cast<size_t>(i.lineStarts[k + 1]) : val.size();
            std::string line = val.substr(a, b - a);
            while (!line.empty() && line.back() == ' ')
                line.pop_back();
            fits = fits && funkgui::text::width(atlas, line.c_str(), ts) <= i.contentWidth + 0.5f;
            if (k + 1 < i.lineStarts.size())
            {
                // the next word did not fit: greedy
                const size_t nb = val.find(' ', b);
                const std::string more = val.substr(a, (nb == std::string::npos ? val.size() : nb) - a);
                fits = fits && funkgui::text::width(atlas, more.c_str(), ts) > i.contentWidth;
            }
        }
        P.eq("inter.greedy_fits", fits, 1);
        v.focus("f");
        press(v, Key::home, mods(false, true));
        press(v, Key::right);
        press(v, Key::right);
        host.tick(1);
        float xs[4] = {};
        funkgui::text::positions(atlas, "The", ts, xs, 4);
        P.near("inter.caret_by_positions", info(v).caretRect.x - v.bounds("f").x - 9.0f, xs[1], 1e-3);
        const funkgui::PrimList& l = host.draw();
        P.eq("inter.runs", l.textRuns.empty() ? 0 : 1, 1);
        P.eq("inter.no_missing", l.missingGlyphs, 0);
    }

    // ---- textAlign: centre and right per line ------------------------------------------------------------------------
    {
        One o("ab\nabcd", {}, 10.0f * A);
        o.extra = [](Element& e) { e.textRight(); };
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        press(o.v, Key::home, mods(false, true));
        P.near("align.right", info(o.v).caretRect.x - o.v.bounds("f").x, 8.0 * A, 1e-3);
        o.extra = [](Element& e) { e.textCenter(); };
        o.v.invalidate();
        host.tick(1);
        press(o.v, Key::down);
        press(o.v, Key::home);
        P.near("align.centre", info(o.v).caretRect.x - o.v.bounds("f").x, 3.0 * A, 1e-3);
    }

    // ---- costs: 1 kB, 100 kB, 1 MB ----------------------------------------------------------------------------------
    {
        const size_t sizes[] = { 1000, 100000, 1000000 };
        const char* names[] = { "1k", "100k", "1m" };
        for (int si = 0; si < 3; ++si)
        {
            StyleSheet sheet;
            sheet.set("font", static_cast<float>(inter));
            std::string val = prose(sizes[si], 11u + static_cast<uint32_t>(si));
            FnView v([&](BuildContext& cx)
                     {
                         return div().sizeFull().p(10).child(
                             multilineInput(cx, "f", val, [&](const std::string& s) { val = s; }).flex1()
                                 .textSize(14).lineHeight(1.5f));
                     },
                     ViewOptions{ 640, 480, 0, 0, true, 1.0f });
            v.setStyleSheet(std::move(sheet));
            const auto t0 = std::chrono::steady_clock::now();
            HeadlessHost host(v, 0, 1.0f);           // attach: the first build, layout (the whole wrap), a frame
            host.tick(1);
            host.draw();
            const double open = msSince(t0);
            const MultilineInfo iOpen = info(v);
            P.eq((std::string("cost.") + names[si] + ".open_one_full_layout").c_str(),
                 static_cast<int64_t>(iOpen.fullLayouts), 1);
            P.eq((std::string("cost.") + names[si] + ".open_wrapped_all").c_str(),
                 static_cast<int64_t>(iOpen.paragraphsWrapped), iOpen.paragraphs);
            host.setCommandKeyIsMeta(false);
            v.focus("f");
            // the caret a few screens down (offsets of every later paragraph move with each key)
            const Rect b = v.bounds("f");
            for (int k = 0; k < 3; ++k)
                host.wheel(b.centreX(), b.centreY(), -0.5f, true);
            host.click(b.centreX(), b.centreY());
            host.draw();
            MultilineInfo i0 = info(v);
            const int n = 40;
            double best = 1e9, total = 0.0;
            for (int k = 0; k < n; ++k)
            {
                const auto t1 = std::chrono::steady_clock::now();
                type(v, U"x");
                host.draw();
                const double ms = msSince(t1);
                best = std::min(best, ms);
                total += ms;
            }
            MultilineInfo i1 = info(v);
            const uint64_t wrapped = i1.paragraphsWrapped - i0.paragraphsWrapped;
            P.eq((std::string("cost.") + names[si] + ".no_full_layout").c_str(),
                 static_cast<int64_t>(i1.fullLayouts - i0.fullLayouts), 0);
            P.le((std::string("cost.") + names[si] + ".one_paragraph_per_key").c_str(), static_cast<double>(wrapped),
                 static_cast<double>(n));
            // rest frames: a blink redraw
            host.tick(1);
            host.draw();
            double frameBest = 1e9;
            uint64_t allocs = 0;
            for (int k = 0; k < 30; ++k)
            {
                host.tick(1, 1.0f / 60.0f);
                const uint64_t a0 = gAllocs.load();
                const auto t2 = std::chrono::steady_clock::now();
                host.draw();
                frameBest = std::min(frameBest, msSince(t2));
                allocs += gAllocs.load() - a0;
            }
            P.eq((std::string("cost.") + names[si] + ".rest_frame_allocs").c_str(), static_cast<int64_t>(allocs), 0);
            const MultilineInfo i2 = info(v);
            P.eq((std::string("cost.") + names[si] + ".rest_no_rewrap").c_str(),
                 static_cast<int64_t>(i2.paragraphsWrapped - i1.paragraphsWrapped + i2.fullLayouts - i1.fullLayouts), 0);
            P.le((std::string("cost.") + names[si] + ".keystroke_ms").c_str(), best, 50.0);
            P.le((std::string("cost.") + names[si] + ".frame_ms").c_str(), frameBest, 20.0);
            P.note((std::string("cost_") + names[si]).c_str(),
                   "{\"open_ms\":" + jsonMs(open) + ",\"key_best_ms\":" + jsonMs(best) + ",\"key_mean_ms\":"
                       + jsonMs(total / n) + ",\"frame_best_ms\":" + jsonMs(frameBest)
                       + ",\"paragraphs\":" + std::to_string(i1.paragraphs) + ",\"lines\":"
                       + std::to_string(i1.visualLines) + "}");
            std::printf("cost %s: open %.3f ms, key best %.4f ms mean %.4f ms, frame best %.4f ms, %d paragraphs, %d "
                        "lines, %llu paragraphs wrapped in %d keys, %llu allocations in 30 rest frames\n",
                        names[si], open, best, total / n, frameBest, i1.paragraphs, i1.visualLines,
                        static_cast<unsigned long long>(wrapped), n, static_cast<unsigned long long>(allocs));
        }
    }

    // ---- pictures: both themes, both faces, a selection across wrapped lines, the composition -------------------------
    {
        const char* body = "Soft wrapping at spaces, in any face and size, with the caret and the line height.\n"
                           "A second paragraph that wraps over several lines, with a selection across them.\n\ttab";
        for (int pass = 0; pass < 4; ++pass)
        {
            const int theme = pass % 2;
            const bool useInter = pass >= 2;
            std::string val = body;
            StyleSheet sheet;
            if (useInter)
                sheet.set("font", static_cast<float>(inter));
            FnView v([&](BuildContext& cx)
                     {
                         MultilineOptions o;
                         o.rows = 7;
                         MultilineOptions o2;
                         o2.placeholder = "Empty: the placeholder";
                         o2.rows = 1;
                         return div().p(16).gap(10).sizeFull().bg(cx.theme().ground)
                             .child(multilineInput(cx, "f", val, [&](const std::string& s) { val = s; }, o).w(300))
                             .child(multilineInput(cx, "e", "", [](const std::string&) {}, o2).w(300));
                     },
                     ViewOptions{ 340, 260, 0, 0, true, 1.0f });
            v.setStyleSheet(std::move(sheet));
            HeadlessHost host(v, theme, 1.0f);
            host.setCommandKeyIsMeta(false);
            host.tick(1);
            v.focus("f");
            press(v, Key::home, mods(false, true));
            press(v, Key::down);
            press(v, Key::down);
            press(v, Key::right, mods(false, true));
            for (int k = 0; k < 4; ++k)
                press(v, Key::down, mods(true));
            if (pass == 3)
            {
                press(v, Key::right);
                funkgui::TextComposition tc;
                tc.text = "comp";
                tc.cursor = 2;
                v.textComposition(tc);
            }
            host.tick(1);
            const funkgui::PrimList& l = host.draw();
            const std::string name = std::string("ui-multiline-") + (theme == 0 ? "graphite" : "paper")
                                   + (useInter ? "-inter" : "-bundled") + ".png";
            P.eq(("png.wrote." + std::to_string(pass)).c_str(), host.writePng(name.c_str()), 1);
            P.eq(("png.missing." + std::to_string(pass)).c_str(), l.missingGlyphs, 0);
        }
    }

    // ---- the notes app's editor pane, in Inter 14/1.5 ---------------------------------------------------------------
    {
        StyleSheet sheet;
        sheet.set("font", static_cast<float>(inter));
        std::string title = "Groceries and plans";
        std::string bodyText = "Remember to buy apples, oat milk and a good loaf of sourdough for the weekend.\n\n"
                               "Plans: walk along the river on Saturday morning, then lunch with Ana and Tom. "
                               "Finish the chapter on caret stops and soft wrapping before Monday.\n\n"
                               "Ideas\n- a list item\n- another one, long enough to wrap onto a second visual line "
                               "in this pane";
        FnView v([&](BuildContext& cx)
                 {
                     MultilineOptions o;
                     o.placeholder = "Start writing...";
                     o.label = "Body";
                     o.documentKey = "42";
                     Element tags = div().flex().gap(6).itemsCenter()
                                        .child(badge("#home"))
                                        .child(badge("#weekend"))
                                        .child(button("+ Tag").cls("ghost sm"));
                     return div().flex().flexCol().sizeFull().bg(cx.theme().ground)
                         .child(div().gap(10).px(28).pt(18).pb(6).shrink0()
                                    .child(textInput(cx, "title", title, [&](const std::string& s) { title = s; })
                                               .h(40).px(0).border(0.0f).bg(transparent()).textSize(22).bold())
                                    .child(std::move(tags)))
                         .child(multilineInput(cx, "body", bodyText, [&](const std::string& s) { bodyText = s; }, o)
                                    .flex1().minH(120).mx(22).mb(8).textSize(14).lineHeight(1.5f));
                 },
                 ViewOptions{ 560, 420, 0, 0, true, 1.0f });
        v.setStyleSheet(std::move(sheet));
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        v.focus("body");
        press(v, Key::home, mods(false, true));
        press(v, Key::down);
        press(v, Key::down);
        press(v, Key::down);
        press(v, Key::right, mods(true, true));
        press(v, Key::right, mods(true, true));
        host.tick(1);
        const funkgui::PrimList& l = host.draw();
        const Rect bb = v.bounds("body");
        P.ge("app.body_fills", bb.h, 420.0f - 120.0f);
        P.eq("app.no_missing", l.missingGlyphs, 0);
        P.eq("app.png", host.writePng("ui-multiline-app-pane.png"), 1);
        host.resize(380, 420);
        host.tick(1);
        host.draw();
        P.eq("app.png_narrow", host.writePng("ui-multiline-app-pane-narrow.png"), 1);
    }

    funkgui::fonts::unload(inter);
    return P.finish();
}

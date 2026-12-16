// FUNKGUI_TEST name=fg.ui.fixtext.review timeout=300 gpu=0
//
// fg.ui.fixtext.review (FIX-TEXT): the REVIEW-E findings in the three text fields, one block each, from the reviewer's
// reproducers (/scratchpad/review-e/r*.cpp) turned into spec rows. F1 a held double or triple press while the text
// shrinks (Backspace, Ctrl+Z, a new value): no offset past the end, no lost bytes; F2 a NUL and malformed UTF-8 from
// every entry of textInput (the one filter); F3 undo past a filtering onChange; F4 the wrap cache and
// fonts::generation(); F5 stray continuation bytes and the caret; F6 a double press and a combining mark; F8 a long
// line without wrapping (kept stops: the same answers as a fresh layout, a frame drawn from its visible part, timing
// notes); F9 codeEditor's box (build, draw, events and the input method's rectangle agree; draw() leaves the editor as
// it was); F10 an adopted value re-wraps only what changed (the same lines as a fresh layout); and handlers that drop
// the field, switch documentKey or set a value from inside their own callback. F7 (a read-only textArea's a11y
// read-only flag) needs an Element flag outside this card: a note. Spec rows only.

#include "text_fixtures.h"
#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/ui/CodeEditor.h>
#include <funkgui/ui/Components.h>
#include <funkgui/ui/TextArea.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace T = funkgui::test;
namespace fx = text_fixtures;
using namespace funkgui::ui;
using funkgui::HeadlessHost;
using funkgui::Key;
using funkgui::KeyEvent;
using funkgui::PointerEvent;
using uitest::FnView;

namespace
{
    bool validUtf8(const std::string& s)
    {
        size_t i = 0;
        while (i < s.size())
        {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            const size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3
                             : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
            if (len == 0 || i + len > s.size())
                return false;
            for (size_t k = 1; k < len; ++k)
                if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
                    return false;
            i += len;
        }
        return true;
    }

    bool noControls(const std::string& s)
    {
        for (char c : s)
        {
            const unsigned char u = static_cast<unsigned char>(c);
            if (u < 0x20 || u == 0x7F)
                return false;
        }
        return true;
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

    PointerEvent pev(float x, float y, int clicks = 1)
    {
        PointerEvent p;
        p.x = x;
        p.y = y;
        p.clicks = clicks;
        return p;
    }

    TextAreaInfo info(View& v, std::string_view id = "f", bool lines = false)
    {
        TextAreaInfo i;
        textAreaInfo(v, id, i, lines);
        return i;
    }

    bool sane(const TextAreaInfo& i)
    {
        const auto onCp = [&](int k)
        {
            return k >= 0 && static_cast<size_t>(k) <= i.text.size()
                && (static_cast<size_t>(k) == i.text.size() || (static_cast<unsigned char>(i.text[static_cast<size_t>(k)]) & 0xC0) != 0x80);
        };
        return validUtf8(i.text) && onCp(i.caret) && onCp(i.anchor);
    }

    // A View with one textArea: value, options, width; an optional hook after each report.
    struct One
    {
        std::string value;
        int changes = 0;
        TextAreaOptions opt;
        float width = 200.0f;
        bool shown = true;
        std::function<void(One&)> hook;
        FnView v;
        One(std::string initial, TextAreaOptions o = {}, float w = 200.0f)
            : value(std::move(initial)), opt(std::move(o)), width(w),
              v([this](BuildContext& cx)
                {
                    if (!shown)
                        return div().p(10).child(div().id("after").focusable().h(10));
                    Element f = textArea(cx, "f", value, [this](const std::string& s)
                    {
                        value = s;
                        ++changes;
                        if (hook)
                            hook(*this);
                        v.invalidate();
                    }, opt);
                    f.p(0).border(0.0f).w(width).minW(0);
                    return div().p(10).child(std::move(f)).child(div().id("after").focusable().h(10));
                },
                ViewOptions{ 400, 300, 0, 0, true, 0.0f })
        {
        }
    };

    // A View with one textInput and a filter the application applies in its onChange.
    struct Line
    {
        std::string value;
        std::function<std::string(const std::string&)> filter;
        TextInputOptions opt;
        bool shown = true;
        int changes = 0;
        FnView v;
        explicit Line(std::string initial)
            : value(std::move(initial)),
              v([this](BuildContext& cx)
                {
                    if (!shown)
                        return div().p(10).child(div().id("after").focusable().h(10));
                    Element t = textInput(cx, "ti", value, [this](const std::string& s)
                    {
                        ++changes;
                        value = filter ? filter(s) : s;
                        v.invalidate();
                    }, opt);
                    t.w(300);
                    return div().p(10).child(std::move(t)).child(div().id("after").focusable().h(10));
                },
                ViewOptions{ 400, 200, 0, 0, true, 0.0f })
        {
        }
        // The field's text as it shows it (its a11y value).
        std::string shownText(HeadlessHost& host) const
        {
            for (const funkgui::A11yItem& it : host.accessibility())
                if (it.role == funkgui::a11yrole::editableText)
                    return it.value;
            return "<none>";
        }
    };

    double msSince(std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.fixtext.review", "", argc, argv);
    const auto stage = [](const char* name) { std::fprintf(stderr, "stage %s\n", name); std::fflush(stderr); };

    // ---- F1: a held double/triple press while the text changes ------------------------------------------------------
    stage("f1");
    {
        // r1: double press "world", Backspace (the button still down), drag left, type
        One o("hello world");
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        const Rect b = o.v.bounds("f");
        const PointerEvent p = pev(b.right() - 5.0f, b.y + 5.0f, 2);
        o.v.pointerMove(p);
        o.v.pointerDown(p);
        TextAreaInfo i = info(o.v);
        P.eq("f1.word_selected", i.anchor == 6 && i.caret == 11, 1);
        press(o.v, Key::backspace);
        host.tick(1);
        o.v.pointerDrag(pev(b.x + 2.0f, b.y + 5.0f, 2));
        host.tick(1);
        i = info(o.v);
        P.eq("f1.backspace_drag_in_range", i.anchor <= static_cast<int>(i.text.size()) && i.caret <= static_cast<int>(i.text.size()), 1);
        P.eq("f1.backspace_drag_ends_press", i.anchor == 6 && i.caret == 6, 1);
        type(o.v, U"x");
        host.tick(1);
        host.draw();
        P.eq("f1.backspace_then_type", o.value == "hello x" && sane(info(o.v)), 1);
        o.v.pointerUp(pev(b.x, b.y));
    }
    for (int variant = 0; variant < 3; ++variant)
    {
        // r1b: a double (0, 2) or triple (1) press, then Ctrl+Z (0), a new value (1) or Cut (2), then drag and type
        One o("one two three four five six");
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        type(o.v, U" seven eight");
        host.tick(1);
        const std::string typed = o.value;
        const Rect b = o.v.bounds("f");
        const PointerEvent p = pev(b.right() - 3.0f, b.y + 5.0f, variant == 1 ? 3 : 2);
        o.v.pointerMove(p);
        o.v.pointerDown(p);
        std::string expect;
        if (variant == 0)
        {
            chord(o.v, U'z');
            expect = o.value;                        // the undo's text: nothing else may be lost after it
        }
        else if (variant == 1)
        {
            o.value = "short";
            o.v.invalidate();
        }
        else
            chord(o.v, U'x');
        host.tick(1);
        if (variant == 2)
            expect = o.value;
        o.v.pointerDrag(pev(b.right() - 1.0f, b.y + 5.0f));
        host.tick(1);
        const TextAreaInfo i = info(o.v);
        const std::string tag = "f1.variant" + std::to_string(variant);
        P.eq(tag + ".in_range", std::max(i.anchor, i.caret) <= static_cast<int>(i.text.size()) && sane(i), 1);
        host.draw();
        type(o.v, U"Q");
        host.tick(1);
        host.draw();
        const TextAreaInfo j = info(o.v);
        if (variant == 1)
            P.eq(tag + ".value_adopted_then_typed", sane(j) && validUtf8(o.value) && o.value.find('Q') != std::string::npos, 1);
        else
        {
            // typing inserts one 'Q' at the caret: every byte of the text before it is still there, in order
            std::string without = o.value;
            const size_t q = without.find('Q');
            if (q != std::string::npos)
                without.erase(q, 1);
            P.eq(tag + ".no_bytes_lost", q != std::string::npos && without == expect && sane(j), 1);
        }
        o.v.pointerUp(pev(b.x, b.y));
        (void)typed;
    }
    {
        // the last guard: a step that does not describe the text drops the history instead of the bytes
        One o("abc");
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        type(o.v, U"xyz");
        host.tick(1);
        chord(o.v, U'z');
        chord(o.v, U'z');
        host.tick(1);
        P.eq("f1.undo_twice", sane(info(o.v)) && o.value == "abc", 1);
    }

    // ---- F2 and F5: textInput's one filter ------------------------------------------------------------------------------
    stage("f2");
    {
        Line l(std::string(1, '\0') + std::string(600, 'a'));
        HeadlessHost host(l.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        host.draw();
        P.eq("f2.leading_nul_dropped", l.shownText(host) == std::string(600, 'a'), 1);
        const int builds = l.v.builds;
        l.v.invalidate();
        host.tick(1);
        host.draw();
        P.eq("f2.filtered_value_not_adopted_again", l.v.builds == builds + 1 && l.changes == 0, 1);
        l.v.focus("ti");
        host.tick(1);
        press(l.v, Key::home);
        type(l.v, U"b");
        host.tick(1);
        P.eq("f2.reported_filtered", l.value == "b" + std::string(600, 'a'), 1);
        // the application puts a NUL in front of every answer: the field drops it, nothing reads before its pens
        l.filter = [](const std::string& s) { return std::string(1, '\0') + s; };
        type(l.v, U"c");
        host.tick(1);
        host.draw();
        P.eq("f2.app_nul_front", l.shownText(host) == "bc" + std::string(600, 'a'), 1);
        l.filter = nullptr;

        // paste and composition: invalid UTF-8 becomes U+FFFD, controls go, a line break is a space
        host.setClipboard(std::string("x\xFF\xC0y\r\nz\x01", 8));
        chord(l.v, U'a');
        chord(l.v, U'v');
        host.tick(1);
        P.eq("f2.paste_filtered", l.value == "x\xEF\xBF\xBD\xEF\xBF\xBDy z", 1);
        funkgui::TextComposition tc;
        tc.text = std::string("\0k\x80", 3);
        l.v.textComposition(tc);
        host.tick(1);
        host.draw();
        tc.text.clear();
        l.v.textComposition(tc);
        host.tick(1);
        P.eq("f2.composition_filtered", validUtf8(l.shownText(host)) && noControls(l.shownText(host)), 1);
    }
    {
        // r10: stray continuation bytes are one U+FFFD each run: the caret at the end is where the text ends
        const auto caretAtEnd = [](const std::string& value)
        {
            Line l(value);
            HeadlessHost host(l.v, 0, 1.0f);
            host.setCommandKeyIsMeta(false);
            host.tick(1);
            l.v.focus("ti");
            host.tick(1);
            press(l.v, Key::end);
            host.tick(1);
            return l.v.textInputRect().x - l.v.bounds("ti").x;
        };
        std::string stray = "abcd";
        stray.append(40, '\x80');
        stray += "efgh";
        P.near("f5.caret_after_stray_bytes", caretAtEnd(stray), caretAtEnd("abcd\xEF\xBF\xBD" "efgh"), 0.01);
        P.ge("f5.caret_past_text", caretAtEnd(stray), caretAtEnd("abcdefgh") - 0.01);
    }

    // ---- F3: undo past a filtering onChange --------------------------------------------------------------------------
    stage("f3");
    {
        const auto run = [&](const char* tag, std::function<std::string(const std::string&)> f, const std::string& want)
        {
            Line l("");
            l.filter = std::move(f);
            HeadlessHost host(l.v, 0, 1.0f);
            host.setCommandKeyIsMeta(false);
            host.tick(1);
            l.v.focus("ti");
            host.tick(1);
            for (char32_t c : std::u32string(U"hello"))
            {
                type(l.v, std::u32string(1, c));
                host.tick(1);
            }
            P.eq(std::string("f3.") + tag + ".filtered", l.value == want && l.shownText(host) == want, 1);
            chord(l.v, U'z');
            host.tick(1);
            P.eq(std::string("f3.") + tag + ".one_undo_clears", l.value.empty() && l.shownText(host).empty(), 1);
            chord(l.v, U'z', true);
            host.tick(1);
            P.eq(std::string("f3.") + tag + ".redo", l.value == want, 1);
        };
        run("cap4", [](const std::string& s) { return s.substr(0, std::min<size_t>(s.size(), 4)); }, "hell");
        run("upper", [](const std::string& s)
        {
            std::string u = s;
            for (char& c : u)
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 'a' + 'A');
            return u;
        }, "HELLO");
        run("digits", [](const std::string& s)
        {
            std::string u;
            for (char c : s)
                if (c >= '0' && c <= '9')
                    u.push_back(c);
            return u;
        }, "");

        // a value the application sets on its own (not an answer) is still one undoable step (FIX-UI-C)
        Line l("draft");
        HeadlessHost host(l.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        l.v.focus("ti");
        host.tick(1);
        l.value = "";
        l.v.invalidate();
        host.tick(1);
        chord(l.v, U'z');
        host.tick(1);
        P.eq("f3.app_value_still_undoable", l.value == "draft", 1);
    }

    // ---- F4: the wrap cache and the fonts' generation ------------------------------------------------------------------
    stage("f4");
    {
        std::string why;
        const uint16_t latin = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "fixtext-latin", &why);
        const uint16_t sym = funkgui::fonts::load({ fx::symbolsOtf, sizeof fx::symbolsOtf }, "fixtext-sym", &why);
        std::string text;                            // arrows: missing in `latin` until `sym` is a fallback
        for (int k = 0; k < 12; ++k)
            text += "ab \xE2\x86\x90\xE2\x86\x90\xE2\x86\x90 ";
        One o(text, {}, 120.0f);
        o.v.fn = [&o, latin](BuildContext& cx)
        {
            Element f = textArea(cx, "f", o.value, [&o](const std::string& s) { o.value = s; }, o.opt);
            f.p(0).border(0.0f).w(o.width).minW(0).font(latin);
            return div().p(10).child(std::move(f));
        };
        HeadlessHost host(o.v, 0, 1.0f);
        host.tick(1);
        host.draw();
        const TextAreaInfo a = info(o.v, "f", true);
        const uint16_t fb[] = { sym };
        funkgui::fonts::setGlobalFallbacks(fb);
        o.v.invalidate();
        host.tick(1);
        host.draw();
        const TextAreaInfo b = info(o.v, "f", true);
        One fresh(text, {}, 120.0f);
        fresh.v.fn = [&fresh, latin](BuildContext& cx)
        {
            Element f = textArea(cx, "f", fresh.value, [&fresh](const std::string& s) { fresh.value = s; }, fresh.opt);
            f.p(0).border(0.0f).w(fresh.width).minW(0).font(latin);
            return div().p(10).child(std::move(f));
        };
        HeadlessHost host2(fresh.v, 0, 1.0f);
        host2.tick(2);
        host2.draw();
        const TextAreaInfo c = info(fresh.v, "f", true);
        P.eq("f4.fallback_rewraps", b.lineStarts == c.lineStarts && b.lineStarts != a.lineStarts, 1);
        funkgui::fonts::setGlobalFallbacks({});
    }

    // ---- F6: a double press does not split a caret stop -----------------------------------------------------------------
    stage("f6");
    {
        One o("ab !\xCC\x81 cd", {}, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        host.tick(1);
        // the caret after "ab " (offset 3) as the field draws it: press just right of it, on the '!'
        press(o.v, Key::home);
        for (int k = 0; k < 3; ++k)
            press(o.v, Key::right);
        host.tick(1);
        const float x = info(o.v).caretRect.x + 1.0f;
        const Rect b = o.v.bounds("f");
        const PointerEvent p = pev(x, b.y + 5.0f, 2);
        o.v.pointerMove(p);
        o.v.pointerDown(p);
        o.v.pointerUp(p);
        const TextAreaInfo i = info(o.v);
        P.eq("f6.word_is_whole_stop", i.anchor == 3 && i.caret == 6, 1);
        type(o.v, U"?");
        host.tick(1);
        P.eq("f6.accent_goes_with_it", o.value == "ab ? cd", 1);
    }
    P.note("f7_readonly_a11y", "\"needs an Element a11y read-only flag (requested): role editableText kept\"");

    // ---- F8: a long line without wrapping -------------------------------------------------------------------------------
    stage("f8");
    {
        std::string words;
        while (words.size() < 100000)
            words += "lorem ipsum dolor sit amet ";
        words.resize(100000);
        TextAreaOptions nw;
        nw.wrap = false;
        One o(words + "\nshort line\n" + words.substr(0, 3000), nw, 300.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        o.v.focus("f");
        host.tick(1);
        press(o.v, Key::end);
        host.tick(1);
        host.draw();
        // a frame records the visible part of the line only
        const int runs = uitest::textPrims(host.draw());
        P.le("f8.frame_text_prims", runs, 400.0);
        // a press near the caret lands on the stop under it (the kept stops' search near the pen)
        TextAreaInfo i = info(o.v);
        const Rect cr = i.caretRect;
        const PointerEvent p = pev(cr.x - 20.0f, cr.y + 2.0f);
        o.v.pointerMove(p);
        o.v.pointerDown(p);
        o.v.pointerUp(p);
        host.tick(1);
        i = info(o.v);
        P.near("f8.press_lands_under_pointer", i.caretRect.x, cr.x - 20.0f, 5.0);
        P.eq("f8.press_moved_left", i.caret < 100000 && i.caret > 99980, 1);
        // edits on the long line, the short line and the last line: the kept stops answer as a fresh layout does
        type(o.v, U"zz");
        press(o.v, Key::down);
        type(o.v, U"q");
        press(o.v, Key::down);
        press(o.v, Key::end);
        type(o.v, U"w");
        press(o.v, Key::up);
        press(o.v, Key::up);
        press(o.v, Key::left, funkgui::Mods{ true, false, false, false });
        host.tick(1);
        host.draw();
        const TextAreaInfo kept = info(o.v);
        const uint64_t layoutsBefore = kept.fullLayouts;
        o.opt.tabSize = 5;                           // another layout key: a full layout drops every kept line
        o.v.invalidate();
        host.tick(1);
        host.draw();
        o.opt.tabSize = 4;
        o.v.invalidate();
        host.tick(1);
        host.draw();
        const TextAreaInfo again = info(o.v);
        P.eq("f8.kept_equals_fresh", kept.caret == again.caret && kept.anchor == again.anchor
                                         && uitest::same(kept.caretRect, again.caretRect)
                                         && kept.selectionRects.size() == again.selectionRects.size()
                                         && (kept.selectionRects.empty()
                                             || uitest::same(kept.selectionRects[0], again.selectionRects[0])), 1);
        P.eq("f8.two_full_layouts", static_cast<int64_t>(again.fullLayouts - layoutsBefore), 2);

        // costs (notes; generous bounds): a caret move and a frame on a 100,000-byte line without wrapping
        auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 10; ++k)
        {
            press(o.v, Key::left);
            host.tick(1);
            host.draw();
        }
        const double move = msSince(t0) / 10;
        t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 10; ++k)
        {
            type(o.v, U"k");
            host.tick(1);
            host.draw();
        }
        const double key = msSince(t0) / 10;
        char buf[96];
        std::snprintf(buf, sizeof buf, "{\"caret_move_ms\":%.3f,\"key_ms\":%.3f}", move, key);
        P.note("f8_line_100k_nowrap", buf);
        std::printf("NOTE     100k line, wrap=false: caret move + frame %.3f ms, key + frame %.3f ms\n", move, key);
        P.le("f8.caret_move_ms", move, 200.0);
        P.le("f8.key_ms", key, 500.0);
    }

    // ---- F9: codeEditor's box -------------------------------------------------------------------------------------------
    stage("f9");
    {
        std::string code;
        for (int k = 0; k < 600; ++k)
            code += "int value" + std::to_string(k) + " = compute(a, b, c) + other_function(x, y);\n";
        CodeEditorOptions co;
        co.editor.wordWrap = true;
        co.editor.frame = false;
        funkgui::TextEditor* ed = nullptr;
        float top = 0.0f;
        FnView v([&](BuildContext& cx)
        {
            Element e = codeEditor(cx, "ce", code, [&](const std::string& s) { code = s; }, co);
            ed = codeEditorWidget(cx, "ce");
            e.w(300).h(200).border(1.0f, rgb(0x888888)).p(6).rounded(6);
            return div().id("scroller").overflowScroll().h(260).p(10).child(div().h(top)).child(std::move(e))
                .child(div().h(400));
        }, ViewOptions{ 400, 300, 0, 0, true, 0.0f });
        HeadlessHost host(v, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.tick(1);
        v.focus("ce");
        host.tick(1);
        host.draw();
        v.invalidate();
        host.tick(1);
        const Rect afterBuild = ed->bounds();
        host.draw();
        const Rect afterDraw = ed->bounds();
        const Rect bb = v.bounds("ce");
        P.eq("f9.content_box", uitest::same(afterBuild, Rect{ bb.x + 7.0f, bb.y + 7.0f, bb.w - 14.0f, bb.h - 14.0f }), 1);
        P.eq("f9.build_equals_draw", uitest::same(afterBuild, afterDraw), 1);
        const funkgui::Point cp = ed->caretPoint();
        P.near("f9.ime_rect_x", v.textInputRect().x, cp.x, 0.01);
        P.near("f9.ime_rect_y", v.textInputRect().y, cp.y, 0.01);
        // scrolled without a rebuild: draw() draws in the new box and leaves the editor as it was
        v.scrollTo("scroller", 0.0f, 30.0f);
        const Rect before = ed->bounds();
        const funkgui::Point scrollBefore = ed->scroll();
        host.draw();
        P.eq("f9.draw_changes_nothing", uitest::same(ed->bounds(), before) && ed->scroll().x == scrollBefore.x
                                            && ed->scroll().y == scrollBefore.y, 1);
        host.tick(1);
        const Rect moved = v.bounds("ce");
        P.eq("f9.tick_follows_layout", uitest::same(ed->bounds(), Rect{ moved.x + 7.0f, moved.y + 7.0f, moved.w - 14.0f,
                                                                       moved.h - 14.0f }), 1);
        auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 10; ++k)
        {
            v.invalidate();
            host.tick(1);
            host.draw();
        }
        const double ms = msSince(t0) / 10;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3f", ms);
        P.note("f9_rebuild_frame_ms", buf);
        P.le("f9.rebuild_frame_ms", ms, 100.0);
    }

    // ---- F10: an adopted value re-wraps only what changed ---------------------------------------------------------------
    stage("f10");
    {
        std::string doc;
        for (int k = 0; k < 400; ++k)
            doc += "Paragraph " + std::to_string(k) + " has some words in it to wrap around the width.\n";
        One o(doc, {}, 200.0f);
        HeadlessHost host(o.v, 0, 1.0f);
        host.tick(1);
        host.draw();
        const TextAreaInfo a = info(o.v);
        o.value.insert(5000, "z");
        o.v.invalidate();
        host.tick(1);
        host.draw();
        const TextAreaInfo b = info(o.v);
        P.eq("f10.no_full_layout", static_cast<int64_t>(b.fullLayouts - a.fullLayouts), 0);
        P.eq("f10.one_paragraph", static_cast<int64_t>(b.paragraphsWrapped - a.paragraphsWrapped), 1);
        // random external edits (across paragraphs, joining and splitting them, at both ends): the same lines as a
        // fresh field's
        std::mt19937 rng(7);
        bool same = true;
        for (int round = 0; round < 60 && same; ++round)
        {
            const size_t n = o.value.size();
            const size_t at = n == 0 ? 0 : rng() % (n + 1);
            const size_t del = std::min<size_t>(n - at, rng() % 4 == 0 ? rng() % 200 : rng() % 3);
            static const char* const ins[] = { "", "x", "\n", "word \n\nmore", "\xC3\xA9", "  " };
            o.value.replace(at, del, ins[rng() % 6]);
            if (round % 10 == 9)
                o.value.insert(0, "\n");
            o.v.invalidate();
            host.tick(1);
            One fresh(o.value, {}, 200.0f);
            HeadlessHost h2(fresh.v, 0, 1.0f);
            h2.tick(1);
            same = info(o.v, "f", true).lineStarts == info(fresh.v, "f", true).lineStarts;
        }
        P.eq("f10.same_lines_as_fresh", same, 1);
    }

    // ---- handlers that drop the field, switch documentKey or set a value from inside their own callback ------------------
    stage("reentrant");
    {
        for (int mode = 0; mode < 3; ++mode)
        {
            One o("start text", {}, 200.0f);
            o.opt.documentKey = "a";
            o.hook = [mode](One& self)
            {
                if (mode == 0)
                    self.shown = false;
                else if (mode == 1)
                    self.opt.documentKey = self.opt.documentKey == "a" ? "b" : "a";
                else
                    self.value = std::string("\0set\xFF", 5);
            };
            HeadlessHost host(o.v, 0, 1.0f);
            host.setCommandKeyIsMeta(false);
            host.tick(1);
            o.v.focus("f");
            host.tick(1);
            const Rect b = o.v.bounds("f");
            const PointerEvent p = pev(b.x + 30.0f, b.y + 5.0f, 2);
            o.v.pointerMove(p);
            o.v.pointerDown(p);                      // a held double press across all of it
            for (int k = 0; k < 20; ++k)
            {
                type(o.v, U"ab");
                press(o.v, Key::backspace);
                chord(o.v, U'z');
                o.v.pointerDrag(pev(b.x + static_cast<float>(k * 7 % 150), b.y + 5.0f));
                host.tick(1);
                host.draw();
                if (!o.shown)
                {
                    o.shown = true;
                    o.v.invalidate();
                    host.tick(1);
                    o.v.focus("f");
                    host.tick(1);
                }
            }
            o.v.pointerUp(p);
            const TextAreaInfo i = info(o.v);
            P.eq("reentrant.textarea_mode" + std::to_string(mode), sane(i) && o.changes > 0, 1);
        }
        for (int mode = 0; mode < 2; ++mode)
        {
            Line l("start");
            l.filter = [&l, mode](const std::string& s)
            {
                if (mode == 0)
                    l.shown = false;
                return mode == 1 ? std::string("set\x01\xFF", 5) : s;
            };
            HeadlessHost host(l.v, 0, 1.0f);
            host.setCommandKeyIsMeta(false);
            host.tick(1);
            l.v.focus("ti");
            host.tick(1);
            for (int k = 0; k < 20; ++k)
            {
                type(l.v, U"ab");
                chord(l.v, U'z');
                host.tick(1);
                host.draw();
                if (!l.shown)
                {
                    l.shown = true;
                    l.v.invalidate();
                    host.tick(1);
                    l.v.focus("ti");
                    host.tick(1);
                }
            }
            const std::string t = l.shownText(host);
            P.eq("reentrant.textinput_mode" + std::to_string(mode), validUtf8(t) && noControls(t) && l.changes > 0, 1);
        }
    }

    return P.finish();
}

// ui::codeEditor: funkgui::TextEditor hosted in a canvas() element (include/funkgui/ui/CodeEditor.h). Moved out of
// ComponentText.cpp, where it was UI-COMPONENTS' textArea.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/ui/CodeEditor.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace funkgui::ui
{
    namespace
    {
        struct CodeEditorState
        {
            std::unique_ptr<TextEditor> ed;
            std::string value;                       // the last value the application passed or was told
            TextEditorOptions applied;               // the options last given (the editor normalises its copy)
            uint32_t rev = 0;
            Theme    theme{};                        // the View's tokens as the editor's theme (each build)
            double   clock = 0.0;                    // the View time the editor's blink was last advanced to
            double   blinkOrigin = 0.0;              // when the blink last restarted (an event), View time
            uint64_t fonts = 0;                      // fonts::generation() when the editor last laid out (F4)

            // Brings the caret blink up to the View's clock (TextEditor::tick); the same time twice is a no-op.
            void advance(double now)
            {
                if (now > clock)
                    ed->tick(static_cast<float>(now - clock));
                clock = now;
            }
        };

        bool sameRect(const Rect& a, const Rect& b) noexcept
        {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
        }

        bool sameCol(Col a, Col b) noexcept { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

        bool sameStyle(const text::HighlightStyle& a, const text::HighlightStyle& b) noexcept
        {
            return a.ink == b.ink && sameCol(a.colour, b.colour) && a.weight == b.weight && a.underline == b.underline;
        }

        bool samePalette(const std::vector<text::HighlightStyle>& a, const std::vector<text::HighlightStyle>& b)
        {
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (!sameStyle(a[i], b[i]))
                    return false;
            return true;
        }

        bool sameOptions(const TextEditorOptions& a, const TextEditorOptions& b) noexcept
        {
            return a.style.px == b.style.px && a.style.tracking == b.style.tracking && a.style.weight == b.style.weight
                && a.style.tabular == b.style.tabular && a.style.font == b.style.font && a.lineSpacing == b.lineSpacing
                && a.tabWidth == b.tabWidth && a.softTabs == b.softTabs && a.lineNumbers == b.lineNumbers
                && a.wordWrap == b.wordWrap && a.readOnly == b.readOnly && a.autoIndent == b.autoIndent
                && a.highlightLine == b.highlightLine && a.blinkCaret == b.blinkCaret
                && a.blinkPeriod == b.blinkPeriod && a.padding == b.padding && a.maxUndo == b.maxUndo
                && a.placeholder == b.placeholder && a.a11yTitle == b.a11yTitle && a.indentGuides == b.indentGuides
                && a.showTrailingBlanks == b.showTrailingBlanks && a.matchBrackets == b.matchBrackets
                && a.autoClosePairs == b.autoClosePairs && a.braceIndent == b.braceIndent && a.minimap == b.minimap
                && a.minimapWidth == b.minimapWidth && a.markColumn == b.markColumn
                && sameStyle(a.inks.error, b.inks.error) && sameStyle(a.inks.warning, b.inks.warning)
                && sameStyle(a.inks.info, b.inks.info) && a.frame == b.frame;
        }

        // The View's tokens as a Theme (TextEditor draws in a Theme's inks); textGamma stays the host theme's.
        Theme themeOf(const Tokens& t, const Theme& base)
        {
            Theme th = base;
            th.ground = t.color("ground", base.ground);
            th.ink100 = t.color("ink100", base.ink100);
            th.ink70 = t.color("ink70", base.ink70);
            th.ink52 = t.color("ink52", base.ink52);
            th.ink32 = t.color("ink32", base.ink32);
            th.ink16 = t.color("ink16", base.ink16);
            th.accent = t.color("accent", base.accent);
            th.accentDim = t.color("accentDim", base.accentDim);
            th.signal = t.color("signal", base.signal);
            return th;
        }

        Theme faded(Theme th, float opacity)
        {
            if (opacity >= 1.0f)
                return th;
            const float o = opacity > 0.0f ? opacity : 0.0f;
            for (Col* c : { &th.ground, &th.ink100, &th.ink70, &th.ink52, &th.ink32, &th.ink16, &th.accent,
                            &th.accentDim, &th.signal })
                *c = fade(*c, o);
            return th;
        }

        // FIX-TEXT (REVIEW-E F9): the editor's box is the element's content box (what the paint callback is given),
        // from its border box and computed style as the layout makes it (border, then padding against the width).
        Rect contentBox(const View& v, std::string_view id, const Rect& b)
        {
            const Style* s = v.computedStyle(id);
            if (s == nullptr)
                return b;
            const Edges<float>& bw = s->layout.border;
            const Edges<Length>& pd = s->layout.padding;
            const float l = bw.left + std::max(0.0f, pd.left.resolve(b.w, 0.0f));
            const float r = bw.right + std::max(0.0f, pd.right.resolve(b.w, 0.0f));
            const float t = bw.top + std::max(0.0f, pd.top.resolve(b.w, 0.0f));
            const float bo = bw.bottom + std::max(0.0f, pd.bottom.resolve(b.w, 0.0f));
            return { b.x + l, b.y + t, std::max(0.0f, b.w - l - r), std::max(0.0f, b.h - t - bo) };
        }

        // The editor's box from the View's current layout (a build, an event, a tick: never draw()), and a layout
        // again when the fonts changed (F4).
        void syncEditor(CodeEditorState& st, const View& v, std::string_view id, const Rect& border)
        {
            if (const uint64_t g = fonts::generation(); g != st.fonts)
            {
                st.fonts = g;
                st.ed->setOptions(st.applied);
            }
            if (!(border.w > 0.0f))
                return;
            const Rect cb = contentBox(v, id, border);
            if (!sameRect(cb, st.ed->bounds()))
                st.ed->setBounds(cb);
        }

        PointerEvent pointerOf(const PointerFields& p)
        {
            PointerEvent e;
            e.x = p.view.x;
            e.y = p.view.y;
            e.mods = p.mods;
            e.clicks = p.clicks;
            e.button = p.button;
            return e;
        }

        // Adopts a value from the application as a new document: no undo step (setText clears undo), the caret, the
        // selection and the scroll kept where they were (clamped by the editor).
        void adopt(TextEditor& ed, const std::string& value)
        {
            const TextPos caret = ed.caret(), anchor = ed.anchor();
            const Point scroll = ed.scroll();
            ed.setText(value);
            ed.select(anchor, caret);
            ed.setScroll(scroll.x, scroll.y);
        }
    }

    void registerCodeEditorStyles(StyleSheet& d)     // called by TextArea.cpp's registerTextAreaStyles()
    {
        d.rule("codeeditor").minH(96).minW(160);
        d.rule("codeeditor:focus-visible").outlineNone();
        d.rule("codeeditor:disabled").opacity(0.45f);
    }

    std::vector<text::HighlightStyle> codeEditorPalette(const Tokens& t)
    {
        static constexpr const char* kNames[] = { nullptr, "codeKeyword", "codeType", "codeComment", "codeString",
                                                  "codeNumber", "codeOperator", "codePreprocessor" };
        std::vector<text::HighlightStyle> p = TextEditor::defaultPalette();
        for (size_t i = 1; i < p.size() && i < std::size(kNames); ++i)
            if (t.has(kNames[i]))
            {
                p[i].ink = text::HighlightStyle::Ink::custom;
                p[i].colour = t.color(kNames[i]);
            }
        return p;
    }

    TextEditor* codeEditorWidget(BuildContext& cx, std::string_view id)
    {
        return cx.state<CodeEditorState>(id).ed.get();
    }

    Element codeEditor(BuildContext& cx, std::string_view id, const std::string& value,
                       std::function<void(const std::string&)> onChange, CodeEditorOptions options)
    {
        CodeEditorState& st = cx.state<CodeEditorState>(id);
        const double now = cx.time();
        if (!st.ed)
        {
            st.ed = std::make_unique<TextEditor>();
            st.ed->setOptions(options.editor);
            st.applied = options.editor;
            if (options.highlighter)
                st.ed->setHighlighter(options.highlighter());
            st.ed->setText(value);
            st.value = value;
            st.rev = st.ed->revision();
            st.clock = st.blinkOrigin = now;
            st.fonts = fonts::generation();
        }
        else
        {
            st.advance(now);
            if (!sameOptions(options.editor, st.applied))
            {
                st.ed->setOptions(options.editor);
                st.applied = options.editor;
            }
            if (value != st.value)
            {
                if (value != st.ed->text())
                    adopt(*st.ed, value);
                st.value = value;
                st.rev = st.ed->revision();
            }
        }
        TextEditor* ed = st.ed.get();
        if (ed->highlighter() != nullptr)
        {
            std::vector<text::HighlightStyle> pal = options.palette.empty() ? codeEditorPalette(cx.tokens())
                                                                            : std::move(options.palette);
            if (!samePalette(pal, ed->palette()))
                ed->setPalette(std::move(pal));
        }
        st.theme = themeOf(cx.tokens(), cx.theme());
        ed->attach(cx.view().host());
        const bool focused = cx.isFocused(id);
        if (ed->focused() != focused)
        {
            ed->setFocused(focused);
            st.blinkOrigin = now;
        }
        const Rect border = cx.bounds(id);
        syncEditor(st, cx.view(), id, border);

        auto cb = std::make_shared<std::function<void(const std::string&)>>(std::move(onChange));
        CodeEditorState* sp = &st;
        View* view = &cx.view();
        const std::string eid(id);
        // Before each forwarded event: the box from the current layout (F9: hit-testing in what is drawn) and the blink
        // up to now. After it: the blink restarts there (the editor restarts it on every caret move, focus and press),
        // and an edit is reported.
        auto before = [sp, view, eid]
        {
            syncEditor(*sp, *view, eid, view->bounds(eid));
            sp->advance(view->time());
        };
        auto sync = [sp, cb]()
        {
            sp->blinkOrigin = sp->clock;
            if (sp->ed->revision() != sp->rev)
            {
                sp->rev = sp->ed->revision();
                sp->value = sp->ed->text();
                if (*cb)
                    (*cb)(sp->value);
            }
        };
        const bool tabMoves = options.tabMovesFocus;

        Element e = canvas([sp](Canvas& c, const Rect& r, const PaintInfo& info)
        {
            TextEditor& ted = *sp->ed;
            if (sameRect(r, ted.bounds()))
            {
                ted.draw(c, faded(sp->theme, info.opacity), false);
                return;
            }
            // FIX-TEXT (F9): the layout moved or resized it since the editor last had its box (a scroll, a restyle,
            // the first frame): drawn in the box it is given, and left as it was (draw() changes no state; the next
            // tick, event or build gives it the box).
            const Rect had = ted.bounds();
            const Point scroll = ted.scroll();
            ted.setBounds(r);
            ted.draw(c, faded(sp->theme, info.opacity), false);
            ted.setBounds(had);
            ted.setScroll(scroll.x, scroll.y);
        });
        e.id(id).type("codeeditor").textInput().cursor(Cursor::text).role(a11yrole::editableText);
        e.a11yValueFn([sp] { return sp->value; });   // read when accessibility asks, not copied per build
        const TextEditorOptions& eo = ed->options();
        const bool blinks = focused && eo.blinkCaret && eo.blinkPeriod > 0.0f && std::isfinite(eo.blinkPeriod);
        if (blinks)
            e.animate(eo.blinkPeriod * 0.5f, st.blinkOrigin);
        // The component tick hook: the editor's box follows the layout (F9), and while it blinks the blink's clock
        // follows the View's (draw() only reads it).
        e.onTick([sp, view, eid, blinks](const TickEvent& t)
        {
            syncEditor(*sp, *view, eid, view->bounds(eid));
            if (blinks)
                sp->advance(t.time);
        });
        if (focused && border.w > 0.0f)
        {
            // F9: relative to the element's border box (Element::caretRect), the editor's caret where it draws it
            const Point p = ed->caretPoint();
            e.caretRect({ p.x - border.x, p.y - border.y, 2.0f, ed->rowHeight() });
        }
        e.onMouseDown([ed, before, sync](const MouseEvent& m)
        {
            if (m.popup)
                return;
            before();
            ed->setFocused(true);
            ed->pointerDown(pointerOf(m));
            sync();
        });
        e.onDrag([ed, before, sync](const DragEvent& d)
        {
            before();
            ed->pointerDrag(pointerOf(d));
            sync();
        });
        e.onMouseUp([ed, before, sync](const MouseEvent& m)
        {
            before();
            ed->pointerUp(pointerOf(m));
            sync();
        });
        e.onDoubleClick([ed, before, sync](const MouseEvent& m)
        {
            before();
            ed->doubleClick(pointerOf(m));
            sync();
        });
        e.onWheel([ed](const MouseWheelEvent& w)
        {
            WheelEvent we;
            we.x = w.view.x;
            we.y = w.view.y;
            we.dx = w.dx;
            we.dy = w.dy;
            we.smooth = w.smooth;
            we.mods = w.mods;
            if (ed->wheel(we))
            {
                w.preventDefault();
                w.stopPropagation();
            }
        });
        e.onKeyDown([ed, before, sync, tabMoves](const KeyboardEvent& k)
        {
            if (tabMoves && k.key == Key::tab)
                return;
            KeyEvent ke;
            ke.key = k.key;
            ke.mods = k.mods;
            ke.ch = k.ch;
            ke.repeat = k.repeat;
            before();
            if (ed->key(ke))
            {
                k.preventDefault();
                k.stopPropagation();
            }
            sync();
        });
        e.onFocus([ed, before, sync]
        {
            before();
            ed->setFocused(true);
            sync();
        });
        e.onBlur([ed, before, sync]
        {
            before();
            ed->setFocused(false);
            sync();
        });
        return e;
    }
}

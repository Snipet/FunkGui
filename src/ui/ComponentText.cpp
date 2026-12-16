// UI-COMPONENTS: textInput (a single-line field with its own editing model) and textArea (funkgui::TextEditor hosted in
// a canvas() element). include/funkgui/ui/Components.h.
//
// textInput keeps its own model rather than text::LineEdit's: LineEdit holds printable ASCII with an all-or-nothing
// selection and no undo, where a field needs UTF-8, a selection range, word moves and undo.

#include "ViewImpl.h"

#include <funkgui/text/TextFit.h>
#include <funkgui/ui/Components.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace funkgui::ui
{
    namespace
    {
        // ---- UTF-8 boundaries and classes ---------------------------------------------------------------------

        bool cont(char c) noexcept { return (static_cast<uint8_t>(c) & 0xC0u) == 0x80u; }

        int prevCp(const std::string& s, int i) noexcept
        {
            if (i <= 0)
                return 0;
            --i;
            while (i > 0 && cont(s[static_cast<size_t>(i)]))
                --i;
            return i;
        }

        int nextCp(const std::string& s, int i) noexcept
        {
            const int n = static_cast<int>(s.size());
            if (i >= n)
                return n;
            ++i;
            while (i < n && cont(s[static_cast<size_t>(i)]))
                ++i;
            return i;
        }

        int boundary(const std::string& s, int i) noexcept
        {
            i = std::clamp(i, 0, static_cast<int>(s.size()));
            while (i > 0 && i < static_cast<int>(s.size()) && cont(s[static_cast<size_t>(i)]))
                --i;
            return i;
        }

        int cpCount(const std::string& s, int from, int to) noexcept
        {
            int n = 0;
            for (int i = from; i < to; ++i)
                n += cont(s[static_cast<size_t>(i)]) ? 0 : 1;
            return n;
        }

        // 0 blank, 1 word (letters, digits, '_', and any non-ASCII), 2 punctuation.
        int classAt(const std::string& s, int i) noexcept
        {
            const unsigned char c = static_cast<unsigned char>(s[static_cast<size_t>(i)]);
            if (c == ' ' || c == '\t')
                return 0;
            if (c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
                return 1;
            return 2;
        }

        int wordLeft(const std::string& s, int i) noexcept
        {
            while (i > 0 && classAt(s, prevCp(s, i)) == 0)
                i = prevCp(s, i);
            if (i <= 0)
                return 0;
            const int k = classAt(s, prevCp(s, i));
            while (i > 0 && classAt(s, prevCp(s, i)) == k)
                i = prevCp(s, i);
            return i;
        }

        int wordRight(const std::string& s, int i) noexcept
        {
            const int n = static_cast<int>(s.size());
            while (i < n && classAt(s, i) == 0)
                i = nextCp(s, i);
            if (i >= n)
                return n;
            const int k = classAt(s, i);
            while (i < n && classAt(s, i) == k)
                i = nextCp(s, i);
            return i;
        }

        // ---- the field's state ----------------------------------------------------------------------------------

        struct Snap
        {
            std::string text;
            int caret = 0, anchor = 0;
        };

        enum class EditKind : uint8_t { none, typing, deleting, other };

        struct TextInputState
        {
            std::string text;
            int    caret = 0, anchor = 0;            // byte offsets at code-point boundaries
            float  scrollX = 0.0f;
            std::string comp;                        // an input method's composition in progress
            int    compCursor = -1;
            double blinkOrigin = 0.0;
            std::vector<Snap> undo, redo;
            EditKind last = EditKind::none;
            bool   init = false;
        };

        constexpr size_t kMaxUndo = 100;
        constexpr const char* kBullet = "\xE2\x80\xA2";   // U+2022, in the bundled atlas

        // What the field shows: the text (bullets for a password), with a composition at the caret. Fills the byte
        // offsets into it of text offset `at` (and the composition's span).
        struct Shown
        {
            std::string s;
            int compFrom = -1, compTo = -1;
        };

        int shownIndex(const TextInputState& st, bool password, int at)
        {
            int d = password ? 3 * cpCount(st.text, 0, at) : at;
            if (!st.comp.empty() && at > st.caret)
                d += static_cast<int>(st.comp.size());
            return d;
        }

        Shown makeShown(const TextInputState& st, bool password, bool composing)
        {
            Shown sh;
            const auto put = [&](int from, int to)
            {
                if (!password)
                    sh.s.append(st.text, static_cast<size_t>(from), static_cast<size_t>(to - from));
                else
                    for (int k = cpCount(st.text, from, to); k > 0; --k)
                        sh.s += kBullet;
            };
            if (composing && !st.comp.empty())
            {
                put(0, st.caret);
                sh.compFrom = static_cast<int>(sh.s.size());
                sh.s += st.comp;
                sh.compTo = static_cast<int>(sh.s.size());
                put(st.caret, static_cast<int>(st.text.size()));
            }
            else
                put(0, static_cast<int>(st.text.size()));
            return sh;
        }

        // The pen position after `bytes` bytes of s (the caret's x there).
        float penAt(const std::string& s, int bytes, const TextStyle& ts, std::string& scratch)
        {
            if (bytes <= 0)
                return 0.0f;
            scratch.assign(s, 0, static_cast<size_t>(std::min<int>(bytes, static_cast<int>(s.size()))));
            return text::width(textAtlas(), scratch.c_str(), ts) + ts.tracking;
        }

        // ---- the controller the handlers share ------------------------------------------------------------------

        struct Field
        {
            View*  view = nullptr;
            TextInputState* st = nullptr;
            std::string id, fieldId;
            TextInputOptions opt;
            std::function<void(const std::string&)> onChange;
            std::string scratch;
            std::vector<float> pens;

            TextStyle style() const
            {
                const Style* s = view->computedStyle(fieldId);
                return s != nullptr ? s->textStyle() : Style{}.textStyle();
            }

            void touch() { st->blinkOrigin = view->time(); }

            // The text offset nearest to a pointer's x in view px.
            int indexAt(float viewX)
            {
                const Rect fb = view->bounds(fieldId);
                const float x = viewX - fb.x + st->scrollX;
                const TextStyle ts = style();
                const bool pw = opt.password;
                TextInputState noComp;               // the text alone, without a composition
                noComp.text = st->text;
                noComp.caret = st->caret;
                const Shown sh = makeShown(noComp, pw, false);
                // the pen after each shown code point, in one pass (text::positions: any face, proportional too)
                std::vector<float>& xs = pens;
                xs.resize(sh.s.size() + 1);
                const size_t cps = text::positions(textAtlas(), sh.s.c_str(), ts, xs.data(), xs.size());
                int best = 0;
                float bestD = std::fabs(x);
                size_t k = 0;                        // code points of the text passed
                const int n = static_cast<int>(st->text.size());
                for (int i = nextCp(st->text, 0); n > 0 && k < cps; i = nextCp(st->text, i))
                {
                    const float d = std::fabs(xs[k] - x);   // a password's bullet is one code point too
                    ++k;
                    if (d < bestD)
                    {
                        bestD = d;
                        best = i;
                    }
                    if (i >= n)
                        break;
                }
                return best;
            }

            void place(int caret, bool extend)
            {
                st->caret = boundary(st->text, caret);
                if (!extend)
                    st->anchor = st->caret;
                st->last = EditKind::none;
                touch();
            }

            bool hasSel() const { return st->caret != st->anchor; }
            int selFrom() const { return std::min(st->caret, st->anchor); }
            int selTo() const { return std::max(st->caret, st->anchor); }

            void snapshot(EditKind kind)
            {
                const bool coalesce = kind != EditKind::other && kind == st->last && !hasSel();
                if (!coalesce)
                {
                    st->undo.push_back(Snap{ st->text, st->caret, st->anchor });
                    if (st->undo.size() > kMaxUndo)
                        st->undo.erase(st->undo.begin());
                }
                st->redo.clear();
                st->last = kind;
            }

            void changed()
            {
                touch();
                if (onChange)
                    onChange(st->text);
            }

            // Replaces [from, to) with `ins` (cut to maxLength).
            bool replace(int from, int to, std::string ins, EditKind kind)
            {
                if (opt.maxLength > 0)
                {
                    const int keep = cpCount(st->text, 0, from)
                                   + cpCount(st->text, to, static_cast<int>(st->text.size()));
                    int room = opt.maxLength - keep;
                    int cut = 0;
                    while (cut < static_cast<int>(ins.size()) && room > 0)
                    {
                        cut = nextCp(ins, cut);
                        --room;
                    }
                    ins.resize(static_cast<size_t>(cut));
                }
                if (ins.empty() && from == to)
                    return false;
                snapshot(kind);
                st->text.replace(static_cast<size_t>(from), static_cast<size_t>(to - from), ins);
                st->caret = st->anchor = from + static_cast<int>(ins.size());
                changed();
                return true;
            }

            bool insert(const std::string& s, EditKind kind)
            {
                return replace(selFrom(), selTo(), s, kind);
            }

            bool undoRedo(bool isUndo)
            {
                auto& from = isUndo ? st->undo : st->redo;
                auto& to = isUndo ? st->redo : st->undo;
                if (from.empty())
                    return false;
                to.push_back(Snap{ st->text, st->caret, st->anchor });
                const Snap s = from.back();
                from.pop_back();
                st->text = s.text;
                st->caret = s.caret;
                st->anchor = s.anchor;
                st->last = EditKind::none;
                changed();
                return true;
            }

            void copy()
            {
                if (!hasSel() || opt.password)
                    return;
                if (HostServices* h = view->host())
                    h->copyText(std::string_view(st->text).substr(static_cast<size_t>(selFrom()),
                                                                  static_cast<size_t>(selTo() - selFrom())));
            }

            bool key(const KeyboardEvent& e)
            {
                HostServices* h = view->host();
                const bool meta = h != nullptr ? h->commandKeyIsMeta() : false;
                const Mods m = e.mods;
                const bool lineMod = meta && m.cmd;                       // Cmd-Left: the line's start (macOS)
                const bool wordMod = meta ? m.alt : (m.ctrl || m.alt);    // a word
                const int n = static_cast<int>(st->text.size());
                const bool chord = m.cmd || (!meta && m.ctrl);
                switch (e.key)
                {
                    case Key::left:
                    case Key::right:
                    {
                        const bool right = e.key == Key::right;
                        if (hasSel() && !m.shift && !wordMod && !lineMod)
                        {
                            place(right ? selTo() : selFrom(), false);
                            return true;
                        }
                        int to;
                        if (lineMod)
                            to = right ? n : 0;
                        else if (wordMod)
                            to = right ? wordRight(st->text, st->caret) : wordLeft(st->text, st->caret);
                        else
                            to = right ? nextCp(st->text, st->caret) : prevCp(st->text, st->caret);
                        place(to, m.shift);
                        return true;
                    }
                    case Key::home:
                    case Key::up:
                        place(0, m.shift);
                        return true;
                    case Key::end:
                    case Key::down:
                        place(n, m.shift);
                        return true;
                    case Key::backspace:
                    case Key::del:
                    {
                        if (hasSel())
                        {
                            replace(selFrom(), selTo(), {}, EditKind::other);
                            return true;
                        }
                        const bool back = e.key == Key::backspace;
                        int to;
                        if (lineMod)
                            to = back ? 0 : n;
                        else if (wordMod)
                            to = back ? wordLeft(st->text, st->caret) : wordRight(st->text, st->caret);
                        else
                            to = back ? prevCp(st->text, st->caret) : nextCp(st->text, st->caret);
                        if (back)
                            replace(to, st->caret, {}, wordMod || lineMod ? EditKind::other : EditKind::deleting);
                        else
                            replace(st->caret, to, {}, wordMod || lineMod ? EditKind::other : EditKind::deleting);
                        return true;
                    }
                    case Key::enter:
                        if (opt.onSubmit)
                            opt.onSubmit(st->text);
                        return true;
                    case Key::character:
                    {
                        if (!chord)
                            return false;                // typed text: onTextInput
                        const char32_t c = e.ch >= U'A' && e.ch <= U'Z' ? e.ch + (U'a' - U'A') : e.ch;
                        if (c == U'a')
                        {
                            st->anchor = 0;
                            st->caret = n;
                            touch();
                            return true;
                        }
                        if (c == U'c')
                        {
                            copy();
                            return true;
                        }
                        if (c == U'x')
                        {
                            if (hasSel() && !opt.password)
                            {
                                copy();
                                replace(selFrom(), selTo(), {}, EditKind::other);
                            }
                            return true;
                        }
                        if (c == U'v')
                        {
                            std::string t = h != nullptr ? h->clipboardText() : std::string();
                            std::string one;
                            for (size_t i = 0; i < t.size(); ++i)
                            {
                                const char ch = t[i];
                                if (ch == '\r' && i + 1 < t.size() && t[i + 1] == '\n')
                                    continue;
                                one.push_back(ch == '\n' || ch == '\r' || ch == '\t' ? ' ' : ch);
                            }
                            if (!one.empty())
                                insert(one, EditKind::other);
                            return true;
                        }
                        if (c == U'z')
                        {
                            undoRedo(!m.shift);
                            return true;
                        }
                        if (c == U'y')
                        {
                            undoRedo(false);
                            return true;
                        }
                        return false;
                    }
                    default:
                        return false;
                }
            }
        };
    }

    // ---- textInput ------------------------------------------------------------------------------------------------

    Element textInput(BuildContext& cx, std::string_view id, const std::string& value,
                      std::function<void(const std::string&)> onChange, TextInputOptions options)
    {
        TextInputState& st = cx.state<TextInputState>(id);
        if (!st.init)
        {
            st.text = value;
            st.caret = st.anchor = static_cast<int>(value.size());
            st.init = true;
        }
        else if (value != st.text)
        {
            st.text = value;                         // the application's value wins
            st.caret = boundary(st.text, st.caret);
            st.anchor = boundary(st.text, st.anchor);
        }

        auto f = std::make_shared<Field>();
        f->view = &cx.view();
        f->st = &st;
        f->id = std::string(id);
        f->fieldId = f->id + "/field";
        f->opt = std::move(options);
        f->onChange = std::move(onChange);

        const bool focused = cx.isFocused(id);
        if (!focused)
            st.comp.clear();
        const bool pw = f->opt.password;
        const TextStyle ts = f->style();
        const Shown sh = makeShown(st, pw, focused);
        std::string& scratch = f->scratch;
        // the caret: in a composition, where the input method puts it (else after it)
        int caretShown = shownIndex(st, pw, st.caret);
        if (sh.compFrom >= 0)
        {
            caretShown = sh.compTo;
            if (st.compCursor >= 0)
            {
                int k = sh.compFrom;
                for (int c = 0; c < st.compCursor && k < sh.compTo; ++c)
                    k = nextCp(sh.s, k);
                caretShown = k;
            }
        }
        const float caretX = penAt(sh.s, caretShown, ts, scratch);
        float selX0 = 0.0f, selX1 = 0.0f, compX0 = 0.0f, compX1 = 0.0f;
        if (st.caret != st.anchor && sh.compFrom < 0)
        {
            selX0 = penAt(sh.s, shownIndex(st, pw, std::min(st.caret, st.anchor)), ts, scratch);
            selX1 = penAt(sh.s, shownIndex(st, pw, std::max(st.caret, st.anchor)), ts, scratch);
        }
        if (sh.compFrom >= 0)
        {
            compX0 = penAt(sh.s, sh.compFrom, ts, scratch);
            compX1 = penAt(sh.s, sh.compTo, ts, scratch);
        }
        const float textW = sh.s.empty() ? 0.0f : text::width(textAtlas(), sh.s.c_str(), ts);
        const Rect fb = cx.bounds(f->fieldId), rb = cx.bounds(id);
        if (fb.w > 0.0f)
        {
            const float avail = fb.w;
            if (caretX - st.scrollX > avail - 2.0f)
                st.scrollX = caretX - avail + 2.0f;
            if (caretX - st.scrollX < 0.0f)
                st.scrollX = caretX;
            st.scrollX = std::clamp(st.scrollX, 0.0f, std::max(0.0f, textW + 2.0f - avail));
        }
        else
            st.scrollX = 0.0f;

        struct Paint
        {
            std::string shown, placeholder;
            float caretX, selX0, selX1, compX0, compX1, scroll;
            bool focused;
            double origin;
        };
        auto pd = std::make_shared<Paint>(Paint{ sh.s, st.text.empty() && sh.compFrom < 0 ? f->opt.placeholder
                                                                                            : std::string(),
                                                 caretX, selX0, selX1, compX0, compX1, st.scrollX, focused,
                                                 st.blinkOrigin });
        Element field = canvas([pd](Canvas& c, const Rect& r, const PaintInfo& info)
        {
            const Paint& p = *pd;
            const Theme& th = *info.theme;
            const TextStyle tst = info.style->textStyle();
            const FontMetrics fm = fontMetrics(tst);
            const float lineH = info.style->usedLineHeight(fm.lineHeight);
            const float top = r.y + (r.h - lineH) * 0.5f;
            const float yTop = c.snapY(r.y + (r.h - (fm.ascent + fm.descent)) * 0.5f + fm.ascent) - fm.ascent;
            const float x0 = r.x - p.scroll;
            c.pushClip(r);
            if (p.selX1 > p.selX0)
                c.rrect(x0 + p.selX0, top, p.selX1 - p.selX0, lineH, 0.0f,
                        faded(p.focused ? th.accentDim : th.ink16, info.opacity));
            if (!p.shown.empty())
                c.text(p.shown.c_str(), x0, yTop, tst, faded(info.style->text.color, info.opacity));
            else if (!p.placeholder.empty())
                c.text(p.placeholder.c_str(), r.x, yTop, tst, faded(th.ink32, info.opacity));
            if (p.compX1 > p.compX0)
                c.rrect(x0 + p.compX0, yTop + fm.ascent + fm.descent, p.compX1 - p.compX0, 1.0f, 0.0f,
                        faded(info.style->text.color, info.opacity));
            if (p.focused && std::fmod(info.time - p.origin, 1.0) < 0.5)
                c.rrect(std::round((x0 + p.caretX) * info.dpi) / info.dpi - 0.75f, top, 1.5f, lineH, 0.0f,
                        faded(th.accent, info.opacity));
            c.popClip();
        });
        field.id(f->fieldId).cls("textinput-field");
        if (focused)
            field.animate(0.5f, st.blinkOrigin);

        Element e = div();
        e.id(id).type("textinput").textInput().cursor(Cursor::text).role(a11yrole::editableText);
        e.label(!f->opt.label.empty() ? f->opt.label : f->opt.placeholder);
        e.a11yValue(pw ? std::string() : st.text);
        if (fb.w > 0.0f && rb.w > 0.0f)
            e.caretRect({ fb.x - rb.x + caretX - st.scrollX, fb.y - rb.y, 2.0f, fb.h });
        e.onMouseDown([f](const MouseEvent& m)
        {
            if (m.button != Button::left || m.popup)
                return;
            const int i = f->indexAt(m.view.x);
            if (m.clicks >= 3)
            {
                f->st->anchor = 0;
                f->st->caret = static_cast<int>(f->st->text.size());
                f->touch();
            }
            else if (m.clicks == 2)
            {
                const std::string& s = f->st->text;
                const int n = static_cast<int>(s.size());
                int a = i, b = i;
                if (n > 0)
                {
                    const int at = i < n ? i : prevCp(s, i);
                    const int k = classAt(s, at);
                    a = at;
                    b = nextCp(s, at);
                    while (a > 0 && classAt(s, prevCp(s, a)) == k)
                        a = prevCp(s, a);
                    while (b < n && classAt(s, b) == k)
                        b = nextCp(s, b);
                }
                f->st->anchor = a;
                f->st->caret = b;
                f->touch();
            }
            else
                f->place(i, m.mods.shift);
        });
        e.onDrag([f](const DragEvent& d) { f->place(f->indexAt(d.view.x), true); });
        e.onKeyDown([f](const KeyboardEvent& k)
        {
            if (f->key(k))
            {
                k.preventDefault();
                k.stopPropagation();
            }
        });
        e.onTextInput([f](const TextInputEvent& t)
        {
            if (t.ch < 0x20 || t.ch == 0x7F)
                return;
            f->st->comp.clear();
            f->insert(t.utf8(), EditKind::typing);
            t.stopPropagation();
        });
        e.onTextComposition([f](const CompositionEvent& c)
        {
            f->st->comp = c.text;
            f->st->compCursor = c.cursor;
            f->touch();
            c.stopPropagation();
        });
        e.onFocus([f](const FocusEvent& fe)
        {
            if (fe.keyboard)
            {
                f->st->anchor = 0;
                f->st->caret = static_cast<int>(f->st->text.size());
            }
            f->touch();
        });
        e.onBlur([f] { f->st->comp.clear(); });
        e.child(std::move(field));
        return e;
    }

    // ---- textArea -------------------------------------------------------------------------------------------------

    namespace
    {
        struct TextAreaState
        {
            std::unique_ptr<TextEditor> ed;
            std::string value;                       // the last value the application passed or was told
            uint32_t rev = 0;
        };

        bool sameRect(const Rect& a, const Rect& b) noexcept
        {
            return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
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
    }

    TextEditor* textAreaEditor(BuildContext& cx, std::string_view id)
    {
        return cx.state<TextAreaState>(id).ed.get();
    }

    Element textArea(BuildContext& cx, std::string_view id, const std::string& value,
                     std::function<void(const std::string&)> onChange, TextAreaOptions options)
    {
        TextAreaState& st = cx.state<TextAreaState>(id);
        if (!st.ed)
        {
            st.ed = std::make_unique<TextEditor>();
            st.ed->setOptions(options.editor);
            if (options.highlighter)
                st.ed->setHighlighter(options.highlighter());
            st.ed->setText(value);
            st.value = value;
            st.rev = st.ed->revision();
        }
        else if (value != st.value)
        {
            if (value != st.ed->text())
                st.ed->replaceText(value);
            st.value = value;
            st.rev = st.ed->revision();
        }
        TextEditor* ed = st.ed.get();
        ed->attach(cx.view().host());
        const bool focused = cx.isFocused(id);
        if (ed->focused() != focused)
            ed->setFocused(focused);
        if (const Rect b = cx.bounds(id); b.w > 0.0f && !sameRect(b, ed->bounds()))
            ed->setBounds(b);

        auto cb = std::make_shared<std::function<void(const std::string&)>>(std::move(onChange));
        TextAreaState* sp = &st;
        // After each forwarded event: report an edit.
        auto sync = [sp, cb]()
        {
            if (sp->ed->revision() != sp->rev)
            {
                sp->rev = sp->ed->revision();
                sp->value = sp->ed->text();
                if (*cb)
                    (*cb)(sp->value);
            }
        };
        const bool tabMoves = options.tabMovesFocus;

        Element e = canvas([ed](Canvas& c, const Rect& r, const PaintInfo& info)
        {
            // The layout may have moved it since the last build (a restyle, a scroll): its box is what is drawn.
            if (!sameRect(r, ed->bounds()))
                ed->setBounds(r);
            ed->draw(c, *info.theme, false);
        });
        e.id(id).type("textarea").textInput().cursor(Cursor::text).role(a11yrole::editableText);
        e.a11yValue(st.value);
        if (focused)
        {
            const Rect b = ed->bounds();
            const Point p = ed->caretPoint();
            e.caretRect({ p.x - b.x, p.y - b.y, 2.0f, ed->rowHeight() });
        }
        e.onMouseDown([ed, sync](const MouseEvent& m)
        {
            if (m.popup)
                return;
            ed->setFocused(true);
            ed->pointerDown(pointerOf(m));
            sync();
        });
        e.onDrag([ed, sync](const DragEvent& d)
        {
            ed->pointerDrag(pointerOf(d));
            sync();
        });
        e.onMouseUp([ed, sync](const MouseEvent& m)
        {
            ed->pointerUp(pointerOf(m));
            sync();
        });
        e.onDoubleClick([ed, sync](const MouseEvent& m)
        {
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
        e.onKeyDown([ed, sync, tabMoves](const KeyboardEvent& k)
        {
            if (tabMoves && k.key == Key::tab)
                return;
            KeyEvent ke;
            ke.key = k.key;
            ke.mods = k.mods;
            ke.ch = k.ch;
            ke.repeat = k.repeat;
            if (ed->key(ke))
            {
                k.preventDefault();
                k.stopPropagation();
            }
            sync();
        });
        e.onFocus([ed] { ed->setFocused(true); });
        e.onBlur([ed] { ed->setFocused(false); });
        return e;
    }
}

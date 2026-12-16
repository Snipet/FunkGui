// UI-COMPONENTS: textInput (a single-line field with its own editing model). include/funkgui/ui/Components.h. (The
// multi-line fields are TextArea.cpp and CodeEditor.cpp.)
//
// textInput keeps its own model rather than text::LineEdit's: LineEdit holds printable ASCII with an all-or-nothing
// selection and no undo, where a field needs UTF-8, a selection range, word moves and undo.

#include "TextUtil.h"
#include "ViewImpl.h"

#include <funkgui/text/TextFit.h>
#include <funkgui/ui/Components.h>

#include <algorithm>
#include <cmath>
#include <deque>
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

        enum class EditKind : uint8_t { none, typing, back, fwd, other };

        // FIX-TEXT (REVIEW-E F3): what the field last told onChange, until the next build adopts (or confirms) the
        // application's answer.
        enum class Reported : uint8_t { none, edit, undo };

        // FIX-UI-C (REVIEW-C #6): undo stores what each edit removed and inserted (not the whole text), bounded in
        // bytes as well as in steps.
        struct Step
        {
            int at = 0;
            std::string removed, inserted;
            int caretBefore = 0, anchorBefore = 0;
            size_t bytes() const noexcept { return removed.size() + inserted.size() + 32; }
        };

        struct TextInputState
        {
            std::string text;                        // what the field shows: always sanitizeLine()'s output
            std::string raw;                         // the value adopted, when the filter changed it
            bool   hasRaw = false;
            Reported reported = Reported::none;
            int    caret = 0, anchor = 0;            // byte offsets at code-point boundaries
            float  scrollX = 0.0f;
            std::string comp;                        // an input method's composition in progress
            int    compCursor = -1;
            double blinkOrigin = 0.0;
            std::deque<Step> undo;
            std::vector<Step> redo;
            size_t undoBytes = 0;
            EditKind last = EditKind::none;
            bool   init = false;
            // scratch kept between builds (no allocation per build once warm)
            std::string shown;
            std::vector<float> pens;
        };

        constexpr size_t kMaxUndo = 100;             // steps
        constexpr size_t kUndoBytes = 4u << 20;      // FIX-UI-C: bytes of removed + inserted text the steps keep
        constexpr size_t kCutBytes = 512;            // FIX-UI-C: a longer shown text is painted from its visible part
        constexpr const char* kBullet = "\xE2\x80\xA2";   // U+2022, in the bundled atlas

        // What the field shows: the text (bullets for a password), with a composition at the caret (bullets too for a
        // password: FIX-UI-C, REVIEW-C #13), into `out`. compFrom/compTo: the composition's bytes in it.
        struct Shown
        {
            int compFrom = -1, compTo = -1;
        };

        Shown makeShown(const std::string& text, int caret, const std::string& comp, bool password, bool composing,
                        std::string& out)
        {
            Shown sh;
            out.clear();
            const auto put = [&](const std::string& src, int from, int to)
            {
                if (!password)
                    out.append(src, static_cast<size_t>(from), static_cast<size_t>(to - from));
                else
                    for (int k = cpCount(src, from, to); k > 0; --k)
                        out += kBullet;
            };
            if (composing && !comp.empty())
            {
                put(text, 0, caret);
                sh.compFrom = static_cast<int>(out.size());
                put(comp, 0, static_cast<int>(comp.size()));
                sh.compTo = static_cast<int>(out.size());
                put(text, caret, static_cast<int>(text.size()));
            }
            else
                put(text, 0, static_cast<int>(text.size()));
            return sh;
        }

        // The shown byte offset of text offset `at`.
        int shownIndex(const TextInputState& st, bool password, int at, int compShownBytes)
        {
            int d = password ? 3 * cpCount(st.text, 0, at) : at;
            if (compShownBytes > 0 && at > st.caret)
                d += compShownBytes;
            return d;
        }

        // The pen after `bytes` bytes of the shown text, from its pens (text::positions, one per code point): the
        // width of that prefix plus the tracking (what text::width(prefix) + tracking gives).
        float penAt(const std::string& shown, const std::vector<float>& pens, size_t cps, int bytes,
                    const TextStyle& ts)
        {
            if (bytes <= 0 || cps == 0)
                return 0.0f;
            const size_t k = std::min(static_cast<size_t>(cpCount(shown, 0, std::min<int>(bytes,
                                                                     static_cast<int>(shown.size())))), cps);
            if (k == 0)
                return 0.0f;
            return std::max(pens[k - 1] - ts.tracking, 0.0f) + ts.tracking;
        }

        // ---- the controller the handlers share ------------------------------------------------------------------

        struct Field
        {
            View*  view = nullptr;
            TextInputState* st = nullptr;
            std::string id, fieldId;
            TextInputOptions opt;
            std::function<void(const std::string&)> onChange;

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
                std::string shownText;               // the text alone, without a composition
                makeShown(st->text, st->caret, std::string(), opt.password, false, shownText);
                // the pen after each shown code point, in one pass (text::positions: any face, proportional too)
                std::vector<float>& xs = st->pens;
                xs.resize(shownText.size() + 1);
                const size_t cps = text::positions(textAtlas(), shownText.c_str(), ts, xs.data(), xs.size());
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

            void selectAll()
            {
                st->anchor = 0;
                st->caret = static_cast<int>(st->text.size());
                st->last = EditKind::none;
                touch();
            }

            void enforceBound()
            {
                while (!st->undo.empty() && (st->undo.size() > kMaxUndo
                                             || (st->undoBytes > kUndoBytes && st->undo.size() > 1)))
                {
                    st->undoBytes -= st->undo.front().bytes();
                    st->undo.pop_front();
                }
                while (st->undoBytes > kUndoBytes && !st->redo.empty())
                {
                    st->undoBytes -= st->redo.front().bytes();
                    st->redo.erase(st->redo.begin());
                }
            }

            // The undo step for replacing [from, to) with ins (before the text changes): typing extends the typing
            // step it continues, Backspace and Delete the deletion they continue.
            void record(int from, int to, const std::string& ins, EditKind kind)
            {
                for (const Step& r : st->redo)
                    st->undoBytes -= r.bytes();
                st->redo.clear();
                Step* top = st->undo.empty() ? nullptr : &st->undo.back();
                if (top != nullptr && !hasSel() && kind == st->last)
                {
                    if (kind == EditKind::typing && from == to
                        && top->at + static_cast<int>(top->inserted.size()) == from)
                    {
                        top->inserted += ins;
                        st->undoBytes += ins.size();
                        enforceBound();
                        return;
                    }
                    if (kind == EditKind::back && ins.empty() && to == top->at && top->inserted.empty())
                    {
                        top->removed.insert(0, st->text, static_cast<size_t>(from), static_cast<size_t>(to - from));
                        top->at = from;
                        st->undoBytes += static_cast<size_t>(to - from);
                        enforceBound();
                        return;
                    }
                    if (kind == EditKind::fwd && ins.empty() && from == top->at && top->inserted.empty())
                    {
                        top->removed.append(st->text, static_cast<size_t>(from), static_cast<size_t>(to - from));
                        st->undoBytes += static_cast<size_t>(to - from);
                        enforceBound();
                        return;
                    }
                }
                Step s;
                s.at = from;
                s.removed.assign(st->text, static_cast<size_t>(from), static_cast<size_t>(to - from));
                s.inserted = ins;
                s.caretBefore = st->caret;
                s.anchorBefore = st->anchor;
                st->undoBytes += s.bytes();
                st->undo.push_back(std::move(s));
                enforceBound();
            }

            void changed(Reported how)
            {
                touch();
                st->hasRaw = false;                  // the application's next value answers this text
                std::string().swap(st->raw);
                st->reported = how;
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
                record(from, to, ins, kind);
                st->text.replace(static_cast<size_t>(from), static_cast<size_t>(to - from), ins);
                st->caret = st->anchor = from + static_cast<int>(ins.size());
                st->last = kind == EditKind::other ? EditKind::none : kind;
                changed(Reported::edit);
                return true;
            }

            bool insert(const std::string& s, EditKind kind)
            {
                return replace(selFrom(), selTo(), s, kind);
            }

            bool undoRedo(bool isUndo)
            {
                // FIX-TEXT (F1's rule here too): a step that does not describe the text drops the history
                const auto fits = [this](const Step& s, const std::string& now)
                {
                    return s.at >= 0 && static_cast<size_t>(s.at) <= st->text.size()
                        && now.size() <= st->text.size() - static_cast<size_t>(s.at)
                        && st->text.compare(static_cast<size_t>(s.at), now.size(), now) == 0;
                };
                if ((isUndo && !st->undo.empty() && !fits(st->undo.back(), st->undo.back().inserted))
                    || (!isUndo && !st->redo.empty() && !fits(st->redo.back(), st->redo.back().removed)))
                {
                    st->undo.clear();
                    st->redo.clear();
                    st->undoBytes = 0;
                    return false;
                }
                if (isUndo)
                {
                    if (st->undo.empty())
                        return false;
                    Step s = std::move(st->undo.back());
                    st->undo.pop_back();
                    const size_t at = std::min(static_cast<size_t>(s.at), st->text.size());
                    st->text.replace(at, std::min(s.inserted.size(), st->text.size() - at), s.removed);
                    st->caret = boundary(st->text, s.caretBefore);
                    st->anchor = boundary(st->text, s.anchorBefore);
                    st->redo.push_back(std::move(s));
                }
                else
                {
                    if (st->redo.empty())
                        return false;
                    Step s = std::move(st->redo.back());
                    st->redo.pop_back();
                    const size_t at = std::min(static_cast<size_t>(s.at), st->text.size());
                    st->text.replace(at, std::min(s.removed.size(), st->text.size() - at), s.inserted);
                    st->caret = st->anchor = boundary(st->text, static_cast<int>(at + s.inserted.size()));
                    st->undo.push_back(std::move(s));
                }
                st->last = EditKind::none;
                changed(Reported::undo);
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
                        else if (wordMod && !opt.password)    // FIX-UI-C (#13): no word stops in a password
                            to = right ? wordRight(st->text, st->caret) : wordLeft(st->text, st->caret);
                        else if (wordMod)
                            to = right ? n : 0;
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
                        if (lineMod || (wordMod && opt.password))
                            to = back ? 0 : n;
                        else if (wordMod)
                            to = back ? wordLeft(st->text, st->caret) : wordRight(st->text, st->caret);
                        else
                            to = back ? prevCp(st->text, st->caret) : nextCp(st->text, st->caret);
                        const EditKind k = wordMod || lineMod ? EditKind::other : (back ? EditKind::back : EditKind::fwd);
                        if (back)
                            replace(to, st->caret, {}, k);
                        else
                            replace(st->caret, to, {}, k);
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
                            selectAll();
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
                            // FIX-TEXT: the field's one filter (textutil::sanitizeLine: a line break or a tab becomes
                            // a space, every other C0 control and DEL is dropped, invalid UTF-8 becomes U+FFFD)
                            std::string one;
                            textutil::sanitizeLine(h != nullptr ? h->clipboardText() : std::string(), one);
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

        // FIX-UI-C: a value the application changed (not an edit of the field): one undoable step over the part that
        // differs (common prefix and suffix kept), so Cmd-Z still brings back what was there. `value` is already
        // filtered (sanitizeLine).
        // FIX-TEXT (REVIEW-E F3): the application's answer to the field's own report is not a new step: an answer to
        // an edit (a length cap, upper-casing, digits only) becomes that edit's step (the step now goes from the text
        // before the edit to the value; it leaves the history when they are equal), and an answer to an undo or a redo
        // is taken as it is (the redo steps, made for the text the application did not keep, are dropped). So undo
        // always gets past a filtering onChange.
        void adopt(TextInputState& st, const std::string& value, Reported reported)
        {
            if (reported == Reported::undo)
            {
                for (const Step& r : st.redo)
                    st.undoBytes -= r.bytes();
                st.redo.clear();
                st.text = value;
                st.caret = boundary(st.text, st.caret);
                st.anchor = boundary(st.text, st.anchor);
                st.last = EditKind::none;
                return;
            }
            if (reported == Reported::edit && !st.undo.empty())
            {
                Step& top = st.undo.back();
                const size_t at = static_cast<size_t>(std::max(0, top.at));
                if (at <= st.text.size() && top.inserted.size() <= st.text.size() - at
                    && st.text.compare(at, top.inserted.size(), top.inserted) == 0)
                {
                    std::string before = st.text;    // the text before the edit
                    before.replace(at, top.inserted.size(), top.removed);
                    if (before != value)
                    {
                        const size_t a = before.size(), b = value.size();
                        size_t pre = 0;
                        while (pre < a && pre < b && before[pre] == value[pre])
                            ++pre;
                        size_t suf = 0;
                        while (suf < a - pre && suf < b - pre && before[a - 1 - suf] == value[b - 1 - suf])
                            ++suf;
                        while (suf > 0 && cont(before[a - suf]))
                            --suf;
                        const size_t from = static_cast<size_t>(boundary(before, static_cast<int>(pre)));
                        st.undoBytes -= top.bytes();
                        top.at = static_cast<int>(from);
                        top.removed.assign(before, from, a - suf - from);
                        top.inserted.assign(value, from, b - suf - from);
                        st.undoBytes += top.bytes();
                        st.text = value;
                        st.caret = boundary(st.text, st.caret);
                        st.anchor = boundary(st.text, st.anchor);
                        return;                      // typing goes on coalescing into the step
                    }
                }
            }
            // the application refused the last edit (its value is the text before it): that edit leaves the history
            if (!st.undo.empty())
            {
                const Step& top = st.undo.back();
                const size_t at = static_cast<size_t>(top.at);
                if (at + top.inserted.size() <= st.text.size()
                    && value.size() == st.text.size() - top.inserted.size() + top.removed.size()
                    && st.text.compare(0, at, value, 0, at) == 0
                    && value.compare(at, top.removed.size(), top.removed) == 0
                    && st.text.compare(at + top.inserted.size(), std::string::npos, value, at + top.removed.size(),
                                       std::string::npos) == 0)
                {
                    st.undoBytes -= top.bytes();
                    st.caret = top.caretBefore;
                    st.anchor = top.anchorBefore;
                    st.undo.pop_back();
                    st.text = value;
                    st.caret = boundary(st.text, st.caret);
                    st.anchor = boundary(st.text, st.anchor);
                    st.last = EditKind::none;
                    return;
                }
            }
            const size_t a = st.text.size(), b = value.size();
            size_t pre = 0;
            while (pre < a && pre < b && st.text[pre] == value[pre])
                ++pre;
            size_t suf = 0;
            while (suf < a - pre && suf < b - pre && st.text[a - 1 - suf] == value[b - 1 - suf])
                ++suf;
            while (suf > 0 && cont(st.text[a - suf]))   // both cuts on code-point boundaries (the bytes are equal)
                --suf;
            const size_t from = static_cast<size_t>(boundary(st.text, static_cast<int>(pre)));
            for (const Step& r : st.redo)
                st.undoBytes -= r.bytes();
            st.redo.clear();
            Step s;
            s.at = static_cast<int>(from);
            s.removed.assign(st.text, from, a - suf - from);
            s.inserted.assign(value, from, b - suf - from);
            s.caretBefore = st.caret;
            s.anchorBefore = st.anchor;
            st.undoBytes += s.bytes();
            st.undo.push_back(std::move(s));
            while (!st.undo.empty()
                   && (st.undo.size() > kMaxUndo || (st.undoBytes > kUndoBytes && st.undo.size() > 1)))
            {
                st.undoBytes -= st.undo.front().bytes();
                st.undo.pop_front();
            }
            st.text = value;                         // the application's value wins
            st.caret = boundary(st.text, st.caret);
            st.anchor = boundary(st.text, st.anchor);
            st.last = EditKind::none;
        }
    }

    // ---- textInput ------------------------------------------------------------------------------------------------

    Element textInput(BuildContext& cx, std::string_view id, const std::string& value,
                      std::function<void(const std::string&)> onChange, TextInputOptions options)
    {
        TextInputState& st = cx.state<TextInputState>(id);
        // FIX-TEXT (REVIEW-E F2, F5): every byte that enters the field goes through sanitizeLine (here: the
        // application's value), so the text is valid UTF-8 with no control character
        if (!st.init)
        {
            st.hasRaw = textutil::sanitizeLine(value, st.text);
            if (st.hasRaw)
                st.raw = value;
            st.caret = st.anchor = static_cast<int>(st.text.size());
            st.init = true;
        }
        else if (value != (st.hasRaw ? st.raw : st.text))
        {
            std::string clean;
            st.hasRaw = textutil::sanitizeLine(value, clean);
            if (st.hasRaw)
                st.raw = value;
            else
                std::string().swap(st.raw);
            if (clean != st.text)
                adopt(st, clean, st.reported);
        }
        st.reported = Reported::none;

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
        std::string& shown = st.shown;
        const Shown sh = makeShown(st.text, st.caret, st.comp, pw, focused, shown);
        const int compShown = sh.compFrom >= 0 ? sh.compTo - sh.compFrom : 0;
        // the pen after each shown code point, once (FIX-UI-C: every x below reads it; no prefix is measured again)
        st.pens.resize(shown.size() + 1);
        const size_t cps = shown.empty() ? 0
                                         : text::positions(textAtlas(), shown.c_str(), ts, st.pens.data(), st.pens.size());
        const auto pen = [&](int bytes) { return penAt(shown, st.pens, cps, bytes, ts); };
        // the caret: in a composition, where the input method puts it (else after it)
        int caretShown = shownIndex(st, pw, st.caret, compShown);
        if (sh.compFrom >= 0)
        {
            caretShown = sh.compTo;
            if (st.compCursor >= 0)
            {
                int k = sh.compFrom;
                for (int c = 0; c < st.compCursor && k < sh.compTo; ++c)
                    k = nextCp(shown, k);
                caretShown = k;
            }
        }
        const float caretX = pen(caretShown);
        float selX0 = 0.0f, selX1 = 0.0f, compX0 = 0.0f, compX1 = 0.0f;
        if (st.caret != st.anchor && sh.compFrom < 0)
        {
            selX0 = pen(shownIndex(st, pw, std::min(st.caret, st.anchor), compShown));
            selX1 = pen(shownIndex(st, pw, std::max(st.caret, st.anchor), compShown));
        }
        if (sh.compFrom >= 0)
        {
            compX0 = pen(sh.compFrom);
            compX1 = pen(sh.compTo);
        }
        const float textW = cps == 0 ? 0.0f : std::max(st.pens[cps - 1] - ts.tracking, 0.0f);
        const Rect fb = cx.bounds(f->fieldId), rb = cx.bounds(id);
        if (fb.w > 0.0f)
        {
            const float avail = fb.w;
            if (caretX - st.scrollX > avail - 2.0f)
                st.scrollX = caretX - avail + 2.0f;
            if (caretX - st.scrollX < 0.0f)
                st.scrollX = caretX;
            st.scrollX = clampSafe(st.scrollX, 0.0f, std::max(0.0f, textW + 2.0f - avail));
        }
        else
            st.scrollX = 0.0f;

        // FIX-UI-C (REVIEW-C #6): a long text is painted from the code points in view only (with a margin), so a
        // repaint (a caret blink, a transition's frame) costs what the field shows, not the text's length
        size_t from = 0, to = shown.size();
        float fromX = 0.0f;
        if (shown.size() > kCutBytes && fb.w > 0.0f && cps > 0)   // FIX-TEXT (F2): no pens, nothing to cut
        {
            const float x0 = st.scrollX - 16.0f, x1 = st.scrollX + fb.w + 16.0f;
            size_t k = 0;                            // code points before byte i
            bool started = false;
            for (size_t i = 0; i < shown.size(); i = static_cast<size_t>(nextCp(shown, static_cast<int>(i))), ++k)
            {
                const float before = k == 0 ? 0.0f : st.pens[std::min(k, cps) - 1];
                if (!started)
                {
                    const float after = st.pens[std::min(k + 1, cps) - 1];
                    if (after >= x0)
                    {
                        started = true;
                        from = i;
                        fromX = before;
                    }
                }
                if (started && before > x1)
                {
                    to = i;
                    break;
                }
            }
            if (!started)
                from = to;
        }

        const Tokens& tk = cx.tokens();
        struct Paint
        {
            std::string shown, placeholder;
            float shownX, caretX, selX0, selX1, compX0, compX1, scroll;
            bool focused;
            double origin;
            Col caret, selection, placeholderCol;
        };
        auto pd = std::make_shared<Paint>(Paint{ shown.substr(from, to - from),
                                                 st.text.empty() && sh.compFrom < 0 ? f->opt.placeholder : std::string(),
                                                 fromX, caretX, selX0, selX1, compX0, compX1, st.scrollX, focused,
                                                 st.blinkOrigin,
                                                 // FIX-UI-C (B2b #5): the sheets' tokens, not the frame's Theme
                                                 tk.has("caret") ? tk.color("caret") : tk.color("accent"),
                                                 tk.has("selection") ? tk.color("selection") : tk.color("accentDim"),
                                                 tk.has("placeholder") ? tk.color("placeholder") : tk.color("ink32") });
        Element field = canvas([pd](Canvas& c, const Rect& r, const PaintInfo& info)
        {
            const Paint& p = *pd;
            const TextStyle tst = info.style->textStyle();
            const FontMetrics fm = fontMetrics(tst);
            const float lineH = info.style->usedLineHeight(fm.lineHeight);
            const float top = r.y + (r.h - lineH) * 0.5f;
            const float yTop = c.snapY(r.y + (r.h - (fm.ascent + fm.descent)) * 0.5f + fm.ascent) - fm.ascent;
            const float x0 = r.x - p.scroll;
            c.pushClip(r);
            // FIX-UI-C (B2a #6): the selection shows while the field has the focus (it is kept when it loses it)
            if (p.focused && p.selX1 > p.selX0)
                c.rrect(x0 + p.selX0, top, p.selX1 - p.selX0, lineH, 0.0f, faded(p.selection, info.opacity));
            if (!p.shown.empty())
                c.text(p.shown.c_str(), x0 + p.shownX, yTop, tst, faded(info.style->text.color, info.opacity));
            else if (!p.placeholder.empty())
                c.text(p.placeholder.c_str(), r.x, yTop, tst, faded(p.placeholderCol, info.opacity));
            if (p.compX1 > p.compX0)
                c.rrect(x0 + p.compX0, yTop + fm.ascent + fm.descent, p.compX1 - p.compX0, 1.0f, 0.0f,
                        faded(info.style->text.color, info.opacity));
            if (p.focused && std::fmod(info.time - p.origin, 1.0) < 0.5)
                c.rrect(std::round((x0 + p.caretX) * info.dpi) / info.dpi - 0.75f, top, 1.5f, lineH, 0.0f,
                        faded(p.caret, info.opacity));
            c.popClip();
        });
        field.id(f->fieldId).cls("textinput-field");
        if (focused)
            field.animate(0.5f, st.blinkOrigin);

        Element e = div();
        e.id(id).type("textinput").textInput().cursor(Cursor::text).role(a11yrole::editableText);
        e.label(!f->opt.label.empty() ? f->opt.label : f->opt.placeholder);
        if (!pw)                                     // FIX-UI-C: read when asked, not copied per build
        {
            const TextInputState* sp = &st;
            e.a11yValueFn([sp] { return sp->text; });
        }
        if (fb.w > 0.0f && rb.w > 0.0f)
            e.caretRect({ fb.x - rb.x + caretX - st.scrollX, fb.y - rb.y, 2.0f, fb.h });
        e.onMouseDown([f](const MouseEvent& m)
        {
            if (m.button != Button::left || m.popup)
                return;
            const int i = f->indexAt(m.view.x);
            if (m.clicks >= 3 || (m.clicks == 2 && f->opt.password))
                f->selectAll();                      // FIX-UI-C (#13): a password has no words to find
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
                f->st->last = EditKind::none;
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
            std::string one;
            textutil::sanitizeLine(t.utf8(), one);
            f->st->comp.clear();
            f->insert(one, EditKind::typing);
            t.stopPropagation();
        });
        e.onTextComposition([f](const CompositionEvent& c)
        {
            textutil::sanitizeLine(c.text, f->st->comp);
            f->st->compCursor = c.cursor;
            f->touch();
            c.stopPropagation();
        });
        e.onFocus([f](const FocusEvent& fe)
        {
            if (fe.keyboard)
                f->selectAll();
            f->touch();
        });
        e.onBlur([f] { f->st->comp.clear(); });
        e.child(std::move(field));
        return e;
    }
}

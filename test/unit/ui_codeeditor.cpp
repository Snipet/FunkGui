// FUNKGUI_TEST name=fg.ui.codeeditor timeout=60 gpu=0
//
// fg.ui.codeeditor: ui::codeEditor (ui/CodeEditor.h) through HeadlessHost. Options applied on every build that changes
// them (REVIEW-C #11: readOnly toggled after creation, line numbers); the caret blink on the View's clock (repaints at
// the half periods, never full rate); the highlighting palette (the token-derived default, code* tokens, an override);
// colours from the View's tokens (a token swap restyles the frame and the caret); editor.frame = false; a value adopted
// from the application is not an undo step (the caret kept); the codeeditor default rules. Spec rows only.

#include "ui_testkit.h"

#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/Highlighter.h>

#include <memory>
#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::Col;
using funkgui::HeadlessHost;
using funkgui::PrimList;
using funkgui::TextEditor;
using uitest::FnView;

namespace
{
    // The caret: a rrect filled with `accent`, narrower than 3 px.
    int carets(const PrimList& l, Col accent)
    {
        int n = 0;
        for (const funkgui::Rect& r : uitest::rrects(l, accent))
            n += r.w < 3.0f ? 1 : 0;
        return n;
    }

    bool textIn(const PrimList& l, Col c)
    {
        const uint32_t want = uitest::pack(c);
        for (const funkgui::Prim& p : l.prims)
            if (static_cast<int>(p.d2[2] + 0.5f) == 1 && p.c0 == want)
                return true;
        return false;
    }

    std::unique_ptr<funkgui::text::Highlighter> cHighlighter()
    {
        funkgui::text::KeywordRules r;
        r.keywords = { "int", "return" };
        r.lineComment = "//";
        return std::make_unique<funkgui::text::KeywordHighlighter>(r);
    }

    bool sameCol(Col a, Col b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.ui.codeeditor", "", argc, argv);

    // ---- options re-applied (REVIEW-C #11, r6.cpp) ----------------------------------------------------------------
    {
        std::string text = "locked";
        bool ro = false, numbers = true;
        FnView v([&](BuildContext& cx)
                 {
                     CodeEditorOptions o;
                     o.editor.readOnly = ro;
                     o.editor.lineNumbers = numbers;
                     return div().p(10).child(
                         codeEditor(cx, "ed", text, [&](const std::string& s) { text = s; }, o).w(200).h(100));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        ro = true;
        v.invalidate();
        host.tick(1);
        const Rect b = v.bounds("ed");
        host.click(b.centreX(), b.centreY());
        host.keys("x,y,z");
        P.eq("options.read_only_after_creation", text == "locked", 1);
        P.eq("options.read_only_applied", codeEditorWidget(v.context(), "ed")->options().readOnly, 1);
        ro = false;
        numbers = false;
        v.invalidate();
        host.tick(1);
        host.keys("end,x");
        P.eq("options.editable_again", text == "lockedx", 1);
        P.eq("options.line_numbers_off", codeEditorWidget(v.context(), "ed")->options().lineNumbers, 0);
        P.eq("options.gutter_gone", codeEditorWidget(v.context(), "ed")->gutterWidth() == 0.0f, 1);
    }

    // ---- the caret blink on the View's clock ---------------------------------------------------------------------
    {
        std::string text = "int x;";
        FnView v([&](BuildContext& cx)
                 {
                     CodeEditorOptions o;
                     o.editor.blinkCaret = true;
                     o.editor.blinkPeriod = 1.0f;
                     return div().p(10).child(
                         codeEditor(cx, "ed", text, [&](const std::string& s) { text = s; }, o).w(200).h(100));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Col accent = v.tokens().color("accent");
        const Rect b = v.bounds("ed");
        host.click(b.centreX(), b.centreY());
        host.tick(1, 0.1f);
        P.eq("blink.on_after_press", carets(host.draw(), accent), 1);
        P.eq("blink.not_full_rate", v.wantsFullRate(), 0);
        host.tick(1, 0.5f);                          // 0.6 s: the second half of the period
        P.eq("blink.repaint_at_half", v.needsDraw(), 1);
        P.eq("blink.off", carets(host.draw(), accent), 0);
        host.tick(1, 0.1f);
        P.eq("blink.idle_inside_half", v.needsDraw(), 0);
        host.tick(1, 0.4f);                          // 1.1 s: on again
        P.eq("blink.on_again", carets(host.draw(), accent), 1);
        host.tick(1, 0.5f);                          // 1.6 s: off
        host.draw();
        host.keys("left");                           // a move restarts the blink: on at once
        P.eq("blink.restart_on_move", carets(host.draw(), accent), 1);
        host.tick(1, 0.3f);
        P.eq("blink.still_on", carets(host.draw(), accent), 1);
        host.tick(1, 0.3f);
        P.eq("blink.off_after_restart", carets(host.draw(), accent), 0);
        P.eq("blink.still_not_full_rate", v.wantsFullRate(), 0);
    }

    // ---- the palette ---------------------------------------------------------------------------------------------
    {
        std::string text = "int x; // note";
        std::vector<funkgui::text::HighlightStyle> custom;
        bool withHighlighter = true;
        FnView v([&](BuildContext& cx)
                 {
                     CodeEditorOptions o;
                     if (withHighlighter)
                         o.highlighter = cHighlighter;
                     o.palette = custom;
                     return div().p(10).child(
                         codeEditor(cx, "ed", text, [&](const std::string& s) { text = s; }, o).w(260).h(100));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        TextEditor* ed = codeEditorWidget(v.context(), "ed");
        const Col accent = v.tokens().color("accent");
        P.eq("palette.default_size", static_cast<int>(ed->palette().size()), 8);
        P.eq("palette.default_is_tokens", codeEditorPalette(v.tokens()).size() == TextEditor::defaultPalette().size(),
             1);
        P.eq("palette.keyword_coloured", textIn(host.draw(), accent), 1);
        // a code* token colours its style
        const Col kw = rgb(0x22AA44);
        v.styleSheet().set("codeKeyword", kw);
        host.tick(1);
        ed = codeEditorWidget(v.context(), "ed");
        P.eq("palette.token_custom", ed->palette()[1].ink == funkgui::text::HighlightStyle::Ink::custom
                                     && sameCol(ed->palette()[1].colour, kw), 1);
        P.eq("palette.token_drawn", textIn(host.draw(), kw), 1);
        // an override wins
        const Col mine = rgb(0x8844CC);
        custom = TextEditor::defaultPalette();
        custom[1] = { funkgui::text::HighlightStyle::Ink::custom, mine, 0.0f, false };
        v.invalidate();
        host.tick(1);
        P.eq("palette.override", sameCol(codeEditorWidget(v.context(), "ed")->palette()[1].colour, mine), 1);
        P.eq("palette.override_drawn", textIn(host.draw(), mine), 1);
    }

    // ---- colours from the View's tokens; frame = false ------------------------------------------------------------
    {
        std::string text = "abc";
        bool frame = true;
        FnView v([&](BuildContext& cx)
                 {
                     CodeEditorOptions o;
                     o.editor.frame = frame;
                     return div().p(10).child(
                         codeEditor(cx, "ed", text, [&](const std::string& s) { text = s; }, o).w(200).h(100));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Col ink16 = v.tokens().color("ink16");
        P.eq("tokens.frame_ink16", uitest::rrectWithBorder(host.draw(), ink16) != nullptr, 1);
        const Col swapped = rgb(0xC0FFEE), caret = rgb(0xFF0088);
        v.styleSheet().set("ink16", swapped).set("accent", caret);
        host.tick(1);
        P.eq("tokens.frame_swapped", uitest::rrectWithBorder(host.draw(), swapped) != nullptr, 1);
        const Rect b = v.bounds("ed");
        host.click(b.centreX(), b.centreY());
        P.eq("tokens.caret_accent", carets(host.draw(), caret), 1);
        frame = false;
        v.invalidate();
        host.tick(1);
        P.eq("frame.off", uitest::rrectWithBorder(host.draw(), swapped) != nullptr, 0);
        P.eq("frame.text_still_drawn", uitest::textPrims(host.draw()) > 0, 1);
    }

    // ---- the value contract ----------------------------------------------------------------------------------------
    {
        std::string text = "first";
        int changes = 0;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).child(codeEditor(cx, "ed", text, [&](const std::string& s)
                                                         {
                                                             text = s;
                                                             ++changes;
                                                         })
                                                  .w(200)
                                                  .h(100));
                 },
                 ViewOptions{ 300, 200, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        const Rect b = v.bounds("ed");
        host.click(b.centreX(), b.centreY());
        host.keys("end,!");
        P.eq("value.typed", text == "first!" && changes == 1, 1);
        text = "second line\nmore";
        v.invalidate();
        host.tick(1);
        TextEditor* ed = codeEditorWidget(v.context(), "ed");
        P.eq("value.adopted", ed->text() == text, 1);
        P.eq("value.adoption_not_undoable", ed->canUndo(), 0);
        P.eq("value.caret_kept", ed->caret().line == 0 && ed->caret().col == 6, 1);
        host.keys("cmd+z");
        P.eq("value.undo_keeps_adopted", text == "second line\nmore" && changes == 1, 1);
        host.keys("x,cmd+z");
        P.eq("value.own_edit_undoable", text == "second line\nmore" && changes == 3, 1);
        // the echo of a reported value adopts nothing (undo survives a rebuild)
        host.keys("y");
        v.invalidate();
        host.tick(1);
        P.eq("value.echo_keeps_undo", codeEditorWidget(v.context(), "ed")->canUndo(), 1);
    }

    // ---- the default rules -----------------------------------------------------------------------------------------
    {
        std::string text;
        FnView v([&](BuildContext& cx)
                 {
                     return div().p(10).w(400).child(codeEditor(cx, "ed", text, nullptr).w(200))
                         .child(textArea(cx, "ta", text, nullptr, { .rows = 1 }).w(200));
                 },
                 ViewOptions{ 400, 300, 0, 0, false, 1.0f });
        HeadlessHost host(v, 0, 1.0f);
        P.eq("rules.codeeditor_min_h", v.bounds("ed").h >= 96.0f, 1);
        P.eq("rules.textarea_no_min_h", v.bounds("ta").h < 96.0f, 1);
    }

    return P.finish();
}

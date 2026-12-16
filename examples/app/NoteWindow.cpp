// NoteWindow.cpp: the second kind of window, one note on its own ("Open in new window"). It is a View of its own over
// the same Model as the main window, and that is all it takes to share it: both change the model, and both observe
// it, so an edit typed here shows in the main window's list and editor at once, and the other way round.
//
// What to look at:
// - model_.observe([this] { invalidate(); }) in the constructor and unobserve() in the destructor: the right way for
//   one View to hear of a change made by another. The observer runs on the UI thread (every change is made there) and
//   invalidate() only asks for a rebuild at the next tick, so a burst of edits costs one rebuild per frame.
// - The text fields keep their own caret and undo history (state by element id, per View); a value that changed
//   elsewhere is adopted at the next build (ui/Components.h, textInput and textArea).
// - A note deleted in the main window leaves this one with nothing to show: build() says so.

#include "NotesView.h"

namespace notes
{
    NoteWindowView::NoteWindowView(Model& model, uint64_t noteId, uint16_t font)
        : View(ViewOptions{ 560, 620, 320, 260, true, 1.0f }), model_(model), id_(noteId), font_(font)
    {
        fillSheet(styleSheet());
        styleSheet().setTokens(palette(true, font_));
        observer_ = model_.observe([this] { invalidate(); });
    }

    NoteWindowView::~NoteWindowView() { model_.unobserve(observer_); }

    void NoteWindowView::onAttach() { update(0.0f); }

    void NoteWindowView::update(float)
    {
        const int theme = host() != nullptr ? host()->themeIndex() : 0;
        if (theme != appliedTheme_)
            styleSheet().setTokens(palette((appliedTheme_ = theme) != 1, font_));
    }

    Element NoteWindowView::build(BuildContext& cx)
    {
        const Note* n = model_.find(id_);
        if (n == nullptr)
            return div().cls("app").child(div().cls("empty").child(text("This note was deleted.").cls("empty-title")));
        const uint64_t id = id_;
        Element tags = div().cls("tags");
        for (const std::string& t : n->tags)
            tags.child(badge(t).cls("tag"));
        TextAreaOptions o;
        o.editor.style = bodyFont();
        o.editor.lineNumbers = false;
        o.editor.wordWrap = true;
        o.editor.highlightLine = false;
        o.tabMovesFocus = true;
        return div().cls("app").child(div().cls("editor")
            .child(div().cls("editor-head")
                       .child(textInput(cx, NotesView::titleId(id), n->title,
                                        [this, id](const std::string& s) { model_.edit(id, [&](Note& x) { x.title = s; }); },
                                        { .placeholder = "Title", .label = "Title" })
                                  .cls("note-title"))
                       .child(std::move(tags)))
            .child(textArea(cx, NotesView::bodyId(id), n->body,
                            [this, id](const std::string& s) { model_.edit(id, [&](Note& x) { x.body = s; }); }, o)
                       .cls("note-body")));
    }
}

// NotesView.cpp: what the Notes windows show. build() is called whenever something changed (a handler ran, the model's
// observer called invalidate(), the window was resized) and returns the whole tree; the View keeps hover, focus,
// scrolling and the text fields' carets by element id between builds, so the code below simply describes the window
// for the current state, part by part.
//
// What to look at:
// - build(): the shell, and the responsive rule (below 720 px the sidebar goes and the list and the editor take turns).
// - sidebar(): its width is a tween, so it slides when toggled; the content inside keeps its width and is clipped.
// - listPane()/noteRow(): a virtualList builds only the rows in view, so 10,000 notes cost what 15 do. appear() fades
//   in the row of a note just made; contextMenu() gives each row a right-click menu.
// - editor(): textInput for the title, textArea for the body (prose in Inter), badges for the tags and a popover to add
//   one. The title's id carries the note's id ("title/42"); the body is one element ("body") whose documentKey is the
//   note's id, so each note keeps its own caret, scroll and undo history in the one field.
// - overlays(): the dialogs, the popover and the toast are built only while they are open.

#include "NotesView.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace notes
{
    namespace
    {
        int wordCount(std::string_view s)
        {
            int words = 0;
            bool in = false;
            for (const char c : s)
            {
                const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                words += !space && !in ? 1 : 0;
                in = !space;
            }
            return words;
        }

        int charCount(std::string_view s)                // code points
        {
            return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }));
        }

        // The first line with text in it, for a row's second line.
        std::string snippet(std::string_view body)
        {
            size_t at = 0;
            while (at < body.size())
            {
                size_t end = body.find('\n', at);
                if (end == std::string_view::npos)
                    end = body.size();
                if (end > at)
                    return std::string(body.substr(at, std::min<size_t>(end - at, 160)));
                at = end + 1;
            }
            return "No additional text";
        }
    }

    Element noteBody(BuildContext& cx, Model& model, uint64_t id, const std::string& body)
    {
        return textArea(cx, kBodyId, body, [&model, id](const std::string& s) { model.edit(id, [&](Note& x) { x.body = s; }); },
                        { .placeholder = "Start writing...", .label = "Body", .documentKey = std::to_string(id) })
            .cls("note-body");
    }

    // ---- the window --------------------------------------------------------------------------------------------------

    Element NotesView::build(BuildContext& cx)
    {
        const bool narrow = cx.viewSize().w < 720.0f;
        const float sideW = cx.tween("sidebar", sidebarOpen_ && !narrow ? 220.0f : 0.0f, 0.22f);

        Element body = div().cls("body");
        if (sideW >= 1.0f)
            body.child(sidebar(cx, sideW));
        if (!narrow)
            body.child(listPane(cx, false)).child(editor(cx, false));
        else if (narrowEditor_ && model_.find(selected_) != nullptr)
            body.child(editor(cx, true));
        else
            body.child(listPane(cx, true));

        overlays(cx);
        return div().id("app").cls("app")
            .onKeyDown([this](const KeyboardEvent& e) { onKey(e); })
            .onFilesDropped([this](const DropEvent& e) { onDrop(e); })
            .child(toolbar(cx))
            .child(std::move(body))
            .child(statusBar());
    }

    Element NotesView::toolbar(BuildContext& cx)
    {
        const std::string cmd = host() != nullptr && host()->commandKeyIsMeta() ? "Cmd+" : "Ctrl+";
        const bool dark = cx.themeIndex() != 1;
        const bool narrow = cx.viewSize().w < 720.0f;

        Element search = textInput(cx, "search", filter_.text, [this](const std::string& s) { setSearch(s); },
                                   { .placeholder = "Search notes", .label = "Search" });
        search.cls("search").relative().pl(30)
            .child(svg(icons_.search).cls("search-icon").absolute().left(9).top(6));

        return div().cls("toolbar")
            .childIf(!narrow, iconButton(icons_.toggleSidebar, "Toggle the sidebar").id("tb-sidebar")
                                  .tooltip("Show or hide the sidebar").onClick([this] { toggleSidebar(); }))
            .child(text("Notes").cls("brand"))
            .child(iconButton(icons_.add, "New note").id("tb-new").tooltip("New note (" + cmd + "N)")
                       .onClick([this] { newNote(); }))
            .child(spacer())
            .child(std::move(search))
            .child(spacer())
            .child(iconButton(icons_.remove, "Delete note").id("tb-delete").tooltip("Delete note (Delete)")
                       .disabled(model_.find(selected_) == nullptr).onClick([this] { requestDelete(); }))
            .child(iconButton(dark ? icons_.sun : icons_.moon, "Switch theme").id("tb-theme")
                       .tooltip(dark ? "Light theme" : "Dark theme").onClick([this] { toggleTheme(); }))
            .child(iconButton(icons_.more, "More").id("tb-more").tooltip("Save, open, export...")
                       .onClick([this] { showMenu(); }));
    }

    Element NotesView::sideItem(std::string_view id, SvgPicture& icon, SvgPicture& iconOn, const std::string& label,
                                int count, bool on, std::function<void()> click)
    {
        return div().id(id).cls("side-item").selected(on).focusable().role(funkgui::A11yRole::button).label(label)
            .onClick(std::move(click))
            .child(svg(on ? iconOn : icon).cls(on ? "side-icon on" : "side-icon"))
            .child(text(label).cls("side-label"))
            .child(text(thousands(static_cast<size_t>(count))).cls("count"));
    }

    Element NotesView::sidebar(BuildContext&, float width)
    {
        const bool all = filter_.tag.empty() && !filter_.pinnedOnly;
        Element inner = div().cls("side-inner");
        inner.child(text("LIBRARY").cls("side-heading"))
            .child(sideItem("side-all", icons_.all, icons_.allOn, "All notes", static_cast<int>(model_.notes().size()),
                            all, [this] { showTag(""); }))
            .child(sideItem("side-pinned", icons_.pinned, icons_.pinnedOn, "Pinned", model_.pinnedCount(),
                            filter_.pinnedOnly, [this] { showPinned(); }))
            .child(text("TAGS").cls("side-heading"));
        visible();                                       // brings tags_ up to date too
        for (const auto& [tag, count] : tags_)
            inner.child(sideItem("tag:" + tag, icons_.tag, icons_.tagOn, tag, count, filter_.tag == tag,
                                 [this, t = tag] { showTag(t); }));
        return div().id("sidebar").cls("sidebar").w(width).child(std::move(inner));
    }

    // ---- the list ----------------------------------------------------------------------------------------------------

    Element NotesView::listPane(BuildContext& cx, bool narrow)
    {
        const std::vector<uint32_t>& rows = visible();
        const std::string heading = filter_.pinnedOnly ? "Pinned" : filter_.tag.empty() ? "All notes" : "#" + filter_.tag;
        Element pane = div().id("list-pane").cls("list-pane");
        if (narrow)
            pane.flex1();
        else
            pane.w(320);
        pane.child(div().cls("list-head").child(text(heading).cls("list-title"))
                       .child(text(thousands(rows.size())).cls("count")));
        if (rows.empty())
            return std::move(pane).child(filter_.text.empty()
                                             ? emptyState("No notes here", "Make one with the + button.", true)
                                             : emptyState("No matches", "Nothing contains that text.", false));
        return std::move(pane).child(
            virtualList(cx, "list", static_cast<int>(rows.size()), 68.0f,
                        [&](int i) { return noteRow(cx, model_.notes()[rows[static_cast<size_t>(i)]]); })
                .cls("list").focusable().role(funkgui::a11yrole::list).label("Notes"));
    }

    Element NotesView::noteRow(BuildContext& cx, const Note& n)
    {
        const uint64_t id = n.id;
        std::vector<funkgui::MenuItem> menu = {
            { .id = 1, .label = "Open in new window" },
            { .id = 2, .label = n.pinned ? "Unpin" : "Pin to top" },
            { .id = 3, .label = "Copy to clipboard" },
            { .separator = true },
            { .id = 4, .label = "Delete..." },
        };
        Element top = div().cls("row-top").child(text(n.title.empty() ? "Untitled" : n.title).cls("row-title"));
        if (n.pinned)
            top.child(svg(icons_.rowPin).cls("row-pin"));
        Element meta = div().cls("row-meta").child(text(std::to_string(wordCount(n.body)) + " words"));
        for (size_t i = 0; i < n.tags.size() && i < 3; ++i)
            meta.child(text("#" + n.tags[i]).cls("row-tag"));

        // The row keyed by the note (virtualList keys the slot around it by index), so a new note's row is new to the
        // View and appear() animates it.
        Element row = div().key(static_cast<int64_t>(id)).cls("row").selected(id == selected_)
            .role(funkgui::A11yRole::listItem).label(n.title)
            .onClick([this, id] { select(id); })
            .onDoubleClick([this, id] { openInWindow(id); })
            .onContextMenu(contextMenu(cx, std::move(menu), [this, id](int choice)
            {
                if (choice == 1)
                    openInWindow(id);
                else if (choice == 2)
                    togglePin(id);
                else if (choice == 3)
                    copyNote(id);
                else if (choice == 4)
                {
                    select(id);
                    requestDelete();
                }
            }))
            .child(std::move(top))
            .child(text(snippet(n.body)).cls("row-snippet"))
            .child(std::move(meta));
        if (id == justCreated_)
            row.appear(0.3f, [](Style& s) { s.opacity(0.0f).translateX(-16.0f); });
        return div().child(std::move(row));
    }

    // ---- the editor --------------------------------------------------------------------------------------------------

    Element NotesView::editor(BuildContext& cx, bool narrow)
    {
        const Note* n = model_.find(selected_);
        if (n == nullptr)
            return div().cls("editor").child(emptyState("No note selected", "Choose one from the list, or start a new one.",
                                                        true));
        const uint64_t id = n->id;
        Element tools = div().cls("editor-tools");
        if (narrow)
            tools.child(iconButton(icons_.back, "Back to the list").id("back").onClick([this] { narrowEditor_ = false; }));
        tools.child(text(n->pinned ? "Pinned" : "").cls("when"))
            .child(iconButton(icons_.pin, n->pinned ? "Unpin" : "Pin").id("ed-pin").cls(n->pinned ? "on" : "")
                       .tooltip(n->pinned ? "Unpin" : "Pin to the top").onClick([this, id] { togglePin(id); }))
            .child(iconButton(icons_.copy, "Copy").id("ed-copy").tooltip("Copy to the clipboard")
                       .onClick([this, id] { copyNote(id); }))
            .child(iconButton(icons_.window, "Open in new window").id("ed-window").tooltip("Open in a new window")
                       .onClick([this, id] { openInWindow(id); }));

        Element head = div().cls("editor-head")
            .child(std::move(tools))
            .child(textInput(cx, titleId(id), n->title,
                             [this, id](const std::string& s) { model_.edit(id, [&](Note& x) { x.title = s; }); },
                             { .placeholder = "Title",
                               .onSubmit = [this](const std::string&) { focus(kBodyId); },
                               .label = "Title" })
                       .cls("note-title"))
            .child(tagsRow(cx, *n));
        if (!n->image.empty())
        {
            const funkgui::media::Picture* p = picture(n->image);
            if (p != nullptr && p->height() > 0)
                head.child(image(*p).cls("attachment").objectFit(ObjectFit::cover).h(160)
                               .w(std::min(480.0f, 160.0f * static_cast<float>(p->width()) / static_cast<float>(p->height()))));
            else
                head.child(text("Picture not found: " + n->image).cls("empty-hint"));
        }

        return div().cls("editor")
            .child(std::move(head))
            .child(noteBody(cx, model_, id, n->body));
    }

    Element NotesView::tagsRow(BuildContext&, const Note& n)
    {
        const uint64_t id = n.id;
        Element row = div().cls("tags");
        for (const std::string& tag : n.tags)
            row.child(badge(tag).cls("tag").child(
                svg(icons_.tagX).cls("tag-x").focusable().role(funkgui::A11yRole::button).label("Remove " + tag)
                    .onClick([this, id, tag]
                    {
                        model_.edit(id, [&](Note& x) { std::erase(x.tags, tag); });
                    })));
        row.child(button(icons_.addTag, "Add tag").id("add-tag").cls("ghost add-tag")
                      .onClick([this]
                      {
                          tagPopover_ = !tagPopover_;
                          newTag_.clear();
                          if (tagPopover_)
                          {
                              invalidate();              // see README.md, "What the library lacks": without it the
                              focus("new-tag");          // focus of an element not built yet is dropped
                          }
                      }));
        return row;
    }

    Element NotesView::emptyState(const char* title, const char* hint, bool offerNew)
    {
        return div().cls("empty")
            .child(svg(icons_.empty).cls("empty-icon"))
            .child(text(title).cls("empty-title"))
            .child(text(hint).cls("empty-hint"))
            .childIf(offerNew, button("New note").id("empty-new").cls("primary").onClick([this] { newNote(); }));
    }

    Element NotesView::statusBar()
    {
        const Note* n = model_.find(selected_);
        std::vector<Element> counts;
        if (n != nullptr)
        {
            counts.push_back(text(thousands(static_cast<size_t>(wordCount(n->body))) + " words"));
            counts.push_back(text(thousands(static_cast<size_t>(charCount(n->body))) + " characters"));
        }
        else
            counts.push_back(text(thousands(model_.notes().size()) + " notes"));
        const std::string file = path_.empty() ? "Not saved to a file"
                                               : std::filesystem::path(path_).filename().string();
        return div().cls("statusbar")
            .children(std::move(counts))
            .child(spacer())
            .child(text(model_.dirty() ? "Edited" : "Saved").cls(model_.dirty() ? "dirty" : ""))
            .child(text(file));
    }

    // ---- what floats above: the tag popover, the dialogs, the toast ----------------------------------------------------

    void NotesView::overlays(BuildContext& cx)
    {
        const Note* n = model_.find(selected_);
        if (tagPopover_ && n != nullptr)
        {
            Element suggestions = div().cls("suggestions");
            int shown = 0;
            for (const auto& [tag, count] : tags_)
                if (!Model::hasTag(*n, tag) && shown++ < 8)
                    suggestions.child(button(tag).cls("sm").onClick([this, t = tag] { addTag(selected_, t); }));
            Element content = div().cls("tag-pop")
                .child(textInput(cx, "new-tag", newTag_, [this](const std::string& s) { newTag_ = s; },
                                 { .placeholder = "New tag",
                                   .onSubmit = [this](const std::string& s) { addTag(selected_, s); },
                                   .label = "New tag" }))
                .child(text(shown > 0 ? "Return adds it; or choose one:" : "Return adds it.").cls("hint"))
                .childIf(shown > 0, std::move(suggestions));
            popover(cx, "add-tag", std::move(content), [this] { tagPopover_ = false; });
        }

        if (const Note* doomed = model_.find(confirmDelete_))
        {
            const std::string what = doomed->title.empty() ? "This untitled note" : "\"" + doomed->title + "\"";
            dialog(cx, "confirm-delete", "Delete this note?",
                   text(what + " will be deleted. This cannot be undone.").lineHeight(1.4f),
                   div().flex().gap(8)
                       .child(button("Cancel").id("delete-cancel").onClick([this] { confirmDelete_ = 0; }))
                       .child(button("Delete").id("delete-ok").cls("danger").onClick([this]
                       {
                           const uint64_t gone = confirmDelete_;
                           confirmDelete_ = 0;
                           const std::vector<uint32_t>& rows = visible();
                           size_t at = 0;                       // select the next note in the list
                           while (at < rows.size() && model_.notes()[rows[at]].id != gone)
                               ++at;
                           model_.remove(gone);
                           const std::vector<uint32_t>& after = visible();
                           selected_ = after.empty() ? 0 : model_.notes()[after[std::min(at, after.size() - 1)]].id;
                           focus("list");
                       })),
                   [this] { confirmDelete_ = 0; });
        }

        if (closing_)
            dialog(cx, "confirm-close", "Save changes before closing?",
                   text("Your notes have changes that are not saved to a file.").lineHeight(1.4f),
                   div().flex().gap(8).wFull()
                       .child(button("Don't save").id("close-discard").cls("ghost").onClick([this]
                       {
                           closing_ = false;
                           if (shell_ != nullptr)
                               shell_->quit();
                       }))
                       .child(spacer())
                       .child(button("Cancel").id("close-cancel").onClick([this] { closing_ = false; }))
                       .child(button("Save").id("close-save").cls("primary").onClick([this]
                       {
                           closing_ = false;
                           save([this] { if (shell_ != nullptr) shell_->quit(); });
                       })),
                   [this] { closing_ = false; });

        if (!toast_.empty())
        {
            OverlayOptions o;
            cx.overlay(div().id("toast").cls("toast").right(16).bottom(40)
                           .appear(0.2f, [](Style& s) { s.opacity(0.0f).translateY(8.0f); })
                           .child(text(toast_))
                           .childIf(exportDone_ >= 0.0f, progress(exportDone_)),
                       o);
        }
    }
}

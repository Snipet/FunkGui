// NotesCommands.cpp: what Notes does. Every command reads or changes the Model (or the View's own UI state: the
// selection, the search, which dialog is open), and the next build() shows the result. Nothing here draws.
//
// What to look at:
// - The constructor: the sheet and the tokens (Theme.h), and model_.observe([this] { invalidate(); }), the one line
//   that keeps every window in step with the model.
// - update(dt), called every tick before a rebuild: it follows the theme (new tokens when the host's theme changed)
//   and puts the unsaved state into the window's title through the Shell.
// - onKey(): the shortcuts, on the root element. Keys reach the focused element first and bubble up to the root, so a
//   text field keeps its own keys and the root sees what it left alone. The command key is Cmd on a Mac and Ctrl
//   elsewhere: HostServices::commandKeyIsMeta().
// - Files: HostServices::chooseFiles opens the system's dialogs (save, open, export); the reading and writing is the
//   Model's (plain std::FILE). onDrop() imports a dropped text file as a note and attaches a dropped picture.
// - The export: the Shell runs it on a worker thread, which hands progress back on the UI thread
//   (exportProgress/exportFinished); the toast shows it and goes away by itself after a timer (Shell::after).

#include "NotesView.h"

#include <funkgui/prefs/UiPreferences.h>

#include <algorithm>
#include <filesystem>

namespace notes
{
    NotesView::NotesView(Model& model, uint16_t font, Shell* shell)
        : View(ViewOptions{ 1120, 720, 420, 360, true, 1.0f }), model_(model), shell_(shell), font_(font)
    {
        fillSheet(styleSheet());
        styleSheet().setTokens(palette(true, font_));
        observer_ = model_.observe([this] { invalidate(); });   // another window's edit shows here too
        const std::vector<uint32_t>& rows = visible();
        selected_ = rows.empty() ? 0 : model_.notes()[rows.front()].id;
    }

    NotesView::~NotesView() { model_.unobserve(observer_); }

    void NotesView::onAttach() { update(0.0f); }

    void NotesView::update(float)
    {
        const int theme = host() != nullptr ? host()->themeIndex() : 0;
        if (theme != appliedTheme_)
        {
            appliedTheme_ = theme;
            styleSheet().setTokens(palette(theme != 1, font_));    // 1 is the light theme (Theme::paper)
        }
        const std::string title = windowTitle();
        if (title != appliedTitle_ && shell_ != nullptr)
        {
            appliedTitle_ = title;
            shell_->setWindowTitle(title);
        }
    }

    std::string NotesView::windowTitle() const
    {
        const std::string name = path_.empty() ? "Untitled" : std::filesystem::path(path_).filename().string();
        return (model_.dirty() ? "\xE2\x80\xA2 " : "") + name + " \xE2\x80\x94 Notes";   // "• name — Notes"
    }

    // ---- the list's contents -------------------------------------------------------------------------------------------

    const std::vector<uint32_t>& NotesView::visible()
    {
        const bool same = visibleFilter_.text == filter_.text && visibleFilter_.tag == filter_.tag
                       && visibleFilter_.pinnedOnly == filter_.pinnedOnly;
        if (!same || visibleRevision_ != model_.revision())
        {
            visible_ = model_.query(filter_);
            tags_ = model_.tags();
            visibleFilter_ = filter_;
            visibleRevision_ = model_.revision();
        }
        return visible_;
    }

    int NotesView::visibleCount() { return static_cast<int>(visible().size()); }

    // The commands may be called from outside a handler (main.cpp, a menu's callback, a test), so each asks for the
    // rebuild itself; inside a handler that is free (the View rebuilds once after the event anyway).
    void NotesView::setSearch(std::string text)
    {
        invalidate();
        filter_.text = std::move(text);
        const std::vector<uint32_t>& rows = visible();          // keep the selection when it still matches
        if (std::none_of(rows.begin(), rows.end(), [&](uint32_t i) { return model_.notes()[i].id == selected_; }))
            selected_ = rows.empty() ? 0 : model_.notes()[rows.front()].id;
        scrollTo("list", 0.0f, 0.0f);
    }

    void NotesView::showTag(std::string tag)
    {
        filter_.tag = std::move(tag);
        filter_.pinnedOnly = false;
        setSearch(filter_.text);
    }

    void NotesView::showPinned()
    {
        filter_.tag.clear();
        filter_.pinnedOnly = true;
        setSearch(filter_.text);
    }

    void NotesView::select(uint64_t id)
    {
        invalidate();
        if (id != selected_)
            justCreated_ = 0;                                    // a row fades in once, when its note is new
        selected_ = id;
        tagPopover_ = false;
        narrowEditor_ = true;
    }

    void NotesView::moveSelection(int delta)
    {
        const std::vector<uint32_t>& rows = visible();
        if (rows.empty())
            return;
        invalidate();
        int at = -1;
        for (size_t i = 0; i < rows.size() && at < 0; ++i)
            if (model_.notes()[rows[i]].id == selected_)
                at = static_cast<int>(i);
        const int next = std::clamp(at < 0 ? 0 : at + delta, 0, static_cast<int>(rows.size()) - 1);
        selected_ = model_.notes()[rows[static_cast<size_t>(next)]].id;
        const float rowH = 68.0f, top = static_cast<float>(next) * rowH;     // keep it in view
        const float off = scrollOffset("list").y, h = bounds("list").h;
        if (top < off)
            scrollTo("list", 0.0f, top);
        else if (h > 0.0f && top + rowH > off + h)
            scrollTo("list", 0.0f, top + rowH - h);
    }

    // ---- notes ---------------------------------------------------------------------------------------------------------

    void NotesView::newNote()
    {
        Note n;
        if (!filter_.tag.empty())                                // a note made under a tag carries it
            n.tags.push_back(filter_.tag);
        n.pinned = filter_.pinnedOnly;
        filter_.text.clear();
        const uint64_t id = model_.add(std::move(n));
        select(id);
        justCreated_ = id;
        scrollTo("list", 0.0f, 0.0f);
        focus(titleId(id));                                      // applied once the field exists (the next build)
    }

    void NotesView::requestDelete()
    {
        if (model_.find(selected_) != nullptr)
            confirmDelete_ = selected_;
        invalidate();
    }

    void NotesView::togglePin(uint64_t id) { model_.edit(id, [](Note& n) { n.pinned = !n.pinned; }); }

    void NotesView::copyNote(uint64_t id)
    {
        const Note* n = model_.find(id);
        if (n != nullptr && host() != nullptr && host()->copyText(n->title + "\n\n" + n->body))
            showToast("Copied to the clipboard");
    }

    void NotesView::openInWindow(uint64_t id)
    {
        if (shell_ != nullptr && model_.find(id) != nullptr)
            shell_->openNoteWindow(id);
    }

    void NotesView::addTag(uint64_t id, const std::string& typed)
    {
        const std::vector<std::string> tags = Model::splitTags(typed);   // trimmed; "a, b" adds two
        model_.edit(id, [&](Note& n)
        {
            for (const std::string& t : tags)
                if (!Model::hasTag(n, t))
                    n.tags.push_back(t);
        });
        newTag_.clear();
        tagPopover_ = false;
    }

    void NotesView::toggleSidebar()
    {
        sidebarOpen_ = !sidebarOpen_;
        invalidate();
    }

    void NotesView::toggleTheme()
    {
        const int now = host() != nullptr ? host()->themeIndex() : 0;
        funkgui::UiPreferences::get().setTheme(now == 1 ? 0 : 1);   // every window that follows the preference changes
    }

    void NotesView::generate(int count)
    {
        model_.generate(count);
        showToast("Added " + thousands(static_cast<size_t>(count)) + " notes");
    }

    // ---- the toast ---------------------------------------------------------------------------------------------------

    void NotesView::showToast(std::string text, double seconds)
    {
        toast_ = std::move(text);
        const uint64_t serial = ++toastSerial_;
        if (shell_ != nullptr)
            shell_->after(seconds, [this, serial]
            {
                if (serial == toastSerial_ && exportDone_ < 0.0f)   // not replaced since, and no export running
                {
                    toast_.clear();
                    invalidate();
                }
            });
    }

    void NotesView::exportProgress(float done01)
    {
        exportDone_ = done01;
        toast_ = "Exporting... " + std::to_string(static_cast<int>(done01 * 100.0f + 0.5f)) + "%";
        invalidate();
    }

    void NotesView::exportFinished(bool ok, const std::string& message)
    {
        exportDone_ = -1.0f;
        showToast(ok ? message : "Export failed: " + message, 3.0);
        invalidate();
    }

    // ---- files ---------------------------------------------------------------------------------------------------------

    void NotesView::save(std::function<void()> then)
    {
        if (path_.empty())
            return saveAs(std::move(then));
        if (!model_.save(path_))
            return showToast("Could not write " + path_);
        showToast("Saved " + std::filesystem::path(path_).filename().string());
        if (then)
            then();
    }

    void NotesView::saveAs(std::function<void()> then)
    {
        if (host() == nullptr)
            return;
        host()->chooseFiles({ funkgui::FileRequest::Mode::save, "Save notes", "*.txt", "Notes.txt" },
                            [this, then](const std::vector<std::string>& paths)
                            {
                                if (paths.empty())
                                    return;                      // cancelled: nothing saved, nothing closes
                                path_ = paths.front();
                                save(then);
                            });
    }

    void NotesView::open()
    {
        if (host() == nullptr)
            return;
        host()->chooseFiles({ funkgui::FileRequest::Mode::open, "Open notes", "*.txt;*.md", "" },
                            [this](const std::vector<std::string>& paths)
                            {
                                if (paths.empty())
                                    return;
                                if (!model_.load(paths.front()))
                                    return showToast("Could not read " + paths.front());
                                path_ = paths.front();
                                filter_ = {};
                                const std::vector<uint32_t>& rows = visible();
                                selected_ = rows.empty() ? 0 : model_.notes()[rows.front()].id;
                                showToast("Opened " + std::filesystem::path(path_).filename().string());
                            });
    }

    void NotesView::exportNotes()
    {
        if (host() == nullptr)
            return;
        host()->chooseFiles({ funkgui::FileRequest::Mode::save, "Export as Markdown", "*.md", "Notes.md" },
                            [this](const std::vector<std::string>& paths)
                            {
                                if (paths.empty() || shell_ == nullptr)
                                    return;
                                exportProgress(0.0f);
                                shell_->exportMarkdown(model_.notes(), paths.front());   // a copy for the worker
                            });
    }

    void NotesView::importFile(const std::string& path)
    {
        std::string text;
        if (!Model::readFile(path, text))
            return showToast("Could not read " + path);
        Note n;
        const size_t eol = text.find('\n');
        std::string first = text.substr(0, eol);
        first.erase(0, first.find_first_not_of("# "));          // a Markdown heading's hashes
        n.title = first.empty() ? std::filesystem::path(path).stem().string() : first;
        n.body = eol == std::string::npos ? "" : text.substr(eol + 1);
        n.body.erase(0, n.body.find_first_not_of('\n'));
        const uint64_t id = model_.add(std::move(n));
        select(id);
        justCreated_ = id;
        showToast("Imported " + std::filesystem::path(path).filename().string());
    }

    const funkgui::media::Picture* NotesView::picture(const std::string& path)
    {
        auto it = pictures_.find(path);
        if (it == pictures_.end())
            it = pictures_.emplace(path, funkgui::media::Picture::fromFile(path.c_str())).first;
        return it->second ? &it->second : nullptr;
    }

    void NotesView::attachImage(const std::string& path)
    {
        pictures_.erase(path);                                   // read it again: the file may have changed
        if (picture(path) == nullptr)
            return showToast("Not a picture this can read: " + std::filesystem::path(path).filename().string());
        if (model_.find(selected_) == nullptr)
            select(model_.add({ 0, std::filesystem::path(path).stem().string(), "", {}, {}, false, 0 }));
        model_.edit(selected_, [&](Note& n) { n.image = path; });
    }

    void NotesView::onDrop(const DropEvent& e)
    {
        for (const std::string& p : e.paths)
        {
            std::string ext = std::filesystem::path(p).extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; });
            if (ext == ".txt" || ext == ".md")
                importFile(p);
            else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".gif" || ext == ".bmp")
                attachImage(p);
            else
                showToast("Drop a .txt or .md file, or a picture");
        }
    }

    // ---- menus and keys ----------------------------------------------------------------------------------------------

    bool NotesView::command(const funkgui::Mods& m) const
    {
        const bool meta = host() != nullptr && host()->commandKeyIsMeta();
        return m.cmd || (!meta && m.ctrl);                       // desktop hosts set cmd for Ctrl off the Mac
    }

    void NotesView::showMenu()
    {
        if (host() == nullptr)
            return;
        const std::string cmd = host()->commandKeyIsMeta() ? "Cmd+" : "Ctrl+";
        const bool has = model_.find(selected_) != nullptr;
        funkgui::MenuRequest m;
        m.items = { { .id = 1, .label = "New note", .shortcut = cmd + "N" },
                    { .id = 2, .label = "Open...", .shortcut = cmd + "O" },
                    { .id = 3, .label = "Save", .shortcut = cmd + "S" },
                    { .id = 4, .label = "Save as..." },
                    { .separator = true },
                    { .id = 5, .label = "Export as Markdown...", .shortcut = cmd + "E" },
                    { .id = 6, .label = "Generate 10,000 notes" },
                    { .separator = true },
                    { .id = 7, .label = "Open note in new window", .enabled = has },
                    { .id = 8, .label = "Copy note", .enabled = has },
                    { .id = 9, .label = "Show sidebar", .checked = sidebarOpen_ } };
        m.anchor = bounds("tb-more");
        m.theme = funkgui::Theme::byIndex(host()->themeIndex());
        host()->showMenu(m, [this](int id)
        {
            switch (id)
            {
                case 1: newNote(); break;
                case 2: open(); break;
                case 3: save(); break;
                case 4: saveAs(); break;
                case 5: exportNotes(); break;
                case 6: generate(10000); break;
                case 7: openInWindow(selected_); break;
                case 8: copyNote(selected_); break;
                case 9: toggleSidebar(); break;
                default: break;
            }
            invalidate();                                        // a menu's callback is not an element handler
        });
    }

    void NotesView::onKey(const KeyboardEvent& e)
    {
        const std::string_view f = focusedId();
        const bool typing = f.starts_with("title/") || f.starts_with("body/") || f == "new-tag";
        bool used = true;
        if (command(e.mods) && e.key == Key::character)
        {
            const char32_t c = e.ch >= U'A' && e.ch <= U'Z' ? e.ch + 32 : e.ch;
            if (c == U'n')
                newNote();
            else if (c == U'f')
                focus("search");
            else if (c == U's')
                e.mods.shift ? saveAs() : save();
            else if (c == U'o')
                open();
            else if (c == U'e')
                exportNotes();
            else
                used = false;
        }
        else if (e.key == Key::escape && f == "search" && !filter_.text.empty())
            setSearch("");
        else if (e.key == Key::escape && narrowEditor_ && viewSize().w < 720.0f)
            narrowEditor_ = false;                               // the narrow layout: back to the list
        else if (e.key == Key::escape && !f.empty() && f != "list")
            focus("list");
        else if ((e.key == Key::up || e.key == Key::down) && !typing)
            moveSelection(e.key == Key::up ? -1 : 1);
        else if ((e.key == Key::del || e.key == Key::backspace) && (f == "list" || f.empty()))
            requestDelete();
        else if (e.key == Key::enter && f == "list" && model_.find(selected_) != nullptr)
            focus(bodyId(selected_));
        else
            used = false;
        if (used)
        {
            e.preventDefault();
            e.stopPropagation();
        }
    }

    bool NotesView::requestClose()
    {
        if (!model_.dirty())
            return true;
        closing_ = true;                                         // the dialog asks; its buttons decide
        invalidate();
        return false;
    }
}

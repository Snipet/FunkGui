#pragma once

// NotesView.h: the Notes application's two Views. NotesView is the main window (toolbar, sidebar, list, editor,
// status bar); NoteWindowView shows one note in a window of its own. Both read the same Model and change it; neither
// keeps a copy of a note.
//
// What to look at:
// - Shell: what the Views need from the application around them (a window title, more windows, timers, a worker
//   thread, quitting). main.cpp implements it over funkgui::desktop::App; the test (fg.examples) implements it with a
//   stub, so a View is made and driven without any window. Menus, file dialogs and the clipboard are not here: those
//   are HostServices (host()), which every host serves, HeadlessHost included.
// - The public commands (newNote, requestDelete, save, ...): what the toolbar, the menu, the keys and the tests call.
//   Each changes the Model or the View's own UI state; the View rebuilds afterwards (any handler that ran rebuilds it,
//   and the model's observer calls invalidate() for changes made elsewhere).
// - The private build functions, one per part of the window (toolbar, sidebar, noteRow, editor, ...), in
//   NotesView.cpp: small functions that return Elements, the whole of the UI code.

#include "Model.h"
#include "Theme.h"

#include <funkgui/media/Picture.h>
#include <funkgui/ui/Ui.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace notes
{
    using namespace funkgui::ui;
    using funkgui::media::SvgPicture;

    // "12,345"
    inline std::string thousands(size_t n)
    {
        std::string s = std::to_string(n);
        for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
            s.insert(static_cast<size_t>(i), ",");
        return s;
    }

    // The note's body, in both Views: the prose text area (ui/TextArea.h), one element (kBodyId) whose documentKey is the
    // note's id, so each note keeps its own caret, scroll and undo history in it; styled by Theme.h's
    // `textarea.note-body`.
    inline constexpr std::string_view kBodyId = "body";
    Element noteBody(BuildContext& cx, Model& model, uint64_t id, const std::string& body);

    // What the Views ask of the application (a stub in the test: every call may do nothing).
    class Shell
    {
    public:
        virtual ~Shell() = default;
        virtual void setWindowTitle(const std::string& /*title*/) {}
        virtual void openNoteWindow(uint64_t /*noteId*/) {}
        // Writes the notes as Markdown to `path` on a worker thread; reports back on the UI thread through
        // NotesView::exportProgress and exportFinished.
        virtual void exportMarkdown(std::vector<Note> /*notes*/, std::string /*path*/) {}
        virtual void after(double /*seconds*/, std::function<void()> /*fn*/) {}   // on the UI thread
        virtual void quit() {}                       // close every window: the user said so
    };

    class NotesView : public View
    {
    public:
        // `font`: the face the UI is set in (Theme.h loadInter; 0 is the bundled face).
        NotesView(Model& model, uint16_t font, Shell* shell = nullptr);
        ~NotesView() override;

        // ---- commands --------------------------------------------------------------------------------------------
        void newNote();
        void select(uint64_t id);
        void requestDelete();                        // asks first (a dialog)
        void togglePin(uint64_t id);
        void copyNote(uint64_t id);
        void openInWindow(uint64_t id);
        void setSearch(std::string text);
        void showTag(std::string tag);               // "" for all notes
        void showPinned();
        void moveSelection(int delta);               // the arrows in the list
        void toggleSidebar();
        void toggleTheme();                          // the machine-wide theme preference (every window follows)
        void save(std::function<void()> then = {});  // to the current file, else asks where
        void saveAs(std::function<void()> then = {});
        void open();
        void exportNotes();
        void generate(int count);
        void importFile(const std::string& path);    // a .txt or .md file becomes a note
        void attachImage(const std::string& path);   // to the selected note (else a new one)
        void showMenu();                             // the toolbar's "..." menu

        // The window's close button (Window::onCloseRequested): true closes; false while it asks about changes.
        bool requestClose();

        // From the export worker, on the UI thread (Shell::exportMarkdown).
        void exportProgress(float done01);
        void exportFinished(bool ok, const std::string& message);

        // ---- read back (tests) -------------------------------------------------------------------------------------
        uint64_t selected() const noexcept { return selected_; }
        const std::string& search() const noexcept { return filter_.text; }
        const std::string& filePath() const noexcept { return path_; }
        const std::string& toast() const noexcept { return toast_; }
        std::string windowTitle() const;
        bool asking() const noexcept { return confirmDelete_ != 0 || closing_; }
        int visibleCount();
        static std::string titleId(uint64_t id) { return "title/" + std::to_string(id); }

    private:
        Element build(BuildContext& cx) override;
        void    update(float dt) override;
        void    onAttach() override;

        Element toolbar(BuildContext& cx);
        Element sidebar(BuildContext& cx, float width);
        Element sideItem(std::string_view id, SvgPicture& icon, SvgPicture& iconOn, const std::string& label, int count,
                         bool on, std::function<void()> click);
        Element listPane(BuildContext& cx, bool narrow);
        Element noteRow(BuildContext& cx, const Note& n);
        Element editor(BuildContext& cx, bool narrow);
        Element tagsRow(BuildContext& cx, const Note& n);
        Element emptyState(const char* title, const char* hint, bool offerNew);
        Element statusBar();
        void    overlays(BuildContext& cx);
        void    onKey(const KeyboardEvent& e);
        void    onDrop(const DropEvent& e);
        void    addTag(uint64_t id, const std::string& tag);
        void    showToast(std::string text, double seconds = 2.5);
        const std::vector<uint32_t>& visible();
        const funkgui::media::Picture* picture(const std::string& path);
        bool    command(const funkgui::Mods& m) const;

        Model& model_;
        Shell* shell_;
        uint16_t font_;
        Icons icons_;
        int observer_ = 0;

        Filter filter_;
        std::vector<uint32_t> visible_;              // model_.query(filter_), kept while neither changes
        std::vector<std::pair<std::string, int>> tags_;   // model_.tags(), likewise
        uint64_t visibleRevision_ = ~0ull;
        Filter visibleFilter_;

        uint64_t selected_ = 0, justCreated_ = 0, confirmDelete_ = 0, toastSerial_ = 0;
        bool sidebarOpen_ = true, closing_ = false, tagPopover_ = false, narrowEditor_ = false;
        std::string path_, newTag_, toast_, appliedTitle_;
        float exportDone_ = -1.0f;                   // 0..1 while an export runs
        int appliedTheme_ = -1;
        std::function<void()> afterSave_;
        std::map<std::string, funkgui::media::Picture> pictures_;   // by path; an empty one: could not be read
    };

    // One note in a window of its own: an edit here shows in the main window at once, and the other way round.
    class NoteWindowView final : public View
    {
    public:
        NoteWindowView(Model& model, uint64_t noteId, uint16_t font);
        ~NoteWindowView() override;

    private:
        Element build(BuildContext& cx) override;
        void    update(float dt) override;
        void    onAttach() override;

        Model& model_;
        uint64_t id_;
        uint16_t font_;
        int observer_ = 0, appliedTheme_ = -1;
    };
}

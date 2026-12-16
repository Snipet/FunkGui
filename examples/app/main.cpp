// main.cpp: the Notes application's main(): everything that needs a real desktop. It makes the Model, opens the main
// window over NotesView, and implements the Views' Shell over funkgui::desktop::App: the window title, more windows
// over the same Model, timers, quitting, and the export's worker thread. Autosave runs on a timer.
//
// What to look at:
// - The order of the objects in main(): the Model first (every View refers to it, the App's own windows too), then
//   the App, the Shell and the main View. They are destroyed the other way round, so nothing outlives what it uses.
// - DesktopShell::openNoteWindow: App::open with a Panel the App owns (std::unique_ptr), one window per note.
// - DesktopShell::exportMarkdown: a std::thread does the work on a copy of the notes and talks to the UI only through
//   App::post(), which runs the function on the main thread at the next turn. The View is never touched from the
//   worker.
// - Window::onCloseRequested: the close button asks the View, which may say "not yet" and show its dialog.

#include "NotesView.h"

#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <funkgui/core/Env.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>

namespace notes
{
    class DesktopShell final : public Shell
    {
    public:
        DesktopShell(examples::App& app, Model& model, uint16_t font) : app_(app), model_(model), font_(font)
        {
            // A note's window is named after its note, and follows a new title typed in either window: through the
            // window's HostServices::setWindowTitle, the call a Panel makes for itself through host().
            observer_ = model_.observe([this] { retitleNoteWindows(); });
        }
        ~DesktopShell() override
        {
            model_.unobserve(observer_);
            if (worker_.joinable())
                worker_.join();                          // before the App it posts to goes
        }

        void setMain(NotesView* view, funkgui::desktop::Window* window)
        {
            view_ = view;
            main_ = window;
        }

        void setWindowTitle(const std::string& title) override
        {
            if (main_ != nullptr)
                main_->setTitle(title);
        }

        void openNoteWindow(uint64_t id) override
        {
            const auto open = app_.windows();
            const auto it = windows_.find(id);
            if (it != windows_.end() && std::find(open.begin(), open.end(), it->second) != open.end())
                return it->second->raise();              // already open: bring it forward
            windows_[id] = app_.open(std::make_unique<NoteWindowView>(model_, id, font_),
                                     { .title = noteTitle(model_.find(id)),
                                       .width = 520,
                                       .height = 600 });
        }

        void exportMarkdown(std::vector<Note> notes, std::string path) override
        {
            if (busy_)
                return view_->exportFinished(false, "an export is already running");
            if (worker_.joinable())
                worker_.join();                          // the last one has finished: it cleared busy_
            busy_ = true;
            worker_ = std::thread([this, notes = std::move(notes), path = std::move(path)]
            {
                std::string md;
                const size_t n = notes.size(), step = std::max<size_t>(1, n / 20);
                for (size_t i = 0; i < n; ++i)
                {
                    const Note& note = notes[i];
                    md += "# " + (note.title.empty() ? std::string("Untitled") : note.title) + "\n\n";
                    for (size_t t = 0; t < note.tags.size(); ++t)
                        md += (t == 0 ? "Tags: #" : ", #") + note.tags[t] + (t + 1 == note.tags.size() ? "\n\n" : "");
                    md += note.body + "\n\n";
                    if ((i + 1) % step == 0 || i + 1 == n)
                    {
                        const float done = static_cast<float>(i + 1) / static_cast<float>(n);
                        app_.post([this, done] { view_->exportProgress(done); });
                        // A pause per step so the progress can be seen on a fast machine; real work needs none.
                        std::this_thread::sleep_for(std::chrono::milliseconds(40));
                    }
                }
                const bool ok = Model::writeFile(path, md);
                app_.post([this, ok, n, path]
                {
                    busy_ = false;
                    view_->exportFinished(ok, ok ? "Exported " + std::to_string(n) + " notes to "
                                                       + std::filesystem::path(path).filename().string()
                                                 : "could not write " + path);
                });
            });
        }

        void after(double seconds, std::function<void()> fn) override { app_.after(seconds, std::move(fn)); }
        void quit() override { app_.quit(); }

    private:
        static std::string noteTitle(const Note* n) { return n == nullptr || n->title.empty() ? "Untitled" : n->title; }

        void retitleNoteWindows()
        {
            const auto open = app_.windows();
            for (const auto& [id, window] : windows_)
                if (std::find(open.begin(), open.end(), window) != open.end())
                {
                    funkgui::HostServices& services = *window;
                    if (const std::string title = noteTitle(model_.find(id)); title != window->title())
                        services.setWindowTitle(title);
                }
        }

        examples::App& app_;
        Model& model_;
        uint16_t font_;
        NotesView* view_ = nullptr;
        funkgui::desktop::Window* main_ = nullptr;
        std::map<uint64_t, funkgui::desktop::Window*> windows_;   // a note's window, while it is open
        std::thread worker_;
        std::atomic<bool> busy_{ false };
        int observer_ = 0;
    };

    // Where the session is kept between runs: beside the preferences, in the folder App::preferencesPath() names
    // (FUNKGUI_PREFS_DIR when set, the tests' sandbox; else the system's folder for an application's settings). The
    // system's temporary folder only when that is unknown.
    std::filesystem::path autosavePath()
    {
        const std::string dir = funkgui::desktop::App::preferencesPath();   // UTF-8, ends with a separator
        if (!dir.empty())
            return std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "notes-autosave.txt";
        std::error_code ec;
        return std::filesystem::temp_directory_path(ec) / "FunkGuiNotes" / "notes-autosave.txt";
    }
}

int main(int argc, char** argv)
{
    using namespace notes;
    Model model;                                     // first: every window refers to it
    examples::App app(argc, argv);                   // in your application: funkgui::desktop::App app;

    // FUNKGUI_NOTES_DEMO (for the README's pictures): "10k" adds 10,000 notes, "dialog" opens the delete dialog.
    const char* demoEnv = funkgui::env("NOTES_DEMO");
    const std::string demo = demoEnv != nullptr ? demoEnv : "";
    const std::filesystem::path autosave = autosavePath();
    std::string session;
    if (demo.empty() && Model::readFile(autosave.string(), session) && !session.empty())
        model.parse(session);
    else
        addSampleNotes(model);
    if (demo.find("10k") != std::string::npos)
    {
        model.generate(10000);
        model.markSaved();
    }

    const uint16_t font = loadInter(examples::besideExecutable("assets/app/Inter-Regular-Latin.ttf"));
    DesktopShell shell(app, model, font);
    NotesView view(model, font, &shell);
    funkgui::desktop::Window* window = app.open(view, { .title = view.windowTitle(),
                                                        .width = 1120,
                                                        .height = 720,
                                                        .minWidth = 420,
                                                        .minHeight = 360 });
    if (window == nullptr)
    {
        std::fprintf(stderr, "notes: %s\n", app.lastError().c_str());
        return 1;
    }
    shell.setMain(&view, window);
    if (demo.find("dialog") != std::string::npos)
        view.requestDelete();

    // The close button (and the system's quit) asks the View first; the last window's close ends the program.
    window->onCloseRequested = [&]
    {
        if (!view.requestClose())
            return false;
        app.quit();
        return true;
    };

    // Autosave: every 5 seconds, when anything changed (serialising 10,000 notes takes a few milliseconds).
    uint64_t saved = model.revision();
    const auto autosaveNow = [&]
    {
        if (!demo.empty() || model.revision() == saved)
            return;
        std::error_code ec;
        std::filesystem::create_directories(autosave.parent_path(), ec);
        if (Model::writeFile(autosave.string(), model.serialise()))
            saved = model.revision();
    };
    app.every(5.0, autosaveNow);

    const int code = app.run();
    autosaveNow();
    return code;
}

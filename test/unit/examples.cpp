// FUNKGUI_TEST name=fg.examples timeout=600 gpu=0
//
// fg.examples (v0.29.0): every example's Panel (examples/<name>/<name>.cpp, compiled here with
// FUNKGUI_EXAMPLES_NO_MAIN, so without its main() and with no desktop, SDL or GPU code) run headless through
// HeadlessHost. Plain C++: every configuration (nojuce, desktop, the JUCE presets, wasm32 under node). Spec rows only.
// For each example, in both themes at dpi 1 and 2, a fresh Panel and host:
//   <name>.t<theme>.dpi<d>.settled      a still Panel settles within 600 frames (an animated one ticks 120 frames)
//   <name>.t<theme>.dpi<d>.glyphs       no missing glyph in the frame (every text is in the atlas)
//   <name>.t<theme>.dpi<d>.images       no image draw of an id the registry does not hold (every picture loaded)
//   <name>.t<theme>.dpi<d>.not_blank    the frame rasterised by SoftRaster has more than one colour
// and once (theme 0, dpi 2) after input: a resize when the Panel is resizable (<name>.resize.*), clicks on a grid
// of points, a pointer drag, the wheel, keys (Tab, characters, Space, Return, Escape, F5) and a dropped file
// (<name>.input.*: the frame drawn afterwards still has no missing glyph or image and is not blank). The images
// example also takes a dropped picture and refuses a missing one (images.drop.*), and its assets are found in
// examples/images/assets beside this source (its own path, __FILE__) (the animation example's GIF too); the fonts,
// controls, markdown and animation examples' faces likewise in fonts/.
// The ui examples (controls, markdown, animation, flexbox, the Notes view) rebuild with no deep copy
// (<name>.deep_copies_per_build). Each example's frame at rest, theme 0, dpi 1, is written to examples-<name>.png in
// the sandbox: the pictures in examples/pictures/.
// The Notes application (examples/app, several files) is also driven through a whole session on an in-memory model
// with a stub Shell (app.*): create, type, the body's per-note caret and undo (one textArea with a documentKey), tag,
// search, the arrows, delete through its dialog, a row's context menu, save/open through the scripted file dialogs,
// drops, copy, export, two Views over one model (the title and the body), the close veto, the sliding sidebar, the
// narrow layout, 10,000 notes (its rebuild time is a note) and nothing built or drawn while idle;
// it writes examples-app-{dialog,window,narrow,narrow-editor,10k,light}.png.

#define FUNKGUI_EXAMPLES_NO_MAIN
#include "../../examples/canvas/canvas.cpp"
#include "../../examples/custom_shader/custom_shader.cpp"
#include "../../examples/fonts/fonts.cpp"
#include "../../examples/gradients/gradients.cpp"
#include "../../examples/hello_window/hello_window.cpp"
#include "../../examples/images/images.cpp"
#include "../../examples/plugin_widgets/plugin_widgets.cpp"
#include "../../examples/windows/windows.cpp"
#include "../../examples/styling/styling.cpp"
#include "../../examples/flexbox/flexbox.cpp"
#include "../../examples/stylesheet/stylesheet.cpp"
#include "../../examples/app/NotesView.cpp"
#include "../../examples/app/NotesCommands.cpp"
#include "../../examples/app/NoteWindow.cpp"
#include "../../examples/controls/controls.cpp"
#include "../../examples/markdown/markdown.cpp"
#include "../../examples/animation/animation.cpp"

#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace T = funkgui::test;

namespace
{
    // The repository's examples/ folder, from this file's own path.
    std::filesystem::path examplesDir()
    {
        return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "examples";
    }

    // The Notes application (examples/app) on an in-memory model, with a Shell that opens no window: it records what
    // the View asks for, runs the export at once and keeps the timers until runTimers().
    struct NotesShell final : notes::Shell
    {
        notes::NotesView* view = nullptr;
        std::string title;
        std::vector<uint64_t> windows;
        std::vector<std::function<void()>> timers;
        size_t exported = 0;
        int quits = 0;

        void setWindowTitle(const std::string& t) override { title = t; }
        void openNoteWindow(uint64_t id) override { windows.push_back(id); }
        void exportMarkdown(std::vector<notes::Note> n, std::string) override
        {
            exported = n.size();
            view->exportProgress(0.5f);
            view->exportFinished(true, "Exported " + std::to_string(n.size()) + " notes");
        }
        void after(double, std::function<void()> fn) override { timers.push_back(std::move(fn)); }
        void quit() override { ++quits; }
        void runTimers()
        {
            const auto due = std::move(timers);
            timers.clear();
            for (const auto& f : due)
                f();
        }
    };
    struct NotesState
    {
        notes::Model model;
        NotesShell shell;
        NotesState() { notes::addSampleNotes(model); }
    };
    // The state first (a base made before the View, destroyed after it), then the View over it.
    class NotesApp final : public NotesState, public notes::NotesView
    {
    public:
        explicit NotesApp(uint16_t font) : NotesState(), notes::NotesView(model, font, &shell) { shell.view = this; }
    };

    struct Example
    {
        const char* name;
        std::function<std::unique_ptr<funkgui::Panel>()> make;
        bool animated;                                     // never settles: ticked a fixed number of frames instead
    };

    std::vector<Example> examples()
    {
        const std::filesystem::path images = examplesDir() / "images" / "assets";
        const std::filesystem::path fonts = examplesDir().parent_path() / "fonts";     // the repository's fonts/
        return {
            { "hello_window", [] { return std::make_unique<HelloPanel>(); }, false },
            { "canvas", [] { return std::make_unique<CanvasTour>(); }, true },
            { "gradients", [] { return std::make_unique<GradientsPanel>(); }, true },
            { "images", [images] { return std::make_unique<ImagesPanel>(images); }, true },
            { "windows", [] { return std::make_unique<WindowsPanel>(); }, false },
            { "plugin_widgets", [] { return std::make_unique<WidgetsPanel>(); }, false },
            { "custom_shader", [] { return std::make_unique<ShaderPanel>(); }, true },
            { "styling", [] { return std::make_unique<StylingView>(); }, false },
            { "flexbox", [] { return std::make_unique<FlexboxView>(); }, false },
            { "stylesheet", [] { return std::make_unique<StylesheetView>(); }, false },
            { "fonts",
              [fonts] {
                  return std::make_unique<FontsPanel>(fonts / "Inter" / "Inter-Regular-Latin.ttf",
                                                      fonts / "upstream" / "JetBrainsMono-Regular.ttf");
              },
              true },
            { "app",
              [fonts] { return std::make_unique<NotesApp>(notes::loadInter(fonts / "Inter" / "Inter-Regular-Latin.ttf")); },
              false },
            { "controls",
              [fonts] { return std::make_unique<ControlsView>(fonts / "Inter" / "Inter-Regular-Latin.ttf"); }, false },
            { "markdown",
              [fonts] { return std::make_unique<MarkdownView>(fonts / "Inter" / "Inter-Regular-Latin.ttf"); }, false },
            { "animation",
              [images, fonts] {
                  return std::make_unique<AnimationView>(images / "spinner.gif",
                                                         fonts / "Inter" / "Inter-Regular-Latin.ttf");
              },
              true },
        };
    }

    // Ticks the Panel to a picture: settle() for a still one, 120 frames for an animated one. True when it settled.
    bool run(funkgui::HeadlessHost& host, bool animated)
    {
        if (animated)
        {
            host.tick(120);
            return true;
        }
        return host.settle(600) < 600;
    }

    // More than one colour in the frame as SoftRaster draws it.
    bool notBlank(const funkgui::PrimList& list)
    {
        const funkgui::Image img = funkgui::rasterise(list, funkgui::FontService::get().atlas(), 1);
        for (std::size_t i = 4; i + 3 < img.rgba.size(); i += 4)
            if (std::memcmp(&img.rgba[i], &img.rgba[0], 4) != 0)
                return true;
        return false;
    }

    void checkFrame(T::Probe& P, const std::string& key, const funkgui::PrimList& list)
    {
        P.eq(key + ".glyphs", list.missingGlyphs, 0);
        P.eq(key + ".images", list.missingImages, 0);
        P.eq(key + ".not_blank", notBlank(list), 1);
    }

    // Input everywhere: a grid of clicks, a drag, the wheel, keys, and a file dropped.
    void interact(funkgui::HeadlessHost& host, funkgui::Panel& panel)
    {
        const float w = static_cast<float>(panel.width()), h = static_cast<float>(panel.height());
        for (int iy = 1; iy <= 4; ++iy)
            for (int ix = 1; ix <= 5; ++ix)
            {
                const float x = w * static_cast<float>(ix) / 6.0f, y = h * static_cast<float>(iy) / 5.0f;
                host.move(x, y);
                host.click(x, y);
                host.tick(2);
            }
        host.drag(w * 0.1f, h * 0.2f, w * 0.3f, h * 0.15f);
        host.wheel(w * 0.5f, h * 0.5f, -1.0f);
        host.doubleClick(w * 0.2f, h * 0.2f);
        host.keys("tab,a,b,space,return,escape,left,backspace");
        funkgui::KeyEvent f5;
        f5.key = funkgui::Key::f5;
        panel.key(f5);
        host.dropFiles({ (examplesDir() / "images" / "assets" / "badge.png").string() }, w * 0.25f, h * 0.75f);
        host.tick(30);
    }
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;                 // JUCE's GUI side, when there is JUCE: the atlas bakes there
    T::Probe P("fg.examples", "", argc, argv);

    for (const Example& ex : examples())
    {
        const std::string name = ex.name;

        // ---- At rest: both themes, dpi 1 and 2 ----------------------------------------------------------------------
        for (int theme = 0; theme < 2; ++theme)
            for (int dpi = 1; dpi <= 2; ++dpi)
            {
                const std::unique_ptr<funkgui::Panel> panel = ex.make();
                funkgui::HeadlessHost host(*panel, theme, static_cast<float>(dpi));
                const std::string key = name + ".t" + std::to_string(theme) + ".dpi" + std::to_string(dpi);
                P.eq(key + ".settled", run(host, ex.animated), 1);
                checkFrame(P, key, host.draw());
                if (theme == 0 && dpi == 1)
                {
                    const std::string png = "examples-" + name + ".png";
                    P.eq(name + ".png_written", host.writePng(png.c_str(), 2), 1);
                }
            }

        // ---- The ui examples build without deep copies (Element::deepCopies; idioms that move) ------------------
        if (name == "controls" || name == "markdown" || name == "animation" || name == "flexbox" || name == "app")
        {
            const std::unique_ptr<funkgui::Panel> panel = ex.make();
            funkgui::HeadlessHost host(*panel, 0, 1.0f);
            run(host, ex.animated);
            auto* view = dynamic_cast<funkgui::ui::View*>(panel.get());
            const uint64_t c0 = funkgui::ui::Element::deepCopies(), b0 = view != nullptr ? view->stats().builds : 0;
            for (int i = 0; i < 3 && view != nullptr; ++i)
            {
                view->invalidate();
                view->flush();
                host.draw();
            }
            P.eq(name + ".rebuilt", view != nullptr && view->stats().builds >= b0 + 3, 1);
            P.eq(name + ".deep_copies_per_build", static_cast<int64_t>(funkgui::ui::Element::deepCopies() - c0), 0);
        }

        // ---- After input ------------------------------------------------------------------------------------------
        const std::unique_ptr<funkgui::Panel> panel = ex.make();
        funkgui::HeadlessHost host(*panel, 0, 2.0f);
        run(host, ex.animated);
        if (panel->resizable())
        {
            const int w = panel->width(), h = panel->height();
            P.eq(name + ".resize.taken", host.resize(w + 120, h + 80), 1);
            P.eq(name + ".resize.width", panel->width(), w + 120);
            P.eq(name + ".resize.height", panel->height(), h + 80);
            run(host, ex.animated);
            checkFrame(P, name + ".resize", host.draw());
        }
        interact(host, *panel);
        P.eq(name + ".input.settled", run(host, ex.animated), 1);
        checkFrame(P, name + ".input", host.draw());
    }

    // ---- The images example's drops: a picture is shown, a missing file says why ----------------------------------
    {
        ImagesPanel panel(examplesDir() / "images" / "assets");
        funkgui::HeadlessHost host(panel, 0, 1.0f);
        host.tick(2);
        const std::size_t before = host.draw().images.size();
        P.eq("images.drop.accepted",
             host.dropFiles({ (examplesDir() / "images" / "assets" / "badge.png").string() }, 100.0f, 450.0f), 1);
        host.tick(2);
        const funkgui::PrimList& shown = host.draw();
        P.eq("images.drop.drawn", shown.images.size() == before + 1, 1);
        P.eq("images.drop.no_missing_image", shown.missingImages, 0);
        host.dropFiles({ (examplesDir() / "images" / "assets" / "no-such-file.png").string() }, 100.0f, 450.0f);
        host.tick(2);
        P.eq("images.drop.refused_draws_nothing", host.draw().images.size(), static_cast<int64_t>(before));
        P.eq("images.drop.png_written", host.writePng("examples-images-dropped.png", 1), 1);
    }
    // ---- The Notes application (examples/app): a session through HeadlessHost, asserted on its model --------------
    {
        namespace ui = funkgui::ui;
        using notes::NotesView;
        const std::filesystem::path cwd = std::filesystem::current_path();
        const uint16_t inter = notes::loadInter(examplesDir().parent_path() / "fonts" / "Inter" / "Inter-Regular-Latin.ttf");
        P.eq("app.inter_loaded", inter != 0, 1);
        NotesApp app(inter);
        notes::Model& m = app.model;
        funkgui::HeadlessHost host(app, 0, 1.0f);
        host.setCommandKeyIsMeta(false);
        host.settle(600);
        const auto clickId = [&](ui::View& v, std::string_view id)
        {
            const funkgui::Rect r = v.bounds(id);
            host.click(r.centreX(), r.centreY());
            host.tick(2);
        };
        const auto selectedTitle = [&] { const notes::Note* n = m.find(app.selected()); return n != nullptr ? n->title : "-"; };
        const auto byTitle = [&](const std::string& t) -> const notes::Note*
        {
            for (const notes::Note& n : m.notes())
                if (n.title == t)
                    return &n;
            return nullptr;
        };
        P.eq("app.start.notes", static_cast<int64_t>(m.notes().size()), 5);
        P.eq("app.start.selected_pinned_first", selectedTitle() == "Welcome to Notes", 1);
        P.eq("app.start.window_title", app.shell.title == "Untitled \xE2\x80\x94 Notes", 1);

        // Create: Ctrl+N, a title, Return to the body, a few words.
        host.keys("ctrl+n");
        host.tick(2);
        const uint64_t id = app.selected();
        P.eq("app.new.created", m.notes().size() == 6 && m.find(id) != nullptr && m.find(id)->title.empty(), 1);
        P.eq("app.new.title_focused", app.isFocused(NotesView::titleId(id)), 1);
        host.keys("S,h,o,p,p,i,n,g,space,l,i,s,t");
        P.eq("app.new.title_typed", m.find(id)->title == "Shopping list", 1);
        host.keys("return");
        host.tick(2);
        P.eq("app.new.body_focused", app.isFocused(notes::kBodyId), 1);
        host.keys("m,i,l,k,space,a,n,d,space,e,g,g,s");
        P.eq("app.new.body_typed", m.find(id)->body == "milk and eggs", 1);

        // One body field, a document per note (documentKey): another note starts fresh, and coming back finds the
        // caret and the undo history as they were left; undo and redo there leave the model as it was.
        {
            ui::TextAreaInfo info;
            const uint64_t other = byTitle("Welcome to Notes")->id;
            app.select(other);
            app.flush();
            P.eq("app.body.other_note", ui::textAreaInfo(app, notes::kBodyId, info) && info.text == m.find(other)->body
                                            && info.undoSteps == 0 && info.caret == 0, 1);
            app.select(id);
            app.flush();
            P.eq("app.body.back_kept", ui::textAreaInfo(app, notes::kBodyId, info) && info.text == "milk and eggs"
                                           && info.caret == 13 && info.undoSteps > 0, 1);
            app.focus(notes::kBodyId);
            host.tick(2);
            host.keys("ctrl+z");
            P.eq("app.body.undo", m.find(id)->body != "milk and eggs", 1);
            host.keys("ctrl+shift+z");
            P.eq("app.body.redo", m.find(id)->body == "milk and eggs", 1);
            app.select(other);
            app.focus(notes::kBodyId);
            host.tick(2);
            host.keys("ctrl+z");
            P.eq("app.body.no_undo_across_notes", m.find(other)->body.rfind("This is a small", 0) == 0, 1);
            app.select(id);
            app.focus(notes::kBodyId);
            host.tick(2);
        }
        host.tick(1);
        P.eq("app.new.title_shows_unsaved", app.shell.title.rfind("\xE2\x80\xA2 ", 0) == 0, 1);

        // Tag it: the add-tag popover, a typed tag, Return.
        clickId(app, "add-tag");
        P.eq("app.tag.popover_focused", app.isFocused("new-tag"), 1);
        host.keys("e,r,r,a,n,d,s,return");
        host.tick(2);
        P.eq("app.tag.added", m.find(id)->tags == std::vector<std::string>{ "errands" }, 1);
        P.eq("app.tag.in_sidebar", app.bounds("tag:errands").w > 0.0f, 1);

        // Search: Ctrl+F, filtering as it is typed; Escape clears it, Escape again goes to the list.
        host.keys("ctrl+f");
        host.tick(1);
        P.eq("app.search.focused", app.isFocused("search"), 1);
        host.keys("l,i,s,b,o,n");
        host.tick(1);
        P.eq("app.search.filtered", app.visibleCount(), 1);
        P.eq("app.search.selects_match", selectedTitle() == "Trip to Lisbon", 1);
        host.keys("escape");
        host.tick(1);
        P.eq("app.search.cleared", app.visibleCount() == 6 && app.search().empty(), 1);
        host.keys("escape");
        host.tick(1);
        P.eq("app.list.focused", app.isFocused("list"), 1);

        // The arrows move the selection (pinned first, then the latest edited).
        host.keys("down");
        P.eq("app.list.down", selectedTitle() == "Book list", 1);
        host.keys("up,up");
        P.eq("app.list.up", selectedTitle() == "Release checklist", 1);

        // Delete asks first: Escape keeps the note, the dialog's Delete removes it and selects the next.
        host.keys("delete");
        host.tick(2);
        P.eq("app.delete.asks", app.asking(), 1);
        host.keys("escape");
        host.tick(2);
        P.eq("app.delete.escape_keeps", !app.asking() && m.notes().size() == 6, 1);
        host.keys("delete");
        host.settle(600);
        checkFrame(P, "app.delete.dialog", host.draw());
        P.eq("app.delete.dialog_png", host.writePng("examples-app-dialog.png", 2), 1);
        clickId(app, "delete-ok");
        P.eq("app.delete.removed", m.notes().size() == 5 && byTitle("Release checklist") == nullptr, 1);
        P.eq("app.delete.selects_next", selectedTitle() == "Trip to Lisbon", 1);

        // A row's context menu: pin (rows: Welcome, Shopping list, Trip, Book list, Groceries).
        const funkgui::Rect list = app.bounds("list");
        host.click(list.x + 60.0f, list.y + 68.0f * 4.0f + 30.0f, funkgui::Button::right);
        P.eq("app.context.menu", host.pendingMenu() != nullptr && host.pendingMenu()->items.size() == 5, 1);
        host.chooseMenuItem(2);
        host.tick(2);
        P.eq("app.context.pinned", byTitle("Groceries") != nullptr && byTitle("Groceries")->pinned, 1);

        // Save through the "..." menu and the save dialog; the file reads back the same.
        clickId(app, "tb-more");
        P.eq("app.menu.shown", host.pendingMenu() != nullptr && host.pendingMenu()->items.size() == 11, 1);
        host.chooseMenuItem("Save");
        P.eq("app.save.asks_where", host.pendingFiles() != nullptr
                                        && host.pendingFiles()->mode == funkgui::FileRequest::Mode::save, 1);
        const std::string file = (cwd / "app-notes.txt").string();
        host.returnFiles({ file });
        host.tick(2);
        P.eq("app.save.written", std::filesystem::exists(file) && !m.dirty(), 1);
        P.eq("app.save.window_title", app.shell.title == "app-notes.txt \xE2\x80\x94 Notes", 1);
        notes::Model back;
        P.eq("app.save.round_trip", back.load(file) && back.serialise() == m.serialise(), 1);
        host.keys("ctrl+s");                           // to the same file, no question
        P.eq("app.save.again_silent", host.pendingFiles() == nullptr && !m.dirty(), 1);

        // Open replaces the notes with the file's.
        m.edit(id, [](notes::Note& n) { n.title = "changed"; });
        clickId(app, "tb-more");
        host.chooseMenuItem("Open...");
        host.returnFiles({ file });
        host.tick(2);
        P.eq("app.open.restored", byTitle("Shopping list") != nullptr && !m.dirty() && m.notes().size() == 5, 1);

        // Drops: a Markdown file becomes a note, a picture is attached to it.
        const std::string md = (cwd / "app-import.md").string();
        notes::Model::writeFile(md, "# Imported heading\n\nSome *markdown* text.\n");
        P.eq("app.drop.taken", host.dropFiles({ md }, 700.0f, 300.0f), 1);
        host.tick(2);
        P.eq("app.drop.imported", selectedTitle() == "Imported heading"
                                      && m.find(app.selected())->body.rfind("Some *markdown*", 0) == 0, 1);
        const std::string picture = (examplesDir() / "images" / "assets" / "badge.png").string();
        host.dropFiles({ picture }, 700.0f, 300.0f);
        host.settle(600);
        P.eq("app.drop.image_attached", m.find(app.selected())->image == picture, 1);
        const funkgui::PrimList& withImage = host.draw();
        P.eq("app.drop.image_drawn", withImage.images.empty() ? 0 : 1, 1);
        checkFrame(P, "app.drop", withImage);

        // Copy, open in a new window, export (the stub runs the worker's calls at once), the toast's timer.
        clickId(app, "ed-copy");
        P.eq("app.copy.clipboard", host.log.lastCopy.rfind("Imported heading\n\nSome", 0) == 0, 1);
        clickId(app, "ed-window");
        P.eq("app.window.requested", !app.shell.windows.empty() && app.shell.windows.back() == app.selected(), 1);
        clickId(app, "tb-more");
        host.chooseMenuItem("Export as Markdown...");
        host.returnFiles({ (cwd / "app-export.md").string() });
        host.tick(2);
        P.eq("app.export.ran", app.shell.exported, static_cast<int64_t>(m.notes().size()));
        P.eq("app.export.toast", app.toast().rfind("Exported", 0) == 0, 1);
        app.shell.runTimers();
        host.tick(2);
        P.eq("app.export.toast_goes", app.toast().empty(), 1);

        // Two Views over one model: an edit in either shows in the other (the model's observer invalidates).
        {
            const uint64_t sel = app.selected();
            notes::NoteWindowView second(m, sel, inter);
            funkgui::HeadlessHost h2(second, 0, 1.0f);
            h2.setCommandKeyIsMeta(false);           // as the main host: "ctrl+end" and "ctrl+z" below are the command
                                                     // key's chords on every platform (on macOS it was Cmd, so the
                                                     // body rows failed there)
            h2.settle(600);
            const uint64_t mainBuilds = app.stats().builds;
            const funkgui::Rect t2 = second.bounds(NotesView::titleId(sel));
            h2.click(t2.right() - 4.0f, t2.centreY());
            h2.keys("end,!");
            P.eq("app.window.edit_reaches_model", m.find(sel)->title == "Imported heading!", 1);
            host.tick(1);
            P.eq("app.window.main_rebuilt", app.stats().builds > mainBuilds, 1);
            const uint64_t secondBuilds = second.stats().builds;
            clickId(app, NotesView::titleId(sel));
            host.keys("end,?");
            h2.tick(1);
            P.eq("app.window.second_rebuilt", second.stats().builds > secondBuilds
                                                  && m.find(sel)->title == "Imported heading!?", 1);
            bool shown = false;
            for (const funkgui::A11yItem& it : h2.accessibility())
                shown = shown || it.value == "Imported heading!?";
            P.eq("app.window.second_shows_edit", shown, 1);
            // The body too: typed in the second window, adopted by the main one (a new document there, no undo step);
            // undone in the second, and the main one follows back.
            const std::string body = m.find(sel)->body;
            const funkgui::Rect b2 = second.bounds(notes::kBodyId);
            h2.click(b2.centreX(), b2.y + 10.0f);
            h2.keys("ctrl+end,!");
            P.eq("app.window.body_edit_reaches_model", m.find(sel)->body == body + "!", 1);
            host.tick(1);
            ui::TextAreaInfo mainBody;
            P.eq("app.window.main_body_follows", ui::textAreaInfo(app, notes::kBodyId, mainBody)
                                                     && mainBody.text == body + "!" && mainBody.undoSteps == 0, 1);
            h2.keys("ctrl+z");
            host.tick(1);
            P.eq("app.window.body_undone", m.find(sel)->body == body
                                               && ui::textAreaInfo(app, notes::kBodyId, mainBody) && mainBody.text == body,
                 1);
            h2.settle(600);
            checkFrame(P, "app.window", h2.draw());
            P.eq("app.window.png", h2.writePng("examples-app-window.png", 2), 1);
            m.remove(sel);
            h2.settle(600);
            checkFrame(P, "app.window.deleted", h2.draw());
        }

        // The close veto: unsaved changes ask; "Don't save" quits; a clean model closes at once.
        m.edit(m.notes().front().id, [](notes::Note& n) { n.body += " more"; });
        P.eq("app.close.vetoed", app.requestClose(), 0);
        host.tick(2);
        P.eq("app.close.asks", app.asking(), 1);
        clickId(app, "close-discard");
        P.eq("app.close.discard_quits", app.shell.quits, 1);
        m.markSaved();
        P.eq("app.close.clean_closes", app.requestClose(), 1);

        // The sidebar slides (a tween), and below 720 px the list and the editor take turns.
        clickId(app, "tb-sidebar");
        const float midway = app.bounds("sidebar").w;
        host.settle(600);
        P.eq("app.sidebar.slides", midway > 0.0f && midway < 220.0f && app.bounds("sidebar").w == 0.0f, 1);
        clickId(app, "tb-sidebar");
        host.settle(600);
        P.eq("app.sidebar.back", app.bounds("sidebar").w == 220.0f, 1);
        P.eq("app.narrow.resize", host.resize(600, 700), 1);
        host.settle(600);
        P.eq("app.narrow.list_only", app.bounds("sidebar").w == 0.0f && app.bounds("list-pane").w == 600.0f, 1);
        checkFrame(P, "app.narrow", host.draw());
        P.eq("app.narrow.png", host.writePng("examples-app-narrow.png", 2), 1);
        const funkgui::Rect nl = app.bounds("list");
        host.click(nl.x + 60.0f, nl.y + 30.0f);
        host.settle(600);
        P.eq("app.narrow.editor_only", app.bounds("list-pane").w == 0.0f && app.bounds("back").w > 0.0f, 1);
        checkFrame(P, "app.narrow.editor", host.draw());
        P.eq("app.narrow.editor_png", host.writePng("examples-app-narrow-editor.png", 2), 1);
        clickId(app, "back");
        P.eq("app.narrow.back", app.bounds("list-pane").w == 600.0f, 1);
        host.click(nl.x + 60.0f, nl.y + 30.0f);
        host.tick(2);
        host.keys("escape");
        host.tick(2);
        P.eq("app.narrow.escape_back", app.bounds("list-pane").w == 600.0f, 1);
        host.resize(1120, 720);
        host.settle(600);

        // The command key where it is Meta (a Mac): Cmd+N.
        host.setCommandKeyIsMeta(true);
        const size_t before = m.notes().size();
        app.focus("list");
        host.keys("cmd+n");
        P.eq("app.meta.cmd_n", m.notes().size(), static_cast<int64_t>(before + 1));
        host.setCommandKeyIsMeta(false);

        // 10,000 notes from the menu: a rebuild costs what it did with a handful (virtualList builds what is seen).
        const auto rebuildMs = [&]
        {
            double best = 1e9;
            for (int i = 0; i < 20; ++i)
            {
                const auto t0 = std::chrono::steady_clock::now();
                app.invalidate();
                app.flush();
                best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            return best;
        };
        app.focus("list");
        host.settle(600);
        const double small = rebuildMs();
        clickId(app, "tb-more");
        host.chooseMenuItem("Generate 10,000 notes");
        host.settle(600);
        P.eq("app.10k.count", static_cast<int64_t>(m.notes().size()), static_cast<int64_t>(before + 1 + 10000));
        const double big = rebuildMs();
        const auto t0 = std::chrono::steady_clock::now();
        app.setSearch("garden");
        app.flush();
        const double searchMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const int found = app.visibleCount();
        const auto t1 = std::chrono::steady_clock::now();
        m.edit(app.selected(), [](notes::Note& n) { n.body += "x"; });   // a keystroke's worth: the list is queried again
        app.flush();
        const double editMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        app.setSearch("");
        host.settle(600);
        P.eq("app.10k.search_found", found > 0 && found < 10000, 1);
        P.eq("app.10k.nodes_small", app.stats().nodes < 1000, 1);
        char buf[200];
        std::snprintf(buf, sizeof buf, "\"rebuild %.3f ms (6 notes), %.3f ms (10,006 notes); search 10k %.2f ms; "
                                       "edit at 10k %.2f ms; %u elements\"",
                      small, big, searchMs, editMs, app.stats().nodes);
        P.note("app_10k", buf);
        std::printf("NOTE     notes app: %s\n", buf);
        P.le("app.10k.rebuild_bounded", big, small * 4.0 + 1.0);
        checkFrame(P, "app.10k", host.draw());
        P.eq("app.10k.png", host.writePng("examples-app-10k.png", 2), 1);

        // Idle: nothing is built, restyled or drawn while nothing happens (a host draws only when needsDraw()).
        const ui::ViewStats s0 = app.stats();
        int drawn = 0;
        for (int i = 0; i < 300; ++i)
        {
            host.tick(1);
            if (app.needsDraw())
            {
                host.draw();
                ++drawn;
            }
        }
        std::printf("NOTE     notes app idle 300 frames: %d drawn, %d built, %d restyled\n", drawn,
                    static_cast<int>(app.stats().builds - s0.builds), static_cast<int>(app.stats().restyles - s0.restyles));
        P.eq("app.idle.builds", static_cast<int64_t>(app.stats().builds - s0.builds), 0);
        P.eq("app.idle.drawn", drawn, 0);
    }

    // ---- Notes in the light theme, for the picture ----------------------------------------------------------------
    {
        NotesApp light(notes::loadInter(examplesDir().parent_path() / "fonts" / "Inter" / "Inter-Regular-Latin.ttf"));
        funkgui::HeadlessHost host(light, 1, 1.0f);
        host.settle(600);
        checkFrame(P, "app.light", host.draw());
        P.eq("app.light.png", host.writePng("examples-app-light.png", 2), 1);
    }
    return P.finish();
}

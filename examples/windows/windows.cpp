// windows: an application with several windows and what a desktop application asks of its system. The main window
// opens more windows and a tool window, shows a menu with a submenu, radio items and shortcuts, opens the system's
// file dialogs, copies and pastes, sets the pointer's cursor, shows every key it is sent (F1 to F12 too), goes
// fullscreen or maximised, shows a worker thread's progress and two timers, and refuses to close while it has unsaved
// changes until you say so.
//
// What to look at:
// - The Panels ask their host for services through HostServices, the same calls under every host: showMenu
//   (MenuRequest, MenuItem with submenu/radio/shortcut), chooseFiles (FileRequest), copyText and clipboardText,
//   themeIndex, nowSeconds. Panel::cursor() names the pointer's cursor; Panel::key() receives KeyEvents.
// - What only an application has stays in main(): funkgui::desktop::App (desktop/App.h) opens windows
//   (App::open with WindowOptions: title, size, position, parent), runs timers (App::every, App::after) and hands a
//   worker thread's results to the UI thread (App::post); a Window closes (Window::close), goes fullscreen
//   (setFullscreen), maximises, and asks before it closes (Window::onCloseRequested returns false to veto).
//   The Panels reach it through plain std::function members, so they stay testable without a window.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/prefs/UiPreferences.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// The main window's Panel.
class WindowsPanel final : public funkgui::Panel
{
public:
    // What the application does for it (set by main(); each may be left empty).
    std::function<void()> onNewWindow, onToggleTool, onFullscreen, onMaximise, onRestore, onClose;

    // Called by the application, on the UI thread.
    void setProgress(float done01) { progress_ = done01; changed_ = true; }
    void addSecond() { ++seconds_; changed_ = true; }
    void setNotice(std::string text) { notice_ = std::move(text); changed_ = true; }
    void setToolColour(funkgui::Col c) { toolColour_ = c; hasToolColour_ = true; changed_ = true; }

    // The close veto: true when there is nothing to lose. Otherwise the Panel asks, and closes through onClose when
    // the user says so.
    bool mayClose()
    {
        if (edits_ == 0)
            return true;
        asking_ = true;
        changed_ = true;
        return false;
    }

    // ---- Panel ---------------------------------------------------------------------------------------------------
    void attach(funkgui::HostServices& host) override { host_ = &host; }
    int  width() const override { return w_; }
    int  height() const override { return h_; }
    bool resizable() const override { return true; }
    int  minWidth() const override { return 616; }
    int  minHeight() const override { return 430; }
    void resize(int w, int h) override { w_ = w; h_ = h; changed_ = true; }
    void tick(float) override {}
    bool wantsFullRate() const override { return false; }
    bool needsDraw() const override { return changed_; }

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        namespace type = funkgui::type;
        if (grid_)                                                   // the menu's "Show grid"
            for (float x = 24.0f; x < static_cast<float>(w_); x += 24.0f)
                c.hairlineV(x, 0.0f, static_cast<float>(h_), funkgui::mix(th.ground, th.ink16, 0.5f));
        c.text("WINDOWS", 16.0f, 18.0f, type::kWordmark, th.ink100);
        c.text("WHAT A DESKTOP APPLICATION ASKS OF ITS SYSTEM", 116.0f, 20.0f, type::kCaption, th.ink52);

        for (int i = 0; i < kButtons; ++i)
        {
            const funkgui::Rect r = button(i);
            const bool hot = i == hovered_;
            c.rrect(r.x, r.y, r.w, r.h, 6.0f, hot ? th.accentDim : th.ink16);
            c.text(kLabels[i], r.centreX(), c.capCentreTop(r.centreY(), type::kCaption), type::kCaption,
                   hot ? th.ink100 : th.ink70, funkgui::Align::centre);
        }

        // What happened, one line each.
        float y = 196.0f;
        const auto line = [&](const char* what, const std::string& value)
        {
            c.text(what, 16.0f, y, type::kCaption, th.ink52);
            char fitted[160];
            funkgui::text::fitEllipsis(funkgui::FontService::get().atlas(), value.c_str(), type::kLabel,
                                       static_cast<float>(w_) - 196.0f, fitted, sizeof fitted);
            c.text(fitted, 180.0f, y - 1.0f, type::kLabel, th.ink100);
            y += 24.0f;
        };
        c.text("WORKER THREAD", 16.0f, y, type::kCaption, th.ink52);
        const float barW = static_cast<float>(w_) - 236.0f;
        c.rrect(180.0f, y, barW, 10.0f, 5.0f, th.ink16);
        c.rrect(180.0f, y, std::max(10.0f, barW * progress_), 10.0f, 5.0f, th.accent);
        char pct[16];
        std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(progress_ * 100.0f + 0.5f));
        c.text(pct, static_cast<float>(w_) - 16.0f, y - 1.0f, type::kLabel, th.ink70, funkgui::Align::right);
        y += 24.0f;
        line("TIMERS", "EVERY 1 S: " + std::to_string(seconds_) + (notice_.empty() ? "" : "   " + notice_));
        line("LAST KEY", lastKey_.empty() ? "PRESS ANY KEY, F1 TO F12 TOO" : lastKey_);
        line("FILE DIALOG", file_.empty() ? "-" : file_);
        line("CLIPBOARD", clipboard_.empty() ? "-" : clipboard_);
        line("DOCUMENT", edits_ == 0 ? "SAVED" : std::to_string(edits_) + " UNSAVED CHANGE" + (edits_ == 1 ? "" : "S"));
        if (hasToolColour_)
        {
            c.text("TOOL WINDOW", 16.0f, y, type::kCaption, th.ink52);
            c.rrect(180.0f, y - 3.0f, 40.0f, 16.0f, 4.0f, toolColour_);
            y += 24.0f;
        }

        // The cursors: hover a cell.
        c.text("CURSORS (HOVER)", 16.0f, cursorCell(0).y - 18.0f, type::kCaption, th.ink52);
        for (int i = 0; i < kCursors; ++i)
        {
            const funkgui::Rect r = cursorCell(i);
            c.rrect(r.x, r.y, r.w, r.h, 4.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f,
                    hoveredCursor_ == i ? th.accent : th.ink16);
            c.text(kCursorNames[i], r.centreX(), c.capCentreTop(r.centreY(), type::kMicro), type::kMicro, th.ink70,
                   funkgui::Align::centre);
        }

        if (asking_)                                                 // the close veto's question, over everything
        {
            c.rrect(0.0f, 0.0f, static_cast<float>(w_), static_cast<float>(h_), 0.0f, th.ground.withAlpha(0.8f));
            const funkgui::Rect card = askCard();
            c.shadow(card, 10.0f, 0.0f, 10.0f, 30.0f, 0.0f, funkgui::Col{ 0, 0, 0, 120 });
            c.rrect(card.x, card.y, card.w, card.h, 10.0f, th.ground, 1.0f, th.ink32);
            c.text("CLOSE WITH UNSAVED CHANGES?", card.centreX(), card.y + 24.0f, type::kLabel, th.ink100,
                   funkgui::Align::centre);
            for (int i = 0; i < 2; ++i)
            {
                const funkgui::Rect b = askButton(i);
                c.rrect(b.x, b.y, b.w, b.h, 6.0f, i == 0 ? th.accent : th.ink16);
                c.text(i == 0 ? "DISCARD AND CLOSE" : "KEEP EDITING", b.centreX(),
                       c.capCentreTop(b.centreY(), type::kCaption), type::kCaption, i == 0 ? th.ground : th.ink100,
                       funkgui::Align::centre);
            }
        }
        changed_ = false;
    }

    void pointerMove(const funkgui::PointerEvent& e) override
    {
        hovered_ = asking_ ? -1 : buttonAt({ e.x, e.y });
        hoveredCursor_ = -1;
        for (int i = 0; i < kCursors && !asking_; ++i)
            if (cursorCell(i).contains({ e.x, e.y }))
                hoveredCursor_ = i;
        changed_ = true;
    }
    void pointerExit() override { hovered_ = hoveredCursor_ = -1; changed_ = true; }
    void pointerDown(const funkgui::PointerEvent& e) override
    {
        changed_ = true;
        if (asking_)
        {
            if (askButton(0).contains({ e.x, e.y }))
            {
                edits_ = 0;                                          // discarded: the veto lets it go now
                asking_ = false;
                call(onClose);
            }
            else if (askButton(1).contains({ e.x, e.y }))
                asking_ = false;
            return;
        }
        press(buttonAt({ e.x, e.y }));
    }

    bool key(const funkgui::KeyEvent& e) override
    {
        lastKey_ = describe(e);
        changed_ = true;
        if (asking_ && e.key == funkgui::Key::escape)
        {
            asking_ = false;
            return true;
        }
        const bool command = e.mods.cmd || e.mods.ctrl;
        if (command && e.key == funkgui::Key::character && (e.ch == U'n' || e.ch == U'N'))
            press(kNew);
        else if (command && e.key == funkgui::Key::character && (e.ch == U'o' || e.ch == U'O'))
            press(kOpen);
        else if (e.key == funkgui::Key::f11)
            press(kFullscreen);
        return true;                                                 // every key is shown: all are ours
    }

    funkgui::Cursor cursor() const override
    {
        if (hoveredCursor_ >= 0)
            return kCursorValues[hoveredCursor_];
        return hovered_ >= 0 ? funkgui::Cursor::pointingHand : funkgui::Cursor::normal;
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    enum : int { kNew, kTool, kMenu, kEdit, kOpen, kSave, kCopy, kPaste, kFullscreen, kMaximise, kRestore, kCloseIt,
                 kButtons };
    static constexpr const char* kLabels[kButtons] = { "NEW WINDOW", "TOOL WINDOW", "MENU", "MAKE A CHANGE",
                                                       "OPEN FILE", "SAVE AS", "COPY", "PASTE",
                                                       "FULLSCREEN", "MAXIMISE", "RESTORE", "CLOSE" };
    static constexpr int kCursors = 7;
    static constexpr const char* kCursorNames[kCursors] = { "TEXT", "CROSSHAIR", "HAND", "MOVE", "RESIZE",
                                                            "WAIT", "NOT ALLOWED" };
    static constexpr funkgui::Cursor kCursorValues[kCursors] = {
        funkgui::Cursor::text, funkgui::Cursor::crosshair, funkgui::Cursor::pointingHand, funkgui::Cursor::resizeAll,
        funkgui::Cursor::resizeNwSe, funkgui::Cursor::wait, funkgui::Cursor::notAllowed };

    // Three rows of four buttons across the window, 30 px high.
    funkgui::Rect button(int i) const
    {
        const float w = (static_cast<float>(w_) - 32.0f - 3.0f * 12.0f) / 4.0f;
        return { 16.0f + static_cast<float>(i % 4) * (w + 12.0f), 56.0f + static_cast<float>(i / 4) * 40.0f, w, 30.0f };
    }
    int buttonAt(funkgui::Point p) const
    {
        for (int i = 0; i < kButtons; ++i)
            if (button(i).contains(p))
                return i;
        return -1;
    }
    funkgui::Rect cursorCell(int i) const
    {
        const float w = (static_cast<float>(w_) - 32.0f - 6.0f * static_cast<float>(kCursors - 1))
                      / static_cast<float>(kCursors);
        return { 16.0f + static_cast<float>(i) * (w + 6.0f), static_cast<float>(h_) - 52.0f, w, 34.0f };
    }
    funkgui::Rect askCard() const
    {
        return { static_cast<float>(w_) * 0.5f - 170.0f, static_cast<float>(h_) * 0.5f - 60.0f, 340.0f, 120.0f };
    }
    funkgui::Rect askButton(int i) const
    {
        const funkgui::Rect card = askCard();
        return { card.x + 20.0f + static_cast<float>(i) * 156.0f, card.bottom() - 52.0f, 144.0f, 32.0f };
    }

    static void call(const std::function<void()>& f)
    {
        if (f)
            f();
    }

    void press(int i)
    {
        switch (i)
        {
            case kNew: call(onNewWindow); break;
            case kTool: call(onToggleTool); break;
            case kMenu: showMenu(); break;
            case kEdit: ++edits_; break;
            case kOpen: chooseFile(funkgui::FileRequest::Mode::open); break;
            case kSave: chooseFile(funkgui::FileRequest::Mode::save); break;
            case kCopy:
                if (host_ != nullptr && host_->copyText("Copied from a FunkGui window"))
                    clipboard_ = "COPIED: \"Copied from a FunkGui window\"";
                break;
            case kPaste:
                if (host_ != nullptr)
                {
                    const std::string text = host_->clipboardText();
                    clipboard_ = text.empty() ? "THE CLIPBOARD HOLDS NO TEXT" : "PASTED: \"" + text + "\"";
                }
                break;
            case kFullscreen: call(onFullscreen); break;
            case kMaximise: call(onMaximise); break;
            case kRestore: call(onRestore); break;
            case kCloseIt:
                if (mayClose())
                    call(onClose);
                break;
            default: break;
        }
    }

    // A menu: a header, items with shortcuts, a check, a separator and a submenu of radio items.
    void showMenu()
    {
        if (host_ == nullptr)
            return;
        const char* cmd = host_->commandKeyIsMeta() ? "Cmd+" : "Ctrl+";
        const int theme = host_->themeIndex();
        funkgui::MenuRequest m;
        m.items = { { .label = "WINDOW", .header = true },
                    { .id = 1, .label = "New window", .shortcut = std::string(cmd) + "N" },
                    { .id = 2, .label = "Open file...", .shortcut = std::string(cmd) + "O" },
                    { .id = 3, .label = "Show grid", .checked = grid_ },
                    { .separator = true },
                    { .label = "Theme", .submenu = { { .id = 10, .label = "Graphite", .checked = theme == 0,
                                                       .radio = true },
                                                     { .id = 11, .label = "Paper", .checked = theme == 1,
                                                       .radio = true } } },
                    { .id = 4, .label = "Fullscreen", .shortcut = "F11" },
                    { .id = 5, .label = "Not available here", .enabled = false } };
        m.anchor = button(kMenu);
        m.theme = funkgui::Theme::byIndex(theme);
        host_->showMenu(m, [this](int id)
        {
            changed_ = true;
            if (id == 1)
                press(kNew);
            else if (id == 2)
                press(kOpen);
            else if (id == 3)
                grid_ = !grid_;
            else if (id == 4)
                press(kFullscreen);
            else if (id == 10 || id == 11)
                funkgui::UiPreferences::get().setTheme(id - 10);
        });
    }

    void chooseFile(funkgui::FileRequest::Mode mode)
    {
        if (host_ == nullptr)
            return;
        funkgui::FileRequest r;
        r.mode = mode;
        r.title = mode == funkgui::FileRequest::Mode::save ? "Save the notes" : "Open a file";
        r.pattern = mode == funkgui::FileRequest::Mode::save ? "*.txt" : "";
        r.suggestedName = "notes.txt";
        const bool saving = mode == funkgui::FileRequest::Mode::save;
        host_->chooseFiles(r, [this, saving](const std::vector<std::string>& paths)
        {
            file_ = paths.empty() ? std::string("CANCELLED")
                                  : std::string(saving ? "SAVE TO " : "OPEN ")
                                        + std::filesystem::path(paths.front()).filename().string();
            changed_ = true;
        });
    }

    // "Ctrl+Shift+F5", "A", "Escape (repeat)".
    static std::string describe(const funkgui::KeyEvent& e)
    {
        static constexpr const char* kNames[] = { "", "TAB", "UP", "DOWN", "LEFT", "RIGHT", "PAGE UP", "PAGE DOWN",
                                                  "HOME", "END", "ESCAPE", "RETURN", "BACKSPACE", "DELETE", "SPACE",
                                                  "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11",
                                                  "F12", "INSERT" };
        std::string s;
        if (e.mods.cmd)
            s += "CMD+";
        if (e.mods.ctrl)
            s += "CTRL+";
        if (e.mods.alt)
            s += "ALT+";
        if (e.mods.shift)
            s += "SHIFT+";
        const auto k = static_cast<std::size_t>(e.key);
        if (e.key == funkgui::Key::character)
        {
            if (e.ch >= 32 && e.ch < 127)
                s += static_cast<char>(e.ch);
            else
                s += "U+" + std::to_string(static_cast<unsigned long>(e.ch));
        }
        else if (k < sizeof kNames / sizeof kNames[0])
            s += kNames[k];
        if (e.repeat)
            s += "  (REPEAT)";
        return s;
    }

    funkgui::HostServices* host_ = nullptr;
    int   w_ = 640, h_ = 440;
    int   hovered_ = -1, hoveredCursor_ = -1;
    int   edits_ = 0, seconds_ = 0;
    float progress_ = 0.0f;
    bool  asking_ = false, grid_ = false, changed_ = true, hasToolColour_ = false;
    funkgui::Col toolColour_{};
    std::string notice_, lastKey_, file_, clipboard_;
};

// A tool window's Panel: six colours; a click sends one to the main window.
class ToolPanel final : public funkgui::Panel
{
public:
    std::function<void(funkgui::Col)> onPick;

    void attach(funkgui::HostServices&) override {}
    int  width() const override { return 208; }
    int  height() const override { return 220; }
    void tick(float) override {}
    bool wantsFullRate() const override { return false; }
    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        c.text("TOOLS", 16.0f, 16.0f, funkgui::type::kCaption, th.ink52);
        c.text("OWNED BY THE MAIN WINDOW", 16.0f, 32.0f, funkgui::type::kMicro, th.ink32);
        for (int i = 0; i < 6; ++i)
        {
            const funkgui::Rect r = swatch(i);
            c.rrect(r.x, r.y, r.w, r.h, 8.0f, kColours[i], i == picked_ ? 2.0f : 0.0f, th.ink100);
        }
    }
    void pointerDown(const funkgui::PointerEvent& e) override
    {
        for (int i = 0; i < 6; ++i)
            if (swatch(i).contains({ e.x, e.y }))
            {
                picked_ = i;
                if (onPick)
                    onPick(kColours[i]);
            }
    }
    funkgui::Cursor cursor() const override { return funkgui::Cursor::pointingHand; }
    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    static constexpr funkgui::Col kColours[6] = { { 0xEF, 0x44, 0x44 }, { 0xF5, 0x9E, 0x0B }, { 0x10, 0xB9, 0x81 },
                                                  { 0x38, 0xBD, 0xF8 }, { 0x8B, 0x5C, 0xF6 }, { 0xEC, 0x48, 0x99 } };
    static funkgui::Rect swatch(int i)
    {
        return { 16.0f + static_cast<float>(i % 2) * 92.0f, 56.0f + static_cast<float>(i / 2) * 52.0f, 84.0f, 44.0f };
    }
    int picked_ = -1;
};

// Each "new window": a resizable Panel that shows its number and its size.
class NotePanel final : public funkgui::Panel
{
public:
    explicit NotePanel(int number) : number_(number) {}

    void attach(funkgui::HostServices&) override {}
    int  width() const override { return w_; }
    int  height() const override { return h_; }
    bool resizable() const override { return true; }
    int  minWidth() const override { return 220; }
    int  minHeight() const override { return 120; }
    void resize(int w, int h) override { w_ = w; h_ = h; }
    void tick(float) override {}
    bool wantsFullRate() const override { return false; }
    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        char s[48];
        std::snprintf(s, sizeof s, "WINDOW %d", number_);
        c.text(s, static_cast<float>(w_) * 0.5f, static_cast<float>(h_) * 0.5f - 20.0f, funkgui::type::kValueS,
               th.ink100, funkgui::Align::centre);
        std::snprintf(s, sizeof s, "%d X %d, RESIZE ME", w_, h_);
        c.text(s, static_cast<float>(w_) * 0.5f, static_cast<float>(h_) * 0.5f + 8.0f, funkgui::type::kCaption,
               th.ink52, funkgui::Align::centre);
    }
    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    int number_, w_ = 300, h_ = 160;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panels headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <atomic>
#include <chrono>
#include <thread>

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    WindowsPanel panel;
    ToolPanel tools;

    funkgui::desktop::WindowOptions options;
    options.title = "FunkGui: windows";
    funkgui::desktop::Window* mainWindow = app.open(panel, options);
    if (mainWindow == nullptr)
    {
        std::fprintf(stderr, "windows: %s\n", app.lastError().c_str());
        return 1;
    }

    // A tool window, owned by the main one: it stays above it and closes with it.
    funkgui::desktop::Window* tool = nullptr;
    const auto openTools = [&]
    {
        funkgui::desktop::WindowOptions o;
        o.title = "Tools";
        o.parent = mainWindow;
        int x = 0, y = 0;
        if (mainWindow->position(x, y))                                    // to the right of the main window
        {
            o.positioned = true;
            o.x = x + 660;
            o.y = y;
        }
        tool = app.open(tools, std::move(o));
    };
    openTools();
    tools.onPick = [&](funkgui::Col c) { panel.setToolColour(c); };

    int opened = 1;
    panel.onNewWindow = [&]
    {
        ++opened;                                                    // each a little further down, a little larger
        funkgui::desktop::WindowOptions o;
        o.title = "Window " + std::to_string(opened);
        o.width = 280 + 20 * opened;
        o.height = 150 + 10 * opened;
        o.positioned = true;
        o.x = 80 + 32 * opened;
        o.y = 80 + 32 * opened;
        app.open<NotePanel>(std::move(o), opened);                   // the App owns this Panel
    };
    panel.onToggleTool = [&]
    {
        const std::vector<funkgui::desktop::Window*> open = app.windows();
        if (std::find(open.begin(), open.end(), tool) != open.end())
            tool->close();
        else
            openTools();
    };
    bool fullscreen = false;
    panel.onFullscreen = [&] { mainWindow->setFullscreen(fullscreen = !fullscreen); };
    panel.onMaximise = [&] { mainWindow->maximise(); };
    panel.onRestore = [&]
    {
        fullscreen = false;
        mainWindow->setFullscreen(false);
        mainWindow->restore();
    };
    panel.onClose = [&] { app.quit(); };                             // the main window's end is the application's

    // The close button asks the Panel first: false keeps the window open while it asks the user.
    mainWindow->onCloseRequested = [&]
    {
        if (!panel.mayClose())
            return false;
        app.quit();
        return true;
    };

    // Timers on the App's clock, run on the UI thread.
    app.every(1.0, [&] { panel.addSecond(); });
    app.after(3.0, [&] { panel.setNotice("AFTER 3 S: DONE"); });

    // A worker thread hands its progress to the UI thread with App::post: the Panel is touched only there.
    std::atomic<bool> stop{ false };
    std::thread worker([&]
    {
        for (int step = 0; !stop; step = (step + 1) % 101)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            app.post([&panel, step] { panel.setProgress(static_cast<float>(step) / 100.0f); });
        }
    });

    const int code = app.run();
    stop = true;
    worker.join();                                                   // before the App it posts to goes
    return code;
}
#endif

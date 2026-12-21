#pragma once

// A desktop application with any number of native windows (v0.29.0; FunkGui::desktop, built only with
// FUNKGUI_WITH_DESKTOP). App is the process's loop; each Window shows one Panel in a window of SDL3's, all drawn by
// the one bgfx (the first window open backs bgfx's default swap chain, the others get framebuffers; when the first
// closes the next is promoted and drawing goes on). A Window is what DesktopHost is for one Panel (desktop/
// DesktopHost.h has the frame, the cadence, the sizes, the zoom, the services, the preferences and the teardown: one
// implementation serves both), and its Panel's HostServices. This header includes no SDL and no bgfx header.
//
//   funkgui::desktop::App app;
//   funkgui::desktop::Window* main = app.open<MainPanel>({ .title = "Editor" });
//   if (main == nullptr) { ...app.lastError()...; return 1; }
//   main->onCloseRequested = [&] { return !document.unsaved(); };    // false keeps it open
//   app.open<Inspector>({ .title = "Inspector", .parent = main });
//   app.every(1.0, [&] { autosave(); });
//   worker = std::thread([&] { auto r = compute(); app.post([&, r] { show(r); }); });
//   return app.run();                                                // until the last window closes, or quit()
//
// The loop. A turn (pump()) waits until the first of its windows is due (each keeps its own cadence: full rate while
// its Panel wants it or input arrived, 12 frames a second otherwise; a pinned clock waits for nothing), or the next
// timer, or an event; delivers the events, each to the window whose id it names; runs what post() queued and the timers
// that are due, in the order they fell due; calls each Panel's idle at 10 Hz; calls AppOptions::beforeTick once if a
// frame is due; and draws every window that is due (each skips its unchanged frames, as DesktopHost does), then calls
// bgfx::frame() once for all of them. run() repeats it until quit() or the last window closed (AppOptions::keepRunning:
// until quit() only), and answers quit()'s code (0 otherwise).
//
// Closing. A window's close button, and SDL's quit request (Cmd-Q, a signal, the session ending), ask
// Window::onCloseRequested, which may veto (false); a quit request closes every window when none vetoes, and ends
// run(). Window::close() closes at once, with no question: first the windows opened over it (WindowOptions::parent),
// then its own (the Panel's gestures closed, the window released from bgfx and hidden; its SDL window is destroyed once
// bgfx has let it go, two frames later). The Window object, and a Panel the App owns with it, are destroyed at the
// start of the next turn (or with the App): a closed Window* may be asked isOpen() until then and must not be kept
// after it. close() may be called from anywhere on the main thread, the loop's own calls included (v0.29.0): a
// Panel's tick(), draw() or input handler (its own window or another), a timer, a post()ed function, onCloseRequested,
// onFocusChanged, a menu's or a file chooser's callback. Inside a turn the window is closed at once as above (isOpen()
// is false, it is neither drawn nor submitted again, not even by the frame in progress), and bgfx lets it go when the
// turn ends, after the turn's frame. quit() from any of those ends run() after the turn.
//
// Text, keys, drops (Panel.h has the API, DesktopInput.h the rules): an App's window delivers F1..F12 and Insert as
// keys (DesktopHost does not), keyUp() and KeyEvent::repeat; starts and stops SDL's text input as
// Panel::wantsTextInput() says, tells the system textInputRect(), and delivers an input method's composition to
// textComposition(); and delivers a drop of files that filesInterest() accepts as filesDragEnter(files, x, y) at the
// drop's position followed by filesDropped(files). SDL tells a drag's files only when they are dropped, on every
// platform, so nothing arrives while a drag moves over the window, and a drag that leaves or is refused arrives as
// nothing at all.
//
// Threads: everything here is the main thread's (on macOS and Windows the process's main thread, SDL's rule), except
// App::post() and App::requestFrame(), which any thread may call.
//
// Not here (README, "Desktop"): popup windows that leave their window (menus stay inside it), the system menu bar,
// accessibility, per-pixel window transparency (bgfx's swap chains are opaque on Direct3D 11 and Metal as FunkGui
// makes them), native Wayland.

#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct SDL_Window;
union SDL_Event;

namespace funkgui::desktop
{
    class App;
    class Window;

    // A window's own options (the process's are AppOptions). Every member of both has an initialiser (v0.29.0), so a
    // designated initialiser naming any of them, in declaration order, is complete and warns about nothing:
    // app.open(panel, { .title = "Notes", .width = 900, .height = 600 }).
    struct WindowOptions
    {
        std::string title{};                         // empty: FUNKGUI_PRODUCT_NAME

        // The theme: an index pins it (Theme::byIndex), -1 follows UiPreferences::theme().
        int themeIndex = -1;

        // Size, for a resizable Panel (Panel::resizable()); a fixed Panel's window is its width() x height(). width
        // and height are the first logical size (0: the Panel's own); the limits are logical px, 0 for none, and the
        // smallest is never under the Panel's minWidth() x minHeight().
        int  width = 0, height = 0;
        int  minWidth = 0, minHeight = 0;
        int  maxWidth = 0, maxHeight = 0;
        bool resizable = true;                       // false: fixed even for a resizable Panel

        // Where it opens: centred on `display` (an index into the system's displays, in SDL's order; -1: the one SDL
        // chooses), unless `positioned`, then with its top-left at (x, y) in the desktop's coordinates (SDL's: points
        // on macOS, pixels elsewhere). A window manager may place it otherwise (Linux).
        bool positioned = false;
        int  x = 0, y = 0;
        int  display = -1;

        bool  borderless = false;                    // no title bar and no frame
        bool  alwaysOnTop = false;
        bool  fullscreen = false;                    // the display's desktop mode; a resizable Panel only
        bool  maximised = false;                     // a resizable Panel only
        bool  hidden = false;                        // made hidden; show() shows it. Hidden, it neither ticks nor draws
        bool  runHidden = false;                     // ticks and draws while hidden or covered (tests, captures)
        float opacity = 1.0f;                        // the whole window's, 0..1, where the system allows it

        // The window's icon: iconWidth x iconHeight straight RGBA8, row-major from the top-left. Empty: the system's.
        // (macOS shows the application's icon in the Dock instead.)
        std::vector<uint8_t> iconRgba{};
        int iconWidth = 0, iconHeight = 0;

        // A tool or dialog window owned by another: it stays above `parent` and closes with it. `modal`: the parent
        // takes no input while it is open (the system also blocks it where it can).
        Window* parent = nullptr;
        bool    modal = false;

        // UI zoom, as DesktopHost's Options (gpu/EditorHost.h "Zoom").
        std::vector<int> zoomSteps{};
        int         defaultZoomPercent = 100;
        const char* zoomPrefKey = nullptr;
    };

    // The process's options.
    struct AppOptions
    {
        // The preferences' file store (DesktopHost.h, "Preferences"), and the organisation's folder above the
        // application's ("": none).
        bool        prefsFile = true;
        std::string prefsOrganisation{};

        bool  vsync = true;                          // as DesktopHost's Options::vsync, for every window

        // A pinned clock for tests and captures, as DesktopHost's: every tick of every window gets this dt, every
        // turn draws every window, each window's nowSeconds() is the sum of its dts, and the timers and nowSeconds()
        // of the App advance by it once a turn. No turn waits, with or without a window open (v0.29.0): a timer
        // `seconds` ahead is due after seconds / fixedDt turns, not after that long on the wall's clock.
        float fixedDt = 0.0f;

        bool keepRunning = false;                    // run() goes on with no window open, until quit()

        // The Panels draw an input method's composition (Panel::textComposition): SDL asks the system's input method
        // not to show its own where it can (Linux, Windows). Off: the system shows it, and the Panel is told anyway.
        // Read when SDL's video starts (the first open()).
        bool composition = false;

        // Called on the main thread with every SDL event before the App reads it; true: the App ignores it (an
        // application's gamepads, joysticks, its own shortcuts). Not called from the event watch (a live resize).
        std::function<bool(const SDL_Event&)> rawEvent{};

        // Called once in every turn that draws a window, before any Panel is ticked.
        std::function<void()> beforeTick{};

        // Files the system asks the application to open (macOS: dropped on its icon, "Open With"), on the main thread.
        std::function<void(const std::vector<std::string>&)> openFiles{};
    };

    class Window final : public HostServices
    {
    public:
        ~Window() override;
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        App&   app() const noexcept;
        Panel& panel() const noexcept;

        // Closes it now, the windows opened over it first (the header comment, "Closing"). No question is asked.
        void close();
        bool isOpen() const noexcept;

        // Asked on the main thread when the user closes the window (or the system asks the application to quit):
        // false keeps it open (unsaved changes). Empty: it closes.
        std::function<bool()> onCloseRequested;
        // The window gained (true) or lost the keyboard's focus.
        std::function<void(bool)> onFocusChanged;

        void        setTitle(const std::string&);
        std::string title() const;
        // A resizable Panel's window to this logical size (within its limits); false for a fixed Panel.
        bool        setSize(int logicalW, int logicalH);
        bool        position(int& x, int& y) const;  // the desktop's coordinates (WindowOptions::x)
        void        setPosition(int x, int y);
        void        centre();                        // on its display
        void        minimise();
        void        maximise();                      // a resizable Panel only
        void        restore();
        void        setFullscreen(bool on);          // on: a resizable Panel only
        void        setAlwaysOnTop(bool on);
        void        show();
        void        hide();
        void        raise();                         // above the others, with the focus where the system allows it
        bool        hasFocus() const;
        double      displayScale() const;            // the display's content scale (2 on a Retina display)

        // As DesktopHost's: the last frame drawn, read back from the GPU as straight RGBA8.
        bool capture(std::vector<std::uint8_t>& rgba, int& w, int& h, std::string& why);
        // v0.29.0: capture() written to `path` as an RGBA PNG at the window's device size (funkgui::writePng of
        // canvas/SoftRaster.h). False, with the reason in `why` when given, when nothing was drawn yet, the read-back
        // failed or the file cannot be written. A screenshot for a machine (CI, a `--shot` option) is a window that
        // draws while hidden, on a pinned clock, pumped until it has drawn:
        //   funkgui::desktop::App app({ .vsync = false, .fixedDt = 1.0f / 60.0f });   // no waiting for the display
        //   Window* w = app.open<MyView>({ .hidden = true, .runHidden = true });
        //   for (int i = 0; i < 30 && app.pump(); ++i) {}                              // 30 frames drawn
        //   if (!w->writePng("shot.png", &why)) ...
        // A visible window needs no option: pump until it has drawn (diagnostics().ticks), then call it.
        bool writePng(const std::string& path, std::string* why = nullptr);
        using Diagnostics = DesktopHost::Diagnostics;
        Diagnostics diagnostics() const;
        SDL_Window* sdlWindow() const noexcept;

        // HostServices, as DesktopHost's.
        void   setUnboundedDrag(bool on) override;
        void   showParamMenu(ParamPort&, float x, float y) override;
        void   nudgeFullRate() override;
        double nowSeconds() const override;
        void   beginBatch() override;                // nothing: an App has no host to batch for
        void   endBatch() override;
        int    themeIndex() const override;
        int    zoomPercent() const override;
        void   setZoomPercent(int percent) override;
        std::span<const int> zoomSteps() const override;
        bool   zoomFits(int percent) const override;
        unsigned services() const override;
        bool   showMenu(const MenuRequest&, MenuCallback) override;
        void   dismissMenus() override;
        bool   chooseFiles(const FileRequest&, FilesCallback) override;
        bool   copyText(std::string_view utf8) override;
        std::string clipboardText() const override;
        bool   commandKeyIsMeta() const override;
        void   announce(std::string_view text, Announce priority) override;   // nothing: no accessibility mirror
        void   a11yFocus(uint32_t itemId) override;                           // nothing, likewise
        float  dpi() const override;                 // v0.29.0: as DesktopHost's
        // v0.29.0 (HostServices.h): setTitle(), for the Panel: the window's title at once; empty: FUNKGUI_PRODUCT_NAME.
        void   setWindowTitle(std::string_view utf8) override;

    private:
        friend class App;
        struct Impl;
        Window(App&, Panel&, std::unique_ptr<Panel> owned, WindowOptions);
        std::unique_ptr<Impl> impl_;
    };

    class App
    {
    public:
        // One a process. Opens nothing: open() does (SDL's video starts with the first window).
        explicit App(AppOptions = {});
        // Closes every window still open, then lets SDL's video go. It calls nothing of a borrowed Panel (open(Panel&)):
        // that Panel may already be gone.
        ~App();
        App(const App&) = delete;
        App& operator=(const App&) = delete;

        // A window showing `panel`, which the caller owns. nullptr when it cannot open (lastError() says why in words:
        // no display, no Vulkan driver, every bgfx slot taken, ...).
        // Lifetime (v0.29.0): a borrowed Panel must outlive its window, not the App. Its window closes (and the Panel
        // hears closeGestures()) by close(), by the user, by quit() and at the end of run(); the App's destructor
        // closes a window still open without calling its borrowed Panel. So `App app; MyPanel panel; app.open(panel);
        // return app.run();` and the Panel declared before the App are both safe. A loop of one's own (pump()) closes
        // its windows before their Panels go, or lets the App go first.
        Window* open(Panel& panel, WindowOptions = {});
        // The same, the App owning the Panel: it is destroyed after its window closed.
        Window* open(std::unique_ptr<Panel> panel, WindowOptions = {});
        // The same, the Panel made here: open<MyPanel>({ .title = "..." }, constructor arguments...).
        template <class T, class... Args>
        Window* open(WindowOptions options, Args&&... args)
        {
            return open(std::unique_ptr<Panel>(new T(std::forward<Args>(args)...)), std::move(options));
        }
        const std::string& lastError() const noexcept;

        int  run();                                  // the loop (the header comment); quit()'s code. Every window is
                                                     // closed when it returns
        bool pump();                                 // one turn; false once run() would return
        void quit(int code = 0);                     // run() returns `code` after this turn; the windows close then
        std::vector<Window*> windows() const;        // the open ones, in the order they opened

        // Any thread: `fn` runs on the main thread at the next turn, in the order posted (how a worker hands its
        // results to the UI). The App must outlive the call; what is still queued when it is destroyed never runs.
        void post(std::function<void()> fn);

        // Timers on the App's clock (nowSeconds(): the loop's, or the pinned one under AppOptions::fixedDt), run on
        // the main thread by the turn at or after their time. every() runs again `seconds` after each due time (never
        // twice in one turn: a late one is due again `seconds` after the turn it ran in). 0 is no timer.
        using TimerId = uint64_t;
        TimerId after(double seconds, std::function<void()> fn);
        TimerId every(double seconds, std::function<void()> fn);
        bool    cancel(TimerId);                     // true if it was pending
        double  nowSeconds() const;

        // Any thread: wakes the loop, every window at full rate for a moment (HostServices::nudgeFullRate's effect).
        void requestFrame();

        const AppOptions& options() const noexcept;

        // v0.29.0: the folder the application's files are read from: the running executable's directory, or on macOS
        // an application bundle's Contents/Resources/ (SDL_GetBasePath), as UTF-8 and ending with the platform's
        // separator ('/', '\\' on Windows), so `App::basePath() + "assets/photo.jpg"` names a file beside the
        // executable wherever it was started from. Empty when the system cannot tell. Any thread; needs no App and no
        // window (SDL answers it without its video).
        static std::string basePath();

        // v0.29.0: the folder the desktop hosts keep their preferences' file in (DesktopHost.h, "Preferences"), where
        // an application keeps its own small files beside it (a session, an autosave): <ENV_PREFIX>PREFS_DIR when
        // that variable is set and not empty (a test's sandbox), else SDL's preferences folder for the application
        // FUNKGUI_PREFS_FOLDER under the organisation's folder (SDL_GetPrefPath): on macOS
        // ~/Library/Application Support/<organisation>/<folder>/, on Windows %APPDATA%\<organisation>\<folder>\, on
        // Linux ~/.local/share/<organisation>/<folder>/ (or under $XDG_DATA_HOME); no organisation folder when it is
        // empty. As UTF-8, ending with the platform's separator, and made (with its parents) when missing, as SDL
        // makes its own; empty when the system cannot tell or the folder cannot be made. The organisation is the
        // process's: AppOptions::prefsOrganisation of the last App made, or, once a window has given UiPreferences
        // its file store, that window's (the one the file is in); "" before either. The same rule, in one place, names
        // the store's file, so preferencesPath() + "preferences.txt" is that file. Any thread; needs no window (SDL
        // answers it without its video).
        static std::string preferencesPath();

    private:
        friend class Window;
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}

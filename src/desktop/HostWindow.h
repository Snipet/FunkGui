#pragma once

// Internal to src/desktop/ (not API, v0.29.0): the one implementation of a Panel in an SDL3 window that DesktopHost
// (desktop/DesktopHost.h) and App's Window (desktop/App.h) are both façades over, and the process's loop they share.
//
// - HostWindow is what DesktopHost::Impl was in v0.28.0, for any number of windows at once: its window, its frame
//   (EditorHost::submitFrame's order) into its own view of the one bgfx (BgfxContext: the first window backs the
//   default swap chain, the others get framebuffers), its cadence, its unchanged-frame skipping, its menus, cursor,
//   unbounded drag, chooser, text input and drops. Its frame() records and submits and never calls bgfx::frame():
//   the loop turn does that once for every window that drew (frameAlone() does it for the event watch's frames).
// - Group is an owner of windows that runs turns of the loop: a DesktopHost (one window) or an App (any number).
//   Events are routed to the window whose SDL id they name, whichever group owns it; rawEvent is the pumping
//   group's.
// - A closed window's SDL window (and macOS's Metal view) is destroyed only once bgfx has let its view go
//   (gpu/BgfxContext.h v0.21.0, src/desktop/NativeSurface.cpp): it is hidden at once, destroyed after bgfx's next two
//   frames, or at once when it was the last window (bgfx shuts down).
//
// Main thread only, except Group::requestFrame() and the wake event's push.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/desktop/MenuOverlay.h>
#include <funkgui/gpu/BgfxSink.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/web/WebClock.h>

#include "../gpu/FrameGate.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::desktop::detail
{
    struct ChooserBox;
    class Group;

    // Everything a window is opened with: DesktopHost's Options, or App's WindowOptions and AppOptions together.
    struct WindowSpec
    {
        enum class Place : uint8_t { system, centred, at };

        std::string title;
        int   themeIndex = -1;
        bool  resizable = true;                      // only if the Panel says resizable()
        int   width = 0, height = 0;                 // a resizable Panel's first logical size; 0: the Panel's
        int   minWidth = 0, minHeight = 0;           // a resizable Panel's smallest; under the Panel's minimum: its
        int   maxWidth = 0, maxHeight = 0;           // 0: no limit
        Place place = Place::system;
        int   x = 0, y = 0;                          // Place::at, in SDL's desktop coordinates
        int   display = -1;                          // Place::centred: SDL_GetDisplays' index; -1: SDL's
        bool  borderless = false, alwaysOnTop = false, fullscreen = false, maximised = false;
        bool  hidden = false;                        // made hidden (shown by show())
        bool  runHidden = false;                     // ticked and drawn while hidden or occluded (tests, captures)
        float opacity = 1.0f;
        std::vector<uint8_t> iconRgba;               // iconW x iconH straight RGBA8; empty: none
        int   iconW = 0, iconH = 0;
        class HostWindow* parent = nullptr;
        bool  modal = false;
        std::vector<int> zoomSteps;
        int   defaultZoomPercent = 100;
        std::string zoomPrefKey;                     // "": not persisted
        bool  vsync = true;
        float fixedDt = 0.0f;
        bool  prefsFile = true;
        std::string prefsOrganisation;
        bool  moreKeys = false;                      // F1..F12 and Insert (DesktopInput.h extraKeyFromSdl)
        bool  composition = false;                   // the process asks SDL for the IME's composition (the first open)
        std::function<void(bool)> setUiAttached;
        std::function<void()> beginBatch, endBatch;
        std::function<void()> beforeTick;            // per frame of this window (DesktopHost's); App calls its own
    };

    class HostWindow
    {
    public:
        HostWindow(Panel&, HostServices& face, Group&, WindowSpec);
        ~HostWindow();

        HostWindow(const HostWindow&) = delete;
        HostWindow& operator=(const HostWindow&) = delete;

        bool open(std::string& why);
        void close();
        bool isOpen() const noexcept { return open_; }
        // The Panel may be gone (an App's borrowed Panel at the App's destruction): close() calls nothing of it.
        void letPanelGo() noexcept { panelGone = true; }

        // ---- the loop's parts -----------------------------------------------------------------------------------
        bool   pinned() const noexcept { return spec.fixedDt > 0.0f; }
        double waitMs(double now) const;             // how long the loop may sleep for this window
        bool   due(double now) const;
        void   idleIfDue(double now);
        bool   frame(double now);                    // records and submits; true: submitted (bgfx::frame() owed)
        // frame() and, if it submitted, bgfx::frame(): the event watch's frame for `eventType` (an SDL event type:
        // EXPOSED, RESIZED, PIXEL_SIZE_CHANGED). The minimum spacing never skips a frame for a size the window has not
        // drawn yet, and a size event for the size just drawn draws nothing (RESIZE_EVERY_STEP=0 restores
        // v0.28.0's rule: every event drawn unless within 4 ms of the last frame).
        void   frameAlone(double now, uint32_t eventType);
        void   handle(const SDL_Event&);
        void   woke();                               // the process's wake event: a chooser's answer, a nudge
        void   nudge() { cadence.nudge(); }

        // ---- the window ------------------------------------------------------------------------------------------
        SDL_Window* sdlWindow() const noexcept { return window; }
        SDL_WindowID id() const noexcept { return windowId; }
        Panel& panelRef() noexcept { return panel; }
        Group& group() noexcept { return group_; }
        const WindowSpec& options() const noexcept { return spec; }
        void   setTitle(const std::string&);
        std::string title() const;
        bool   setLogicalSize(int w, int h);
        bool   position(int& x, int& y) const;
        void   setPosition(int x, int y);
        void   centre();
        void   minimise();
        void   maximise();
        void   restore();
        void   setFullscreen(bool);
        void   setAlwaysOnTop(bool);
        void   show();
        void   hide();
        void   raise();
        bool   hasFocus() const;
        double displayScale() const;
        bool   capture(std::vector<std::uint8_t>& rgba, int& w, int& h, std::string& why);
        DesktopHost::Diagnostics diagnostics() const { return diag; }
        int    modalChildren = 0;                    // open modal windows whose parent this is: input is theirs
        std::function<void(bool)> onFocusChanged;

        // ---- HostServices ----------------------------------------------------------------------------------------
        void   setUnboundedDrag(bool on);
        void   nudgeFullRate() { nudge(); }
        double nowSeconds() const;
        void   beginBatch();
        void   endBatch();
        int    themeIndex() const;
        int    zoomPercent() const { return zoomTarget; }
        void   setZoomPercent(int percent);
        std::span<const int> zoomStepList() const { return zoomSteps; }
        bool   zoomFits(int percent) const;
        bool   showMenu(const MenuRequest&, MenuCallback);
        void   dismissMenus();
        bool   chooseFiles(const FileRequest&, FilesCallback);
        bool   copyText(std::string_view utf8);
        std::string clipboardText() const;
        float  dpi() const;                          // HostServices::dpi (v0.29.0)

    private:
        Panel&        panel;
        HostServices& face;
        Group&        group_;
        WindowSpec    spec;
        Canvas        canvas;
        BgfxSink      sink;
        funkgui::detail::FrameGate gate;
        PrimList      drawnList;
        uint64_t      drawnFonts = 0;                // fonts::generation() drawnList's text runs were recorded at
        bool          haveDrawn = false;
        bool          panelGone = false;             // letPanelGo()

        Theme    theme = Theme::graphite();
        int      themeIdx = 0;
        uint32_t prefsRevision = 0;

        SDL_Window*  window = nullptr;
        SDL_WindowID windowId = 0;
        void*        metalView = nullptr;
        void*        nwh = nullptr;
        bool         videoUp = false;
        bool         open_ = false;
        HostWindow*  parentWindow = nullptr;          // the parent it was opened over, while both are open

        web::FrameCadence cadence;
        double   lastFrameMs = 0.0;
        double   prevFrameMs = 0.0;                  // the frame before it (RESIZE_TRACE's spacing)
        bool     framed = false;
        double   lastIdleMs = 0.0;
        bool     firstFrameDone = false;
        double   seconds = 0.0;
        DesktopHost::Diagnostics diag{};
        uint32_t resetFor = 0;                       // the surface revision the primary's vsync reset was made for

        int    physW = 0, physH = 0;
        int    logicalW = 0, logicalH = 0;
        // v0.29.0: the live-resize remedies and their trace, read once from funkgui::env at open() (the
        // top of HostWindow.cpp, "Live resize").
        bool   resizeTrace = false;                  // RESIZE_TRACE=1
        bool   everyStep = true;                     // RESIZE_EVERY_STEP=0 turns off
        bool   fixedScale = true;                    // RESIZE_FIXED_SCALE=0 turns off
        bool   coalesce = false;                     // RESIZE_COALESCE=1 turns on
        bool   awaitingDrawable = false;             // the last frame found no framebuffer (one being made)
        bool   owesSize = false;                     // a size event was coalesced: the loop draws the latest size
        bool   heldFrame = false;                    // v0.30.0: the sink held the last frame: drawn again at once
        double queuedMs = 1.0;                       // RESIZE_QUEUED_MS: a size event this soon after burstMs is queued
        double burstMs = -1.0;                       // when the watch's last frame ended, or the last event coalesced
        uint32_t queuedSizes = 0;                    // size events delivered within kQueuedMs of that (the trace's)
        Col    layerGround{ 0, 0, 0, 0 };            // macOS: the Metal layer's background colour last set
        double sizedFor = 0.0;
        bool   resizable = false;
        bool   framing = false;                      // from step 3 of a frame to its end: dpi() is that frame's

        bool   pressed = false;
        int    pressedButton = 0;
        int    pressClicks = 1;
        bool   pressMoved = false;
        float  pressX = 0.0f, pressY = 0.0f;
        float  virtX = 0.0f, virtY = 0.0f;
        bool   unbounded = false;

        Cursor cursor = Cursor::normal;
        bool   cursorSet = false;

        bool   textOn = false;                       // SDL's text input is started for this window
        Rect   textRect{};                           // the area last told to SDL

        bool   dropping = false;                     // a file drag is over the window
        float  dropX = 0.0f, dropY = 0.0f;           // its last position, window coordinates
        std::vector<std::string> dropFiles;

        std::vector<int> zoomSteps;
        std::string      zoomPrefKey;
        int zoomDefault = 100, zoomChosen = 100, zoomTarget = 100, zoomApplied = 100;

        std::shared_ptr<ChooserBox> chooser;
        uint64_t      chooserGeneration = 0;
        FilesCallback chooserDone;
        FileRequest::Mode chooserMode = FileRequest::Mode::open;
        std::string   chooserExtension;

        MenuOverlay menu;
        uint32_t menuDrawn = 0;
        bool     menuHasPointer = false;
        bool     pressIsMenus = false;

        void   syncLayerGround();                    // macOS: the layer's background follows the clear colour
        double pixelDensity() const;
        double wantedScale() const;
        double scaleFor(int zoomPercent) const;
        float  frameDpi() const;
        bool   scaleIsFixed() const;                 // frameDpi() is wantedScale()
        void   traceResize(const char* what, double now, const char* status, double sinceMs) const;
        int    windowUnits(int logical, double s) const;
        int    minW() const;
        int    minH() const;
        void   sizeWindow();
        bool   isPrimary() const;
        void   applyReset() const;
        bool   refreshDrawable();
        void   applyTheme(int idx);
        bool   isZoomStep(int percent) const noexcept;
        int    readZoomPreference() const;
        int    fitZoom(int chosen) const;
        void   updateZoomTarget();
        void   initZoom();
        void   followZoomPreference();
        PointerEvent pointerAt(float wx, float wy, int sdlButton, int clicks) const;
        void   updateCursor(bool force = false);
        void   syncTextInput();
        void   deliverFiles();
        void   dropChooser();
        void   menuTakesPointer();
        void   setUnbounded(bool on);
        void   endPress(const PointerEvent& at, bool doubleClick);
        void   keyEvent(const SDL_KeyboardEvent&, bool down);
        void   fail(std::string& why, std::string text);
        void   releaseWindow();
    };

    // An owner of windows that runs the loop (the header comment).
    class Group
    {
    public:
        Group();
        virtual ~Group();
        Group(const Group&) = delete;
        Group& operator=(const Group&) = delete;

        virtual std::vector<HostWindow*> members() = 0;              // its open windows, in the order they opened
        virtual bool alive() = 0;                                     // whether pump() goes on
        virtual bool rawEvent(const SDL_Event&) { return false; }    // true: the event is the application's
        virtual void quitRequested() {}                               // SDL_EVENT_QUIT
        virtual void closeRequested(HostWindow&) {}                   // the window's close button
        virtual void openFiles(std::vector<std::string>) {}           // files the system asks the application to open
        virtual void afterEvents() {}                                 // the turn's events are delivered
        virtual void beforeFrames() {}                                // a frame of one of its windows is due
        virtual double clockMs(double now) const { return now; }      // the timers' clock (App)
        virtual double nextDueMs(double) const { return 1.0e300; }    // the next timer, on the loop's clock
        // The group's clock is pinned (App under AppOptions::fixedDt): it moves only a turn at a time, so a turn never
        // sleeps (a timer's distance on it is no time on the wall's).
        virtual bool clockPinned() const { return false; }

        // Any thread: wakes the loop; its windows get full rate (requestFrame()).
        void requestFrame();
        // The process's wake event arrived: the nudge requestFrame() asked for, and the group's own work.
        virtual void woke();

        // One turn of the loop (DesktopHost::pump's, for every member): false once alive() is.
        bool turn();

    private:
        std::atomic<bool> nudgeAll_{ false };
    };

    // A turn of the loop in progress (Group::turn, HostWindow::frameAlone): a window closed meanwhile is let go by bgfx
    // (and its SDL window destroyed) when the outermost scope ends, after the turn's bgfx::frame().
    struct TurnScope
    {
        TurnScope();
        ~TurnScope();
        TurnScope(const TurnScope&) = delete;
        TurnScope& operator=(const TurnScope&) = delete;
    };

    // ---- the process ----------------------------------------------------------------------------------------------
    double nowMs();
    uint32_t wakeEvent();                            // the event type requestFrame() and post() push (0: none yet)
    void   pushWake();                               // any thread
    bool   acquireVideo(std::string& why, bool composition);   // SDL's video subsystem, x11 on Linux
    void   releaseVideo();
    bool   onMainThread();
    HostWindow* findWindow(SDL_WindowID);

    // ---- the preferences' folder (App::preferencesPath; any thread) -------------------------------------------------
    // The rule for `organisation`: <ENV_PREFIX>PREFS_DIR, else SDL_GetPrefPath; UTF-8, ending with the separator, made
    // when missing; "" when unknown. The one place the rule is written: the file store's folder and preferencesPath().
    std::string prefsFolder(const std::string& organisation);
    // The process's organisation (App.h preferencesPath): an App sets it until a window installs the store, which
    // fixes it (`installed`).
    void        setPrefsOrganisation(const std::string& organisation, bool installed);
    std::string prefsOrganisation();
}

#include "HostWindow.h"

#include "DesktopSurface.h"

#include "../gpu/BgfxReset.h"
#include "../gpu/ShaderLibraryDetail.h"

#include <funkgui/canvas/FrameCompare.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/core/Config.h>
#include <funkgui/core/Env.h>
#include <funkgui/desktop/DesktopFiles.h>
#include <funkgui/desktop/DesktopInput.h>
#include <funkgui/desktop/PrefsFile.h>
#include <funkgui/gpu/BgfxContext.h>
#include <funkgui/prefs/UiPreferences.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#define SDL_MAIN_HANDLED                             // SDL_main.h for SDL_SetMainReady() only: main() is the caller's
#include <SDL3/SDL_main.h>
#if defined(__APPLE__)
  #include <SDL3/SDL_metal.h>

  #include "../gpu/MetalLayerSetup.h"
#endif

#include <bgfx/bgfx.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

// HostWindow (v0.29.0; DesktopHost.cpp's Impl of v0.28.0 for any number of windows): EditorHost.cpp's frame and
// WebHost.cpp's clock, sizing and input around a window of SDL3's. The rules that need no window are in
// desktop/DesktopInput.h, web/WebInput.h and web/WebClock.h (fg.desktop.input, fg.web.input, fg.web.clock); this file
// is SDL and bgfx around them. Choices where the headers are silent:
//
// - SDL. Each open window holds SDL's video subsystem once (SDL counts) and lets it go when its window is destroyed,
//   never SDL_Quit: an application may hold other subsystems (audio, gamepads). On Linux the video driver is asked to
//   be x11 before the first initialisation, since bgfx is given an X11 window; a video subsystem that is already up
//   on another driver is refused in words. SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE is "0": SDL_EVENT_QUIT is only a real
//   request to quit (Cmd-Q, a signal, the session ending), never a side effect of a window's close button, which a
//   window's owner may veto.
// - The window is made hidden at the Panel's size, sized for its display's scale, placed, registered with bgfx and
//   only then shown, so no frame of the system's own background is seen first.
// - The native handle bgfx gets: macOS, the CAMetalLayer of a view SDL makes for Metal (SDL_Metal_CreateView), so
//   nothing here is Objective-C; Windows, the HWND; Linux, the X11 window with the Display (src/desktop/
//   NativeSurface.cpp nativeDisplay()).
// - Vsync. BgfxContext starts and resets bgfx without vsync (src/gpu/BgfxReset.h: a plug-in's frames are paced by the
//   FramePump). Here the display paces them: after every reset the context makes, the primary window (the one on
//   bgfx's default swap chain, view 0) resets again with its size and BGFX_RESET_VSYNC (bgfx applies the last reset
//   of a frame), and again whenever its surface is made anew (BgfxContext::surfaceRevision: a resize, or the primary
//   promoted after the first window closed). The other windows never call bgfx::reset: it sizes the default swap chain.
// - Several windows. One bgfx::frame() a loop turn for every window that submitted (Group::turn), and one with nothing
//   in it while BgfxContext::framePending() (a closed window's view to let go; on Windows a resized secondary window's
//   framebuffer, made two frames after its old one went). While bgfx owes such frames the loop does not sleep, and a
//   window that could not draw meanwhile is due as soon as its framebuffer exists. The event watch runs an owed frame
//   too when its window submitted nothing (a system's modal size loop gives no loop turns), and draws into the new
//   framebuffer at once. A window whose surface BgfxContext no longer holds (a promotion that failed) registers again
//   at its next frame.
// - One press at a time: the first button down takes it, and other buttons are ignored until it comes up. SDL keeps
//   the pointer captured while a button is down, so a drag keeps arriving outside the window. A release counts as a
//   double click by SDL's click count (the system's double-click time) unless the pointer moved 4 px from the press
//   (JUCE's rule that a drag is no multiple click).
// - Menus (desktop/MenuOverlay.h) are drawn into the frame after the Panel. While one shows, every pointer, wheel
//   and key event is the menu's and the Panel gets none: it is told the pointer left (pointerExit) when the menu
//   first takes a pointer event, and its next move after the menu closed is a move again. A press the Panel took
//   before the menu opened (the click on a dropdown that opened it) stays the Panel's until its release.
// - The cursor is SDL's one cursor for the process: a window sets it only while the pointer is over it (SDL's mouse
//   focus) or over no window of the process, and sets it again when the pointer enters it.
// - File choosers are SDL's dialogs, which answer through a callback on a thread of SDL's choosing, some time later,
//   and cannot be closed from here. The callback only puts the answer in a box the window shares with it (a mutex, a
//   generation number) and wakes the loop; the loop hands it to the Panel's callback on the main thread. A chooser
//   that was replaced by a second chooseFiles, or whose window closed, still answers: into a box that no longer waits
//   for that generation, where the answer is dropped. The dialog starts in the user's Documents folder.
// - Drops. SDL tells the files of a drag only when they are dropped, on every platform (SDL_EVENT_DROP_FILE comes
//   after the drop, the positions before it), so filesInterest() cannot be asked while the drag moves. A drop whose
//   files the Panel accepts arrives as filesDragEnter(files, x, y) at the drop's position and then filesDropped(files)
//   (Panel.h's rules: only an accepted drag arrives, the last position is the drop's, no exit after a drop); a drag
//   that leaves, is cancelled or is refused arrives as nothing. A drop of text is ignored.
// - Text input follows Panel::wantsTextInput() (started at open() for every Panel that keeps its default),
//   textInputRect() goes to SDL_SetTextInputArea in window coordinates, SDL_EVENT_TEXT_EDITING to textComposition().
// - A window that is hidden or minimised neither ticks nor draws (one made with runHidden does both while hidden).
//   One that SDL reports occluded (wholly covered, or on another desktop) ticks and is not drawn, and is drawn again
//   when it is seen.
// - The event watch draws only on the main thread, never inside a frame, and not more often than every 4 ms, except
//   for a size the window has not drawn yet (below).
// - Live resize (v0.29.0). macOS and Windows resize a window inside a modal loop of the system's, where
//   SDL's events still reach the event watch (macOS: windowDidResize sends RESIZED and PIXEL_SIZE_CHANGED for each
//   step, and a 60 Hz timer sends EXPOSED; Windows likewise from WM_SIZE and its timer); each draws a frame here. The
//   window's new size is on screen at once, the frame drawn for it later (Metal presents it from its command buffer,
//   outside AppKit's transaction), so three remedies, each on by default and switchable through funkgui::env (read
//   once, at open()) for a diagnosis:
//   - RESIZE_EVERY_STEP (0 turns it off): an event whose window has a pixel size the window has not drawn is always
//     drawn, never skipped by the 4 ms spacing (which a RESIZED could fall into, just after the timer's EXPOSED: the
//     new size then waited up to 16 ms for the next timer with the old frame shown); and a RESIZED or
//     PIXEL_SIZE_CHANGED for the size the last frame drew draws nothing (each step sends both: with vsync a second,
//     identical frame waited for the display and held the next step back).
//   - RESIZE_GRAVITY (macOS; auto, top, bottom, or resize for SDL's own): the layer's contentsGravity anchors a frame
//     of another size than the layer at the window's top-left (src/gpu/MetalLayerSetup.h) instead of stretching it
//     to the layer (Core Animation's default, which bgfx samples nearest-neighbour): between a step and its frame the
//     old picture is cropped or uncovered at the right and bottom, not scaled, which read as the GUI shaking.
//   - RESIZE_FIXED_SCALE (0 turns it off): a resizable window draws at exactly its wanted scale (the display's scale
//     times the zoom), not at physH / logicalH; with a scale or zoom that is not a whole number the Panel's logical
//     size is the pixels over the scale rounded, so that ratio changed a little at every step and the whole picture
//     rescaled by a fraction of a pixel each time. Kept only while the drawable is within a pixel of that (a window
//     the Panel's limits clamp keeps the old ratio). Input follows the same scale.
//   RESIZE_TRACE=1 prints to stderr one line per event-watch frame and per resize event it did not draw for, and one
//   per new drawable size a loop frame sees: the time, what, the window in points and px, the display scale, the
//   Panel's logical size, the drawable bgfx was given, the scale drawn at, drawn or why not, ms since the last frame;
//   a drawn line adds how long its bgfx::frame() took and how many size events were delivered queued since the last
//   drawn frame (within kQueuedMs of the end of the watch's previous frame or of the previous queued one: with vsync,
//   frames that wait for a drawable show as long bgfx::frame() times followed by queued events).
//   RESIZE_COALESCE=1 (off by default; a measurement switch): such a queued size event is not drawn; the next event
//   that arrives later (a step, the system's timer EXPOSED) or the loop's next turn draws the latest size, so the last
//   step is always drawn (Diagnostics::resizeCoalesced counts them). A lone queued step then waits for that event.
//   RESIZE_QUEUED_MS=<1..1000> sets what "queued" means (kQueuedMs, 1 ms, by default): how a system delivers a
//   backlog differs (X11 hands the steps over back to back in one pump; Cocoa took longer than 1 ms between them on
//   GitHub's macOS runner), so a measurement tries a few values, and the test uses a second.
//   To test on a Mac with vsync: drag a window's corner fast with RESIZE_TRACE=1, then again with RESIZE_COALESCE=1
//   too; drawn lines whose bgfx::frame() takes about a refresh (16 ms at 60 Hz) and are followed by queued events say
//   the drawable queue is full and the picture trails the pointer, and whether coalescing shortens that is the answer.

namespace funkgui::desktop::detail
{
    namespace
    {
#if defined(__APPLE__)
        constexpr bool kApple = true;
#else
        constexpr bool kApple = false;
#endif
#if defined(__linux__)
        constexpr bool kKeepsFrame = false;          // an X11 window comes back from being unmapped without its picture
#else
        constexpr bool kKeepsFrame = true;
#endif

        constexpr double kIdlePeriodMs = 100.0;      // Panel::idle at 10 Hz, as the other hosts
        constexpr double kWatchMinMs = 4.0;          // the event watch's frames are at least this far apart
        constexpr double kQueuedMs = 1.0;            // a size event this soon after the watch's frame ended was
                                                     // delivered late, queued while that frame ran (RESIZE_COALESCE)
        constexpr float  kDragPx = 4.0f;             // a press that moved this far is no multiple click
        constexpr int    kCaptureFrames = 8;         // bgfx::frame() calls a read-back may take

        // DesktopInput.h's numbers are SDL's.
        static_assert(kModShift == SDL_KMOD_SHIFT && kModCtrl == SDL_KMOD_CTRL && kModAlt == SDL_KMOD_ALT
                      && kModGui == SDL_KMOD_GUI);
        static_assert(kButtonLeft == SDL_BUTTON_LEFT && kButtonMiddle == SDL_BUTTON_MIDDLE
                      && kButtonRight == SDL_BUTTON_RIGHT);
        static_assert(kKeyBackspace == SDLK_BACKSPACE && kKeyTab == SDLK_TAB && kKeyReturn == SDLK_RETURN
                      && kKeyEscape == SDLK_ESCAPE && kKeySpace == SDLK_SPACE && kKeyDelete == SDLK_DELETE);
        static_assert(kKeyRight == SDLK_RIGHT && kKeyLeft == SDLK_LEFT && kKeyDown == SDLK_DOWN && kKeyUp == SDLK_UP
                      && kKeyHome == SDLK_HOME && kKeyPageUp == SDLK_PAGEUP && kKeyEnd == SDLK_END
                      && kKeyPageDown == SDLK_PAGEDOWN && kKeyKeypadEnter == SDLK_KP_ENTER);
        static_assert(kKeyF1 == SDLK_F1 && kKeyF12 == SDLK_F12 && kKeyInsert == SDLK_INSERT
                      && SDLK_F12 - SDLK_F1 == 11);
        static_assert(kSdlCursorDefault == SDL_SYSTEM_CURSOR_DEFAULT && kSdlCursorText == SDL_SYSTEM_CURSOR_TEXT
                      && kSdlCursorWait == SDL_SYSTEM_CURSOR_WAIT && kSdlCursorCrosshair == SDL_SYSTEM_CURSOR_CROSSHAIR
                      && kSdlCursorProgress == SDL_SYSTEM_CURSOR_PROGRESS
                      && kSdlCursorNwse == SDL_SYSTEM_CURSOR_NWSE_RESIZE
                      && kSdlCursorNesw == SDL_SYSTEM_CURSOR_NESW_RESIZE && kSdlCursorEw == SDL_SYSTEM_CURSOR_EW_RESIZE
                      && kSdlCursorNs == SDL_SYSTEM_CURSOR_NS_RESIZE && kSdlCursorMove == SDL_SYSTEM_CURSOR_MOVE
                      && kSdlCursorNotAllowed == SDL_SYSTEM_CURSOR_NOT_ALLOWED
                      && kSdlCursorPointer == SDL_SYSTEM_CURSOR_POINTER);

        // funkgui::env(name) is `value` exactly.
        bool envIs(const char* name, std::string_view value)
        {
            const char* v = funkgui::env(name);
            return v != nullptr && std::string_view(v) == value;
        }

        std::string sdlError(const char* what)
        {
            const char* e = SDL_GetError();
            std::string why = what;
            if (e != nullptr && *e != 0)
            {
                why += ": ";
                why += e;
            }
            return why;
        }

        // The process's share (the top of this file).
        struct Process
        {
            std::vector<HostWindow*> windows;        // open, in the order they opened
            std::vector<Group*> groups;
            std::atomic<uint32_t> wake{ 0 };
            std::atomic<SDL_ThreadID> mainThread{ 0 };   // set by the first acquireVideo; read by the event watch
            int  videoRefs = 0;
            bool watching = false;
            bool inFrame = false;                    // a window is recording or submitting
            // v0.29.0: turns of the loop (and the event watch's frames) in progress. While one is, a window closed
            // (from a Panel's tick, draw or input, a timer, a post, a callback) is hidden and detached at once, and
            // let go by bgfx only when the turn ends, after its bgfx::frame(): `releases` holds those.
            int  turnDepth = 0;
            std::vector<std::function<void()>> releases;
            SDL_Cursor* cursors[SDL_SYSTEM_CURSOR_COUNT] = {};
        };

        Process& process()
        {
            static Process p;
            return p;
        }

        // SDL runs event watches on the thread that pushes the event: any thread for the wake event (post(),
        // requestFrame(), a file dialog's answer). So the type is tested first (the wake event is never a redraw),
        // then the thread, and only then the main thread's state.
        bool SDLCALL watch(void*, SDL_Event* event)
        {
            if (event == nullptr)
                return true;
            const bool redraw = event->type == SDL_EVENT_WINDOW_EXPOSED
                             || event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED
                             || event->type == SDL_EVENT_WINDOW_RESIZED;
            if (!redraw || !onMainThread())
                return true;
            if (process().inFrame)
                return true;
            if (HostWindow* w = findWindow(event->window.windowID))
                w->frameAlone(nowMs(), event->type); // the window's own minimum spacing and gate apply
            return true;
        }

        // Once a process: UiPreferences gets its file store (DesktopHost.h, "Preferences").
        void installPrefsFile(const std::string& organisation)
        {
            static bool installed = false;
            if (installed)
                return;
            installed = true;
            setPrefsOrganisation(organisation, true);
            const std::string folder = prefsFolder(organisation);
            if (!folder.empty())
                UiPreferences::get().setBackend(prefsFileBackend(folder + kPrefsFileName));
        }

        struct PrefsOrganisation
        {
            std::mutex  lock;
            std::string name;
            bool        fixed = false;
        };

        PrefsOrganisation& organisationState()
        {
            static PrefsOrganisation o;
            return o;
        }
    }

    //==================================================================================================================
    // The preferences' folder
    //==================================================================================================================

    std::string prefsFolder(const std::string& organisation)
    {
#if defined(_WIN32)
        constexpr char kSeparator = '\\';
#else
        constexpr char kSeparator = '/';
#endif
        const char* dir = funkgui::env("PREFS_DIR");
        if (dir == nullptr || *dir == 0)
        {
            char* made = SDL_GetPrefPath(organisation.c_str(), FUNKGUI_PREFS_FOLDER);
            if (made == nullptr)
                return {};
            std::string folder = made;               // SDL made the folder; the path ends in a separator
            SDL_free(made);
            return folder;
        }
        std::string folder = dir;
        if (folder.back() != '/' && folder.back() != kSeparator)
            folder.push_back(kSeparator);
        std::error_code ec;
        const std::filesystem::path p(std::u8string(folder.begin(), folder.end()));
        std::filesystem::create_directories(p, ec);  // there already is no error
        if (!std::filesystem::is_directory(p, ec))
            return {};
        return folder;
    }

    void setPrefsOrganisation(const std::string& organisation, bool installed)
    {
        PrefsOrganisation& o = organisationState();
        const std::lock_guard<std::mutex> hold(o.lock);
        if (o.fixed)
            return;
        o.name = organisation;
        o.fixed = installed;
    }

    std::string prefsOrganisation()
    {
        PrefsOrganisation& o = organisationState();
        const std::lock_guard<std::mutex> hold(o.lock);
        return o.name;
    }

    //==================================================================================================================
    // The process
    //==================================================================================================================

    double nowMs()
    {
        return static_cast<double>(SDL_GetTicksNS()) * 1.0e-6;
    }

    uint32_t wakeEvent()
    {
        return process().wake.load();
    }

    void pushWake()
    {
        const uint32_t type = wakeEvent();
        if (type == 0)
            return;
        SDL_Event e{};
        e.type = type;
        SDL_PushEvent(&e);                           // any thread
    }

    bool onMainThread()
    {
        return SDL_GetCurrentThreadID() == process().mainThread.load();
    }

    bool acquireVideo(std::string& why, bool composition)
    {
        Process& p = process();
        SDL_SetMainReady();                          // this library never takes over main()
        if (SDL_WasInit(SDL_INIT_VIDEO) == 0)
        {
#if defined(__linux__)
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
#endif
            if (composition)
                SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
        }
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            why = sdlError("SDL could not start its video subsystem (is there a display?)");
            return false;
        }
        ++p.videoRefs;
        SDL_ThreadID unset = 0;                      // the main thread is the first to start the video; it stays
        p.mainThread.compare_exchange_strong(unset, SDL_GetCurrentThreadID());
#if defined(__linux__)
        const char* driver = SDL_GetCurrentVideoDriver();
        const std::string name = driver != nullptr ? driver : "";
        if (name != "x11")
        {
            releaseVideo();
            why = "SDL's video driver is '" + name + "': FunkGui::desktop draws into an X11 window "
                  "(on Wayland through XWayland)";
            return false;
        }
#endif
        if (p.wake.load() == 0)
        {
            const uint32_t type = SDL_RegisterEvents(1);
            p.wake.store(type);                      // 0: SDL has no event type left; nothing wakes
        }
        return true;
    }

    void releaseVideo()
    {
        Process& p = process();
        if (p.videoRefs <= 0)
            return;
        if (--p.videoRefs == 0)
            for (SDL_Cursor*& c : p.cursors)
            {
                if (c != nullptr)
                    SDL_DestroyCursor(c);
                c = nullptr;
            }
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    HostWindow* findWindow(SDL_WindowID id)
    {
        if (id == 0)
            return nullptr;
        for (HostWindow* w : process().windows)
            if (w->id() == id)
                return w;
        return nullptr;
    }

    //==================================================================================================================
    // Group: the loop
    //==================================================================================================================

    Group::Group()
    {
        process().groups.push_back(this);
    }

    Group::~Group()
    {
        auto& g = process().groups;
        g.erase(std::remove(g.begin(), g.end(), this), g.end());
    }

    void Group::requestFrame()
    {
        if (!nudgeAll_.exchange(true))
            pushWake();                              // one wake in the queue is enough
    }

    void Group::woke()
    {
        if (nudgeAll_.exchange(false))
            for (HostWindow* w : members())
                w->nudge();
    }

    TurnScope::TurnScope()
    {
        ++process().turnDepth;
    }

    TurnScope::~TurnScope()
    {
        Process& p = process();
        if (--p.turnDepth > 0 || p.releases.empty())
            return;
        while (!p.releases.empty())                  // a release may not add one, but stay safe if it does
        {
            std::vector<std::function<void()>> run;
            run.swap(p.releases);
            for (auto& fn : run)
                fn();
        }
        if (p.windows.empty())
            setNativeDisplay(nullptr);
    }

    bool Group::turn()
    {
        const TurnScope scope;                       // windows closed in this turn are let go after its frame
        if (!alive())
            return false;

        // How long the loop may sleep: until the first of its windows is due by its cadence (no longer than its next
        // idle call), or the group's next timer. A pinned window sleeps nothing: every turn draws it.
        double now = nowMs();
        std::vector<HostWindow*> mine = members();
        double wait = mine.empty() ? 1000.0 : std::numeric_limits<double>::max();
        for (HostWindow* w : mine)
            wait = std::min(wait, w->waitMs(now));
        wait = std::min(wait, nextDueMs(clockMs(now)) - clockMs(now));
        if (!(wait > 0.0) || clockPinned())
            wait = 0.0;

        Process& p = process();
        SDL_Event e;
        const auto waitFor = static_cast<Sint32>(std::min(wait, 1.0e6));
        bool got = p.videoRefs > 0 && (wait >= 1.0 ? SDL_WaitEventTimeout(&e, waitFor) : SDL_PollEvent(&e));
        while (got)
        {
            if (!rawEvent(e))
            {
                const uint32_t type = e.type;
                if (type == wakeEvent() && type != 0)
                {
                    for (HostWindow* w : std::vector<HostWindow*>(p.windows))
                        if (w->isOpen())
                            w->woke();
                    for (Group* g : std::vector<Group*>(p.groups))
                        g->woke();
                }
                else if (type == SDL_EVENT_QUIT)
                {
                    for (Group* g : std::vector<Group*>(p.groups))
                        g->quitRequested();
                }
                else if (type == SDL_EVENT_DROP_FILE && e.drop.windowID == 0)
                {
                    // A file the system asks the application to open (macOS: dropped on its icon, "Open With").
                    if (e.drop.data != nullptr)
                        openFiles({ std::string(e.drop.data) });
                }
                else if (SDL_Window* sw = SDL_GetWindowFromEvent(&e))
                {
                    if (HostWindow* w = findWindow(SDL_GetWindowID(sw)))
                    {
                        if (type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                            w->group().closeRequested(*w);
                        else
                            w->handle(e);
                    }
                }
            }
            got = alive() && SDL_PollEvent(&e);
        }
        afterEvents();
        if (!alive())
            return false;

        now = nowMs();
        mine = members();
        for (HostWindow* w : mine)
            w->idleIfDue(now);
        bool anyDue = false;
        for (HostWindow* w : mine)
            anyDue = anyDue || w->due(now);
        if (anyDue)
            beforeFrames();
        bool submitted = false;
        for (HostWindow* w : members())              // beforeFrames may have opened or closed some
            if (w->isOpen() && w->due(now))
                submitted = w->frame(now) || submitted;
        auto& ctx = BgfxContext::get();
        if (submitted || (ctx.valid() && ctx.framePending()))
        {
            bgfx::frame();
            ctx.afterFrame();
        }
        return alive();
    }

    //==================================================================================================================
    // A file dialog's answer (the top of this file)
    //==================================================================================================================

    // What a file dialog's callback shares with the window. `waiting` is the generation of the request whose answer
    // the window still wants (0: none); an answer for another generation is dropped.
    struct ChooserBox
    {
        std::mutex mutex;
        uint64_t waiting = 0;
        bool     answered = false;
        std::vector<std::string> paths;
    };

    namespace
    {
        // One dialog's context, owned by its callback.
        struct ChooserCall
        {
            std::shared_ptr<ChooserBox> box;
            uint64_t generation = 0;
            std::vector<SDL_DialogFileFilter> filters;
            std::string filterName, filterPattern, location;
            SDL_PropertiesID props = 0;
        };

        void SDLCALL chooserAnswered(void* userdata, const char* const* files, int)
        {
            const std::unique_ptr<ChooserCall> call(static_cast<ChooserCall*>(userdata));
            if (call->props != 0)
                SDL_DestroyProperties(call->props);
            std::vector<std::string> paths;
            if (files != nullptr)                    // nullptr: the dialog failed; no file: the user cancelled
                for (const char* const* f = files; *f != nullptr; ++f)
                    paths.emplace_back(*f);
            ChooserBox& box = *call->box;
            {
                const std::lock_guard<std::mutex> lock(box.mutex);
                if (box.waiting != call->generation)
                    return;                          // replaced, or its window closed: nobody waits for this answer
                box.paths = std::move(paths);
                box.answered = true;
            }
            pushWake();                              // any thread: the loop delivers the answer
        }
    }

    //==================================================================================================================
    // HostWindow: sizes
    //==================================================================================================================

    HostWindow::HostWindow(Panel& p, HostServices& f, Group& g, WindowSpec s)
        : panel(p), face(f), group_(g), spec(std::move(s)), canvas(FontService::get().atlas()),
          chooser(std::make_shared<ChooserBox>())
    {
    }

    HostWindow::~HostWindow()
    {
        close();
    }

    double HostWindow::displayScale() const
    {
        const float s = window != nullptr ? SDL_GetWindowDisplayScale(window) : 0.0f;
        return s > 0.05f ? static_cast<double>(s) : 1.0;
    }

    double HostWindow::pixelDensity() const
    {
        const float d = window != nullptr ? SDL_GetWindowPixelDensity(window) : 0.0f;
        return d > 0.05f ? static_cast<double>(d) : 1.0;
    }

    // Physical px per logical px the window is to be sized for: the display's content scale times the zoom.
    double HostWindow::wantedScale() const
    {
        return scaleFor(zoomApplied);
    }

    double HostWindow::scaleFor(int zoomPercent) const
    {
        return displayScale() * static_cast<double>(zoomPercent) / 100.0;
    }

    // The frame's dpi (FrameInfo::dpi): the drawable's height in px over the logical height, 1 when not > 0.05.
    float HostWindow::frameDpi() const
    {
        if (scaleIsFixed())
            return static_cast<float>(wantedScale());
        const float d = logicalH > 0 ? static_cast<float>(physH) / static_cast<float>(logicalH) : 1.0f;
        return d > 0.05f ? d : 1.0f;
    }

    // A resizable window draws at its wanted scale while the drawable is that scale times the Panel's size, give or
    // take the rounding of the logical size (the top of this file, "Live resize").
    bool HostWindow::scaleIsFixed() const
    {
        if (!fixedScale || !resizable || physW < 1 || physH < 1 || logicalW < 1 || logicalH < 1)
            return false;
        const double s = wantedScale();
        if (s <= 0.05)
            return false;
        return std::fabs(static_cast<double>(physW) - static_cast<double>(logicalW) * s) < std::max(1.0, s * 0.5 + 1e-9)
            && std::fabs(static_cast<double>(physH) - static_cast<double>(logicalH) * s) < std::max(1.0, s * 0.5 + 1e-9);
    }

    void HostWindow::traceResize(const char* what, double now, const char* status, double sinceMs) const
    {
        int ww = 0, wh = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        std::fprintf(stderr,
                     "resize %10.3f ms  %-12s window %dx%d pt %dx%d px  scale %.3f  panel %dx%d  drawable %dx%d  "
                     "dpi %.4f  %s  +%.3f ms\n",
                     now, what, ww, wh, pw, ph, displayScale(), logicalW, logicalH, physW, physH,
                     static_cast<double>(frameDpi()), status,
                     sinceMs);
    }

    // HostServices::dpi: in a frame (from step 3 on), that frame's; between frames, the next one's as far as it is
    // known: the drawable as it stands when the window is sized for the scale the next frame wants (the same zoom, the
    // same display), else the logical height at that scale in the window's pixels.
    float HostWindow::dpi() const
    {
        if (!open_ || window == nullptr)
            return 1.0f;
        if (framing)
            return frameDpi();
        const double s = scaleFor(zoomTarget);
        const int lh = resizable ? logicalH : std::max(1, panel.height());
        if (s == sizedFor && lh == logicalH)
            return frameDpi();
        const double px = std::lround(static_cast<double>(windowUnits(lh, s)) * pixelDensity());
        const float d = static_cast<float>(px) / static_cast<float>(lh);
        return d > 0.05f ? d : 1.0f;
    }

    // Logical px -> window coordinates at scale `s`.
    int HostWindow::windowUnits(int logical, double s) const
    {
        return std::max(1, static_cast<int>(std::lround(static_cast<double>(logical) * s / pixelDensity())));
    }

    int HostWindow::minW() const
    {
        return std::max(panel.minWidth(), spec.minWidth);
    }

    int HostWindow::minH() const
    {
        return std::max(panel.minHeight(), spec.minHeight);
    }

    // The window takes the size of logicalW x logicalH at the wanted scale; a resizable one also its limits.
    void HostWindow::sizeWindow()
    {
        const double s = wantedScale();
        sizedFor = s;
        if (resizable)
        {
            SDL_SetWindowMinimumSize(window, windowUnits(minW(), s), windowUnits(minH(), s));
            SDL_SetWindowMaximumSize(window, spec.maxWidth > 0 ? windowUnits(spec.maxWidth, s) : 0,
                                     spec.maxHeight > 0 ? windowUnits(spec.maxHeight, s) : 0);
            // A maximised or full-screen window keeps the size the system gave it.
            if ((SDL_GetWindowFlags(window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0)
                return;
        }
        SDL_SetWindowSize(window, windowUnits(logicalW, s), windowUnits(logicalH, s));
    }

    // The window on bgfx's default swap chain (view 0; the others have views 1..kMaxWindows).
    bool HostWindow::isPrimary() const
    {
        auto& ctx = BgfxContext::get();
        return nwh != nullptr && ctx.owns(nwh) && ctx.viewIdFor(nwh) == 0;
    }

    void HostWindow::applyReset() const
    {
        if (physW > 0 && physH > 0 && isPrimary())
            bgfx::reset(static_cast<uint32_t>(physW), static_cast<uint32_t>(physH),
                        funkgui::detail::kBgfxResetFlags | (spec.vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE));
    }

    // Step 3 of the frame: the window's size for the Panel, the Panel's size for the window, bgfx's drawable.
    // False when the window has no pixels to draw into.
    bool HostWindow::refreshDrawable()
    {
        const double s = wantedScale();
        bool sized = false;
        if (!resizable)
        {
            // A fixed Panel: the window follows its size (which a host application may change between frames),
            // the display's scale and the zoom.
            if (panel.width() != logicalW || panel.height() != logicalH || s != sizedFor)
            {
                logicalW = panel.width();
                logicalH = panel.height();
                sizeWindow();
                sized = true;
            }
        }
        else if (s != sizedFor)
        {
            sizeWindow();                            // the same logical size on the new display or at the new zoom
            sized = true;
        }
        // The new size is the window's before this frame ticks and draws (the header's step 1): where the window
        // system resizes asynchronously (X11, where the window manager answers the request) SDL waits for it, up to
        // its own bound (100 ms on X11). A size that has not arrived by then is drawn as the window has it, at that
        // size's dpi, until it arrives (a later frame's step 3).
        if (sized)
            SDL_SyncWindow(window);

        int pw = 0, ph = 0;
        if (!SDL_GetWindowSizeInPixels(window, &pw, &ph) || pw < 1 || ph < 1)
            return false;
        if (resizable)
        {
            int lw = static_cast<int>(std::lround(static_cast<double>(pw) / s));
            int lh = static_cast<int>(std::lround(static_cast<double>(ph) / s));
            lw = std::max(lw, minW());
            lh = std::max(lh, minH());
            if (spec.maxWidth > 0)
                lw = std::min(lw, spec.maxWidth);
            if (spec.maxHeight > 0)
                lh = std::min(lh, spec.maxHeight);
            if (lw != panel.width() || lh != panel.height())
                panel.resize(lw, lh);
            logicalW = panel.width();
            logicalH = panel.height();
        }
        auto& ctx = BgfxContext::get();
        if (pw != physW || ph != physH)
        {
            physW = pw;
            physH = ph;
            ctx.resizeWindow(nwh, physW, physH);
            if (resizeTrace)
                traceResize("drawable", lastFrameMs, "a frame for a new drawable size", lastFrameMs - prevFrameMs);
        }
        // The primary's vsync after any reset the context made: its registration, a resize, a promotion.
        const uint32_t rev = ctx.surfaceRevision(nwh);
        if (rev != resetFor && isPrimary())
        {
            resetFor = rev;
            applyReset();
        }
        return true;
    }

    // ---- theme and zoom ---------------------------------------------------------------------------------------------

    void HostWindow::applyTheme(int idx)
    {
        themeIdx = std::clamp(idx, 0, Theme::kCount - 1);
        theme = Theme::byIndex(themeIdx);
    }

    void HostWindow::syncLayerGround()
    {
#if defined(__APPLE__)
        const Col g = theme.ground;
        if (nwh == nullptr || (g.r == layerGround.r && g.g == layerGround.g && g.b == layerGround.b && layerGround.a == 255))
            return;
        if (funkgui::detail::setMetalLayerBackground(nwh, static_cast<float>(g.r) / 255.0f,
                                                     static_cast<float>(g.g) / 255.0f, static_cast<float>(g.b) / 255.0f))
            layerGround = { g.r, g.g, g.b, 255 };
#endif
    }

    bool HostWindow::isZoomStep(int percent) const noexcept
    {
        return std::binary_search(zoomSteps.begin(), zoomSteps.end(), percent);
    }

    int HostWindow::readZoomPreference() const
    {
        if (zoomSteps.empty())
            return 100;
        if (zoomPrefKey.empty())
            return zoomDefault;
        const int v = UiPreferences::get().getInt(zoomPrefKey.c_str(), zoomDefault, std::numeric_limits<int>::min(),
                                                  std::numeric_limits<int>::max());
        return isZoomStep(v) ? v : zoomDefault;
    }

    // The largest step at or below `chosen` whose window fits the usable area of the window's display, in logical px
    // at 100 % (web::fitZoom's rule; an unknown area fits everything).
    int HostWindow::fitZoom(int chosen) const
    {
        int areaW = 0, areaH = 0;
        SDL_Rect usable{};
        const SDL_DisplayID display = window != nullptr ? SDL_GetDisplayForWindow(window) : 0;
        if (display != 0 && SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > 0)
        {
            int top = 0, left = 0, bottom = 0, right = 0;
            if (!SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right))
                top = left = bottom = right = 0;
            const double perLogical = displayScale() / pixelDensity();    // window units per logical px at 100 %
            areaW = std::max(1, static_cast<int>(static_cast<double>(usable.w - left - right) / perLogical));
            areaH = std::max(1, static_cast<int>(static_cast<double>(usable.h - top - bottom) / perLogical));
        }
        return web::fitZoom(zoomSteps, chosen, logicalW, logicalH, areaW, areaH);
    }

    void HostWindow::updateZoomTarget()
    {
        zoomTarget = zoomSteps.empty() ? 100 : fitZoom(zoomChosen);
    }

    void HostWindow::initZoom()
    {
        zoomSteps = web::cleanZoomSteps(spec.zoomSteps);
        zoomPrefKey = spec.zoomPrefKey;
        zoomDefault = web::nearestZoomStep(zoomSteps, spec.defaultZoomPercent);
        zoomChosen = readZoomPreference();
        zoomTarget = zoomChosen;                     // fitted once the window exists (open())
        zoomApplied = zoomTarget;
    }

    void HostWindow::followZoomPreference()
    {
        if (zoomSteps.empty() || zoomPrefKey.empty())
            return;
        const int chosen = readZoomPreference();
        if (chosen == zoomChosen)
            return;
        zoomChosen = chosen;
        updateZoomTarget();
    }

    //==================================================================================================================
    // The loop's parts
    //==================================================================================================================

    double HostWindow::waitMs(double now) const
    {
        // Until the next frame is due by the cadence, and no longer than the next idle call. At full rate a frame is
        // due at once after a vsync-paced one (the wait was inside bgfx::frame()). Under a pinned clock nothing waits.
        if (!open_ || !framed || pinned())
            return open_ ? 0.0 : std::numeric_limits<double>::max();
        // bgfx owes frames (a resized secondary window's framebuffer on Windows, a closed window's view): the turn runs
        // them now, not an idle period later; and a size the watch coalesced is drawn by the next turn.
        const auto& ctx = BgfxContext::get();
        if (owesSize || heldFrame || (ctx.valid() && (ctx.framePending() || (awaitingDrawable && ctx.drawable(nwh)))))
            return 0.0;
        const double period = cadence.wantedFullRate() ? web::FrameCadence::kFullMinMs : web::FrameCadence::kIdleMinMs;
        return std::min(lastFrameMs + period - now, lastIdleMs + kIdlePeriodMs - now);
    }

    bool HostWindow::due(double now) const
    {
        if (!open_)
            return false;
        if (pinned() || owesSize || heldFrame)
            return true;
        // A window that could not draw while its framebuffer was being made draws as soon as it can.
        const auto& ctx = BgfxContext::get();
        if (awaitingDrawable && ctx.valid() && ctx.drawable(nwh))
            return true;
        return cadence.due(now, false);
    }

    void HostWindow::idleIfDue(double now)
    {
        if (open_ && now - lastIdleMs >= kIdlePeriodMs)
        {
            lastIdleMs = now;
            panel.idle(nowSeconds());
        }
    }

    void HostWindow::frameAlone(double now, uint32_t eventType)
    {
        if (!open_)
            return;
        const char* what = eventType == SDL_EVENT_WINDOW_RESIZED              ? "RESIZED"
                         : eventType == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED   ? "PIXEL_SIZE"
                         : eventType == SDL_EVENT_WINDOW_EXPOSED              ? "EXPOSED"
                                                                              : "event";
        auto& ctx = BgfxContext::get();
        // A size the window has not drawn yet is never skipped, and a size event for the size the last frame drew
        // draws nothing new (the top of this file, "Live resize"). A size a frame read but could not draw (its
        // framebuffer was being made: gpu/BgfxContext.h drawable()) is still owed while bgfx waits for frames.
        int pw = 0, ph = 0;
        const bool known = SDL_GetWindowSizeInPixels(window, &pw, &ph);
        const bool newSize = known && (pw != physW || ph != physH);
        const bool undrawn = known && haveDrawn && (pw != diag.physW || ph != diag.physH);
        const bool owed = newSize || (undrawn && ctx.valid() && (ctx.framePending() || awaitingDrawable));
        const bool sizeEvent = eventType == SDL_EVENT_WINDOW_RESIZED || eventType == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
        if (everyStep && known && !newSize && sizeEvent && framed && haveDrawn && pw == diag.physW && ph == diag.physH)
        {
            ++diag.resizeSkipped;
            if (resizeTrace)
                traceResize(what, now, "skipped: the last frame drew this size", now - lastFrameMs);
            return;
        }
        // RESIZE_COALESCE=1: a size event delivered within kQueuedMs of the end of this watch's last frame (or of the
        // last event coalesced so) was queued while that frame ran; it is left for the next event that comes later (a
        // step, the system's timer EXPOSED) or the loop's next turn, which draw the latest size.
        const bool queued = sizeEvent && burstMs >= 0.0 && now - burstMs <= queuedMs;
        if (queued)
        {
            ++queuedSizes;
            burstMs = now;
        }
        if (coalesce && queued && (newSize || undrawn))
        {
            ++diag.resizeCoalesced;
            owesSize = true;
            if (resizeTrace)
                traceResize(what, now, "skipped: coalesced (queued while a frame ran)", now - lastFrameMs);
            return;
        }
        if (framed && now - lastFrameMs < kWatchMinMs && !(everyStep && owed))
        {
            if (sizeEvent)
                ++diag.resizeSkipped;
            if (resizeTrace)
                traceResize(what, now, "skipped: within 4 ms of the last frame", now - lastFrameMs);
            return;
        }
        const TurnScope scope;                       // a window closed by this frame is let go after it
        gate.lost();                                 // whatever was on screen, the event says to draw again
        const double since = framed ? now - lastFrameMs : 0.0;
        const bool fresh = newSize || undrawn;
        bool submitted = frame(now);
        int pending = 0;
        if (!submitted && open_ && ctx.valid() && ctx.framePending())
        {
            // bgfx waits for frames this window cannot submit (its framebuffer is made two frames after its old one
            // went, on Windows): inside a system's modal size loop only this watch gives them, as Group::turn does
            // outside it. A frame that makes the framebuffer is followed at once by the frame that draws into it.
            const bool couldDraw = ctx.drawable(nwh);
            bgfx::frame();
            ctx.afterFrame();
            ++diag.pendingFrames;
            ++pending;
            if (!couldDraw && open_ && ctx.owns(nwh) && ctx.drawable(nwh))
                submitted = frame(now);
        }
        double frameMs = 0.0;
        if (submitted)
        {
            const double before = nowMs();
            bgfx::frame();
            ctx.afterFrame();
            frameMs = nowMs() - before;
            if (fresh)
                ++diag.resizeFrames;
        }
        else if (sizeEvent)
            ++diag.resizeSkipped;
        if (submitted || pending > 0)
            burstMs = nowMs();
        if (resizeTrace && open_)
        {
            char status[160];
            if (submitted)
                std::snprintf(status, sizeof status, "%s  bgfx::frame %.3f ms  queued %u%s",
                              fresh ? "drawn (a new size)" : "drawn", frameMs, queuedSizes,
                              pending > 0 ? "  after a frame bgfx owed" : "");
            else
                std::snprintf(status, sizeof status, "%s",
                              pending > 0 ? "skipped: no framebuffer yet (ran a frame bgfx owed)"
                                          : "skipped: the frame drew nothing (hidden, occluded, no drawable)");
            traceResize(what, now, status, since);
        }
        if (submitted)
            queuedSizes = 0;
    }

    //==================================================================================================================
    // The frame (EditorHost::submitFrame's order)
    //==================================================================================================================

    bool HostWindow::frame(double now)
    {
        Process& p = process();
        if (p.inFrame || !open_)
            return false;
        struct Guard
        {
            bool& flag;
            explicit Guard(bool& f) : flag(f) { flag = true; }
            ~Guard() { flag = false; }
        } guard(p.inFrame);

        owesSize = false;                            // a coalesced size: this frame reads the latest one
        const bool again = std::exchange(heldFrame, false);   // drawn whatever the Panel says now (step 5)
        const float dt = cadence.advance(now);
        prevFrameMs = framed ? lastFrameMs : now;
        lastFrameMs = now;
        framed = true;
        diag.fps = cadence.fps();

        // 1. The preferences: the theme unless one is pinned, the zoom. Then a zoom chosen since the last frame.
        {
            auto& prefs = UiPreferences::get();
            if (prefs.revision() != prefsRevision)
            {
                prefsRevision = prefs.revision();
                if (spec.themeIndex < 0)
                    applyTheme(prefs.theme());
                followZoomPreference();
            }
            zoomApplied = zoomTarget;                // refreshDrawable() sizes the window for it
            syncLayerGround();
        }

        // 2. A hidden or minimised window draws nothing and its Panel is not ticked (a window made to run hidden is
        //    a test's: it runs).
        const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
        if ((flags & SDL_WINDOW_MINIMIZED) != 0 || ((flags & SDL_WINDOW_HIDDEN) != 0 && !spec.runHidden))
        {
            gate.lost();
            cadence.requestRate(false);
            return false;
        }

        // 3. The drawable. A window the context no longer holds (a promotion that failed) registers again.
        auto& ctx = BgfxContext::get();
        if (!ctx.owns(nwh) && !ctx.acquire(nwh, std::max(1, physW), std::max(1, physH)))
        {
            gate.lost();
            cadence.requestRate(false);
            return false;
        }
        if (!ctx.valid() || !refreshDrawable() || !ctx.drawable(nwh))
        {
            awaitingDrawable = ctx.valid() && ctx.owns(nwh) && !ctx.drawable(nwh);   // its framebuffer is being made
            gate.lost();
            cadence.requestRate(false);
            return false;
        }
        awaitingDrawable = false;
        // From here to the end of the frame dpi() is this frame's: the drawable just read.
        struct Framing
        {
            bool& flag;
            explicit Framing(bool& f) : flag(f) { flag = true; }
            ~Framing() { flag = false; }
        } framingNow(framing);

        // 4. Advance the Panel: seconds, never frames; the pinned dt when one is set. The application's hook first.
        const bool firstFrame = !firstFrameDone;
        firstFrameDone = true;
        const bool fixedClock = pinned();
        const float tickDt = fixedClock ? spec.fixedDt : dt;
        // From here the window's own code may close it (Window::close(), DesktopHost::close(), App::quit() closes
        // later), or another window: a closed one is neither drawn nor submitted (close() defers bgfx's release to
        // the end of the turn, so nothing this frame touches has gone).
        if (spec.beforeTick)
            spec.beforeTick();
        if (!open_)
            return false;
        panel.tick(tickDt);
        seconds += static_cast<double>(tickDt);
        ++diag.ticks;
        if (!open_)
            return false;
        syncTextInput();

        // 5. Whether to draw (gpu/EditorHost.h "Unchanged frames").
        const bool panelWants = panel.needsDraw();
        if (!open_)
            return false;
        const bool reachesScreen = (flags & SDL_WINDOW_OCCLUDED) == 0;
        funkgui::detail::SurfaceState state;
        state.surface = ctx.surfaceRevision(nwh);
        state.physW = physW;
        state.physH = physH;
        state.logicalW = logicalW;
        state.logicalH = logicalH;
        state.theme = themeIdx;
        state.images = images::generation();
        state.shaders = shaders::detail::generation();
        state.fonts = fonts::generation();
        menu.setBounds(static_cast<float>(logicalW), static_cast<float>(logicalH));
        const bool always = firstFrame || fixedClock || !kKeepsFrame;
        const bool forced = always || again || menu.revision() != menuDrawn || gate.mustDraw(state, reachesScreen);
        const auto finish = [this]
        {
            if (open_)
                cadence.requestRate(panel.wantsFullRate());
        };
        // An occluded window is ticked and not drawn: nothing of it is on screen, and on macOS a frame for it would
        // wait for a drawable the display never takes. The gate draws it again when SDL says it is seen.
        if (!reachesScreen && !spec.runHidden)
        {
            ++diag.skipped;
            gate.lost();
            finish();
            return false;
        }
        if (!forced && !panelWants)
        {
            ++diag.skipped;
            finish();
            return false;
        }

        // Record.
        FrameInfo info;
        info.logicalW = logicalW;
        info.logicalH = logicalH;
        const float dpi = frameDpi();
        info.dpi = dpi;
        info.clear = theme.ground;
        info.textGamma = theme.textGamma;
        info.theme = themeIdx;
        info.seconds = static_cast<float>(seconds);
        info.frame = diag.ticks;
        info.dt = tickDt;
        info.fixedClock = fixedClock;
        info.displayLinked = spec.vsync && !fixedClock;
        info.fps = fixedClock ? 0.0f : cadence.fps();
        info.fullRate = cadence.wantedFullRate();
        info.overflows = diag.overflows;
        canvas.begin(info);
        state.fonts = fonts::generation();           // the runs' own: begin() rebuilds a full atlas before recording
        panel.draw(canvas, theme);
        if (!open_)
        {
            static_cast<void>(canvas.end());
            return false;
        }
        menu.draw(canvas);                           // over the Panel's frame; nothing while no menu shows
        menuDrawn = menu.revision();
        const PrimList& list = canvas.end();

        diag.scale = static_cast<double>(dpi);
        diag.displayScale = displayScale();
        diag.zoomPercent = zoomApplied;
        diag.physW = physW;
        diag.physH = physH;
        diag.logicalW = logicalW;
        diag.logicalH = logicalH;

        // 6. The safety net: a recording equal to the last one drawn is not submitted.
        if (!forced && haveDrawn && sameDrawing(list, drawnList))
        {
            ++diag.unchanged;
            finish();
            return false;
        }

        // Submit into the window's view (view 0 and the default backbuffer for the primary). The loop presents.
        bool shown = false;
        const BgfxSink::Result submitted = sink.submit(list, ctx.viewIdFor(nwh), ctx.framebufferFor(nwh), physW, physH);
        if (submitted == BgfxSink::Result::held)
            heldFrame = true;                        // v0.30.0: bgfx grows first; the window keeps its picture so long
        else if (submitted == BgfxSink::Result::droppedOverflow)
            ++diag.overflows;
        else
            shown = reachesScreen;
        gate.drawn(state, shown);
        drawnList = list;                            // capacity kept
        drawnFonts = state.fonts;
        haveDrawn = true;
        if (!heldFrame)
            ++diag.frames;

        // 7. Full rate only while something moves.
        finish();
        return true;
    }

    //==================================================================================================================
    // Input
    //==================================================================================================================

    // Window coordinates -> the Panel's logical px, through the window's size.
    PointerEvent HostWindow::pointerAt(float wx, float wy, int sdlButton, int clicks) const
    {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        const uint16_t mods = static_cast<uint16_t>(SDL_GetModState());
        PointerEvent p;
        if (scaleIsFixed())
        {
            // The picture's own scale (the top of this file, "Live resize"): window units -> px -> logical px.
            const double k = pixelDensity() / wantedScale();
            p.x = static_cast<float>(static_cast<double>(wx) * k);
            p.y = static_cast<float>(static_cast<double>(wy) * k);
        }
        else if (resizable && physH > 0 && logicalH > 0)
        {
            // A Panel its limits clamp (a window manager that ignores the window's minimum or maximum, a maximised
            // window on a small screen) is drawn at physH / logicalH on both axes (frameDpi()): the pointer follows
            // that picture, not the window's width over the Panel's.
            const double k = pixelDensity() / static_cast<double>(frameDpi());
            p.x = static_cast<float>(static_cast<double>(wx) * k);
            p.y = static_cast<float>(static_cast<double>(wy) * k);
        }
        else
        {
            p.x = web::toLogical(static_cast<double>(wx), 0.0, static_cast<double>(ww), logicalW);
            p.y = web::toLogical(static_cast<double>(wy), 0.0, static_cast<double>(wh), logicalH);
        }
        p.mods = modsFromSdl(mods, kApple);
        p.clicks = clicks;
        p.popup = popupFromSdl(sdlButton, mods, kApple);
        p.button = buttonFromSdl(sdlButton);
        return p;
    }

    void HostWindow::updateCursor(bool force)
    {
        const Cursor c = menu.showing() ? Cursor::normal : panel.cursor();
        if (!force && cursorSet && c == cursor)
            return;
        // SDL's cursor is the process's: only the window under the pointer (or any, when none is) sets it.
        SDL_Window* focus = SDL_GetMouseFocus();
        if (focus != nullptr && focus != window)
            return;
        cursor = c;
        cursorSet = true;
        const int id = sdlCursorFor(c);
        SDL_Cursor*& made = process().cursors[id];
        if (made == nullptr)
            made = SDL_CreateSystemCursor(static_cast<SDL_SystemCursor>(id));
        if (made != nullptr)
            SDL_SetCursor(made);
    }

    // Panel::wantsTextInput and textInputRect onto SDL's text input (the top of this file).
    void HostWindow::syncTextInput()
    {
        if (window == nullptr)
            return;
        const bool wants = panel.wantsTextInput();
        if (wants != textOn)
        {
            textOn = wants;
            if (wants)
                SDL_StartTextInput(window);          // typed text arrives as SDL_EVENT_TEXT_INPUT
            else
                SDL_StopTextInput(window);
            textRect = {};
        }
        if (!wants)
            return;
        const Rect r = panel.textInputRect();
        if (r.isEmpty() || (r.x == textRect.x && r.y == textRect.y && r.w == textRect.w && r.h == textRect.h))
            return;
        textRect = r;
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window, &ww, &wh);
        const double sx = logicalW > 0 ? static_cast<double>(ww) / logicalW : 1.0;
        const double sy = logicalH > 0 ? static_cast<double>(wh) / logicalH : 1.0;
        SDL_Rect area;
        area.x = static_cast<int>(std::floor(static_cast<double>(r.x) * sx));
        area.y = static_cast<int>(std::floor(static_cast<double>(r.y) * sy));
        area.w = std::max(1, static_cast<int>(std::ceil(static_cast<double>(r.w) * sx)));
        area.h = std::max(1, static_cast<int>(std::ceil(static_cast<double>(r.h) * sy)));
        SDL_SetTextInputArea(window, &area, 0);
    }

    // A file dialog's answer, if one has arrived for the request that waits: to the Panel's callback, here on the
    // main thread. The callback may ask for another chooser.
    void HostWindow::deliverFiles()
    {
        std::vector<std::string> paths;
        {
            const std::lock_guard<std::mutex> lock(chooser->mutex);
            if (!chooser->answered || chooser->waiting != chooserGeneration)
                return;
            paths = std::move(chooser->paths);
            chooser->paths.clear();
            chooser->answered = false;
            chooser->waiting = 0;
        }
        FilesCallback done = std::move(chooserDone);
        chooserDone = nullptr;
        if (chooserMode == FileRequest::Mode::save && !paths.empty())
            paths.front() = withExtension(std::move(paths.front()), chooserExtension);
        if (chooserMode != FileRequest::Mode::openMany && paths.size() > 1)
            paths.resize(1);
        if (done)
            done(paths);
    }

    // The chooser that waits, if any, is let go: its callback does not run, and its dialog's answer is dropped.
    void HostWindow::dropChooser()
    {
        {
            const std::lock_guard<std::mutex> lock(chooser->mutex);
            chooser->waiting = 0;
            chooser->answered = false;
            chooser->paths.clear();
        }
        chooserDone = nullptr;
    }

    // The menu takes a pointer event: the Panel is told once that the pointer left it.
    void HostWindow::menuTakesPointer()
    {
        if (menuHasPointer)
            return;
        menuHasPointer = true;
        panel.pointerExit();
    }

    void HostWindow::setUnbounded(bool on)
    {
        if (on == unbounded || window == nullptr)
            return;
        unbounded = on;
        SDL_SetWindowRelativeMouseMode(window, on);
    }

    // The press ends at `at`: pointerUp, then (JUCE's order) doubleClick for a release that counts two or more.
    void HostWindow::endPress(const PointerEvent& at, bool doubleClick)
    {
        pressed = false;
        panel.pointerUp(at);
        setUnbounded(false);                         // the widget ended its drag (or never started one)
        updateCursor();
        if (doubleClick)
        {
            panel.doubleClick(at);
            updateCursor();
        }
    }

    void HostWindow::woke()
    {
        nudge();
        deliverFiles();                              // a file dialog may have answered
    }

    void HostWindow::keyEvent(const SDL_KeyboardEvent& k, bool down)
    {
        KeyEvent ev;
        const auto code = static_cast<uint32_t>(k.key);
        const auto mods = static_cast<uint16_t>(k.mod);
        if (!keyFromSdl(code, mods, kApple, ev) && !(spec.moreKeys && extraKeyFromSdl(code, mods, kApple, ev)))
            return;
        ev.repeat = k.repeat;
        nudge();
        if (down)
        {
            if (!menu.key(ev, nowSeconds()))
                static_cast<void>(panel.key(ev));
        }
        else if (!menu.showing())
            panel.keyUp(ev);
        updateCursor();
    }

    void HostWindow::handle(const SDL_Event& e)
    {
        if (!open_)
            return;
        // While a modal window of its own is open, a window takes no input (the system also blocks it where it can).
        const bool input = (e.type >= SDL_EVENT_KEY_DOWN && e.type < SDL_EVENT_JOYSTICK_AXIS_MOTION)
                        || (e.type >= SDL_EVENT_DROP_FILE && e.type <= SDL_EVENT_DROP_POSITION)
                        || e.type == SDL_EVENT_PINCH_UPDATE;
        if (input && modalChildren > 0)
            return;
        switch (e.type)
        {
            case SDL_EVENT_WINDOW_EXPOSED:
            case SDL_EVENT_WINDOW_SHOWN:
            case SDL_EVENT_WINDOW_RESTORED:
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED && !zoomSteps.empty())
                    updateZoomTarget();              // another display may fit another step
                gate.lost();
                nudge();
                break;

            case SDL_EVENT_WINDOW_HIDDEN:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_OCCLUDED:
                gate.lost();
                break;

            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if (onFocusChanged)
                    onFocusChanged(e.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
                break;

            case SDL_EVENT_WINDOW_MOUSE_ENTER:
                updateCursor(true);
                break;

            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                if (!pressed)
                {
                    nudge();
                    if (!menu.pointerExit())
                        panel.pointerExit();
                    updateCursor();
                }
                break;

            case SDL_EVENT_MOUSE_MOTION:
                nudge();
                if (pressed)
                {
                    if (unbounded)
                    {
                        virtX += e.motion.xrel;      // the pointer is held: the drag's position is the sum of its moves
                        virtY += e.motion.yrel;
                    }
                    else
                    {
                        virtX = e.motion.x;
                        virtY = e.motion.y;
                    }
                    const float dx = virtX - pressX, dy = virtY - pressY;
                    pressMoved = pressMoved || dx * dx + dy * dy >= kDragPx * kDragPx;
                    const PointerEvent at = pointerAt(virtX, virtY, pressedButton, pressMoved ? 1 : pressClicks);
                    if (pressIsMenus)
                        static_cast<void>(menu.pointerMove(at.x, at.y));
                    else
                        panel.pointerDrag(at);
                }
                else
                {
                    const PointerEvent at = pointerAt(e.motion.x, e.motion.y, 0, 1);
                    if (menu.pointerMove(at.x, at.y))
                        menuTakesPointer();
                    else
                    {
                        menuHasPointer = false;
                        panel.pointerMove(at);
                    }
                }
                updateCursor();
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!takesButton(e.button.button) || pressed)
                    break;
                nudge();
                pressed = true;
                pressedButton = e.button.button;
                pressClicks = std::max(1, static_cast<int>(e.button.clicks));
                pressMoved = false;
                pressX = virtX = e.button.x;
                pressY = virtY = e.button.y;
                {
                    const PointerEvent at = pointerAt(pressX, pressY, pressedButton, pressClicks);
                    pressIsMenus = menu.showing();
                    if (pressIsMenus)
                    {
                        menuTakesPointer();
                        static_cast<void>(menu.pointerDown(at.x, at.y));
                    }
                    else
                        panel.pointerDown(at);
                }
                updateCursor();
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (!pressed || e.button.button != pressedButton)
                    break;
                nudge();
                {
                    if (!unbounded)
                    {
                        virtX = e.button.x;
                        virtY = e.button.y;
                    }
                    const int clicks = pressMoved ? 1 : std::max(1, static_cast<int>(e.button.clicks));
                    const PointerEvent at = pointerAt(virtX, virtY, pressedButton, clicks);
                    if (pressIsMenus)
                    {
                        pressed = false;
                        pressIsMenus = false;
                        static_cast<void>(menu.pointerUp(at.x, at.y));
                        updateCursor();
                    }
                    else
                    {
                        endPress(at, clicks >= 2);
                        // The release of the press that opened a menu (a dropdown's click) may be on one of its
                        // items: a press dragged onto an item and let go chooses it.
                        if (menu.showing() && pressMoved)
                            static_cast<void>(menu.pointerUp(at.x, at.y));
                    }
                }
                break;

            case SDL_EVENT_MOUSE_WHEEL:
            {
                WheelEvent w = wheelFromSdl(e.wheel.x, e.wheel.y, e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED, kApple);
                const PointerEvent at = pointerAt(e.wheel.mouse_x, e.wheel.mouse_y, 0, 1);
                w.x = at.x;
                w.y = at.y;
                w.mods = at.mods;
                nudge();
                if (!menu.wheel(w.x, w.y, w.dy))
                    static_cast<void>(panel.wheel(w));
                updateCursor();
                break;
            }

            case SDL_EVENT_PINCH_UPDATE:
            {
                float mx = 0.0f, my = 0.0f;
                SDL_GetMouseState(&mx, &my);         // a pinch has no position of its own: the pointer's
                const PointerEvent at = pointerAt(mx, my, 0, 1);
                MagnifyEvent g;
                g.x = at.x;
                g.y = at.y;
                g.scale = e.pinch.scale;
                g.mods = at.mods;
                nudge();
                if (!menu.showing())
                    static_cast<void>(panel.magnify(g));
                updateCursor();
                break;
            }

            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                keyEvent(e.key, e.type == SDL_EVENT_KEY_DOWN);
                break;

            case SDL_EVENT_TEXT_INPUT:
                if (e.text.text == nullptr)
                    break;
                {
                    const std::string_view text(e.text.text);
                    const uint16_t mods = static_cast<uint16_t>(SDL_GetModState());
                    std::size_t at = 0;
                    for (char32_t cp = nextCodePoint(text, at); cp != 0; cp = nextCodePoint(text, at))
                    {
                        if (!textIsCharacter(cp))
                            continue;
                        KeyEvent ev;
                        ev.key = Key::character;
                        ev.ch = cp;
                        ev.mods.shift = (mods & kModShift) != 0;     // typed text is no chord: the others stay off
                        nudge();
                        if (!menu.key(ev, nowSeconds()))
                            static_cast<void>(panel.key(ev));
                    }
                    updateCursor();
                }
                break;

            case SDL_EVENT_TEXT_EDITING:
            {
                TextComposition c;
                c.text = e.edit.text != nullptr ? e.edit.text : "";
                c.cursor = e.edit.start;
                c.selection = e.edit.length;
                nudge();
                if (!menu.showing())
                    panel.textComposition(c);
                break;
            }

            case SDL_EVENT_DROP_BEGIN:
                dropping = true;
                dropFiles.clear();
                break;

            case SDL_EVENT_DROP_POSITION:
                dropping = true;
                dropX = e.drop.x;
                dropY = e.drop.y;
                break;

            case SDL_EVENT_DROP_FILE:
                dropping = true;
                dropX = e.drop.x;
                dropY = e.drop.y;
                if (e.drop.data != nullptr)
                    dropFiles.emplace_back(e.drop.data);
                break;

            case SDL_EVENT_DROP_COMPLETE:
            {
                std::vector<std::string> files = std::move(dropFiles);
                dropFiles.clear();
                dropping = false;
                if (files.empty() || !panel.filesInterest(files))
                    break;                           // left, cancelled, text only, or refused: nothing arrives
                const PointerEvent at = pointerAt(dropX, dropY, 0, 1);
                nudge();
                panel.filesDragEnter(files, at.x, at.y);
                panel.filesDropped(files);
                break;
            }

            default: break;
        }
        if (open_)
            syncTextInput();                         // the Panel's focus may have moved
    }

    //==================================================================================================================
    // Lifetime
    //==================================================================================================================

    void HostWindow::fail(std::string& why, std::string text)
    {
        why = std::move(text);
        close();
    }

    bool HostWindow::open(std::string& why)
    {
        why.clear();
        if (open_)
            return true;

        if (!acquireVideo(why, spec.composition))
            return false;
        videoUp = true;

        // The live-resize switches (the top of this file): read once a window, here, never while drawing.
        resizeTrace = envIs("RESIZE_TRACE", "1");
        everyStep = !envIs("RESIZE_EVERY_STEP", "0");
        fixedScale = !envIs("RESIZE_FIXED_SCALE", "0");
        coalesce = envIs("RESIZE_COALESCE", "1");
        // RESIZE_QUEUED_MS=<1..1000>: how soon after the watch's frame a size event counts as queued (kQueuedMs when
        // unset or not such a number). A whole number, so no locale reads it differently.
        queuedMs = kQueuedMs;
        if (const char* q = funkgui::env("RESIZE_QUEUED_MS"))
        {
            char* end = nullptr;
            const long ms = std::strtol(q, &end, 10);
            if (end != q && *end == '\0' && ms >= 1 && ms <= 1000)
                queuedMs = static_cast<double>(ms);
        }

        // The preferences (their file store first) and the theme.
        if (spec.prefsFile)
            installPrefsFile(spec.prefsOrganisation);
        auto& prefs = UiPreferences::get();
        prefs.reload();
        prefsRevision = prefs.revision();
        applyTheme(spec.themeIndex >= 0 ? spec.themeIndex : prefs.theme());
        initZoom();

        // A resizable Panel's first size.
        resizable = spec.resizable && panel.resizable();
        if (resizable && (spec.width > 0 || spec.height > 0))
        {
            int w = spec.width > 0 ? spec.width : panel.width();
            int h = spec.height > 0 ? spec.height : panel.height();
            w = std::max(w, minW());
            h = std::max(h, minH());
            if (spec.maxWidth > 0)
                w = std::min(w, spec.maxWidth);
            if (spec.maxHeight > 0)
                h = std::min(h, spec.maxHeight);
            if (w != panel.width() || h != panel.height())
                panel.resize(w, h);
        }

        // The window: hidden, at the Panel's size, then sized for its display.
        logicalW = std::max(1, panel.width());
        logicalH = std::max(1, panel.height());
        SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (resizable)
            flags |= SDL_WINDOW_RESIZABLE;
        if (spec.borderless)
            flags |= SDL_WINDOW_BORDERLESS;
        if (spec.alwaysOnTop)
            flags |= SDL_WINDOW_ALWAYS_ON_TOP;
#if defined(__APPLE__)
        flags |= SDL_WINDOW_METAL;
#endif
        const std::string name = !spec.title.empty() ? spec.title : std::string(FUNKGUI_PRODUCT_NAME);
        window = SDL_CreateWindow(name.c_str(), logicalW, logicalH, flags);
        if (window == nullptr)
        {
            fail(why, sdlError("SDL could not make a window"));
            return false;
        }
        windowId = SDL_GetWindowID(window);
        if (!zoomSteps.empty())
        {
            updateZoomTarget();
            zoomApplied = zoomTarget;
        }
        sizeWindow();
        if (spec.parent != nullptr && spec.parent->isOpen())
        {
            parentWindow = spec.parent;
            SDL_SetWindowParent(window, parentWindow->window);
            if (spec.modal && SDL_SetWindowModal(window, true))
                ++parentWindow->modalChildren;
            else
                spec.modal = false;
        }
        if (spec.place == WindowSpec::Place::at)
            SDL_SetWindowPosition(window, spec.x, spec.y);
        else if (spec.place == WindowSpec::Place::centred)
        {
            SDL_DisplayID display = 0;
            int count = 0;
            if (SDL_DisplayID* list = SDL_GetDisplays(&count))
            {
                if (spec.display >= 0 && spec.display < count)
                    display = list[spec.display];
                SDL_free(list);
            }
            const int at = display != 0 ? static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display))
                                        : static_cast<int>(SDL_WINDOWPOS_CENTERED);
            SDL_SetWindowPosition(window, at, at);
        }
        if (spec.opacity < 1.0f)
            SDL_SetWindowOpacity(window, std::clamp(spec.opacity, 0.0f, 1.0f));
        if (!spec.iconRgba.empty() && spec.iconW > 0 && spec.iconH > 0
            && spec.iconRgba.size() >= static_cast<std::size_t>(spec.iconW) * static_cast<std::size_t>(spec.iconH) * 4u)
        {
            if (SDL_Surface* icon = SDL_CreateSurfaceFrom(spec.iconW, spec.iconH, SDL_PIXELFORMAT_RGBA32,
                                                          spec.iconRgba.data(), spec.iconW * 4))
            {
                SDL_SetWindowIcon(window, icon);
                SDL_DestroySurface(icon);
            }
        }
        SDL_SyncWindow(window);                      // the size is the window's before bgfx reads it

        // The native handle (the top of this file).
        const SDL_PropertiesID props = SDL_GetWindowProperties(window);
#if defined(__APPLE__)
        metalView = SDL_Metal_CreateView(window);
        nwh = metalView != nullptr ? SDL_Metal_GetLayer(metalView) : nullptr;
        static_cast<void>(props);
        {
            // A frame of another size than the layer is anchored, not stretched (the top of this file, "Live resize").
            const char* g = funkgui::env("RESIZE_GRAVITY");
            const std::string_view gravity = g != nullptr ? std::string_view(g) : std::string_view("auto");
            const funkgui::detail::MetalGravity mode = gravity == "resize" ? funkgui::detail::MetalGravity::resize
                                                     : gravity == "top"    ? funkgui::detail::MetalGravity::top
                                                     : gravity == "bottom" ? funkgui::detail::MetalGravity::bottom
                                                                           : funkgui::detail::MetalGravity::automatic;
            const char* set = funkgui::detail::anchorMetalLayer(nwh, mode);
            syncLayerGround();                       // the uncovered strip shows the clear colour
            if (resizeTrace)
                std::fprintf(stderr, "resize: the Metal layer's contentsGravity is %s (RESIZE_GRAVITY=%s)\n",
                             set[0] != 0 ? set : "unchanged (no CAMetalLayer)", g != nullptr ? g : "auto");
        }
#elif defined(_WIN32)
        nwh = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
        setNativeDisplay(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
        nwh = reinterpret_cast<void*>(static_cast<uintptr_t>(
            SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0)));
#endif
        if (nwh == nullptr)
        {
            fail(why, sdlError("SDL gave no native window for bgfx to draw into"));
            return false;
        }

        int pw = 0, ph = 0;
        if (!SDL_GetWindowSizeInPixels(window, &pw, &ph) || pw < 1 || ph < 1)
        {
            pw = logicalW;
            ph = logicalH;
        }
        auto& ctx = BgfxContext::get();
        if (!ctx.acquire(nwh, pw, ph))
        {
            nwh = nullptr;                           // never registered: nothing to release
#if defined(__APPLE__)
            fail(why, ctx.hasFreeSlot() ? "bgfx could not start on Metal" : "bgfx has no free window slot");
#elif defined(_WIN32)
            fail(why, ctx.hasFreeSlot() ? "bgfx could not start on Direct3D 11" : "bgfx has no free window slot");
#else
            fail(why, ctx.hasFreeSlot() ? "bgfx could not start on Vulkan (is a Vulkan driver installed? "
                                          "mesa-vulkan-drivers has a software one)"
                                        : "bgfx has no free window slot");
#endif
            return false;
        }
        physW = pw;
        physH = ph;
        resetFor = ctx.surfaceRevision(nwh);
        applyReset();
        diag.renderer = bgfx::getRendererName(bgfx::getRendererType());
        const char* driver = SDL_GetCurrentVideoDriver();
        diag.videoDriver = driver != nullptr ? driver : "";

        Process& p = process();
        p.windows.push_back(this);
        if (!p.watching)
            p.watching = SDL_AddEventWatch(&watch, nullptr);
        if (spec.maximised && resizable)
            SDL_MaximizeWindow(window);
        if (spec.fullscreen && resizable)
            SDL_SetWindowFullscreen(window, true);
        if (!spec.hidden)
            SDL_ShowWindow(window);

        cadence.reset();
        framed = false;
        firstFrameDone = false;
        haveDrawn = false;
        gate = {};
        textOn = false;
        textRect = {};
        lastIdleMs = nowMs();
        open_ = true;
        panel.attach(face);
        syncTextInput();
        if (spec.setUiAttached)
            spec.setUiAttached(true);
        return true;
    }

    // The window, its Metal view and its hold of SDL's video go once bgfx is done with its view (the top of this file).
    void HostWindow::releaseWindow()
    {
        SDL_Window* const w = window;
        void* const view = metalView;
        const bool video = videoUp;
        window = nullptr;
        windowId = 0;
        metalView = nullptr;
        videoUp = false;
        const auto destroy = [w, view, video]
        {
#if defined(__APPLE__)
            if (view != nullptr)
                SDL_Metal_DestroyView(view);
#else
            static_cast<void>(view);
#endif
            if (w != nullptr)
                SDL_DestroyWindow(w);
            if (video)
                releaseVideo();
        };
        void* const held = nwh;
        nwh = nullptr;
        const auto release = [held, destroy]
        {
            if (held != nullptr)
            {
                BgfxContext::get().release(held);    // the last window: bgfx shuts down before this returns
                destroyWhenReleased(held, destroy);
            }
            else
                destroy();
        };
        Process& p = process();
        if (p.turnDepth > 0)
            p.releases.push_back(release);           // after the turn's bgfx::frame() (TurnScope)
        else
            release();
    }

    void HostWindow::close()
    {
        const bool wasOpen = open_;
        open_ = false;                               // no frame and no watch from here on
        Process& p = process();
        p.windows.erase(std::remove(p.windows.begin(), p.windows.end(), this), p.windows.end());
        if (wasOpen)
        {
            // A window can close with a button still down, in which case the release never arrives; leaving the
            // gesture open would strand the product's parameter write (EditorHost's rule).
            menu.dismiss();                          // unanswered: its callback does not run
            dropChooser();                           // nor a chooser's
            setUnbounded(false);
            pressed = false;
            pressIsMenus = false;
            menuHasPointer = false;
            dropping = false;
            dropFiles.clear();
            if (!panelGone)
                panel.closeGestures();               // not a borrowed Panel the App let go (App::~App)
            if (spec.setUiAttached)
                spec.setUiAttached(false);
        }
        if (parentWindow != nullptr)
        {
            if (spec.modal && parentWindow->modalChildren > 0)
                --parentWindow->modalChildren;
            parentWindow = nullptr;
        }
        if (window != nullptr)
        {
            if (textOn)
                SDL_StopTextInput(window);
            textOn = false;
            SDL_SetWindowParent(window, nullptr);    // a parent's destruction must not take this one with it
            SDL_HideWindow(window);                  // gone from the screen now; destroyed once bgfx lets it go
            // Its children (an App closes them first) must not be destroyed with it either.
            for (HostWindow* other : p.windows)
                if (other->parentWindow == this)
                {
                    SDL_SetWindowParent(other->window, nullptr);
                    other->parentWindow = nullptr;
                }
        }
        if (p.watching && p.windows.empty())
        {
            SDL_RemoveEventWatch(&watch, nullptr);
            p.watching = false;
        }
        releaseWindow();
        if (p.windows.empty() && p.turnDepth == 0)
            setNativeDisplay(nullptr);               // in a turn: when its releases have run
        cursorSet = false;
        physW = physH = 0;
    }

    //==================================================================================================================
    // The window's features
    //==================================================================================================================

    void HostWindow::setTitle(const std::string& text)
    {
        spec.title = text;
        if (window != nullptr)
            SDL_SetWindowTitle(window, (!text.empty() ? text : std::string(FUNKGUI_PRODUCT_NAME)).c_str());
    }

    std::string HostWindow::title() const
    {
        if (window == nullptr)
            return spec.title;
        const char* t = SDL_GetWindowTitle(window);
        return t != nullptr ? t : "";
    }

    bool HostWindow::setLogicalSize(int w, int h)
    {
        if (!open_ || !resizable || w < 1 || h < 1)
            return false;
        w = std::max(w, minW());
        h = std::max(h, minH());
        if (spec.maxWidth > 0)
            w = std::min(w, spec.maxWidth);
        if (spec.maxHeight > 0)
            h = std::min(h, spec.maxHeight);
        const double s = wantedScale();
        SDL_SetWindowSize(window, windowUnits(w, s), windowUnits(h, s));
        nudge();
        return true;
    }

    bool HostWindow::position(int& x, int& y) const
    {
        x = y = 0;
        return window != nullptr && SDL_GetWindowPosition(window, &x, &y);
    }

    void HostWindow::setPosition(int x, int y)
    {
        if (window != nullptr)
            SDL_SetWindowPosition(window, x, y);
    }

    void HostWindow::centre()
    {
        if (window == nullptr)
            return;
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        const int at = display != 0 ? static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display))
                                    : static_cast<int>(SDL_WINDOWPOS_CENTERED);
        SDL_SetWindowPosition(window, at, at);
    }

    void HostWindow::minimise()
    {
        if (window != nullptr)
            SDL_MinimizeWindow(window);
    }

    void HostWindow::maximise()
    {
        if (window != nullptr && resizable)
            SDL_MaximizeWindow(window);
    }

    void HostWindow::restore()
    {
        if (window != nullptr)
            SDL_RestoreWindow(window);
        nudge();
    }

    void HostWindow::setFullscreen(bool on)
    {
        if (window != nullptr && (resizable || !on))
            SDL_SetWindowFullscreen(window, on);
        nudge();
    }

    void HostWindow::setAlwaysOnTop(bool on)
    {
        if (window != nullptr)
            SDL_SetWindowAlwaysOnTop(window, on);
    }

    void HostWindow::show()
    {
        if (window != nullptr)
            SDL_ShowWindow(window);
        gate.lost();
        nudge();
    }

    void HostWindow::hide()
    {
        if (window != nullptr)
            SDL_HideWindow(window);
    }

    void HostWindow::raise()
    {
        if (window != nullptr)
            SDL_RaiseWindow(window);
    }

    bool HostWindow::hasFocus() const
    {
        return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    }

    //==================================================================================================================
    // capture(): the last frame drawn again into an offscreen target and read back (gpu/GpuPicture.h's recipe)
    //==================================================================================================================

    bool HostWindow::capture(std::vector<std::uint8_t>& rgba, int& w, int& h, std::string& why)
    {
        rgba.clear();
        w = h = 0;
        auto& ctx = BgfxContext::get();
        if (!open_ || !ctx.valid())
        {
            why = "the host is not open";
            return false;
        }
        if (!haveDrawn || physW < 1 || physH < 1)
        {
            why = "no frame has been drawn yet";
            return false;
        }
        const bgfx::Caps* caps = bgfx::getCaps();
        if (caps == nullptr || (caps->supported & BGFX_CAPS_TEXTURE_READ_BACK) == 0
            || (caps->supported & BGFX_CAPS_TEXTURE_BLIT) == 0 || caps->limits.maxViews < 4u)
        {
            why = "this renderer cannot read a texture back";
            return false;
        }
        // A recording whose text runs went stale since (fonts::generation(): another canvas's begin() rebuilt the
        // glyph atlas, a face was unloaded) is recorded again from the Panel first, with the frame's own FrameInfo
        // (draw() advances nothing), so the picture holds its text; the sink would draw those runs as nothing.
        if (drawnFonts != fonts::generation() && !process().inFrame)
        {
            canvas.begin(drawnList.info);
            const uint64_t recordedFonts = fonts::generation();
            panel.draw(canvas, theme);
            if (!open_)
            {
                static_cast<void>(canvas.end());
                why = "the host is not open";
                return false;
            }
            menu.draw(canvas);
            menuDrawn = menu.revision();
            drawnList = canvas.end();
            drawnFonts = recordedFonts;
        }
        const int pw = physW, ph = physH;
        if (static_cast<uint32_t>(std::max(pw, ph)) > caps->limits.maxTextureSize)
        {
            why = "the frame is larger than the GPU's largest texture";
            return false;
        }
        // bgfx's last two views: the windows' are 0..kMaxWindows (BgfxContext hands them out).
        const auto drawView = static_cast<bgfx::ViewId>(caps->limits.maxViews - 2u);
        const auto blitView = static_cast<bgfx::ViewId>(caps->limits.maxViews - 1u);
        const auto tw = static_cast<uint16_t>(pw), th = static_cast<uint16_t>(ph);

        bgfx::TextureHandle colour = bgfx::createTexture2D(tw, th, false, 1, bgfx::TextureFormat::BGRA8,
                                                           BGFX_TEXTURE_RT);
        bgfx::TextureHandle readback = bgfx::createTexture2D(tw, th, false, 1, bgfx::TextureFormat::BGRA8,
                                                             BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
        bgfx::FrameBufferHandle fb = BGFX_INVALID_HANDLE;
        if (bgfx::isValid(colour))
            fb = bgfx::createFrameBuffer(1, &colour, false);
        const auto destroyTargets = [&]
        {
            if (bgfx::isValid(fb))
                bgfx::destroy(fb);
            if (bgfx::isValid(readback))
                bgfx::destroy(readback);
            if (bgfx::isValid(colour))
                bgfx::destroy(colour);
            bgfx::frame();                           // runs the destroys
            ctx.afterFrame();
        };
        if (!bgfx::isValid(colour) || !bgfx::isValid(readback) || !bgfx::isValid(fb))
        {
            destroyTargets();
            why = "bgfx refused the offscreen target";
            return false;
        }

        // The frame as the window got it (its clear, its draw calls), then the copy and the read. No window's view is
        // touched in these frames, so bgfx presents nothing into them and their pictures stay.
        BgfxSink offscreen;
        BgfxSink::Result submitted = offscreen.submit(drawnList, drawView, fb, pw, ph);
        while (submitted == BgfxSink::Result::held)  // v0.30.0: at most BgfxSink::kMaxHeld times
        {
            bgfx::frame();
            ctx.afterFrame();
            submitted = offscreen.submit(drawnList, drawView, fb, pw, ph);
        }
        bgfx::setViewFrameBuffer(blitView, fb);      // never the default backbuffer, the primary window's
        bgfx::touch(blitView);
        bgfx::blit(blitView, readback, 0, 0, colour);
        std::vector<uint8_t> bgra(static_cast<size_t>(pw) * static_cast<size_t>(ph) * 4u);
        const uint32_t ready = bgfx::readTexture(readback, bgra.data());
        uint32_t at = 0;
        for (int i = 0; i < kCaptureFrames && at < ready; ++i)
        {
            at = bgfx::frame();
            ctx.afterFrame();
        }
        bgfx::setViewFrameBuffer(drawView, BGFX_INVALID_HANDLE);
        bgfx::setViewFrameBuffer(blitView, BGFX_INVALID_HANDLE);
        bgfx::setViewClear(drawView, BGFX_CLEAR_NONE);
        destroyTargets();
        gate.lost();                                 // the window is drawn again at its next frame, to be safe

        if (at < ready)
        {
            // Never seen: bgfx still owes the read and would write into a freed buffer. The buffer is left to it.
            static_cast<void>(new std::vector<uint8_t>(std::move(bgra)));
            why = "the read-back never completed";
            return false;
        }
        if (submitted == BgfxSink::Result::droppedOverflow)
        {
            why = "bgfx's transient buffer was full";
            return false;
        }
        w = pw;
        h = ph;
        rgba.resize(bgra.size());
        for (size_t i = 0; i < bgra.size(); i += 4u)
        {
            rgba[i] = bgra[i + 2u];
            rgba[i + 1u] = bgra[i + 1u];
            rgba[i + 2u] = bgra[i];
            rgba[i + 3u] = 255u;                     // opaque: the frame over its clear, as the window shows it
        }
        return true;
    }

    //==================================================================================================================
    // HostServices
    //==================================================================================================================

    void HostWindow::setUnboundedDrag(bool on)
    {
        setUnbounded(on && pressed);                 // only a press can be dragged without bounds
    }

    double HostWindow::nowSeconds() const
    {
        return pinned() ? seconds : static_cast<double>(SDL_GetTicksNS()) * 1.0e-9;
    }

    void HostWindow::beginBatch()
    {
        if (spec.beginBatch)
            spec.beginBatch();
    }

    void HostWindow::endBatch()
    {
        if (spec.endBatch)
            spec.endBatch();
    }

    // What the next frame draws with: the frame's step 1 sets the theme to the preference before the Panel is ticked.
    int HostWindow::themeIndex() const
    {
        return spec.themeIndex >= 0 ? themeIdx : UiPreferences::get().theme();
    }

    void HostWindow::setZoomPercent(int percent)
    {
        if (!isZoomStep(percent))
            return;                                  // not a step this host offers: nothing written, nothing moves
        if (!zoomPrefKey.empty())
            UiPreferences::get().setInt(zoomPrefKey.c_str(), percent);
        zoomChosen = percent;
        updateZoomTarget();
        nudge();                                     // the next frame, soon, applies it
    }

    bool HostWindow::zoomFits(int percent) const
    {
        return isZoomStep(percent) && fitZoom(percent) == percent;
    }

    bool HostWindow::showMenu(const MenuRequest& request, MenuCallback done)
    {
        if (!open_)
            return false;                            // `done` is dropped unrun
        menuHasPointer = false;
        nudge();                                     // drawn, or drawn away, at the next frame
        return menu.show(request, std::move(done), static_cast<float>(logicalW), static_cast<float>(logicalH));
    }

    void HostWindow::dismissMenus()
    {
        menu.dismiss();
        nudge();
    }

    bool HostWindow::chooseFiles(const FileRequest& request, FilesCallback done)
    {
        if (!open_)
            return false;                            // `done` is dropped unrun
        dropChooser();                               // a chooser still open is replaced: its callback does not run
        chooserDone = std::move(done);
        chooserMode = request.mode;
        chooserExtension = std::string(saveExtension(request.pattern));
        const uint64_t generation = ++chooserGeneration;
        {
            const std::lock_guard<std::mutex> lock(chooser->mutex);
            chooser->waiting = generation;
        }

        // The dialog's context and properties, which its callback frees: SDL may read them until it calls back.
        auto* call = new ChooserCall;
        call->box = chooser;
        call->generation = generation;
        call->filterPattern = sdlFilterPattern(request.pattern);
        if (!call->filterPattern.empty())
        {
            call->filterName = request.pattern;      // the wildcards themselves name the filter: "*.wav;*.aiff"
            call->filters.push_back({ call->filterName.c_str(), call->filterPattern.c_str() });
        }
        if (const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS))
            call->location = documents;              // ends in a separator
        const bool save = request.mode == FileRequest::Mode::save;
        if (save)
        {
            // The suggested name, legal and with the extension a save ends in, in the folder the dialog starts in.
            std::string suggested = legalFileName(request.suggestedName);
            if (!suggested.empty())
                call->location += withExtension(std::move(suggested), chooserExtension);
        }

        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window);
        if (!call->filters.empty())
        {
            SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, call->filters.data());
            SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER,
                                  static_cast<Sint64>(call->filters.size()));
        }
        if (!call->location.empty())
            SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, call->location.c_str());
        if (!request.title.empty())
            SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, request.title.c_str());
        SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, request.mode == FileRequest::Mode::openMany);
        call->props = props;
        SDL_ShowFileDialogWithProperties(save ? SDL_FILEDIALOG_SAVEFILE : SDL_FILEDIALOG_OPENFILE, &chooserAnswered,
                                         call, props);
        return true;
    }

    bool HostWindow::copyText(std::string_view utf8)
    {
        if (!videoUp)
            return false;
        const std::string text(utf8);                // SDL wants a terminated string
        return SDL_SetClipboardText(text.c_str());
    }

    std::string HostWindow::clipboardText() const
    {
        if (!videoUp)
            return {};
        char* text = SDL_GetClipboardText();
        std::string out = text != nullptr ? text : "";
        SDL_free(text);
        return out;
    }
}

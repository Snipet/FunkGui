#pragma once

// What a Panel may ask of its host (02 §3.5). EditorHost implements it over JUCE and the frame pump; HeadlessHost over
// a simulated clock and a call log; a Panel reaches it through attach() and GestureController.

#include <funkgui/core/Geometry.h>
#include <funkgui/core/Theme.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace juce
{
    class Component;                                 // ownerComponent() only: this header stays JUCE-free
}

namespace funkgui
{
    class ParamPort;

    // ---- Web Sprint B additions (v0.12.0; FCompressor ADR-93) -------------------------------------------------------
    // What the service calls at the end of HostServices take: plain structs, every text UTF-8.

    // The services a host can offer: HostServices::services() is a mask of these bits.
    namespace hostservice
    {
        inline constexpr unsigned menus       = 1u << 0;   // showMenu, dismissMenus
        inline constexpr unsigned fileChooser = 1u << 1;   // chooseFiles
        inline constexpr unsigned clipboard   = 1u << 2;   // copyText
    }

    // One row of a menu: an item, or with `separator` a dividing line (its other fields are not read). Every member
    // of these structs has an initialiser, so `{ 1, "Save" }` and `{ .separator = true }` are both complete.
    //
    // 0.25.0 additions (after the first five members, so the initialisers above still mean what they did):
    // - `header`: a section's title (only `label` is read). It is shown and never chosen.
    // - `radio`: a checked item is one choice of a set and shows a dot, not a tick.
    // - `shortcut`: a key's name shown at the row's right ("Cmd+S"), as a hint only: the menu does not act on it.
    // - `submenu`: not empty, the row opens these rows beside it, and its own `id` and `checked` are not read; the
    //   callback receives the id of the item chosen in it. `enabled = false` shows the row and opens nothing.
    struct MenuItem
    {
        int         id = 0;                          // > 0: what the callback receives when the user chooses this item
        std::string label{};
        bool        enabled = true;                  // false: shown, and cannot be chosen
        bool        checked = false;                 // ticked
        bool        separator = false;
        bool        header = false;                  // 0.25.0
        bool        radio = false;                   // 0.25.0
        std::string shortcut{};                      // 0.25.0
        std::vector<MenuItem> submenu{};             // 0.25.0
    };

    // A menu: rows, sections and submenus (MenuItem). No icons.
    struct MenuRequest
    {
        std::vector<MenuItem> items{};               // top to bottom
        Rect  anchor{};                              // the menu opens beside this rectangle, in the Panel's own px
        Theme theme = Theme::graphite();             // the palette the menu borrows. The caller passes it: a product's
                                                     // Theme is not always Theme::byIndex(themeIndex())
        // 0.25.0 additions:
        int   selectedId = 0;                        // > 0: the top-level item highlighted, and scrolled into view,
                                                     // when the menu opens (a dropdown's current choice)
        float minWidth = 0.0f;                       // the menu is at least this wide, in the Panel's own px (a
                                                     // dropdown's width); 0: as wide as its widest row
    };

    // The rule HostServices::showMenu applies to a request (0.25.0; every host of this library uses it): at least one
    // item that can be chosen, and an id > 0 on every item that could be. A separator and a header are never chosen
    // and their id is not read; a row with a submenu is not chosen either, and its submenu is held to the same rule. A
    // disabled item still needs its id (it is a choice the menu shows). So a request with no items, with separators or
    // headers alone, or with a submenu that has nothing to choose in it, is refused.
    bool validMenu(const MenuRequest&);

    // The chosen item's id, or 0 when the user dismissed the menu without choosing.
    using MenuCallback = std::function<void(int id)>;

    struct FileRequest
    {
        enum class Mode { open, openMany, save };    // one existing file; one or several; a file to write

        Mode        mode = Mode::open;
        std::string title{};                         // the chooser's title: "Import presets"
        std::string pattern{};                       // the files it offers, as wildcards: "*.fcmppreset"; several
                                                     // separated by ';'; empty = every file
        std::string suggestedName{};                 // save: the file name it starts with, extension included. The
                                                     // host drops the characters a file name cannot hold
    };

    // The chosen files as absolute paths; empty when the user cancelled. Mode::open and Mode::save give one path.
    using FilesCallback = std::function<void(const std::vector<std::string>& paths)>;

    class HostServices
    {
    public:
        virtual ~HostServices() = default;

        virtual void   setUnboundedDrag(bool on) = 0;    // enableUnboundedMouseMovement(true, true) in EditorHost
        virtual void   showParamMenu(ParamPort&, float x, float y) = 0;   // host context menu for a parameter
        virtual void   nudgeFullRate() = 0;              // EditorHost: FramePump::nudgeFullRate(this), this
                                                         // editor's next frame at the next tick (0.25.0)
        virtual double nowSeconds() const = 0;           // wall clock (EditorHost) or simulated (HeadlessHost)

        // A batch of writes to several parameters (K2 #23; G2 addition). GestureController::tapMany brackets its
        // writes with these, so the product can hold the audio thread on the previous parameter set until the whole
        // set is written (FCompressor: ProcessorFacade::beginBatch/endBatch, where endBatch raises the engine snap).
        // Calls nest, and every beginBatch is matched by one endBatch.
        virtual void   beginBatch() = 0;
        virtual void   endBatch() = 0;

        // ---- G7b additions (v0.7.1). Not pure: a host written before them keeps compiling and gets the defaults. ----

        // The index of the Theme the Panel's next draw() receives (Theme::byIndex; 0 .. Theme::kCount - 1). Valid from
        // attach() on and at any time: in tick(), in draw(), in an input handler. EditorHost: its <PREFIX>UI_THEME
        // capture override when one is set, else UiPreferences::theme(), which the next frame applies before it ticks
        // the Panel; so a theme cell that writes the preference reads the new index at once, and the frame after the
        // click ticks and draws with it (no matching the Theme's colours, no frame of lag). HeadlessHost: its
        // constructor's themeIdx (0 when that names no theme, as Theme::byIndex draws). Default: 0.
        virtual int themeIndex() const { return 0; }

        // The juce::Component that owns the Panel's window, to anchor a juce::PopupMenu
        // (PopupMenu::Options::withTargetComponent) or parent a juce::FileChooser. EditorHost returns itself, valid for
        // as long as the Panel is attached. nullptr when there is no window (HeadlessHost; the default): the Panel
        // then shows no menu and no chooser. Its coordinates are editor px (G7c): under a UI zoom, the Panel's
        // position (x, y) is (x, y) * ownerComponent()->getWidth() / width() there. Anchoring to the component itself
        // needs no conversion.
        virtual juce::Component* ownerComponent() { return nullptr; }

        // ---- G7c additions (v0.8.0; FCompressor ADR-68 UI zoom). Not pure: defaults 100 / no-op / empty. ------------
        //
        // A UI zoom scales the whole window uniformly (its size, the render density, input and accessibility
        // coordinates) while the Panel keeps its fixed logical size and draws, hit-tests and lists accessibility in
        // its own px: nothing a Panel receives or records changes with the zoom. These calls exist for a ZOOM control.

        // The zoom the window is drawn at, in percent. EditorHost: its <PREFIX>UI_ZOOM capture pin when one is set
        // (100 under CANVAS_DUMP without one); else 100 when zoomSteps() is empty; else the machine-wide preference (a
        // missing or unlisted value reads as EditorConfig::defaultZoomPercent) reduced to the largest step whose
        // window fits the user area of the editor's display. Like themeIndex(), it answers a setZoomPercent() at
        // once, and the next frame resizes the editor before it ticks the Panel. HeadlessHost: HeadlessHost::setZoom.
        virtual int zoomPercent() const { return 100; }

        // Choose a zoom step (a ZOOM cell's click). EditorHost ignores a value that is not one of zoomSteps(); it
        // stores any other as the machine-wide preference (EditorConfig::zoomPrefKey), and every open editor in the
        // process follows through UiPreferences::revision(), like the theme. A step that does not fit the display is
        // kept as the preference and drawn at the largest step that fits (zoomPercent() says which).
        virtual void setZoomPercent(int /*percent*/) {}

        // The steps a ZOOM control offers, in percent, ascending; empty when the host has no zoom (the default: the
        // window is the Panel's own size, exactly as before v0.8.0). Valid while the Panel is attached.
        virtual std::span<const int> zoomSteps() const { return {}; }

        // Whether choosing `percent` would draw at it: a listed step whose window fits the user area of the editor's
        // display (lead, v0.8.0), so a ZOOM control can mark the steps this display cannot show instead of letting a
        // click fall back silently. EditorHost: false for an unlisted value; true under a pin (never fitted), when no
        // display is known, and for the smallest step (drawn when nothing fits). HeadlessHost: setZoomFitLimit.
        // Default: true.
        virtual bool zoomFits(int /*percent*/) const { return true; }

        // ---- Web Sprint B additions (v0.12.0; FCompressor ADR-93). Not pure: the defaults refuse. -------------------
        //
        // A popup menu, a file chooser and the clipboard as plain calls (the request types are above the class), so a
        // Panel needs no JUCE and no ownerComponent() for them, a host without JUCE can serve them, and HeadlessHost
        // can script them. A host written before them keeps compiling and serves nothing.
        //
        // The rules every host keeps for the callbacks of showMenu and chooseFiles:
        // - a callback runs on the message thread, at most once, and never from inside the call that took it;
        // - it never runs after dismissMenus() (a menu's), after the host has let go of the Panel (EditorHost: its
        //   editor left its window; HeadlessHost: its destructor, before Panel::closeGestures()) or after the host is
        //   destroyed;
        // - a second showMenu replaces a menu still showing (even when the second is refused), a second chooseFiles a
        //   chooser still open: the replaced request's callback does not run. A menu and a chooser do not replace
        //   each other.
        // A callback that does not run is destroyed without being called, when it is dropped (a refused one: when the
        // call returns), so what it captured is released. One that runs may call showMenu or chooseFiles again. A
        // sub-view that can go before its Panel still guards what its callbacks touch, as with any deferred call.
        // A Panel must not call a service from its destructor, nor a sub-view from a destructor that runs with the
        // Panel's: the host may be partly or wholly gone by then (as for every other call of HostServices), and it
        // has dropped the callbacks already, so nothing is left to dismiss.

        // What this host serves: a mask of hostservice bits, so a view can disable a cell its host cannot serve. A
        // call for a service that is not reported refuses, as the defaults below do. EditorHost and HeadlessHost: all
        // three. Default: none (0).
        virtual unsigned services() const { return 0; }

        // Opens the menu beside request.anchor in request.theme's colours and returns true; `done` then runs once
        // with the chosen id, or with 0 when the user dismisses the menu. Returns false, and drops `done` unrun, when
        // the host shows no menus or the request fails validMenu() (nothing could be chosen, or an item that could be
        // has an id <= 0: no host opens such a menu).
        // EditorHost: a juce::PopupMenu drawn by a funkgui::MenuLook of the theme (juce/MenuLook.h: a rounded panel
        // with a soft shadow, one column that scrolls when the display is too short for it, keys and type-ahead),
        // anchored to the rectangle on screen under the UI zoom (the rectangle times the editor's width over the
        // Panel's, to the nearest editor px): the panel's left edge on the rectangle's, MenuLook::kGapPx under it, or
        // over it when there is more room there (JUCE's choice). Every 0.25.0 field is shown.
        // HeadlessHost: nothing is shown; the request is logged and stays pending until the test answers it
        // (chooseMenuItem, cancelMenu), which is when `done` runs. Default: false.
        // A web host (web/WebHost.h) shows the 0.25.0 fields as its menu can: see WebServices.
        virtual bool showMenu(const MenuRequest& /*request*/, MenuCallback /*done*/) { return false; }

        // Closes the menu this host is showing, if any; its callback does not run. For a Panel whose menu no longer
        // means anything (the sub-view that asked is going away while the Panel stays). EditorHost: JUCE can only
        // dismiss every popup menu of the process, so it does that, and only while a menu of its own is showing.
        // HeadlessHost: the pending menu is dropped, and the call counted. Default: nothing.
        virtual void dismissMenus() {}

        // Opens a file chooser and returns true; `done` then runs once with the chosen paths, or with none when the
        // user cancels. Mode::save warns before an existing file is overwritten, and its path ends in the pattern's
        // extension when the pattern is a single "*.<ext>": the host replaces another extension or appends it
        // (compared without case), as a native save panel does. Returns false, and drops `done` unrun, when the host
        // has no chooser. EditorHost: a native juce::FileChooser parented on the editor, starting in the user's
        // Documents folder (Mode::save: at the suggested name there). HeadlessHost: nothing is shown; the request is
        // logged and stays pending until the test answers it (returnFiles, cancelFiles). Default: false.
        virtual bool chooseFiles(const FileRequest& /*request*/, FilesCallback /*done*/) { return false; }

        // Puts the text on the system clipboard; returns whether it was written. EditorHost: juce::SystemClipboard.
        // HeadlessHost: logged (log.lastCopy), no clipboard is touched, true. Default: false.
        virtual bool copyText(std::string_view /*utf8*/) { return false; }

        // Whether the platform's command key is Meta (Cmd, as on macOS) rather than Ctrl: which name a shortcut hint
        // prints, and which of Mods::cmd and Mods::ctrl alone means "command" (JUCE sets both for Ctrl where Ctrl is
        // the command key). EditorHost: the default, which is JUCE's own rule. HeadlessHost: the default until
        // setCommandKeyIsMeta(). Default: the platform this was compiled for (true on Apple's).
        virtual bool commandKeyIsMeta() const
        {
           #if defined(__APPLE__)
            return true;
           #else
            return false;
           #endif
        }

        // ---- FSynth G1 additions. Not pure: a host written before them compiles and gets the defaults. ---------------

        // Reading the clipboard: the system clipboard's plain text as UTF-8, the read beside copyText (v0.12.0); empty
        // when it holds no text or the host cannot read it. Synchronous; message thread.
        // EditorHost: juce::SystemClipboard (the general pasteboard on macOS; on Linux the X11 CLIPBOARD selection,
        // then PRIMARY). HeadlessHost: its in-memory clipboard, which setClipboard() and copyText() set. A web host
        // and the default: empty (a browser gives a page its clipboard only inside a paste event or through an
        // asynchronous, permission-gated read), so a paste chord inserts nothing there.
        // No hostservice bit covers the read, and services() is unchanged: a paste chord has no cell to disable, and
        // an empty answer pastes nothing.
        virtual std::string clipboardText() const { return {}; }

        // Speech: asks the screen reader to say `text` (UTF-8). The priority is
        // juce::AccessibilityHandler::AnnouncementPriority's: low waits until the reader is free, high interrupts it.
        // EditorHost: juce::AccessibilityHandler::postAnnouncement, which does nothing when no assistive client runs,
        // and nothing at all on Linux (JUCE 8.0.4 has no native accessibility there): the call compiles, runs and
        // says nothing. HeadlessHost: appended to log.announcements. A web host and the default: nothing (a web host
        // has no accessibility mirror). An empty text is not announced by any host.
        enum class Announce : uint8_t { low, medium, high };
        virtual void announce(std::string_view /*text*/, Announce = Announce::medium) {}

        // Moves the screen reader's cursor to the item with this A11yItem::id (0 names no item and clears what an
        // earlier call asked for). The keyboard focus stays where it is.
        // EditorHost: the item's A11yBridge child takes JUCE's accessibility focus (bridge children never want
        // keyboard focus, so the editor keeps the keys). It keeps the id as its focus target: when the item has a
        // component and the Panel's a11yRevision() has not moved since the last bridge sync it grabs focus at once,
        // otherwise at the end of the next sync; after any later sync that rebuilt the bridge or dropped that item's
        // handler (or the handler of an item it is nested in) it grabs focus again, while the id is listed. An id
        // that is not listed after a sync clears the target. So does a target whose handler, once grabbed, no longer
        // holds JUCE's focus when a sync begins: the screen reader focused another item, and the host does not pull
        // its cursor back. Nothing is grabbed while the editor has no window. On Linux the same code runs and no
        // assistive technology hears of it.
        // HeadlessHost: log.a11yFocusId and log.a11yFocusCalls. A web host and the default: nothing moves.
        virtual void a11yFocus(uint32_t /*itemId*/) {}

        // ---- v0.29.0 additions. Not pure: a host written before them compiles and gets the default. ----------------

        // Physical px per logical px of the frame the host draws next: what that frame's FrameInfo::dpi (Canvas::dpi()
        // in draw()) will be, so a Panel can make device-resolution resources (SvgPicture::idFor(w, h, dpi())) in
        // tick() instead of remembering Canvas::dpi() from its last draw(). Valid from attach() on, at any time.
        // From the start of a frame through its tick() and draw() it is exactly that frame's dpi; between frames it is
        // the host's best knowledge of the next one, which a frame can still change: it changes when the window moves
        // to a display of another scale, at a zoom step (setZoomPercent answers at once with the zoomed value, the
        // window's own size arrives with the next frame), and on a resize whose rounding moves physical height /
        // logical height. A Panel is always ticked before the frame that draws at a new value, so reading it in tick()
        // is never a frame late. HeadlessHost: its constructor's dpi, whatever the zoom. A desktop host (DesktopHost,
        // App's Window): the display's content scale times the zoom, as the window's pixels hold it (its frame's
        // physical height / logical height). A web host: the device pixel ratio times the zoom, as its drawing buffer
        // holds it. EditorHost: the backing scale times the zoom, the number it puts in FrameInfo::dpi. Default: 1.
        virtual float dpi() const { return 1.0f; }

        // Sets the title of the window the Panel is shown in (UTF-8; empty: the host's default, FUNKGUI_PRODUCT_NAME on
        // the desktop), so a Panel (a ui::View, through host()) can name what it shows without being handed its
        // window. Any time from attach() on; main thread. A desktop host (DesktopHost, App's Window): the window's
        // title at once (SDL_SetWindowTitle; Window::title() reads it back). HeadlessHost: logged (log.titles,
        // log.lastTitle). Not EditorHost: a plug-in's editor is a guest in its host's window, whose title is the
        // host's. Not a web host: the page's title (document.title) is the page's, and a canvas is one element of it.
        // Default: nothing.
        virtual void setWindowTitle(std::string_view /*utf8*/) {}
    };
}

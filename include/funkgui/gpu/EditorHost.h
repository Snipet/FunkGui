#pragma once

// The live host of a Panel (02 §5.1; A §6.5 "EditorShell"): a juce::AudioProcessorEditor with no painted children
// that runs one Panel on the GPU. It owns the surface lifecycle (render view, BgfxContext registration, fallback screen
// and retry, re-parenting, backing scale), is a FramePump client (one bgfx::frame() per vsync for every editor in the
// process), records each frame with a member Canvas and submits it through BgfxSink, converts JUCE's mouse, wheel,
// key and file-drag events into the Panel's plain input structs, mirrors the Panel's A11yItems through A11yBridge, and
// implements HostServices for the Panel. Every HR lifecycle fix listed in 02 §5.1 "Ported behaviours" lives here.
//
// Placement (G7b, v0.7.1): the render view covers the editor's area of its peer. It follows the editor's own moves and
// resizes (moved(), resized()), a new peer (parentHierarchyChanged()) and, through a juce::ComponentMovementWatcher on
// the editor, every move of an ANCESTOR inside the same peer, which JUCE reports to no method of the editor: JUCE's
// Standalone window lays its content out under the title bar and the "input muted" bar after the view is attached, and
// the view then sat 27 px too high (FCompressor U7). A product needs no watcher of its own.
//
// Zoom (G7c, v0.8.0; FCompressor ADR-68, which revises ADR-06's "one setSize"): EditorConfig::zoomSteps turns on a
// machine-wide UI zoom that scales the whole panel uniformly while the Panel keeps its fixed logical size W x H. At an
// effective zoom z the editor is round(W * z) x round(H * z) px; the drawable is sized in device px at z * backing
// scale and the frame's dpi is that product, so the sink's view transform scales the logical frame by z and every
// pixel snap (hairlines, text) lands on device px exactly as it does for the backing scale alone. The Canvas, the
// PrimList, dump v2 and fingerprints stay logical. Pointer, wheel, drag and file-drag positions reach the Panel
// divided by z; showParamMenu positions are multiplied back; the A11yBridge's children are placed at z times their
// items (A11yBridge::setScale). The effective zoom is, in order: the <PREFIX>UI_ZOOM capture pin; 100 % under
// CANVAS_DUMP (so captures, gui-live and the legacy-hr parity are unchanged); else the preference
// (EditorConfig::zoomPrefKey; a missing or unlisted value reads as the default) reduced to the largest step whose
// window fits the user area of the editor's display (the display under the pointer until the editor has a peer),
// with the preference kept. HostServices::zoomPercent() answers a change at once; the editor resizes (setSize: the
// host resizes its window, and the render view and drawable follow in resized()) at the start of the next frame,
// before that frame ticks, records and submits, the theme's timing. Every open editor follows a preference write
// through UiPreferences::revision(). The fit is evaluated when the zoom is chosen or read and when the editor gets a
// peer. With no zoomSteps (HardwareReverb) none of this runs: the editor is W x H, sized once, as in v0.7.
//
// Resizing (0.18.0): a Panel whose resizable() is true (Panel.h "Resizing") gets a resizable editor: the host may
// resize the window (an AU or VST3 host's window edges, the Standalone's), and JUCE's bottom-right corner resizer
// takes a drag on the corner's 16 x 16 editor px (it is not drawn: the render view covers it, so a Panel that wants a
// grip draws one there). The limits are the Panel's minWidth() x minHeight() up to EditorConfig::maxWidth x maxHeight
// (0: none), in logical px, times the zoom. In resized() the editor's size divided by the zoom, rounded and raised to
// the minimum, is the new logical size: the Panel gets resize(w, h) at once, before the next frame records, the
// accessibility mirror is synced on that frame, and EditorConfig::sizeChanged(w, h) tells the product (to keep the size
// in its state and open the next editor at it: the Panel's width() and height() when the editor is constructed are its
// opening size). A zoom change keeps the logical size and resizes the window. A fixed Panel is unchanged from v0.17.
//
// Unbounded drags (HostServices::setUnboundedDrag; 0.18.0): JUCE's keep-visible mode leaves the pointer visible until
// it leaves the user area of the editor's display (the menu bar, the Dock, a screen edge, another display), then
// moves it to the editor's centre and hides it, and when the drag ends would show it at that centre (and pull a
// visible pointer outside the editor back inside). The editor ends the mode itself instead: a pointer that stayed in
// the user area stays where it is, and a hidden one is shown at the drag's virtual position (where the pointer would
// be had nothing moved it) constrained to that user area, which is on the control for a drag that started in the
// Dock's band and at the screen edge where it vanished otherwise.
//
// Unchanged frames (0.25.0): an editor whose picture has not changed leaves it up and draws nothing. Each frame the
// Panel is ticked as ever; then the editor draws (records the Panel, expands, uploads and submits) only when
//   - the Panel's needsDraw() is true (panel/Panel.h "Unchanged frames"; true by default), or
//   - it has a reason of its own: the first frame; a capture (CANVAS_DUMP, UI_SCALE or UI_FIXED_DT draw every frame,
//     as before, so their frame counts stand); a size, backing scale, zoom or theme other than the last frame's; a
//     surface made again since (BgfxContext::surfaceRevision: attached, re-attached, resized, rebuilt); a picture or
//     custom shader replaced or removed since (canvas/Images.h, gpu/ShaderLibrary.h); v0.29.0: recorded text runs
//     gone stale since (text/Fonts.h generation(): the glyph atlas rebuilt, a face unloaded); a last frame that may
//     not be on screen (a frame found the window hidden, minimised or detached, the sink dropped it, or it was drawn
//     while macOS reported the window occluded, when bgfx presents nothing) once a frame would reach the screen again
//     (NativeSurface.h renderViewOccluded); a window that does not keep its last frame (renderViewKeepsFrame: on
//     Linux every frame is drawn, as before); a window waiting for its framebuffer (BgfxContext::drawable(), which
//     records and counts the frame as before). On macOS no frame may come while the window is off screen (the
//     display link stops): shown again, it is not drawn for that, since its CAMetalLayer kept the picture.
// A frame the Panel asked for and the editor had no reason of its own to draw is still recorded, then compared with
// the last frame drawn (canvas/FrameCompare.h sameDrawing): equal, it is not submitted (the safety net, which every
// Panel gets, needsDraw() or not). A frame that draws nothing leaves FrameClient::Result::submitted false, and when no
// editor submitted the FramePump calls no bgfx::frame(), so nothing is presented; when another editor draws, bgfx
// presents only the windows whose views drew (FramePump.cpp). A frame drawn is presented by the bgfx::frame() that
// renders it (v0.25.1; before, at the next one, which unchanged frames could put off indefinitely). Accessibility is
// synced and wantsFullRate() asked every frame, drawn or not. Diagnostics: `frames` counts the frames submitted,
// `skipped` the frames nothing was recorded for, `unchanged` the frames recorded and found equal.
//
// Cadence (0.25.0; FramePump.h "Each editor its own cadence"): the FramePump runs this editor's frame at every tick
// while its Panel wants full rate or input arrived in the last quarter of a second (v0.25.1: the hold; every input
// event, mouseUp and mouseExit included since v0.25.1, a resize and the Panel's HostServices::nudgeFullRate() nudge
// this editor only; a zoom chosen under EditorConfig::zoomPrefKey nudges every editor, since all follow it), and at
// about 12 Hz otherwise, even while another editor keeps the pump at 60 Hz; the frame's dt is the time since this
// editor's last frame. A theme another editor wrote is followed at this editor's next frame, so a calm editor follows
// it up to a twelfth of a second later. Diagnostics::fps and FrameInfo's fps and rate are this editor's own (the rate
// is its request: the hold is not reported).
//
// Capture (02 §5.1 "Diagnostics environment"): CaptureConfig is read once from the <ENV_PREFIX> environment at
// construction. CANVAS_DUMP pins the FramePump to its fallback clock and ignores the real pointer (HR's captureMode_:
// a pointer resting over the new window must not hover a widget); UI_FIXED_DT ticks the Panel with a fixed dt, and
// nowSeconds() then returns that simulated clock, so a capture of a settled state equals HeadlessHost's frame of it.
//
// Teardown (K2 #27): ~EditorHost runs after the derived editor's members are gone, so it touches only what it owns:
// panel->closeGestures(), setUiAttached(false), FramePump::remove, detachSurface(), then the A11yBridge children, then
// the Panel. A product's Panel stops its own workers in its destructor or in the derived editor's (02 §5.1).
//
// FSynth G1, additive (HostServices.h and panel/Input.h hold the contracts):
// - Cursors: Panel::cursor() may answer grab, grabbing, copy and notAllowed. grab and copy are JUCE's
//   DraggingHandCursor and CopyingCursor. grabbing and notAllowed are the system's closed hand and not-allowed sign
//   on macOS, made once and shared by every editor of the process; on Linux they are JUCE's DraggingHandCursor and
//   NormalCursor, the stated fallback (src/gpu/Cursors.h).
// - clipboardText(): juce::SystemClipboard, on both platforms.
// - announce(): juce::AccessibilityHandler::postAnnouncement. Nothing is spoken on Linux, where JUCE 8.0.4 has no
//   native accessibility and defines the call empty.
// - a11yFocus(): the item's A11yBridge child takes JUCE's accessibility focus, and the editor keeps the id as its
//   focus target across bridge syncs (HostServices.h says when it grabs again and when it lets go). On Linux the same
//   code runs: JUCE moves its own focused-handler pointer and no assistive technology hears of it.
//
// Keys (v0.29.0, additive; panel/Input.h, panel/Panel.h):
// - F1..F12 and Insert reach Panel::key as Key::f1..f12 and Key::insert (with the modifiers held), as every other key
//   does: key()'s answer is keyPressed()'s, so a Panel that returns false for them (every widget, TextEditor and a
//   ui::View with no handler that takes them) leaves them to the host exactly as before, when keyPressed() answered
//   false for them without asking. macOS has no Insert key (JUCE's insertKey is -1 there).
// - Panel::keyUp: keyPressed() remembers each key it hands the Panel (by JUCE key code). JUCE calls keyStateChanged
//   when a key is released (false) or pressed (true; on macOS also after a modifier change, which is when a key
//   released while cmd was held, of which macOS reports no release, is found up); at each, every remembered key that
//   juce::KeyPress::isKeyCurrentlyDown no longer reports gets one keyUp with the KeyEvent of its last press (key, mods,
//   ch; repeat false), in the order pressed, and is forgotten. As the desktop hosts do, keyUp gets keys, not typed text: a Key::character without cmd or ctrl (AltGr,
//   ctrl and alt on Windows and Linux, is text) is remembered but sends no keyUp. A press of a key already remembered
//   is the system's auto-repeat: its KeyEvent::repeat is true, and it is released once. keyStateChanged returns true
//   only for a release (false) of a key that sends a keyUp and a press of which the Panel consumed (key() true), and
//   false otherwise (it always did), so a host (Logic, Live) keeps every key whose press it got.
//   Focus loss (focusLost), leaving the window (parentHierarchyChanged with no peer) and ~EditorHost forget every
//   held key and send no keyUp. Keys replayed by UI_KEYS are not remembered (HeadlessHost sends no keyUp either).
// - Input methods: EditorHost is no juce::TextInputTarget and never calls Panel::wantsTextInput, textInputRect or
//   textComposition. Text arrives through keyPressed() alone, one Key::character per character the system delivers
//   (an input method's committed text included, where the platform delivers it as key presses); no composition in
//   progress reaches the Panel and no candidate window is placed. Becoming a TextInputTarget would change how JUCE
//   routes every typed character on macOS (through insertTextAtCaret, not keyPressed) for every existing plug-in, so
//   it is left out; the desktop hosts (desktop/App.h, desktop/DesktopHost.h) serve these calls.
//
// Message thread only.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Theme.h>
#include <funkgui/gpu/A11yBridge.h>
#include <funkgui/gpu/BgfxSink.h>
#include <funkgui/gpu/FramePump.h>
#include <funkgui/panel/CaptureConfig.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui
{
    class HostServicesJuce;                          // Web Sprint B: src/gpu/HostServicesJuce.h
    struct EditorCursors;                            // FSynth G1: src/gpu/Cursors.h
    namespace detail { class FrameGate; }            // 0.25.0: src/gpu/FrameGate.h ("Unchanged frames")

    struct EditorConfig
    {
        int width = 0, height = 0;                   // the Panel's fixed logical size; 0 = its width()/height()
        const char* fallbackTitle = nullptr;         // wordmark on the no-GPU screen; nullptr = FUNKGUI_PRODUCT_NAME
        std::function<void(bool)> setUiAttached;     // telemetry gate keyed to the editor's lifetime (B §3)
        // HostServices::beginBatch/endBatch (K2 #23; a G2 addition to HostServices): the product's batch bracket
        // (FCompressor: ProcessorFacade::beginBatch/endBatch). Empty = no-op.
        std::function<void()> beginBatch, endBatch;

        // UI zoom (G7c, v0.8.0; see "Zoom" above). The defaults are no zoom: the editor is width x height, exactly as
        // in v0.7 (HardwareReverb passes nothing). FCompressor: { 100, 125, 150, 175 }, 125, "uiZoom".
        std::vector<int> zoomSteps;                  // percent, ascending; values outside 25..400 are dropped
        int         defaultZoomPercent = 100;        // the step for a missing or unlisted preference (the nearest
                                                     // step when this one is not listed)
        const char* zoomPrefKey = nullptr;           // UiPreferences int key; nullptr = not persisted (this editor
                                                     // only: no other editor follows its choice)

        // Resizing (0.18.0; "Resizing" above): only for a resizable Panel. The largest logical size (0: no limit),
        // and the product's callback with each new logical size (message thread).
        int maxWidth = 0, maxHeight = 0;
        std::function<void(int w, int h)> sizeChanged;
    };

    class EditorHost : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget,
                       private FrameClient, private juce::Timer, private HostServices
    {
    public:
        EditorHost(juce::AudioProcessor&, EditorConfig, std::unique_ptr<Panel>);
        ~EditorHost() override;

        EditorHost(const EditorHost&) = delete;
        EditorHost& operator=(const EditorHost&) = delete;

        Panel& panel() noexcept { return *panel_; }

        struct Diagnostics
        {
            uint32_t frames = 0;                     // frames drawn and submitted
            uint32_t overflows = 0;                  // frames BgfxSink dropped (transient buffer full, 02 §4.5)
            uint32_t attachFailures = 0;             // failed surface attaches (render view or BgfxContext::acquire)
            bool     displayLinked = false;          // the FramePump runs off a CADisplayLink (else its timer)
            float    fps = 0.0f;                     // this editor's measured frame rate (0.25.0: its own cadence,
                                                     // FramePump.h; the pump's before, the same for one editor)
            double   scale = 0.0;                    // the backing scale the drawable is sized for (0: no surface)
            int      zoomPercent = 100;              // G7c: the zoom the editor is sized and drawn at (after the
                                                     // display fit and any capture pin; the preference may differ)
            // 0.25.0 ("Unchanged frames"): frames that left the last picture up.
            uint32_t skipped = 0;                    // nothing recorded: needsDraw() false and no reason to draw
            uint32_t unchanged = 0;                  // recorded, equal to the last frame drawn: not submitted
        };
        Diagnostics diagnostics() const;
        const CaptureConfig& capture() const noexcept { return capture_; }
        bool surfaceAttached() const noexcept { return surfaceOk_; }
        bool showingFallback() const noexcept { return bgfxFailed_; }

        void paint(juce::Graphics&) override;        // the no-GPU fallback screen only (HR :816-840)
        void resized() override;
        void moved() override;
        void parentHierarchyChanged() override;
        void mouseMove(const juce::MouseEvent&) override;
        void mouseExit(const juce::MouseEvent&) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseDrag(const juce::MouseEvent&) override;
        void mouseUp(const juce::MouseEvent&) override;
        void mouseDoubleClick(const juce::MouseEvent&) override;
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseMagnify(const juce::MouseEvent&, float scaleFactor) override;   // F1: Panel::magnify
        bool keyPressed(const juce::KeyPress&) override;   // Panel::key's result: true keeps Logic/Live from eating keys
        // v0.29.0 ("Keys" above): Panel::keyUp for the held keys JUCE no longer reports down; true only for a release
        // of a key whose press the Panel consumed. focusLost forgets the held keys and sends no ups.
        bool keyStateChanged(bool isKeyDown) override;
        void focusLost(FocusChangeType) override;
        bool isInterestedInFileDrag(const juce::StringArray&) override;
        void filesDropped(const juce::StringArray&, int, int) override;
        // G7b (v0.7.1): Panel::filesDragEnter / filesDragMove / filesDragExit, each followed by a full-rate nudge.
        void fileDragEnter(const juce::StringArray&, int, int) override;
        void fileDragMove(const juce::StringArray&, int, int) override;
        void fileDragExit(const juce::StringArray&) override;

    protected:
        // v0.29.0: whether JUCE reports the key down, juce::KeyPress::isKeyCurrentlyDown(juceKeyCode). Virtual only so
        // that a test (fg.editorhost.keys) can hold and release keys without a keyboard; a product never overrides it.
        virtual bool keyCurrentlyDown(int juceKeyCode) const;

    private:
        // FrameClient
        Result submitFrame(float dt) override;
        void   finishFrame(bool firstFrame, Result&);   // 0.25.0: accessibility and the rate, drawn or not
        void*  frameClockView() const override { return renderView_; }
        // juce::Timer, 10 Hz: Panel::idle(now) even while the display link is stopped (closes wheel gestures)
        void   timerCallback() override;
        // HostServices
        void   setUnboundedDrag(bool on) override;
        void   showParamMenu(ParamPort&, float x, float y) override;
        void   nudgeFullRate() override;
        double nowSeconds() const override;
        void   beginBatch() override;
        void   endBatch() override;
        int    themeIndex() const override;          // G7b: UI_THEME, else UiPreferences::theme() (HostServices.h)
        juce::Component* ownerComponent() override;  // G7b: this editor
        int    zoomPercent() const override;         // G7c: the zoom the next frame draws at ("Zoom" above)
        void   setZoomPercent(int percent) override; // G7c: a listed step: the preference, then the next frame
        std::span<const int> zoomSteps() const override;   // G7c: EditorConfig::zoomSteps, cleaned
        bool   zoomFits(int percent) const override;         // lead (v0.8.0): a listed step that fits (HostServices.h)
        // Web Sprint B (v0.12.0): the services over JUCE (HostServices.h; src/gpu/HostServicesJuce.cpp).
        unsigned services() const override;          // menus, the file chooser and the clipboard
        bool   showMenu(const MenuRequest&, MenuCallback) override;   // a juce::PopupMenu in a MenuLook, under the zoom
        void   dismissMenus() override;
        bool   chooseFiles(const FileRequest&, FilesCallback) override;   // a native juce::FileChooser on this editor
        bool   copyText(std::string_view utf8) override;                  // juce::SystemClipboard
        // FSynth G1 (HostServices.h): the clipboard read, speech and the screen reader's focus.
        std::string clipboardText() const override;  // juce::SystemClipboard, through HostServicesJuce
        void   announce(std::string_view text, Announce priority) override;   // AccessibilityHandler::postAnnouncement
        void   a11yFocus(uint32_t itemId) override;  // the bridge child's grabFocus(), kept as the focus target
        // v0.29.0 (HostServices.h): from step 4 of a frame through its tick and draw, that frame's FrameInfo::dpi;
        // between frames the next one's: the backing scale (UI_SCALE from its frame on) times the zoom it applies.
        float  dpi() const override;
        // v0.29.0: setWindowTitle is deliberately HostServices' default (nothing): a plug-in's editor is a guest in
        // its host's window, and the window's title is the host's (a DAW names it after the track and the plug-in).

        class ParentWatcher;                         // G7b: followPlacement() on an ancestor's move (EditorHost.cpp)

        void   attachSurfaceIfPossible();
        void   detachSurface();
        void   followPlacement();                    // the view onto the editor's area of its peer, then the scale
        void   refreshDrawableScale();
        double backingScaleFor(void* view) const;    // honours UI_SCALE / UI_SCALE_AFTER
        void   applyTheme(int idx);
        void   replayKeys(const std::string& spec);  // UI_KEYS, through keyPressed() with real juce::KeyPresses
        void   syncAccessibility();                  // Panel::accessibility -> A11yBridge (rebuilds on a new structure)
        bool   writeA11yDump(const std::string& path) const;
        bool   writeCanvasDump(const PrimList&) const;  // dump v2, written beside the path and renamed onto it
        void   onOverflow();
        void   updateCursor();
        void   grabA11yFocus();                      // FSynth G1: JUCE's focus to the target's handler, if it has one
        void   gpuLog(const juce::String&) const;
        PointerEvent pointer(const juce::MouseEvent&) const;

        // G7c zoom ("Zoom" above).
        void   initZoom();                           // steps, default, pin and preference -> zoomTarget_
        bool   isZoomStep(int percent) const noexcept;
        int    readZoomPreference() const;           // the preference as a listed step, else the default
        void   followZoomPreference();               // a preference revision: re-read it, re-target on a change
        void   updateZoomTarget();                   // the pin, or the chosen step fitted to the display
        int    fitZoom(int chosen) const;            // the largest step <= chosen whose window fits the user area
        juce::Rectangle<int> fitArea() const;        // the user area of the editor's display (empty: unknown)
        void   refitZoom();                          // the display may have changed: re-fit, resize now if needed
        void   applyZoom();                          // zoomApplied_ = zoomTarget_: setSize, a11y scale
        void   applyResizeLimits();                  // 0.18.0: the Panel's limits times the zoom ("Resizing")
        void   followLogicalSize();                  // 0.18.0: resized(): the editor's size / zoom to the Panel
        int    zoomedSize(int logical, int percent) const noexcept;

        // Declared first, destroyed last: the Canvas, the bridge's children and the gestures refer to it.
        std::unique_ptr<Panel> panel_;
        EditorConfig  config_;
        CaptureConfig capture_;
        bool          captureMode_ = false;          // CANVAS_DUMP: fallback clock, the real pointer ignored
        Canvas        canvas_;
        BgfxSink      sink_;
        A11yBridge    a11y_;
        std::vector<A11yItem> a11yItems_;            // scratch for Panel::accessibility, capacity kept
        uint32_t      a11yRevision_ = 0;
        double        a11ySyncedAt_ = -1.0;

        Theme    theme_ = Theme::graphite();
        int      themeIdx_ = 0;
        uint32_t prefsRevision_ = 0;

        void*  renderView_ = nullptr;
        bool   surfaceOk_ = false;
        bool   bgfxFailed_ = false;                  // a soft state: the fallback shows while the retry continues
        bool   fallbackPainted_ = false;
        int    retryCount_ = 0;
        float  retrySec_ = 0.0f;
        int    physW_ = 0, physH_ = 0;
        double attachedScale_ = 0.0;
        void*  attachedPeer_ = nullptr;
        std::optional<juce::MouseInputSource> dragSource_;   // from mouseDown to mouseUp (unbounded drag)
        bool   unbounded_ = false;
        juce::Point<float> dragScreen_;              // 0.18.0: the drag's last virtual screen position ("Unbounded")

        bool     firstFrameDone_ = false;
        uint32_t ticks_ = 0;                         // Panel::tick calls
        double   seconds_ = 0.0;                     // the Panel's clock: the sum of the dts it was ticked with
        bool     overflowLogged_ = false;
        bool     dumpAttempted_ = false;
        Diagnostics diag_{};

        // 0.25.0 ("Unchanged frames"): what the picture on screen was drawn for, and the last recording submitted
        // (the safety net compares the next one with it; capacity kept).
        std::unique_ptr<detail::FrameGate> gate_;
        PrimList drawnList_;

        // G7c zoom. The logical size is EditorConfig's (the Panel's); zoom percents are whole.
        int   logicalW_ = 0, logicalH_ = 0;
        std::vector<int> zoomSteps_;                 // EditorConfig::zoomSteps in 25..400, sorted, unique
        int   zoomDefault_ = 100;                    // a listed step (100 without steps)
        int   zoomPin_ = 0;                          // UI_ZOOM, or 100 under CANVAS_DUMP; 0 = none
        int   zoomChosen_ = 100;                     // the preference as a listed step (or the last setZoomPercent)
        int   zoomTarget_ = 100;                     // what the next frame applies: HostServices::zoomPercent()
        int   zoomApplied_ = 100;                    // what the editor is sized and drawn at: Diagnostics
        float zoomScale_ = 1.0f;                     // zoomApplied_ / 100: editor px per logical px
        bool  resizable_ = false;                    // 0.18.0: Panel::resizable() at construction
        bool  applyingZoom_ = false;                 // applyZoom's setSize: the logical size is not the window's

        // FSynth G1: the screen reader's focus target (a11yFocus), kept across bridge syncs. 0 = none. `Grabbed` says
        // the target's handler was given JUCE's focus, so a later sync can tell a target the screen reader left (it
        // is dropped) from one whose handler the sync replaced (it is grabbed again).
        uint32_t a11yFocusTarget_ = 0;
        bool     a11yFocusGrabbed_ = false;

        // FSynth G1: this editor's share of the cursors JUCE has no standard type for (src/gpu/Cursors.h).
        std::unique_ptr<EditorCursors> cursors_;

        // v0.29.0: the dpi of the frame in progress, from step 4 to the end of submitFrame (dpi()); 0 outside one.
        float framingDpi_ = 0.0f;

        // v0.29.0 ("Keys"): each key keyPressed() delivered and JUCE has not yet reported released, in the order
        // pressed: its JUCE key code, the last KeyEvent sent for it, whether its release reaches Panel::keyUp (not for
        // typed text) and whether the Panel consumed a press of it. UI_KEYS' replay (replaying_) remembers nothing.
        struct HeldKey
        {
            int      code = 0;
            KeyEvent ev{};
            bool     sendsUp = false;
            bool     consumed = false;
        };
        std::vector<HeldKey> heldKeys_;
        bool replaying_ = false;

        // Web Sprint B: the menus, the chooser and their pending callbacks. ~EditorHost lets them go before anything
        // else, and so does an editor that leaves its window (parentHierarchyChanged with no peer).
        std::unique_ptr<HostServicesJuce> services_;

        // Declared last, destroyed first (and reset first in ~EditorHost): it calls back into the members above.
        std::unique_ptr<ParentWatcher> parentWatcher_;

        JUCE_LEAK_DETECTOR(EditorHost)
    };
}

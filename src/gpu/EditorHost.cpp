#include <funkgui/gpu/EditorHost.h>

#include "Cursors.h"
#include "FrameGate.h"
#include "HostServicesJuce.h"
#include "ShaderLibraryDetail.h"

#include <funkgui/canvas/FrameCompare.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/core/Config.h>
#include <funkgui/gpu/BgfxContext.h>
#include <funkgui/gpu/NativeSurface.h>
#include <funkgui/params/ParamPort.h>
#include <funkgui/prefs/UiPreferences.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

// EditorHost (02 §5.1; G7). The surface lifecycle, fallback, retry, re-parenting, backing scale, frame gating and
// input conversion are HR's BgfxEditor.cpp (:131-182, :677-840, :843-1096, :1741-2047) re-implemented around a Panel:
// every behaviour 02 §5.1 lists as an HR bug fix is kept, with its reason next to it. Choices where 02 §5.1 is silent:
//
// - Frame numbering: diagnostics().frames counts frames drawn and submitted. CANVAS_DUMP_AFTER = n dumps the frame
//   drawn when n frames were already submitted (HR's skip count), once; the Panel has been ticked n + 1 times then.
// - FrameInfo: the Panel's size, dpi = physical / logical height (HR), the theme's ground and gamma, seconds = the sum
//   of the dts the Panel was ticked with, frame = ticks, clock "fixed" under UI_FIXED_DT (fps 0) else the pump's
//   clock and this editor's measured rate, rate = this editor's last request (0.25.0: each editor its own cadence,
//   below; the pump's rate and request before, the same for one editor alone), overflows = frames dropped so far.
// - nowSeconds() is the wall clock, or under UI_FIXED_DT the Panel's simulated clock (so nothing a capture draws can
//   depend on when the capture ran). Panel::idle(nowSeconds()) runs from a 10 Hz timer in both cases.
// - Input: every event nudges the pump to full rate and is followed by a cursor update; an unconsumed wheel event goes
//   to the parent component (the host scrolls), an unconsumed key returns false (the host gets it). Under CANVAS_DUMP
//   the editor takes no mouse input at all (HR captureMode_); UI_KEYS still replays through keyPressed(). (v0.25.1: a
//   button's release and the pointer leaving nudge too; they did not, so a calm editor drew them at its own twelfth of
//   a second.)
// - Accessibility: the bridge is synced before the first tick (after UI_KEYS) and again after the first frame, then on
//   every a11yRevision() change and at most every 100 ms for values. A11Y_DUMP is written after the first frame (02
//   §5.1's table), so it holds the replayed keys' state once ticked and drawn (widgets refresh their cached views in
//   tick()): the Panel's visible items as a11yDumpLine lines (02 §5.6), the text HeadlessHost::accessibility() gives
//   for the same state after the same tick.
// - Overflow (02 §4.5): Diagnostics::overflows, one GPU_LOG line, jassertfalse (Debug), and the next dump's
//   "overflow N"; the frame still counts as submitted, since its view was cleared and touched.
//
// G7b (v0.7.1), additive:
// - Ancestor moves: a ParentWatcher (juce::ComponentMovementWatcher on the editor) calls followPlacement(), moved()'s
//   own body, whenever the editor's position in its top-level component changes; a resize still reaches resized(), a
//   new peer still parentHierarchyChanged(). A move of the whole window changes nothing inside its peer and is not
//   reported. The watcher is made last in the constructor and reset first in the destructor.
// - HostServices::themeIndex() is the index the next frame draws with: the UI_THEME override, else the preference
//   (submitFrame step 1 applies it before step 6 ticks the Panel). ownerComponent() is this editor.
// - File drags: enter, move and exit reach the Panel like the drop, as its plain types (paths as UTF-8, positions as
//   float logical px), each followed by a full-rate nudge.
//
// v0.8.0, additive (the UI zoom, EditorHost.h "Zoom"; FCompressor ADR-68). Choices the design leaves open:
// - Steps outside 25..400 % are dropped, the rest sorted and de-duplicated (a Debug assertion flags a config that
//   needed it). A default that is not listed becomes the nearest listed step (the smaller on a tie).
// - The preference is read with UiPreferences::getInt over the whole int range and taken only when it is a listed
//   step: a missing key, a damaged value or a step the product no longer lists all read as the default.
// - Fit: the window is the editor alone (a host's title bar is not known here), compared with the user area (menu
//   bar and Dock excluded) of the display that holds most of the editor, or of the display under the pointer while
//   the editor has no peer (it is being opened: the host window appears where the user clicked); no display known =
//   no fit. The largest listed step <= the chosen one that fits wins; when none fits, the smallest step. It is
//   evaluated when the zoom is chosen (setZoomPercent), read (construction, a preference revision) or the editor
//   gets a peer (parentHierarchyChanged, which resizes at once, before the surface attaches); a window dragged to
//   another display keeps its zoom until one of those happens.
// - A pin (UI_ZOOM, or 100 under CANVAS_DUMP) is applied whatever the steps and never fitted; setZoomPercent still
//   writes the preference under a pin (as a theme cell writes it under UI_THEME), and the pin keeps the size.
// - Resize timing: the constructor and parentHierarchyChanged size the editor at once; every other change (a click,
//   another editor's preference write) is applied at the start of the next frame (submitFrame step 1), so the resize,
//   the drawable's new size and the first frame at that size happen in one pump tick, and no Panel callback is on the
//   stack when the host resizes its window. Input between the click and that frame is converted at the old zoom (the
//   editor's actual size).
// - The fallback screen draws at the logical size, scaled by the zoom. GPU_LOG logs every zoom change.
//
// v0.12.0, additive (the services of HostServices.h; FCompressor ADR-93): the menu, the file chooser and
// the clipboard are HostServicesJuce's (src/gpu/HostServicesJuce.cpp), which does them as FCompressor's views did with
// ownerComponent(). Choices the design leaves open:
// - The anchor's scale is the views' own: the editor's width over the Panel's (the applied zoom, as the editor is
//   sized), not zoomPercent(), which answers a zoom the next frame has yet to apply.
// - "The host lets go of the Panel" (HostServices' rule) is ~EditorHost, first thing, and an editor that has left its
//   window: parentHierarchyChanged() with no peer, which a re-parenting wrapper also passes through. A surface that
//   is detached for the GPU's sake (a lost context, the retry) keeps its window, so its menu and chooser stay.
// - A capture (CANVAS_DUMP) serves them like any other editor, as the views did: nothing asks for one unless UI_KEYS
//   replays a key that does.
// - ownerComponent() stays (HardwareReverb's PresetPanel anchors its own menus and choosers on it).
//
// FSynth G1, additive (HostServices.h; EditorHost.h "FSynth G1"). Choices where the design is silent:
// - Cursors: the four new values map in updateCursor() beside the five. grabbing and notAllowed come from
//   EditorCursors (src/gpu/Cursors.h): each editor holds a share of one set, so a cursor is made at its first request
//   in the process, never per frame or per editor, and both are destroyed with the last editor, before JUCE's GUI
//   shuts down.
// - announce() posts nothing for an empty text. It posts under a capture too: JUCE itself does nothing unless an
//   assistive client is running.
// - a11yFocus(): the target is one id (0 = none), and a11yFocus(0) clears it. It grabs at once only when the bridge
//   holds the item and the Panel's a11yRevision() is the synced one, because an item listed by the same key press
//   has no component yet, and it never calls Panel::accessibility() itself: it runs inside the Panel's own input
//   handler. syncAccessibility() does the rest in the frame. Before it reads the Panel, a target whose handler was
//   grabbed and no longer holds JUCE's focus is dropped (the screen reader, or the keyboard focus, went elsewhere).
//   After the bridge is synced, a target that is no longer listed is dropped, and one whose handler does not hold
//   JUCE's focus is grabbed: it was never grabbed, or the sync itself took the focus away, which it does only by
//   destroying a handler (a rebuild destroys every child; a new shape drops the item's handler, or that of an item
//   it is nested in, and JUCE clears the focus with either). So the rule needs no count of rebuilds. "Grabbed" is
//   what JUCE reports afterwards (hasFocus): a grab that JUCE refused (a modal component in the way) is tried again
//   at the next sync. Without a peer JUCE gives no handler, nothing is grabbed, and the target waits.
//
// 0.25.0, additive (unchanged frames; EditorHost.h "Unchanged frames", src/gpu/FrameGate.h). Choices where the design
// is silent:
// - needsDraw() is asked every frame the Panel is ticked, after tick(), whether or not the editor has a reason of its
//   own to draw, so a Panel sees one call per tick.
// - The state a picture is drawn for (detail::SurfaceState) is compared whole: the surface's revision, the drawable's
//   device size, the Panel's size, the theme index and the two registries' generations (v0.29.0: and
//   fonts::generation(), so a kept frame whose text runs went stale is recorded again). A zoom or backing scale
//   change shows as a new device size; a context rebuilt under the editor (the primary closed) as a new revision.
// - Occlusion counts only where bgfx itself skips the present (macOS): a frame drawn while the window reads occluded
//   is drawn again on the first frame it does not, and nothing is drawn meanwhile unless the Panel asks. The skip
//   never depends on the occlusion state alone, which macOS reports late after a window is shown.
// - A frame the sink dropped (overflow) is drawn again at the next frame. A window waiting for its framebuffer
//   (Windows) records and counts frames as before, so the pump's frames keep running until it has one, and then draws.
// - The safety net compares with the last recording submitted, also when the Panel asked (needsDraw() true): equal,
//   nothing is submitted and Diagnostics::unchanged counts it. Under a capture every frame is submitted: CANVAS_DUMP
//   numbers its frames by those submitted, UI_SCALE_AFTER counts them, and UI_FIXED_DT's live frame must equal
//   HeadlessHost's of the same tick.
//
// 0.25.0, additive (each editor its own cadence; FramePump.h, src/gpu/ClientCadence.h). Choices where the design is
// silent:
// - The pump decides when an editor's frame runs: a calm editor (wantsFullRate() false at its last frame, no input
//   since) runs at about 12 Hz while another editor keeps the pump at 60, its dt the time since its own last frame;
//   EditorHost itself is unchanged by it, and every step of a frame runs as before when it runs.
// - Input and everything else that nudged the pump (a resize, a Panel's HostServices::nudgeFullRate()) nudge this
//   editor only (FramePump::nudgeFullRate(this)): it runs at the next tick, the others keep their cadence. A zoom
//   chosen with EditorConfig::zoomPrefKey nudges every editor, since every editor follows that preference at its next
//   frame (fg.editorhost.zoom follow.*). Another editor follows a theme written by a Panel (UiPreferences) at its next
//   frame, which for a calm editor is its own idle tick, up to a twelfth of a second later.
// - Diagnostics::fps and FrameInfo's fps and rate are this editor's own (FramePump::measuredFps(this),
//   wantedFullRate(this)); with one editor open they count the same frames and requests as the pump's did.
//
// v0.25.1 (a PATCH): bgfx presents each frame before bgfx::frame() returns (src/gpu/BgfxReset.h), so the frame an
// editor draws last before it leaves its picture up is on screen; before, bgfx presented it only at the next frame any
// editor drew, and with unchanged frames skipped that could be much later (a hover a step behind the pointer, a view
// switch shown at the next pointer move). A nudge holds this editor at full rate for a quarter of a second
// (src/gpu/ClientCadence.h "The hold"), so the frames of an interaction come at the display's rate; FrameInfo's rate
// still reports this editor's own request.

namespace funkgui
{
    namespace
    {
        constexpr float  kRetryHopefulSec = 2.0f;        // HR :861-866: two seconds while still hopeful ...
        constexpr float  kRetryFailedSec  = 10.0f;       // ... ten once the fallback is showing
        constexpr int    kFailuresToFallback = 5;        // HR :700-705: five consecutive failures show the fallback
        constexpr double kA11yValuePeriod = 0.1;         // values at <= 10 Hz (02 §5.6)
        constexpr int    kIdleHz = 10;                   // Panel::idle, >= 10 Hz even with the display link stopped
        constexpr int    kMinZoomPercent = 25, kMaxZoomPercent = 400;   // G7c: CaptureConfig's UI_ZOOM range too

        double wallSeconds() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

        juce::Colour colour(Col c) { return juce::Colour::fromRGB(c.r, c.g, c.b); }

        // FrameInfo::dpi as step 8 computes it: physical height / logical height, 1 when that is not > 0.05.
        float dpiOfHeight(int physH, int logicalH)
        {
            const float d = logicalH > 0 ? static_cast<float>(physH) / static_cast<float>(logicalH) : 1.0f;
            return d > 0.05f ? d : 1.0f;
        }

        Mods modsFrom(const juce::ModifierKeys& m)
        {
            Mods out;
            out.shift = m.isShiftDown();
            out.cmd = m.isCommandDown();
            out.alt = m.isAltDown();
            out.ctrl = m.isCtrlDown();
            return out;
        }

        // v0.29.0: F1..F12 as Key::f1..f12. JUCE's F-key codes are consecutive on every platform (macOS NSF1FunctionKey
        // .., Windows VK_F1 .., Linux XK_F1 .., each with JUCE's own flag), so the offset from F1Key is the key.
        bool isFunctionKey(int code)
        {
            return code >= juce::KeyPress::F1Key && code <= juce::KeyPress::F12Key;
        }
        Key functionKey(int code)
        {
            return static_cast<Key>(static_cast<int>(Key::f1) + (code - juce::KeyPress::F1Key));
        }

        // v0.29.0 ("Keys" in EditorHost.h): whether a key's release reaches Panel::keyUp. Keys do; typed text does not:
        // a character is a key only in a chord (cmd or ctrl held), and ctrl with alt is AltGr's text off macOS.
        bool sendsKeyUp(const KeyEvent& ev)
        {
            if (ev.key != Key::character)
                return true;
           #if JUCE_MAC
            return ev.mods.cmd || ev.mods.ctrl;
           #else
            return (ev.mods.cmd || ev.mods.ctrl) && !(ev.mods.ctrl && ev.mods.alt);
           #endif
        }

        // The button of a press, its drags and its release (JUCE's mouseUp carries the buttons as they were just
        // before the release). Left when none is down (a move) and when several are: the left one first, then the
        // right, then the middle.
        Button buttonFrom(const juce::ModifierKeys& m)
        {
            if (m.isLeftButtonDown())
                return Button::left;
            if (m.isRightButtonDown())
                return Button::right;
            if (m.isMiddleButtonDown())
                return Button::middle;
            return Button::left;
        }

        // A file written beside `path` and renamed onto it once closed: a reader that polls for the file (the capture
        // script) never sees half of it (HR SdfCanvas.cpp:290-319).
        template <typename WriteFn>
        bool writeAtomically(const std::string& path, WriteFn&& write)
        {
            const std::string tmp = path + ".partial";
            std::FILE* f = std::fopen(tmp.c_str(), "w");
            if (f == nullptr)
                return false;
            const bool written = write(f);
            const bool closed = std::fclose(f) == 0;
            if (written && closed && std::rename(tmp.c_str(), path.c_str()) == 0)
                return true;
            std::remove(tmp.c_str());
            return false;
        }

        std::vector<std::string> pathsOf(const juce::StringArray& files)
        {
            std::vector<std::string> paths;
            paths.reserve(static_cast<size_t>(files.size()));
            for (const auto& f : files)
                paths.emplace_back(f.toStdString());
            return paths;
        }
    }

    // JUCE reports a component's own moves (moved()) and a new peer (parentHierarchyChanged()), but not an ancestor
    // that moves inside the same peer, which moves the editor's area of that peer all the same. This listens to the
    // editor and to every ancestor (JUCE re-registers it when the hierarchy changes) and reports a change of the
    // editor's position relative to its top-level component, as WebBrowserComponent keeps its native view placed.
    class EditorHost::ParentWatcher final : public juce::ComponentMovementWatcher
    {
    public:
        explicit ParentWatcher(EditorHost& host) : juce::ComponentMovementWatcher(&host), host_(host) {}

        using juce::ComponentMovementWatcher::componentMovedOrResized;      // the ComponentListener overloads stay
        using juce::ComponentMovementWatcher::componentVisibilityChanged;

        void componentMovedOrResized(bool wasMoved, bool /*wasResized*/) override
        {
            if (wasMoved)
                host_.followPlacement();             // a resize of the editor itself reaches resized()
        }
        void componentPeerChanged() override {}      // parentHierarchyChanged() re-attaches to a new peer
        void componentVisibilityChanged() override {}   // submitFrame() gates every frame on isShowing()

    private:
        EditorHost& host_;
    };

    //==================================================================================================================
    // Lifetime
    //==================================================================================================================

    EditorHost::EditorHost(juce::AudioProcessor& owner, EditorConfig config, std::unique_ptr<Panel> panel)
        : juce::AudioProcessorEditor(owner), panel_(std::move(panel)), config_(std::move(config)),
          capture_(CaptureConfig::fromEnv()), canvas_(FontService::get().atlas())
    {
        jassert(panel_ != nullptr);                  // an EditorHost always runs a Panel
        cursors_ = std::make_unique<EditorCursors>();   // FSynth G1: a share of the process's cursors, none made yet
        gate_ = std::make_unique<detail::FrameGate>();  // 0.25.0: nothing drawn yet ("Unchanged frames")
        services_ = std::make_unique<HostServicesJuce>(*this);
        setOpaque(true);
        setWantsKeyboardFocus(true);
        setTitle(juce::String::fromUTF8(config::kProductName));

        if (!capture_.canvasDump.empty())
        {
            // Capture must not depend on the window being frontmost (a display link stops for an occluded window),
            // nor on the real pointer: the window opens wherever the screen puts it, and a pointer that lands on a
            // control hovers it (HR :136-148, captureMode_). Keys still replay.
            captureMode_ = true;
            FramePump::get().forceFallbackClock();
            setInterceptsMouseClicks(false, false);
        }

        // One logical size. The editor is that size times the zoom and changes only with the zoom (G7c): without zoom
        // steps it is set once, here, and nothing calls setSize() again, which also removes the path that let a preset
        // recall invalidate a live drag (HR :149-152).
        const int w = config_.width > 0 ? config_.width : panel_->width();
        const int h = config_.height > 0 ? config_.height : panel_->height();
        jassert(w == panel_->width() && h == panel_->height());   // the Panel lays out in exactly this space
        logicalW_ = w;
        logicalH_ = h;
        resizable_ = panel_->resizable();            // 0.18.0 ("Resizing"): the limits follow, after the zoom
        setResizable(resizable_, resizable_);

        // The preference is machine-wide and another host may have changed it since this process first read it
        // (HR :153-156). UI_THEME overrides it without persisting.
        auto& prefs = UiPreferences::get();
        prefs.reload();
        prefsRevision_ = prefs.revision();
        applyTheme(capture_.uiTheme >= 0 ? capture_.uiTheme : prefs.theme());

        // The zoom follows the same preference file (G7c): W x H exactly when there are no steps and no pin.
        initZoom();
        applyZoom();
        applyResizeLimits();

        panel_->attach(*this);
        if (config_.setUiAttached)
            config_.setUiAttached(true);
        FramePump::get().add(this);
        startTimerHz(kIdleHz);
        parentWatcher_ = std::make_unique<ParentWatcher>(*this);
        gpuLog("editor opened (" + juce::String(w) + " x " + juce::String(h) + ")");
    }

    EditorHost::~EditorHost()
    {
        parentWatcher_.reset();                      // no placement callback while the surface goes away
        heldKeys_.clear();                           // v0.29.0: no keyUp reaches a Panel that is going ("Keys")
        services_->letGo();                          // no menu or chooser calls back into a Panel that is going
        stopTimer();
        // A host can close the editor with the mouse still down, in which case mouseUp never arrives; leaving the
        // gesture open strands the host's automation write (HR :168-173).
        panel_->closeGestures();
        if (config_.setUiAttached)
            config_.setUiAttached(false);
        // Leave the pump before the render view goes away: the display link is attached to that view and must be
        // rebound before it dangles (HR :174-177).
        FramePump::get().remove(this);
        detachSurface();
        a11y_.clear();                               // the children call into the Panel; they go before it does
        gpuLog("editor closed");
    }

    EditorHost::Diagnostics EditorHost::diagnostics() const
    {
        Diagnostics d = diag_;
        d.displayLinked = FramePump::get().isDisplayLinked();
        d.fps = FramePump::get().measuredFps(this);  // 0.25.0: this editor's own cadence
        d.scale = surfaceOk_ ? attachedScale_ : 0.0;
        d.zoomPercent = zoomApplied_;
        return d;
    }

    void EditorHost::applyTheme(int idx)
    {
        if (!surfaceOk_)
            fallbackPainted_ = false;                // the fallback is showing: repaint it in the new ground
        themeIdx_ = std::clamp(idx, 0, Theme::kCount - 1);
        theme_ = Theme::byIndex(themeIdx_);
    }

    void EditorHost::gpuLog(const juce::String& message) const
    {
        if (capture_.gpuLog)
            juce::Logger::writeToLog(juce::String("FunkGui[") + config::kProductName + "] " + message);
    }

    //==================================================================================================================
    // Surface lifecycle (HR :677-812)
    //==================================================================================================================

    void EditorHost::attachSurfaceIfPossible()
    {
        if (surfaceOk_) return;
        auto* peer = getPeer();
        if (peer == nullptr) return;

        // Every view slot taken (sixteen editors already open) is not a failure of anything; it is a wait. Counting
        // it toward the failure state pinned the seventeenth editor to the fallback screen for its whole life, even
        // after six others had been closed (HR :686-690).
        auto& ctx = BgfxContext::get();
        if (!ctx.hasFreeSlot()) return;

        const auto area = peer->getAreaCoveredBy(*this);
        const double scl = backingScaleFor(peer->getNativeHandle());
        const double s = scl > 0.0 ? scl : 1.0;

        renderView_ = createRenderView(peer->getNativeHandle(), area.getX(), area.getY(), area.getWidth(),
                                       area.getHeight());
        if (renderView_ == nullptr)
        {
            ++retryCount_;
            ++diag_.attachFailures;
            gpuLog("attach: no render view (failure " + juce::String(retryCount_) + ")");
            return;
        }
        setRenderViewScale(renderView_, s);          // v0.11.0: on Linux the view's device size is the drawable's

        physW_ = juce::roundToInt(area.getWidth() * s);
        physH_ = juce::roundToInt(area.getHeight() * s);

        if (!ctx.acquire(renderView_, physW_, physH_))
        {
            destroyRenderView(renderView_);
            renderView_ = nullptr;
            ++diag_.attachFailures;
            // Five consecutive failures show the fallback screen; the retry continues underneath it on a slow
            // cadence, and a success clears everything. The count is per streak, not per editor lifetime.
            if (++retryCount_ >= kFailuresToFallback)
                bgfxFailed_ = true;
            gpuLog("attach: BgfxContext::acquire failed (failure " + juce::String(retryCount_)
                   + (bgfxFailed_ ? ", fallback shown)" : ")"));
            return;
        }
        attachedPeer_ = peer->getNativeHandle();
        attachedScale_ = s;
        surfaceOk_ = true;
        retryCount_ = 0;
        bgfxFailed_ = false;
        fallbackPainted_ = false;
        gpuLog("attach: " + juce::String(physW_) + " x " + juce::String(physH_) + " px at scale " + juce::String(s)
               + ", view " + juce::String(static_cast<int>(ctx.viewIdFor(renderView_))) + ", transient VB "
               + juce::String(static_cast<int64_t>(ctx.transientVbBytes())) + " B");
    }

    // A display change is not an event JUCE hands a component: the window is dragged onto a screen with a different
    // backing scale, and a drawable sized for the old scale is either upsampled (blurry) or clipped. Reading the scale
    // is one message to the window; once per frame is nothing (HR :719-741).
    void EditorHost::refreshDrawableScale()
    {
        if (!surfaceOk_) return;
        auto* peer = getPeer();
        if (peer == nullptr) return;
        const double scl = backingScaleFor(renderView_);
        if (!(scl > 0.0) || std::fabs(scl - attachedScale_) < 1.0e-6) return;

        const auto area = peer->getAreaCoveredBy(*this);
        physW_ = juce::roundToInt(area.getWidth() * scl);
        physH_ = juce::roundToInt(area.getHeight() * scl);
        attachedScale_ = scl;
        setRenderViewScale(renderView_, scl);        // v0.11.0: Linux resizes the X window with the drawable
        BgfxContext::get().resizeWindow(renderView_, physW_, physH_);
        gpuLog("scale: " + juce::String(scl) + " (" + juce::String(physW_) + " x " + juce::String(physH_) + " px)");
    }

    // The window's backing scale, or UI_SCALE from frame UI_SCALE_AFTER on, so the change path above can be driven
    // and dumped where no second display exists (HR :743-752).
    double EditorHost::backingScaleFor(void* view) const
    {
        if (capture_.uiScale > 0.0f && diag_.frames >= static_cast<uint32_t>(capture_.uiScaleAfter))
            return static_cast<double>(capture_.uiScale);
        return getBackingScale(view);
    }

    void EditorHost::detachSurface()
    {
        // The display link is attached to renderView_, so it has to go first. A host re-parenting the editor reaches
        // here with the pump still holding a link on the view we are about to release (HR :754-770).
        FramePump::get().releaseClockFor(this);

        if (renderView_ != nullptr)
        {
            if (surfaceOk_)
                BgfxContext::get().release(renderView_);
            destroyRenderView(renderView_);
            renderView_ = nullptr;
        }
        surfaceOk_ = false;
        attachedPeer_ = nullptr;
    }

    void EditorHost::parentHierarchyChanged()
    {
        auto* peer = getPeer();
        if (peer == nullptr)
        {
            services_->letGo();                      // the editor left its window: its menu and chooser go with it
            heldKeys_.clear();                       // v0.29.0: and its held keys, with no keyUp ("Keys")
            detachSurface();
            return;
        }
        // Several AU and VST3 wrappers re-parent the editor. The render view was left as a subview of the old peer, so
        // the editor simply went black with no recovery (HR :772-784).
        if (surfaceOk_ && peer->getNativeHandle() != attachedPeer_)
        {
            gpuLog("re-parented: re-attaching");
            detachSurface();
        }
        refitZoom();                                 // G7c: the editor's display is known now; resize before attaching
        attachSurfaceIfPossible();
    }

    void EditorHost::moved()
    {
        followPlacement();
    }

    // The editor's area of its peer moved: its own move (moved()) or an ancestor's (ParentWatcher). The view goes
    // where the editor now is; the drawable keeps its size.
    void EditorHost::followPlacement()
    {
        if (!surfaceOk_) return;
        if (auto* peer = getPeer())
        {
            const auto area = peer->getAreaCoveredBy(*this);
            setRenderViewFrame(renderView_, area.getX(), area.getY(), area.getWidth(), area.getHeight());
        }
        refreshDrawableScale();                      // a move is how a window changes display
    }

    void EditorHost::resized()
    {
        followLogicalSize();
        if (!surfaceOk_) return;
        auto* peer = getPeer();
        if (peer == nullptr) return;
        const auto area = peer->getAreaCoveredBy(*this);
        const double scl = backingScaleFor(renderView_);
        const double s = scl > 0.0 ? scl : 1.0;     // guarded: an unguarded read halved the drawable during a
                                                     // transient detach (HR :804-806)
        setRenderViewFrame(renderView_, area.getX(), area.getY(), area.getWidth(), area.getHeight());
        setRenderViewScale(renderView_, s);
        physW_ = juce::roundToInt(area.getWidth() * s);
        physH_ = juce::roundToInt(area.getHeight() * s);
        attachedScale_ = s;
        BgfxContext::get().resizeWindow(renderView_, physW_, physH_);
    }

    void EditorHost::paint(juce::Graphics& g)
    {
        // Only ever visible when the GPU path is unavailable. A half-working UI would be worse than an honest one, so
        // no controls are drawn (HR :816-840).
        g.fillAll(colour(theme_.ground));
        if (!bgfxFailed_) return;

        // Laid out in the logical size and scaled by the zoom (G7c); at 100 % these are the editor's own bounds.
        if (zoomApplied_ != 100)
            g.addTransform(juce::AffineTransform::scale(zoomScale_));
        const juce::Rectangle<int> bounds(0, 0, logicalW_, logicalH_);

        const juce::String title = config_.fallbackTitle != nullptr
                                     ? juce::String::fromUTF8(config_.fallbackTitle)
                                     : juce::String::fromUTF8(config::kProductName).toUpperCase();
        g.setColour(colour(theme_.ink100));
        g.setFont(juce::Font(juce::FontOptions(13.0f)).withExtraKerningFactor(0.2f));
        g.drawText(title, 40, 24, juce::jmax(0, logicalW_ - 80), 18, juce::Justification::centredLeft);

        g.setColour(colour(theme_.ink52));
        g.setFont(juce::Font(juce::FontOptions(18.0f)));
        g.drawText("GPU RENDERER UNAVAILABLE", bounds.withTrimmedBottom(40), juce::Justification::centred);

        g.setColour(colour(theme_.ink32));
        g.setFont(juce::Font(juce::FontOptions(11.0f)).withExtraKerningFactor(0.14f));
        g.drawText("AUDIO IS PROCESSING NORMALLY. CONTROL THE PLUGIN FROM YOUR HOST'S GENERIC EDITOR.",
                   bounds.withTrimmedTop(logicalH_ / 2 + 16), juce::Justification::centredTop);
    }

    //==================================================================================================================
    // The frame (02 §5.1 "submitFrame(dt) order"; HR :843-1096)
    //==================================================================================================================

    FrameClient::Result EditorHost::submitFrame(float dt)
    {
        Result result;

        // 1. Follow the preferences when another editor in this process changes them: the theme, skipped under the
        //    UI_THEME override, which would otherwise be undone at once (HR :849-860); the zoom (G7c). Then apply a
        //    zoom chosen since the last frame (here or in another editor): the editor, its render view and its
        //    drawable take the new size before this frame ticks, records and submits.
        {
            auto& prefs = UiPreferences::get();
            if (prefs.revision() != prefsRevision_)
            {
                prefsRevision_ = prefs.revision();
                if (capture_.uiTheme < 0)
                    applyTheme(prefs.theme());
                followZoomPreference();
            }
            if (zoomTarget_ != zoomApplied_)
                applyZoom();
        }

        // 2. A minimised or hidden host window would otherwise burn a GPU frame every tick, for every open instance,
        //    forever (HR :862-864).
        if (!isShowing())
        {
            gate_->lost();                           // 0.25.0: shown again, it draws ("Unchanged frames")
            return result;
        }

        // 3. Attach, back off between retries, and paint the fallback once per state change, not every tick
        //    (HR :866-884).
        if (!surfaceOk_)
        {
            retrySec_ += dt;
            if (retrySec_ >= (bgfxFailed_ ? kRetryFailedSec : kRetryHopefulSec))
            {
                retrySec_ = 0.0f;
                attachSurfaceIfPossible();
            }
            if (!surfaceOk_)
            {
                gate_->lost();
                if (!fallbackPainted_)
                {
                    fallbackPainted_ = true;
                    repaint();
                }
                return result;
            }
        }
        // The context can be torn down and rebuilt underneath a live editor (the window backing the default swapchain
        // closed and the rebuild on a survivor failed): registration is the truth; if it says no, detach and retry on
        // the next tick (HR :886-899).
        auto& ctx = BgfxContext::get();
        if (!ctx.owns(renderView_) || !ctx.valid())
        {
            gpuLog("owns: surface no longer registered; re-attaching");
            detachSurface();
            gate_->lost();
            retrySec_ = kRetryHopefulSec;
            fallbackPainted_ = false;
            return result;
        }

        // 4. Follow the window between displays of different backing scale.
        refreshDrawableScale();
        // From here to the end of the frame, dpi() is this frame's (HostServices.h).
        struct FramingDpi
        {
            float& value;
            ~FramingDpi() { value = 0.0f; }
        } framing{ framingDpi_ };
        framingDpi_ = dpiOfHeight(physH_, logicalH_);

        // 5. First frame only: the key replay, then the accessibility tree it produced (its dump follows this frame,
        //    step 12). Here and not in the constructor: JUCE creates accessibility handlers only for a component that
        //    has a window (HR :904-925).
        const bool firstFrame = !firstFrameDone_;
        if (firstFrame)
        {
            firstFrameDone_ = true;
            if (!capture_.uiKeys.empty())
                replayKeys(capture_.uiKeys);
            syncAccessibility();
        }

        // 6. Advance the Panel: seconds, never frames; the fixed capture dt when one is set.
        const float tickDt = capture_.fixedDt > 0.0f ? capture_.fixedDt : dt;
        panel_->tick(tickDt);
        seconds_ += static_cast<double>(tickDt);
        ++ticks_;

        // 7. Whether to draw (0.25.0, "Unchanged frames"): the Panel's answer, or a reason of the editor's own. The
        //    first frame, a capture (CANVAS_DUMP, UI_SCALE, UI_FIXED_DT: their frame counts and clock stand), a window
        //    that keeps no frame (Linux: NativeSurface.h renderViewKeepsFrame) and one that waits for its framebuffer
        //    draw every frame, as before; the gate draws for a new state and to put a lost picture back on screen.
        const bool panelWants = panel_->needsDraw();
        const bool canSubmit = ctx.drawable(renderView_);
        const bool capturing = captureMode_ || capture_.uiScale > 0.0f || capture_.fixedDt > 0.0f;
        const bool always = firstFrame || capturing || !canSubmit || !renderViewKeepsFrame(renderView_);
        const bool reachesScreen = !renderViewOccluded(renderView_);
        detail::SurfaceState state;
        state.surface = ctx.surfaceRevision(renderView_);
        state.physW = physW_;
        state.physH = physH_;
        state.logicalW = panel_->width();
        state.logicalH = panel_->height();
        state.theme = themeIdx_;
        state.images = images::generation();
        state.shaders = shaders::detail::generation();
        state.fonts = fonts::generation();
        const bool forced = always || gate_->mustDraw(state, reachesScreen);
        if (!forced && !panelWants)
        {
            ++diag_.skipped;
            finishFrame(firstFrame, result);
            return result;
        }

        // 8. Record the frame.
        const auto& pump = FramePump::get();
        FrameInfo info;
        info.logicalW = panel_->width();
        info.logicalH = panel_->height();
        // Device px per logical px: the backing scale times the zoom (G7c). The drawable is the zoomed editor in
        // device px, and the logical height is the Panel's (the editor's own at 100 %).
        const int logicalH = logicalH_;
        float dpi = logicalH > 0 ? static_cast<float>(physH_) / static_cast<float>(logicalH) : 1.0f;
        if (!(dpi > 0.05f)) dpi = 1.0f;
        info.dpi = dpi;
        info.clear = theme_.ground;
        info.textGamma = theme_.textGamma;
        info.theme = themeIdx_;
        info.seconds = static_cast<float>(seconds_);
        info.frame = ticks_;
        info.dt = tickDt;
        info.fixedClock = capture_.fixedDt > 0.0f;
        info.displayLinked = pump.isDisplayLinked();
        info.fps = info.fixedClock ? 0.0f : pump.measuredFps(this);
        info.fullRate = pump.wantedFullRate(this);
        info.overflows = diag_.overflows;
        canvas_.begin(info);
        state.fonts = fonts::generation();           // the runs' own: begin() rebuilds a full atlas before recording
        panel_->draw(canvas_, theme_);
        const PrimList& list = canvas_.end();

        // 9. The capture dump, once, of frame CANVAS_DUMP_AFTER.
        if (captureMode_ && !dumpAttempted_ && diag_.frames >= static_cast<uint32_t>(capture_.canvasDumpAfter))
        {
            dumpAttempted_ = true;
            const bool ok = writeCanvasDump(list);
            gpuLog(juce::String(ok ? "CANVAS_DUMP: wrote " : "CANVAS_DUMP: could not write ") + capture_.canvasDump
                   + " (frame " + juce::String(static_cast<int64_t>(diag_.frames)) + ")");
        }

        // 10. The safety net (0.25.0): a frame drawn only because the Panel asked, whose recording equals the last
        //     frame submitted, is not submitted; the picture on screen is already that frame.
        if (!forced && sameDrawing(list, drawnList_))
        {
            ++diag_.unchanged;
            finishFrame(firstFrame, result);
            return result;
        }

        // 11. Submit. Deliberately no bgfx::frame() here: it presents every view at once, so the pump calls it once
        //    after all open editors have submitted. Not while the window waits for its framebuffer (v0.24.0, Windows:
        //    BgfxContext::drawable()): its view would draw into the primary's backbuffer.
        bool shown = false;
        bool held = false;
        if (canSubmit)
        {
            const BgfxSink::Result submitted =
                sink_.submit(list, ctx.viewIdFor(renderView_), ctx.framebufferFor(renderView_), physW_, physH_);
            held = submitted == BgfxSink::Result::held;
            if (held)
            {
                // v0.30.0: bgfx grows first (gpu/BgfxSink.h); the editor keeps its picture and draws at the next tick.
            }
            else if (submitted == BgfxSink::Result::droppedOverflow)
                onOverflow();
            else
                shown = reachesScreen;
        }
        if (shown)
            gate_->drawn(state, true);
        else if (canSubmit)
            gate_->drawn(state, false);              // occluded, held or dropped: drawn again once it can be shown
        else
            gate_->lost();                           // nothing reached the window: drawn once it has a framebuffer
        drawnList_ = list;                           // capacity kept
        if (!held)
            ++diag_.frames;
        result.submitted = true;
        finishFrame(firstFrame, result);
        result.wantsFullRate = result.wantsFullRate || held;
        return result;
    }

    // Steps 12 and 13 of every frame that ticked the Panel, drawn or not.
    void EditorHost::finishFrame(bool firstFrame, Result& result)
    {
        // 12. Accessibility: structure on a revision change, values at <= 10 Hz; after the first frame, its dump
        //     (02 §5.1: the tree as it stands once the replayed keys have been ticked and drawn).
        if (firstFrame || panel_->a11yRevision() != a11yRevision_ || wallSeconds() - a11ySyncedAt_ >= kA11yValuePeriod)
            syncAccessibility();
        if (firstFrame && !capture_.a11yDump.empty() && !writeA11yDump(capture_.a11yDump))
            gpuLog("A11Y_DUMP: could not write " + juce::String(capture_.a11yDump));

        // 13. Full rate only while something moves.
        result.wantsFullRate = panel_->wantsFullRate();
    }

    void EditorHost::onOverflow()
    {
        ++diag_.overflows;
        if (!overflowLogged_ && capture_.gpuLog)
        {
            overflowLogged_ = true;
            gpuLog("overflow: frame dropped, " + juce::String(static_cast<int64_t>(sink_.overflowCount()))
                   + " so far; transient VB " + juce::String(static_cast<int64_t>(BgfxContext::get().transientVbBytes()))
                   + " B shared by every editor in the process");
        }
        jassertfalse;                                // the transient budget (02 §4.5) should make this unreachable
    }

    void EditorHost::syncAccessibility()
    {
        // FSynth G1: the focus target yields. Its handler was given JUCE's focus and no longer holds it, so the
        // screen reader (or the keyboard focus) moved to another element: the target is dropped, not pulled back.
        if (a11yFocusTarget_ != 0 && a11yFocusGrabbed_)
        {
            auto* c = a11y_.componentFor(a11yFocusTarget_);
            auto* handler = c != nullptr ? c->getAccessibilityHandler() : nullptr;
            if (handler == nullptr || !handler->hasFocus(false))
            {
                a11yFocusTarget_ = 0;
                a11yFocusGrabbed_ = false;
            }
        }

        a11yItems_.clear();
        panel_->accessibility(a11yItems_);
        a11y_.sync(*this, a11yItems_, *panel_);
        a11yRevision_ = panel_->a11yRevision();
        a11ySyncedAt_ = wallSeconds();

        // FSynth G1: the focus target after the sync. Not listed any more: dropped. Listed, and its handler does not
        // hold the focus: grabbed. That is a target never grabbed yet (the item was listed by the call that asked for
        // it, or there was no window) and one whose focus this sync took away by destroying a handler (a rebuild, or
        // a new shape of the item or of an item around it). A target the screen reader left was dropped above.
        if (a11yFocusTarget_ != 0)
        {
            if (a11y_.componentFor(a11yFocusTarget_) == nullptr)
            {
                a11yFocusTarget_ = 0;
                a11yFocusGrabbed_ = false;
            }
            else
            {
                grabA11yFocus();
            }
        }
    }

    // JUCE's accessibility focus to the target's bridge child, unless it holds it already. The child never wants
    // keyboard focus, so JUCE moves only its focused-handler pointer and tells the screen reader; the keys stay with
    // the editor. No handler exists without a peer (juce_Component.cpp:2992-2995), and then nothing is grabbed.
    void EditorHost::grabA11yFocus()
    {
        a11yFocusGrabbed_ = false;
        auto* c = a11y_.componentFor(a11yFocusTarget_);
        if (c == nullptr)
            return;
        if (auto* handler = c->getAccessibilityHandler())
        {
            handler->grabFocus();                    // nothing when it has the focus
            a11yFocusGrabbed_ = handler->hasFocus(false);
        }
    }

    bool EditorHost::writeA11yDump(const std::string& path) const
    {
        return writeAtomically(path, [this](std::FILE* f) {
            bool ok = true;
            for (const A11yItem& item : a11y_.items())
                if (item.visible)
                {
                    const std::string line = a11yDumpLine(item);
                    ok = ok && std::fputs(line.c_str(), f) >= 0 && std::fputc('\n', f) != EOF;
                }
            return ok;
        });
    }

    bool EditorHost::writeCanvasDump(const PrimList& list) const
    {
        return writeAtomically(capture_.canvasDump, [&list](std::FILE* f) { return list.writeText(f); });
    }

    void EditorHost::timerCallback()
    {
        panel_->idle(nowSeconds());
    }

    //==================================================================================================================
    // Input (HR :1720-2047): JUCE events -> the Panel's plain structs. The widgets do the hit tests, gestures and host
    // menus (A §3.2-3.7); this only converts.
    //==================================================================================================================

    // Editor px -> the Panel's logical px (G7c): divided by the zoom the editor is sized at (exact at 100 %).
    PointerEvent EditorHost::pointer(const juce::MouseEvent& e) const
    {
        PointerEvent p;
        p.x = e.position.x / zoomScale_;
        p.y = e.position.y / zoomScale_;
        p.mods = modsFrom(e.mods);
        p.clicks = e.getNumberOfClicks();
        p.popup = e.mods.isPopupMenu();              // right-click or ctrl-click: the host menu, never a write
        p.button = buttonFrom(e.mods);               // a middle press was (and is) a press; now it says so
        return p;
    }

    void EditorHost::updateCursor()
    {
        using MC = juce::MouseCursor;
        switch (panel_->cursor())
        {
            case Cursor::normal:       setMouseCursor(MC::NormalCursor); break;
            case Cursor::leftRight:    setMouseCursor(MC::LeftRightResizeCursor); break;
            case Cursor::upDown:       setMouseCursor(MC::UpDownResizeCursor); break;
            case Cursor::pointingHand: setMouseCursor(MC::PointingHandCursor); break;
            case Cursor::crosshair:    setMouseCursor(MC::CrosshairCursor); break;
            // FSynth G1. grab and copy are standard on both platforms; the other two are the platform's
            // (src/gpu/Cursors.h: the system's on macOS, standard cursors on Linux).
            case Cursor::grab:         setMouseCursor(MC::DraggingHandCursor); break;
            case Cursor::grabbing:     setMouseCursor(cursors_->shared->grabbing()); break;
            case Cursor::copy:         setMouseCursor(MC::CopyingCursor); break;
            case Cursor::notAllowed:   setMouseCursor(cursors_->shared->notAllowed()); break;
            // v0.29.0 (panel/Input.h): JUCE's own; it has no progress cursor, so progress is wait.
            case Cursor::text:         setMouseCursor(MC::IBeamCursor); break;
            case Cursor::resizeNwSe:   setMouseCursor(MC::TopLeftCornerResizeCursor); break;
            case Cursor::resizeNeSw:   setMouseCursor(MC::TopRightCornerResizeCursor); break;
            case Cursor::resizeAll:    setMouseCursor(MC::UpDownLeftRightResizeCursor); break;
            case Cursor::wait:         setMouseCursor(MC::WaitCursor); break;
            case Cursor::progress:     setMouseCursor(MC::WaitCursor); break;
        }
    }

    void EditorHost::mouseMove(const juce::MouseEvent& e)
    {
        // The panel idles at a low refresh rate; ask for the full one the moment the pointer arrives rather than one
        // frame later (HR :1722-1724).
        nudgeFullRate();
        panel_->pointerMove(pointer(e));
        updateCursor();
    }

    void EditorHost::mouseExit(const juce::MouseEvent&)
    {
        nudgeFullRate();                             // v0.25.1: the hover it ends is drawn away at the next tick
        panel_->pointerExit();
        updateCursor();
    }

    void EditorHost::mouseDown(const juce::MouseEvent& e)
    {
        nudgeFullRate();
        dragSource_ = e.source;                      // a widget that starts a drag asks for unbounded movement
        dragScreen_ = e.getScreenPosition().toFloat();
        panel_->pointerDown(pointer(e));
        updateCursor();
    }

    void EditorHost::mouseDrag(const juce::MouseEvent& e)
    {
        nudgeFullRate();
        dragScreen_ = e.getScreenPosition().toFloat();         // virtual in unbounded mode: JUCE's offset included
        panel_->pointerDrag(pointer(e));
        updateCursor();
    }

    void EditorHost::mouseUp(const juce::MouseEvent& e)
    {
        nudgeFullRate();                             // v0.25.1: the release is drawn at the next tick
        dragScreen_ = e.getScreenPosition().toFloat();
        panel_->pointerUp(pointer(e));
        if (unbounded_)
            setUnboundedDrag(false);                 // the widget ended its drag (or never started one)
        dragSource_.reset();
        updateCursor();
    }

    void EditorHost::mouseDoubleClick(const juce::MouseEvent& e)
    {
        nudgeFullRate();
        panel_->doubleClick(pointer(e));
        updateCursor();
    }

    void EditorHost::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        WheelEvent w;
        w.x = e.position.x / zoomScale_;
        w.y = e.position.y / zoomScale_;
        w.dx = wheel.deltaX;
        w.dy = wheel.deltaY;
        w.smooth = wheel.isSmooth;
        w.reversed = wheel.isReversed;
        w.inertial = wheel.isInertial;
        w.mods = modsFrom(e.mods);
        nudgeFullRate();
        // Hit-tested by the widgets: scrolling the host window with the pointer anywhere else over the plugin must
        // not write automation (HR :1887-1890), so an unconsumed wheel goes to the parent.
        const bool used = panel_->wheel(w);
        updateCursor();
        if (!used)
            juce::Component::mouseWheelMove(e, wheel);
    }

    // A trackpad's pinch. Like the wheel, one the Panel does not use goes to the parent.
    void EditorHost::mouseMagnify(const juce::MouseEvent& e, float scaleFactor)
    {
        MagnifyEvent g;
        g.x = e.position.x / zoomScale_;
        g.y = e.position.y / zoomScale_;
        g.scale = scaleFactor;
        g.mods = modsFrom(e.mods);
        nudgeFullRate();
        const bool used = panel_->magnify(g);
        updateCursor();
        if (!used)
            juce::Component::mouseMagnify(e, scaleFactor);
    }

    bool EditorHost::keyPressed(const juce::KeyPress& k)
    {
        using KP = juce::KeyPress;
        KeyEvent ev;
        ev.mods = modsFrom(k.getModifiers());
        const int code = k.getKeyCode();
        if (code == KP::tabKey)                ev.key = Key::tab;
        else if (code == KP::upKey)            ev.key = Key::up;
        else if (code == KP::downKey)          ev.key = Key::down;
        else if (code == KP::leftKey)          ev.key = Key::left;
        else if (code == KP::rightKey)         ev.key = Key::right;
        else if (code == KP::pageUpKey)        ev.key = Key::pageUp;
        else if (code == KP::pageDownKey)      ev.key = Key::pageDown;
        else if (code == KP::homeKey)          ev.key = Key::home;
        else if (code == KP::endKey)           ev.key = Key::end;
        else if (code == KP::escapeKey)        ev.key = Key::escape;
        else if (code == KP::returnKey)        ev.key = Key::enter;
        else if (code == KP::backspaceKey)     ev.key = Key::backspace;
        else if (code == KP::deleteKey)        ev.key = Key::del;
        else if (isFunctionKey(code))          ev.key = functionKey(code);          // v0.29.0
        else if (KP::insertKey > 0 && code == KP::insertKey) ev.key = Key::insert;      // v0.29.0; none on macOS
        else if (code == KP::spaceKey)
        {
            ev.key = Key::space;
            ev.ch = U' ';
        }
        else
        {
            // A character arrives as the OS delivers it: its text, or with cmd held no text and the (lower-case) key
            // code, which is what HeadlessHost::keys gives for the same token. A control character is no text either:
            // X11 delivers a Ctrl chord (the command key there) as its control code beside the key code, Ctrl-Z as
            // 0x1A and 'z', so the key code is the character then too.
            const juce::juce_wchar text = k.getTextCharacter();
            char32_t ch = 0;
            if (text >= 0x20)
                ch = static_cast<char32_t>(text);
            else if (code >= 0x20 && code < 0x7f)
                ch = static_cast<char32_t>(code);
            if (ch == 0)
                return false;
            ev.key = Key::character;
            ev.ch = ch;
        }
        // v0.29.0 ("Keys" in EditorHost.h): a key already held is the system's auto-repeat.
        const auto isThisKey = [code](const HeldKey& h) { return h.code == code; };
        if (!replaying_)
            ev.repeat = std::any_of(heldKeys_.begin(), heldKeys_.end(), isThisKey);
        nudgeFullRate();
        const bool used = panel_->key(ev);           // true keeps Logic and Live from swallowing the key (HR :1987)
        if (!replaying_)
        {
            // Looked up again after key(): the list may have changed under it (a focus change clears it).
            auto it = std::find_if(heldKeys_.begin(), heldKeys_.end(), isThisKey);
            if (it == heldKeys_.end())
                it = heldKeys_.insert(heldKeys_.end(), HeldKey{});
            it->code = code;
            it->ev = ev;
            it->ev.repeat = false;                   // the release is no repeat
            it->sendsUp = sendsKeyUp(ev);
            it->consumed = it->consumed || used;
        }
        updateCursor();
        return used;
    }

    // v0.29.0 ("Keys" in EditorHost.h). JUCE calls this when a key goes down (before keyPressed) and when one comes
    // up. Both look for released keys: macOS sends no key-up for a key released while cmd is held, and JUCE then
    // forgets every key down at the next modifier change and calls this with true, which is when such a key's keyUp
    // comes. Only a release (false) may answer true. The released keys are taken out of the list before any keyUp, so a
    // handler that presses more keys sees them gone.
    bool EditorHost::keyStateChanged(bool isKeyDown)
    {
        if (heldKeys_.empty())
            return false;
        std::vector<HeldKey> released;
        for (auto it = heldKeys_.begin(); it != heldKeys_.end();)
        {
            if (keyCurrentlyDown(it->code))
                ++it;
            else
            {
                released.push_back(*it);
                it = heldKeys_.erase(it);
            }
        }
        bool consumed = false;
        for (const HeldKey& h : released)
        {
            if (!h.sendsUp)
                continue;
            nudgeFullRate();
            panel_->keyUp(h.ev);
            consumed = consumed || h.consumed;
        }
        if (!released.empty())
            updateCursor();
        return consumed && !isKeyDown;
    }

    void EditorHost::focusLost(FocusChangeType cause)
    {
        heldKeys_.clear();                           // the releases go to whatever has the focus now: no keyUp
        juce::AudioProcessorEditor::focusLost(cause);
    }

    bool EditorHost::keyCurrentlyDown(int juceKeyCode) const
    {
        return juce::KeyPress::isKeyCurrentlyDown(juceKeyCode);
    }

    // UI_KEYS: HeadlessHost::keys's grammar (HR replayKeys :1993-2036 plus home, end, pageup, pagedown and ctrl+),
    // delivered through keyPressed() as real juce::KeyPresses, so nothing is bypassed.
    void EditorHost::replayKeys(const std::string& spec)
    {
        juce::StringArray tokens;
        tokens.addTokens(juce::String::fromUTF8(spec.c_str()), ",", "");
        for (auto t : tokens)
        {
            t = t.trim();
            int mods = 0;
            for (;;)
            {
                const auto lower = t.toLowerCase();
                if (lower.startsWith("shift+"))      mods |= juce::ModifierKeys::shiftModifier;
                else if (lower.startsWith("cmd+"))   mods |= juce::ModifierKeys::commandModifier;
                else if (lower.startsWith("alt+"))   mods |= juce::ModifierKeys::altModifier;
                else if (lower.startsWith("ctrl+"))  mods |= juce::ModifierKeys::ctrlModifier;
                else break;
                t = t.fromFirstOccurrenceOf("+", false, false);
            }
            const auto name = t.toLowerCase();
            using KP = juce::KeyPress;
            int code = 0;
            juce::juce_wchar text = 0;
            if (name == "tab")            code = KP::tabKey;
            else if (name == "up")        code = KP::upKey;
            else if (name == "down")      code = KP::downKey;
            else if (name == "left")      code = KP::leftKey;
            else if (name == "right")     code = KP::rightKey;
            else if (name == "escape")    code = KP::escapeKey;
            else if (name == "return")    code = KP::returnKey;
            else if (name == "backspace") code = KP::backspaceKey;
            else if (name == "delete")    code = KP::deleteKey;
            else if (name == "home")      code = KP::homeKey;
            else if (name == "end")       code = KP::endKey;
            else if (name == "pageup")    code = KP::pageUpKey;
            else if (name == "pagedown")  code = KP::pageDownKey;
            else if (name == "space")
            {
                code = KP::spaceKey;
                text = ' ';
            }
            else if (t.length() == 1)
            {
                text = t[0];
                code = static_cast<int>(juce::CharacterFunctions::toLowerCase(text));
                if ((mods & juce::ModifierKeys::commandModifier) != 0)
                    text = 0;
            }
            else
                continue;                            // unknown tokens are skipped, as HR skipped them
            replaying_ = true;                       // v0.29.0: a replayed key is never held ("Keys")
            keyPressed(KP(code, juce::ModifierKeys(mods), text));
            replaying_ = false;
        }
    }

    bool EditorHost::isInterestedInFileDrag(const juce::StringArray& files)
    {
        return panel_->filesInterest(pathsOf(files));
    }

    void EditorHost::filesDropped(const juce::StringArray& files, int, int)
    {
        panel_->filesDropped(pathsOf(files));
        nudgeFullRate();
    }

    // JUCE sends these only for a drag isInterestedInFileDrag() accepted; a drop ends the drag without an exit.
    void EditorHost::fileDragEnter(const juce::StringArray& files, int x, int y)
    {
        panel_->filesDragEnter(pathsOf(files), static_cast<float>(x) / zoomScale_, static_cast<float>(y) / zoomScale_);
        nudgeFullRate();
    }

    void EditorHost::fileDragMove(const juce::StringArray&, int x, int y)
    {
        panel_->filesDragMove(static_cast<float>(x) / zoomScale_, static_cast<float>(y) / zoomScale_);
        nudgeFullRate();
    }

    void EditorHost::fileDragExit(const juce::StringArray&)
    {
        panel_->filesDragExit();
        nudgeFullRate();
    }

    //==================================================================================================================
    // HostServices
    //==================================================================================================================

    void EditorHost::setUnboundedDrag(bool on)
    {
        // Infinite drag range with the pointer hidden and restored on release, so a long sweep cannot walk the cursor
        // off the control or off the screen (HR :1822-1823). Never during a capture, which takes no pointer.
        if (on)
        {
            if (!captureMode_ && dragSource_.has_value() && dragSource_->canDoUnboundedMovement())
            {
                dragSource_->enableUnboundedMouseMovement(true, true);
                unbounded_ = true;
            }
            return;
        }
        if (unbounded_ && dragSource_.has_value())
        {
            // 0.18.0 ("Unbounded drags" in EditorHost.h). JUCE hides the pointer and parks it at the editor's centre
            // while the drag's position is outside the display's user area, and keep-visible mode leaves a pointer
            // it never hid where it is; shown again at the virtual position constrained to that area, a hidden
            // pointer reappears where the user was dragging, and a visible one does not move.
            const auto area = getParentMonitorArea().reduced(2, 2).toFloat();
            const auto shown = area.getConstrainedPoint(dragScreen_);
            dragSource_->enableUnboundedMouseMovement(false, true);
            dragSource_->setScreenPosition(shown);
            gpuLog("unbounded drag ends at " + dragScreen_.toString() + ": the pointer at " + shown.toString());
        }
        unbounded_ = false;
    }

    void EditorHost::showParamMenu(ParamPort& port, float x, float y)
    {
        // Right-click and ctrl-click never move a parameter: the host's own menu brings automation, MIDI learn and
        // typed entry for free (HR :1768-1778). No host context (a Standalone, the gallery) means no menu.
        if (captureMode_) return;
        auto* host = getHostContext();
        auto* param = static_cast<juce::RangedAudioParameter*>(port.native());
        if (host == nullptr || param == nullptr) return;
        // The Panel's logical px back to the editor's (G7c): the menu opens where the pointer is.
        if (auto menu = host->getContextMenuForParameter(param))
            menu->showNativeMenu({ juce::roundToInt(x * zoomScale_), juce::roundToInt(y * zoomScale_) });
    }

    void EditorHost::nudgeFullRate()
    {
        FramePump::get().nudgeFullRate(this);        // 0.25.0: this editor at the next tick; the others keep theirs
    }

    double EditorHost::nowSeconds() const
    {
        return capture_.fixedDt > 0.0f ? seconds_ : wallSeconds();
    }

    void EditorHost::beginBatch()
    {
        if (config_.beginBatch)
            config_.beginBatch();
    }

    void EditorHost::endBatch()
    {
        if (config_.endBatch)
            config_.endBatch();
    }

    // What the next frame draws with. Without the override, submitFrame's step 1 sets themeIdx_ to the preference
    // before the Panel is ticked, so a preference written since the last frame is already the answer here.
    int EditorHost::themeIndex() const
    {
        return capture_.uiTheme >= 0 ? themeIdx_ : UiPreferences::get().theme();
    }

    juce::Component* EditorHost::ownerComponent()
    {
        return this;
    }

    // ---- services (Web Sprint B; HostServicesJuce.cpp) --------------------------------------------------------------

    unsigned EditorHost::services() const
    {
        return hostservice::menus | hostservice::fileChooser | hostservice::clipboard;
    }

    bool EditorHost::showMenu(const MenuRequest& request, MenuCallback done)
    {
        // The Panel's logical px to the editor's, as FCompressor's views computed it under the UI zoom (G7c).
        const float scale = logicalW_ > 0 ? static_cast<float>(getWidth()) / static_cast<float>(logicalW_) : 1.0f;
        return services_->showMenu(request, std::move(done), scale);
    }

    void EditorHost::dismissMenus()
    {
        services_->dismissMenus();
    }

    bool EditorHost::chooseFiles(const FileRequest& request, FilesCallback done)
    {
        return services_->chooseFiles(request, std::move(done));
    }

    bool EditorHost::copyText(std::string_view utf8)
    {
        return services_->copyText(utf8);
    }

    // ---- FSynth G1: the clipboard read, speech, the screen reader's focus (HostServices.h) --------------------------

    std::string EditorHost::clipboardText() const
    {
        return services_->clipboardText();
    }

    void EditorHost::announce(std::string_view text, Announce priority)
    {
        if (text.empty())
            return;
        using P = juce::AccessibilityHandler::AnnouncementPriority;
        const P p = priority == Announce::low ? P::low : (priority == Announce::high ? P::high : P::medium);
        // Does nothing when no assistive client runs, and nothing at all on Linux (JUCE 8.0.4 defines it empty there).
        juce::AccessibilityHandler::postAnnouncement(juce::String::fromUTF8(text.data(), static_cast<int>(text.size())),
                                                     p);
    }

    float EditorHost::dpi() const
    {
        if (framingDpi_ > 0.0f)
            return framingDpi_;
        if (surfaceOk_ && physH_ > 0 && zoomTarget_ == zoomApplied_)
            return dpiOfHeight(physH_, logicalH_);   // the drawable as it stands: the next frame's unless it moves
        // A zoom step to apply, or no surface yet: the editor's next size in device px at the scale it will be drawn.
        double s = surfaceOk_ ? backingScaleFor(renderView_) : 0.0;
        if (!(s > 0.0) && capture_.uiScale > 0.0f && diag_.frames >= static_cast<uint32_t>(capture_.uiScaleAfter))
            s = static_cast<double>(capture_.uiScale);
        if (!(s > 0.0))
            if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds()))
                s = display->scale;
        if (!(s > 0.0))
            s = 1.0;
        return dpiOfHeight(juce::roundToInt(zoomedSize(logicalH_, zoomTarget_) * s), logicalH_);
    }

    void EditorHost::a11yFocus(uint32_t itemId)
    {
        a11yFocusTarget_ = itemId;
        a11yFocusGrabbed_ = false;
        // At once when the bridge holds the item as the Panel lists it now; otherwise the next sync grabs
        // (syncAccessibility). Never Panel::accessibility() from here: this runs inside the Panel's input handler.
        if (itemId != 0 && panel_->a11yRevision() == a11yRevision_)
            grabA11yFocus();
    }

    //==================================================================================================================
    // Zoom (G7c; EditorHost.h "Zoom", HostServices.h)
    //==================================================================================================================

    int EditorHost::zoomPercent() const
    {
        return zoomTarget_;
    }

    std::span<const int> EditorHost::zoomSteps() const
    {
        return zoomSteps_;
    }

    void EditorHost::setZoomPercent(int percent)
    {
        if (!isZoomStep(percent))
            return;                                  // not a step this product offers: nothing written, nothing moves
        const bool shared = config_.zoomPrefKey != nullptr && config_.zoomPrefKey[0] != '\0';
        if (shared)
            UiPreferences::get().setInt(config_.zoomPrefKey, percent);   // every editor follows its revision
        zoomChosen_ = percent;
        updateZoomTarget();
        // The next frame, soon, applies it: this editor's, and with the preference written every editor's (0.25.0:
        // each follows at its next frame, which for a calm editor would otherwise be its own idle tick).
        if (shared)
            FramePump::get().nudgeFullRate();
        else
            nudgeFullRate();
    }

    bool EditorHost::zoomFits(int percent) const
    {
        if (!isZoomStep(percent))
            return false;
        return zoomPin_ > 0 || fitZoom(percent) == percent;   // fitZoom: the largest step <= percent that fits
    }

    bool EditorHost::isZoomStep(int percent) const noexcept
    {
        return std::binary_search(zoomSteps_.begin(), zoomSteps_.end(), percent);
    }

    void EditorHost::initZoom()
    {
        for (const int s : config_.zoomSteps)
            if (s >= kMinZoomPercent && s <= kMaxZoomPercent)
                zoomSteps_.push_back(s);
        std::sort(zoomSteps_.begin(), zoomSteps_.end());
        zoomSteps_.erase(std::unique(zoomSteps_.begin(), zoomSteps_.end()), zoomSteps_.end());
        // Steps are percent in 25..400, ascending, each once, and the default is one of them.
        jassert(zoomSteps_ == config_.zoomSteps);

        if (!zoomSteps_.empty())
        {
            const int want = config_.defaultZoomPercent;
            zoomDefault_ = zoomSteps_.front();
            for (const int s : zoomSteps_)           // ascending: a tie keeps the smaller step
                if (std::abs(s - want) < std::abs(zoomDefault_ - want))
                    zoomDefault_ = s;
            jassert(zoomDefault_ == want);
        }

        zoomPin_ = capture_.uiZoom > 0 ? capture_.uiZoom : (captureMode_ ? 100 : 0);
        zoomChosen_ = readZoomPreference();
        updateZoomTarget();
    }

    int EditorHost::readZoomPreference() const
    {
        if (zoomSteps_.empty())
            return 100;
        if (config_.zoomPrefKey == nullptr || config_.zoomPrefKey[0] == '\0')
            return zoomDefault_;                     // not persisted: every editor opens at the default
        const int v = UiPreferences::get().getInt(config_.zoomPrefKey, zoomDefault_, std::numeric_limits<int>::min(),
                                                  std::numeric_limits<int>::max());
        return isZoomStep(v) ? v : zoomDefault_;
    }

    void EditorHost::followZoomPreference()
    {
        if (zoomSteps_.empty() || config_.zoomPrefKey == nullptr || config_.zoomPrefKey[0] == '\0')
            return;
        const int chosen = readZoomPreference();
        if (chosen == zoomChosen_)
            return;
        zoomChosen_ = chosen;
        updateZoomTarget();
    }

    void EditorHost::updateZoomTarget()
    {
        if (zoomPin_ > 0)
            zoomTarget_ = zoomPin_;
        else if (zoomSteps_.empty())
            zoomTarget_ = 100;
        else
            zoomTarget_ = fitZoom(zoomChosen_);
    }

    // round(W * z), halves away from zero (std::lround; juce::roundToInt would round 1312.5 to even).
    int EditorHost::zoomedSize(int logical, int percent) const noexcept
    {
        return percent == 100 ? logical : static_cast<int>(std::lround(static_cast<double>(logical) * percent / 100.0));
    }

    juce::Rectangle<int> EditorHost::fitArea() const
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const juce::Displays::Display* d = getPeer() != nullptr
                                             ? displays.getDisplayForRect(getScreenBounds())
                                             : displays.getDisplayForPoint(juce::Desktop::getMousePosition());
        if (d == nullptr)
            d = displays.getPrimaryDisplay();
        return d != nullptr ? d->userArea : juce::Rectangle<int>();
    }

    void EditorHost::applyResizeLimits()
    {
        if (!resizable_)
            return;
        constexpr int kNoLimit = 16384;              // editor px
        const int minW = zoomedSize(std::max(1, panel_->minWidth()), zoomApplied_);
        const int minH = zoomedSize(std::max(1, panel_->minHeight()), zoomApplied_);
        const int maxW = config_.maxWidth > 0 ? std::max(minW, zoomedSize(config_.maxWidth, zoomApplied_)) : kNoLimit;
        const int maxH = config_.maxHeight > 0 ? std::max(minH, zoomedSize(config_.maxHeight, zoomApplied_)) : kNoLimit;
        applyingZoom_ = true;                        // a clamp of the current size here is not a new logical size
        setResizeLimits(minW, minH, maxW, maxH);
        applyingZoom_ = false;
    }

    void EditorHost::followLogicalSize()
    {
        if (!resizable_ || applyingZoom_ || !(zoomScale_ > 0.0f) || getWidth() <= 0 || getHeight() <= 0)
            return;
        const int w = std::max(panel_->minWidth(), juce::roundToInt(static_cast<float>(getWidth()) / zoomScale_));
        const int h = std::max(panel_->minHeight(), juce::roundToInt(static_cast<float>(getHeight()) / zoomScale_));
        if (w == logicalW_ && h == logicalH_)
            return;
        logicalW_ = w;
        logicalH_ = h;
        if (w != panel_->width() || h != panel_->height())
            panel_->resize(w, h);
        a11ySyncedAt_ = -1.0e9;                      // the next frame mirrors the items where they are now
        nudgeFullRate();
        gpuLog("resized: " + juce::String(w) + " x " + juce::String(h) + " logical");
        if (config_.sizeChanged)
            config_.sizeChanged(w, h);
    }

    int EditorHost::fitZoom(int chosen) const
    {
        const auto area = fitArea();
        if (area.isEmpty())
            return chosen;                           // no display known: nothing to fit
        int best = 0;
        for (const int s : zoomSteps_)               // ascending
        {
            if (s > chosen)
                break;
            if (zoomedSize(logicalW_, s) <= area.getWidth() && zoomedSize(logicalH_, s) <= area.getHeight())
                best = s;
        }
        return best > 0 ? best : zoomSteps_.front();
    }

    void EditorHost::refitZoom()
    {
        if (zoomPin_ > 0 || zoomSteps_.empty())
            return;
        updateZoomTarget();
        if (zoomTarget_ != zoomApplied_)
            applyZoom();
    }

    void EditorHost::applyZoom()
    {
        const int before = zoomApplied_;
        zoomApplied_ = zoomTarget_;
        zoomScale_ = static_cast<float>(zoomApplied_) / 100.0f;
        a11y_.setScale(zoomScale_);
        if (before != zoomApplied_)
            applyResizeLimits();                     // limits in editor px follow the zoom; the logical size stays
        const int w = zoomedSize(logicalW_, zoomApplied_);
        const int h = zoomedSize(logicalH_, zoomApplied_);
        if (w == getWidth() && h == getHeight())
            return;
        // resized() moves the render view and resizes the drawable at once; the host follows the editor's size. The
        // logical size is kept: dividing the zoomed size by the zoom again could round it to a neighbour.
        applyingZoom_ = true;
        setSize(w, h);
        applyingZoom_ = false;
        if (before != zoomApplied_)
            gpuLog("zoom: " + juce::String(zoomApplied_) + " % (" + juce::String(w) + " x " + juce::String(h)
                   + "), chosen " + juce::String(zoomChosen_) + " %" + (zoomPin_ > 0 ? ", pinned" : ""));
    }
}

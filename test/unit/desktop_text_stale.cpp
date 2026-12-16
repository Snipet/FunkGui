// FUNKGUI_TEST name=fg.desktop.text_stale timeout=300 gpu=1 links=desktop
//
// fg.desktop.text_stale (v0.29.0; text/Fonts.h generation(), src/gpu/FrameGate.h SurfaceState::fonts): a frame a
// desktop host keeps (an unchanged frame skipped, capture()) is recorded again when the glyph atlas was rebuilt since,
// so its loaded-face text never draws as nothing. A hidden DesktopHost window shows labels in a loaded face (Inter,
// test/unit/text_fixtures.h) on the loop's own clock (no pinned dt: the host decides when to draw), the Panel goes idle
// (needsDraw() false), and the atlas is rebuilt under it (fonts::setAtlasLimits) twice. As fg.desktop.host, on Linux it
// runs only when DISPLAY is set and otherwise skips every row with a note.
//   open.*     the window opened and drew; the labels' ink in the capture
//   idle.*     the Panel answers needsDraw() false and is not drawn while nothing changes (not on Linux, where an X11
//              window keeps no picture and every frame is drawn: DesktopHost.h)
//   capture.*  the atlas rebuilt and no frame since: capture() records the frame again (one draw() more), the labels'
//              ink is all there, and no sink drew a text run as nothing (BgfxSink::totalSkipped(): staleTextRuns,
//              textRunsWithoutAtlas)
//   redraw.*   the atlas rebuilt again: the host's next frames record and draw by themselves (no nudge, the Panel
//              still idle), the capture holds the labels, and still no run was drawn as nothing. On Linux every frame
//              is drawn anyway (an X11 window keeps no picture), so there the gate's half is fg.editorhost.gate's
//              state.fonts and these rows hold trivially; macOS and Windows run them for real
//   title.*    HostServices::setWindowTitle on DesktopHost: SDL's title of the window, read back
// Spec rows only.

#include "text_fixtures.h"

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Config.h>
#include <funkgui/core/Theme.h>
#include <funkgui/desktop/DesktopHost.h>
// gpu/BgfxSink.h names no JUCE symbol (FunkGui::desktop compiles BgfxSink.cpp without JUCE). Indented, as in
// fg.desktop.guard, so that _funkgui_needs_juce keeps this test in the JUCE-free desktop preset.
  #include <funkgui/gpu/BgfxSink.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/Fonts.h>

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace T = funkgui::test;
using funkgui::Col;

namespace
{
    constexpr int kW = 480, kH = 200;

    class LabelPanel final : public funkgui::Panel
    {
    public:
        uint16_t face = 0;
        bool     idle = false;                        // needsDraw() false
        int      draws = 0, ticks = 0;
        funkgui::HostServices* services = nullptr;

        void attach(funkgui::HostServices& s) override { services = &s; }
        int  width() const override { return kW; }
        int  height() const override { return kH; }
        void tick(float) override { ++ticks; }
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            ++draws;
            funkgui::TextStyle label;
            label.px = 22.0f;
            label.font = face;
            for (int i = 0; i < 6; ++i)
                c.text(("Kept frame, label " + std::to_string(i)).c_str(), 12.0f, 8.0f + 30.0f * static_cast<float>(i),
                       label, Col{ 240, 240, 240, 255 });
        }
        bool wantsFullRate() const override { return false; }
        bool needsDraw() const override { return !idle; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    // Pixels whose red channel is over 160: the labels' ink (the ground is the graphite theme's dark).
    long ink(funkgui::desktop::DesktopHost& host, std::string& why)
    {
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        if (!host.capture(rgba, w, h, why))
            return -1;
        long n = 0;
        for (std::size_t i = 0; i < rgba.size(); i += 4u)
            n += rgba[i] > 160 ? 1 : 0;
        return n;
    }

    // Text runs every sink of the process drew as nothing: of an older atlas generation, or with no atlas texture (an
    // atlas emptied and not filled again).
    uint32_t runsDrawnAsNothing()
    {
        const funkgui::BgfxSink::Skipped s = funkgui::BgfxSink::totalSkipped();
        return s.staleTextRuns + s.textRunsWithoutAtlas;
    }

    // The loop for `seconds` of the wall's clock (a turn returns at once when nothing is due), or until `done`.
    template <class Done>
    void pumpFor(funkgui::desktop::DesktopHost& host, double seconds, Done done)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (std::chrono::steady_clock::now() < end && !done() && host.pump())
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    void pumpFor(funkgui::desktop::DesktopHost& host, double seconds)
    {
        pumpFor(host, seconds, [] { return false; });
    }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.text_stale", "", argc, argv);

#if defined(__linux__)
    const char* display = std::getenv("DISPLAY");    // a test's own check: is there an X server to open a window on
    if (display == nullptr || *display == 0)
    {
        std::printf("NOTE     no X display (DISPLAY is not set): every row is skipped\n");
        P.note("skipped", "\"no display\"");
        return P.finish();
    }
    constexpr bool kEveryFrame = true;               // an X11 window keeps no picture: DesktopHost draws every frame
#else
    constexpr bool kEveryFrame = false;
#endif

    namespace fx = text_fixtures;
    LabelPanel panel;
    panel.face = funkgui::fonts::load(std::span<const uint8_t>(fx::latinTtf, sizeof fx::latinTtf), "latin-stale");
    P.eq("setup.face", panel.face != 0, 1);

    funkgui::desktop::Options options;
    options.title = "fg.desktop.text_stale";
    options.themeIndex = 0;
    options.hidden = true;
    options.vsync = false;                           // the loop's own clock paces the frames; no pinned dt
    options.prefsFile = false;
    funkgui::desktop::DesktopHost host(panel, options);
    std::string why;
    const bool opened = host.open(why);
    if (!opened)
        std::printf("NOTE     open() failed: %s\n", why.c_str());
    P.eq("open.ok", opened, 1);
    if (!opened)
        return P.finish();
    for (int i = 0; i < 4 && host.pump(); ++i)
        host.nudgeFullRate();
    P.ge("open.frames", static_cast<double>(host.diagnostics().frames), 1);
    const long inkBefore = ink(host, why);
    if (inkBefore < 0)
        std::printf("NOTE     capture() failed: %s\n", why.c_str());
    std::printf("NOTE     %s, %ld ink pixels\n", host.diagnostics().renderer.c_str(), inkBefore);
    P.ge("open.ink", static_cast<double>(inkBefore), 500);
    const uint32_t staleAtStart = runsDrawnAsNothing();

    // ---- idle: nothing changes, nothing is drawn --------------------------------------------------------------------
    panel.idle = true;
    pumpFor(host, 0.3);                              // the full rate the nudges above asked for runs out
    const int drawsIdle = panel.draws, ticksIdle = panel.ticks;
    const uint32_t skippedIdle = host.diagnostics().skipped;
    pumpFor(host, 0.5);                              // about six frames' time at the idle cadence
    std::printf("NOTE     idle: %d ticks, %d draws, %u skipped\n", panel.ticks - ticksIdle, panel.draws - drawsIdle,
                static_cast<unsigned>(host.diagnostics().skipped - skippedIdle));
    P.ge("idle.ticked", static_cast<double>(panel.ticks - ticksIdle), 3);
    if (!kEveryFrame)
    {
        P.eq("idle.not_drawn", panel.draws - drawsIdle, 0);
        P.ge("idle.skipped", static_cast<double>(host.diagnostics().skipped - skippedIdle), 3);
    }

    // ---- capture: the atlas rebuilt, no frame since -----------------------------------------------------------------
    const uint64_t generation0 = funkgui::fonts::generation();
    funkgui::fonts::setAtlasLimits(funkgui::fonts::atlasLimits());   // the same sizes, emptied: a new generation
    P.eq("capture.generation_moved", funkgui::fonts::generation() != generation0, 1);
    const int drawsBeforeCapture = panel.draws;
    const long inkCaptured = ink(host, why);
    std::printf("NOTE     after the rebuild, capture(): %ld ink pixels (%ld before)\n", inkCaptured, inkBefore);
    P.eq("capture.recorded_again", panel.draws, drawsBeforeCapture + 1);
    P.ge("capture.ink_kept", static_cast<double>(inkCaptured), 0.98 * static_cast<double>(inkBefore));
    P.eq("capture.no_run_drawn_as_nothing", static_cast<int64_t>(runsDrawnAsNothing() - staleAtStart), 0);

    // ---- redraw: the atlas rebuilt again; the host draws by itself --------------------------------------------------
    pumpFor(host, 0.3);                              // capture() asks for one frame more ("to be safe"): it is drawn
    const uint32_t framesQuiet = host.diagnostics().frames;
    pumpFor(host, 0.3);
    if (!kEveryFrame)
        P.eq("redraw.quiet_before", static_cast<int64_t>(host.diagnostics().frames - framesQuiet), 0);
    const uint32_t framesBefore = host.diagnostics().frames;
    const int drawsBefore = panel.draws;
    const uint64_t generation1 = funkgui::fonts::generation();
    funkgui::fonts::setAtlasLimits(funkgui::fonts::atlasLimits());
    P.eq("redraw.generation_moved", funkgui::fonts::generation() != generation1, 1);
    pumpFor(host, 5.0, [&] { return host.diagnostics().frames != framesBefore; });
    const uint32_t framesAfter = host.diagnostics().frames;
    pumpFor(host, 0.4);                              // and then quiet again
    std::printf("NOTE     after the second rebuild: %u frames drawn by itself; %u frames and %d draws in all after "
                "0.4 s more\n", static_cast<unsigned>(framesAfter - framesBefore),
                static_cast<unsigned>(host.diagnostics().frames - framesBefore), panel.draws - drawsBefore);
    P.ge("redraw.drawn_by_itself", static_cast<double>(framesAfter - framesBefore), 1);
    P.ge("redraw.recorded", static_cast<double>(panel.draws - drawsBefore), 1);
    if (!kEveryFrame)
        P.eq("redraw.once", static_cast<int64_t>(host.diagnostics().frames - framesBefore), 1);
    const int drawsBeforeLastCapture = panel.draws;
    const long inkAfter = ink(host, why);
    P.eq("redraw.capture_not_recorded_again", panel.draws, drawsBeforeLastCapture);   // the frame drawn is current
    P.ge("redraw.ink_kept", static_cast<double>(inkAfter), 0.98 * static_cast<double>(inkBefore));
    P.eq("redraw.no_run_drawn_as_nothing", static_cast<int64_t>(runsDrawnAsNothing() - staleAtStart), 0);

    // ---- title: HostServices::setWindowTitle on DesktopHost --------------------------------------------------------
    {
        P.eq("title.panel_has_host", panel.services == static_cast<funkgui::HostServices*>(&host), 1);
        if (panel.services != nullptr)
            panel.services->setWindowTitle("Kept frame \xe2\x80\x94 1");
        const char* t = SDL_GetWindowTitle(host.window());
        P.eq("title.sdl", t != nullptr && std::string(t) == "Kept frame \xe2\x80\x94 1", 1);
        if (panel.services != nullptr)
            panel.services->setWindowTitle("");
        t = SDL_GetWindowTitle(host.window());
        P.eq("title.empty_is_product", t != nullptr && std::string(t) == FUNKGUI_PRODUCT_NAME, 1);
    }

    host.close();
    funkgui::fonts::unload(panel.face);
    return P.finish();
}

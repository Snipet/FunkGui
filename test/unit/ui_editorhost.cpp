// FUNKGUI_TEST name=fg.ui.editorhost timeout=300 gpu=1
//
// fg.ui.editorhost (v0.29.0): a ui::View as the Panel of JUCE's EditorHost, the host of FunkGui's plug-ins
// (gpu/EditorHost.h, ui/View.h). The View has styled elements over a gradient, a clickable counter with a hover style
// and a pointing-hand cursor, an image, a scroll container, a text field and a drag handle. Spec rows only.
//
// Without a window (every platform; EditorHosts that are never put on screen, as fg.editorhost.resize and
// fg.editorhost.cursor make them; JUCE's mouse and key events made by hand and given to the editor's handlers):
//   open.*     the editor is ViewOptions' size, resizable down to the View's minimum and up to EditorConfig's maximum;
//              the View built once, at attach
//   resize.*   a window resize (setSize) reaches the View (its size and its root's layout); below the minimum it gets
//              the minimum
//   hover.*    a move over the counter hovers it, restyles it (its hover background) and shows its cursor; a move
//              away and an exit undo both
//   click.*    a press and release on the counter run its onClick and the View rebuilds once, after the dispatch
//   zoom.*     at a 150 % zoom the editor is 1.5 times the View and a click at editor px reaches the View divided
//   wheel.*    the wheel over the scroll container scrolls it (the View consumes it); the wheel elsewhere is not
//              consumed
//   keys.*     a click focuses the text field (wantsTextInput()), a typed character reaches its onTextInput, Tab moves
//              the focus
//   close.*    an editor closed in the middle of a drag ends the drag (onDragEnd, through Panel::closeGestures)
// In a window (Linux with an X display, as fg.ui.desktop: Xvfb and Mesa's lavapipe here; skipped elsewhere and with no
// display, with a note): the editor on the desktop with its surface attached on Vulkan, frames ticked by hand through
// the FramePump:
//   live.*     attached, no fallback; frames are submitted and the View drawn; idle, the View answers needsDraw()
//              false and builds nothing, yet the editor submits every frame (Linux: renderViewKeepsFrame is false, so
//              EditorHost never skips; Diagnostics::skipped stays 0); the View's accessibility items are mirrored as
//              the editor's A11yBridge children (the counter's title), and the bridge's press action clicks it
// What is not observed here: pixels (GPU pictures have no read-back on Linux: gpu/GpuPicture.h; the example
// examples/juce_plugin was captured from the X server instead), Panel::keyUp (v0.29.0: fg.editorhost.keys drives it
// with keys it holds and releases itself; here JUCE would ask the real keyboard) and the text-input calls
// (wantsTextInput, textInputRect, textComposition), which EditorHost does not call (printed as NOTE lines).

#include <funkgui/canvas/Images.h>
#include <funkgui/core/Env.h>
#include <funkgui/gpu/EditorHost.h>
#include <funkgui/gpu/FramePump.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/test/Harness.h>
#include <funkgui/ui/Ui.h>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace T = funkgui::test;
using namespace funkgui::ui;
using funkgui::Col;
using funkgui::Cursor;
using MC = juce::MouseCursor;

#if defined(__linux__)
namespace juce::detail
{
    bool dispatchNextMessageOnSystemQueue(bool returnIfNoPendingMessages);   // juce_Messaging_linux.cpp
}
#endif

namespace
{
    constexpr uint32_t kImageId = 0x00fa1234u;
    constexpr Col kTop = rgb(0x1e293b), kBottom = rgb(0x0f172a);
    constexpr Col kButton = rgb(0x2563eb), kButtonHover = rgb(0x1d4ed8);

    class NoOpProcessor final : public juce::AudioProcessor
    {
    public:
        NoOpProcessor()
            : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
        {
        }

        const juce::String getName() const override { return "fg.ui.editorhost"; }
        void prepareToPlay(double, int) override {}
        void releaseResources() override {}
        void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { buffer.clear(); }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram(int) override {}
        const juce::String getProgramName(int) override { return {}; }
        void changeProgramName(int, const juce::String&) override {}
        void getStateInformation(juce::MemoryBlock&) override {}
        void setStateInformation(const void*, int) override {}
    };

    // What the View's handlers saw; outside the View, so it outlives the editor that owns the View.
    struct Log
    {
        int clicks = 0, dragEnds = 0, keyUps = 0;
        std::string typed;
    };

    class TestView final : public View
    {
    public:
        explicit TestView(Log& log) : View(options()), log_(log) {}

        static ViewOptions options()
        {
            ViewOptions o;
            o.width = 320;
            o.height = 240;
            o.minWidth = 200;
            o.minHeight = 150;
            return o;
        }

        Element build(BuildContext&) override
        {
            auto list = div().id("list").h(60).overflowScroll();
            for (int i = 0; i < 8; ++i)
                list.child(div().key(i).h(20).px(6).child(text("Row " + std::to_string(i))));
            return div().id("root").sizeFull().p(10).gap(6).bg(Gradient::linear(180.0f, kTop, kBottom))
                .child(text("A View in EditorHost").textSize(14))
                .child(div().flex().gap(8).itemsCenter()
                           .child(div().id("count").role(funkgui::A11yRole::button).label("Increment")
                                      .focusable().w(120).h(28).rounded(6).bg(kButton).px(8)
                                      .hover([](Style& s) { s.bg(kButtonHover); })
                                      .cursor(Cursor::pointingHand)
                                      .onClick([this] { ++log_.clicks; })
                                      .child(text("Count " + std::to_string(log_.clicks))))
                           .child(image(kImageId).id("img").size(24).rounded(4))
                           .child(div().id("handle").size(24).rounded(12).bg(rgb(0x64748b))
                                      .onDrag([](const DragEvent&) {})
                                      .onDragEnd([this] { ++log_.dragEnds; })))
                .child(std::move(list))
                .child(div().id("field").textInput().h(22).px(6).border(1.0f, rgb(0x475569))
                           .onTextInput([this](const TextInputEvent& e) { log_.typed += e.utf8(); })
                           .onKeyUp([this] { ++log_.keyUps; })
                           .child(text(log_.typed.empty() ? std::string("type here") : log_.typed)));
        }

    private:
        Log& log_;
    };

    juce::MouseEvent mouseAt(juce::Component& c, float x, float y, juce::ModifierKeys mods = {})
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), { x, y }, mods, 0.0f, 0.0f, 0.0f,
                                0.0f, 0.0f, &c, &c, now, { x, y }, now, 1, false);
    }

    const juce::ModifierKeys kLeft(juce::ModifierKeys::leftButtonModifier);

    struct Rig
    {
        Log log;
        TestView* view = nullptr;
        std::unique_ptr<funkgui::EditorHost> editor;

        Rig(juce::AudioProcessor& p, funkgui::EditorConfig config = {})
        {
            auto owned = std::make_unique<TestView>(log);
            view = owned.get();
            editor = std::make_unique<funkgui::EditorHost>(p, std::move(config), std::move(owned));
        }

        // An element's centre in editor px (the View's px times the zoom the editor is sized at).
        juce::Point<float> centre(const char* id) const
        {
            const funkgui::Rect r = view->bounds(id);
            const float z = static_cast<float>(editor->getWidth()) / static_cast<float>(view->width());
            return { r.centreX() * z, r.centreY() * z };
        }
        void click(const char* id)
        {
            const auto c = centre(id);
            editor->mouseDown(mouseAt(*editor, c.x, c.y, kLeft));
            editor->mouseUp(mouseAt(*editor, c.x, c.y, kLeft));
        }
    };

    double stamp = 0.0;

    void pumpFrame()
    {
        stamp += 1.0 / 60.0;
        funkgui::FramePump::get().tick(stamp);
    }

    void setEnvVar(const char* suffix, const char* value)
    {
        const std::string name = std::string(FUNKGUI_ENV_PREFIX) + suffix;
        if (value != nullptr)
            T::setEnv(name.c_str(), value);
        else
            T::unsetEnv(name.c_str());
        funkgui::envReload();
    }

    bool sameCol(Col a, Col b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

    void headless(T::Probe& P, juce::AudioProcessor& processor)
    {
        // ---- open, resize -------------------------------------------------------------------------------------------
        {
            funkgui::EditorConfig config;
            config.maxWidth = 640;
            config.maxHeight = 480;
            Rig r(processor, std::move(config));
            P.eq("open.width", r.editor->getWidth(), 320);
            P.eq("open.height", r.editor->getHeight(), 240);
            P.eq("open.resizable", r.editor->isResizable() ? 1 : 0, 1);
            P.eq("open.built_once", static_cast<int64_t>(r.view->stats().builds), 1);
            if (auto* c = r.editor->getConstrainer())
            {
                P.eq("open.min_width", c->getMinimumWidth(), 200);
                P.eq("open.min_height", c->getMinimumHeight(), 150);
                P.eq("open.max_width", c->getMaximumWidth(), 640);
                P.eq("open.max_height", c->getMaximumHeight(), 480);
            }
            else
            {
                P.eq("open.has_constrainer", 0, 1);
            }

            r.editor->setSize(400, 300);
            r.view->flush();
            P.eq("resize.view_width", r.view->width(), 400);
            P.eq("resize.view_height", r.view->height(), 300);
            P.near("resize.root_laid_out", r.view->bounds("root").w, 400.0, 0.0);
            r.editor->setSize(120, 100);
            P.eq("resize.min_width", r.view->width(), 200);
            P.eq("resize.min_height", r.view->height(), 150);
        }

        // ---- hover, click, wheel, keys ------------------------------------------------------------------------------
        {
            Rig r(processor);
            const auto c = r.centre("count");
            r.editor->mouseMove(mouseAt(*r.editor, c.x, c.y));
            P.eq("hover.hovered", r.view->isHovered("count") ? 1 : 0, 1);
            const Style* s = r.view->computedStyle("count");
            P.eq("hover.restyled", s != nullptr && sameCol(s->visual.background, kButtonHover) ? 1 : 0, 1);
            P.eq("hover.cursor", r.editor->getMouseCursor() == MC::PointingHandCursor ? 1 : 0, 1);
            P.eq("hover.needs_draw", r.view->needsDraw() ? 1 : 0, 1);
            P.eq("hover.no_rebuild", static_cast<int64_t>(r.view->stats().builds), 1);
            r.editor->mouseMove(mouseAt(*r.editor, 2.0f, 2.0f));
            P.eq("hover.away", r.view->isHovered("count") ? 1 : 0, 0);
            P.eq("hover.away_cursor", r.editor->getMouseCursor() == MC::NormalCursor ? 1 : 0, 1);
            s = r.view->computedStyle("count");
            P.eq("hover.away_restyled", s != nullptr && sameCol(s->visual.background, kButton) ? 1 : 0, 1);
            r.editor->mouseMove(mouseAt(*r.editor, c.x, c.y));
            r.editor->mouseExit(mouseAt(*r.editor, -4.0f, c.y));
            P.eq("hover.exit", r.view->isHovered("count") ? 1 : 0, 0);

            r.click("count");
            P.eq("click.handler", r.log.clicks, 1);
            P.eq("click.rebuilt_once", static_cast<int64_t>(r.view->stats().builds), 2);
            r.click("count");
            P.eq("click.again", r.log.clicks, 2);

            const auto l = r.centre("list");
            juce::MouseWheelDetails wheel{};
            wheel.deltaY = -0.5f;                    // JUCE: negative is the wheel moved toward the user (down)
            r.editor->mouseWheelMove(mouseAt(*r.editor, l.x, l.y), wheel);
            P.ge("wheel.scrolled", r.view->scrollOffset("list").y, 1.0);
            const float scrolled = r.view->scrollOffset("list").y;
            const auto t = r.centre("count");
            r.editor->mouseWheelMove(mouseAt(*r.editor, t.x, t.y), wheel);   // nothing to scroll there
            P.near("wheel.elsewhere_still", r.view->scrollOffset("list").y, scrolled, 0.0);

            r.click("field");
            P.eq("keys.focused", r.view->focusedId() == "field" ? 1 : 0, 1);
            P.eq("keys.wants_text_input", r.view->wantsTextInput() ? 1 : 0, 1);
            const bool used = r.editor->keyPressed(juce::KeyPress('a', juce::ModifierKeys(), 'a'));
            P.eq("keys.used", used ? 1 : 0, 1);
            P.eq("keys.typed", r.log.typed == "a" ? 1 : 0, 1);
            r.editor->keyPressed(juce::KeyPress(juce::KeyPress::tabKey));
            P.eq("keys.tab_moves_focus", r.view->focusedId() == "count" ? 1 : 0, 1);
            std::printf("NOTE     keyUp: not driven here (fg.editorhost.keys holds and releases keys): onKeyUp ran %d "
                        "times\n", r.log.keyUps);
        }

        // ---- zoom ---------------------------------------------------------------------------------------------------
        {
            funkgui::EditorConfig config;
            config.zoomSteps = { 100, 150 };
            Rig r(processor, std::move(config));
            r.view->host()->setZoomPercent(150);
            pumpFrame();                             // the zoom applies at the start of the editor's next frame
            P.eq("zoom.editor_width", r.editor->getWidth(), 480);
            P.eq("zoom.view_width", r.view->width(), 320);
            r.click("count");
            P.eq("zoom.click", r.log.clicks, 1);
        }

        // ---- close in the middle of a drag --------------------------------------------------------------------------
        {
            Log* log = nullptr;
            Log kept;
            {
                Rig r(processor);
                const auto h = r.centre("handle");
                r.editor->mouseDown(mouseAt(*r.editor, h.x, h.y, kLeft));
                r.editor->mouseDrag(mouseAt(*r.editor, h.x + 20.0f, h.y, kLeft));
                log = &r.log;
                r.editor.reset();                    // the host closes the editor with the button still down
                kept = *log;
            }
            P.eq("close.drag_ended", kept.dragEnds, 1);
        }
    }

#if defined(__linux__)
    // Dispatches JUCE's pending messages (X events included), then one frame by hand.
    void spin(int frames)
    {
        for (int i = 0; i < frames; ++i)
        {
            while (juce::detail::dispatchNextMessageOnSystemQueue(true)) {}
            pumpFrame();
        }
    }

    juce::Component* childTitled(juce::Component& parent, const juce::String& title)
    {
        for (auto* c : parent.getChildren())
        {
            if (c->getTitle() == title)
                return c;
            if (auto* inner = childTitled(*c, title))
                return inner;
        }
        return nullptr;
    }

    void live(T::Probe& P, juce::AudioProcessor& processor)
    {
        const char* display = std::getenv("DISPLAY");    // the test's own check: is there an X server
        if (display == nullptr || *display == 0)
        {
            std::printf("NOTE     no X display (DISPLAY is not set): the live rows are skipped\n");
            P.note("live", "\"skipped: no display\"");
            return;
        }

        Rig r(processor);
        juce::Component top;
        top.setOpaque(true);
        top.setInterceptsMouseClicks(false, false);  // the real pointer of the shared X server reaches nothing here
        top.setBounds(40, 40, r.editor->getWidth(), r.editor->getHeight());
        top.addAndMakeVisible(*r.editor);
        top.setVisible(true);
        top.addToDesktop(0);
        for (int i = 0; i < 300 && !r.editor->surfaceAttached(); ++i)
            spin(1);
        P.eq("live.attached", r.editor->surfaceAttached() ? 1 : 0, 1);
        P.eq("live.no_fallback", r.editor->showingFallback() ? 1 : 0, 0);
        if (!r.editor->surfaceAttached())
        {
            top.removeChildComponent(r.editor.get());
            top.removeFromDesktop();
            return;
        }

        spin(5);
        const auto d0 = r.editor->diagnostics();
        const auto s0 = r.view->stats();
        P.ge("live.frames", d0.frames, 1);
        P.ge("live.drawn", static_cast<double>(s0.draws), 1.0);
        P.eq("live.attach_failures", d0.attachFailures, 0);
        P.eq("live.idle_needs_no_draw", r.view->needsDraw() ? 1 : 0, 0);

        spin(10);                                    // idle: nothing changes in the View
        const auto d1 = r.editor->diagnostics();
        const auto s1 = r.view->stats();
        P.eq("live.idle_no_build", static_cast<int64_t>(s1.builds - s0.builds), 0);
        P.ge("live.idle_still_submitted", static_cast<double>(d1.frames - d0.frames), 10.0);
        P.eq("live.idle_never_skipped", static_cast<int64_t>(d1.skipped), 0);

        // Accessibility: the View's items mirrored as the editor's bridge children, and the bridge's press.
        std::vector<funkgui::A11yItem> items;
        r.view->accessibility(items);
        P.ge("live.a11y_items", static_cast<double>(items.size()), 1.0);
        juce::Component* counter = childTitled(*r.editor, "Increment");
        P.eq("live.a11y_mirrored", counter != nullptr ? 1 : 0, 1);
        auto* handler = counter != nullptr ? counter->getAccessibilityHandler() : nullptr;
        P.eq("live.a11y_handler", handler != nullptr ? 1 : 0, 1);
        if (handler != nullptr)
        {
            P.eq("live.a11y_role_button", handler->getRole() == juce::AccessibilityRole::button ? 1 : 0, 1);
            handler->getActions().invoke(juce::AccessibilityActionType::press);
            spin(1);
            P.eq("live.a11y_press_clicks", r.log.clicks, 1);
        }

        r.click("count");
        spin(2);
        const auto s2 = r.view->stats();
        P.eq("live.click", r.log.clicks, handler != nullptr ? 2 : 1);
        P.ge("live.click_drawn", static_cast<double>(s2.draws - s1.draws), 1.0);

        top.removeChildComponent(r.editor.get());
        r.editor.reset();
        top.removeFromDesktop();
        spin(1);
    }
#endif
}

int main(int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    T::Probe P("fg.ui.editorhost", "", argc, argv);
    setEnvVar("UI_ZOOM", nullptr);
    setEnvVar("CANVAS_DUMP", nullptr);
    stamp = juce::Time::getMillisecondCounterHiRes() * 0.001;

    std::vector<uint8_t> rgba(16 * 16 * 4, 0);
    for (int i = 0; i < 16 * 16; ++i)
    {
        rgba[static_cast<size_t>(i) * 4 + 0] = static_cast<uint8_t>((i % 16) * 16);
        rgba[static_cast<size_t>(i) * 4 + 1] = static_cast<uint8_t>((i / 16) * 16);
        rgba[static_cast<size_t>(i) * 4 + 2] = 200;
        rgba[static_cast<size_t>(i) * 4 + 3] = 255;
    }
    funkgui::images::set(kImageId, 16, 16, rgba.data());

    NoOpProcessor processor;
    headless(P, processor);
#if defined(__linux__)
    live(P, processor);
#else
    std::printf("NOTE     the live rows run on Linux with an X display only\n");
    P.note("live", "\"skipped: not Linux\"");
#endif
    std::printf("NOTE     text input: EditorHost never calls wantsTextInput, textInputRect or textComposition\n");
    funkgui::images::remove(kImageId);
    return P.finish();
}

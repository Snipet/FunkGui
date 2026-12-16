// plugin_widgets: FunkGui's plug-in widget set in a desktop window, as it lives in a plug-in's editor. Rule sliders
// (continuous and stepped), dials, a segmented selector, a latch toggle, the theme cells, a hint line that shows what
// is under the pointer, and a code editor with syntax highlighting.
//
// What to look at:
// - funkgui::ParamPort (params/ParamPort.h): one parameter as the widgets see it, a value 0..1. A plug-in hands them
//   its host's parameters; here MemParam keeps the value in memory.
// - funkgui::ValueModel (widgets/ValueModel.h): what a slider or a dial shows for its parameter (label, value text,
//   unit, track position, detents). RangeModel and StepModel below are the least a product writes.
// - funkgui::GestureController (params/GestureController.h): every write a widget makes goes through it, one
//   gesture per drag, click or wheel burst. Made in attach(), polled in idle(), closed by closeGestures().
// - The widgets themselves keep no layout engine: each is constructed with its rectangle, and the Panel forwards
//   tick, draw and input to it: RuleSlider, Dial, SegmentedSelector (over ParamCells), LatchToggle (over
//   ParamToggle), ThemeCells, HintLine and TextEditor (with text::KeywordHighlighter).

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Ease.h>
#include <funkgui/core/Format.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/params/GestureController.h>
#include <funkgui/params/ParamPort.h>
#include <funkgui/text/Highlighter.h>
#include <funkgui/widgets/Dial.h>
#include <funkgui/widgets/HintLine.h>
#include <funkgui/widgets/LatchToggle.h>
#include <funkgui/widgets/RuleSlider.h>
#include <funkgui/widgets/SegmentedSelector.h>
#include <funkgui/widgets/TextEditor.h>
#include <funkgui/widgets/ThemeCells.h>
#include <funkgui/widgets/ValueModel.h>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <memory>
#include <optional>
#include <vector>

// A parameter kept in memory (a plug-in's would forward to its host).
class MemParam final : public funkgui::ParamPort
{
public:
    MemParam(const char* id, float value01, float default01) : id_(id), value_(value01), default_(default01) {}
    float value01() const override { return value_; }
    float default01() const override { return default_; }
    int   numSteps() const override { return 0x7fffffff; }          // continuous
    void  beginGesture() override {}
    void  setValue01(float v) override { value_ = v; }
    void  endGesture() override {}
    const char* id() const override { return id_; }
    void* native() const override { return nullptr; }

private:
    const char* id_;
    float value_, default_;
};

// A continuous parameter shown as lo..hi in a unit: "-18.0 DB".
class RangeModel final : public funkgui::ValueModel
{
public:
    RangeModel(MemParam& p, const char* label, float lo, float hi, const char* unit, bool bipolar = false)
        : param_(p), label_(label), unit_(unit), lo_(lo), hi_(hi), bipolar_(bipolar)
    {
    }
    uint64_t key() const override { return std::bit_cast<uint32_t>(param_.value01()); }   // changes with the view
    void view(funkgui::ValueView& v) const override
    {
        v.label = label_;
        v.track = param_.value01();
        v.trackDefault = param_.default01();
        v.atDefault = funkgui::ease::sameBits(v.track, v.trackDefault);
        v.bipolar = bipolar_;
        funkgui::fmt::db(lo_ + v.track * (hi_ - lo_), 1, v.text.value, sizeof v.text.value);
        std::snprintf(v.text.unit, sizeof v.text.unit, "%s", unit_);
    }
    funkgui::ParamPort* port() override { return &param_; }
    float host01FromTrack(float t) const override { return t; }
    float defaultHost01() const override { return param_.default01(); }

private:
    MemParam& param_;
    const char *label_, *unit_;
    float lo_, hi_;
    bool  bipolar_;
};

// A parameter with a few values (detents): "4:1".
class StepModel final : public funkgui::ValueModel
{
public:
    StepModel(MemParam& p, const char* label, std::vector<funkgui::Detent> detents, const char* unit)
        : param_(p), label_(label), unit_(unit), detents_(std::move(detents))
    {
    }
    uint64_t key() const override { return std::bit_cast<uint32_t>(param_.value01()); }
    void view(funkgui::ValueView& v) const override
    {
        const int n = static_cast<int>(detents_.size());
        const int i = std::min(n - 1, static_cast<int>(param_.value01() * static_cast<float>(n - 1) + 0.5f));
        v.state = funkgui::ValueState::stepped;
        v.label = label_;
        v.nDetents = n;
        v.detents = detents_.data();
        v.detent = i;
        v.track = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        std::snprintf(v.text.value, sizeof v.text.value, "%s", detents_[static_cast<std::size_t>(i)].label);
        std::snprintf(v.text.unit, sizeof v.text.unit, "%s", unit_);
        std::snprintf(v.text.spoken, sizeof v.text.spoken, "%s", detents_[static_cast<std::size_t>(i)].spoken);
    }
    funkgui::ParamPort* port() override { return &param_; }
    float host01FromTrack(float t) const override { return t; }
    float defaultHost01() const override { return param_.default01(); }

private:
    MemParam& param_;
    const char *label_, *unit_;
    std::vector<funkgui::Detent> detents_;
};

class WidgetsPanel final : public funkgui::Panel
{
public:
    WidgetsPanel()
        : threshold_(thresholdP_, "THRESHOLD", -60.0f, 0.0f, "DB"),
          ratio_(ratioP_, "RATIO", { { 0.0f, "2", "2 to 1" }, { 1.0f / 3.0f, "4", "4 to 1" },
                                     { 2.0f / 3.0f, "8", "8 to 1" }, { 1.0f, "20", "20 to 1" } }, ":1"),
          makeup_(makeupP_, "MAKEUP", -12.0f, 12.0f, "DB", true),
          drive_(driveP_, "DRIVE", 0.0f, 24.0f, "DB"),
          tone_(toneP_, "TONE", -6.0f, 6.0f, "DB", true),
          mix_(mixP_, "MIX", 0.0f, 100.0f, "%"),
          sliders_{ funkgui::RuleSlider(threshold_, { 24.0f, 64.0f, 168.0f }, 1),
                    funkgui::RuleSlider(ratio_, { 216.0f, 64.0f, 168.0f }, 2),
                    funkgui::RuleSlider(makeup_, { 408.0f, 64.0f, 168.0f }, 3) },
          dials_{ funkgui::Dial(drive_, { 24.0f, 184.0f }, 4), funkgui::Dial(tone_, { 96.0f, 184.0f }, 5),
                  funkgui::Dial(mix_, { 168.0f, 184.0f }, 6) },
          modeCells_(modeP_, { { "CLEAN" }, { "WARM" }, { "HOT" } }),
          mode_(modeCells_, { { 280.0f, 206.0f, 72.0f, 28.0f }, { 356.0f, 206.0f, 72.0f, 28.0f },
                              { 432.0f, 206.0f, 72.0f, 28.0f } },
                funkgui::CellStyle::boxed, "MODE", { 280.0f, 186.0f }, 7),
          bypassToggle_(bypassP_),
          bypass_(bypassToggle_, { 528.0f, 206.0f, 96.0f, 28.0f }, "BYPASS", 8),
          theme_({ { 616.0f, 82.0f, 72.0f, 24.0f }, { 688.0f, 82.0f, 72.0f, 24.0f } }, "THEME", { 616.0f, 64.0f }, 9),
          hint_("HOVER A CONTROL: ITS SPEC LINE SHOWS HERE. DRAG, WHEEL, DOUBLE-CLICK.", 8.0f),
          editor_(10)
    {
        editor_.setBounds({ 24.0f, 300.0f, 728.0f, 132.0f });
        editor_.setHighlighter(std::make_unique<funkgui::text::KeywordHighlighter>(
            funkgui::text::KeywordRules::cLike()));
        editor_.setPalette(funkgui::TextEditor::defaultPalette());
        editor_.setText("// The editor: click into it and type. Cmd/Ctrl-Z undoes.\n"
                        "float gain(float x, float db)\n"
                        "{\n"
                        "    const float g = powf(10.0f, db / 20.0f);   /* dB to linear */\n"
                        "    return x * g;\n"
                        "}");
    }

    void attach(funkgui::HostServices& host) override
    {
        host_ = &host;
        gestures_.emplace(host);                                     // every widget's writes go through it
        editor_.attach(&host);                                       // the clipboard
    }
    int  width() const override { return 776; }
    int  height() const override { return 476; }
    void idle(double nowSec) override { gestures_->poll(nowSec); }  // ends a wheel gesture after a pause
    void closeGestures() override { gestures_->closeAll(); }

    void tick(float dt) override
    {
        const bool chrome = hint_.alwaysChrome();
        for (funkgui::RuleSlider& s : sliders_)
            s.tick(dt, s.contains(pointer_), false, chrome);
        for (funkgui::Dial& d : dials_)
            d.tick(dt, d.contains(pointer_), false, chrome);
        mode_.tick(dt, pointer_);
        bypass_.tick(dt, pointer_);
        theme_.selector().tick(dt, pointer_);
        editor_.tick(dt);
        hint_.tick(dt);
    }

    bool wantsFullRate() const override
    {
        bool moving = hint_.wantsFullRate() || !mode_.settled() || !bypass_.settled()
                   || !theme_.selector().settled();
        for (const funkgui::RuleSlider& s : sliders_)
            moving = moving || !s.settled();
        for (const funkgui::Dial& d : dials_)
            moving = moving || !d.settled();
        return moving;
    }

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        c.text("PLUG-IN WIDGETS", 24.0f, 18.0f, funkgui::type::kWordmark, th.ink100);
        c.text("SLIDERS", 24.0f, 44.0f, funkgui::type::kCaption, th.ink52);
        c.text("DIALS", 24.0f, 166.0f, funkgui::type::kCaption, th.ink52);
        c.text("EDITOR", 24.0f, 282.0f, funkgui::type::kCaption, th.ink52);
        for (const funkgui::RuleSlider& s : sliders_)
            s.draw(c, th, false);
        for (const funkgui::Dial& d : dials_)
            d.draw(c, th, false);
        mode_.draw(c, th, false);
        bypass_.draw(c, th, false);
        theme_.selector().draw(c, th, false);
        editor_.draw(c, th, false);

        // The footer: the spec line of what is under the pointer (after the first-run hint).
        char spec[96] = "";
        for (const funkgui::RuleSlider& s : sliders_)
            if (s.contains(pointer_))
                s.specLine(spec, sizeof spec);
        for (const funkgui::Dial& d : dials_)
            if (d.contains(pointer_))
                d.specLine(spec, sizeof spec);
        hint_.draw(c, th, 24.0f, 448.0f, 728.0f, spec);
    }

    // ---- Input: each event goes to the widget under the pointer -----------------------------------------------------
    void pointerMove(const funkgui::PointerEvent& e) override
    {
        pointer_ = { e.x, e.y };
        hint_.pointerMoved();
        for (funkgui::RuleSlider& s : sliders_)                     // a detent label under the pointer lights up
        {
            if (s.contains(pointer_))
                s.pointerMove(e);
            else
                s.pointerExit();
        }
    }
    void pointerExit() override
    {
        pointer_ = { -1000.0f, -1000.0f };
        for (funkgui::RuleSlider& s : sliders_)
            s.pointerExit();
    }
    void pointerDown(const funkgui::PointerEvent& e) override
    {
        const funkgui::Point p{ e.x, e.y };
        hint_.noteDown();
        editor_.setFocused(editor_.contains(p));
        if ((pressedSlider_ = sliderAt(p)) != nullptr)
            pressedSlider_->pointerDown(e, *gestures_, *host_);
        else if ((pressedDial_ = dialAt(p)) != nullptr)
            pressedDial_->pointerDown(e, *gestures_, *host_);
        else if (mode_.contains(p))
            mode_.pointerDown(e, *gestures_);
        else if (theme_.selector().contains(p))
            theme_.selector().pointerDown(e, *gestures_);
        else if (bypass_.contains(p))
            bypass_.pointerDown(e, *gestures_);
        else if (editor_.contains(p))
            editor_.pointerDown(e);
    }
    void pointerDrag(const funkgui::PointerEvent& e) override
    {
        if (pressedSlider_ != nullptr)
            pressedSlider_->pointerDrag(e, *gestures_);
        else if (pressedDial_ != nullptr)
            pressedDial_->pointerDrag(e, *gestures_);
        else if (editor_.focused())
            editor_.pointerDrag(e);
        bypass_.pointerDrag(e);
    }
    void pointerUp(const funkgui::PointerEvent& e) override
    {
        if (pressedSlider_ != nullptr)
            pressedSlider_->pointerUp(e, *gestures_);
        else if (pressedDial_ != nullptr)
            pressedDial_->pointerUp(e, *gestures_);
        else if (editor_.focused())
            editor_.pointerUp(e);
        bypass_.pointerUp(e, *gestures_);
        pressedSlider_ = nullptr;
        pressedDial_ = nullptr;
    }
    void doubleClick(const funkgui::PointerEvent& e) override        // back to the default
    {
        const funkgui::Point p{ e.x, e.y };
        if (funkgui::RuleSlider* s = sliderAt(p))
            s->doubleClick(*gestures_);
        else if (funkgui::Dial* d = dialAt(p))
            d->doubleClick(*gestures_);
        else if (editor_.contains(p))
            editor_.doubleClick(e);
    }
    bool wheel(const funkgui::WheelEvent& e) override
    {
        const funkgui::Point p{ e.x, e.y };
        if (funkgui::RuleSlider* s = sliderAt(p))
            return s->wheel(e, *gestures_, host_->nowSeconds());
        if (funkgui::Dial* d = dialAt(p))
            return d->wheel(e, *gestures_, host_->nowSeconds());
        return editor_.contains(p) && editor_.wheel(e);
    }
    bool key(const funkgui::KeyEvent& e) override { return editor_.focused() && editor_.key(e); }
    funkgui::Cursor cursor() const override
    {
        for (const funkgui::RuleSlider& s : sliders_)
            if (s.contains(pointer_))
                return s.cursorAt(pointer_);
        for (const funkgui::Dial& d : dials_)
            if (d.contains(pointer_))
                return d.cursorAt(pointer_);
        if (mode_.contains(pointer_))
            return mode_.cursorAt(pointer_);
        if (theme_.selector().contains(pointer_))
            return theme_.selector().cursorAt(pointer_);
        if (bypass_.contains(pointer_))
            return bypass_.cursorAt(pointer_);
        return editor_.contains(pointer_) ? funkgui::Cursor::text : funkgui::Cursor::normal;
    }

    // Accessibility: each widget describes itself (a screen reader reads these through EditorHost).
    void accessibility(std::vector<funkgui::A11yItem>& out) const override
    {
        for (const funkgui::RuleSlider& s : sliders_)
            s.accessibility(out.emplace_back());
        for (const funkgui::Dial& d : dials_)
            d.accessibility(out.emplace_back());
        mode_.accessibility(out);
        bypass_.accessibility(out);
        theme_.selector().accessibility(out);
        editor_.accessibility(out.emplace_back());
    }
    uint32_t a11yRevision() const override { return 1; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}

private:
    funkgui::RuleSlider* sliderAt(funkgui::Point p)
    {
        for (funkgui::RuleSlider& s : sliders_)
            if (s.contains(p))
                return &s;
        return nullptr;
    }
    funkgui::Dial* dialAt(funkgui::Point p)
    {
        for (funkgui::Dial& d : dials_)
            if (d.contains(p))
                return &d;
        return nullptr;
    }

    // The parameters (a plug-in's host parameters), then what shows them. Declared before the widgets that use them.
    MemParam thresholdP_{ "threshold", 0.7f, 0.75f }, ratioP_{ "ratio", 1.0f / 3.0f, 1.0f / 3.0f },
             makeupP_{ "makeup", 0.5f, 0.5f }, driveP_{ "drive", 0.25f, 0.0f }, toneP_{ "tone", 0.5f, 0.5f },
             mixP_{ "mix", 1.0f, 1.0f }, modeP_{ "mode", 0.5f, 0.0f }, bypassP_{ "bypass", 0.0f, 0.0f };
    RangeModel threshold_;
    StepModel  ratio_;
    RangeModel makeup_, drive_, tone_, mix_;
    funkgui::RuleSlider sliders_[3];
    funkgui::Dial       dials_[3];
    funkgui::ParamCells modeCells_;
    funkgui::SegmentedSelector mode_;
    funkgui::ParamToggle bypassToggle_;
    funkgui::LatchToggle bypass_;
    funkgui::ThemeCells  theme_;
    funkgui::HintLine    hint_;
    funkgui::TextEditor  editor_;

    funkgui::HostServices* host_ = nullptr;
    std::optional<funkgui::GestureController> gestures_;
    funkgui::Point pointer_{ -1000.0f, -1000.0f };
    funkgui::RuleSlider* pressedSlider_ = nullptr;
    funkgui::Dial*       pressedDial_ = nullptr;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    WidgetsPanel panel;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: plug-in widgets";
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "plugin_widgets: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

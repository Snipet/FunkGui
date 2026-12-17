// juce_plugin: the smallest real audio plug-in whose editor is a funkgui::ui::View. A gain with a bypass switch: a
// juce::AudioProcessor with two parameters in an AudioProcessorValueTreeState, and an editor that is FunkGui's
// EditorHost running a View built from elements (a slider made of divs, a toggle, the value as text).
//
// What to look at:
// - createEditor(): `new funkgui::EditorHost(*this, config, std::make_unique<GainView>(...))`. A View is a Panel, so
//   it is all an EditorHost needs: the host draws it on the GPU (Metal, Direct3D 11, Vulkan), converts JUCE's mouse,
//   wheel and key events into the View's, shows its cursors and mirrors its accessibility items for screen readers.
// - The binding to the parameters, the part a plug-in author most needs to get right. Every write goes through a
//   funkgui::GestureController over a funkgui::JuceParamPort, so the host sees one automation gesture per drag
//   (beginChangeGesture at the press, setValueNotifyingHost while it moves, endChangeGesture at the release), one
//   begin/set/end for a click, a double-click or an assistive technology's change, and one per wheel burst.
//   closeGestures() ends a gesture left open when the host closes the editor with the button still down.
// - Following the host: automation (or a preset, or another editor) changes a parameter on any thread. The View
//   reads the parameters in update(dt), which the editor's frame clock calls on the message thread at every frame (60
//   Hz while something moves, about 12 Hz when calm), and invalidates itself when a value differs from the one it
//   built with. No timer, no listener on the audio thread, no lock: getValue() is an atomic read.
// - The processor owns the ports (they outlive every editor), and the editor's size is kept across openings
//   (EditorConfig::sizeChanged), within ViewOptions' minimum and EditorConfig's maximum.

#include <funkgui/gpu/EditorHost.h>
#include <funkgui/params/GestureController.h>
#include <funkgui/params/JuceParamPort.h>
#include <funkgui/ui/Ui.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>

using namespace funkgui::ui;

// ---- The editor: a View ---------------------------------------------------------------------------------------------
class GainView final : public View
{
public:
    GainView(funkgui::JuceParamPort& gain, funkgui::JuceParamPort& bypass, ViewOptions options)
        : View(options), gain_(gain), bypass_(bypass)
    {
    }

    // The host exists from attach(): the gestures write through it (and through its batch and drag services).
    void onAttach() override { gestures_ = std::make_unique<funkgui::GestureController>(*host()); }

    // Every frame, on the message thread, before a pending rebuild: follow the host, close a finished wheel burst.
    void update(float) override
    {
        if (gain_.value01() != shownGain_ || bypass_.value01() != shownBypass_)
            invalidate();
        gestures_->poll(host()->nowSeconds());
    }

    // The host closes the editor: end any drag still open (View's own closeGestures ends the element's drag).
    void closeGestures() override
    {
        View::closeGestures();
        gestures_->closeAll();
    }

    Element build(BuildContext&) override
    {
        shownGain_ = gain_.value01();
        shownBypass_ = bypass_.value01();
        const bool bypassed = shownBypass_ >= 0.5f;
        const std::string valueText = valueString();
        const Col accent = bypassed ? rgb(0x94a3b8) : rgb(0x38bdf8);

        return div().sizeFull().p(24).gap(18)
            .bg(Gradient::linear(160.0f, rgb(0x1e293b), rgb(0x0b1120)))
            .child(div().flex().itemsCenter().justifyBetween()
                       .child(text("FunkGui Gain").textSize(20).textColor(rgb(0xf8fafc)))
                       .child(bypassToggle(bypassed)))
            .child(div().flex().itemsCenter().gap(12)
                       .child(text("GAIN").textSize(11).textColor(rgb(0x94a3b8)).w(48))
                       .child(slider(shownGain_, accent).flex1())
                       .child(text(valueText).textSize(14).textColor(rgb(0xe2e8f0)).w(84).textRight().tabular()))
            .child(text(bypassed ? "Bypassed: the signal passes unchanged."
                                 : "Drag the slider, use the wheel over it, double-click to reset.")
                       .textSize(12).textColor(rgb(0x94a3b8)));
    }

private:
    // A slider made of elements: a track with a fill and a thumb. Press, drag and release are one gesture.
    Element slider(float v, Col accent)
    {
        const float pct01 = std::clamp(v, 0.0f, 1.0f) * 100.0f;
        auto valueAt = [](const MouseEvent& e) { return e.bounds.w > 0.0f ? e.local.x / e.bounds.w : 0.0f; };
        return div().id("gain").relative().h(28).rounded(6).bg(rgb(0x0f172a)).border(1.0f, rgb(0x334155))
            .cursor(funkgui::Cursor::leftRight)
            .role(funkgui::A11yRole::slider).label("Gain").a11yValue(valueString())
            .a11yRange(v, 0.0, 1.0)
            .hover([](Style& s) { s.borderColor(rgb(0x64748b)); })
            .child(div().absolute().left(0).top(0).bottom(0).w(pct(pct01)).rounded(5).bg(accent).opacity(0.35f))
            .child(div().absolute().top(3).bottom(3).w(6).ml(-3).left(pct(pct01)).rounded(3).bg(accent))
            .onMouseDown([this, valueAt](const MouseEvent& e)
                         {
                             if (e.button != funkgui::Button::left || e.popup || e.clicks > 1)
                                 return;                         // a double click resets instead (below)
                             gestures_->beginDrag(gain_);       // beginChangeGesture
                             gestures_->dragTo(valueAt(e));     // setValueNotifyingHost (only when it changes)
                         })
            .onDrag([this](const DragEvent& e)
                    {
                        if (gestures_->dragging() && e.bounds.w > 0.0f)
                            gestures_->dragTo(e.local.x / e.bounds.w);
                    })
            .onMouseUp([this] { gestures_->endDrag(); })        // endChangeGesture
            .onDoubleClick([this] { gestures_->tap(gain_, gain_.default01()); })
            .onWheel([this](const MouseWheelEvent& e)
                     {
                         gestures_->wheelTo(gain_, gain_.value01() + e.dy * 0.1f, host()->nowSeconds());
                         e.preventDefault();
                     })
            .onA11yAction([this](funkgui::A11yAction a, double value)
                          {
                              if (a == funkgui::A11yAction::setValue)
                                  gestures_->tap(gain_, static_cast<float>(value));
                          });
    }

    // The parameter's own text for its value ("-6.0"), with its unit.
    std::string valueString() const
    {
        const auto& p = gain_.parameter();
        return (p.getCurrentValueAsText() + " " + p.getLabel()).toStdString();
    }

    Element bypassToggle(bool on)
    {
        return div().id("bypass").flex().itemsCenter().gap(8).px(10).py(6).rounded(14)
            .bg(on ? rgb(0x7c2d12) : rgb(0x1e293b)).border(1.0f, on ? rgb(0xf97316) : rgb(0x334155))
            .hover([](Style& s) { s.borderColor(rgb(0x94a3b8)); })
            .cursor(funkgui::Cursor::pointingHand)
            .role(funkgui::A11yRole::toggleButton).label("Bypass").checked(on)
            .onClick([this, on] { gestures_->tap(bypass_, on ? 0.0f : 1.0f); })   // one begin/set/end
            .child(div().size(10).roundedFull().bg(on ? rgb(0xf97316) : rgb(0x475569)))
            .child(text("BYPASS").textSize(11).textColor(on ? rgb(0xfed7aa) : rgb(0x94a3b8)));
    }

    funkgui::JuceParamPort& gain_;
    funkgui::JuceParamPort& bypass_;
    std::unique_ptr<funkgui::GestureController> gestures_;
    float shownGain_ = -1.0f, shownBypass_ = -1.0f;     // the values the tree was built with
};

// ---- The processor --------------------------------------------------------------------------------------------------
class GainProcessor final : public juce::AudioProcessor
{
public:
    GainProcessor()
        : juce::AudioProcessor(BusesProperties()
                                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
                                   .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state_(*this, nullptr, "FunkGuiGain", layout()),
          gainPort_(*state_.getParameter("gain")),
          bypassPort_(*state_.getParameter("bypass")),
          gainDb_(state_.getRawParameterValue("gain")),
          bypass_(state_.getRawParameterValue("bypass"))
    {
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        l.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ "gain", 1 }, "Gain", juce::NormalisableRange<float>(-48.0f, 12.0f, 0.1f), 0.0f,
            juce::AudioParameterFloatAttributes().withLabel("dB")));
        l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ "bypass", 1 }, "Bypass", false));
        return l;
    }

    // ---- the editor ----
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override
    {
        funkgui::EditorConfig config;
        config.maxWidth = 900;                       // logical px; the View's own minimum is the lower limit
        config.maxHeight = 400;
        config.sizeChanged = [this](int w, int h)
        {
            editorW_ = w;
            editorH_ = h;
        };
        ViewOptions options;
        options.width = editorW_;
        options.height = editorH_;
        options.minWidth = 380;
        options.minHeight = 180;
        return new funkgui::EditorHost(*this, std::move(config),
                                       std::make_unique<GainView>(gainPort_, bypassPort_, options));
    }

    // ---- the audio ----
    void prepareToPlay(double sampleRate, int) override
    {
        smoothed_.reset(sampleRate, 0.02);
        smoothed_.setCurrentAndTargetValue(targetGain());
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        return layouts.getMainOutputChannelSet() == layouts.getMainInputChannelSet()
            && !layouts.getMainOutputChannelSet().isDisabled();
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
            buffer.clear(ch, 0, buffer.getNumSamples());
        smoothed_.setTargetValue(targetGain());
        if (!smoothed_.isSmoothing() && smoothed_.getTargetValue() == 1.0f)
            return;
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float g = smoothed_.getNextValue();
            for (int ch = 0; ch < getTotalNumInputChannels(); ++ch)
                buffer.getWritePointer(ch)[i] *= g;
        }
    }

    // ---- the rest of AudioProcessor ----
    const juce::String getName() const override { return "FunkGui Gain"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& dest) override
    {
        if (auto xml = state_.copyState().createXml())
            copyXmlToBinary(*xml, dest);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size); xml != nullptr && xml->hasTagName(state_.state.getType()))
            state_.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    float targetGain() const
    {
        return bypass_->load() >= 0.5f ? 1.0f : juce::Decibels::decibelsToGain(gainDb_->load(), -48.0f);
    }

    juce::AudioProcessorValueTreeState state_;
    // The ports after the state: built once its parameters exist, destroyed before them.
    funkgui::JuceParamPort gainPort_, bypassPort_;
    std::atomic<float>* gainDb_;
    std::atomic<float>* bypass_;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothed_{ 1.0f };
    int editorW_ = 480, editorH_ = 200;              // message thread: the editor's last size, its next opening's

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GainProcessor)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new GainProcessor();
}

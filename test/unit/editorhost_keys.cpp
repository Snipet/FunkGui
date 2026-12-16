// FUNKGUI_TEST name=fg.editorhost.keys timeout=120 gpu=1
//
// fg.editorhost.keys (v0.29.0; gpu/EditorHost.h "Keys"): key releases (Panel::keyUp through JUCE's keyStateChanged),
// auto-repeat, F1..F12 and Insert under EditorHost. EditorHosts that are never put on screen (no peer, no surface), as
// fg.editorhost.resize makes them; JUCE's key events made by hand and given to the editor's handlers. Which keys JUCE
// reports down is the test's own (EditorHost::keyCurrentlyDown overridden), so keys are held and released without a
// keyboard. Spec rows only.
//   one.*      a key down then keyStateChanged(false) once it is up: exactly one keyUp with its key and mods; none
//              while it is still down; the release consumed because the press was
//   two.*      two keys held, one released: the up of that one only, then of the other
//   repeat.*   a second press of a held key is a repeat; one keyUp, itself no repeat
//   focus.*    focus loss forgets a held key: no keyUp, the release not consumed
//   text.*     typed text sends no keyUp (Panel.h: keys, not text) and its release is not consumed; a cmd/ctrl chord does
//   free.*     a press the Panel did not consume: its keyUp still comes and the release is not consumed
//   down.*     keyStateChanged(true) never consumes; a key found up there gets its keyUp (macOS's cmd chords)
//   legacy.*   a Panel that ignores keyUp and keys: keyPressed false for F5 and a letter, keyStateChanged false
//   fkeys.*    F1..F12 and Insert reach Panel::key as Key::f1..f12 and Key::insert (Insert: not on macOS)
//   view.*     a ui::View: F5 and Insert reach onKeyDown and are not consumed (the host gets them); onKeyUp fires
//   close.*    an editor closed while a key is held sends no keyUp

#include <funkgui/gpu/EditorHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/ui/Ui.h>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <vector>

namespace T = funkgui::test;
using funkgui::Key;
using funkgui::KeyEvent;
using KP = juce::KeyPress;

namespace
{
    class NoOpProcessor final : public juce::AudioProcessor
    {
    public:
        NoOpProcessor()
            : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
        {
        }

        const juce::String getName() const override { return "fg.editorhost.keys"; }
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

    // What the Panel saw; outside it, so it outlives the editor that owns the Panel.
    struct Log
    {
        std::vector<KeyEvent> downs, ups;
        bool consume = true;                         // key()'s answer
    };

    // A Panel of the minimum: records key() and keyUp().
    class KeyPanel : public funkgui::Panel
    {
    public:
        explicit KeyPanel(Log& log) : log_(log) {}
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return 200; }
        int  height() const override { return 100; }
        void tick(float) override {}
        void draw(funkgui::Canvas&, const funkgui::Theme&) override {}
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
        bool key(const KeyEvent& e) override
        {
            log_.downs.push_back(e);
            return log_.consume;
        }
        void keyUp(const KeyEvent& e) override { log_.ups.push_back(e); }

    private:
        Log& log_;
    };

    // A Panel written before v0.29.0: no key() and no keyUp() of its own.
    class LegacyPanel final : public funkgui::Panel
    {
    public:
        void attach(funkgui::HostServices&) override {}
        int  width() const override { return 200; }
        int  height() const override { return 100; }
        void tick(float) override {}
        void draw(funkgui::Canvas&, const funkgui::Theme&) override {}
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    // A View whose root records its key handlers (keys go to the root when nothing is focused).
    class KeyView final : public funkgui::ui::View
    {
    public:
        explicit KeyView(Log& log) : View(options()), log_(log) {}
        static funkgui::ui::ViewOptions options()
        {
            funkgui::ui::ViewOptions o;
            o.width = 200;
            o.height = 100;
            return o;
        }
        funkgui::ui::Element build(funkgui::ui::BuildContext&) override
        {
            using namespace funkgui::ui;
            return div().id("root").sizeFull()
                .onKeyDown([this](const KeyboardEvent& e) { log_.downs.push_back(toKey(e)); })
                .onKeyUp([this](const KeyboardEvent& e) { log_.ups.push_back(toKey(e)); });
        }

    private:
        static KeyEvent toKey(const funkgui::ui::KeyboardEvent& e)
        {
            KeyEvent k;
            k.key = e.key;
            k.ch = e.ch;
            k.mods = e.mods;
            k.repeat = e.repeat;
            return k;
        }
        Log& log_;
    };

    // The keys JUCE reports down are the test's.
    class KeyHost final : public funkgui::EditorHost
    {
    public:
        KeyHost(juce::AudioProcessor& p, std::unique_ptr<funkgui::Panel> panel, const std::set<int>& down)
            : funkgui::EditorHost(p, {}, std::move(panel)), down_(down)
        {
        }

    protected:
        bool keyCurrentlyDown(int code) const override { return down_.count(code) != 0; }

    private:
        const std::set<int>& down_;
    };

    struct Rig
    {
        Log log;
        std::set<int> down;
        std::unique_ptr<KeyHost> editor;

        explicit Rig(juce::AudioProcessor& p) { editor = std::make_unique<KeyHost>(p, std::make_unique<KeyPanel>(log), down); }

        bool press(int code, int mods = 0, juce::juce_wchar text = 0)
        {
            down.insert(code);
            editor->keyStateChanged(true);
            return editor->keyPressed(KP(code, juce::ModifierKeys(mods), text));
        }
        bool release(int code)
        {
            down.erase(code);
            return editor->keyStateChanged(false);
        }
    };

    int I(bool b) { return b ? 1 : 0; }

    void run(T::Probe& P, juce::AudioProcessor& processor)
    {
        const int shift = juce::ModifierKeys::shiftModifier;
        const int cmd = juce::ModifierKeys::commandModifier;

        // ---- one key ------------------------------------------------------------------------------------------------
        {
            Rig r(processor);
            P.eq("one.down_used", I(r.press(KP::leftKey, shift)), 1);
            P.eq("one.down_not_repeat", I(!r.log.downs.empty() && !r.log.downs.back().repeat), 1);
            P.eq("one.held_no_up", I(r.editor->keyStateChanged(false)), 0);   // another key's release: this one held
            P.eq("one.held_up_count", static_cast<int64_t>(r.log.ups.size()), 0);
            P.eq("one.release_consumed", I(r.release(KP::leftKey)), 1);
            P.eq("one.up_count", static_cast<int64_t>(r.log.ups.size()), 1);
            if (r.log.ups.size() == 1)
            {
                P.eq("one.up_key", I(r.log.ups[0].key == Key::left), 1);
                P.eq("one.up_shift", I(r.log.ups[0].mods.shift), 1);
                P.eq("one.up_no_cmd", I(r.log.ups[0].mods.cmd), 0);
                P.eq("one.up_not_repeat", I(r.log.ups[0].repeat), 0);
            }
            P.eq("one.again_not_consumed", I(r.editor->keyStateChanged(false)), 0);
            P.eq("one.again_no_up", static_cast<int64_t>(r.log.ups.size()), 1);
        }

        // ---- two keys held, one released ----------------------------------------------------------------------------
        {
            Rig r(processor);
            r.press(KP::leftKey);
            r.press(KP::rightKey);
            r.release(KP::rightKey);
            P.eq("two.first_up_count", static_cast<int64_t>(r.log.ups.size()), 1);
            P.eq("two.first_up_right", I(!r.log.ups.empty() && r.log.ups[0].key == Key::right), 1);
            r.release(KP::leftKey);
            P.eq("two.second_up_count", static_cast<int64_t>(r.log.ups.size()), 2);
            P.eq("two.second_up_left", I(r.log.ups.size() == 2 && r.log.ups[1].key == Key::left), 1);
        }

        // ---- auto-repeat --------------------------------------------------------------------------------------------
        {
            Rig r(processor);
            r.press(KP::F5Key);
            r.press(KP::F5Key);                      // held: the system repeats it
            r.press(KP::F5Key);
            P.eq("repeat.downs", static_cast<int64_t>(r.log.downs.size()), 3);
            if (r.log.downs.size() == 3)
            {
                P.eq("repeat.first_not_repeat", I(r.log.downs[0].repeat), 0);
                P.eq("repeat.second_repeat", I(r.log.downs[1].repeat), 1);
                P.eq("repeat.third_repeat", I(r.log.downs[2].repeat), 1);
            }
            r.release(KP::F5Key);
            P.eq("repeat.one_up", static_cast<int64_t>(r.log.ups.size()), 1);
            P.eq("repeat.up_not_repeat", I(!r.log.ups.empty() && !r.log.ups[0].repeat), 1);
            r.press(KP::F5Key);
            P.eq("repeat.new_press_not_repeat", I(r.log.downs.size() == 4 && !r.log.downs[3].repeat), 1);
        }

        // ---- focus loss ---------------------------------------------------------------------------------------------
        {
            Rig r(processor);
            r.press(KP::upKey);
            r.editor->focusLost(juce::Component::focusChangedDirectly);
            P.eq("focus.release_not_consumed", I(r.release(KP::upKey)), 0);
            P.eq("focus.no_up", static_cast<int64_t>(r.log.ups.size()), 0);
            r.press(KP::upKey);
            P.eq("focus.press_after_not_repeat", I(r.log.downs.size() == 2 && !r.log.downs[1].repeat), 1);
        }

        // ---- typed text and chords ----------------------------------------------------------------------------------
        {
            Rig r(processor);
            P.eq("text.used", I(r.press('a', 0, 'a')), 1);
            P.eq("text.release_not_consumed", I(r.release('a')), 0);
            P.eq("text.no_up", static_cast<int64_t>(r.log.ups.size()), 0);
            P.eq("text.chord_used", I(r.press('z', cmd, 0)), 1);
            P.eq("text.chord_release_consumed", I(r.release('z')), 1);
            P.eq("text.chord_up", static_cast<int64_t>(r.log.ups.size()), 1);
            if (r.log.ups.size() == 1)
            {
                P.eq("text.chord_up_char", I(r.log.ups[0].key == Key::character && r.log.ups[0].ch == U'z'), 1);
                P.eq("text.chord_up_cmd", I(r.log.ups[0].mods.cmd), 1);
            }
            P.eq("text.space_used", I(r.press(KP::spaceKey, 0, ' ')), 1);
            r.release(KP::spaceKey);
            P.eq("text.space_up", I(r.log.ups.size() == 2 && r.log.ups[1].key == Key::space), 1);
        }

        // ---- a press the Panel did not consume ----------------------------------------------------------------------
        {
            Rig r(processor);
            r.log.consume = false;
            P.eq("free.down_not_used", I(r.press(KP::F7Key)), 0);
            P.eq("free.release_not_consumed", I(r.release(KP::F7Key)), 0);
            P.eq("free.up", I(r.log.ups.size() == 1 && r.log.ups[0].key == Key::f7), 1);
        }

        // ---- keyStateChanged(true) ----------------------------------------------------------------------------------
        {
            Rig r(processor);
            r.press('s', cmd, 0);
            r.down.erase('s');                       // released with cmd held: no release event (macOS)
            P.eq("down.not_consumed", I(r.editor->keyStateChanged(true)), 0);   // the modifier change
            P.eq("down.up_found", I(r.log.ups.size() == 1 && r.log.ups[0].ch == U's'), 1);
            P.eq("down.forgotten", I(r.editor->keyStateChanged(false)), 0);
        }

        // ---- a Panel written before v0.29.0 -------------------------------------------------------------------------
        {
            std::set<int> down;
            KeyHost e(processor, std::make_unique<LegacyPanel>(), down);
            down.insert(KP::F5Key);
            P.eq("legacy.state_down", I(e.keyStateChanged(true)), 0);
            P.eq("legacy.f5_not_used", I(e.keyPressed(KP(KP::F5Key))), 0);
            down.clear();
            P.eq("legacy.f5_release", I(e.keyStateChanged(false)), 0);
            down.insert('a');
            P.eq("legacy.letter_not_used", I(e.keyPressed(KP('a', juce::ModifierKeys(), 'a'))), 0);
            down.clear();
            P.eq("legacy.letter_release", I(e.keyStateChanged(false)), 0);
            down.insert(KP::leftKey);
            P.eq("legacy.left_not_used", I(e.keyPressed(KP(KP::leftKey))), 0);
            down.clear();
            P.eq("legacy.left_release", I(e.keyStateChanged(false)), 0);
        }

        // ---- F1..F12 and Insert -------------------------------------------------------------------------------------
        {
            Rig r(processor);
            const int codes[12] = { KP::F1Key, KP::F2Key, KP::F3Key, KP::F4Key, KP::F5Key, KP::F6Key,
                                    KP::F7Key, KP::F8Key, KP::F9Key, KP::F10Key, KP::F11Key, KP::F12Key };
            int mapped = 0;
            for (int i = 0; i < 12; ++i)
            {
                r.log.downs.clear();
                r.press(codes[i], shift);
                r.release(codes[i]);
                if (r.log.downs.size() == 1 && r.log.downs[0].key == static_cast<Key>(static_cast<int>(Key::f1) + i)
                    && r.log.downs[0].mods.shift && r.log.downs[0].ch == 0)
                    ++mapped;
            }
            P.eq("fkeys.f1_to_f12", mapped, 12);
            P.eq("fkeys.ups", static_cast<int64_t>(r.log.ups.size()), 12);
            if (KP::insertKey > 0)
            {
                r.log.downs.clear();
                r.press(KP::insertKey);
                P.eq("fkeys.insert", I(r.log.downs.size() == 1 && r.log.downs[0].key == Key::insert), 1);
            }
            else
            {
                std::printf("NOTE     no Insert key on this platform (juce::KeyPress::insertKey is -1)\n");
                P.note("fkeys.insert", "\"skipped: no Insert key\"");
            }
        }

        // ---- a ui::View ---------------------------------------------------------------------------------------------
        {
            Log log;
            std::set<int> down;
            KeyHost e(processor, std::make_unique<KeyView>(log), down);
            down.insert(KP::F5Key);
            P.eq("view.f5_not_consumed", I(e.keyPressed(KP(KP::F5Key))), 0);
            P.eq("view.f5_key_down", I(log.downs.size() == 1 && log.downs[0].key == Key::f5), 1);
            down.clear();
            P.eq("view.f5_release_not_consumed", I(e.keyStateChanged(false)), 0);
            P.eq("view.f5_key_up", I(log.ups.size() == 1 && log.ups[0].key == Key::f5), 1);
            if (KP::insertKey > 0)
            {
                down.insert(KP::insertKey);
                P.eq("view.insert_not_consumed", I(e.keyPressed(KP(KP::insertKey))), 0);
                P.eq("view.insert_key_down", I(log.downs.size() == 2 && log.downs[1].key == Key::insert), 1);
            }
            P.eq("view.letter_not_consumed", I(e.keyPressed(KP('q', juce::ModifierKeys(), 'q'))), 0);
        }

        // ---- close with a key held ----------------------------------------------------------------------------------
        {
            Log kept;
            {
                Rig r(processor);
                r.press(KP::downKey);
                r.editor.reset();                    // the host closes the editor with the key still down
                r.down.clear();
                kept = r.log;
            }
            P.eq("close.no_up", static_cast<int64_t>(kept.ups.size()), 0);
            P.eq("close.down_seen", static_cast<int64_t>(kept.downs.size()), 1);
        }
    }
}

int main(int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    T::Probe P("fg.editorhost.keys", "", argc, argv);
    NoOpProcessor processor;
    run(P, processor);
    return P.finish();
}

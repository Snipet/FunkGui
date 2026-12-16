// controls: every ready-made component of funkgui::ui (ui/Components.h) in one realistic window, a project's settings,
// and the data flow they share: value + callback. The View owns a plain struct (Settings); each control is given the
// value it shows and a callback that stores the new one; any callback that runs rebuilds the View, so the next build
// shows what was stored, and the two monospaced lines at the bottom print the model as it changes. Nothing is bound,
// observed or two-way: the struct is the truth, and "Discard" is one assignment.
//
// Tabs: General (text fields: a name, a short code with a length limit and Enter to submit, a password; a description
// in a prose text area that grows with its text; a build script in the syntax-highlighted code editor; check boxes; two radio groups, one over an enum), Audio (selects that open the
// host's menu; sliders with their values; a progress bar; a switch that enables a section, whose controls are disabled
// while it is off), Advanced (a list of 100,000 rows filtered by a search field, a context menu on each row; a danger
// zone) and About (badges, a large button, an indeterminate then a determinate progress bar). Around them: icon buttons
// with tooltips, a popover anchored to "Share", and a confirmation dialog ("Discard changes?").
//
// Keyboard: everything works without a pointer. Tab and Shift+Tab move through the controls in order (the focus ring
// is the `focus` token's outline); a radio group or the tab bar is one Tab stop whose arrow keys choose; Enter or Space
// presses a button, ticks a check box or opens a select (Up and Down change it while it is closed); a slider takes the
// arrows, Page Up/Down, Home and End; Tab leaves the description, and the code editor keeps Tab for indenting unless it
// was made with tabMovesFocus (this one is, so Tab leaves it too); Escape closes the popover and the dialog, whose focus is trapped until it closes.
//
// What to look at:
// - checkbox(label, value, onChange), toggle, slider(value, onChange, SliderRange{lo, hi, step}), radioGroup (an int,
//   or an enum: radioGroup<E>(cx, id, value, {{E, label}...}, onChange)): the value + callback convention.
// - textInput(cx, id, value, onChange, TextInputOptions{...}), textArea(cx, id, value, onChange, TextAreaOptions{...})
//   for prose (any face, UTF-8, wrapping; autoGrow) and codeEditor(cx, id, value, onChange, CodeEditorOptions) for
//   code (monospaced, highlighted in the tokens' colours, line numbers): components with state of their own (caret,
//   undo) keep it in cx.state under their id; the text stays yours.
// - tabs(cx, id, active, labels, onChange, panels): every tab's panel stays mounted (the inactive ones display:
//   none), so a text field keeps its caret and undo across a tab switch.
// - select(cx, index, options, onChange) and contextMenu(cx, items, onChoose): menus are the host's.
// - virtualList(cx, id, count, rowHeight, row): only the rows in view are built (the count under the list says so).
// - popover(cx, anchorId, content, onDismiss) and dialog(cx, id, title, body, footer, onClose): overlays are called
//   in build() while they are open; whether they are open is a member like any other value.
// - Element::tooltip(text), disabled(bool), and the `font` token (onAttach(): Inter as the View's face).

#include <funkgui/media/Svg.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/Highlighter.h>
#include <funkgui/ui/Ui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class ControlsView final : public View
{
public:
    // `inter`: Inter-Regular-Latin.ttf (fonts/Inter/, copied beside the executable). Missing, the View keeps the
    // bundled face: every string below is ASCII, which the bundled face has.
    explicit ControlsView(std::filesystem::path inter)
        : View(ViewOptions{ 940, 660, 560, 440, true, 1.0f }), interPath_(std::move(inter))
    {
        for (int i = 0; i < kEntries; ++i)
            entries_.push_back(entryName(i));
        refilter();
    }

    // The face is loaded once per process (fonts::find answers a second View) and made the View's default face
    // (setDefaultFont: no token set has to carry it); every component inherits it.
    void onAttach() override
    {
        uint16_t face = funkgui::fonts::find("Inter");
        if (face == 0)
            face = funkgui::fonts::loadFile(interPath_.string().c_str(), "Inter");
        if (face != 0)
            setDefaultFont(face);
    }

    // ---- The model: a plain struct, compared with == to know what is unsaved ---------------------------------------
    enum class LineEnding { lf, crlf };
    struct Settings
    {
        std::string name = "Night Drive", code = "ND-01", password, script = kScript;
        std::string description = "Second single. Mix due Friday; the stems are rendered by the script below.";
        bool reopen = true, autosave = true, reports = false;
        int indent = 1;                                  // Tabs, 2 spaces, 4 spaces
        LineEnding endings = LineEnding::lf;
        int rate = 1, buffer = 2;                        // indices into kRates, kBuffers
        float gainDb = -6.0f, pan = 0.0f, latencyMs = 12.0f;
        bool monitor = false, lowLatency = true;
        float inputDb = 0.0f;
        int inputChannel = 0;
        bool developer = false, gpuTimings = false;
        int logLevel = 1;
        bool operator==(const Settings&) const = default;
    };

    Element build(BuildContext& cx) override
    {
        const Theme& th = cx.theme();
        const bool dirty = !(m_ == saved_);
        if (share_)
            popover(cx, "share", sharePanel(cx), [this] { share_ = false; });
        if (confirm_ != Confirm::none)
            confirmDialog(cx);

        return div().sizeFull().flex().flexCol().bg(th.ground)
            .child(div().flex().itemsCenter().gap(10).px(20).py(12).borderB(1, th.ink16)
                       .child(svg(appIcon_).size(22).textColor(th.accent))
                       .child(text("Project settings").textSize(16).bold())
                       .child(dirty ? badge("Unsaved").cls("accent") : badge("Saved").cls("outline"))
                       .child(spacer())
                       .child(button(shareIcon_, "Share").id("share").cls("ghost")
                                  .tooltip("Share a read-only link").onClick([this] { share_ = !share_; }))
                       .child(iconButton(helpIcon_, "Keyboard help")
                                  .tooltip("Tab moves, arrows choose, Enter or Space presses, Escape closes")))
            .child(div().flex1().overflowYScroll().px(20).pt(10).pb(16)
                       .child(tabs(cx, "tabs", tab_, { "General", "Audio", "Advanced", "About" },
                                   [this](int i) { tab_ = i; }, panels(cx))))
            .child(modelLines(th))
            .child(div().flex().itemsCenter().gap(8).px(20).py(10).borderT(1, th.ink16)
                       .child(text(lastChange_).flex1().nowrap().ellipsis().textSize(12).textColor(th.ink52))
                       .child(button("Discard...").cls("ghost").disabled(!dirty)
                                  .onClick([this] { confirm_ = Confirm::discard; }))
                       .child(button("Revert").disabled(!dirty).onClick([this] { m_ = saved_; note("reverted"); }))
                       .child(button("Save").cls("primary").tooltip("Writes the model as it is")
                                  .onClick([this] { saved_ = m_; note("saved"); })));
    }

    // The update check on the About tab: time comes from tick(dt), so a test sees the same frames every run.
    void update(float dt) override
    {
        if (check_ == Check::checking || check_ == Check::downloading)
        {
            checkT_ += dt;
            if (check_ == Check::checking && checkT_ >= 1.5f)
            {
                check_ = Check::downloading;
                checkT_ = 0.0f;
            }
            else if (check_ == Check::downloading && checkT_ >= 2.5f)
            {
                check_ = Check::done;
                note("update 2.4.2 installed");
            }
            invalidate();
            requestFrame();                              // keep ticking while it runs
        }
    }

private:
    static constexpr int kEntries = 100000;
    static constexpr const char* kScript = "#!/bin/sh\n# Render the stems, then the mix.\nset -e\n"
                                           "for stem in drums bass keys; do\n  render --stem \"$stem\" --rate 48000\n"
                                           "done\nmix --out \"night-drive.wav\"  # 24-bit\n";
    inline static const std::vector<std::string> kRates = { "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz" };
    inline static const std::vector<std::string> kBuffers = { "64 samples", "128 samples", "256 samples",
                                                              "512 samples" };

    // ---- Small builders -------------------------------------------------------------------------------------------
    Element section(const char* title, Element body)
    {
        body.gap(12);
        return div().grow().basis(360).minW(300).gap(10)
            .child(text(title).textSize(11).bold().tracking(0.8f).textColor(theme().ink52))
            .child(std::move(body));
    }

    // A labelled row: the label column, then the control (and a value or a hint after it).
    Element field(std::string name, Element control, std::string after = {}, bool enabled = true)
    {
        const Theme& th = theme();
        control.flex1();
        auto row = div().flex().itemsCenter().gap(12).minH(30)
            .child(text(std::move(name)).w(112).shrink0().textColor(enabled ? th.ink70 : th.ink32))
            .child(std::move(control));
        if (!after.empty())
            row.child(text(std::move(after)).w(76).shrink0().textRight().tabular()
                          .textColor(enabled ? th.ink100 : th.ink32));
        return row;
    }

    std::vector<Element> panels(BuildContext& cx)
    {
        const auto columns = [] { return div().flex().flexWrap().gap(28).itemsStart(); };
        std::vector<Element> p;
        p.push_back(columns().child(project(cx)).child(editor(cx)));
        p.push_back(columns().child(device()).child(monitoring(cx)));
        p.push_back(columns().child(cache(cx)).child(developer(cx)));
        p.push_back(about());
        return p;
    }

    // ---- General ------------------------------------------------------------------------------------------------
    Element project(BuildContext& cx)
    {
        CodeEditorOptions script;
        script.highlighter = [] { return std::make_unique<funkgui::text::KeywordHighlighter>(
                                      funkgui::text::KeywordRules::scriptLike()); };
        script.tabMovesFocus = true;                     // Tab leaves the editor: the form stays keyboard-operable
        return section("PROJECT", div()
            .child(field("Name", textInput(cx, "name", m_.name,
                                           [this](const std::string& s) { m_.name = s; note("name = \"" + s + "\""); },
                                           { .placeholder = "Untitled", .label = "Project name" })))
            .child(field("Short code", textInput(cx, "code", m_.code,
                                                 [this](const std::string& s) { m_.code = s; note("code = " + s); },
                                                 { .placeholder = "ABC-12", .maxLength = 8,
                                                   .onSubmit = [this](const std::string& s)
                                                   { note("code submitted with Enter: " + s); } }),
                         std::to_string(m_.code.size()) + " / 8"))
            .child(field("Signing key", textInput(cx, "secret", m_.password,
                                                  [this](const std::string& s)
                                                  { m_.password = s; note("password changed"); },
                                                  { .placeholder = "Password", .password = true })))
            .child(text("Description").textColor(theme().ink70))
            .child(textArea(cx, "description", m_.description,
                            [this](const std::string& s) { m_.description = s; note("description edited"); },
                            { .placeholder = "What is this project?", .label = "Description", .autoGrow = true,
                              .minRows = 2, .maxRows = 6 }))
            .child(text("Build script").textColor(theme().ink70))
            .child(codeEditor(cx, "script", m_.script,
                              [this](const std::string& s) { m_.script = s; note("script edited"); }, std::move(script))
                       .h(150)));
    }

    Element editor(BuildContext& cx)
    {
        const Theme& th = theme();
        return section("EDITOR", div()
            .child(checkbox("Reopen the last project at launch", m_.reopen,
                            [this](bool on) { m_.reopen = on; note(on ? "reopen on" : "reopen off"); }))
            .child(checkbox("Autosave every 5 minutes", m_.autosave,
                            [this](bool on) { m_.autosave = on; note(on ? "autosave on" : "autosave off"); })
                       .tooltip("Saves a copy beside the project, never over it"))
            .child(checkbox("Send anonymous usage reports", m_.reports,
                            [this](bool on) { m_.reports = on; note(on ? "reports on" : "reports off"); }))
            .child(separator())
            .child(text("Indentation").textColor(th.ink70))
            .child(radioGroup(cx, "indent", m_.indent, { "Tabs", "2 spaces", "4 spaces" },
                              [this](int i) { m_.indent = i; note("indent = " + std::to_string(i)); })
                       .flex().flexRow().gap(18))
            .child(text("Line endings").textColor(th.ink70))
            .child(radioGroup<LineEnding>(cx, "endings", m_.endings,
                                          { { LineEnding::lf, "LF (macOS, Linux)" }, { LineEnding::crlf, "CRLF (Windows)" } },
                                          [this](LineEnding e)
                                          { m_.endings = e; note(e == LineEnding::lf ? "endings = LF" : "endings = CRLF"); })
                       .flex().flexRow().gap(18)));
    }

    // ---- Audio --------------------------------------------------------------------------------------------------
    Element device()
    {
        BuildContext& cx = context();
        const float load[] = { 0.71f, 0.55f, 0.42f, 0.31f };   // a smaller buffer costs more
        return section("DEVICE", div()
            .child(field("Sample rate", select(cx, m_.rate, kRates, [this](int i)
                                               { m_.rate = i; note("rate = " + kRates[static_cast<size_t>(i)]); })))
            .child(field("Buffer", select(cx, m_.buffer, kBuffers, [this](int i)
                                          { m_.buffer = i; note("buffer = " + kBuffers[static_cast<size_t>(i)]); })))
            .child(field("Output gain", slider(m_.gainDb, [this](float v) { m_.gainDb = v; note("gain = " + db(v)); },
                                               SliderRange{ -60.0f, 6.0f, 0.5f })
                                            .tooltip("Drag, or the arrow keys: 0.5 dB a step"),
                         db(m_.gainDb)))
            .child(field("Pan", slider(m_.pan, [this](float v) { m_.pan = v; note("pan = " + pan(v)); },
                                       SliderRange{ -1.0f, 1.0f, 0.0f }),
                         pan(m_.pan)))
            .child(field("Latency", slider(m_.latencyMs, [this](float v)
                                           { m_.latencyMs = v; note("latency = " + ms(v)); },
                                           SliderRange{ 0.0f, 100.0f, 1.0f }),
                         ms(m_.latencyMs)))
            .child(field("CPU load", progress(load[m_.buffer]),
                         std::to_string(static_cast<int>(load[m_.buffer] * 100.0f + 0.5f)) + " %")));
    }

    Element monitoring(BuildContext& cx)
    {
        const bool on = m_.monitor;
        return section("INPUT MONITORING", div()
            .child(toggle("Monitor the input while recording", on,
                          [this](bool v) { m_.monitor = v; note(v ? "monitoring on" : "monitoring off"); }))
            .child(text(on ? "Monitoring adds the latency below to what you hear."
                           : "Off: the controls below are disabled until it is on.")
                       .textSize(12).textColor(theme().ink52))
            .child(field("Input", select(cx, m_.inputChannel, { "Input 1", "Input 2", "Inputs 1 + 2" },
                                         [this](int i) { m_.inputChannel = i; note("input channel changed"); })
                                      .disabled(!on), {}, on))
            .child(field("Input gain", slider(m_.inputDb, [this](float v) { m_.inputDb = v; note("input = " + db(v)); },
                                              SliderRange{ -24.0f, 24.0f, 0.5f }).disabled(!on),
                         db(m_.inputDb), on))
            .child(checkbox("Low-latency path", m_.lowLatency,
                            [this](bool v) { m_.lowLatency = v; note(v ? "low latency on" : "low latency off"); })
                       .disabled(!on)));
    }

    // ---- Advanced: 100,000 rows, built only where they are seen --------------------------------------------------
    Element cache(BuildContext& cx)
    {
        const Theme& th = theme();
        auto list = virtualList(cx, "cache", static_cast<int>(shown_.size()), 28.0f, [this, &cx, &th](int row)
        {
            const int i = shown_[static_cast<size_t>(row)];
            static const char* const kinds[] = { "VST3", "CLAP", "AU" };
            return div().flex().itemsCenter().gap(10).px(10).cursor(funkgui::Cursor::pointingHand)
                .hover([&th](Style& s) { s.bg(funkgui::mix(th.ground, th.ink16, 0.6f)); })
                .onContextMenu(contextMenu(cx, { funkgui::MenuItem{ 1, "Rescan" }, funkgui::MenuItem{ 2, "Copy name" },
                                                 funkgui::MenuItem{ 0, {}, true, false, true },
                                                 funkgui::MenuItem{ 3, "Remove from cache" } },
                                           [this, i](int id) { onEntryMenu(i, id); }))
                .child(text(std::to_string(i + 1)).w(52).shrink0().font(0).textSize(11).textColor(th.ink32))
                .child(text(entries_[static_cast<size_t>(i)]).flex1().nowrap().ellipsis())
                .child(badge(kinds[i % 3]).cls("outline"));
        });
        list.h(252).rounded(6).border(1, th.ink16);
        return section("PLUG-IN CACHE", div()
            .child(div().flex().itemsCenter().gap(8)
                       .child(textInput(cx, "search", query_, [this](const std::string& s)
                                        { query_ = s; refilter(); note("filter \"" + s + "\": " + grouped(
                                              static_cast<int>(shown_.size())) + " rows"); },
                                        { .placeholder = "Filter 100,000 entries (try \"reverb 12\")",
                                          .label = "Filter" }).flex1())
                       .child(iconButton(refreshIcon_, "Rescan").tooltip("Rescan the plug-in folders")
                                  .onClick([this] { note("rescanned " + grouped(kEntries) + " entries"); })))
            .child(std::move(list))
            .child(text(grouped(static_cast<int>(shown_.size())) + " of " + grouped(kEntries) + " entries. The last build"
                        " made " + std::to_string(stats().nodes) + " elements in all: only the rows in view are built,"
                        " so the cost does not grow with the count. Right-click a row.")
                       .textSize(12).lineHeight(1.4f).textColor(th.ink52)));
    }

    Element developer(BuildContext& cx)
    {
        const bool on = m_.developer;
        return section("DEVELOPER", div()
            .child(toggle("Developer mode", on, [this](bool v) { m_.developer = v; note(v ? "developer on" : "developer off"); }))
            .child(field("Log level", select(cx, m_.logLevel, { "Errors", "Warnings", "Info", "Debug" },
                                             [this](int i) { m_.logLevel = i; note("log level changed"); })
                                          .disabled(!on), {}, on))
            .child(checkbox("Show GPU timings", m_.gpuTimings, [this](bool v) { m_.gpuTimings = v; note("timings"); })
                       .disabled(!on))
            .child(separator())
            .child(text("DANGER ZONE").textSize(11).bold().tracking(0.8f).textColor(theme().ink52))
            .child(div().flex().itemsCenter().gap(8)
                       .child(button("Clear cache").cls("danger sm").onClick([this] { note("cache cleared"); }))
                       .child(button("Reset all settings").cls("danger")
                                  .onClick([this] { confirm_ = Confirm::reset; }))));
    }

    // ---- About ----------------------------------------------------------------------------------------------------
    Element about()
    {
        const Theme& th = theme();
        Element status;
        if (check_ == Check::checking)
            status = std::move(div().gap(6).child(progressIndeterminate())
                                   .child(text("Looking for updates...").textColor(th.ink52)));
        else if (check_ == Check::downloading)
            status = std::move(div().gap(6).child(progress(checkT_ / 2.5f))
                                   .child(text("Downloading 2.4.2: " + std::to_string(static_cast<int>(checkT_ * 40.0f))
                                               + " %").textColor(th.ink52).tabular()));
        else
            status = text(check_ == Check::done ? "Version 2.4.2 is installed. Restart to finish."
                                                : "Last checked: never.").textColor(th.ink52);
        return div().maxW(560).gap(16)
            .child(div().flex().itemsCenter().gap(16)
                       .child(svg(appIcon_).size(56).textColor(th.accent))
                       .child(div().gap(6)
                                  .child(text("Night Drive").textSize(20).bold())
                                  .child(text("42 tracks, 3 buses, 1 hour 12 minutes").textColor(th.ink70))
                                  .child(div().flex().gap(6)
                                             .child(badge("2.4.1").cls("outline"))
                                             .child(badge("Beta").cls("accent"))
                                             .child(badge("2 warnings").cls("danger"))
                                             .child(badge("48 kHz")))))
            .child(separator())
            .child(button("Check for updates").cls("lg").selfStart()
                       .disabled(check_ == Check::checking || check_ == Check::downloading)
                       .onClick([this] { check_ = Check::checking; checkT_ = 0.0f; note("checking for updates"); }))
            .child(std::move(status));
    }

    // ---- Overlays: called in build() while they are open ------------------------------------------------------------
    Element sharePanel(BuildContext& cx)
    {
        return div().w(300).gap(8)
            .child(text("Share a read-only link").bold())
            .child(text("Anyone with the link can open a copy; nothing they do changes yours.")
                       .textSize(12).lineHeight(1.4f).textColor(theme().ink52))
            .child(div().flex().gap(6)
                       // A controlled field that refuses every edit: its callback stores nothing.
                       .child(textInput(cx, "link", kLink, [](const std::string&) {}, { .label = "Link" }).flex1())
                       .child(button("Copy").cls("primary").onClick([this]
                       {
                           if (host() != nullptr)
                               host()->copyText(kLink);
                           share_ = false;
                           note("link copied");
                       })));
    }

    void confirmDialog(BuildContext& cx)
    {
        const bool reset = confirm_ == Confirm::reset;
        dialog(cx, "confirm", reset ? "Reset all settings?" : "Discard changes?",
               text(reset ? "Every setting goes back to its default. The project's files are not touched."
                          : "The settings go back to what was last saved. This cannot be undone.")
                   .w(320).lineHeight(1.4f),
               div().flex().gap(8)
                   .child(button("Keep editing").onClick([this] { confirm_ = Confirm::none; }))
                   .child(button(reset ? "Reset" : "Discard").cls("danger").onClick([this, reset]
                   {
                       m_ = reset ? Settings{} : saved_;
                       confirm_ = Confirm::none;
                       note(reset ? "all settings reset" : "changes discarded");
                   })),
               [this] { confirm_ = Confirm::none; note("dialog closed (Escape or the scrim)"); });
    }

    // ---- The model, printed: what the callbacks stored -----------------------------------------------------------
    Element modelLines(const Theme& th) const
    {
        static const char* const indents[] = { "tabs", "2", "4" };
        char a[240], b[240];
        std::snprintf(a, sizeof a, "name=\"%s\" code=%s key=%zu chars description=%zu bytes reopen=%d autosave=%d "
                      "reports=%d indent=%s %s", m_.name.c_str(), m_.code.c_str(), m_.password.size(),
                      m_.description.size(), m_.reopen, m_.autosave, m_.reports, indents[m_.indent],
                      m_.endings == LineEnding::lf ? "LF" : "CRLF");
        std::snprintf(b, sizeof b, "rate=%s buffer=%s gain=%s pan=%s latency=%s monitor=%d input=%s developer=%d",
                      kRates[static_cast<size_t>(m_.rate)].c_str(), kBuffers[static_cast<size_t>(m_.buffer)].c_str(),
                      db(m_.gainDb).c_str(), pan(m_.pan).c_str(), ms(m_.latencyMs).c_str(), m_.monitor,
                      db(m_.inputDb).c_str(), m_.developer);
        auto line = [&](const char* s) { return text(s).font(0).textSize(11).nowrap().ellipsis().textColor(th.ink52); };
        return div().px(20).py(8).gap(2).bg(funkgui::mix(th.ground, th.ink16, 0.35f)).borderT(1, th.ink16)
            .child(line(a)).child(line(b));
    }

    void note(std::string what) { lastChange_ = "Last change: " + std::move(what); }

    void onEntryMenu(int i, int id)
    {
        const std::string& name = entries_[static_cast<size_t>(i)];
        if (id == 2 && host() != nullptr)
            host()->copyText(name);
        if (id == 3)
        {
            removed_.push_back(i);
            refilter();
        }
        note((id == 1 ? "rescanned " : id == 2 ? "copied " : "removed ") + name);
    }

    // The filter runs when the query changes (in its callback), never in build().
    void refilter()
    {
        const auto lower = [](std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        };
        const std::string q = lower(query_);
        shown_.clear();
        for (int i = 0; i < kEntries; ++i)
            if (std::find(removed_.begin(), removed_.end(), i) == removed_.end()
                && (q.empty() || lower(entries_[static_cast<size_t>(i)]).find(q) != std::string::npos))
                shown_.push_back(i);
    }

    static std::string entryName(int i)
    {
        static const char* const vendors[] = { "Aurora", "Basalt", "Cobalt", "Driftwood", "Ember", "Fjord", "Granite",
                                               "Harbor" };
        static const char* const kinds[] = { "Compressor", "Delay", "EQ", "Reverb", "Chorus", "Limiter", "Saturator",
                                             "Gate", "Phaser", "Synth", "Sampler" };
        return std::string(vendors[i % 8]) + " " + kinds[(i / 8) % 11] + " " + std::to_string(i / 88 + 1);
    }

    static std::string grouped(int n)
    {
        std::string s = std::to_string(n);
        for (int at = static_cast<int>(s.size()) - 3; at > 0; at -= 3)
            s.insert(static_cast<size_t>(at), ",");
        return s;
    }
    static std::string printed(const char* format, float v)
    {
        char b[32];
        std::snprintf(b, sizeof b, format, static_cast<double>(v));
        return b;
    }
    static std::string db(float v) { return printed("%+.1f dB", v); }
    static std::string ms(float v) { return printed("%.0f ms", v); }
    static std::string pan(float v)
    {
        return v > -0.005f && v < 0.005f ? "C" : printed(v < 0.0f ? "L %.0f" : "R %.0f", (v < 0.0f ? -v : v) * 100.0f);
    }

    // Icons made in code: SVG text, currentColor taking the element's text colour (each element its own tint).
    static constexpr const char* kApp =
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><rect x='1' y='1' width='22' height='22' rx='6' "
        "fill='currentColor'/><path d='M5 13 L8.5 8 L12 16 L15.5 9 L19 12' fill='none' stroke='#ffffff' "
        "stroke-width='2.2' stroke-linecap='round' stroke-linejoin='round'/></svg>";
    static constexpr const char* kShare =
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='M12 3 V15 M7 8 L12 3 L17 8 M5 13 V20 H19 "
        "V13' fill='none' stroke='currentColor' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'/></svg>";
    static constexpr const char* kHelp =
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><circle cx='12' cy='12' r='9' fill='none' "
        "stroke='currentColor' stroke-width='2'/><path d='M9.5 9.5 C9.5 6.5 14.5 6.5 14.5 9.5 C14.5 11.5 12 11.5 12 "
        "14' fill='none' stroke='currentColor' stroke-width='2' stroke-linecap='round'/><circle cx='12' cy='17.5' "
        "r='1.3' fill='currentColor'/></svg>";
    static constexpr const char* kRefresh =
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='M20 12 A8 8 0 1 1 17.7 6.3 M20 3 V8 H15' "
        "fill='none' stroke='currentColor' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'/></svg>";
    static constexpr const char* kLink = "https://example.com/p/night-drive";

    funkgui::media::SvgPicture appIcon_ = funkgui::media::SvgPicture::parse(kApp);
    funkgui::media::SvgPicture shareIcon_ = funkgui::media::SvgPicture::parse(kShare);
    funkgui::media::SvgPicture helpIcon_ = funkgui::media::SvgPicture::parse(kHelp);
    funkgui::media::SvgPicture refreshIcon_ = funkgui::media::SvgPicture::parse(kRefresh);

    enum class Confirm { none, discard, reset };
    enum class Check { idle, checking, downloading, done };

    std::filesystem::path interPath_;
    Settings m_, saved_;                                 // what the controls show, what was last saved
    int tab_ = 0;
    bool share_ = false;
    Confirm confirm_ = Confirm::none;
    Check check_ = Check::idle;
    float checkT_ = 0.0f;
    std::string lastChange_ = "Last change: none yet. Every control writes the struct printed above.";
    std::string query_;
    std::vector<std::string> entries_;
    std::vector<int> shown_, removed_;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the View headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: controls";
    // examples/CMakeLists.txt copies fonts/Inter/ beside the executable, in assets/controls/.
    auto view = std::make_unique<ControlsView>(examples::besideExecutable("assets/controls") / "Inter-Regular-Latin.ttf");
    if (app.open(std::move(view), window) == nullptr)
    {
        std::fprintf(stderr, "controls: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

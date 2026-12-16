// animation: motion in funkgui::ui. CSS-like transitions on state changes (cards that lift on hover: shadow, translate
// and colour), transitions set by style-sheet rules (three speeds, a delay, and a track to interrupt), a token-set swap
// that cross-fades the whole window, each Easing drawn as its curve beside a dot that moves along it, rows that appear
// and rows collapsed with a tween before the model drops them, a sidebar and an accordion whose sizes are tweened, a
// chip that springs back when dropped, paint-only animation in canvas() elements (a spinner, a chart), an animated GIF,
// and the frame clock made visible: what the View built and drew in the last second.
//
// Determinism: time comes from tick(dt) only (View::time() is the sum of the ticks' dt; no clock is read), so a
// headless test with a fixed dt sees the same values on every machine and a transition lands in an exact number of
// frames. Idle costs nothing: a View with nothing moving answers needsDraw() false and wantsFullRate() false, so a host
// draws nothing; "Pause the painted animations" below shows the readout fall to the one repaint a second it makes itself.
//
// What to look at:
// - Styled::transition(seconds, Easing, delay) on an element (liftCard) or a rule (fillSheet: "button", ".slow"),
//   with hover()/active()/checkedStyle() refinements or :hover rules saying where to go.
// - Element::appear(seconds, from, Easing): the enter transition of an element new in the tree. There is no exit
//   transition: rows() collapses a leaving row with cx.tween(), and update() drops it once it reached 0.
// - cx.tween(key, target, seconds, Easing) for layout (sizes animate only this way) and cx.spring(key, target,
//   stiffness, damping) for the chip.
// - Element::animate(period) with PaintInfo::time in canvas() callbacks; ui::easeValue(Easing, t).
// - StyleSheet::setTokens(): the colours swap and every element with a transition cross-fades.
// - View::stats() and View::wantsFullRate(), read by the readout.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/media/Picture.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/ui/Ui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class AnimationView final : public View
{
public:
    // `gif`: an animated GIF (examples/images/assets/spinner.gif); `inter`: Inter-Regular-Latin.ttf. Either may be
    // missing: no GIF is drawn, and the bundled face is used.
    AnimationView(const std::filesystem::path& gif, std::filesystem::path inter)
        : View(ViewOptions{ 1080, 760, 560, 440, true, 1.0f }), interPath_(std::move(inter)),
          gif_(funkgui::media::AnimatedPicture::fromFile(gif.string().c_str()))
    {
        fillSheet(styleSheet());
    }

    void onAttach() override
    {
        face_ = funkgui::fonts::find("Inter");
        if (face_ == 0)
            face_ = funkgui::fonts::loadFile(interPath_.string().c_str(), "Inter");
        if (face_ != 0)
            styleSheet().set("font", static_cast<float>(face_));
    }

    // Each tick: the readout's numbers once a second, and the rows whose collapse finished leave the model.
    void update(float) override
    {
        if (time() >= nextSample_)
        {
            const ViewStats& s = stats();
            perSecond_ = { s.builds - last_.builds, s.restyles - last_.restyles, s.layouts - last_.layouts,
                           s.draws - last_.draws, 0 };
            last_ = s;
            nextSample_ = std::floor(time()) + 1.0;
        }
        const auto gone = std::remove_if(rows_.begin(), rows_.end(), [](const Row& r) { return r.collapsed; });
        if (gone != rows_.end())
        {
            rows_.erase(gone, rows_.end());
            invalidate();
        }
    }

    Element build(BuildContext& cx) override
    {
        auto palettes = div().flex().gap(4);
        const char* names[] = { "Window theme", "Dusk", "Dawn" };
        for (int i = 0; i < 3; ++i)
            palettes.child(button(names[i]).cls(palette_ == i ? "sm primary" : "sm ghost")
                               .onClick([this, i] { choosePalette(i); }));
        return div().cls("page").sizeFull().overflowYScroll().p(20).gap(16)
            .child(div().flex().itemsCenter().gap(12).flexWrap()
                       .child(text("Motion").textSize(22).bold())
                       .child(text("hover, press, drag; swap the palette to cross-fade everything").textColor(tk("ink52")))
                       .child(spacer()).child(std::move(palettes)))
            .child(div().flex().flexWrap().gap(16)            // stretched: the cards of a line share its height
                       .child(card("HOVER, PRESS, SELECT: INLINE TRANSITIONS", lifting()))
                       .child(card("STYLE-SHEET TRANSITIONS AND INTERRUPTION", sheetDriven()))
                       .child(card("EASING CURVES", easings()))
                       .child(card("PAINTED EVERY FRAME: animate() AND PaintInfo::time", painted()))
                       .child(card("THE FRAME CLOCK", clock()))
                       .child(card("A SPRING: DRAG THE CHIP AND LET GO", springChip(cx)))
                       .child(card("ENTER, AND A COLLAPSE BEFORE REMOVAL", rows(cx)))
                       .child(card("LAYOUT, TWEENED: A SIDEBAR AND AN ACCORDION", layoutTweens(cx))));
    }

private:
    struct Row { int id; bool leaving = false, collapsed = false; };

    Col tk(const char* name) const { return tokens().color(name); }   // a colour of the merged token set
    // The colours a canvas() callback paints with, taken at build time (a paint only reads what it was given).
    struct Inks { Col ink16, ink32, ink52, ink70, ink100, accent; };
    Inks inks() const { return { tk("ink16"), tk("ink32"), tk("ink52"), tk("ink70"), tk("ink100"), tk("accent") }; }
    Col surface() const { return funkgui::mix(tk("ground"), tk("ink100"), 0.06f); }

    Element card(const char* title, Element body)
    {
        return div().cls("card").grow().basis(330).minW(300).p(16).gap(12).rounded(10)
            .child(text(title).textSize(10).bold().tracking(0.8f).textColor(tk("ink52")))
            .child(std::move(body.gap(10)));
    }

    // ---- 1. Inline transitions: the refinements say where to go, transition() how ------------------------------
    Element lifting()
    {
        const char* titles[] = { "Hover me", "Press me", "Select me" };
        const char* bodies[] = { "Shadow, lift, border.", "Sinks while held.", "Click: :checked." };
        auto row = div().flex().gap(10);
        for (int i = 0; i < 3; ++i)
            row.child(div().flex1().p(12).gap(4).rounded(8).focusable().cursor(funkgui::Cursor::pointingHand)
                          .bg(surface()).border(1, tk("ink16")).shadow(0, 1, 2, rgba(0, 0, 0, 0.15f))
                          .transition(0.22f, Easing::easeOut)
                          .hover([this](Style& s)
                                 { s.translateY(-6).shadow(0, 14, 24, rgba(0, 0, 0, 0.35f)).borderColor(tk("accent")); })
                          .active([](Style& s) { s.translateY(-1).shadow(0, 2, 6, rgba(0, 0, 0, 0.3f)); })
                          .checked(picked_ == i)
                          .checkedStyle([this](Style& s)
                                        { s.bg(funkgui::mix(surface(), tk("accent"), 0.22f)).borderColor(tk("accent")); })
                          .onClick([this, i] { picked_ = picked_ == i ? -1 : i; })
                          .child(text(titles[i]).bold())
                          .child(text(bodies[i]).textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
        return std::move(div().child(std::move(row))
            .child(text("Each card names transition(0.22 s, easeOut) inline; hover(), active() and checkedStyle() say "
                        "where to go, and the move back uses the same transition. Tab to them: the focus ring is "
                        "animated too.").textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
    }

    // ---- 2. Transitions from the sheet (fillSheet) and an interruptible one ---------------------------------------
    Element sheetDriven()
    {
        return std::move(div()
            .child(div().flex().flexWrap().gap(8)
                       .child(button("0.25 s ease-out"))
                       .child(button("0.9 s ease-in-out").cls("slow"))
                       .child(button("0.25 s after 0.3 s").cls("delayed")))
            .child(text("Hover the buttons: one rule, `button`, times them all; .slow and .delayed refine it.")
                       .textSize(11).textColor(tk("ink52")))
            .child(div().cls("track").child(div().cls("knob")))
            .child(text("Sweep the pointer over the track and off it before the knob arrives: an interrupted "
                        "transition turns back from where it is, never from its end.")
                       .textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
    }

    // ---- 3. The easing curves, each with a dot moving along it ---------------------------------------------------
    Element easings()
    {
        const std::pair<Easing, const char*> all[] = { { Easing::linear, "linear" }, { Easing::ease, "ease" },
                                                       { Easing::easeIn, "easeIn" }, { Easing::easeOut, "easeOut" },
                                                       { Easing::easeInOut, "easeInOut" } };
        auto list = div().gap(6);
        for (const auto& [easing, name] : all)
            list.child(div().flex().itemsCenter().gap(10)
                           .child(text(name).w(72).font(0).textSize(11).textColor(tk("ink70")))
                           .child(canvas([this, e = easing, k = inks()](Canvas& c, const Rect& r, const PaintInfo& pi)
                                         { paintEasing(c, r, pi, e, k); })
                                      .h(36).flex1().when(!paused_, [](Element& el) { el.animate(); })));
        return list;
    }

    void paintEasing(Canvas& c, const Rect& r, const PaintInfo& pi, Easing e, const Inks& k) const
    {
        // 3 s a cycle: a rest at the start, 1.6 s moving, a rest at the end.
        const double cycle = std::fmod(pi.time, 3.0);
        const float t = paused_ ? 1.0f : std::clamp(static_cast<float>((cycle - 0.8) / 1.6), 0.0f, 1.0f);
        const float v = easeValue(e, t);
        const float gx = r.x, gw = 44.0f, gy = r.y + 2.0f, gh = r.h - 4.0f;
        const Col ink = k.ink32, accent = k.accent;
        float xs[33], ys[33];
        for (int i = 0; i <= 32; ++i)
        {
            const float u = static_cast<float>(i) / 32.0f;
            xs[i] = gx + u * gw;
            ys[i] = gy + gh - easeValue(e, u) * gh;
        }
        c.rrect(gx - 3.0f, gy - 2.0f, gw + 6.0f, gh + 4.0f, 4.0f, k.ink16);
        c.polyline(xs, ys, 33, 1.5f, ink);
        c.disc(gx + t * gw, gy + gh - v * gh, 3.0f, accent);
        const float tx = gx + gw + 16.0f, tw = std::max(0.0f, r.right() - tx - 8.0f), cy = r.y + r.h * 0.5f;
        c.rrect(tx, cy - 1.5f, tw + 8.0f, 3.0f, 1.5f, k.ink16);
        c.disc(tx + 4.0f + v * tw, cy, 7.0f, accent);
    }

    // ---- 4. Enter transitions, and the collapse that stands in for an exit transition ---------------------------
    Element rows(BuildContext& cx)
    {
        auto list = div().gap(0);
        for (Row& r : rows_)
        {
            // The row's height is a tween: 34 while it stays, 0 once it is leaving. When it reaches 0 the row is
            // marked, and update() drops it from the model at the next tick (a build only reads the model).
            const float h = cx.tween("row/" + std::to_string(r.id), r.leaving ? 0.0f : 34.0f, 0.22f, Easing::easeIn);
            if (r.leaving && h == 0.0f)
            {
                r.collapsed = true;
                cx.requestFrame();
            }
            list.child(div().key(r.id).h(h).overflowHidden().opacity(h / 34.0f)
                           .appear(0.35f, [](Style& s) { s.opacity(0.0f).translateX(-24.0f); }, Easing::easeOut)
                           .child(div().flex().itemsCenter().gap(10).h(34).px(10).borderB(1, tk("ink16"))
                                      .child(div().size(8).roundedFull().bg(tk("accent")))
                                      .child(text("Item " + std::to_string(r.id)).flex1())
                                      .child(button("Remove").cls("ghost sm").disabled(r.leaving)
                                                 .onClick([&r] { r.leaving = true; }))));
        }
        return std::move(div()
            .child(div().flex().gap(8).itemsCenter()
                       .child(button("Add a row").cls("primary sm").onClick([this] { rows_.push_back({ nextId_++ }); }))
                       .child(text(std::to_string(rows_.size()) + " rows in the model").textSize(11)
                                  .textColor(tk("ink52"))))
            .child(std::move(list.minH(34 * 3)))
            .child(text("Added rows slide in with appear(). Removed ones would vanish at the rebuild: these collapse "
                        "with a tween first, and the model drops them when it lands.")
                       .textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
    }

    // ---- 5. Sizes animate through tweens: layout runs each frame while they move -----------------------------------
    Element layoutTweens(BuildContext& cx)
    {
        const float w = cx.tween("sidebar", sidebarOpen_ ? 156.0f : 44.0f, 0.3f);
        auto nav = div().w(w).shrink0().p(6).gap(4).overflowHidden().bg(tk("ink16"));
        nav.child(button(sidebarOpen_ ? "<" : ">").cls("ghost sm icon").onClick([this] { sidebarOpen_ = !sidebarOpen_; }));
        for (const char* item : { "Library", "Mixer", "Export" })
            nav.child(div().flex().itemsCenter().gap(10).h(24).px(7)
                          .child(div().size(10).shrink0().rounded(3).bg(tk("accent")))
                          .childIf(w > 110.0f, text(item).nowrap()));
        auto accordion = div().gap(2);
        const char* heads[] = { "What is tweened", "Why not transition()", "Interruptions" };
        const char* bodies[] = { "A number: the sidebar's width, each panel's height. Layout runs while it moves.",
                                 "Transitions animate paint only; a size switches at once unless it is a tween.",
                                 "A new target starts from the value shown, as transitions do." };
        for (int i = 0; i < 3; ++i)
        {
            const float h = cx.tween("acc/" + std::to_string(i), open_ == i ? 52.0f : 0.0f, 0.25f);
            accordion.child(div().flex().itemsCenter().px(10).h(28).rounded(6).bg(tk("ink16")).focusable()
                                .cursor(funkgui::Cursor::pointingHand).onClick([this, i] { open_ = open_ == i ? -1 : i; })
                                .child(text(heads[i]).flex1()).child(text(open_ == i ? "-" : "+").textColor(tk("ink52"))))
                .child(div().h(h).overflowHidden().px(10)
                           .child(text(bodies[i]).pt(6).textSize(11).lineHeight(1.35f).textColor(tk("ink70"))));
        }
        return std::move(div()
            .child(div().flex().h(132).rounded(8).overflowHidden().border(1, tk("ink16"))
                       .child(std::move(nav))
                       .child(div().flex1().p(10).child(text("The content reflows as the sidebar's width moves: "
                                                             "cx.tween(\"sidebar\", open ? 156 : 44, 0.3 s).")
                                                            .textSize(11).lineHeight(1.35f).textColor(tk("ink70")))))
            .child(std::move(accordion)));
    }

    // ---- 6. A spring: the chip follows the drag stiffly, and springs home loosely when dropped -------------------
    Element springChip(BuildContext& cx)
    {
        const bool held = dragging_;
        const float x = cx.spring("chip/x", target_.x, held ? 900.0f : 120.0f, held ? 60.0f : 9.0f);
        const float y = cx.spring("chip/y", target_.y, held ? 900.0f : 120.0f, held ? 60.0f : 9.0f);
        shown_ = { x, y };
        char at[64];
        std::snprintf(at, sizeof at, "offset %+.1f, %+.1f", static_cast<double>(x), static_cast<double>(y));
        return std::move(div()
            .child(div().relative().h(120).rounded(8).bg(tk("ink16")).flex().itemsCenter().justifyCenter()
                       .child(div().px(14).py(8).roundedFull().bg(tk("accent")).textColor(tk("ground")).bold()
                                  .cursor(funkgui::Cursor::resizeAll).translate(x, y)
                                  .shadow(0, held ? 10.0f : 3.0f, held ? 20.0f : 6.0f, rgba(0, 0, 0, 0.35f))
                                  .onDragStart([this] { dragging_ = true; from_ = shown_; })
                                  .onDrag([this](const DragEvent& e) { target_ = { from_.x + e.delta.x, from_.y + e.delta.y }; })
                                  .onDragEnd([this] { dragging_ = false; target_ = {}; })
                                  .child(text("drag me"))))
            .child(text(at).font(0).textSize(11).textColor(tk("ink52"))));
    }

    // ---- 7. Paint-only animation: the element repaints every tick, nothing is rebuilt ------------------------------
    Element painted()
    {
        const Inks k = inks();
        auto spinner = canvas([k](Canvas& c, const Rect& r, const PaintInfo& pi)
        {
            const float a = static_cast<float>(std::fmod(pi.time * 4.0, 6.283185307179586));
            const funkgui::Point centre{ r.x + r.w * 0.5f, r.y + r.h * 0.5f };
            c.arc(centre, 14.0f, 0.0f, 6.2831853f, 3.0f, k.ink16);
            c.arc(centre, 14.0f, a, a + 1.9f, 3.0f, k.accent);
        }).size(40);
        auto chart = canvas([k](Canvas& c, const Rect& r, const PaintInfo& pi)
        {
            for (int i = 0; i < 16; ++i)
            {
                const float phase = static_cast<float>(pi.time) * 2.0f + static_cast<float>(i) * 0.55f;
                const float v = 0.5f + 0.42f * std::sin(phase) * std::cos(phase * 0.37f);
                const float bw = r.w / 16.0f, bh = std::max(2.0f, v * r.h);
                c.rrect(r.x + static_cast<float>(i) * bw + 1.0f, r.bottom() - bh, bw - 2.0f, bh, 2.0f,
                        i % 4 == 0 ? k.accent : k.ink32);
            }
        }).h(56).flex1();
        if (!paused_)
        {
            spinner.animate();
            chart.animate();
        }
        auto row = div().flex().itemsCenter().gap(16).child(std::move(spinner)).child(std::move(chart));
        if (gif_ && !paused_)
            row.child(image(gif_).size(40));
        return std::move(div().child(std::move(row))
            .child(paused_ ? progress(0.6f) : progressIndeterminate())
            .child(text("canvas() callbacks read PaintInfo::time; animate() repaints them each tick without a build.")
                       .textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
    }

    // ---- 8. The frame clock: what the View did in the last second ----------------------------------------------
    Element clock()
    {
        // The readout repaints once a second (animate(1.0): a period, not full rate) and reads the numbers update()
        // sampled; a build would count itself, a paint does not.
        auto readout = canvas([this, k = inks()](Canvas& c, const Rect& r, const PaintInfo& pi)
        {
            funkgui::TextStyle ts = pi.style->textStyle();
            const char* labels[] = { "frames drawn", "builds", "restyles", "layouts" };
            const uint64_t values[] = { perSecond_.draws, perSecond_.builds, perSecond_.restyles, perSecond_.layouts };
            for (int i = 0; i < 4; ++i)
            {
                const float y = r.y + static_cast<float>(i) * 20.0f;
                c.text(labels[i], r.x, y, ts, k.ink70);
                c.text(std::to_string(values[i]).c_str(), r.x + 170.0f, y, ts, k.ink100, funkgui::Align::right);
            }
            c.text(wantsFullRate() ? "full rate: yes, something moves" : "full rate: no, the window is idle", r.x,
                   r.y + 84.0f, ts, wantsFullRate() ? k.accent : k.ink52);
        }).h(104).font(0).textSize(12).animate(1.0f);
        return std::move(div()
            .child(text("In the last second of View::time():").textSize(11).textColor(tk("ink52")))
            .child(std::move(readout))
            .child(toggle("Pause the painted animations", paused_, [this](bool on) { paused_ = on; }))
            .child(text("Paused and with the pointer still, nothing is built or restyled and one frame a second is "
                        "drawn: this readout's own.").textSize(11).lineHeight(1.35f).textColor(tk("ink52"))));
    }

    // ---- The sheet: transitions by rule, and the colour rules the palette swap cross-fades -------------------------
    static void fillSheet(StyleSheet& s)
    {
        using T = const Tokens&;
        s.rule(".page", [](Style& st, T t) { st.bg(t.color("ground")).textColor(t.color("ink100")); });
        s.rule(".card", [](Style& st, T t)
               { st.bg(funkgui::mix(t.color("ground"), t.color("ink16"), 0.45f)).border(1, t.color("ink16")); });
        s.rule(".page, .card").transition(0.5f, Easing::easeInOut);   // a token swap cross-fades them
        s.rule("button").transition(0.25f, Easing::easeOut);           // every button of this View
        s.rule("button:hover").translateY(-2);
        s.rule("button.slow").transition(0.9f, Easing::easeInOut);
        s.rule("button.delayed").transition(0.25f, Easing::ease, 0.3f);
        s.rule(".track", [](Style& st, T t) { st.w(260).h(28).p(4).roundedFull().bg(t.color("ink16")); });
        s.rule(".knob", [](Style& st, T t)
               { st.size(20).roundedFull().bg(t.color("ink52")).transition(1.2f, Easing::linear); });
        s.rule(".track:hover .knob", [](Style& st, T t) { st.translateX(232).bg(t.color("accent")); });
    }

    void choosePalette(int i)
    {
        palette_ = i;
        Tokens t;                                        // no colours: the window's theme shows through
        if (face_ != 0)
            t.set("font", static_cast<float>(face_));    // the face is a token too: setTokens replaces every one
        if (i == 1)
            t.set("ground", rgb(0x1b1530)).set("ink100", rgb(0xf1e9ff)).set("ink70", rgb(0xc2b5e0))
             .set("ink52", rgb(0x9a8cc0)).set("ink32", rgb(0x6a5d90)).set("ink16", rgb(0x3a3058))
             .set("accent", rgb(0xf472b6)).set("accentDim", rgb(0x7a2c58)).set("focus", rgb(0xf472b6));
        else if (i == 2)
            t.set("ground", rgb(0xfdf6ec)).set("ink100", rgb(0x3b2a1a)).set("ink70", rgb(0x6b5440))
             .set("ink52", rgb(0x8f7a64)).set("ink32", rgb(0xbfa98f)).set("ink16", rgb(0xeadcc8))
             .set("accent", rgb(0xd97706)).set("accentDim", rgb(0xf3c98b)).set("focus", rgb(0xd97706));
        styleSheet().setTokens(std::move(t));
    }

    std::filesystem::path interPath_;
    funkgui::media::AnimatedPicture gif_;
    uint16_t face_ = 0;
    int palette_ = 0, picked_ = 2, open_ = 0, nextId_ = 4;
    bool sidebarOpen_ = true, paused_ = false, dragging_ = false;
    std::vector<Row> rows_ = { { 1 }, { 2 }, { 3 } };
    funkgui::Point target_{}, from_{}, shown_{};
    ViewStats last_{}, perSecond_{};
    double nextSample_ = 1.0;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the View headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: animation";
    // examples/CMakeLists.txt copies examples/images/assets/ and Inter beside the executable, in assets/animation/.
    const std::filesystem::path assets = examples::besideExecutable("assets/animation");
    if (app.open(std::make_unique<AnimationView>(assets / "spinner.gif", assets / "Inter-Regular-Latin.ttf"), window)
        == nullptr)
    {
        std::fprintf(stderr, "animation: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

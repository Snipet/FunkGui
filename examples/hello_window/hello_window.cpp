// hello_window: the smallest complete FunkGui application. One Panel in one window: a title, a button that counts
// its clicks, a cell that switches the theme, and the window's size, all drawn with a handful of Canvas calls.
//
// What to look at:
// - funkgui::Panel, the unit of UI. The host calls attach() once, then, every frame, tick(dt) (move what animates,
//   by dt seconds), needsDraw() and draw(Canvas&, Theme&) (record what the frame shows). Input arrives as plain structs
//   (pointerMove, pointerDown, key, ...) in the Panel's own logical px, whatever the display's scale.
// - Canvas::rrect, Canvas::text, Canvas::capCentreTop: rounded rectangles and text, the two calls most UIs are made of.
// - The Theme passed to draw(): every colour comes from it (ground, ink100 ... ink16, accent), so the whole window
//   follows the theme preference with no code of its own. UiPreferences::setTheme changes that preference.
// - resizable() and resize(w, h): the window can be resized, and the Panel lays itself out again from width() and
//   height().
// - ease::hover: the button's hover fades in over 90 ms and out over 160 ms, driven only by tick(dt), so it is the
//   same on every machine (and in a test, frame for frame).
// - funkgui::desktop::App, at the bottom: App::open shows the Panel in a window, App::run is the loop.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Ease.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/prefs/UiPreferences.h>

#include <cstdio>
#include <vector>

class HelloPanel final : public funkgui::Panel
{
public:
    // ---- Size: any size from 360 x 240 up --------------------------------------------------------------------------
    int  width() const override { return w_; }
    int  height() const override { return h_; }
    bool resizable() const override { return true; }
    int  minWidth() const override { return 360; }
    int  minHeight() const override { return 240; }
    void resize(int w, int h) override
    {
        w_ = w;
        h_ = h;
        changed_ = true;
    }

    void attach(funkgui::HostServices& host) override { host_ = &host; }

    // ---- Time: only from tick(dt) ----------------------------------------------------------------------------------
    void tick(float dt) override
    {
        const float before = hover_;
        hover_ = funkgui::ease::hover(hover_, overButton_, dt);
        changed_ = changed_ || hover_ != before;
    }
    bool wantsFullRate() const override { return hover_ != (overButton_ ? 1.0f : 0.0f); }   // while the fade moves
    bool needsDraw() const override { return changed_ || wantsFullRate(); }

    // ---- Drawing ---------------------------------------------------------------------------------------------------
    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        namespace type = funkgui::type;
        const float w = static_cast<float>(w_), h = static_cast<float>(h_);

        c.text("Hello, FunkGui", 24.0f, 24.0f, type::kValueS, th.ink100);
        c.text("A PANEL IN A WINDOW OF ITS OWN", 24.0f, 50.0f, type::kCaption, th.ink52);
        c.hairlineH(24.0f, 72.0f, w - 48.0f, th.ink16);

        // A card in the middle, with the button and its count.
        const funkgui::Rect card{ 24.0f, 92.0f, w - 48.0f, h - 92.0f - 64.0f };
        c.rrect(card.x, card.y, card.w, card.h, 10.0f, funkgui::mix(th.ground, th.ink16, 0.5f), 1.0f, th.ink16);

        const funkgui::Rect b = button();
        const funkgui::Col fill = funkgui::mix(th.ink16, th.accent, hover_);
        const funkgui::Col ink = funkgui::mix(th.ink100, th.ground, hover_);
        c.rrect(b.x, b.y, b.w, b.h, b.h * 0.5f, fill);               // a radius of half the height: a pill
        c.text("CLICK ME", b.centreX(), c.capCentreTop(b.centreY(), type::kLatch), type::kLatch, ink,
               funkgui::Align::centre);

        char line[64];
        std::snprintf(line, sizeof line, clicks_ == 1 ? "CLICKED %d TIME" : "CLICKED %d TIMES", clicks_);
        c.text(line, card.centreX(), b.bottom() + 16.0f, type::kLabel, clicks_ > 0 ? th.ink70 : th.ink32,
               funkgui::Align::centre);

        // The theme cell at the bottom left, the window's size at the bottom right.
        const funkgui::Rect t = themeCell();
        const int theme = host_ != nullptr ? host_->themeIndex() : 0;
        c.rrect(t.x, t.y, t.w, t.h, 4.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink32);
        char label[48];
        std::snprintf(label, sizeof label, "THEME: %s", funkgui::Theme::name(theme));
        c.text(label, t.centreX(), c.capCentreTop(t.centreY(), type::kCaption), type::kCaption, th.ink70,
               funkgui::Align::centre);
        std::snprintf(line, sizeof line, "%d x %d", w_, h_);
        c.text(line, w - 24.0f, c.capCentreTop(t.centreY(), type::kCaption), type::kCaption, th.ink32,
               funkgui::Align::right);

        changed_ = false;
    }

    // ---- Input -----------------------------------------------------------------------------------------------------
    void pointerMove(const funkgui::PointerEvent& e) override
    {
        overButton_ = button().contains({ e.x, e.y });
        overTheme_ = themeCell().contains({ e.x, e.y });
    }
    void pointerExit() override { overButton_ = overTheme_ = false; }
    void pointerDown(const funkgui::PointerEvent& e) override
    {
        if (button().contains({ e.x, e.y }))
            ++clicks_;
        else if (themeCell().contains({ e.x, e.y }))
        {
            auto& prefs = funkgui::UiPreferences::get();             // the machine-wide preference every window follows
            prefs.setTheme((prefs.theme() + 1) % funkgui::Theme::kCount);
        }
        changed_ = true;
    }
    bool key(const funkgui::KeyEvent& e) override
    {
        if (e.key != funkgui::Key::space && e.key != funkgui::Key::enter)
            return false;                                            // not ours: the host may use it
        ++clicks_;
        changed_ = true;
        return true;
    }
    funkgui::Cursor cursor() const override
    {
        return overButton_ || overTheme_ ? funkgui::Cursor::pointingHand : funkgui::Cursor::normal;
    }

    // ---- Accessibility and gestures: this Panel offers none ---------------------------------------------------------
    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    // The layout is a function of the size, so a resize needs nothing but these.
    funkgui::Rect button() const
    {
        const float cy = 92.0f + (static_cast<float>(h_) - 92.0f - 64.0f) * 0.5f;
        return { static_cast<float>(w_) * 0.5f - 70.0f, cy - 30.0f, 140.0f, 40.0f };
    }
    funkgui::Rect themeCell() const { return { 24.0f, static_cast<float>(h_) - 44.0f, 150.0f, 24.0f }; }

    funkgui::HostServices* host_ = nullptr;
    int   w_ = 520, h_ = 340;
    int   clicks_ = 0;
    float hover_ = 0.0f;                                             // 0..1, eased in tick()
    bool  overButton_ = false, overTheme_ = false;
    bool  changed_ = true;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    HelloPanel panel;
    funkgui::desktop::WindowOptions window;                          // a title, and a first size: it is resizable
    window.title = "Hello, FunkGui";
    window.width = 520;
    window.height = 340;
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "hello_window: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();                                                // until the window closes
}
#endif

// gradients: gradient fills and box shadows. Every kind of gradient (linear at several angles, radial, conic,
// diamond), stops (hard stops, translucent ones), the three spreads (pad, repeat, reflect), rounded and clipped fills,
// two that move, and cards lifted off the ground by shadows.
//
// What to look at:
// - funkgui::Gradient (canvas/Gradient.h): plain data. Gradient::linear(angle, from, to) or with a list of stops,
//   Gradient::radial, ::conic and ::diamond; .withSpread(Gradient::Spread::repeat). Its geometry is relative to the
//   rectangle it fills, as CSS's is, so one Gradient fills a box of any size. Angles are CSS's: 0 points up, 90 right.
// - Canvas::gradient(rect, gradient, radius [, opacity]) fills a rounded rectangle (or one radius per corner).
// - Canvas::shadow(box, radius, dx, dy, blur, spread, colour): CSS's box-shadow. It lies under the box too, so draw
//   the box over it.
// - Canvas::ClipScope: a gradient is clipped like any other draw.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/Panel.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

class GradientsPanel final : public funkgui::Panel
{
public:
    void attach(funkgui::HostServices&) override {}
    int  width() const override { return 776; }
    int  height() const override { return 648; }
    void tick(float dt) override { seconds_ += dt; }
    bool wantsFullRate() const override { return true; }              // two of the swatches move

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        using G = funkgui::Gradient;
        using funkgui::Col;
        const Col sky{ 0x38, 0xBD, 0xF8 }, violet{ 0x8B, 0x5C, 0xF6 }, pink{ 0xEC, 0x48, 0x99 },
                  amber{ 0xF5, 0x9E, 0x0B }, green{ 0x10, 0xB9, 0x81 }, red{ 0xEF, 0x44, 0x44 },
                  white{ 0xF8, 0xF8, 0xF4 }, blue{ 0x25, 0x63, 0xEB }, ink{ 0x1E, 0x29, 0x3B };

        c.text("GRADIENTS AND SHADOWS", 16.0f, 18.0f, funkgui::type::kWordmark, th.ink100);

        // ---- Linear: the angle is CSS's (0 up, 90 right, 180 down) -----------------------------------------------
        row(c, th, 0, "LINEAR");
        const float angles[5] = { 0.0f, 45.0f, 90.0f, 135.0f, 180.0f };
        const char* angleNames[5] = { "0\xC2\xB0", "45\xC2\xB0", "90\xC2\xB0", "135\xC2\xB0", "180\xC2\xB0" };
        for (int i = 0; i < 5; ++i)
            swatch(c, th, 0, i, G::linear(angles[i], sky, violet), angleNames[i]);

        // ---- Radial, conic, diamond ----------------------------------------------------------------------------
        row(c, th, 1, "RADIAL, CONIC, DIAMOND");
        swatch(c, th, 1, 0, G::radial(amber, red), "RADIAL");
        swatch(c, th, 1, 1, G::radial({ { 0.0f, white }, { 0.6f, sky }, { 1.0f, blue } }, 0.3f, 0.3f, 0.9f, 0.9f),
               "OFF CENTRE");
        swatch(c, th, 1, 2, G::conic(0.0f, { { 0.0f, red }, { 0.17f, amber }, { 0.33f, green }, { 0.5f, sky },
                                             { 0.67f, blue }, { 0.83f, pink }, { 1.0f, red } }), "CONIC");
        swatch(c, th, 1, 3, G::conic(0.0f, { { 0.0f, sky }, { 0.45f, sky }, { 0.45f, amber }, { 0.75f, amber },
                                             { 0.75f, pink }, { 1.0f, pink } }), "CONIC, HARD STOPS");
        swatch(c, th, 1, 4, G::diamond({ { 0.0f, white }, { 0.5f, green }, { 1.0f, ink } }), "DIAMOND");

        // ---- Stops and spread ----------------------------------------------------------------------------------
        row(c, th, 2, "STOPS AND SPREAD");
        swatch(c, th, 2, 0, G::linear(90.0f, { { 0.0f, blue }, { 0.333f, blue }, { 0.333f, white }, { 0.667f, white },
                                               { 0.667f, red }, { 1.0f, red } }), "HARD STOPS");
        stripes(c, th, cell(2, 1));                                     // a translucent stop shows what is under it
        swatch(c, th, 2, 1, G::linear(90.0f, violet, violet.withAlpha(0.0f)), "TRANSLUCENT");
        swatch(c, th, 2, 2, G::linear(45.0f, { { 0.0f, amber }, { 0.07f, amber }, { 0.08f, ink }, { 0.15f, ink },
                                               { 0.16f, amber } }).withSpread(G::Spread::repeat), "REPEAT");
        swatch(c, th, 2, 3, G::radial({ { 0.0f, sky }, { 0.25f, violet } }).withSpread(G::Spread::reflect),
               "REFLECT");
        swatch(c, th, 2, 4, G::radial({ { 0.0f, sky }, { 0.25f, violet } }), "PAD");

        // ---- Rounded, clipped, moving --------------------------------------------------------------------------
        row(c, th, 3, "ROUNDED, CLIPPED, MOVING");
        const funkgui::Rect r0 = cell(3, 0);
        c.gradient(r0, G::linear(135.0f, pink, amber), 32.0f, 4.0f, 32.0f, 4.0f);   // a radius per corner
        label(c, th, r0, "RADIUS PER CORNER");
        const funkgui::Rect r1 = cell(3, 1);
        c.gradient(r1, G::linear(90.0f, green, sky), r1.h * 0.5f);               // a pill
        label(c, th, r1, "PILL");
        const funkgui::Rect r2 = cell(3, 2);
        {
            funkgui::Canvas::ClipScope clip(c, { r2.x, r2.y, r2.w, r2.h * 0.5f });   // only the top half is drawn
            c.gradient(r2, G::radial(white, violet), 12.0f);
        }
        c.rrect(r2.x, r2.y, r2.w, r2.h, 12.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink16);
        label(c, th, r2, "CLIPPED TO HALF");
        const float turn = seconds_ * 90.0f;                                     // degrees: a quarter turn a second
        swatch(c, th, 3, 3, G::conic(turn, { { 0.0f, sky.withAlpha(0.0f) }, { 1.0f, sky } }), "CONIC, TURNING");
        swatch(c, th, 3, 4, G::linear(turn, amber, violet), "LINEAR, TURNING");

        // ---- Shadows: offset, blur, spread ---------------------------------------------------------------------
        row(c, th, 4, "BOX SHADOWS: DX DY BLUR SPREAD");
        const bool dark = th.ground.r < 128;
        const Col shade{ 0, 0, 0, static_cast<uint8_t>(dark ? 210 : 80) };
        const Col card = dark ? funkgui::mix(th.ground, th.ink16, 0.9f) : Col{ 0xFF, 0xFF, 0xFF };
        struct Lift { float dx, dy, blur, spread; const char* name; };
        const float bob = 0.5f + 0.5f * std::sin(seconds_ * 2.0f);               // 0..1, the fifth card floats
        const Lift lifts[5] = { { 0.0f, 1.0f, 3.0f, 0.0f, "0 1 3" },
                                { 0.0f, 6.0f, 16.0f, 0.0f, "0 6 16" },
                                { 0.0f, 16.0f, 32.0f, -6.0f, "0 16 32 -6" },
                                { 8.0f, 8.0f, 0.0f, 0.0f, "8 8 0 (CRISP)" },
                                { 0.0f, 4.0f + 12.0f * bob, 8.0f + 24.0f * bob, 0.0f, "FLOATING" } };
        for (int i = 0; i < 5; ++i)
        {
            funkgui::Rect r = cell(4, i).reduced(8.0f);
            r.y -= 6.0f * (i == 4 ? bob : 0.0f);
            const Lift& l = lifts[i];
            c.shadow(r, 10.0f, l.dx, l.dy, l.blur, l.spread, shade);             // first the shadow,
            c.rrect(r.x, r.y, r.w, r.h, 10.0f, card);                            // then the card over it
            c.text(l.name, r.centreX(), c.capCentreTop(r.centreY(), funkgui::type::kMicro), funkgui::type::kMicro,
                   dark ? th.ink70 : Col{ 0x33, 0x37, 0x3C }, funkgui::Align::centre);
        }
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    // Five rows of five cells, 136 x 64, on a 152 x 120 grid.
    static funkgui::Rect cell(int row, int col)
    {
        return { 16.0f + static_cast<float>(col) * 152.0f, 76.0f + static_cast<float>(row) * 120.0f, 136.0f, 64.0f };
    }

    static void row(funkgui::Canvas& c, const funkgui::Theme& th, int r, const char* title)
    {
        c.text(title, 16.0f, cell(r, 0).y - 22.0f, funkgui::type::kCaption, th.ink52);
    }

    static void label(funkgui::Canvas& c, const funkgui::Theme& th, const funkgui::Rect& r, const char* s)
    {
        c.text(s, r.centreX(), r.bottom() + 7.0f, funkgui::type::kMicro, th.ink32, funkgui::Align::centre);
    }

    static void swatch(funkgui::Canvas& c, const funkgui::Theme& th, int r, int col, const funkgui::Gradient& g,
                       const char* name)
    {
        const funkgui::Rect box = cell(r, col);
        c.gradient(box, g, 8.0f);
        label(c, th, box, name);
    }

    // Stripes of the theme's inks under the translucent swatch: a repeating gradient with hard stops.
    static void stripes(funkgui::Canvas& c, const funkgui::Theme& th, const funkgui::Rect& r)
    {
        using G = funkgui::Gradient;
        c.gradient(r, G::linear(135.0f, { { 0.0f, th.ink16 }, { 0.055f, th.ink16 }, { 0.065f, th.ink52 },
                                          { 0.115f, th.ink52 }, { 0.125f, th.ink16 } })
                          .withSpread(G::Spread::repeat), 8.0f);
    }

    float seconds_ = 0.0f;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    GradientsPanel panel;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: gradients and shadows";
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "gradients: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

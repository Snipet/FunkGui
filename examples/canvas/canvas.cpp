// canvas: a tour of funkgui::Canvas, the drawing API every Panel records its frame with. Six tiles, one subject each:
// shapes, lines, curves, an animated chart, text, and clipping. A click on the chart makes it busier or calmer.
//
// What to look at:
// - Canvas::rrect (radius, border, softness) and rrect4 (a radius per corner), Canvas::disc (a fill, or a ring).
// - Canvas::hairlineH / hairlineV (one device pixel, crisp at any scale), segment (a capsule of any width), dotted,
//   polyline.
// - Canvas::arc, arcDotted and cubic: curves are flattened into capsules at the frame's dpi, so they stay smooth on a
//   Retina display. Their colour must be opaque: funkgui::premix() makes a translucent ink opaque over the ground.
// - Canvas::areaStrip: a filled band under a series of points, with a stroke on its top edge (a chart).
// - Canvas::text with a TextStyle from funkgui::type (core/TypeScale.h), Align::left/centre/right, capCentreTop
//   (text centred on a line by its capitals), sharedBaselineTop (two sizes on one baseline) and text::fitEllipsis
//   (text cut to a width with an ellipsis).
// - Canvas::ClipScope (pushClip/popClip): everything recorded inside is cut to the rectangle; clips nest.
// - Time: tick(dt) is the only clock. The chart moves with the seconds it adds up, and ease::toward and ease::hover
//   move every animated value, so a test that ticks 1/60 s frames sees exactly the same pictures.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Ease.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextFit.h>

#include <cmath>
#include <cstdio>
#include <vector>

class CanvasTour final : public funkgui::Panel
{
public:
    void attach(funkgui::HostServices&) override {}
    int  width() const override { return 776; }
    int  height() const override { return 572; }

    void tick(float dt) override
    {
        seconds_ += dt;
        busy_ = funkgui::ease::toward(busy_, busyTarget_, dt, 0.35f);   // the chart's amplitude, eased
        for (int i = 0; i < kTiles; ++i)
            hover_[i] = funkgui::ease::hover(hover_[i], i == hovered_, dt);
    }
    bool wantsFullRate() const override { return true; }             // the chart and the list always move

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        c.text("CANVAS", 16.0f, 18.0f, funkgui::type::kWordmark, th.ink100);
        c.text("EVERY PICTURE IN FUNKGUI IS RECORDED WITH THESE CALLS", 112.0f, 20.0f, funkgui::type::kCaption,
               th.ink52);
        const char* titles[kTiles] = { "SHAPES", "LINES", "CURVES", "CHART  (CLICK IT)", "TEXT", "CLIPPING" };
        for (int i = 0; i < kTiles; ++i)
        {
            const funkgui::Rect r = tile(i);
            c.rrect(r.x, r.y, r.w, r.h, 8.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f,
                    funkgui::mix(th.ink16, th.ink32, hover_[i]));
            c.text(titles[i], r.x + 14.0f, r.y + 12.0f, funkgui::type::kCaption, th.ink52);
        }
        shapes(c, th, content(0));
        lines(c, th, content(1));
        curves(c, th, content(2));
        chart(c, th, content(3));
        text(c, th, content(4));
        clipping(c, th, content(5));
    }

    void pointerMove(const funkgui::PointerEvent& e) override
    {
        hovered_ = -1;
        for (int i = 0; i < kTiles; ++i)
            if (tile(i).contains({ e.x, e.y }))
                hovered_ = i;
    }
    void pointerExit() override { hovered_ = -1; }
    void pointerDown(const funkgui::PointerEvent& e) override
    {
        if (tile(3).contains({ e.x, e.y }))
            busyTarget_ = busyTarget_ > 0.5f ? 0.25f : 1.0f;
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    static constexpr int   kTiles = 6;
    static constexpr float kPi = 3.14159265f;

    // Three columns of 240 px, two rows of 244 px; content() is a tile less its title and padding (212 x 192).
    static funkgui::Rect tile(int i)
    {
        return { 16.0f + static_cast<float>(i % 3) * 252.0f, 56.0f + static_cast<float>(i / 3) * 256.0f, 240.0f,
                 244.0f };
    }
    static funkgui::Rect content(int i)
    {
        const funkgui::Rect r = tile(i);
        return { r.x + 14.0f, r.y + 38.0f, r.w - 28.0f, r.h - 52.0f };
    }

    // Small grey captions under the samples.
    static void caption(funkgui::Canvas& c, const funkgui::Theme& th, const char* s, float cx, float top)
    {
        c.text(s, cx, top, funkgui::type::kMicro, th.ink32, funkgui::Align::centre);
    }

    void shapes(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        const funkgui::Col none{ 0, 0, 0, 0 };
        const float x = r.x, y = r.y, w = 60.0f, h = 40.0f, gap = 16.0f;
        c.rrect(x, y, w, h, 8.0f, th.accent);                                  // a fill
        c.rrect(x + w + gap, y, w, h, 8.0f, none, 2.0f, th.ink70);              // a border alone
        c.rrect4(x + 2.0f * (w + gap), y, w, h, 20.0f, 2.0f, 20.0f, 2.0f, th.ink52);   // a radius per corner
        caption(c, th, "RRECT", x + w * 0.5f, y + h + 6.0f);
        caption(c, th, "BORDER", x + 1.5f * w + gap, y + h + 6.0f);
        caption(c, th, "RRECT4", x + 2.5f * w + 2.0f * gap, y + h + 6.0f);

        const float y2 = y + 70.0f;
        c.rrect(x, y2, w, h, 8.0f, th.ink32, 0.0f, {}, 10.0f);                 // softness: a blurred edge
        c.rrect(x + w + gap, y2, w, h, h * 0.5f, th.accentDim, 1.5f, th.accent);   // a pill with a border
        c.disc(x + 2.5f * w + 2.0f * gap, y2 + h * 0.5f, 18.0f, none, 3.0f, th.signal);   // a ring
        c.disc(x + 2.5f * w + 2.0f * gap, y2 + h * 0.5f, 7.0f, th.signal);              // a disc
        caption(c, th, "SOFT", x + w * 0.5f, y2 + h + 6.0f);
        caption(c, th, "PILL", x + 1.5f * w + gap, y2 + h + 6.0f);
        caption(c, th, "DISC", x + 2.5f * w + 2.0f * gap, y2 + h + 6.0f);

        for (int i = 0; i < 8; ++i)                                             // discs of growing radius
        {
            const float rad = 2.0f + static_cast<float>(i) * 1.5f;
            c.disc(x + 8.0f + static_cast<float>(i) * 27.0f, r.bottom() - 18.0f, rad, i % 2 ? th.ink70 : th.ink32);
        }
    }

    void lines(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        for (int i = 0; i < 4; ++i)                                             // segments of 1, 2, 4 and 6 px
        {
            const float w = i == 0 ? 1.0f : static_cast<float>(i * 2);
            const float y = r.y + 6.0f + static_cast<float>(i) * 16.0f;
            c.segment(r.x + 4.0f, y + 8.0f, r.x + 100.0f, y, w, th.ink70);
        }
        for (int i = 0; i < 6; ++i)                                             // hairlines: one device px
            c.hairlineV(r.x + 128.0f + static_cast<float>(i) * 16.0f, r.y, 64.0f, i == 0 ? th.ink52 : th.ink16);
        c.hairlineH(r.x + 120.0f, r.y + 32.0f, 92.0f, th.ink52);
        caption(c, th, "SEGMENTS", r.x + 52.0f, r.y + 74.0f);
        caption(c, th, "HAIRLINES", r.x + 168.0f, r.y + 74.0f);

        c.dotted(r.x, r.y + 104.0f, r.w, 5.0f, th.ink52);                      // a dotted rule
        caption(c, th, "DOTTED", r.x + r.w * 0.5f, r.y + 112.0f);

        float xs[11], ys[11];                                                   // a polyline: a zigzag
        for (int i = 0; i < 11; ++i)
        {
            xs[i] = r.x + 6.0f + static_cast<float>(i) * 20.0f;
            ys[i] = r.y + (i % 2 ? 140.0f : 166.0f);
        }
        c.polyline(xs, ys, 11, 2.5f, th.accent);
        caption(c, th, "POLYLINE", r.x + r.w * 0.5f, r.bottom() - 10.0f);
    }

    void curves(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        // A gauge: a track arc, the value's arc over it, dots around it. 0 rad is +x, angles grow clockwise.
        const funkgui::Point centre{ r.x + 58.0f, r.y + 64.0f };
        const float a0 = 0.75f * kPi, a1 = 2.25f * kPi;
        const float value = 0.5f + 0.4f * std::sin(seconds_ * 0.8f);
        c.arc(centre, 40.0f, a0, a1, 6.0f, th.ink16);
        c.arc(centre, 40.0f, a0, a0 + (a1 - a0) * value, 6.0f, th.accent);
        c.arcDotted(centre, 52.0f, a0, a1 + 0.01f, 9.0f, 2.0f, funkgui::premix(th.ground, th.ink100, 0.4f));
        char pct[16];
        std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(value * 100.0f + 0.5f));
        c.text(pct, centre.x, c.capCentreTop(centre.y, funkgui::type::kValueS), funkgui::type::kValueS, th.ink100,
               funkgui::Align::centre);
        caption(c, th, "ARC, ARCDOTTED", centre.x, r.y + 128.0f);

        // A cubic Bezier with its control polygon.
        const funkgui::Point p[4] = { { r.x + 128.0f, r.y + 8.0f },
                                      { r.x + 222.0f, r.y + 20.0f },
                                      { r.x + 112.0f, r.y + 104.0f },
                                      { r.x + 206.0f, r.y + 118.0f } };
        c.segment(p[0].x, p[0].y, p[1].x, p[1].y, 1.0f, th.ink16);
        c.segment(p[2].x, p[2].y, p[3].x, p[3].y, 1.0f, th.ink16);
        c.cubic(p, 2.5f, th.signal);
        for (const funkgui::Point& q : p)
            c.disc(q.x, q.y, 3.5f, th.ground, 1.5f, th.ink52);
        caption(c, th, "CUBIC", r.x + 168.0f, r.y + 128.0f);

        // A sine wave drawn as one cubic per half period.
        for (int i = 0; i < 4; ++i)
        {
            const float x = r.x + static_cast<float>(i) * 53.0f, s = i % 2 ? -1.0f : 1.0f, y = r.bottom() - 22.0f;
            const funkgui::Point q[4] = { { x, y }, { x + 18.0f, y - 22.0f * s }, { x + 35.0f, y - 22.0f * s },
                                          { x + 53.0f, y } };
            c.cubic(q, 1.5f, th.ink70);
        }
    }

    void chart(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        constexpr int n = 48;
        float xs[n], ys[n], ys2[n];
        const float base = r.bottom() - 16.0f, amp = 26.0f + 44.0f * busy_;
        for (int i = 0; i < n; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(n - 1);
            xs[i] = r.x + u * r.w;
            const float wave = 0.5f + 0.3f * std::sin(u * 7.0f + seconds_ * 1.7f)
                             + 0.2f * std::sin(u * 17.0f - seconds_ * 2.9f) * busy_;
            ys[i] = base - 12.0f - amp * wave;
            ys2[i] = base - 8.0f - 0.5f * amp * (0.5f + 0.4f * std::sin(u * 5.0f - seconds_ * 1.1f));
        }
        for (int i = 1; i <= 3; ++i)                                            // the grid
            c.dotted(r.x, base - static_cast<float>(i) * 40.0f, r.w, 4.0f, th.ink16);
        c.areaStrip(xs, n, ys, nullptr, base, th.accentDim.withAlpha(0.55f), 2.0f, th.accent);
        c.polyline(xs, ys2, n, 1.5f, th.signal);
        c.hairlineH(r.x, base, r.w, th.ink52);
        c.text(busyTarget_ > 0.5f ? "BUSY" : "CALM", r.right(), r.y, funkgui::type::kMicro, th.ink32,
               funkgui::Align::right);
    }

    void text(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        namespace type = funkgui::type;
        // Two sizes on one baseline: a value and its unit.
        c.text("42", r.x, r.y - 6.0f, type::kDisplay, th.ink100);
        const float unitTop = c.sharedBaselineTop(r.y - 6.0f, type::kDisplay, type::kUnit);
        c.text("DB", r.x + c.textWidth("42", type::kDisplay) + 6.0f, unitTop, type::kUnit, th.ink52);
        c.text("Mono, 12 px", r.x + 110.0f, r.y + 2.0f, { 12.0f, 0.0f, 0.0f, false }, th.ink70);
        c.text("SEMIBOLD", r.x + 110.0f, r.y + 20.0f, { 12.0f, 1.0f, 0.06f, false }, th.ink70);

        c.text("LABEL 11 PX", r.x, r.y + 50.0f, type::kLabel, th.ink70);
        c.text("CAPTION 10 PX", r.x, r.y + 68.0f, type::kCaption, th.ink52);
        c.text("0123456789 TABULAR", r.x, r.y + 84.0f, type::kMicro, th.ink52);

        // Alignment against one x: the hairline.
        const float mid = r.x + r.w * 0.5f, top = r.y + 108.0f;
        c.hairlineV(mid, top - 2.0f, 46.0f, th.accent);
        c.text("LEFT OF IT", mid, top, type::kMicro, th.ink70, funkgui::Align::left);
        c.text("CENTRED ON IT", mid, top + 15.0f, type::kMicro, th.ink70, funkgui::Align::centre);
        c.text("RIGHT OF IT", mid, top + 30.0f, type::kMicro, th.ink70, funkgui::Align::right);

        // Fitting: a sentence cut to the box with an ellipsis.
        const funkgui::Rect box{ r.x, r.bottom() - 26.0f, 150.0f, 22.0f };
        char fitted[96];
        funkgui::text::fitEllipsis(funkgui::FontService::get().atlas(), "A SENTENCE TOO LONG FOR ITS BOX",
                                   type::kLabel, box.w - 12.0f, fitted, sizeof fitted);
        c.rrect(box.x, box.y, box.w, box.h, 4.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink16);
        c.text(fitted, box.x + 6.0f, c.capCentreTop(box.centreY(), type::kLabel), type::kLabel, th.ink100);
        caption(c, th, "FITTED", box.right() + 30.0f, box.y + 6.0f);
    }

    void clipping(funkgui::Canvas& c, const funkgui::Theme& th, funkgui::Rect r) const
    {
        // A list taller than its box, scrolling: the box clips it.
        const funkgui::Rect outer{ r.x, r.y, r.w, r.h - 18.0f };
        c.rrect(outer.x, outer.y, outer.w, outer.h, 0.0f, funkgui::mix(th.ground, th.ink16, 0.4f));
        {
            funkgui::Canvas::ClipScope clip(c, outer);
            constexpr float rowH = 22.0f;
            const float scroll = std::fmod(seconds_ * 18.0f, rowH * 10.0f);
            for (int i = 0; i < 20; ++i)
            {
                const float y = outer.y - scroll + static_cast<float>(i) * rowH;
                char row[24];
                std::snprintf(row, sizeof row, "ROW %02d", i % 10 + 1);
                c.text(row, outer.x + 10.0f, c.capCentreTop(y + rowH * 0.5f, funkgui::type::kLabel),
                       funkgui::type::kLabel, th.ink70);
                c.hairlineH(outer.x, y + rowH, outer.w, th.ink16);
            }
            // A second clip inside the first: what is drawn is the intersection of both.
            const funkgui::Rect inner{ outer.x + 108.0f, outer.y - 20.0f, 90.0f, 120.0f };
            funkgui::Canvas::ClipScope clip2(c, inner);
            c.disc(inner.centreX(), outer.y + 60.0f + 20.0f * std::sin(seconds_), 54.0f, th.accentDim, 4.0f,
                   th.accent);
        }
        c.rrect(outer.x, outer.y, outer.w, outer.h, 0.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink32);
        caption(c, th, "A LIST AND A DISC, EACH CLIPPED", r.x + r.w * 0.5f, r.bottom() - 10.0f);
    }

    float seconds_ = 0.0f;
    float busy_ = 1.0f, busyTarget_ = 1.0f;
    float hover_[kTiles] = {};
    int   hovered_ = -1;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    CanvasTour panel;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: the Canvas";
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "canvas: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

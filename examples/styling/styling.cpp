// styling: "CSS without CSS". Every card below is a funkgui::ui element styled with the fluent vocabulary that
// ui::Styled gives every element: backgrounds and gradients, borders, corner radii, box shadows, opacity, padding and
// margins, text, sizes in px and percent, overflow, absolute positioning and z-index, cursors, interaction states,
// pictures, an SVG icon and custom drawing inside the layout. No markup and no style sheet: plain C++, and the grids
// are built with loops and small functions that return Elements, which is the point of the library.
//
// What to look at:
// - ui::View::build(BuildContext&): returns the element tree; it runs again only when something changed (a click).
// - div(), text(), image(), svg(), canvas(): the five elements. Each is a builder: div().p(12).rounded(8).bg(...).
// - Styled's setters (ui/Style.h): bg(Col | Gradient), border()/borderL(), rounded()/roundedFull(), shadow() and
//   addShadow(), opacity(), p()/m(), w()/h() with ui::pct(), overflowHidden()/overflowYScroll(),
//   absolute().top().right(), z(), cursor().
// - hover(), active(), focusVisible(): state refinements, a Style applied over the inline one while the state holds.
// - focusable() + onClick(): Tab reaches the element, Enter or Space clicks it, as a press does.
// - objectFit() on image(); textColor() tints an svg() whose document paints with currentColor.
// - canvas(paint): a callback that draws with funkgui::Canvas in the rectangle the layout gave it.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/media/Picture.h>
#include <funkgui/media/Svg.h>
#include <funkgui/ui/Ui.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

using namespace funkgui::ui;          // (not `using namespace funkgui` too: funkgui::text is a namespace)

class StylingView final : public View
{
public:
    // ViewOptions: 1200 x 660 logical px to start, resizable down to 420 x 320, edges on whole px.
    StylingView() : View(ViewOptions{ 1200, 660, 420, 320, true, 1.0f }), photo_(makePhoto())
    {
        for (funkgui::media::SvgPicture& icon : icons_)
            icon = funkgui::media::SvgPicture::parse(kStar);
    }

    Element build(BuildContext& cx) override
    {
        const Theme& th = cx.theme();
        // The cards wrap: as many to a line as the window's width takes, each line's cards as tall as its tallest.
        return div().sizeFull().overflowYScroll().bg(th.ground).p(16).gap(14)
            .child(div().flex().flexWrap().itemsCenter().gap(12)
                       .child(text("STYLING").textSize(20).bold().tracking(1))
                       .child(text("CSS's vocabulary as C++ calls: no markup, no style sheet").textColor(th.ink52)))
            .child(div().flex().flexWrap().gap(12)
                       .child(card("BACKGROUND", backgrounds()))
                       .child(card("BORDER", borders()))
                       .child(card("CORNER RADIUS", corners()))
                       .child(card("BOX SHADOW: ELEVATION 0-4", shadows()))
                       .child(card("OPACITY", opacities()))
                       .child(card("PADDING AND MARGIN", spacing()))
                       .child(card("TEXT", textStyles()))
                       .child(card("TEXT LAYOUT", textLayout()))
                       .child(card("WIDTH: PX AND PERCENT", widths()))
                       .child(card("OVERFLOW: HIDDEN, SCROLL", overflow()))
                       .child(card("ABSOLUTE AND Z-INDEX", positioned()))
                       .child(card("CURSOR (HOVER THESE)", cursors()))
                       .child(card("STATES: HOVER, ACTIVE, FOCUS-VISIBLE", states()))
                       .child(card("IMAGE: OBJECT-FIT", fits()))
                       .child(card("SVG, TINTED BY TEXT COLOUR", icons()))
                       .child(card("CANVAS() INSIDE THE LAYOUT", chart())));
    }

private:
    // ---- Small functions that return Elements: a card, a labelled swatch ------------------------------------------
    Col surface() const { return funkgui::mix(theme().ground, theme().ink16, 0.45f); }

    Element card(const char* title, Element body) const
    {
        const Theme& th = theme();
        return div().grow().basis(270).minW(250).p(12).gap(10).rounded(10).bg(surface()).border(1, th.ink16)
            .child(text(title).textSize(10).tracking(0.6f).textColor(th.ink52))
            .child(std::move(body));
    }

    Element swatch(Element box, std::string label) const
    {
        return div().itemsCenter().gap(5)
            .child(std::move(box))
            .child(text(std::move(label)).textSize(10).textColor(theme().ink52));
    }

    static Element row() { return div().flex().flexWrap().gap(10).itemsEnd(); }
    static Element box() { return div().size(40).rounded(6); }

    // ---- The cards -------------------------------------------------------------------------------------------------
    Element backgrounds() const
    {
        const Col a = rgb(0x38bdf8), b = rgb(0x8b5cf6), c = rgb(0xf59e0b);
        struct Fill { const char* name; Gradient g; };
        const Fill fills[] = { { "linear", Gradient::linear(135.0f, a, b) },
                               { "radial", Gradient::radial(c, b) },
                               { "conic", Gradient::conic(0.0f, { { 0.0f, a }, { 0.5f, b }, { 1.0f, a } }) },
                               { "diamond", Gradient::diamond({ { 0.0f, c }, { 1.0f, a } }) } };
        auto r = row().child(swatch(box().bg(a), "colour"));
        for (const Fill& f : fills)                                   // one swatch per gradient kind
            r.child(swatch(box().bg(f.g), f.name));
        return r;
    }

    Element borders() const
    {
        const Col ink = theme().ink70, acc = theme().accent;
        return row()
            .child(swatch(box().border(1, ink), "1px"))
            .child(swatch(box().border(4, acc), "4px"))
            .child(swatch(box().rounded(0).borderL(4, acc).bg(theme().ink16), "left"))
            .child(swatch(box().rounded(0).borderB(2, ink), "bottom"))
            .child(swatch(box().rounded(0).borderT(4, rgb(0x38bdf8)).borderR(4, rgb(0x8b5cf6))
                              .borderB(4, rgb(0xf59e0b)).borderL(4, rgb(0x10b981)), "sides"));
    }

    Element corners() const
    {
        const Col fill = theme().accentDim;
        return row()
            .child(swatch(box().rounded(12).bg(fill), "12"))
            .child(swatch(box().rounded(18, 2, 18, 2).bg(fill), "per corner"))
            .child(swatch(div().w(60).h(28).roundedFull().bg(fill), "pill"))
            .child(swatch(box().roundedFull().bg(fill), "circle"));
    }

    // Material-like elevation: a tight key shadow plus a wide ambient one, both growing with the level.
    Element shadows() const
    {
        const Theme& th = theme();
        const bool dark = th.ground.r < 128;
        const Col face = dark ? funkgui::mix(th.ground, th.ink16, 0.9f) : white();
        auto r = row().gap(14).py(6);
        for (int level = 0; level <= 4; ++level)
        {
            const float k = static_cast<float>(level);
            auto b = box().rounded(8).bg(face);
            if (level > 0)
                b.shadow(0, k, 2 * k, rgba(0, 0, 0, dark ? 0.55f : 0.22f))
                 .addShadow(BoxShadow{ 0, 3 * k, 8 * k, 0, rgba(0, 0, 0, dark ? 0.45f : 0.14f) });
            r.child(swatch(std::move(b), std::to_string(level)));
        }
        return r;
    }

    Element opacities() const
    {
        auto r = row();
        for (float o : { 1.0f, 0.75f, 0.5f, 0.25f, 0.1f })
            r.child(swatch(box().bg(theme().accent).opacity(o), std::to_string(static_cast<int>(o * 100)) + "%"));
        return r;
    }

    // A padded box's content (lighter) sits inside its padding (darker); an auto margin takes the free space.
    Element spacing() const
    {
        const Theme& th = theme();
        const Col pad = th.accentDim, content = th.accent;
        auto padded = [&](float p, const char* label)
        { return swatch(div().p(p).bg(pad).rounded(4).child(div().size(20).bg(content).rounded(2)), label); };
        return div().gap(10)
            .child(row().child(padded(4, "p(4)")).child(padded(10, "p(10)")).child(padded(16, "p(16)")))
            .child(div().flex().gap(6).p(6).rounded(6).border(1, th.ink32)
                       .child(text("A").px(8).py(2).bg(th.ink16).rounded(4))
                       .child(text("B").px(8).py(2).bg(th.ink16).rounded(4))
                       .child(text("mlAuto()").mlAuto().px(8).py(2).bg(pad).rounded(4)));
    }

    Element textStyles() const
    {
        const Theme& th = theme();
        return div().gap(6)
            .child(div().flex().itemsEnd().gap(10)
                       .child(text("10px").textSize(10)).child(text("13px")).child(text("18px").textSize(18))
                       .child(text("24").textSize(24)))
            .child(div().flex().gap(12).child(text("regular")).child(text("bold").bold())
                       .child(text("accent").textColor(th.accent)).child(text("ink52").textColor(th.ink52)))
            .child(text("TRACKED 2PX").tracking(2).textSize(11))
            .child(text("tabular 1,234.50").tabular());
    }

    Element textLayout() const
    {
        const Theme& th = theme();
        auto line = [&](Align a, const char* s)
        { return text(s).textAlign(a).px(6).py(2).bg(th.ink16).rounded(3); };
        return div().gap(5)
            .child(line(Align::left, "left")).child(line(Align::centre, "centre")).child(line(Align::right, "right"))
            .child(text("Text wraps at spaces to the width it is given, with lineHeight(1.5).")
                       .lineHeight(1.5f).textColor(th.ink70))
            .child(text("nowrap().ellipsis() cuts a line that is far too long to fit").nowrap().ellipsis());
    }

    Element widths() const
    {
        const Theme& th = theme();
        auto bar = [&](Length w, const char* label)
        { return div().w(w).h(16).px(6).rounded(3).bg(th.accentDim).child(text(label).textSize(10).nowrap()); };
        return div().gap(5)
            .child(bar(60, "60px")).child(bar(pct(25), "25%")).child(bar(pct(50), "50%"))
            .child(bar(pct(75), "75%")).child(div().wFull().h(16).px(6).rounded(3).bg(th.accent)
                                                  .child(text("wFull()").textSize(10).textColor(th.ground)));
    }

    // Left: a disc larger than its box, cut at the box's edges. Right: twelve rows in a 96px box; the wheel scrolls.
    Element overflow() const
    {
        const Theme& th = theme();
        auto list = div().grow().h(96).overflowYScroll().rounded(6).border(1, th.ink32);
        for (int i = 1; i <= 12; ++i)
            list.child(text("row " + std::to_string(i)).px(8).py(3)
                           .when(i % 2 == 0, [&th](Element& e) { e.bg(th.ink16); }));
        return div().flex().gap(12)
            .child(div().size(96).overflowHidden().rounded(6).border(1, th.ink32)
                       .child(div().size(150).ml(-10).mt(-10).roundedFull()
                                  .bg(Gradient::radial(th.accent, th.accentDim))))
            .child(std::move(list));
    }

    // A badge pinned to a corner (absolute: out of the flow, placed from its parent's edges) and three tiles stacked
    // by z-index regardless of their order in the code.
    Element positioned() const
    {
        const Theme& th = theme();
        auto stack = div().relative().w(110).h(80);
        const Col tiles[] = { rgb(0x38bdf8), rgb(0x8b5cf6), rgb(0xf59e0b) };
        const int zs[] = { 3, 1, 2 };
        for (int i = 0; i < 3; ++i)
            stack.child(div().absolute().left(i * 26).top(i * 14).size(52, 40).rounded(6).bg(tiles[i]).z(zs[i])
                            .shadow(0, 2, 6, rgba(0, 0, 0, 0.35f)).p(4)
                            .child(text("z" + std::to_string(zs[i])).textSize(10).textColor(black())));
        return div().flex().itemsCenter().gap(28).py(6)
            .child(div().relative().size(56).roundedFull().bg(Gradient::linear(160.0f, th.ink32, th.ink16))
                       .child(div().absolute().top(-4).right(-6).px(6).h(20).roundedFull().bg(th.accent)
                                  .border(2, surface()).itemsCenter().justifyCenter()
                                  .child(text("3").textSize(11).bold().textColor(th.ground))))
            .child(std::move(stack));
    }

    Element cursors() const
    {
        const Theme& th = theme();
        struct Kind { const char* name; Cursor c; };
        const Kind kinds[] = { { "pointing", Cursor::pointingHand }, { "text", Cursor::text },
                               { "crosshair", Cursor::crosshair }, { "grab", Cursor::grab },
                               { "move", Cursor::resizeAll }, { "not-allowed", Cursor::notAllowed } };
        auto r = div().flex().flexWrap().gap(6);
        for (const Kind& k : kinds)
            r.child(text(k.name).cursor(k.c).px(8).py(4).rounded(4).border(1, th.ink32)
                        .hover([&th](Style& s) { s.bg(th.ink16); }));
        return r;
    }

    // Interactive: hover lifts it, a press fills it, Tab shows a ring (focusVisible: keyboard focus only).
    Element pressable(const char* id, const char* label)
    {
        const Theme& th = theme();
        return div().id(id).focusable().cursor(Cursor::pointingHand).px(14).py(8).rounded(6).bg(th.ink16)
            .border(1, th.ink32)
            .hover([&th](Style& s) { s.borderColor(th.accent).shadow(0, 2, 8, rgba(0, 0, 0, 0.3f)); })
            .active([&th](Style& s) { s.bg(th.accent).textColor(th.ground).shadowNone(); })
            .focusVisible([&th](Style& s) { s.outline(2, th.signal, 3); })
            .onClick([this] { ++clicks_; })
            .child(text(label));
    }

    Element states()
    {
        return div().gap(10)
            .child(div().flex().gap(8).child(pressable("one", "One")).child(pressable("two", "Two"))
                       .child(pressable("three", "Three")))
            .child(text(clicks_ == 0 ? std::string("Click, or Tab then Space")
                                     : "Clicked " + std::to_string(clicks_) + (clicks_ == 1 ? " time" : " times"))
                       .textColor(theme().ink52));
    }

    Element fits() const
    {
        struct Fit { const char* name; ObjectFit f; };
        const Fit kinds[] = { { "fill", ObjectFit::fill }, { "contain", ObjectFit::contain },
                              { "cover", ObjectFit::cover }, { "none", ObjectFit::none },
                              { "scale-dn", ObjectFit::scaleDown } };
        auto r = row().gap(8);
        for (const Fit& k : kinds)
            r.child(swatch(image(photo_).objectFit(k.f).size(40).bg(theme().ink16).rounded(6), k.name));
        return r;
    }

    Element icons()                                       // not const: svg() takes the SvgPicture, to rasterise it
    {
        const Col tints[] = { theme().ink100, theme().accent, theme().signal, rgb(0x8b5cf6), rgb(0x10b981) };
        auto r = row();
        for (int i = 0; i < 5; ++i)                                   // one document, five sizes and colours
            r.child(svg(icons_[i]).size(static_cast<float>(16 + 8 * i)).textColor(tints[i]));
        return r;
    }

    // Twelve bars and a baseline drawn with Canvas calls, in whatever rectangle the layout gives the element.
    static Element chart()
    {
        auto paint = [](funkgui::Canvas& c, const Rect& r, const PaintInfo& info)
        {
            const Theme& th = *info.theme;
            const float slot = r.w / 12.0f, base = r.bottom() - 14.0f;
            for (int i = 0; i < 12; ++i)
            {
                const float v = 0.35f + 0.3f * std::sin(i * 0.7f) + 0.25f * std::sin(i * 1.9f + 1.0f);
                const float h = (r.h - 14.0f) * v;
                c.rrect(r.x + i * slot + 2.0f, base - h, slot - 4.0f, h, 2.0f, i == 7 ? th.accent : th.ink32);
            }
            c.hairlineH(r.x, base + 1.0f, r.w, th.ink52);
            c.text("JAN", r.x, base + 5.0f, funkgui::type::kMicro, th.ink52);
            c.text("DEC", r.right(), base + 5.0f, funkgui::type::kMicro, th.ink52, Align::right);
        };
        return canvas(paint).h(84);
    }

    // ---- The picture and the icon: made in code, so the example needs no files ----------------------------------
    // A 96 x 48 landscape (sky, sun, hills) as a Bitmap, registered once as a media::Picture.
    static funkgui::media::Picture makePhoto()
    {
        funkgui::media::Bitmap bmp;
        bmp.w = 96;
        bmp.h = 48;
        bmp.rgba.resize(96 * 48 * 4);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 96; ++x)
            {
                const float fx = static_cast<float>(x), fy = static_cast<float>(y);
                const float hill = 30.0f + 6.0f * std::sin(fx * 0.08f) + 3.0f * std::sin(fx * 0.23f + 2.0f);
                const bool sun = (fx - 68.0f) * (fx - 68.0f) + (fy - 16.0f) * (fy - 16.0f) < 64.0f;
                const Col c = fy > hill ? funkgui::mix(rgb(0x22c55e), rgb(0x14532d), (fy - hill) / 18.0f)
                            : sun       ? rgb(0xfde047)
                                        : funkgui::mix(rgb(0x0ea5e9), rgb(0xbae6fd), fy / 34.0f);
                uint8_t* p = &bmp.rgba[static_cast<std::size_t>(y * 96 + x) * 4];
                p[0] = c.r;
                p[1] = c.g;
                p[2] = c.b;
                p[3] = 255;
            }
        return funkgui::media::Picture::fromBitmap(bmp);
    }

    static constexpr const char* kStar =
        "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'>"
        "<path fill='currentColor' d='M12 2 L14.9 8.6 L22 9.2 L16.6 13.9 L18.2 21 L12 17.3 L5.8 21 L7.4 13.9 "
        "L2 9.2 L9.1 8.6 Z'/></svg>";

    funkgui::media::Picture photo_;
    funkgui::media::SvgPicture icons_[5];                            // one per tint: an SvgPicture holds one raster
    int clicks_ = 0;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the View headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <memory>

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: styling";
    // The App owns the View (a ui::View is a funkgui::Panel): it closes it before it is destroyed.
    if (app.open(std::make_unique<StylingView>(), window) == nullptr)
    {
        std::fprintf(stderr, "styling: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

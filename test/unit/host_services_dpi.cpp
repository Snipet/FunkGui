// FUNKGUI_TEST name=fg.host.services.dpi timeout=60 gpu=0
//
// fg.host.services.dpi (v0.29.0): HostServices::dpi() (panel/HostServices.h) as a JUCE-free build sees it.
//   default.*   a host written before it (the pure virtuals only) answers 1
//   headless.*  HeadlessHost answers its constructor's dpi from attach() on (Canvas::begin's rule: one that is not
//               > 0.05 is 1), in every tick() the dpi its draw() then records at, and the same after a zoom step and a
//               resize (the zoom never scales HeadlessHost's frame)
// The desktop host's rows, incl. after a zoom step, are fg.desktop.host's (dpi.*, zoom.*). Spec rows only.

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Theme.h>
#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>

#include <cstdint>
#include <vector>

namespace T = funkgui::test;

namespace
{
    // A host as every host was before v0.29.0: the pure virtuals and nothing else.
    class PlainHost final : public funkgui::HostServices
    {
    public:
        void   setUnboundedDrag(bool) override {}
        void   showParamMenu(funkgui::ParamPort&, float, float) override {}
        void   nudgeFullRate() override {}
        double nowSeconds() const override { return 0.0; }
        void   beginBatch() override {}
        void   endBatch() override {}
    };

    // A resizable Panel that reads dpi() where a Panel sizes its resources: attach() and tick(); and Canvas::dpi()
    // in draw(), which must be what tick() read.
    class DpiPanel final : public funkgui::Panel
    {
    public:
        funkgui::HostServices* host = nullptr;
        float atAttach = 0.0f, atTick = 0.0f, atDraw = 0.0f;
        int   draws = 0, mismatches = 0;
        int   w = 200, h = 100;

        void attach(funkgui::HostServices& s) override
        {
            host = &s;
            atAttach = s.dpi();
        }
        int  width() const override { return w; }
        int  height() const override { return h; }
        bool resizable() const override { return true; }
        int  minWidth() const override { return 50; }
        int  minHeight() const override { return 50; }
        void resize(int nw, int nh) override
        {
            w = nw;
            h = nh;
        }
        void tick(float) override { atTick = host != nullptr ? host->dpi() : 0.0f; }
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            ++draws;
            atDraw = c.dpi();
            if (atDraw != atTick)
                ++mismatches;
            c.rrect(10.0f, 10.0f, 40.0f, 20.0f, 4.0f, funkgui::Col{ 200, 40, 40, 255 });
        }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };

    // One frame as a live host runs it: tick, then draw.
    void frame(funkgui::HeadlessHost& host)
    {
        host.tick(1);
        host.draw();
    }
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;                 // JUCE's GUI side, when there is JUCE: the atlas bakes there
    T::Probe P("fg.host.services.dpi", "", argc, argv);

    {
        PlainHost plain;
        P.near("default.is_one", static_cast<double>(plain.dpi()), 1.0, 0.0);
    }

    {
        DpiPanel panel;
        funkgui::HeadlessHost host(panel);               // the default dpi, 2
        P.near("headless.default_at_attach", static_cast<double>(panel.atAttach), 2.0, 0.0);
        P.near("headless.default_now", static_cast<double>(host.dpi()), 2.0, 0.0);
        for (int i = 0; i < 3; ++i)
            frame(host);
        P.near("headless.default_drawn", static_cast<double>(panel.atDraw), 2.0, 0.0);

        host.setZoom({ 100, 150, 200 }, 100);
        host.setZoomPercent(200);
        P.eq("headless.zoom_taken", host.zoomPercent(), 200);
        P.near("headless.zoom_keeps_dpi", static_cast<double>(host.dpi()), 2.0, 0.0);
        frame(host);
        P.near("headless.zoom_drawn_at_dpi", static_cast<double>(panel.atDraw), 2.0, 0.0);

        P.eq("headless.resize_taken", host.resize(300, 160), 1);
        P.near("headless.resize_keeps_dpi", static_cast<double>(host.dpi()), 2.0, 0.0);
        frame(host);
        P.eq("headless.tick_is_the_frames", panel.mismatches, 0);
        P.eq("headless.frames_drawn", panel.draws, 5);
    }

    {
        DpiPanel panel;
        funkgui::HeadlessHost host(panel, 1, 1.5f);
        P.near("headless.constructor_dpi_at_attach", static_cast<double>(panel.atAttach), 1.5, 0.0);
        frame(host);
        P.near("headless.constructor_dpi_drawn", static_cast<double>(panel.atDraw), 1.5, 0.0);
        P.eq("headless.constructor_dpi_tick_is_the_frames", panel.mismatches, 0);
    }

    {
        DpiPanel panel;
        funkgui::HeadlessHost host(panel, 0, 0.0f);     // not a usable dpi: drawn at 1, and answered as 1
        P.near("headless.unusable_dpi_is_one", static_cast<double>(host.dpi()), 1.0, 0.0);
        frame(host);
        P.near("headless.unusable_dpi_drawn_at_one", static_cast<double>(panel.atDraw), 1.0, 0.0);
        P.eq("headless.unusable_dpi_tick_is_the_frames", panel.mismatches, 0);
    }

    return P.finish();
}

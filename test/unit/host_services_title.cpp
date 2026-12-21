// FUNKGUI_TEST name=fg.host.services.title timeout=60 gpu=0
//
// fg.host.services.title (v0.29.0): HostServices::setWindowTitle() (panel/HostServices.h) as a JUCE-free build sees it.
//   default.*   a host written before it (the pure virtuals only) compiles and takes the call as nothing
//   headless.*  HeadlessHost logs every call (log.titles, log.lastTitle), from attach() on and from a tick: UTF-8 kept
//               byte for byte, an empty title logged as one, a Panel that never asks leaves the log untouched
// The desktop host's rows (the title read back from SDL) are fg.desktop.app's (title.*) and fg.desktop.text_stale's
// (title.*). Spec rows only.

#include <funkgui/a11y/A11yItem.h>
#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Theme.h>
#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/test/Harness.h>

#include <cstdint>
#include <string>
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

    // A Panel that names its window, as a ui::View does through host(): at attach() and when its document changes.
    class TitledPanel final : public funkgui::Panel
    {
    public:
        funkgui::HostServices* host = nullptr;
        std::string atAttach;                        // empty: asks for nothing at attach()
        std::string next;                            // set by the test: the next tick asks for it

        void attach(funkgui::HostServices& s) override
        {
            host = &s;
            if (!atAttach.empty())
                s.setWindowTitle(atAttach);
        }
        int  width() const override { return 120; }
        int  height() const override { return 80; }
        void tick(float) override
        {
            if (host != nullptr && next != "-")
            {
                host->setWindowTitle(next);
                next = "-";
            }
        }
        void draw(funkgui::Canvas& c, const funkgui::Theme&) override
        {
            c.rrect(4.0f, 4.0f, 40.0f, 20.0f, 4.0f, funkgui::Col{ 40, 120, 200, 255 });
        }
        bool wantsFullRate() const override { return false; }
        void accessibility(std::vector<funkgui::A11yItem>&) const override {}
        uint32_t a11yRevision() const override { return 0; }
        void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
        void closeGestures() override {}
    };
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;                 // JUCE's GUI side, when there is JUCE
    T::Probe P("fg.host.services.title", "", argc, argv);

    {
        PlainHost plain;
        funkgui::HostServices& s = plain;
        s.setWindowTitle("ignored");                     // the default: nothing, and nothing to see
        P.eq("default.compiles_and_ignores", 1, 1);
    }

    {
        TitledPanel panel;
        panel.atAttach = "Untitled";
        panel.next = "-";
        funkgui::HeadlessHost host(panel);
        P.eq("headless.at_attach_count", host.log.titles, 1);
        P.eq("headless.at_attach_title", host.log.lastTitle == "Untitled", 1);

        panel.next = "Caf\xc3\xa9 \xe2\x80\x94 notes";   // UTF-8: an e acute and an em dash
        host.tick(1);
        host.draw();
        P.eq("headless.from_tick_count", host.log.titles, 2);
        P.eq("headless.utf8_kept", host.log.lastTitle == "Caf\xc3\xa9 \xe2\x80\x94 notes", 1);

        panel.next = "";
        host.tick(1);
        P.eq("headless.empty_logged", host.log.titles, 3);
        P.eq("headless.empty_title", host.log.lastTitle.empty(), 1);

        host.tick(5);
        host.draw();
        P.eq("headless.only_when_asked", host.log.titles, 3);
    }

    {
        TitledPanel panel;
        panel.next = "-";
        funkgui::HeadlessHost host(panel);
        host.tick(3);
        host.draw();
        P.eq("headless.untouched_count", host.log.titles, 0);
        P.eq("headless.untouched_title", host.log.lastTitle.empty(), 1);
    }

    return P.finish();
}

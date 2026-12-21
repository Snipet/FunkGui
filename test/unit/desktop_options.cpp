// FUNKGUI_TEST name=fg.desktop.options timeout=60 gpu=0 links=harness
//
// fg.desktop.options (v0.29.0): desktop::WindowOptions, desktop::AppOptions and desktop::Options (desktop/App.h,
// desktop/DesktopHost.h) written as designated initialisers that name some members, in declaration order. That this
// file compiles is the test: FunkGui's tests build with -Wall -Wextra (Clang's -Wmissing-field-initializers names
// every member a designated initialiser leaves out that has no initialiser of its own) and -Werror. The rows check
// that a member named takes its value and one left out its default. The headers are plain C++ (no SDL, no bgfx), so
// this runs in every configuration. Spec rows only.

#include <funkgui/desktop/App.h>
#include <funkgui/desktop/DesktopHost.h>
#include <funkgui/test/Harness.h>

#include <string>

namespace T = funkgui::test;
namespace D = funkgui::desktop;

namespace
{
    // The shape an application writes: app.open(panel, { ... }) takes a WindowOptions by value.
    D::WindowOptions passed(D::WindowOptions o) { return o; }
}

int main(int argc, char** argv)
{
    T::Probe P("fg.desktop.options", "", argc, argv);

    const D::WindowOptions w = passed({ .title = "Notes", .width = 900, .height = 600 });
    P.eq("window.named", w.title == "Notes" && w.width == 900 && w.height == 600, 1);
    P.eq("window.defaults", w.themeIndex == -1 && w.minWidth == 0 && w.resizable && !w.positioned && w.display == -1
                                && w.opacity == 1.0f && w.iconRgba.empty() && w.parent == nullptr && !w.modal
                                && w.zoomSteps.empty() && w.defaultZoomPercent == 100 && w.zoomPrefKey == nullptr,
         1);

    const D::WindowOptions placed{ .title = "Tools", .positioned = true, .x = 40, .y = 60, .hidden = true,
                                   .runHidden = true, .zoomSteps = { 100, 150 } };
    P.eq("window.many_named", placed.positioned && placed.x == 40 && placed.y == 60 && placed.hidden
                                  && placed.runHidden && placed.zoomSteps.size() == 2 && placed.width == 0,
         1);

    const D::AppOptions a{ .prefsFile = false, .vsync = false, .fixedDt = 1.0f / 60.0f };
    P.eq("app.named", !a.prefsFile && !a.vsync && a.fixedDt > 0.0f, 1);
    P.eq("app.defaults", a.prefsOrganisation.empty() && !a.keepRunning && !a.composition && !a.rawEvent
                             && !a.beforeTick && !a.openFiles,
         1);

    const D::Options d{ .title = "Host", .themeIndex = 1, .vsync = false, .hidden = true };
    P.eq("host.named", d.title == "Host" && d.themeIndex == 1 && !d.vsync && d.hidden, 1);
    P.eq("host.defaults", d.resizable && d.maxWidth == 0 && !d.rawEvent && !d.beforeTick && d.zoomSteps.empty()
                              && d.defaultZoomPercent == 100 && d.fixedDt == 0.0f && d.prefsFile
                              && !d.setUiAttached && !d.beginBatch && !d.endBatch,
         1);

    return P.finish();
}

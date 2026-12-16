// FUNKGUI_TEST name=fg.examples timeout=600 gpu=0
//
// fg.examples (v0.29.0): every example's Panel (examples/<name>/<name>.cpp, compiled here with
// FUNKGUI_EXAMPLES_NO_MAIN, so without its main() and with no desktop, SDL or GPU code) run headless through
// HeadlessHost. Plain C++: every configuration (nojuce, desktop, the JUCE presets, wasm32 under node). Spec rows only.
// For each example, in both themes at dpi 1 and 2, a fresh Panel and host:
//   <name>.t<theme>.dpi<d>.settled      a still Panel settles within 600 frames (an animated one ticks 120 frames)
//   <name>.t<theme>.dpi<d>.glyphs       no missing glyph in the frame (every text is in the atlas)
//   <name>.t<theme>.dpi<d>.images       no image draw of an id the registry does not hold (every picture loaded)
//   <name>.t<theme>.dpi<d>.not_blank    the frame rasterised by SoftRaster has more than one colour
// and once (theme 0, dpi 2) after input: a resize when the Panel is resizable (<name>.resize.*), clicks on a grid
// of points, a pointer drag, the wheel, keys (Tab, characters, Space, Return, Escape, F5) and a dropped file
// (<name>.input.*: the frame drawn afterwards still has no missing glyph or image and is not blank). The images
// example also takes a dropped picture and refuses a missing one (images.drop.*), and its assets are found in
// examples/images/assets beside this source (its own path, __FILE__) (the animation example's GIF too); the fonts,
// controls and animation examples' faces likewise in fonts/.
// Each example's frame at rest, theme 0, dpi 1, is written to examples-<name>.png in the sandbox: the pictures in
// examples/pictures/.

#define FUNKGUI_EXAMPLES_NO_MAIN
#include "../../examples/canvas/canvas.cpp"
#include "../../examples/custom_shader/custom_shader.cpp"
#include "../../examples/fonts/fonts.cpp"
#include "../../examples/gradients/gradients.cpp"
#include "../../examples/hello_window/hello_window.cpp"
#include "../../examples/images/images.cpp"
#include "../../examples/plugin_widgets/plugin_widgets.cpp"
#include "../../examples/windows/windows.cpp"
#include "../../examples/styling/styling.cpp"
#include "../../examples/flexbox/flexbox.cpp"
#include "../../examples/stylesheet/stylesheet.cpp"
#include "../../examples/controls/controls.cpp"
#include "../../examples/animation/animation.cpp"

#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/panel/HeadlessGuiScope.h>
#include <funkgui/panel/HeadlessHost.h>
#include <funkgui/test/Harness.h>
#include <funkgui/text/FontService.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace T = funkgui::test;

namespace
{
    // The repository's examples/ folder, from this file's own path.
    std::filesystem::path examplesDir()
    {
        return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "examples";
    }

    struct Example
    {
        const char* name;
        std::function<std::unique_ptr<funkgui::Panel>()> make;
        bool animated;                                     // never settles: ticked a fixed number of frames instead
    };

    std::vector<Example> examples()
    {
        const std::filesystem::path images = examplesDir() / "images" / "assets";
        const std::filesystem::path fonts = examplesDir().parent_path() / "fonts";     // the repository's fonts/
        return {
            { "hello_window", [] { return std::make_unique<HelloPanel>(); }, false },
            { "canvas", [] { return std::make_unique<CanvasTour>(); }, true },
            { "gradients", [] { return std::make_unique<GradientsPanel>(); }, true },
            { "images", [images] { return std::make_unique<ImagesPanel>(images); }, true },
            { "windows", [] { return std::make_unique<WindowsPanel>(); }, false },
            { "plugin_widgets", [] { return std::make_unique<WidgetsPanel>(); }, false },
            { "custom_shader", [] { return std::make_unique<ShaderPanel>(); }, true },
            { "styling", [] { return std::make_unique<StylingView>(); }, false },
            { "flexbox", [] { return std::make_unique<FlexboxView>(); }, false },
            { "stylesheet", [] { return std::make_unique<StylesheetView>(); }, false },
            { "fonts",
              [fonts] {
                  return std::make_unique<FontsPanel>(fonts / "Inter" / "Inter-Regular-Latin.ttf",
                                                      fonts / "upstream" / "JetBrainsMono-Regular.ttf");
              },
              true },
            { "controls",
              [fonts] { return std::make_unique<ControlsView>(fonts / "Inter" / "Inter-Regular-Latin.ttf"); }, false },
            { "animation",
              [images, fonts] {
                  return std::make_unique<AnimationView>(images / "spinner.gif",
                                                         fonts / "Inter" / "Inter-Regular-Latin.ttf");
              },
              true },
        };
    }

    // Ticks the Panel to a picture: settle() for a still one, 120 frames for an animated one. True when it settled.
    bool run(funkgui::HeadlessHost& host, bool animated)
    {
        if (animated)
        {
            host.tick(120);
            return true;
        }
        return host.settle(600) < 600;
    }

    // More than one colour in the frame as SoftRaster draws it.
    bool notBlank(const funkgui::PrimList& list)
    {
        const funkgui::Image img = funkgui::rasterise(list, funkgui::FontService::get().atlas(), 1);
        for (std::size_t i = 4; i + 3 < img.rgba.size(); i += 4)
            if (std::memcmp(&img.rgba[i], &img.rgba[0], 4) != 0)
                return true;
        return false;
    }

    void checkFrame(T::Probe& P, const std::string& key, const funkgui::PrimList& list)
    {
        P.eq(key + ".glyphs", list.missingGlyphs, 0);
        P.eq(key + ".images", list.missingImages, 0);
        P.eq(key + ".not_blank", notBlank(list), 1);
    }

    // Input everywhere: a grid of clicks, a drag, the wheel, keys, and a file dropped.
    void interact(funkgui::HeadlessHost& host, funkgui::Panel& panel)
    {
        const float w = static_cast<float>(panel.width()), h = static_cast<float>(panel.height());
        for (int iy = 1; iy <= 4; ++iy)
            for (int ix = 1; ix <= 5; ++ix)
            {
                const float x = w * static_cast<float>(ix) / 6.0f, y = h * static_cast<float>(iy) / 5.0f;
                host.move(x, y);
                host.click(x, y);
                host.tick(2);
            }
        host.drag(w * 0.1f, h * 0.2f, w * 0.3f, h * 0.15f);
        host.wheel(w * 0.5f, h * 0.5f, -1.0f);
        host.doubleClick(w * 0.2f, h * 0.2f);
        host.keys("tab,a,b,space,return,escape,left,backspace");
        funkgui::KeyEvent f5;
        f5.key = funkgui::Key::f5;
        panel.key(f5);
        host.dropFiles({ (examplesDir() / "images" / "assets" / "badge.png").string() }, w * 0.25f, h * 0.75f);
        host.tick(30);
    }
}

int main(int argc, char** argv)
{
    const funkgui::HeadlessGuiScope gui;                 // JUCE's GUI side, when there is JUCE: the atlas bakes there
    T::Probe P("fg.examples", "", argc, argv);

    for (const Example& ex : examples())
    {
        const std::string name = ex.name;

        // ---- At rest: both themes, dpi 1 and 2 ----------------------------------------------------------------------
        for (int theme = 0; theme < 2; ++theme)
            for (int dpi = 1; dpi <= 2; ++dpi)
            {
                const std::unique_ptr<funkgui::Panel> panel = ex.make();
                funkgui::HeadlessHost host(*panel, theme, static_cast<float>(dpi));
                const std::string key = name + ".t" + std::to_string(theme) + ".dpi" + std::to_string(dpi);
                P.eq(key + ".settled", run(host, ex.animated), 1);
                checkFrame(P, key, host.draw());
                if (theme == 0 && dpi == 1)
                {
                    const std::string png = "examples-" + name + ".png";
                    P.eq(name + ".png_written", host.writePng(png.c_str(), 2), 1);
                }
            }

        // ---- After input ------------------------------------------------------------------------------------------
        const std::unique_ptr<funkgui::Panel> panel = ex.make();
        funkgui::HeadlessHost host(*panel, 0, 2.0f);
        run(host, ex.animated);
        if (panel->resizable())
        {
            const int w = panel->width(), h = panel->height();
            P.eq(name + ".resize.taken", host.resize(w + 120, h + 80), 1);
            P.eq(name + ".resize.width", panel->width(), w + 120);
            P.eq(name + ".resize.height", panel->height(), h + 80);
            run(host, ex.animated);
            checkFrame(P, name + ".resize", host.draw());
        }
        interact(host, *panel);
        P.eq(name + ".input.settled", run(host, ex.animated), 1);
        checkFrame(P, name + ".input", host.draw());
    }

    // ---- The images example's drops: a picture is shown, a missing file says why ----------------------------------
    {
        ImagesPanel panel(examplesDir() / "images" / "assets");
        funkgui::HeadlessHost host(panel, 0, 1.0f);
        host.tick(2);
        const std::size_t before = host.draw().images.size();
        P.eq("images.drop.accepted",
             host.dropFiles({ (examplesDir() / "images" / "assets" / "badge.png").string() }, 100.0f, 450.0f), 1);
        host.tick(2);
        const funkgui::PrimList& shown = host.draw();
        P.eq("images.drop.drawn", shown.images.size() == before + 1, 1);
        P.eq("images.drop.no_missing_image", shown.missingImages, 0);
        host.dropFiles({ (examplesDir() / "images" / "assets" / "no-such-file.png").string() }, 100.0f, 450.0f);
        host.tick(2);
        P.eq("images.drop.refused_draws_nothing", host.draw().images.size(), static_cast<int64_t>(before));
        P.eq("images.drop.png_written", host.writePng("examples-images-dropped.png", 1), 1);
    }
    return P.finish();
}

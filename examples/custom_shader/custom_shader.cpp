// custom_shader: a fragment shader of your own, drawn in order with the rest of the frame. plasma.main.sc (beside this
// file) is compiled at build time by the build's shaderc (examples/CMakeLists.txt, funkgui_example_shader), embedded
// as bytes, and registered once at start with shaders::set. The Panel draws it three times with different params,
// under and over ordinary primitives.
//
// What to look at:
// - Canvas::shader(id, rect, params, n): a rectangle filled by the shader registered under `id`, with up to 16
//   floats it reads as u_params. It keeps its place in the order: what is drawn before is under it, what is drawn
//   after is over it, and a clip in force cuts it.
// - funkgui::shaders::set(id, binary, size, why) (gpu/ShaderLibrary.h, in main(): it needs FunkGui::gpu): registers
//   the compiled shader; `why` says what is wrong with one it refuses.
// - The shader animates with u_viewSize.w (the frame's seconds), so the Panel keeps wantsFullRate() true.
// - Without a GPU (HeadlessHost's PNGs, SoftRaster) a shader draw is a striped placeholder; in a browser, nothing.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/panel/Panel.h>

#include <cstdint>
#include <cstdio>
#include <vector>

class ShaderPanel final : public funkgui::Panel
{
public:
    static constexpr uint32_t kPlasma = 1;                           // the id main() registers the shader under

    void attach(funkgui::HostServices&) override {}
    int  width() const override { return 640; }
    int  height() const override { return 400; }
    void tick(float) override {}
    bool wantsFullRate() const override { return true; }             // the shader moves with the frame's clock

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        namespace type = funkgui::type;
        c.text("CUSTOM SHADER", 16.0f, 18.0f, type::kWordmark, th.ink100);
        c.text("PLASMA.MAIN.SC, COMPILED AT BUILD TIME, DRAWN BY CANVAS::SHADER", 16.0f, 40.0f, type::kCaption,
               th.ink52);

        // One large, rounded: the theme's accent and signal colours.
        const float big[11] = { rgb(th.accent, 0), rgb(th.accent, 1), rgb(th.accent, 2), 0.0f,
                                rgb(th.signal, 0), rgb(th.signal, 1), rgb(th.signal, 2), 0.0f,
                                1.0f, 16.0f, 1.0f };
        c.shader(kPlasma, { 16.0f, 68.0f, 380.0f, 300.0f }, big, 11);

        // Text over the shader: recorded after it, so drawn over it.
        c.rrect(32.0f, 316.0f, 172.0f, 36.0f, 8.0f, th.ground.withAlpha(0.75f));
        c.text("TEXT OVER THE SHADER", 118.0f, c.capCentreTop(334.0f, type::kCaption), type::kCaption, th.ink100,
               funkgui::Align::centre);

        // Two small ones with fixed colours, a different speed and scale.
        const float cool[11] = { 0.15f, 0.39f, 0.92f, 0.0f, 0.55f, 0.36f, 0.96f, 0.0f, 0.4f, 40.0f, 0.6f };
        const float warm[11] = { 0.96f, 0.62f, 0.04f, 0.0f, 0.94f, 0.27f, 0.27f, 0.0f, 2.0f, 6.0f, 2.0f };
        c.shader(kPlasma, { 412.0f, 68.0f, 212.0f, 140.0f }, cool, 11);
        c.shader(kPlasma, { 412.0f, 228.0f, 212.0f, 140.0f }, warm, 11);
        c.text("SLOW, ROUNDER", 518.0f, 214.0f, type::kMicro, th.ink32, funkgui::Align::centre);
        c.text("FAST, FINER", 518.0f, 374.0f, type::kMicro, th.ink32, funkgui::Align::centre);
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    static float rgb(funkgui::Col c, int channel)                    // a colour channel as the shader reads it, 0..1
    {
        const uint8_t v = channel == 0 ? c.r : channel == 1 ? c.g : c.b;
        return static_cast<float>(v) / 255.0f;
    }
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

#include <funkgui/gpu/ShaderLibrary.h>

#include <string>

#include "fs_plasma.bin.h"          // generated at build time: static const uint8_t fs_plasma[] (this platform's code)

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    ShaderPanel panel;
    funkgui::desktop::WindowOptions window;
    window.title = "FunkGui: a custom shader";
    if (app.open(panel, window) == nullptr)
    {
        std::fprintf(stderr, "custom_shader: %s\n", app.lastError().c_str());
        return 1;
    }
    std::string why;                                                 // once bgfx runs: the window is open
    if (!funkgui::shaders::set(ShaderPanel::kPlasma, fs_plasma, static_cast<uint32_t>(sizeof fs_plasma), why))
    {
        std::fprintf(stderr, "custom_shader: the shader was refused: %s\n", why.c_str());
        return 1;
    }
    return app.run();
}
#endif

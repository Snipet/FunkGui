// The browser check of a funkgui::ui::View on WebHost and WebGlSink (v0.29.0). Not a self-registered test (this file
// has no test line): node has neither a DOM nor WebGL. test/web/CMakeLists.txt builds it, in the `web` preset only,
// into <build>/test/web/{view.html, funkgui_web_view.js, funkgui_web_view.wasm}; tools/web/check-page.mjs <dir> --page
// view (CTest fg.web.view, label live) serves that directory on 127.0.0.1 and runs it in headless Chrome. Or serve it
// and open it:
//
//   python3 -m http.server 8137 --bind 127.0.0.1 --directory <build>/test/web      http://127.0.0.1:8137/view.html
//
// The verdict is the other pages' (test/web/host.cpp): document.title is "RUNNING" until the end, then "PASS" or
// "FAIL: <the first thing that failed>"; every line goes to console.log and to the page's <pre>; a failure of the
// page's own hooks (view.html) is part of the verdict. The View (Scene below, 480 x 320 logical px) holds the whole
// stack: styled boxes (a border, radii, a box shadow, opacity), a linear-gradient background, an image() of a picture
// made here, wrapped and ellipsised text, a scroll container, a canvas() element, a button, a text field. Text in a
// loaded face (the Inter subset of test/unit/text_fixtures.h, so text runs and the dynamic glyph atlas go through
// WebGlSink) is drawn by the canvas() element; the text() elements given font(inter) are drawn in the bundled face
// today (ui::Style::textStyle() does not carry Style::font into TextStyle::font: a fault of the ui layer, printed as a
// NOTE; once it is fixed the same frames hold their runs and are judged the same way). PASS means all of:
//
// 1. Pixels. At device pixel ratios 1, 1.25 and 2 (the capture pin uiScale; theme 0, zoom 100, dt 1/60 s), a WebHost
//    over a fresh Scene, driven by frame(), records a frame holding every kind above (a text run, no missing glyph,
//    bundled text, a gradient, a picture, a clip) and draws it; the frame read back from WebGL2 is within the sink
//    page's bounds of SoftRaster's image of the same recorded list (test/web/compare.h: no sample over kWorst 16, at
//    most 10 per mille over kTolerance 2, a gradient's edges allowed to tie by takeSeamTies' rule). So are the frames
//    after each step of 2 at ratio 2 (hovered, clicked, scrolled, focused).
// 2. Behaviour through DOM events dispatched at the canvas (ratio 2, frames driven by frame()): a pointermove over the
//    button hovers it (its hover style is what the next frame draws, read back from WebGL) and sets the canvas's CSS
//    cursor to the element's (pointer; text over the field; default elsewhere); a press and release clicks it (the
//    counter moves, the View rebuilds, the button's pixels change); a wheel over the scroll container scrolls it and
//    the listener prevents the page's scrolling, a wheel over a box that cannot scroll is left to the page; Tab focuses
//    the button with :focus-visible (its outline is drawn), Enter clicks it, Tab again focuses the text field.
// 3. What WebHost does not do for a View, asserted as it stands (web/WebHost.h): the View's logical size is fixed (a
//    window resize never calls Panel::resize, the canvas keeps its CSS size, even though a View is resizable());
//    Panel::keyUp is never called (no keyup listener); wantsTextInput()/textInputRect() are not read (no input element
//    is made for an input method; text comes from keydown's `key` alone, which the field gets as onTextInput); and
//    needsDraw() is not read: an idle View is drawn at the idle rate all the same (Panel.h "HeadlessHost and WebHost
//    draw whenever they are asked to").
// 4. The frame clock under start() (ratio 1, the browser's clock; bounds one-sided and loose, as host.cpp's): an idle
//    View is ticked at the idle rate (12 Hz) with needsDraw() false at every look; a pointermove during the idle wait
//    is drawn at once; an animating canvas() element (update() calls requestFrame()) takes the host to full rate and no
//    more than the cap; when it stops the host is back at the idle rate.

#include "compare.h"
#include "../unit/text_fixtures.h"

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/core/Theme.h>
#include <funkgui/panel/Input.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/text/TextStyle.h>
#include <funkgui/ui/Ui.h>
#include <funkgui/web/WebClock.h>
#include <funkgui/web/WebHost.h>

#include <emscripten/em_js.h>
#include <emscripten/em_macros.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui = funkgui::ui;
namespace web = funkgui::web;
using funkgui::Col;
using funkgui::Image;
using funkgui::PrimList;
using funkgui::Rect;
using funkgui::WebHost;
using funkgui::WebHostConfig;

// ---- the page's side of the check, in JavaScript -------------------------------------------------------------------
EM_JS_DEPS(funkgui_web_view_page_deps, "$UTF8ToString,$stringToUTF8");

EM_JS(void, fg_view_line, (const char* text), {
    const line = UTF8ToString(text);
    console.log(line);
    const pre = document.getElementById('funkgui-log');
    if (pre) pre.textContent += line + '\n';
});

EM_JS(void, fg_view_title, (const char* text), { document.title = UTF8ToString(text); });

EM_JS(void, fg_view_setup, (const char* selector), {
    globalThis.funkguiViewPage = { canvas: document.querySelector(UTF8ToString(selector)) };
});

EM_JS(void, fg_view_hook_failure, (char* out, int size), {
    stringToUTF8(String(globalThis.funkguiFailure || ""), out, size);
});

// A synthetic PointerEvent (the mouse, pointer id 1) on the canvas at (x, y) CSS px from its corner. Returns whether
// the default was prevented.
EM_JS(int, fg_view_pointer, (const char* type, double x, double y, int button, int buttons), {
    const canvas = globalThis.funkguiViewPage.canvas;
    const box = canvas.getBoundingClientRect();
    const event = new PointerEvent(UTF8ToString(type), {
        clientX: box.left + x, clientY: box.top + y, button: button, buttons: buttons, pointerId: 1,
        pointerType: "mouse", isPrimary: true, bubbles: true, cancelable: true });
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});

EM_JS(int, fg_view_wheel, (double x, double y, double deltaX, double deltaY), {
    const canvas = globalThis.funkguiViewPage.canvas;
    const box = canvas.getBoundingClientRect();
    const event = new WheelEvent("wheel", { clientX: box.left + x, clientY: box.top + y, deltaX: deltaX,
                                            deltaY: deltaY, deltaMode: 0, bubbles: true, cancelable: true });
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});

// A KeyboardEvent of `type` (keydown, keyup) with `key` on the canvas, shift when asked.
EM_JS(int, fg_view_key, (const char* type, const char* key, int shift), {
    const event = new KeyboardEvent(UTF8ToString(type), { key: UTF8ToString(key), shiftKey: shift !== 0,
                                                          bubbles: true, cancelable: true });
    globalThis.funkguiViewPage.canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});

EM_JS(void, fg_view_window_resize, (), { window.dispatchEvent(new Event("resize")); });

// The canvas: 0, 1 its style's width and height in px; 2, 3 its drawing buffer.
EM_JS(double, fg_view_canvas, (int what), {
    const canvas = globalThis.funkguiViewPage.canvas;
    switch (what) {
        case 0: return parseFloat(canvas.style.width);
        case 1: return parseFloat(canvas.style.height);
        case 2: return canvas.width;
        default: return canvas.height;
    }
});

EM_JS(void, fg_view_cursor, (char* out, int size), {
    stringToUTF8(String(globalThis.funkguiViewPage.canvas.style.cursor || ""), out, size);
});

// Elements a page could hand an input method (an <input>, a <textarea>, anything contenteditable).
EM_JS(int, fg_view_text_inputs, (), {
    return document.querySelectorAll("input, textarea, [contenteditable]").length;
});

EM_JS(double, fg_view_ratio, (), { return window.devicePixelRatio; });

namespace
{
    constexpr const char* kCanvas = "#funkgui-canvas";
    constexpr float  kDt = 1.0f / 60.0f;
    constexpr double kFrameMs = 1000.0 / 60.0;
    constexpr int    kW = 480, kH = 320;
    constexpr uint32_t kPicture = 0x00F0A001u;   // below media's ids (0x80000000 up)

    constexpr Col kButton{ 37, 99, 235, 255 }, kButtonHover{ 220, 38, 38, 255 };

    // ---- output -----------------------------------------------------------------------------------------------------
    std::string firstFailure;

    __attribute__((format(printf, 1, 2))) void say(const char* format, ...)
    {
        char text[1024];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        fg_view_line(text);
    }

    void fail(const std::string& why)
    {
        say("FAIL     %s", why.c_str());
        if (firstFailure.empty())
            firstFailure = why;
    }

    bool check(bool ok, const std::string& claim)
    {
        if (ok)
            say("ok       %s", claim.c_str());
        else
            fail("it is not true that " + claim);
        return ok;
    }

    void verdict()
    {
        char hook[512];
        fg_view_hook_failure(hook, static_cast<int>(sizeof hook));
        if (firstFailure.empty() && hook[0] != '\0')
            firstFailure = hook;
        if (firstFailure.empty())
        {
            say("VERDICT  PASS");
            fg_view_title("PASS");
        }
        else
        {
            say("VERDICT  FAIL: %s", firstFailure.c_str());
            fg_view_title(("FAIL: " + firstFailure).c_str());
        }
    }

    std::string num(double v)
    {
        char text[48];
        std::snprintf(text, sizeof text, "%.9g", v);
        return text;
    }

    std::string cursorNow()
    {
        char text[64];
        fg_view_cursor(text, static_cast<int>(sizeof text));
        return text;
    }

    bool near(const uint8_t* p, Col c, int tol = 3)
    {
        return std::abs(p[0] - c.r) <= tol && std::abs(p[1] - c.g) <= tol && std::abs(p[2] - c.b) <= tol;
    }

    // ---- the View ---------------------------------------------------------------------------------------------------
    uint16_t inter = 0;                          // the loaded face

    class Scene final : public ui::View
    {
    public:
        Scene() : ui::View(ui::ViewOptions{ kW, kH, 0, 0, true, 1.0f }) {}

        int   count = 0, builds = 0, keyUps = 0, resizes = 0, ticks = 0;
        std::string typed;
        bool  animate = false;
        float phase = 0.0f, lastDt = 0.0f, smallestDt = 1.0e9f;

        ui::Element build(ui::BuildContext&) override
        {
            ++builds;
            using ui::rgb;
            using ui::rgba;
            auto rowA = div().flex().gap(10).itemsStart();
            rowA.child(div().id("card").w(120).h(72).p(8).rounded(10).border(2, rgb(0x38bdf8)).bg(rgb(0x334155))
                           .shadow(0, 4, 12, rgba(0, 0, 0, 0.6f)).opacity(0.85f)
                           .child(text("Card in Inter").font(inter).textSize(13)));
            rowA.child(image(kPicture).id("pic").w(72).h(72).rounded(12).objectFit(ui::ObjectFit::cover));
            rowA.child(canvas([this](funkgui::Canvas& c, const Rect& r, const ui::PaintInfo& pi) { paint(c, r, pi); })
                           .id("draw").w(96).h(72));
            rowA.child(div().id("inc").px(12).py(8).rounded(6).bg(kButton)
                           .hover([](ui::Style& s) { s.bg(kButtonHover); })
                           .cursor(funkgui::Cursor::pointingHand).focusable()
                           .onClick([this] { ++count; })
                           .child(text("Clicked " + std::to_string(count)).font(inter).textSize(13)));

            auto rowB = div().flex().gap(10).itemsStart();
            rowB.child(text("Wrapped text in a loaded face: Inter, drawn as text runs by WebGlSink.")
                           .font(inter).textSize(12).w(180));
            rowB.child(text("A bundled line far too long to fit").nowrap().ellipsis().w(120).textSize(11));
            rowB.child(text("An Inter line far too long to fit").font(inter).nowrap().ellipsis().w(130)
                           .textSize(12));

            auto list = div().id("list").w(200).h(96).overflowScroll().border(1, rgb(0x475569)).rounded(6)
                            .bg(rgb(0x0b1220));
            for (int i = 0; i < 12; ++i)
                list.child(div().key(i).h(22).px(8).bg(i % 2 != 0 ? rgb(0x111827) : rgb(0x1f2937))
                               .child(text("Row " + std::to_string(i + 1)).textSize(11)));
            auto rowC = div().flex().gap(10).itemsStart();
            rowC.child(std::move(list));
            rowC.child(div().id("field").w(140).h(28).px(6).rounded(4).border(1, rgb(0x64748b)).bg(rgb(0x0f172a))
                           .cursor(funkgui::Cursor::text).textInput().caretRect(Rect{ 6.0f, 4.0f, 1.0f, 20.0f })
                           .onTextInput([this](const ui::TextInputEvent& e) { typed += e.utf8(); })
                           .onKeyUp([this] { ++keyUps; })
                           .child(text(typed.empty() ? std::string("type here") : typed).font(inter).textSize(12)));

            return div().sizeFull().p(12).gap(10)
                .bg(funkgui::Gradient::linear(160.0f, rgb(0x0f172a), rgb(0x1e3a5f)))
                .textColor(rgb(0xe2e8f0))
                .child(std::move(rowA))
                .child(std::move(rowB))
                .child(std::move(rowC));
        }

        void update(float) override
        {
            if (animate)
                requestFrame();
        }

        void tick(float dt) override
        {
            ++ticks;
            lastDt = dt;
            smallestDt = std::min(smallestDt, dt);
            if (animate)
                phase += dt;
            ui::View::tick(dt);
        }

        void resize(int w, int h) override
        {
            ++resizes;
            ui::View::resize(w, h);
        }

    private:
        void paint(funkgui::Canvas& c, const Rect& r, const ui::PaintInfo& pi)
        {
            const Col panel{ 15, 23, 42, static_cast<uint8_t>(std::lround(255.0f * pi.opacity)) };
            c.rrect(r.x, r.y, r.w, r.h, 8.0f, panel, 1.0f, Col{ 148, 163, 184, 255 });
            float xs[24], ys[24];
            for (int i = 0; i < 24; ++i)
            {
                xs[i] = r.x + 6.0f + (r.w - 12.0f) * static_cast<float>(i) / 23.0f;
                ys[i] = r.y + r.h * 0.5f + std::sin(static_cast<float>(i) * 0.5f + phase * 4.0f) * r.h * 0.3f;
            }
            c.polyline(xs, ys, 24, 1.5f, Col{ 250, 204, 21, 255 });
            c.disc(r.x + 12.0f + std::fmod(phase * 40.0f, r.w - 24.0f), r.y + r.h - 10.0f, 5.0f,
                   Col{ 34, 197, 94, 255 });
            // Loaded-face text drawn by the callback itself: a text run (and the dynamic atlas) from inside a View,
            // whatever the ui layer does with Style::font (see sceneComplete).
            funkgui::TextStyle ts;
            ts.px = 14.0f;
            ts.font = inter;
            c.text("Inter, canvas()", r.x + 6.0f, r.y + 4.0f, ts, Col{ 226, 232, 240, 255 });
        }
    };

    // A picture made in code: a 16 x 16 two-colour checker with a diagonal.
    void registerPicture()
    {
        std::vector<uint8_t> px(16u * 16u * 4u);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
            {
                uint8_t* p = &px[(static_cast<size_t>(y) * 16u + static_cast<size_t>(x)) * 4u];
                const bool diag = x == y || x == 15 - y;
                const bool dark = ((x / 4) + (y / 4)) % 2 != 0;
                p[0] = diag ? 250 : (dark ? 124 : 236);
                p[1] = diag ? 204 : (dark ? 58 : 72);
                p[2] = diag ? 21 : (dark ? 237 : 153);
                p[3] = 255;
            }
        funkgui::images::set(kPicture, 16, 16, px.data());
    }

    // ---- the hosts ------------------------------------------------------------------------------------------------
    double stamp = 1000.0;

    WebHostConfig pinned(float scale)
    {
        WebHostConfig c;
        c.canvasSelector = kCanvas;
        c.capture.fixedDt = kDt;
        c.capture.uiScale = scale;
        c.capture.uiTheme = 0;
        c.capture.uiZoom = 100;
        return c;
    }

    WebHost::FrameResult frame(WebHost& host)
    {
        stamp += kFrameMs;
        return host.frame(stamp);
    }

    // The frame the host last drew, read back, against SoftRaster's image of the list it recorded. Returns WebGL's.
    Image pixelsMatch(const std::string& label, WebHost& host)
    {
        const PrimList& list = host.lastFrame();
        const Image soft = funkgui::rasterise(list, funkgui::FontService::get().atlas(), 1);
        const Image gl = host.sink().readPixels();
        Image judged = gl;
        const size_t ties = fgweb::takeSeamTies(judged, soft);
        const fgweb::Diff d = fgweb::compare(judged, soft);
        const double tiesPerMille = d.samples > 0 ? static_cast<double>(ties) * 1000.0 / static_cast<double>(d.samples)
                                                  : 0.0;
        const size_t drawn = fgweb::drawnPixels(gl, list.info.clear);
        say("         %s: %d x %d px, %zu prims, %zu text runs (%zu glyphs), %zu gradients, %zu pictures; %zu ties "
            "(%.3f per mille)", label.c_str(), gl.w, gl.h, list.prims.size(), list.textRuns.size(),
            list.runGlyphs.size(), list.gradients.size(), list.images.size(), ties, tiesPerMille);
        say("         %s: %s", label.c_str(), fgweb::describe(d).c_str());
        check(fgweb::within(d) && tiesPerMille <= fgweb::kTiesPerMille && drawn > 0,
              label + ": WebGL through the host is within the sink page's bounds of SoftRaster (largest channel "
                  "difference " + std::to_string(d.worst) + ", " + num(fgweb::overPerMille(d)) + " per mille over "
                  + std::to_string(fgweb::kTolerance) + ")");
        return gl;
    }

    // Every element the scene is meant to hold is in the frame. The canvas() element draws one label in Inter itself;
    // the elements given font(inter) would add runs of their own, but ui::Style::textStyle() drops Style::font today
    // (it never sets TextStyle::font: they are measured and drawn in the bundled face), so that is a note, not a
    // claim, until the ui layer carries the font through.
    void sceneComplete(const std::string& label, const PrimList& list)
    {
        size_t bundledText = 0;
        for (const funkgui::Prim& p : list.prims)
            bundledText += static_cast<int>(p.d2[2] + 0.5f) == 1 ? 1u : 0u;
        check(!list.textRuns.empty() && !list.runGlyphs.empty() && bundledText > 0 && list.missingGlyphs == 0
                  && list.gradients.size() >= 1 && list.images.size() == 1 && list.missingImages == 0,
              label + ": the frame holds text runs in Inter (" + std::to_string(list.textRuns.size()) + " runs, "
                  + std::to_string(list.runGlyphs.size()) + " glyphs), bundled text (" + std::to_string(bundledText)
                  + " glyphs), " + std::to_string(list.gradients.size()) + " gradient(s), "
                  + std::to_string(list.images.size()) + " picture(s), and no missing glyph ("
                  + std::to_string(list.missingGlyphs) + ") or picture");
        if (list.runGlyphs.size() <= std::string("Inter,canvas()").size())
            say("NOTE     %s: only the canvas() element's label is a text run (%zu glyphs): text() elements given "
                "font(id) are drawn in the bundled face (ui::Style::textStyle() leaves TextStyle::font 0)",
                label.c_str(), list.runGlyphs.size());
        else
            say("NOTE     %s: text() elements given font(id) are drawn as text runs too (%zu glyphs in runs)",
                label.c_str(), list.runGlyphs.size());
    }

    // ---- 1. pixels at three ratios ------------------------------------------------------------------------------------
    void pixels()
    {
        for (const float scale : { 1.0f, 1.25f, 2.0f })
        {
            const std::string label = "ratio " + num(scale);
            Scene v;
            WebHost host(v, pinned(scale));
            if (!check(host.ok(), label + ": the host has a WebGL2 context (" + std::string(host.error()) + ")"))
                return;
            const WebHost::FrameResult r1 = frame(host);
            const WebHost::FrameResult r2 = frame(host);
            const int bw = static_cast<int>(std::lround(kW * scale)), bh = static_cast<int>(std::lround(kH * scale));
            check(r1.submitted && r2.submitted && v.builds == 1 && host.lastFrame().info.dpi == static_cast<float>(bh) / kH
                      && fg_view_canvas(2) == bw && fg_view_canvas(3) == bh,
                  label + ": two frames drawn from one build, the buffer " + std::to_string(bw) + " x "
                      + std::to_string(bh) + ", dpi " + num(host.lastFrame().info.dpi));
            sceneComplete(label, host.lastFrame());
            pixelsMatch(label, host);
        }
    }

    // ---- 2 and 3. behaviour through DOM events, and what the host does not do -----------------------------------
    void behaviour()
    {
        Scene v;
        WebHost host(v, pinned(2.0f));
        frame(host);
        const Image rest = host.sink().readPixels();
        const Rect inc = v.bounds("inc"), list = v.bounds("list"), field = v.bounds("field"), card = v.bounds("card");
        say("         the button at %s, %s (%s x %s), the list at %s, %s, the field at %s, %s",
            num(inc.x).c_str(), num(inc.y).c_str(), num(inc.w).c_str(), num(inc.h).c_str(), num(list.x).c_str(),
            num(list.y).c_str(), num(field.x).c_str(), num(field.y).c_str());
        const auto at = [](const Image& im, float lx, float ly) {
            const int x = static_cast<int>(lx * 2.0f), y = static_cast<int>(ly * 2.0f);
            return &im.rgba[(static_cast<size_t>(y) * static_cast<size_t>(im.w) + static_cast<size_t>(x)) * 4u];
        };
        // The button's own colour at rest, left of its label.
        const float px = inc.x + 4.0f, py = inc.y + inc.h * 0.5f;
        check(near(at(rest, px, py), kButton), "at rest the button is drawn in its colour");

        // Hover: the pointer over the button.
        fg_view_pointer("pointermove", inc.centreX(), inc.centreY(), 0, 0);
        frame(host);
        const funkgui::ui::Style* s = v.computedStyle("inc");
        const Image hovered = host.sink().readPixels();
        check(v.isHovered("inc") && s != nullptr && s->visual.background.r == kButtonHover.r
                  && near(at(hovered, px, py), kButtonHover) && cursorNow() == "pointer",
              "a pointermove over the button hovers it: its hover style is drawn (read back from WebGL) and the "
              "canvas's CSS cursor is '" + cursorNow() + "'");
        pixelsMatch("hovered", host);
        fg_view_pointer("pointermove", field.centreX(), field.centreY(), 0, 0);
        const std::string overField = cursorNow();
        fg_view_pointer("pointermove", 470.0f, 310.0f, 0, 0);
        const std::string overGround = cursorNow();
        check(overField == "text" && overGround == "default",
              "the cursor follows the element under the pointer: '" + overField + "' over the field, '" + overGround
                  + "' over the background");

        // Click: a press and a release over the button.
        fg_view_pointer("pointermove", inc.centreX(), inc.centreY(), 0, 0);
        frame(host);
        const Image before = host.sink().readPixels();
        const int buildsBefore = v.builds;
        fg_view_pointer("pointerdown", inc.centreX(), inc.centreY(), 0, 1);
        fg_view_pointer("pointerup", inc.centreX(), inc.centreY(), 0, 0);
        frame(host);
        const Image clicked = host.sink().readPixels();
        const size_t changed = fgweb::changedPixels(before, clicked, static_cast<int>(inc.x * 2.0f),
                                                    static_cast<int>(inc.y * 2.0f),
                                                    static_cast<int>(inc.right() * 2.0f) + 1,
                                                    static_cast<int>(inc.bottom() * 2.0f) + 1);
        check(v.count == 1 && v.builds == buildsBefore + 1 && changed > 0,
              "a press and release over the button click it: the counter is " + std::to_string(v.count)
                  + ", the View rebuilt once, and " + std::to_string(changed) + " px of the button changed");
        pixelsMatch("clicked", host);

        // The wheel: over the list it scrolls and the page does not; over the card it is the page's.
        const int prevented = fg_view_wheel(list.centreX(), list.centreY(), 0.0, 60.0);
        frame(host);
        const float scrolled = v.scrollOffset("list").y;
        check(prevented == 1 && scrolled > 0.0f,
              "a wheel over the scroll container scrolls it (" + num(scrolled) + " px) and prevents the page's "
              "scrolling");
        pixelsMatch("scrolled", host);
        const int cardWheel = fg_view_wheel(card.centreX(), card.centreY(), 0.0, 60.0);
        check(cardWheel == 0, "a wheel over a box that cannot scroll is left to the page (not prevented)");

        // The keyboard: Tab focuses the button (focus-visible: its outline), Enter clicks it, Tab moves on. The click
        // above focused the button (a press focuses the nearest focusable element): a press on the background clears it.
        fg_view_pointer("pointermove", 470.0f, 310.0f, 0, 0);
        fg_view_pointer("pointerdown", 470.0f, 310.0f, 0, 1);
        fg_view_pointer("pointerup", 470.0f, 310.0f, 0, 0);
        frame(host);
        check(v.focusedId().empty() && v.count == 1, "a press on the background clears the focus the click gave");
        const Image unfocused = host.sink().readPixels();
        const int tab = fg_view_key("keydown", "Tab", 0);
        frame(host);
        const Image focused = host.sink().readPixels();
        const size_t ring = fgweb::changedPixels(unfocused, focused, static_cast<int>((inc.x - 6.0f) * 2.0f),
                                                 static_cast<int>((inc.y - 6.0f) * 2.0f),
                                                 static_cast<int>((inc.right() + 6.0f) * 2.0f),
                                                 static_cast<int>((inc.bottom() + 6.0f) * 2.0f));
        check(tab == 1 && v.focusedId() == "inc" && v.isFocusVisible("inc") && ring > 0,
              "Tab focuses the button with :focus-visible (the keydown's default prevented; " + std::to_string(ring)
                  + " px of its outline drawn)");
        pixelsMatch("focused", host);
        const int enter = fg_view_key("keydown", "Enter", 0);
        frame(host);
        check(enter == 1 && v.count == 2, "Enter clicks the focused button: the counter is " + std::to_string(v.count));
        fg_view_key("keydown", "Tab", 0);
        frame(host);
        check(v.focusedId() == "field" && v.wantsTextInput(),
              "Tab again focuses the text field, and the View answers wantsTextInput() true");

        // 3. What WebHost does with text input: keydown's `key` is the text; nothing else.
        const Rect caret = v.textInputRect();
        const int typedA = fg_view_key("keydown", "a", 0);
        fg_view_key("keyup", "a", 0);
        const int typedB = fg_view_key("keydown", "B", 1);
        fg_view_key("keyup", "B", 1);
        frame(host);
        check(typedA == 1 && typedB == 1 && v.typed == "aB",
              "typed keys reach the focused field as onTextInput from keydown's key ('" + v.typed + "')");
        check(v.keyUps == 0, "keyup is not delivered: WebHost has no keyup listener, so Panel::keyUp and onKeyUp never "
                             "run (" + std::to_string(v.keyUps) + " calls)");
        check(fg_view_text_inputs() == 0,
              "wantsTextInput() and textInputRect() (" + num(caret.x) + ", " + num(caret.y) + ", " + num(caret.w) + " x "
                  + num(caret.h) + ") are not read: no input element is made for an input method");

        // 3. Size: fixed, whatever the View says.
        fg_view_window_resize();
        frame(host);
        frame(host);
        const ui::Size size = v.viewSize();
        check(v.resizable() && v.resizes == 0 && size.w == kW && size.h == kH && fg_view_canvas(0) == kW
                  && fg_view_canvas(1) == kH,
              "a window resize leaves a resizable View at its logical size: no Panel::resize call ("
                  + std::to_string(v.resizes) + "), the View " + num(size.w) + " x " + num(size.h)
                  + ", the canvas " + num(fg_view_canvas(0)) + " x " + num(fg_view_canvas(1)) + " CSS px");

        // 3. needsDraw(): an idle View says false, and the host draws all the same.
        const uint32_t framesBefore = host.diagnostics().frames;
        const WebHost::FrameResult idle = frame(host);
        check(!v.needsDraw() && idle.submitted && host.diagnostics().frames == framesBefore + 1,
              "an idle View answers needsDraw() false and WebHost draws the frame all the same");
    }

    // ---- 4. the clock -------------------------------------------------------------------------------------------------
    struct Clock
    {
        std::unique_ptr<Scene>   view;
        std::unique_ptr<WebHost> host;
        int    stage = 0;
        double stageStart = 0.0;
        int    ticksAt = 0;
        uint32_t framesAt = 0;
        int    looks = 0, looksIdle = 0, attempts = 0;
    };
    Clock clk;

    constexpr double kPollMs = 10.0, kStageTimeoutMs = 6000.0, kNudgedWithinMs = 50.0;

    void enter(int stage)
    {
        clk.stage = stage;
        clk.stageStart = emscripten_performance_now();
        clk.ticksAt = clk.view->ticks;
        clk.framesAt = clk.host->diagnostics().frames;
        clk.looks = clk.looksIdle = 0;
    }

    void clockStep(void*)
    {
        Scene& v = *clk.view;
        const double elapsed = emscripten_performance_now() - clk.stageStart;
        const int ticked = v.ticks - clk.ticksAt;
        const uint32_t drawn = clk.host->diagnostics().frames - clk.framesAt;
        bool next = true;
        switch (clk.stage)
        {
            case 0:                                  // warm-up: the first frames build and draw the View
                if (ticked < 3 && elapsed < kStageTimeoutMs)
                    break;
                check(ticked >= 3 && v.builds == 1, "started, the clock draws the View (built once)");
                v.smallestDt = 1.0e9f;
                enter(1);
                break;
            case 1:                                  // idle
                ++clk.looks;
                clk.looksIdle += !v.needsDraw() && !v.wantsFullRate() ? 1 : 0;
                if (elapsed < 1000.0)
                    break;
                check(ticked >= 3 && static_cast<double>(ticked) <= elapsed / web::FrameCadence::kIdleMinMs + 2.0
                          && static_cast<double>(v.smallestDt) * 1000.0 >= web::FrameCadence::kIdleMinMs - 0.01,
                      "an idle View is ticked at the idle rate: " + std::to_string(ticked) + " frames in "
                          + num(elapsed) + " ms (12 Hz would be " + num(elapsed * 0.012) + "), none sooner than "
                          + num(static_cast<double>(v.smallestDt) * 1000.0) + " ms after the one before");
                check(clk.looksIdle == clk.looks && drawn == static_cast<uint32_t>(ticked),
                      "with needsDraw() false at every look (" + std::to_string(clk.looksIdle) + " of "
                          + std::to_string(clk.looks) + "), and WebHost still draws each of them (" + std::to_string(drawn)
                          + " drawn): it does not skip unchanged frames");
                clk.attempts = 0;
                enter(2);
                break;
            case 2:                                  // wait for an idle frame, then hover the button
            {
                if (ticked == 0 && elapsed < kStageTimeoutMs)
                    break;
                const Rect inc = v.bounds("inc");
                const float dx = (clk.attempts % 2 != 0) ? 2.0f : 0.0f;
                fg_view_pointer("pointermove", inc.centreX() + dx, inc.centreY(), 0, 0);
                ++clk.attempts;
                enter(3);
                break;
            }
            case 3:                                  // the frame the hover caused
            {
                if (ticked == 0 && elapsed < kStageTimeoutMs)
                    break;
                const bool seen = ticked > 0 && static_cast<double>(v.lastDt) * 1000.0 < kNudgedWithinMs;
                if (!seen && clk.attempts < 8)
                {
                    enter(2);
                    break;
                }
                check(seen && v.isHovered("inc"),
                      "a hover during the idle wait is drawn at once: a frame " + num(v.lastDt * 1000.0)
                          + " ms after the one before, where the idle wait alone lasts "
                          + num(web::FrameCadence::kIdleWaitMs) + " ms (attempt " + std::to_string(clk.attempts) + ")");
                v.animate = true;                    // the canvas() element moves from the next tick on
                enter(4);
                break;
            }
            case 4:                                  // the first animated frame
                if (ticked < 2 && elapsed < kStageTimeoutMs)
                    break;
                enter(5);
                break;
            case 5:                                  // full rate, capped
                if (elapsed < 700.0)
                    break;
                check(ticked >= 12 && static_cast<double>(ticked) <= elapsed / web::FrameCadence::kFullMinMs + 2.0
                          && v.wantsFullRate() && clk.host->lastFrame().info.fullRate,
                      "an animating canvas() element (update() asks requestFrame()) takes the host to full rate and "
                      "no more than the cap: " + std::to_string(ticked) + " frames in " + num(elapsed)
                          + " ms (60 Hz would be " + num(elapsed * 0.06) + ")");
                v.animate = false;
                enter(6);
                break;
            case 6:                                  // settle: the frame after the last request
                if (elapsed < 200.0)
                    break;
                v.smallestDt = 1.0e9f;
                enter(7);
                break;
            case 7:                                  // idle again
                if (elapsed < 1000.0)
                    break;
                check(!v.wantsFullRate() && ticked >= 3
                          && static_cast<double>(ticked) <= elapsed / web::FrameCadence::kIdleMinMs + 2.0,
                      "when it stops the host is back at the idle rate: " + std::to_string(ticked) + " frames in "
                          + num(elapsed) + " ms");
                clk.host->stop();
                clk.host.reset();
                clk.view.reset();
                next = false;
                verdict();
                break;
            default: next = false; break;
        }
        if (next)
            emscripten_set_timeout(clockStep, kPollMs, nullptr);
    }

    void clockStart()
    {
        clk.view = std::make_unique<Scene>();
        WebHostConfig config = pinned(1.0f);
        config.capture.fixedDt = 0.0f;               // the browser's clock
        clk.host = std::make_unique<WebHost>(*clk.view, std::move(config));
        clk.host->start();
        enter(0);
        emscripten_set_timeout(clockStep, kPollMs, nullptr);
    }

    void run()
    {
        fg_view_setup(kCanvas);
        say("funkgui::ui: a View on WebHost against SoftRaster (device pixel ratio of the page %s)",
            num(fg_view_ratio()).c_str());
        funkgui::FontService& fonts = funkgui::FontService::get();
        std::string why;
        inter = funkgui::fonts::load({ text_fixtures::latinTtf, sizeof text_fixtures::latinTtf }, "inter", &why);
        if (!check(fonts.atlas().baked() && fonts.ok() && inter != 0,
                   "the bundled atlas is baked and the Inter subset loads (" + why + ")"))
        {
            verdict();
            return;
        }
        registerPicture();
        pixels();
        if (!firstFailure.empty() && firstFailure.find("WebGL2 context") != std::string::npos)
        {
            verdict();
            return;
        }
        behaviour();
        clockStart();                                // continues in clockStep, then the verdict
    }
}

int main()
{
    run();
    return 0;
}

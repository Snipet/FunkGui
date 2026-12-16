// The browser check of FunkGui::web (v0.12.0; FCompressor ADR-93, docs/sprints/web-b.md G-C). Not a self-registered
// test (this file has no test line): node has no WebGL, so nothing under `verify` can draw with WebGlSink.
// test/web/CMakeLists.txt builds this, in the `web` preset only, into <build>/test/web/{index.html,
// funkgui_web_page.js, funkgui_web_page.wasm}; tools/web/check-page.mjs (CTest fg.web.page, label live) serves that
// directory on 127.0.0.1 and runs it in headless Chrome. Or serve it and open it:
//
//   python3 -m http.server 8137 --bind 127.0.0.1 --directory <build>/test/web      http://127.0.0.1:8137/index.html
//
// The verdict is machine-readable and exact about what ran: document.title is "RUNNING" until the end, then "PASS" or
// "FAIL: <the first thing that failed>"; every line goes to console.log and to the page's <pre>. A failure of the
// page's own hooks (index.html: an uncaught error, an unhandled rejection, an abort) is kept and is part of the
// verdict as a failed check is: no PASS replaces it. PASS means all of:
//
// 1. The atlas is the committed bake (FontService, baked from the embedded face).
// 2. A sink on a selector that names no canvas, on a malformed selector and on a canvas that cannot give a WebGL2
//    context (it already holds a 2D one: the nearest a page gets to a browser without WebGL2) reports !ok() with a
//    reason, and submit() refuses; nothing throws or aborts.
// 3. The sink on the page's canvas is ok(): the context was created with the attributes asked for (no alpha, no
//    antialias, no depth, no stencil), the program compiled and linked, the buffer and the atlas texture were built.
//    A second sink on that canvas while the first is alive is refused like those of 2, and the first is left as it
//    was: every frame below is the first sink's, and so is the recovery of 6, which needs the listeners it registered.
// 4. Per case (a theme and a dpi: 1, 1.25, 2), one frame holding primitives of all four kinds (rrect, text, segment,
//    area) and real text from the atlas is drawn by WebGlSink, read back, and compared with SoftRaster's image of the
//    same PrimList at one sample per pixel: the largest channel difference, where it is, the count of samples over
//    kTolerance and the whole distribution are printed, and the frame passes when no sample differs by more than
//    kWorst and at most kOverPerMille per mille of them by more than kTolerance. Each kind is then drawn alone and
//    compared the same way, and must have changed pixels on the canvas, so no kind can be missing behind another.
//    Then the hard edges, which only a clip makes (below): a clip whose edges lie on pixel centres is filled in the
//    same columns as SoftRaster's, and a scrolled list at a dpi that puts its clip's top edge on pixel centres
//    (1.5625) is within the same bounds of SoftRaster once the clip's y edges went through Canvas::snapY.
// 5. WEBGL_lose_context takes the context: the sink sees the loss (lost(), !ok(), submit() == Result::lost, no frame
//    counted, nothing to read back).
// 6. The context is restored: the sink rebuilt its program, buffer and texture (restoreCount() == 1, ok()), and every
//    case draws again, within the same bounds of SoftRaster and byte for byte what it drew before the loss.
// 7. The sink is destroyed and a new one on the same canvas draws the first case byte for byte again.
//
// v0.20.0, pictures (Canvas::image): the scene of 4 also holds four image draws (a 2 x 2 checker scaled up, rounded
// and translucent; a 64 x 64 one-texel checker shown small enough to sample a coarser level; a pill-shaped uv crop; a
// half-opaque picture under a clip on device pixels), so every frame above compares them with SoftRaster too, and the
// restore of 6 proves the textures come back. After the hard edges, a picture replaced under its id is drawn in its new
// pixels and a removed one draws nothing, both within the same bounds of SoftRaster (which reads the same registry).
//
// v0.29.0, text runs (Canvas::text in a loaded face; canvas/PrimList.h TextRun): after the gradients, per case a frame
// of labels in Inter (test/unit/text_fixtures.h) over boxes, with a fallback face (CFF), bundled text, a gradient and a
// run cut by a clip whose y edges lie on device pixels, compared with SoftRaster within the same bounds; then the same
// frames with glyphs the atlas did not hold yet, so the sink's partial upload (after the first frame's whole one) is
// drawn too. The labels are as sparse as the first frames' text: text is where SwiftShader's filtering differs from
// SoftRaster's by a level or two most, so a frame dense with it passes 10 per mille over the tolerance whatever the face
// (36 labels at dpi 1, 2026-12-16: 16.9 per mille in the bundled face, 11.9 in Inter). The page prints this scene in
// the bundled face once, for scale, unjudged.
//
// v0.29.0, gradients and shadows (Canvas::gradient, Canvas::shadow): after the pictures, per case a frame of ten
// gradient draws (every kind and spread, hard and translucent stops, one and four radii, a clip) among primitives, a
// shadow, text and a picture, then the gradient draws alone, each compared with SoftRaster within the same bounds once
// the ties on a gradient's own edges (hard stops, repeat seams, a conic's start through a pixel centre) are set aside
// by takeSeamTies' rule. Measured on ANGLE/SwiftShader (Chromium, Linux, 2026-12-16): largest difference 4 (dpi 1),
// 3 (1.25), 5 (2); at most 1.41 per mille over 2 (dpi 2); ties 33 samples at dpi 1 (0.057 per mille), 0 at 1.25,
// 123 at dpi 2 (0.053 per mille), all on hard stops and seams. Not yet measured on Metal.
//
// v0.29.0 (FIX-GPU): after the text runs, a frame of them kept and submitted again after the glyph atlas was rebuilt
// draws its runs as nothing and counts each in staleTextRuns(), as fonts::generation() changes; at the end, a sink
// built with its gradient program refused (WebGlSink::refuseGradientProgramForTesting: a fragment shader that does not
// compile) is still ok(), says why in gradientError(), draws the first case byte for byte as the first sink did, and
// draws the gradients' scene byte for byte as the same scene without its gradients, counting each in
// gradientsNotDrawn().
//
// v0.29.0, gradient runs (web/WebGlSink.h; opt-in): last, a new sink is off by default (60 consecutive gradients: 60
// calls, byte for byte as off); then it draws the gradients' scene and runs of 60 and 600
// consecutive gradient draws per case, batched (the scene with always: its runs are shorter than automatic's 8) and
// unbatched (GradientBatching::off): the same pixels within 1 but for
// at most 0.5 per mille of seam samples, one draw call for the 60, three for the 600; a sink built with the batched
// program refused draws one call per gradient, byte for byte the reference.
//
// The bounds are measured, not derived. SoftRaster evaluates in float on the CPU and rounds a frame once at the end; a
// GPU rounds to 8 bits after every primitive, interpolates the varyings itself, filters the atlas with fixed-point
// weights and has its own sqrt, inversesqrt and pow. Measured with Chrome 154 on an Apple M5 (2026-10-01), all frames:
//   ANGLE on Metal (the GPU)             largest difference 1; none over 2; at most 0.5 % of the samples differ by 1
//   ANGLE on SwiftShader (software)      largest difference 8 (text), 6 (segment, area), 1 (rrect); at most 5.1 per
//                                        mille of a frame's samples over 2 (text alone at dpi 1)
// (the snapped list of 4, a 1500 x 1000 frame: 1 on Metal, 5 on SwiftShader with 0.13 per mille over 2).
// kTolerance 2 is the small tolerance the count is taken over; kWorst 16 is twice the largest difference seen and
// kOverPerMille 10 twice the largest share, so both renderers pass with room, and anything that is wrong rather than
// rounded fails: a missing glyph, another blend or filter, a frame one pixel off (the tie below moved 225 pixels by
// 26 levels when the scene's clip lay on pixel centres).
//
// One difference is outside those bounds, and it is WebGlSink's stated rule (web/WebGlSink.h), not a defect the page
// looks for: the fill rule where a hard quad edge passes exactly through pixel centres. A quad has such an edge only
// where a clip cut it: no primitive has a hard edge of its own in y (an AREA column has them in x, where the rules
// agree). Metal, and SoftRaster with it, give the tied row to the quad whose top edge it is; WebGL's window is y-up,
// and gives it to the quad whose bottom edge it is, so a clip edge on pixel centres in y is filled one row further
// down. What the header promises is checked: x agrees at a tie, and a clip whose y edges lie on device pixels matches
// (the scene's clip is on one at every dpi of kCases; the list's is put on one by Canvas::snapY at a dpi where whole
// logical px are not). What it does not promise is printed as a note with the rows that moved: the same clips with
// their y edges left on pixel centres.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Images.h>
#include <funkgui/canvas/Prim.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/Fonts.h>
#include <funkgui/web/WebGlSink.h>

#include "../unit/text_fixtures.h"

#include <emscripten/em_js.h>
#include <emscripten/em_macros.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using funkgui::Canvas;
using funkgui::Col;
using funkgui::FrameInfo;
using funkgui::Image;
using funkgui::Prim;
using funkgui::PrimList;
using funkgui::Theme;
using funkgui::WebGlSink;

// ---- the page's side of the check, in JavaScript -------------------------------------------------------------------
EM_JS_DEPS(funkgui_web_page_deps, "$UTF8ToString,$stringToUTF8");

EM_JS(void, fg_page_line, (const char* text), {
    const line = UTF8ToString(text);
    console.log(line);
    const pre = document.getElementById('funkgui-log');
    if (pre) pre.textContent += line + '\n';
});

EM_JS(void, fg_page_title, (const char* text), { document.title = UTF8ToString(text); });

// The failure the page's own hooks kept (index.html), "" when there is none.
EM_JS(void, fg_page_hook_failure, (char* out, int size), {
    stringToUTF8(String(globalThis.funkguiFailure || ""), out, size);
});

// Counts the context events of the canvas (after the sink's own listeners: it registered first).
EM_JS(void, fg_page_watch, (const char* selector), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const page = globalThis.funkguiPage = { canvas: canvas, lost: 0, restored: 0, ext: null };
    canvas.addEventListener('webglcontextlost', () => { page.lost++; });
    canvas.addEventListener('webglcontextrestored', () => { page.restored++; });
});

EM_JS(int, fg_page_lost_events, (), { return globalThis.funkguiPage.lost; });
EM_JS(int, fg_page_restored_events, (), { return globalThis.funkguiPage.restored; });

// The context the sink made (a canvas has one), described into `out`; 0 when there is none.
EM_JS(int, fg_page_context_text, (char* out, int size), {
    const gl = globalThis.funkguiPage.canvas.getContext('webgl2');
    if (!gl) return 0;
    const info = gl.getExtension('WEBGL_debug_renderer_info');
    const renderer = info ? gl.getParameter(info.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
    stringToUTF8(gl.getParameter(gl.VERSION) + '; ' + gl.getParameter(gl.SHADING_LANGUAGE_VERSION) + '; ' + renderer,
                 out, size);
    return 1;
});

// Its attributes as the browser reports them: bit 0 alpha, 1 antialias, 2 depth, 3 stencil; -1 with no context.
EM_JS(int, fg_page_context_attributes, (), {
    const gl = globalThis.funkguiPage.canvas.getContext('webgl2');
    const a = gl && gl.getContextAttributes();
    if (!a) return -1;
    return (a.alpha ? 1 : 0) | (a.antialias ? 2 : 0) | (a.depth ? 4 : 0) | (a.stencil ? 8 : 0);
});

// WEBGL_lose_context on that context: 1 when the loss was forced, 0 when the extension is missing.
EM_JS(int, fg_page_lose, (), {
    const page = globalThis.funkguiPage;
    const gl = page.canvas.getContext('webgl2');
    page.ext = gl && gl.getExtension('WEBGL_lose_context');
    if (!page.ext) return 0;
    page.ext.loseContext();
    return 1;
});

EM_JS(void, fg_page_restore, (), { globalThis.funkguiPage.ext.restoreContext(); });

namespace
{
    constexpr const char* kCanvas = "#funkgui-canvas";
    constexpr const char* kTakenCanvas = "#funkgui-taken";      // index.html gave it a 2D context
    constexpr int kLogicalW = 480, kLogicalH = 300;

    // A frame against SoftRaster (see the header comment for the measurements these come from).
    constexpr int    kTolerance = 2;             // "over tolerance" counts the samples that differ by more than this
    constexpr int    kWorst = 16;                // no sample may differ by more
    constexpr double kOverPerMille = 10.0;       // at most this share of a frame's samples may be over kTolerance

    constexpr double kPollMs = 10.0, kEventTimeoutMs = 5000.0;

    struct Case
    {
        const char* name;
        int         theme;
        float       dpi;
    };
    constexpr Case kCases[] = { { "graphite dpi 1", 0, 1.0f }, { "paper dpi 1.25", 1, 1.25f },
                                { "graphite dpi 2", 0, 2.0f } };
    constexpr std::size_t kCaseCount = sizeof(kCases) / sizeof(kCases[0]);

    constexpr const char* kKindNames[] = { "rrect", "text", "segment", "area" };
    constexpr int kKinds = 4;

    // ---- output -----------------------------------------------------------------------------------------------------
    std::string firstFailure;                    // "" while everything passed

    __attribute__((format(printf, 1, 2))) void say(const char* format, ...)
    {
        char text[1024];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        fg_page_line(text);
    }

    void fail(const std::string& why)
    {
        say("FAIL     %s", why.c_str());
        if (firstFailure.empty())
            firstFailure = why;
    }

    // A claim the run makes: printed as it stands when it holds, the failure when it does not.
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
        // What the page's hooks kept failed the run as a check does, whatever the checks after it said.
        char hook[512];
        fg_page_hook_failure(hook, static_cast<int>(sizeof hook));
        if (firstFailure.empty() && hook[0] != '\0')
            firstFailure = hook;
        if (firstFailure.empty())
        {
            say("VERDICT  PASS");
            fg_page_title("PASS");
        }
        else
        {
            say("VERDICT  FAIL: %s", firstFailure.c_str());
            fg_page_title(("FAIL: " + firstFailure).c_str());
        }
    }

    // ---- v0.20.0: the pictures the scene draws (canvas/Images.h) ----------------------------------------------------
    constexpr uint32_t kPictureChecker = 1, kPictureFine = 2, kPictureRow = 3, kPictureWhite = 4;

    void putTexel(std::vector<uint8_t>& v, int i, Col c)
    {
        v[static_cast<std::size_t>(i) * 4u] = c.r;
        v[static_cast<std::size_t>(i) * 4u + 1u] = c.g;
        v[static_cast<std::size_t>(i) * 4u + 2u] = c.b;
        v[static_cast<std::size_t>(i) * 4u + 3u] = c.a;
    }

    void setWhite(Col c)
    {
        const uint8_t texel[4] = { c.r, c.g, c.b, c.a };
        funkgui::images::set(kPictureWhite, 1, 1, texel);
    }

    void registerPictures()
    {
        std::vector<uint8_t> v(16);
        putTexel(v, 0, Col{ 230, 40, 40, 255 });
        putTexel(v, 1, Col{ 40, 230, 60, 255 });
        putTexel(v, 2, Col{ 40, 60, 230, 200 });
        putTexel(v, 3, Col{ 250, 250, 250, 255 });
        funkgui::images::set(kPictureChecker, 2, 2, v.data());
        putTexel(v, 0, Col{ 255, 0, 0, 255 });
        putTexel(v, 1, Col{ 0, 255, 0, 255 });
        putTexel(v, 2, Col{ 0, 0, 255, 255 });
        putTexel(v, 3, Col{ 255, 255, 0, 255 });
        funkgui::images::set(kPictureRow, 4, 1, v.data());
        std::vector<uint8_t> fine(64u * 64u * 4u);
        for (int i = 0; i < 64 * 64; ++i)
        {
            const uint8_t g = ((i % 64) + (i / 64)) % 2 == 0 ? 20 : 235;
            putTexel(fine, i, Col{ g, g, g, 255 });
        }
        funkgui::images::set(kPictureFine, 64, 64, fine.data());
        setWhite(Col{ 255, 255, 255, 255 });
    }

    // ---- the scene: every kind, real text, overlaps and a clip ------------------------------------------------------
    void scene(Canvas& c, const Theme& th)
    {
        // rrect (kind 0): square, bordered, per-corner radii with a soft edge, a ring, a pill, hairlines, dots, a disc
        c.rrect(12.0f, 12.0f, 56.0f, 32.0f, 0.0f, th.ink16);
        c.rrect(80.25f, 12.5f, 56.0f, 32.0f, 6.0f, th.ink32, 1.5f, th.accent);
        c.rrect4(148.1f, 12.2f, 60.3f, 32.4f, 0.0f, 10.0f, 3.0f, 14.0f, th.accentDim, 0.0f, {}, 2.5f);
        c.rrect(220.0f, 12.0f, 32.0f, 32.0f, 16.0f, th.ink70.withAlpha(0.0f), 1.5f, th.ink70);
        c.rrect(264.0f, 16.0f, 80.0f, 24.0f, 9999.0f, th.signal.withAlpha(0.6f));
        c.hairlineH(12.0f, 52.3f, 332.0f, th.ink16);
        c.hairlineV(352.7f, 12.0f, 40.0f, th.ink32);
        c.dotted(12.0f, 58.0f, 332.0f, 4.0f, th.ink52);
        c.disc(376.0f, 28.0f, 10.0f, th.accent, 2.0f, th.ink100);
        c.disc(404.5f, 28.5f, 5.0f, th.signal);

        // segment (kind 2): a diagonal, a soft vertical, a curve of joined capsules
        c.segment(12.0f, 110.0f, 110.0f, 70.0f, 1.5f, th.ink100);
        c.segment(124.0f, 70.0f, 124.0f, 110.0f, 2.0f, th.ink52, 0.75f);
        {
            float xs[49], ys[49];
            for (int i = 0; i < 49; ++i)
            {
                xs[i] = 140.0f + 4.0f * static_cast<float>(i);
                const float t = static_cast<float>(i);
                ys[i] = 90.0f - 18.0f * std::sin(t * 0.31f) * (1.0f - t / 64.0f);
            }
            c.polyline(xs, ys, 49, 1.25f, funkgui::premix(th.ground, th.accent, 0.9f));
        }
        c.segment(350.0f, 72.0f, 462.0f, 108.0f, 3.5f, th.ink32.withAlpha(0.5f), 1.5f);

        // area (kind 3): single columns with each stroke edge, a strip with fractional edges, a band between two curves
        c.area(12.0f, 44.0f, 132.0f, 126.0f, 168.0f, 160.0f, th.accentDim, 1.5f, th.accent);
        c.area(52.0f, 84.0f, 126.0f, 138.0f, 160.0f, 168.0f, th.ink16, 1.5f, th.ink70, funkgui::AreaEdge::bottom);
        c.area(92.0f, 124.0f, 130.0f, 130.0f, 166.0f, 158.0f, th.ink32.withAlpha(0.5f), 2.0f, th.signal,
               funkgui::AreaEdge::both);
        {
            float xs[25], top[25], bottom[25];
            for (int i = 0; i < 25; ++i)
            {
                const float t = static_cast<float>(i) / 24.0f;
                xs[i] = 140.0f + 7.3f * static_cast<float>(i);
                top[i] = 150.0f - 22.0f * std::sin(t * 5.1f) * std::sin(t * 5.1f);
                bottom[i] = 158.0f + 8.0f * std::cos(t * 7.0f);
            }
            c.areaStrip(xs, 25, top, nullptr, 170.0f, th.accentDim.withAlpha(0.55f), 1.5f, th.accent);
            c.areaStrip(xs, 25, top, bottom, 0.0f, th.signal.withAlpha(0.25f), 1.0f, th.signal,
                        funkgui::AreaEdge::both);
        }

        // text (kind 1): the type scale, the three alignments, glyphs past ASCII
        c.text("FUNKGUI WEBGL2 SINK", 12.0f, 182.0f, funkgui::type::kWordmark, th.ink100);
        c.text("THRESHOLD \xE2\x88\x92" "12.5 DB", 12.0f, 204.0f, funkgui::type::kLabel, th.ink52);
        c.text("\xE2\x88\x92" "12.5", 12.0f, 222.0f, funkgui::type::kDisplay, th.ink100);
        c.text("DB", 132.0f, 248.0f, funkgui::type::kUnit, th.ink52);
        c.text("4:1", 240.0f, 196.0f, funkgui::type::kValueP, th.ink70, funkgui::Align::centre);
        c.text("0123456789", 240.0f, 226.0f, funkgui::type::kValueS, th.ink100, funkgui::Align::centre);
        c.text("\xC2\xB0\xC2\xB1\xC3\x97\xE2\x80\x93\xE2\x86\x92\xE2\x88\x9E\xC2\xB5\xE2\x89\xA4\xE2\x89\xA5\xCE\x94",
               468.0f, 196.0f, funkgui::type::kNumeral, th.accent, funkgui::Align::right);
        c.text("the quick brown fox jumps over the lazy dog", 468.0f, 226.0f, funkgui::type::kCaption, th.ink52,
               funkgui::Align::right);
        c.text("ATTACK  RELEASE  RATIO  KNEE  MIX", 468.0f, 244.0f, funkgui::type::kMicro, th.ink32,
               funkgui::Align::right);

        // pictures (v0.20.0): in the free box right of the areas, x 330 .. 470, y 116 .. 176; the clip's edges on
        // multiples of 4 logical px, so on device px at every dpi of kCases
        c.image(kPictureChecker, { 332.25f, 118.5f, 40.0f, 40.0f }, 6.0f, 0.9f);
        c.image(kPictureFine, { 380.0f, 118.0f, 20.0f, 20.0f }, 2.0f);
        c.image(kPictureRow, { 408.0f, 118.0f, 56.0f, 12.0f }, 6.0f, 1.0f, { 0.25f, 0.0f, 0.5f, 1.0f });
        {
            const Canvas::ClipScope clip(c, funkgui::Rect{ 408.0f, 136.0f, 28.0f, 24.0f });
            c.image(kPictureWhite, { 400.0f, 132.0f, 60.0f, 40.0f }, 0.0f, 0.5f);
        }

        // order and clipping: text under a translucent panel, text over it, a row cut by a clip (on a device px at
        // dpi 1, 1.25 and 2: multiples of 4 logical px)
        c.text("UNDER THE PANEL", 20.0f, 272.0f, funkgui::type::kLatch, th.ink100);
        c.rrect(12.0f, 264.0f, 200.0f, 28.0f, 4.0f, th.accentDim.withAlpha(0.6f), 1.0f, th.accent);
        c.text("OVER", 160.0f, 272.0f, funkgui::type::kLatch, th.ink100);
        {
            const Canvas::ClipScope clip(c, funkgui::Rect{ 232.0f, 264.0f, 180.0f, 24.0f });
            c.rrect(224.0f, 260.0f, 250.0f, 36.0f, 8.0f, th.ink16, 1.5f, th.ink52);
            c.text("CLIPPED AT BOTH ENDS OF THIS ROW", 226.0f, 270.0f, funkgui::type::kLabel, th.ink100);
        }
    }

    PrimList record(Canvas& canvas, const Case& k)
    {
        const Theme th = Theme::byIndex(k.theme);
        FrameInfo info;
        info.logicalW = kLogicalW;
        info.logicalH = kLogicalH;
        info.dpi = k.dpi;
        info.clear = th.ground;
        info.textGamma = th.textGamma;
        info.theme = k.theme;
        info.fixedClock = true;
        canvas.begin(info);
        scene(canvas, th);
        return canvas.end();
    }

    int kindOf(const Prim& p) noexcept
    {
        return p.d2[2] < 0.5f ? 0 : (p.d2[2] < 1.5f ? 1 : (p.d2[2] < 2.5f ? 2 : 3));
    }

    PrimList onlyKind(const PrimList& list, int kind)
    {
        PrimList out;
        out.info = list.info;
        for (const Prim& p : list.prims)
            if (kindOf(p) == kind)
                out.prims.push_back(p);
        return out;
    }

    // ---- the comparison ---------------------------------------------------------------------------------------------
    constexpr int kBins = 10;                    // |difference| 0..8, then 9 or more

    struct Diff
    {
        bool        sameSize = false;
        int         worst = 0, worstX = 0, worstY = 0, worstChannel = 0, worstGl = 0, worstSoft = 0;
        std::size_t samples = 0, over = 0;
        std::size_t histogram[kBins] = {};
    };

    Diff compare(const Image& gl, const Image& soft)
    {
        Diff d;
        d.sameSize = gl.w == soft.w && gl.h == soft.h && gl.w > 0 && gl.rgba.size() == soft.rgba.size()
                  && gl.rgba.size() == static_cast<std::size_t>(gl.w) * static_cast<std::size_t>(gl.h) * 4u;
        if (!d.sameSize)
            return d;
        d.samples = gl.rgba.size();
        for (std::size_t i = 0; i < gl.rgba.size(); ++i)
        {
            const int delta = std::abs(static_cast<int>(gl.rgba[i]) - static_cast<int>(soft.rgba[i]));
            ++d.histogram[std::min(delta, kBins - 1)];
            if (delta > kTolerance)
                ++d.over;
            if (delta > d.worst)
            {
                d.worst = delta;
                d.worstX = static_cast<int>((i / 4u) % static_cast<std::size_t>(gl.w));
                d.worstY = static_cast<int>((i / 4u) / static_cast<std::size_t>(gl.w));
                d.worstChannel = static_cast<int>(i % 4u);
                d.worstGl = gl.rgba[i];
                d.worstSoft = soft.rgba[i];
            }
        }
        return d;
    }

    double overPerMille(const Diff& d) noexcept
    {
        return d.samples > 0 ? static_cast<double>(d.over) * 1000.0 / static_cast<double>(d.samples) : 0.0;
    }

    bool within(const Diff& d) noexcept
    {
        return d.sameSize && d.worst <= kWorst && overPerMille(d) <= kOverPerMille;
    }

    std::string describe(const Diff& d)
    {
        if (!d.sameSize)
            return "the images differ in size";
        char text[512];
        int n = std::snprintf(text, sizeof text,
                              "largest channel difference %d (WebGL %d, SoftRaster %d, channel %c at %d,%d); %zu of "
                              "%zu samples over %d (%.2f per mille); samples by |difference|",
                              d.worst, d.worstGl, d.worstSoft, "rgba"[d.worstChannel], d.worstX, d.worstY, d.over,
                              d.samples, kTolerance, overPerMille(d));
        for (int b = 0; b < kBins && n > 0 && static_cast<std::size_t>(n) < sizeof text; ++b)
            if (d.histogram[b] != 0 || b <= kTolerance)
                n += std::snprintf(text + n, sizeof text - static_cast<std::size_t>(n),
                                   b + 1 < kBins ? " %d: %zu" : " %d or more: %zu", b, d.histogram[b]);
        return text;
    }

    // Pixels that are not the clear colour.
    std::size_t drawnPixels(const Image& image, Col clear)
    {
        std::size_t n = 0;
        for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4)
            if (image.rgba[i] != clear.r || image.rgba[i + 1] != clear.g || image.rgba[i + 2] != clear.b)
                ++n;
        return n;
    }

    // ---- the run ----------------------------------------------------------------------------------------------------
    struct Page
    {
        const funkgui::FontAtlasSdf* atlas = nullptr;
        std::unique_ptr<Canvas>      canvas;
        std::unique_ptr<WebGlSink>   sink;
        std::vector<Image>           before;     // each case as WebGL drew it before the loss
        double                       waitedMs = 0.0;
    };
    Page page;

    const char* resultName(WebGlSink::Result r) noexcept
    {
        switch (r)
        {
            case WebGlSink::Result::submitted:   return "submitted";
            case WebGlSink::Result::empty:       return "empty";
            case WebGlSink::Result::lost:        return "lost";
            case WebGlSink::Result::unavailable: return "unavailable";
        }
        return "?";
    }

    // A gradient's discontinuities (a hard stop, a repeat's seam, a conic's start) are edges of their own, and one
    // through a pixel centre is a tie that a float decides either way (the hard edges of 4 below are the same tie for
    // quads). A sample over kWorst is taken as such a tie, and given SoftRaster's value before the comparison, when
    // SoftRaster's own 3 x 3 neighbourhood of it holds an edge (two of its values differ by more than kWorst in that
    // channel) and WebGL's value lies within that neighbourhood's range (with kWorst of room): the other side of an
    // edge, one pixel away. Anything else over kWorst still fails, and at most kTiesPerMille per mille may be ties.
    constexpr double kTiesPerMille = 1.0;

    std::size_t takeSeamTies(Image& gl, const Image& soft)
    {
        if (gl.w != soft.w || gl.h != soft.h || gl.rgba.size() != soft.rgba.size()
            || gl.rgba.size() != static_cast<std::size_t>(gl.w) * static_cast<std::size_t>(gl.h) * 4u)
            return 0;
        std::size_t ties = 0;
        const Image glBefore = gl;
        for (int y = 0; y < gl.h; ++y)
            for (int x = 0; x < gl.w; ++x)
                for (int ch = 0; ch < 4; ++ch)
                {
                    const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(gl.w)
                                           + static_cast<std::size_t>(x)) * 4u + static_cast<std::size_t>(ch);
                    const int g = glBefore.rgba[i], r = soft.rgba[i];
                    if (std::abs(g - r) <= kWorst)
                        continue;
                    int lo = 255, hi = 0;
                    for (int ny = std::max(0, y - 1); ny <= std::min(gl.h - 1, y + 1); ++ny)
                        for (int nx = std::max(0, x - 1); nx <= std::min(gl.w - 1, x + 1); ++nx)
                        {
                            const int v = soft.rgba[(static_cast<std::size_t>(ny) * static_cast<std::size_t>(gl.w)
                                                     + static_cast<std::size_t>(nx)) * 4u
                                                    + static_cast<std::size_t>(ch)];
                            lo = std::min(lo, v);
                            hi = std::max(hi, v);
                        }
                    if (hi - lo > kWorst && g >= lo - kWorst && g <= hi + kWorst)
                    {
                        gl.rgba[i] = static_cast<uint8_t>(r);
                        ++ties;
                    }
                }
        return ties;
    }

    // One list through the sink and through SoftRaster. `label` names it in the log; the WebGL image is returned.
    // `seams` lets a gradient's discontinuities tie (takeSeamTies above); only the gradient frames ask for it.
    Image drawAndCompare(const std::string& label, const PrimList& list, bool mustDraw, bool seams = false)
    {
        const Image soft = funkgui::rasterise(list, *page.atlas, 1);
        const uint32_t framesBefore = page.sink->frameCount();
        const WebGlSink::Result result = page.sink->submit(list, soft.w, soft.h);
        const Image gl = page.sink->readPixels();
        const bool drew = result == WebGlSink::Result::submitted && page.sink->frameCount() == framesBefore + 1
                       && page.sink->lastVertexCount()
                              == (list.prims.size() + list.images.size() + list.gradients.size()
                                  + list.runGlyphs.size()) * 6u;
        if (!drew)
        {
            fail(label + ": submit() returned " + resultName(result) + " (frame count "
                 + std::to_string(page.sink->frameCount()) + ", vertices "
                 + std::to_string(page.sink->lastVertexCount()) + ", error '" + page.sink->error() + "')");
            return gl;
        }
        Image judged = gl;
        const std::size_t ties = seams ? takeSeamTies(judged, soft) : 0u;
        const Diff d = compare(judged, soft);
        if (seams)
        {
            const double tiesPerMille = d.samples > 0 ? static_cast<double>(ties) * 1000.0
                                                            / static_cast<double>(d.samples) : 0.0;
            say("         %s: %zu samples over %d taken as ties on a gradient's edge (%.3f per mille)", label.c_str(),
                ties, kWorst, tiesPerMille);
            if (tiesPerMille > kTiesPerMille)
                fail(label + ": " + std::to_string(ties) + " samples on a gradient's edges differ by more than "
                     + std::to_string(kWorst) + ", more than ties make");
        }
        const std::size_t glDrawn = drawnPixels(gl, list.info.clear), softDrawn = drawnPixels(soft, list.info.clear);
        say("         %s: %d x %d px, %zu prims, %zu pictures, %u vertices, frame %u; pixels drawn WebGL %zu, "
            "SoftRaster %zu",
            label.c_str(), gl.w, gl.h, list.prims.size(), list.images.size(), page.sink->lastVertexCount(),
            page.sink->frameCount(), glDrawn, softDrawn);
        say("         %s: %s", label.c_str(), describe(d).c_str());
        if (!within(d))
            fail(label + ": WebGL is outside the bounds against SoftRaster (largest difference "
                 + std::to_string(d.worst) + ", " + std::to_string(d.over) + " of " + std::to_string(d.samples)
                 + " samples over " + std::to_string(kTolerance) + ")");
        if (mustDraw && (glDrawn == 0 || softDrawn == 0))
            fail(label + ": nothing was drawn (WebGL " + std::to_string(glDrawn) + " px, SoftRaster "
                 + std::to_string(softDrawn) + " px)");
        return gl;
    }

    // Every case: the whole frame (kept in `out`) and, when asked, each kind alone.
    void drawCases(const char* phase, bool kindsAlone, std::vector<Image>& out)
    {
        out.clear();
        for (const Case& k : kCases)
        {
            const PrimList list = record(*page.canvas, k);
            int counts[kKinds] = {};
            for (const Prim& p : list.prims)
                ++counts[kindOf(p)];
            const std::string label = std::string(phase) + ", " + k.name;
            say("frame    %s: %zu prims (rrect %d, text %d, segment %d, area %d), missing glyphs %u, pictures %zu "
                "(missing %u)", label.c_str(), list.prims.size(), counts[0], counts[1], counts[2], counts[3],
                list.missingGlyphs, list.images.size(), list.missingImages);
            for (int kind = 0; kind < kKinds; ++kind)
                if (counts[kind] == 0)
                    fail(label + ": the scene recorded no " + kKindNames[kind] + " primitive");
            if (list.missingGlyphs != 0)
                fail(label + ": the atlas lacks glyphs the scene draws");
            if (list.images.size() != 4 || list.missingImages != 0)
                fail(label + ": the scene did not record its four pictures");
            out.push_back(drawAndCompare(label, list, true));
            if (kindsAlone)
                for (int kind = 0; kind < kKinds; ++kind)
                    drawAndCompare(label + ", " + kKindNames[kind] + " alone", onlyKind(list, kind), true);
        }
    }

    // ---- hard edges: what WebGlSink.h promises is checked, what it does not is a note ------------------------------
    // The rows in which WebGL and SoftRaster differ by more than kWorst somewhere: what an edge filled one row further
    // on leaves, and rounding never does.
    struct Moved
    {
        int         rows = 0, first = -1, last = -1, worst = 0;
        std::size_t samples = 0;
    };

    Moved movedRows(const Image& gl, const Image& soft)
    {
        Moved m;
        if (gl.w != soft.w || gl.h != soft.h || gl.rgba.size() != soft.rgba.size())
            return m;
        const std::size_t stride = static_cast<std::size_t>(gl.w) * 4u;
        for (int y = 0; y < gl.h; ++y)
        {
            std::size_t over = 0;
            const std::size_t row = static_cast<std::size_t>(y) * stride;
            for (std::size_t i = row; i < row + stride; ++i)
            {
                const int delta = std::abs(static_cast<int>(gl.rgba[i]) - static_cast<int>(soft.rgba[i]));
                over += delta > kWorst ? 1u : 0u;
                m.worst = std::max(m.worst, delta > kWorst ? delta : 0);
            }
            if (over == 0)
                continue;
            ++m.rows;
            m.first = m.first < 0 ? y : m.first;
            m.last = y;
            m.samples += over;
        }
        return m;
    }

    // The note for a clip whose y edge was left on pixel centres: how far WebGL is from SoftRaster there.
    void noteMoved(const char* what, const Image& gl, const Image& soft)
    {
        const Moved m = movedRows(gl, soft);
        if (m.rows == 0)
            say("note     %s: no row differs from SoftRaster by more than %d (this browser breaks the tie in y as "
                "SoftRaster does)", what, kWorst);
        else
            say("note     %s: %d row%s moved (%zu samples in rows %d..%d differ from SoftRaster by more than %d, the "
                "largest by %d): WebGL fills an edge through pixel centres in y one row further down, as WebGlSink.h "
                "says; a caller that needs parity snaps its clip (Canvas::snapY)",
                what, m.rows, m.rows == 1 ? "" : "s", m.samples, m.first, m.last, kWorst, m.worst);
    }

    // A scrolled list behind its clip, at the size and dpi of a web host whose canvas is 1000 physical px tall for 640
    // logical ones (FCompressor's preset list: rows of 20 px in a clip at y 88 .. 308 of a 960 x 640 frame). At that
    // dpi logical y 88 is device y 137.5, on pixel centres. The rows are moved up by 7 px, so the clip cuts one at
    // each end. `snapped`: the clip's y edges go through Canvas::snapY, as WebGlSink.h asks of a caller.
    constexpr float kTieDpi = 1.5625f;
    constexpr int   kListW = 960, kListH = 640;
    constexpr funkgui::Rect kListClip{ 32.0f, 88.0f, 896.0f, 220.0f };

    PrimList recordList(Canvas& c, bool snapped)
    {
        const Theme th = Theme::byIndex(0);
        FrameInfo info;
        info.logicalW = kListW;
        info.logicalH = kListH;
        info.dpi = kTieDpi;
        info.clear = th.ground;
        info.textGamma = th.textGamma;
        info.theme = 0;
        info.fixedClock = true;
        c.begin(info);
        const float top = snapped ? c.snapY(kListClip.y) : kListClip.y;
        const float bottom = snapped ? c.snapY(kListClip.bottom()) : kListClip.bottom();
        {
            const Canvas::ClipScope clip(c, funkgui::Rect{ kListClip.x, top, kListClip.w, bottom - top });
            const float off = c.snapY(7.0f);
            for (int row = 0; row < 12; ++row)
            {
                const float y = 92.0f + 20.0f * static_cast<float>(row) - off;
                c.rrect(186.0f, y - 4.0f, 734.0f, 20.0f, 0.0f, row % 2 == 0 ? th.ink32 : th.accentDim);
                char name[32];
                std::snprintf(name, sizeof name, "PRESET %02d", row + 1);
                c.text(name, 196.0f, y, funkgui::type::kLabel, th.ink100);
                c.text("FACTORY", 908.0f, y, funkgui::type::kLabel, th.ink52, funkgui::Align::right);
            }
        }
        return c.end();
    }

    // A list through the sink and SoftRaster with nothing judged; false when it was not drawn.
    bool drawBoth(const PrimList& list, Image& gl, Image& soft)
    {
        soft = funkgui::rasterise(list, *page.atlas, 1);
        const WebGlSink::Result result = page.sink->submit(list, soft.w, soft.h);
        gl = page.sink->readPixels();
        return result == WebGlSink::Result::submitted && gl.w == soft.w && gl.h == soft.h && gl.w > 0;
    }

    void hardEdges()
    {
        // ---- x agrees, at a tie on both sides: a white square clipped to 10.5 .. 20.5 in x and y at dpi 1, so every
        // pixel centre on its border is a tie
        FrameInfo info;
        info.logicalW = 32;
        info.logicalH = 32;
        info.clear = Col{ 0, 0, 0, 255 };
        info.fixedClock = true;
        page.canvas->begin(info);
        {
            const Canvas::ClipScope clip(*page.canvas, funkgui::Rect{ 10.5f, 10.5f, 10.0f, 10.0f });
            page.canvas->rrect(0.0f, 0.0f, 32.0f, 32.0f, 0.0f, Col{ 255, 255, 255, 255 });
        }
        const PrimList square = page.canvas->end();
        Image gl, soft;
        if (!drawBoth(square, gl, soft) || gl.w != 32 || gl.h != 32)
        {
            fail("the hard edge frame (a clip at 10.5 .. 20.5, dpi 1) was not drawn");
            return;
        }
        // The lit span of row 15 (columns) and of column 15 (rows), as "first..last".
        const auto span = [](const Image& image, bool alongX) {
            int first = -1, last = -1;
            for (int i = 0; i < 32; ++i)
            {
                const int x = alongX ? i : 15, y = alongX ? 15 : i;
                if (image.rgba[(static_cast<std::size_t>(y) * 32u + static_cast<std::size_t>(x)) * 4u] > 127)
                {
                    first = first < 0 ? i : first;
                    last = i;
                }
            }
            return std::to_string(first) + ".." + std::to_string(last);
        };
        const std::string softX = span(soft, true), softY = span(soft, false);
        const std::string glX = span(gl, true), glY = span(gl, false);
        check(softX == glX && softX == "10..19",
              "a hard edge through pixel centres in x is filled alike (a clip at 10.5 .. 20.5, dpi 1): SoftRaster "
              "fills columns " + softX + ", WebGL columns " + glX);
        noteMoved(("the same clip's y edges, on pixel centres (SoftRaster fills rows " + softY + ", WebGL rows " + glY
                   + ")").c_str(), gl, soft);

        // ---- y agrees when the clip's edges are on device pixels: the list, its clip snapped
        const PrimList snapped = recordList(*page.canvas, true);
        drawAndCompare("a list's clip (y 88 .. 308 of 640) at dpi 1.5625, its y edges through snapY", snapped, true);

        // ---- and left where it is, its top edge at device y 137.5: the note
        const PrimList unsnapped = recordList(*page.canvas, false);
        if (!drawBoth(unsnapped, gl, soft))
        {
            fail("the unsnapped list frame was not drawn");
            return;
        }
        noteMoved("the same list with its clip left at y 88 (device y 137.5, on pixel centres)", gl, soft);
    }

    bool sameImage(const Image& a, const Image& b) noexcept
    {
        return a.w == b.w && a.h == b.h && a.w > 0 && a.rgba == b.rgba;
    }

    // ---- v0.20.0: a picture replaced and removed under the sink ----------------------------------------------------
    void pictures()
    {
        const Case& k = kCases[2];                   // dpi 2
        const PrimList list = record(*page.canvas, k);
        const Image first = drawAndCompare(std::string("pictures, ") + k.name, list, true);
        setWhite(Col{ 250, 40, 40, 255 });
        const Image replaced = drawAndCompare(std::string("pictures, the white one replaced by red, ") + k.name, list,
                                              true);
        check(replaced.w > 0 && !sameImage(replaced, first),
              "a picture replaced under its id is drawn in its new pixels (the old texture is not drawn)");
        funkgui::images::remove(kPictureRow);
        const Image removed = drawAndCompare(std::string("pictures, the row removed, ") + k.name, list, true);
        check(removed.w > 0 && !sameImage(removed, replaced),
              "a removed picture draws nothing (its draw recorded before the removal)");
        registerPictures();                          // as they were: the restore below compares with the first frames
        const Image back = drawAndCompare(std::string("pictures, registered again, ") + k.name, list, true);
        check(sameImage(back, first), "the pictures registered again draw the first frame byte for byte");
    }

    // ---- v0.29.0: gradients and shadows (Canvas::gradient, Canvas::shadow) -------------------------------------------
    // Every kind and spread, smooth, translucent and hard stops, rounded (one and four radii), translucent, one under a
    // clip on device px, interleaved with primitives, a shadow and a picture. Hard edges are kept off pixel centres
    // where a box can do it (fractional boxes, a conic centre off the pixel grid), but a slanted hard stop crosses
    // some centre at every dpi: those ties are what takeSeamTies sets aside, not a difference of the sinks.
    void gradientScene(Canvas& c, const Theme& th)
    {
        using funkgui::Gradient;
        using funkgui::Rect;
        const Col red{ 230, 30, 40, 255 }, blue{ 30, 60, 230, 255 }, yellow{ 250, 220, 20, 255 };
        const Col clear{ 30, 200, 120, 0 }, half{ 255, 255, 255, 128 };
        c.rrect(4.0f, 4.0f, 472.0f, 292.0f, 8.0f, th.ink16);
        c.shadow(Rect{ 16.3f, 16.2f, 100.0f, 60.0f }, 10.0f, 3.0f, 5.0f, 12.0f, 0.0f, Col{ 0, 0, 0, 160 });
        c.gradient(Rect{ 16.3f, 16.2f, 100.0f, 60.0f },
                   Gradient::linear(120.0f, { { 0, red }, { 0.5f, half }, { 1, blue } }), 10.0f);
        c.rrect(30.0f, 50.0f, 30.0f, 10.0f, 3.0f, yellow);
        c.gradient(Rect{ 132.1f, 16.4f, 100.0f, 60.0f },
                   Gradient::radial({ { 0, yellow }, { 0.6f, red }, { 1, clear } }, 0.41f, 0.53f, 0.4f, 0.6f), 4.0f,
                   20.0f, 0.0f, 12.0f);
        c.image(kPictureChecker, { 150.0f, 40.0f, 30.0f, 30.0f }, 6.0f, 0.8f);
        c.gradient(Rect{ 248.3f, 16.1f, 90.0f, 60.0f },
                   Gradient::conic(41.0f, { { 0, red }, { 0.25f, red }, { 0.25f, blue }, { 0.5f, yellow } }, 0.507f,
                                   0.493f)
                       .withSpread(Gradient::Spread::repeat),
                   30.0f);
        c.gradient(Rect{ 352.2f, 16.3f, 110.0f, 60.0f },
                   Gradient::conic(200.0f, { { 0, yellow }, { 1, blue } }, 0.3f, 0.6f), 6.0f, 0.75f);
        c.gradient(Rect{ 16.3f, 96.2f, 100.0f, 60.0f },
                   Gradient::diamond({ { 0, yellow }, { 0.3f, blue }, { 0.6f, red } }, 0.5f, 0.5f, 0.3f, 0.4f)
                       .withSpread(Gradient::Spread::reflect),
                   8.0f, 0.7f);
        {
            const Canvas::ClipScope clip(c, Rect{ 136.0f, 108.0f, 80.0f, 40.0f });
            c.gradient(Rect{ 132.1f, 96.3f, 100.0f, 60.0f },
                       Gradient::linear(10.0f, { { 0.2f, blue }, { 0.3f, yellow } }).withSpread(Gradient::Spread::repeat),
                       12.0f);
            c.rrect(150.0f, 120.0f, 20.0f, 20.0f, 10.0f, red);
        }
        c.gradient(Rect{ 248.3f, 96.1f, 90.0f, 60.0f },
                   Gradient::radial(red, blue).withSpread(Gradient::Spread::repeat), 0.0f);
        c.gradient(Rect{ 352.2f, 96.3f, 110.0f, 60.0f },
                   Gradient::diamond({ { 0, red }, { 1, clear } }, 0.4f, 0.6f, 0.5f, 0.5f), 30.0f);
        c.gradient(Rect{ 16.3f, 176.2f, 446.0f, 50.0f },
                   Gradient::linear(90.0f, { { 0, Col{ 10, 10, 10, 255 } }, { 1, Col{ 240, 240, 240, 255 } } }),
                   25.0f);
        c.text("GRADIENT", 180.0f, 190.0f, funkgui::type::kLabel, th.ink100);
        c.gradient(Rect{ 16.3f, 240.2f, 446.0f, 40.0f },
                   Gradient::linear(75.0f, { { 0, red }, { 0.33f, yellow }, { 0.66f, blue }, { 1, half } })
                       .withSpread(Gradient::Spread::reflect),
                   4.0f, 4.0f, 18.0f, 18.0f, 0.9f);
    }

    void gradients()
    {
        for (const Case& k : kCases)
        {
            const Theme th = Theme::byIndex(k.theme);
            FrameInfo info;
            info.logicalW = kLogicalW;
            info.logicalH = kLogicalH;
            info.dpi = k.dpi;
            info.clear = th.ground;
            info.textGamma = th.textGamma;
            info.theme = k.theme;
            info.fixedClock = true;
            page.canvas->begin(info);
            gradientScene(*page.canvas, th);
            const PrimList list = page.canvas->end();
            say("frame    gradients, %s: %zu gradient draws, %zu prims, %zu pictures", k.name, list.gradients.size(),
                list.prims.size(), list.images.size());
            if (list.gradients.size() != 10)
                fail(std::string("gradients, ") + k.name + ": the scene did not record its ten gradient draws");
            drawAndCompare(std::string("gradients, ") + k.name, list, true, true);
            for (std::size_t i = 0; i < list.gradients.size(); ++i)
            {
                PrimList alone;
                alone.info = list.info;
                alone.gradients.push_back(list.gradients[i]);
                alone.gradients[0].at = alone.gradients[0].shaderAt = alone.gradients[0].imageAt = 0;
                drawAndCompare("gradient " + std::to_string(i) + " alone, " + k.name, alone, true, true);
            }
        }
    }

    // ---- v0.29.0: text runs (Canvas::text in a loaded face) ----------------------------------------------------------

    void textScene(Canvas& c, const Theme& th, uint16_t face, const char* extra)
    {
        funkgui::TextStyle label;
        label.px = 15.6f;
        label.font = face;
        const Col box = th.ink16, ink = th.ink100;
        for (int i = 0; i < 16; ++i)
        {
            const float x = 12.3f + static_cast<float>(i % 4) * 116.0f, y = 10.2f + static_cast<float>(i / 4) * 44.0f;
            c.rrect(x, y, 110.0f, 19.0f, 4.0f, box);
            c.text(("Label " + std::to_string(i) + (i % 3 == 0 ? " AVA \xe2\x86\x92" : " fox")).c_str(), x + 5.0f,
                   y + 1.3f, label, ink);
        }
        c.gradient(funkgui::Rect{ 12.0f, 210.0f, 220.0f, 40.0f },
                   funkgui::Gradient::linear(90.0f, { { 0, box }, { 1, Col{ 30, 90, 160, 255 } } }), 6.0f);
        funkgui::TextStyle big = label;
        big.px = 29.0f;
        c.text("\xe2\x80\x9cProportional\xe2\x80\x9d", 20.4f, 214.3f, big, ink);
        c.text("Bundled 0123", 250.0f, 216.0f, funkgui::TextStyle{ 13.0f }, ink);
        {
            // y edges on device pixels at every dpi of kCases (x 1.25: 260 -> 325, 284 -> 355).
            Canvas::ClipScope clip(c, funkgui::Rect{ 250.0f, 260.0f, 100.0f, 24.0f });
            c.text("Clipped words go on", 240.0f, 258.0f, big, ink);
        }
        c.text(extra, 360.0f, 216.0f, label, ink);
    }

    void textRuns()
    {
        namespace fx = text_fixtures;
        const uint16_t face = funkgui::fonts::load({ fx::latinTtf, sizeof fx::latinTtf }, "latin");
        const uint16_t symbols = funkgui::fonts::load({ fx::symbolsOtf, sizeof fx::symbolsOtf }, "symbols");
        const uint16_t chain[] = { symbols };
        funkgui::fonts::setFallbacks(face, chain);
        if (!check(face != 0 && symbols != 0, "the font fixtures load (TrueType and CFF)"))
            return;
        // For scale, once: the same scene with every label in the bundled face (its text primitives), measured the
        // same way and printed, not judged.
        {
            const Case& k = kCases[0];
            const Theme th = Theme::byIndex(k.theme);
            FrameInfo info;
            info.logicalW = kLogicalW;
            info.logicalH = kLogicalH;
            info.dpi = k.dpi;
            info.clear = th.ground;
            info.textGamma = th.textGamma;
            info.theme = k.theme;
            info.fixedClock = true;
            page.canvas->begin(info);
            textScene(*page.canvas, th, 0, "");
            const PrimList list = page.canvas->end();
            const Image soft = funkgui::rasterise(list, *page.atlas, 1);
            page.sink->submit(list, soft.w, soft.h);
            say("note     the text runs' scene in the bundled face, %s: %s", k.name,
                describe(compare(page.sink->readPixels(), soft)).c_str());
        }
        const char* extras[] = { "", "\xc3\xa9\xc3\xa7\xc3\xb1\xc3\xbc\xc3\x9f \xe2\x82\xac" };
        for (const char* extra : extras)
            for (const Case& k : kCases)
            {
                const Theme th = Theme::byIndex(k.theme);
                FrameInfo info;
                info.logicalW = kLogicalW;
                info.logicalH = kLogicalH;
                info.dpi = k.dpi;
                info.clear = th.ground;
                info.textGamma = th.textGamma;
                info.theme = k.theme;
                info.fixedClock = true;
                page.canvas->begin(info);
                textScene(*page.canvas, th, face, extra);
                const PrimList list = page.canvas->end();
                const funkgui::fonts::AtlasStats st = funkgui::fonts::atlasStats();
                say("frame    text runs%s, %s: %zu runs, %zu glyphs, %zu prims, missing glyphs %u; atlas %d px, "
                    "generation %u, %d glyphs",
                    *extra != 0 ? " (new glyphs)" : "", k.name, list.textRuns.size(), list.runGlyphs.size(),
                    list.prims.size(), static_cast<unsigned>(list.missingGlyphs), st.side,
                    static_cast<unsigned>(st.generation), st.glyphs);
                if (list.textRuns.size() < 18 || list.missingGlyphs != 0)
                    fail(std::string("text runs, ") + k.name + ": the scene did not record its runs");
                drawAndCompare(std::string("text runs") + (*extra != 0 ? " (new glyphs), " : ", ") + k.name, list,
                               true);
            }
        // v0.29.0 (FIX-GPU): a kept frame after the atlas was rebuilt.
        {
            const Case& k = kCases[0];
            const Theme th = Theme::byIndex(k.theme);
            FrameInfo info;
            info.logicalW = kLogicalW;
            info.logicalH = kLogicalH;
            info.dpi = k.dpi;
            info.clear = th.ground;
            info.textGamma = th.textGamma;
            info.theme = k.theme;
            info.fixedClock = true;
            page.canvas->begin(info);
            textScene(*page.canvas, th, face, "");
            const PrimList kept = page.canvas->end();
            PrimList bare = kept;
            bare.textRuns.clear();
            bare.runGlyphs.clear();
            page.sink->submit(bare, kLogicalW, kLogicalH);
            const Image without = page.sink->readPixels();
            const uint32_t stale0 = page.sink->staleTextRuns();
            const uint64_t g0 = funkgui::fonts::generation();
            funkgui::fonts::setAtlasLimits(funkgui::fonts::atlasLimits());
            funkgui::fonts::prewarm(face, "x");      // an atlas of the new generation for the sink to hold
            page.sink->submit(kept, kLogicalW, kLogicalH);
            const Image again = page.sink->readPixels();
            const uint32_t stale = page.sink->staleTextRuns() - stale0;
            check(funkgui::fonts::generation() != g0 && stale == kept.textRuns.size() && sameImage(again, without),
                  "a kept frame submitted after the atlas was rebuilt draws its " + std::to_string(stale)
                      + " text runs as nothing, counted as stale, and fonts::generation() changed");
        }
        funkgui::fonts::unload(face);
        funkgui::fonts::unload(symbols);
    }

    // v0.29.0 (FIX-GPU): a sink whose gradient program did not build still draws every frame.
    void gradientRefused()
    {
        page.sink.reset();
        WebGlSink::refuseGradientProgramForTesting(true);
        page.sink = std::make_unique<WebGlSink>(kCanvas);
        WebGlSink::refuseGradientProgramForTesting(false);
        WebGlSink& sink = *page.sink;
        if (!check(sink.ok() && sink.error()[0] == '\0' && sink.gradientError()[0] != '\0',
                   std::string("a sink whose gradient program does not compile is ok() and says why: ")
                       + sink.gradientError()))
            return;
        const PrimList first = record(*page.canvas, kCases[0]);
        sink.submit(first, kLogicalW, kLogicalH);
        check(!page.before.empty() && sameImage(sink.readPixels(), page.before[0]),
              "without its gradient program the sink draws the first case byte for byte as before");
        const Case& k = kCases[0];
        const Theme th = Theme::byIndex(k.theme);
        FrameInfo info;
        info.logicalW = kLogicalW;
        info.logicalH = kLogicalH;
        info.dpi = k.dpi;
        info.clear = th.ground;
        info.textGamma = th.textGamma;
        info.theme = k.theme;
        info.fixedClock = true;
        page.canvas->begin(info);
        gradientScene(*page.canvas, th);
        const PrimList withGradients = page.canvas->end();
        PrimList without = withGradients;
        without.gradients.clear();
        sink.submit(without, kLogicalW, kLogicalH);
        const Image bare = sink.readPixels();
        const uint32_t before = sink.gradientsNotDrawn();
        sink.submit(withGradients, kLogicalW, kLogicalH);
        const Image drawn = sink.readPixels();
        const uint32_t counted = sink.gradientsNotDrawn() - before;
        check(sameImage(drawn, bare) && counted == withGradients.gradients.size(),
              "without its gradient program the sink draws the gradients' scene as the scene without them, and "
              "counts the " + std::to_string(counted) + " gradients it did not draw");
    }

    // v0.29.0: gradient runs (web/WebGlSink.h). The gradients' scene of every case and runs of 60 and 600 gradient
    // draws, each drawn by the same sink batched and unbatched (GradientBatching::off, the reference): every channel
    // within 1 but for at most kSeamPerMille per mille (a sample on a hard stop or seam may change side: the same
    // arithmetic in another program); 60 consecutive gradients are one draw call, 600 are one per 256. A sink built
    // with the batched program refused draws every gradient one call each, byte for byte as the reference.
    struct Difference
    {
        int most = 255;
        std::size_t overOne = 0, samples = 0;
    };

    Difference difference(const Image& a, const Image& b)
    {
        Difference d;
        if (a.w == 0 || a.w != b.w || a.h != b.h || a.rgba.size() != b.rgba.size())
            return d;
        d.most = 0;
        for (std::size_t i = 0; i < a.rgba.size(); ++i)
        {
            const int v = std::abs(static_cast<int>(a.rgba[i]) - static_cast<int>(b.rgba[i]));
            d.most = std::max(d.most, v);
            d.overOne += v > 1 ? 1u : 0u;
            ++d.samples;
        }
        return d;
    }

    void consecutiveGradients(Canvas& c, int n)
    {
        using funkgui::Gradient;
        const Col colours[] = { { 230, 30, 40, 255 }, { 30, 60, 230, 255 }, { 250, 220, 20, 255 },
                                { 30, 200, 120, 0 }, { 255, 255, 255, 128 } };
        const int perRow = n <= 60 ? 10 : 30;
        const float w = static_cast<float>(kLogicalW) / static_cast<float>(perRow);
        for (int i = 0; i < n; ++i)
        {
            Gradient g;
            g.kind = static_cast<Gradient::Kind>(1 + i % 4);
            g.spread = static_cast<Gradient::Spread>((i / 4) % 3);
            g.count = static_cast<uint8_t>(2 + i % 7);
            g.angle = static_cast<float>((i * 37) % 360);
            for (int k = 0; k < g.count; ++k)
                g.stops[k] = Gradient::Stop{ (g.spread == Gradient::Spread::pad ? 1.0f : 0.45f) * static_cast<float>(k)
                                                 / static_cast<float>(g.count - 1),
                                             colours[(i + k) % 5] };
            const float x = static_cast<float>(i % perRow) * w, y = static_cast<float>(i / perRow) * w * 0.8f;
            c.gradient(funkgui::Rect{ x + 1.0f, y + 1.0f, w - 2.0f, w * 0.8f - 2.0f }, g, 3.0f);
        }
    }

    void gradientRuns()
    {
        constexpr double kSeamPerMille = 0.5;
        page.sink.reset();
        page.sink = std::make_unique<WebGlSink>(kCanvas);
        WebGlSink& sink = *page.sink;
        if (!check(sink.ok() && sink.gradientBatchReady(), "a new sink built its batched gradient program"))
            return;
        const auto frame = [&](const Case& k, int n) {
            const Theme th = Theme::byIndex(k.theme);
            FrameInfo info;
            info.logicalW = kLogicalW;
            info.logicalH = kLogicalH;
            info.dpi = k.dpi;
            info.clear = th.ground;
            info.textGamma = th.textGamma;
            info.theme = k.theme;
            info.fixedClock = true;
            page.canvas->begin(info);
            if (n == 0)
                gradientScene(*page.canvas, th);
            else
                consecutiveGradients(*page.canvas, n);
            return page.canvas->end();
        };
        // The default (no GRADIENT_BATCH in a page): off, so 60 consecutive gradients are 60 calls, none batched,
        // byte for byte what off draws.
        {
            const PrimList list = frame(kCases[0], 60);
            check(sink.gradientBatching() == WebGlSink::GradientBatching::off, "a new sink's gradient batching is off");
            sink.submit(list, kLogicalW, kLogicalH);
            const Image byDefault = sink.readPixels();
            const uint32_t calls = sink.lastGradientCalls(), batchedCalls = sink.lastGradientBatchedCalls();
            sink.setGradientBatching(WebGlSink::GradientBatching::off);
            sink.submit(list, kLogicalW, kLogicalH);
            check(calls == 60 && batchedCalls == 0 && sameImage(byDefault, sink.readPixels()),
                  "by default 60 consecutive gradients are 60 draw calls, none batched, byte for byte as off");
        }
        for (const Case& k : kCases)
            for (const int n : { 0, 60, 600 })
            {
                const PrimList list = frame(k, n);
                const int physW = static_cast<int>(std::lround(kLogicalW * k.dpi));
                const int physH = static_cast<int>(std::lround(kLogicalH * k.dpi));
                sink.setGradientBatching(WebGlSink::GradientBatching::off);
                sink.submit(list, physW, physH);
                const Image reference = sink.readPixels();
                const uint32_t referenceCalls = sink.lastGradientCalls();
                // The scene's runs (4 and 3 long) are shorter than automatic's threshold: always, to compare them.
                sink.setGradientBatching(n == 0 ? WebGlSink::GradientBatching::always
                                                : WebGlSink::GradientBatching::automatic);
                sink.submit(list, physW, physH);
                const Image batched = sink.readPixels();
                const uint32_t calls = sink.lastGradientCalls(), batchedCalls = sink.lastGradientBatchedCalls();
                const Difference d = difference(batched, reference);
                const char* what = n == 0 ? "the gradients' scene" : n == 60 ? "60 consecutive" : "600 consecutive";
                const std::string name = std::string(what) + ", " + k.name;
                say("frame    gradient runs, %s: %zu gradient draws, %u calls batched (%u of the batched program), "
                    "%u unbatched; largest difference %d, %zu of %zu samples over 1",
                    name.c_str(), list.gradients.size(), static_cast<unsigned>(calls),
                    static_cast<unsigned>(batchedCalls), static_cast<unsigned>(referenceCalls), d.most, d.overOne,
                    d.samples);
                check(d.samples > 0 && static_cast<double>(d.overOne) * 1000.0
                                           <= kSeamPerMille * static_cast<double>(d.samples),
                      name + ": batched and unbatched draw the same pixels (within 1 but for seam samples)");
                if (n == 60)
                    check(calls == 1 && batchedCalls == 1 && referenceCalls == 60,
                          name + ": one draw call batched, 60 unbatched");
                if (n == 600)
                    check(calls == 3 && batchedCalls == 3 && referenceCalls == 600,
                          name + ": three draw calls batched (256 a table), 600 unbatched");
                if (n == 0)
                    check(batchedCalls >= 1 && calls < referenceCalls,
                          name + ": its runs are batched, fewer calls than unbatched");
            }
        // Many short runs (each run of n gradients, then a box: 200 runs), batched against one call each: the time
        // of 20 frames each, after two to warm up, read back at the end. Printed, not judged (gpu/BgfxSink.h's
        // threshold comes from these figures).
        for (const int n : { 2, 3, 4, 8, -2, -4, -8 })
        {
            const float side = n < 0 ? 3.0f : 18.0f;  // a negative count: boxes of 3 x 3 px, the draws' cost alone
            const int runLength = n < 0 ? -n : n;
            const Theme th = Theme::byIndex(0);
            FrameInfo info;
            info.logicalW = kLogicalW;
            info.logicalH = kLogicalH;
            info.dpi = 1.0f;
            info.clear = th.ground;
            info.fixedClock = true;
            page.canvas->begin(info);
            for (int r = 0; r < 200; ++r)
            {
                const float x = static_cast<float>(r % 20) * 24.0f, y = static_cast<float>(r / 20) * 30.0f;
                for (int g = 0; g < runLength; ++g)
                    page.canvas->gradient(funkgui::Rect{ x + 1.0f + static_cast<float>(g) * 2.0f, y + 1.0f, side,
                                                         side * 1.33f },
                                          funkgui::Gradient::linear(static_cast<float>(r * 13 + g * 40),
                                                                    th.accent, th.signal),
                                          3.0f);
                page.canvas->rrect(x + 4.0f, y + 18.0f, 14.0f, 6.0f, 2.0f, th.ink100);
            }
            const PrimList list = page.canvas->end();
            double ms[2] = {};
            uint32_t calls[2] = {};
            for (int mode = 0; mode < 2; ++mode)
            {
                sink.setGradientBatching(mode == 0 ? WebGlSink::GradientBatching::off
                                                   : WebGlSink::GradientBatching::always);
                for (int i = 0; i < 2; ++i)
                    sink.submit(list, kLogicalW, kLogicalH);
                static_cast<void>(sink.readPixels());
                const double t0 = emscripten_get_now();
                for (int i = 0; i < 20; ++i)
                    sink.submit(list, kLogicalW, kLogicalH);
                static_cast<void>(sink.readPixels());
                ms[mode] = (emscripten_get_now() - t0) / 20.0;
                calls[mode] = sink.lastGradientCalls();
            }
            say("measure  200 runs of %d gradients of %.0f px: one call each %.3f ms a frame (%u gradient calls), "
                "batched %.3f ms (%u calls)", runLength, side, ms[0], static_cast<unsigned>(calls[0]), ms[1],
                static_cast<unsigned>(calls[1]));
        }
        sink.setGradientBatching(WebGlSink::GradientBatching::automatic);

        // The batched program refused: one call per gradient, the reference's pixels.
        const PrimList list = frame(kCases[0], 60);
        sink.setGradientBatching(WebGlSink::GradientBatching::off);
        sink.submit(list, kLogicalW, kLogicalH);
        const Image reference = sink.readPixels();
        page.sink.reset();
        WebGlSink::refuseGradientBatchForTesting(true);
        page.sink = std::make_unique<WebGlSink>(kCanvas);
        WebGlSink::refuseGradientBatchForTesting(false);
        WebGlSink& refused = *page.sink;
        refused.submit(list, kLogicalW, kLogicalH);
        check(refused.ok() && !refused.gradientBatchReady() && refused.lastGradientCalls() == 60
                  && refused.lastGradientBatchedCalls() == 0 && sameImage(refused.readPixels(), reference),
              "a sink without its batched gradient program draws one call per gradient, byte for byte the reference");
    }

    // A sink that cannot have a context: it must say so and refuse, never throw.
    void refuses(const char* selector, const char* what)
    {
        WebGlSink sink(selector);
        const PrimList empty;
        const bool refused = !sink.ok() && !sink.lost() && sink.error()[0] != '\0'
                          && sink.submit(empty, 16, 16) == WebGlSink::Result::unavailable && sink.frameCount() == 0
                          && sink.readPixels().w == 0;
        check(refused, std::string("a sink on ") + what + " ('" + selector + "') refuses: " + sink.error());
    }

    void afterRestore(void*);
    void afterLoss(void*);

    void finish()
    {
        // ---- 7. a second sink on the same canvas, after the first is gone
        page.sink.reset();
        page.sink = std::make_unique<WebGlSink>(kCanvas);
        if (!page.sink->ok())
            fail(std::string("a new sink on the same canvas, after the first was destroyed, is not ok(): ")
                 + page.sink->error());
        else
        {
            say("ok       a new sink on the same canvas, after the first was destroyed, is ok()");
            const PrimList list = record(*page.canvas, kCases[0]);
            const Image again = drawAndCompare(std::string("second sink, ") + kCases[0].name, list, true);
            check(!page.before.empty() && sameImage(again, page.before[0]),
                  "the second sink draws the first case byte for byte");
            gradientRefused();                       // v0.29.0 (FIX-GPU)
            gradientRuns();                          // v0.29.0: gradient runs in one call
        }
        verdict();
    }

    void afterRestore(void*)
    {
        if (fg_page_restored_events() == 0)
        {
            page.waitedMs += kPollMs;
            if (page.waitedMs >= kEventTimeoutMs)
            {
                fail("webglcontextrestored was not delivered within 5 s of restoreContext()");
                verdict();
                return;
            }
            emscripten_set_timeout(afterRestore, kPollMs, nullptr);
            return;
        }
        // ---- 6. restored: the sink rebuilt, and draws what it drew
        say("restore  webglcontextrestored delivered after %.0f ms", page.waitedMs);
        WebGlSink& sink = *page.sink;
        check(sink.ok() && !sink.lost() && sink.restoreCount() == 1 && sink.error()[0] == '\0',
              "after the restore the sink is ok(): program, buffer and texture rebuilt, and the second sink it refused "
              "took none of its listeners (restoreCount "
                  + std::to_string(sink.restoreCount()) + ", error '" + sink.error() + "')");
        if (sink.ok())
        {
            std::vector<Image> after;
            drawCases("after the restore", false, after);
            for (std::size_t i = 0; i < kCaseCount && i < after.size() && i < page.before.size(); ++i)
                check(sameImage(after[i], page.before[i]),
                      std::string(kCases[i].name) + ": the frame after the restore is byte for byte the frame before "
                                                    "the loss");
        }
        finish();
    }

    void afterLoss(void*)
    {
        if (fg_page_lost_events() == 0)
        {
            page.waitedMs += kPollMs;
            if (page.waitedMs >= kEventTimeoutMs)
            {
                fail("webglcontextlost was not delivered within 5 s of loseContext()");
                verdict();
                return;
            }
            emscripten_set_timeout(afterLoss, kPollMs, nullptr);
            return;
        }
        // ---- 5. lost: the sink knows, and refuses
        say("loss     webglcontextlost delivered after %.0f ms", page.waitedMs);
        WebGlSink& sink = *page.sink;
        const uint32_t frames = sink.frameCount();
        const PrimList list = record(*page.canvas, kCases[0]);
        const WebGlSink::Result result = sink.submit(list, kLogicalW, kLogicalH);
        check(sink.lost() && !sink.ok() && result == WebGlSink::Result::lost && sink.frameCount() == frames
                  && sink.lastVertexCount() == 0 && sink.readPixels().w == 0 && sink.error()[0] == '\0',
              std::string("while the context is lost the sink reports lost(), submit() returns ") + resultName(result)
                  + ", no frame is counted and nothing is read back");

        page.waitedMs = 0.0;
        fg_page_restore();
        say("restore  WEBGL_lose_context.restoreContext() called");
        emscripten_set_timeout(afterRestore, kPollMs, nullptr);
    }

    void run()
    {
        say("FunkGui::web: WebGlSink against SoftRaster (%d x %d logical px; a frame passes when no channel sample "
            "differs by more than %d and at most %.0f per mille differ by more than %d)",
            kLogicalW, kLogicalH, kWorst, kOverPerMille, kTolerance);

        // ---- 1. the atlas
        funkgui::FontService& fonts = funkgui::FontService::get();
        page.atlas = &fonts.atlas();
        char hash[32];
        std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(fonts.atlasHash()));
        if (!check(page.atlas->baked() && fonts.ok(),
                   std::string("the atlas is the committed bake of the embedded face (hash ") + hash + ")"))
        {
            verdict();
            return;
        }
        page.canvas = std::make_unique<Canvas>(*page.atlas);
        registerPictures();

        // ---- 2. sinks that cannot have a context
        refuses("#funkgui-no-such-canvas", "a selector that names no element");
        refuses("##", "a malformed selector");
        refuses("#funkgui-log", "an element that is not a canvas");
        refuses(kTakenCanvas, "a canvas that cannot give a WebGL2 context");

        // ---- 3. the sink
        page.sink = std::make_unique<WebGlSink>(kCanvas);
        if (!page.sink->ok())
        {
            fail(std::string("WebGlSink on '") + kCanvas + "' is not ok(): " + page.sink->error());
            verdict();
            return;
        }
        say("ok       WebGlSink on '%s' is ok(): context created, program linked, buffer and atlas texture built",
            kCanvas);
        fg_page_watch(kCanvas);

        // A second sink while this one lives is refused, and this one is left as it was: it keeps its mark, so the
        // next attempt is refused too, and its listeners (that shows at the restore: a sink without them is never
        // restored).
        refuses(kCanvas, "a canvas that already has a sink");
        refuses(kCanvas, "that canvas again, after the refused sink was destroyed");
        check(page.sink->ok() && page.sink->error()[0] == '\0',
              "the first sink is still ok() after the refused one was destroyed");

        char context[512];
        if (fg_page_context_text(context, static_cast<int>(sizeof context)) != 0)
            say("context  %s", context);
        const int attributes = fg_page_context_attributes();
        check(attributes == 0, "the context has no alpha, no antialias, no depth and no stencil (alpha "
                                   + std::to_string(attributes & 1) + ", antialias "
                                   + std::to_string((attributes >> 1) & 1) + ", depth "
                                   + std::to_string((attributes >> 2) & 1) + ", stencil "
                                   + std::to_string((attributes >> 3) & 1) + ")");
        {
            // An empty list clears and counts a frame; a size below 1 x 1 does nothing.
            PrimList nothing;
            nothing.info.logicalW = 8;
            nothing.info.logicalH = 8;
            nothing.info.clear = Col{ 10, 200, 30, 255 };
            const WebGlSink::Result cleared = page.sink->submit(nothing, 8, 8);
            const Image image = page.sink->readPixels();
            const bool flat = image.w == 8 && image.h == 8 && drawnPixels(image, nothing.info.clear) == 0
                           && image.rgba[3] == 255;
            check(cleared == WebGlSink::Result::empty && page.sink->frameCount() == 1 && flat
                      && page.sink->submit(nothing, 0, 8) == WebGlSink::Result::empty && page.sink->frameCount() == 1,
                  "an empty list clears the canvas to the frame's clear colour, opaque, and counts one frame");
        }

        // ---- 4. the frames
        drawCases("first", true, page.before);
        hardEdges();
        pictures();
        gradients();                                 // v0.29.0
        textRuns();                                  // v0.29.0

        // ---- 5. the loss (continues in afterLoss, once the browser has delivered the event)
        if (fg_page_lose() == 0)
        {
            fail("the browser has no WEBGL_lose_context: the loss and restore could not be run");
            verdict();
            return;
        }
        say("loss     WEBGL_lose_context.loseContext() called");
        page.waitedMs = 0.0;
        emscripten_set_timeout(afterLoss, kPollMs, nullptr);
    }
}

int main()
{
    run();
    return 0;
}

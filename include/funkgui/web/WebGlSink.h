#pragma once

// A recorded frame into a browser canvas (v0.12.0; FunkGui::web, Emscripten only; FCompressor ADR-93): BgfxSink's
// contract (gpu/BgfxSink.h) on WebGL2, with what BgfxContext holds for the native sink folded in, since a canvas has
// one context and one sink. The PrimList a Canvas recorded is expanded by funkgui::expand (canvas/Expand.h: six
// 64-byte vertices per primitive, attributes at offsets 0, 8, 12, 16, 32, 48) and drawn as ONE draw call with one
// program, whose text is generated from the same shaders/*.sc the native renderers compile
// (cmake/FunkGuiShaderText.cmake, <funkgui/shaders/ui.es300.h>), u_viewSize = (logicalW, logicalH, 1 / dpi, seconds)
// and one R8 texture holding FontService's atlas (linear, clamped, no mips). Blending is SRC_ALPHA /
// ONE_MINUS_SRC_ALPHA; there is no depth test and no culling.
//
// The context is the sink's own: WebGL2 (never WebGL1), created on the canvas a CSS selector names with alpha,
// antialias, depth and stencil off, so the canvas is opaque like the native layer and a pixel is one sample. Nothing
// here aborts: with no such canvas, or a browser that gives no WebGL2 context, ok() is false, error() says why and
// submit() draws nothing, so a host can show a fallback.
//
// A canvas takes one sink at a time, and a second one constructed while the first is alive is refused: ok() is false,
// error() says so, and it touches neither the first sink's context nor its listeners, then or when it is destroyed.
// (Two sinks would share the canvas's one context, and destroying either would take the other's loss and restore
// listeners with it, since Emscripten removes a canvas's html5 callbacks with its context: the survivor would draw
// until the first context loss and never recover.) So a replacement is constructed after the old sink is destroyed:
// `sink.reset(); sink = std::make_unique<WebGlSink>(selector);`, never the assignment alone, which constructs the new
// one first. A sink knows an occupied canvas by its own mark, the element's property funkguiWebGlSink, which its
// destructor removes.
//
// One difference from the native sinks and SoftRaster, which the sink does not correct: the row that gets a pixel
// centre a hard quad edge passes exactly through. In y a quad has a hard edge only where a clip cut it
// (Canvas::pushClip; a primitive's own edges in y are antialiased), so this is about clip edges. Output matches the
// native sinks and SoftRaster (to rounding: test/web/page.cpp has the bounds and the measurements) when every hard
// quad edge in y, which means every clip edge, lies on a device pixel. An edge through device pixel centres in y
// (device y = n + 0.5) is filled one row further down here: Metal, Vulkan and SoftRaster give the tied row to the
// quad below the edge (the top-left rule), WebGL, whose window is y-up, to the quad above it (GL ES leaves the tie to
// the implementation; ANGLE on Metal and SwiftShader both do this). x agrees, and so does an edge anywhere off a
// centre. A caller that needs parity puts its clip edges on device pixels with Canvas::snapY. Whole logical px are not
// enough: a web host's dpi is physical height / logical height, which is any number (at 1000 / 640 = 1.5625, logical
// y 88 is device y 137.5).
//
// Context loss (the browser may take the context at any time: a GPU reset, too many contexts, a backgrounded tab): the
// sink listens for webglcontextlost and webglcontextrestored on its canvas. While the context is lost, lost() is true
// and submit() returns Result::lost; on the restore it builds the program, the buffer and the texture again, so the
// next submit() draws. The loss event is answered with preventDefault(), without which a browser never restores.
//
// Shader draws (v0.19.0, Canvas::shader): the stated fallback is that they draw nothing here (a browser has no shaderc
// and FunkGui::web has no custom-program registry); the primitives around them draw as ever, still as one draw
// call (v0.20.0: one per run between image draws), and a frame of shader draws alone is `empty`. SoftRaster draws
// a placeholder for them, the native sink the host's program (canvas/PrimList.h ShaderDraw).
//
// Image draws (v0.20.0, Canvas::image; canvas/PrimList.h ImageDraw): drawn as on the native sink, each one draw call
// between the runs of primitives at its place (drawSteps; the shader draws, which draw nothing here, split no run),
// with FunkGui's image program as GLSL ES 3.00 text generated from shaders/vs_custom.sc and fs_image.sc
// (<funkgui/shaders/ui.es300.h> vs_custom_es300, fs_image_es300), the same uniforms, scissor, level and sampling
// rectangle as BgfxSink, and one RGBA8 texture per picture id held by this sink: the registry's premultiplied level
// chain (canvas/Images.h; every level uploaded, LINEAR_MIPMAP_LINEAR, clamped, sampled with textureLod at the draw's
// level), uploaded at the first draw of each revision, deleted at the start of the first submit() after
// images::remove() or a replacement, with the sink, and with a lost context (uploaded again after the restore). A
// frame of image draws alone is `submitted`; lastVertexCount() counts their vertices too.
//
// Gradient draws (v0.29.0, Canvas::gradient; canvas/PrimList.h GradientDraw): drawn as on the native sink, each one
// draw call at its place (drawSteps), with FunkGui's gradient program as GLSL ES 3.00 text generated from
// shaders/vs_custom.sc and fs_gradient.sc (<funkgui/shaders/ui.es300.h> vs_custom_es300, fs_gradient_es300), the same
// uniforms (canvas/Expand.h gradientShading) and scissor (gradientPixels) as BgfxSink, no texture. A frame of gradient
// draws alone is `submitted`; lastVertexCount() counts their vertices too. The gradient program is optional: when it
// does not compile or link, the sink is still ok() and draws every frame, each gradient draw drawing nothing and
// counted (gradientsNotDrawn()), and gradientError() says why.
//
// Gradient runs (v0.29.0; gpu/BgfxSink.h "Gradient runs"), opt-in as there (GradientBatching::off is the default, for
// the reasons and figures given there and below): as on the native sink, gradient draws that follow each other
// in the plan with nothing between them are one instanced draw call (glDrawElementsInstanced over a unit quad) of the
// batched gradient program (<funkgui/shaders/ui.es300.h> vs_gradient_batch_es300, fs_gradient_batch_es300), one 80-byte
// record each in an instance buffer and their numbers in an RGBA32F table texture (texelFetch: WebGL2 samples RGBA32F
// with NEAREST and no extension), at most 256 a call; gradientPixels in GL's rows from the bottom, as gl_FragCoord
// counts them. Same GradientBatching rule and GRADIENT_BATCH variable. Optional like the gradient program: built only
// with it, and a batched program or table the browser refuses leaves every gradient one call each.
//
// Text runs (v0.29.0, Canvas::text in a loaded face; canvas/PrimList.h TextRun): drawn as on the native sink: each
// run's glyphs are the text primitives canvas/Expand.h glyphPrim makes, after the gradient draws' vertices in the one
// buffer, drawn with the UI program and this sink's R8 texture of the dynamic glyph atlas (text/Fonts.h; linear,
// clamped, no mips; brought up to date with fonts::syncAtlas at each submit(): made again when the atlas grew or was
// rebuilt, else the rectangle that changed uploaded with texSubImage2D; deleted with the sink and with a lost
// context), in funkgui::coalesceText's order, one draw call per text step. A run of another atlas generation draws
// nothing, and is counted (staleTextRuns(); text/Fonts.h generation() tells a host to record it again). A frame of
// text runs alone is `submitted`; lastVertexCount() counts their vertices too.
//
// This header is plain C++ (it compiles on every host); the class is defined only in FunkGui::web. Main thread only.
// No pacing, no input and no canvas sizing policy here: those are the web host's.

#include <funkgui/canvas/Expand.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/SoftRaster.h>
#include <funkgui/text/Fonts.h>

#include <cstdint>
#include <string>
#include <vector>

namespace funkgui
{
    class WebGlSink
    {
    public:
        // submitted: cleared and drawn. empty: cleared, the list has no primitive and no image draw (or the size is
        // below 1 x 1: nothing at all). lost: the context is lost, nothing was drawn. unavailable: there is no
        // context or its resources could not be built (error()), nothing was drawn.
        enum class Result : uint8_t { submitted, empty, lost, unavailable };

        // Creates the WebGL2 context on the canvas `canvasSelector` names (document.querySelector: "#editor") and
        // builds the program, the vertex buffer and the atlas texture (FontService's atlas: baked or loaded on first
        // use; an atlas that is not baked gives a 1 x 1 blank texture, text draws nothing and shapes still draw, as
        // on the native sink). Never throws and never aborts: see ok(). On a canvas whose sink is still alive it
        // creates nothing and is refused (above): destroy the old sink first.
        explicit WebGlSink(const char* canvasSelector);

        // Deletes the resources and destroys the context. Emscripten's context teardown also removes every html5
        // event callback registered on that canvas. A sink that has no context (refused, or the browser gave none)
        // deletes and removes nothing.
        ~WebGlSink();

        WebGlSink(const WebGlSink&) = delete;
        WebGlSink& operator=(const WebGlSink&) = delete;

        // The context exists, is not lost, and the program, buffer and texture are built: submit() will draw.
        bool ok() const noexcept;

        // Why ok() is false after construction or a restore ("" when nothing failed; a lost context is not an error):
        // the canvas was not found, it already has a sink, the browser gave no WebGL2 context, or a shader did not
        // compile or link (with the browser's log). For a host's fallback screen and diagnostics.
        const char* error() const noexcept { return error_.c_str(); }

        // One frame. Gives the canvas a physW x physH drawing buffer when it has another size (its width and height
        // attributes, never its CSS size), sets the viewport to it, clears to list.info.clear with alpha 1 and, unless
        // the list is empty, expands it into one buffer and draws it with one call (v0.20.0: plus one per image draw
        // and one for each run of primitives after one). u_viewSize is taken from
        // list.info (dpi <= 0.05 counts as 1, as on the native sink). The browser presents the canvas when the caller
        // returns to its event loop.
        Result submit(const PrimList& list, int physW, int physH);

        // Diagnostics for a host. frameCount: submit() calls that cleared the canvas (submitted or empty), over the
        // sink's life. lost: the context is lost now. restoreCount: restores survived (each rebuilt the resources).
        // lastVertexCount: the vertices of the last submit() (0 unless it returned submitted).
        uint32_t frameCount() const noexcept { return frames_; }
        bool     lost() const noexcept;
        uint32_t restoreCount() const noexcept { return restores_; }
        uint32_t lastVertexCount() const noexcept { return lastVertices_; }

        // v0.29.0: what the sink could not draw, over its life. gradientError: why the gradient program is missing
        // ("" when it was built; the sink is ok() either way). gradientsNotDrawn: gradient draws that drew nothing for
        // want of it. staleTextRuns: text runs drawn as nothing because their atlas generation was not the atlas's.
        const char* gradientError() const noexcept { return gradientError_.c_str(); }
        uint32_t gradientsNotDrawn() const noexcept { return gradientsNotDrawn_; }
        uint32_t staleTextRuns() const noexcept { return staleTextRuns_; }

        // For tests: sinks built (or rebuilt after a restore) from now on give the gradient program a fragment shader
        // that does not compile, as a browser that refused it would; false stops. Main thread.
        static void refuseGradientProgramForTesting(bool on) noexcept;

        // v0.29.0: gradient runs (the header). off, the default: every gradient one call, exactly the sink's draws
        // before gradient runs existed (no table, no instance buffer, no other uniform). Off by default because
        // batching saves draw calls and costs a table read per pixel, and here, measured in headless Chromium
        // (SwiftShader, software, 2026-12-16, a shared machine; no real GPU measured), the reads won: 200 runs of n
        // gradients, a frame's ms one call each / batched: boxes of 3 px (the calls' cost alone), n = 2 8.3 / 8.6,
        // 4.9 / 6.5 and 4.5 / 5.2; 4 12.2 / 12.2, 6.1 / 7.6 and 5.8 / 5.9; 8 17.3 / 13.5, 12.8 / 9.6 and 11.0 / 7.6;
        // boxes of 18 px, 2 7.3 / 8.3, 3 8.1 / 11.5, 4 11.1 / 13.5, 8 18.7 / 23.2. automatic: a run of eight or more
        // drawing gradient draws is one call (BgfxSink batches from 4); always: a run of one too. A sink starts as the
        // environment's GRADIENT_BATCH says (funkgui::env: 1 or auto automatic, always always, else off).
        // gradientBatchReady: the batched program and its table were built. lastGradientCalls / lastGradientBatchedCalls: the draw calls the last
        // submit() made for gradient draws, and those of them that were batched.
        enum class GradientBatching : uint8_t { automatic, off, always };
        void setGradientBatching(GradientBatching mode) noexcept { batching_ = mode; }
        GradientBatching gradientBatching() const noexcept { return batching_; }
        bool gradientBatchReady() const noexcept { return gradientBatchProgram_ != 0; }
        uint32_t lastGradientCalls() const noexcept { return lastGradientCalls_; }
        uint32_t lastGradientBatchedCalls() const noexcept { return lastGradientBatched_; }
        // For tests: sinks built (or rebuilt) from now on build no batched gradient program, as a browser that refused
        // it; false stops. Main thread.
        static void refuseGradientBatchForTesting(bool on) noexcept;

        // For tests: the drawing buffer as an Image (canvas/SoftRaster.h: RGBA8 rows from the top-left; alpha is 255,
        // the canvas is opaque) at the size of the last submit(). Call it in the task that called submit(): the
        // browser clears an unpreserved drawing buffer once it has presented it. An Image with w == 0 when nothing was
        // drawn, the context is lost or the read failed.
        Image readPixels();

    private:
        bool build();                                // program, vertex array, buffer, texture; false with error_ set
        void drop() noexcept;                        // deletes them (a lost context's objects: only the names)

        // em_webgl_context_callback, registered on the canvas with `this` as the user data.
        static bool onContextLost(int eventType, const void* reserved, void* self);
        static bool onContextRestored(int eventType, const void* reserved, void* self);

        std::string selector_;
        std::string error_;
        std::uintptr_t context_ = 0;                 // EMSCRIPTEN_WEBGL_CONTEXT_HANDLE; 0 = none
        bool     ready_ = false;                     // build() succeeded on the context as it is now
        bool     lostEvent_ = false;                 // between webglcontextlost and webglcontextrestored

        uint32_t program_ = 0;                       // GL names; 0 = none
        uint32_t vertexArray_ = 0;
        uint32_t buffer_ = 0;
        uint32_t texture_ = 0;
        int      uViewSize_ = -1;                    // uniform location

        // v0.20.0: the image program (vs_custom + fs_image), its vertex array over buffer_, its uniforms, and this
        // context's picture textures (id, the registry's revision, the GL name), swept by images::generation().
        uint32_t imageProgram_ = 0;
        uint32_t imageVertexArray_ = 0;
        int      uImageViewSize_ = -1, uImageRect_ = -1, uImageUv_ = -1, uImageClamp_ = -1, uImageMask_ = -1;
        struct ImageTexture
        {
            uint32_t id = 0;
            uint64_t revision = 0;
            uint32_t name = 0;
        };
        std::vector<ImageTexture> imageTextures_;
        uint64_t imagesSwept_ = 0;
        uint32_t imageTexture(uint32_t id, int& w, int& h);  // its GL name and size; 0 when id is not registered
        void sweepImages();
        // v0.29.0: the gradient program (vs_custom + fs_gradient), its vertex array over buffer_, its uniforms.
        uint32_t gradientProgram_ = 0;
        uint32_t gradientVertexArray_ = 0;
        int      uGradViewSize_ = -1, uGradRect_ = -1, uGradRadii_ = -1, uGradGeom_ = -1, uGradParams_ = -1,
                 uGradRange_ = -1, uGradPos_ = -1, uGradCol_ = -1;
        std::string gradientError_;                  // v0.29.0: why gradientProgram_ is 0 ("" when built)
        // v0.29.0: the batched gradient program, its vertex array (the unit quad, its indices, the instance buffer),
        // the table texture, and the gradient runs of the last submit().
        static GradientBatching batchingFromEnvironment() noexcept;
        void buildGradientBatch();
        GradientBatching batching_ = batchingFromEnvironment();
        uint32_t gradientBatchProgram_ = 0;
        uint32_t gradientBatchVertexArray_ = 0;
        uint32_t quadBuffer_ = 0, quadIndices_ = 0, instanceBuffer_ = 0, tableTexture_ = 0;
        int      uBatchViewSize_ = -1;
        uint32_t lastGradientCalls_ = 0, lastGradientBatched_ = 0;
        std::vector<float> batchRecords_, batchTexels_;
        uint32_t gradientsNotDrawn_ = 0;
        uint32_t staleTextRuns_ = 0;
        // v0.29.0: the dynamic glyph atlas's texture (0 = none yet), what it holds, and the GPU plan.
        uint32_t textTexture_ = 0;
        fonts::AtlasUpload textUpload_;
        uint32_t textAtlas(uint32_t& generation, int& side);   // brings the texture up to date; its GL name or 0
        std::vector<DrawStep> plan_;                 // steps_ with text steps joined (coalesceText)
        std::vector<DrawStep> steps_;                // the frame's draw calls (drawSteps), capacity kept

        std::vector<Vtx> scratch_;                   // 6 * (prims + image + gradient draws), capacity kept
        uint32_t frames_ = 0;
        uint32_t restores_ = 0;
        uint32_t lastVertices_ = 0;
        int      lastW_ = 0, lastH_ = 0;             // the last submit()'s physical size (readPixels)
    };
}

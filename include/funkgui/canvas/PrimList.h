#pragma once

// A recorded frame (02 §3.2): what Canvas::end() returns, what BgfxSink submits, what the dump (§3.8) writes and parses
// and what the fingerprint (§3.9) hashes. Declared in v0.2.0 (frozen since); clear(), writeText() and parseText()
// are implemented with the recorder (v0.3.0).

#include <funkgui/canvas/Axis.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Prim.h>
#include <funkgui/canvas/Tags.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>

#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>
#include <vector>

namespace funkgui
{
    struct FrameInfo
    {
        int      logicalW = 0, logicalH = 0;
        float    dpi = 1.0f;                  // physical / logical height (HR)
        Col      clear{};                     // the theme's ground
        float    textGamma = 1.0f;
        int      theme = 0;
        float    seconds = 0.0f;              // u_viewSize.w
        uint32_t frame = 0;
        float    dt = 0.0f;
        bool     fixedClock = false;          // dump "clock fixed": a HeadlessHost or a FIXED_DT capture
        // v0.2.0 additions for the dump's view line and overflow count (02 §3.8, §4.5), which FrameInfo did not carry:
        bool     displayLinked = false;       // "clock displaylink" (else "timer") when not fixedClock
        float    fps = 0.0f;                  // measured frame rate ("fps 0.0" for a fixed clock)
        bool     fullRate = false;            // "rate full" / "rate idle"
        uint32_t overflows = 0;               // BgfxSink drops so far ("overflow N"; 0 = no line)
    };

    // ---- v0.19.0 addition: a shader draw (Canvas::shader) -----------------------------------------------------------
    // A rectangle that a host's own fragment shader fills, in order with the primitives: it is drawn after
    // prims[at - 1] and before prims[at] (at == prims.size(): after every primitive), and several at one position draw
    // in the order they were recorded. Kept beside the prims, never among them: the Prim layout, funkgui::expand's vertex stream and
    // the UI shaders are untouched, and a frame without shader draws is exactly what it was before v0.19.0.
    //
    // Who draws what (each a stated behaviour):
    // - BgfxSink (gpu/BgfxSink.h): the program registered under `id` (gpu/ShaderLibrary.h) over `rect`, scissored to
    //   rect ∩ clip; nothing when no program is registered under it or bgfx refused it.
    // - SoftRaster (canvas/SoftRaster.h; HeadlessHost::writePng and every probe PNG): an opaque placeholder over
    //   rect ∩ clip at its place in the order (a dark fill, a lighter 1 device px border, diagonal stripes).
    // - WebGlSink (web/WebGlSink.h): nothing (a browser has no shaderc); the primitives around it draw as ever.
    // - The dump (PrimList::writeText): a "shader" line at its place among the "p" lines. Fingerprints: canvas/
    //   Fingerprint.h.
    struct ShaderDraw
    {
        static constexpr int kMaxParams = 16;

        uint32_t id = 0;                      // the host's program id (shaders::set)
        uint32_t at = 0;                      // the primitives recorded before it (counted after a clip cut them)
        Rect     rect{};                      // logical px, as recorded: u_rect; v_uv runs 0..1 across it
        Rect     clip{};                      // the clip in force when recorded (the open clips intersected), or {}
        bool     clipped = false;             // whether a clip was in force
        bool     live = false;                // the canvas's live flag when recorded (Canvas::setLive)
        Tag      tag = 0;                     // the canvas's tag when recorded
        float    params[kMaxParams] = {};     // u_params[0..3], in order; what the call did not give is 0
    };
    static_assert(std::is_trivially_copyable_v<ShaderDraw>, "a ShaderDraw is plain data");

    // ---- v0.20.0 addition: an image draw (Canvas::image) ------------------------------------------------------------
    // A picture of the registry (canvas/Images.h) drawn into `dst`, in order with the primitives and the shader draws:
    // after prims[at - 1] and before prims[at], and after shaders[shaderAt - 1] and before shaders[shaderAt] (both
    // counts are what had been recorded before it), so a frame draws its shader and image draws in the order they
    // were recorded, each at its place among the primitives. Kept beside the prims, as shader draws are: the Prim
    // layout, funkgui::expand's vertex stream and the UI shaders are untouched, and a frame without image draws is
    // exactly what it was before v0.20.0.
    //
    // What every sink draws (SoftRaster, BgfxSink, WebGlSink; the rule is SoftRaster's and shaders/fs_image.sc's):
    // - the samples whose centres lie in the half-open quad `dst` grown by kImageApron (canvas/Expand.h) on every side,
    //   ∩ the clip when clipped (a primitive's rule; the clip is the GPU sinks' scissor, never a cut of the quad);
    // - each with coverage = (1 - smoothstep(-aa, aa, d)) * opacity, aa = 1 / dpi (one device px, the rrects' edge)
    //   and d the signed distance to the rounded rectangle dst with corner radius min(radius, w / 2, h / 2): the edge
    //   of rrect(dst, radius, ...) exactly, soft over two device px;
    // - and the colour of the picture's level imageLevel() (canvas/Expand.h) sampled bilinearly, premultiplied, at
    //   the point of `uv` (0..1 of the picture: the sub-rectangle stretched over dst) that the sample's place in dst
    //   maps to, clamped to the centres of the outermost texels inside uv, so nothing outside uv bleeds in and the
    //   apron repeats the edge; unpremultiplied and blended source-over as the primitives are (BGFX_STATE_BLEND_ALPHA).
    // A picture that is not in the registry when the frame is drawn draws nothing. The dump (PrimList::writeText)
    // writes an "image" line at its place; fingerprints: canvas/Fingerprint.h.
    struct ImageDraw
    {
        uint32_t id = 0;                      // the registry's id (images::set)
        uint32_t at = 0;                      // the primitives recorded before it (counted after a clip cut them)
        uint32_t shaderAt = 0;                // the shader draws recorded before it
        Rect     dst{};                       // logical px, as recorded
        Rect     uv{ 0.0f, 0.0f, 1.0f, 1.0f };   // the sub-rectangle of the picture, inside 0..1, w and h > 0
        float    radius = 0.0f;               // logical px, >= 0
        float    opacity = 1.0f;              // 0..1
        Rect     clip{};                      // the clip in force when recorded (the open clips intersected), or {}
        bool     clipped = false;             // whether a clip was in force
        bool     live = false;                // the canvas's live flag when recorded (Canvas::setLive)
        Tag      tag = 0;                     // the canvas's tag when recorded
    };
    static_assert(std::is_trivially_copyable_v<ImageDraw>, "an ImageDraw is plain data");

    // ---- v0.29.0 addition: a gradient draw (Canvas::gradient) ------------------------------------------------------
    // A rounded rectangle filled with a gradient (canvas/Gradient.h), in order with the primitives, the shader draws
    // and the image draws: after prims[at - 1] and before prims[at], after shaders[shaderAt - 1] and before
    // shaders[shaderAt], after images[imageAt - 1] and before images[imageAt] (each count is what had been recorded
    // before it), so a frame draws its side draws in the order they were recorded, each at its place among the
    // primitives. Shader and image draws keep exactly the fields they had: a gradient draw knows where it stands among
    // them, they need not know of it, and a frame without gradient draws is exactly what it was before v0.29.0 (the
    // Prim layout, the vertex and instance streams, the UI shaders, the dump and the fingerprints).
    //
    // The colour rule, which SoftRaster, BgfxSink (shaders/fs_gradient.sc) and WebGlSink (the same file as GLSL ES 3.00)
    // implement alike, from the numbers canvas/Expand.h gradientShading() computes once on the CPU:
    // - the samples whose centres lie in `rect` grown by kImageApron (canvas/Expand.h) on every side, ∩ the clip when
    //   clipped (the GPU sinks' scissor; the quad is never cut);
    // - each at (px, py), logical px from rect's top-left corner, gets the gradient parameter t of its kind
    //   (canvas/Gradient.h: linear, radial, conic, diamond; conic's angle by a polynomial arctangent good to 1e-6
    //   radians, the same expression in every sink), then the spread (pad, repeat, reflect over first..last stop);
    // - the colour: the stops' colours premultiplied (r a, g a, b a, a, each channel / 255), interpolated linearly
    //   between the two stops around t (before the first stop: the first colour; at or after the last: the last; a
    //   hard stop switches at its position), then unpremultiplied (rgb / max(a, 1e-5), at most 1);
    // - the alpha: that a times coverage = (1 - smoothstep(-aa, aa, d)) * opacity, aa = 1 / dpi and d the signed
    //   distance to the rounded rectangle rect with corner radii (tl, tr, br, bl), each at most half the shorter side,
    //   the one of the sample's quadrant: rrect4()'s edge exactly;
    // - blended source-over in the stored values as every primitive is (BGFX_STATE_BLEND_ALPHA). No dithering: an
    //   8-bit target may band on a long, shallow gradient, alike in every sink.
    // The dump (PrimList::writeText) writes a "gradient" line at its place; fingerprints: canvas/Fingerprint.h.
    struct GradientDraw
    {
        uint32_t at = 0;                      // the primitives recorded before it (counted after a clip cut them)
        uint32_t shaderAt = 0;                // the shader draws recorded before it
        uint32_t imageAt = 0;                 // the image draws recorded before it
        Rect     rect{};                      // logical px, as recorded
        float    radii[4] = {};               // tl, tr, br, bl, logical px, 0..half the shorter side
        float    opacity = 1.0f;              // 0..1
        Gradient gradient{};                  // sanitised (canvas/Gradient.h): never none, 1..8 ascending stops
        Rect     clip{};                      // the clip in force when recorded (the open clips intersected), or {}
        bool     clipped = false;             // whether a clip was in force
        bool     live = false;                // the canvas's live flag when recorded (Canvas::setLive)
        Tag      tag = 0;                     // the canvas's tag when recorded
    };
    static_assert(std::is_trivially_copyable_v<GradientDraw>, "a GradientDraw is plain data");

    // ---- v0.29.0 addition: a text run (Canvas::text with TextStyle::font != 0) ----------------------------------------
    // One call's glyphs in a loaded face (text/Fonts.h), in order with everything else: after prims[at - 1] and before
    // prims[at], after shaders[shaderAt - 1], images[imageAt - 1] and gradients[gradientAt - 1] and before the next of
    // each (each count is what had been recorded before it), as GradientDraw's rule. The other draws keep exactly the
    // fields they had, and a frame without text runs is exactly what it was (the Prim layout, the vertex and instance
    // streams, the UI shaders, the dump, the fingerprints, the draw steps). Text in the bundled face (font 0) is never
    // a run: it stays text primitives.
    //
    // Each glyph is a quad in logical px with its texel rectangle in the dynamic glyph atlas (text/Fonts.h) of
    // generation `atlas`, already cut to the clip in force when it was recorded (as Canvas::popClip cuts a text
    // primitive: a glyph wholly outside is dropped, one across an edge is cut there with its texel coordinates
    // interpolated), so no sink needs a scissor for it. What every sink draws, glyph by glyph: the text primitive
    // canvas/Expand.h glyphPrim() makes of it (kind text, the run's colour, d1 = weight, aa, gamma; uv = texels / the
    // atlas side when drawn), through fs_ui.sc's TEXT branch (SoftRaster's mirror of it) with the dynamic atlas in
    // place of the bundled one: the bundled text's maths, unchanged. A run whose generation is not the atlas's when it
    // is drawn draws nothing. The dump (PrimList::writeText) writes a "text" line and its "tg" lines at its place;
    // fingerprints: canvas/Fingerprint.h.
    struct RunGlyph
    {
        float    x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;   // the quad, logical px (cut to the clip)
        float    u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;   // texels in the dynamic atlas (cut likewise)
        uint16_t font = 0;                    // the face the glyph came from (the run's, or a fallback)
        uint16_t reserved = 0;                // 0
        uint32_t glyph = 0;                   // its glyph index in that face
    };
    static_assert(sizeof(RunGlyph) == 40 && std::is_trivially_copyable_v<RunGlyph>, "a RunGlyph is 40 bytes of data");

    struct TextRun
    {
        uint32_t at = 0;                      // the primitives recorded before it (counted after a clip cut them)
        uint32_t shaderAt = 0;                // the shader draws recorded before it
        uint32_t imageAt = 0;                 // the image draws recorded before it
        uint32_t gradientAt = 0;              // the gradient draws recorded before it
        uint32_t first = 0, count = 0;        // its glyphs: PrimList::runGlyphs[first, first + count), count >= 1
        uint16_t font = 0;                    // TextStyle::font of the call (>= 1)
        uint32_t colour = 0;                  // RGBA8 packed as Prim::c0
        float    weight = 0.0f;               // TextStyle::weight
        float    aa = 0.0f;                   // the feather half-width in field units (Canvas::text's, as for font 0)
        float    gamma = 1.0f;                // FrameInfo::textGamma when recorded
        uint32_t atlas = 0;                   // the atlas generation its texel coordinates belong to
        Rect     bounds{};                    // the union of its glyph quads (logical px)
        Rect     clip{};                      // the clip in force when recorded (the open clips intersected), or {}
        bool     clipped = false;             // whether a clip was in force
        bool     live = false;                // the canvas's live flag when recorded (Canvas::setLive)
        Tag      tag = 0;                     // the canvas's tag when recorded
    };
    static_assert(std::is_trivially_copyable_v<TextRun>, "a TextRun is plain data");

    struct PrimList
    {
        FrameInfo            info{};
        std::vector<Prim>    prims;
        std::vector<AxisRec> axes;
        uint32_t missingGlyphs = 0;           // codepoints not in the atlas (HR drops them silently, A §2.5)
        uint32_t missingFirst[8] = {};        // the first distinct missing codepoints, for the dump
        // v0.19.0: the frame's shader draws in recording order, so `at` never decreases along the vector (Canvas keeps
        // it so; a sink, SoftRaster or the dump given one that does draws or writes that draw as early as it can).
        std::vector<ShaderDraw> shaders;
        // v0.20.0: the frame's image draws in recording order (`at` and `shaderAt` never decrease along the vector),
        // and the draw statistics a probe reads off HeadlessHost::draw(): images.size() pictures drawn, and
        // missingImages calls of Canvas::image that named an id the registry did not hold (each recorded nothing).
        std::vector<ImageDraw> images;
        uint32_t missingImages = 0;
        // v0.29.0: the frame's gradient draws in recording order (`at`, `shaderAt` and `imageAt` never decrease).
        std::vector<GradientDraw> gradients;
        // v0.29.0: the frame's text runs in recording order (`at`, `shaderAt`, `imageAt` and `gradientAt` never
        // decrease), and their glyphs, run after run (each run's `first` is the glyphs recorded before it).
        std::vector<TextRun>  textRuns;
        std::vector<RunGlyph> runGlyphs;
        // v0.29.0: Canvas calls refused because a value was not finite (canvas/Canvas.h, "values that are not
        // finite"); each recorded nothing. A "rejected N" line in the dump when not 0, after the "images" line.
        uint32_t rejected = 0;

        void clear();                         // empties everything, keeps the vectors' capacity
        // Dump v2 (§3.8); false on a write error. v0.19.0: each shader draw is a line before the "p" line of prims[at]
        // (after the last "p" line when at == prims.size()):
        //   shader 7 at 12  rect 10 20 200 100  clip 0 0 400 300  params 0.5 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0  live 0  t X
        // "clip -" when no clip was in force, all 16 params always, "t NAME" only when tagged (as on a "p" line).
        // v0.20.0: each image draw is an "image" line in drawing order among the "p" and "shader" lines, and
        // missingImages, when not 0, an "images missing N" line after the "glyphs" line:
        //   image 3 at 12 shader 1  dst 10 20 64 48  uv 0 0.125 1 0.75  radius 6  opacity 1  clip -  live 0  t X
        // v0.29.0: each gradient draw is a "gradient" line in drawing order among the others (src/canvas/PrimList.cpp
        // has the grammar):
        //   gradient at 12 shader 1 image 0  rect 10 20 200 100  radii 6 6 6 6  opacity 1  linear pad  angle 90
        //     centre 0.5 0.5  radius 0.5 0.5  stops 2 0 ff0000ff 1 0000ffff  clip -  live 0  t X       (one line)
        // v0.29.0: each text run is a "text" line in drawing order among the others, followed by one "tg" line per
        // glyph (src/canvas/PrimList.cpp has the grammar):
        //   text at 12 shader 0 image 0 gradient 0  font 2  colour ffe4eaec  weight 0 aa 0.0347 gamma 1  atlas 1
        //     glyphs 2  clip -  live 0  t X                                                                  (one line)
        //   tg 10 20 18.5 31  uv 1 1 9.5 12  font 2 glyph 36
        bool writeText(std::FILE*) const;
        // Accepts HR's v1 and v2; false on malformed input. A "shader" line (v2 only) must have at == the number of "p"
        // lines before it; an "image" line (v2 only) at == the "p" lines and shader == the "shader" lines before it;
        // a "gradient" line (v2 only, v0.29.0) at, shader and image == the "p", "shader" and "image" lines before it;
        // a "text" line (v2 only, v0.29.0) at, shader, image and gradient likewise, and exactly its glyph count of "tg"
        // lines right after it (and "tg" lines nowhere else).
        static bool parseText(std::string_view, PrimList&);
    };
}

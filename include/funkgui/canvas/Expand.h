#pragma once

// The vertex expansion (02 §3.2, §3.11 fg.canvas.expansion): a Prim becomes HR's six non-indexed 64-byte vertices
// a, b, c, a, c, d (SdfCanvas::quad). a = (x0, y0) with local (d0.x, d0.y), b = (x1, y0) with (e0.x, d0.y),
// c = (x1, y1) with (e0.x, e0.y), d = (x0, y1) with (d0.x, e0.y); every vertex carries the Prim's c0, c1, d0[2..3],
// d1 and d2. The tag stays on the CPU. A pure function with no bgfx, so it is testable headless: BgfxSink (Gpu)
// uploads exactly this stream, whose layout matches BgfxContext's vertex layout (A §2.2).
//
// Declared in G2 (v0.2.0, frozen at FZ1); implemented by G3 with BgfxSink (the recorder-parity spike).

#include <funkgui/canvas/Prim.h>
#include <funkgui/canvas/PrimList.h>

#include <cstdint>
#include <type_traits>
#include <vector>

namespace funkgui
{
    struct Vtx                                   // HR SdfCanvas.h:91-98; offsets 0, 8, 12, 16, 32, 48
    {
        float    x, y;                           // logical px
        uint32_t c0, c1;                         // Color0 / Color1, RGBA8 normalised
        float    d0[4];                          // TexCoord0
        float    d1[4];                          // TexCoord1
        float    d2[4];                          // TexCoord2
    };
    static_assert(sizeof(Vtx) == 64 && std::is_trivially_copyable_v<Vtx>, "Vtx is HR's 64-byte vertex (A §2.2)");

    inline constexpr int kVerticesPerPrim = 6;

    // The six vertices of one primitive into out[0..5].
    void expand(const Prim&, Vtx* out) noexcept;

    // Every primitive of the list, in order, into out: resized to kVerticesPerPrim * prims.size(), capacity kept.
    // Shader and image draws are not in it (v0.19.0: expandShader below; v0.20.0: expandImage).
    void expand(const PrimList&, std::vector<Vtx>& out);

    // ---- v0.19.0 additions: shader draws (Canvas::shader, PrimList::shaders) ----------------------------------------
    // What BgfxSink does with a frame that has shader draws, as pure functions with no bgfx, so that the split, the
    // vertices and the scissor are testable headless (fg.canvas.shader) and SoftRaster can follow the same order.

    // The six vertices of one shader draw's quad into out[0..5], in expand()'s corner order a, b, c, a, c, d over the
    // rect's corners: x, y are the corner in logical px (a_position) and d0 = (u, v, px, py) there (a_texcoord0: u, v
    // run 0..1 across the rect, y down; px, py are logical px from its top-left corner, 0..w and 0..h). Everything
    // else is 0. FunkGui's custom vertex shader (shaders/vs_custom.sc) passes d0.xy on as v_uv and d0.zw as v_px. The
    // clip is not applied here (the scissor is shaderPixels).
    void expandShader(const ShaderDraw&, Vtx* out) noexcept;

    // One draw call of a frame: a run of primitives with the UI program, or one shader draw with its own program, or
    // (v0.20.0) one image draw with the image program.
    struct DrawStep
    {
        enum class Kind : uint8_t { prims, shader, image, gradient, text };   // v0.29.0: gradient, text
        Kind     kind = Kind::prims;
        uint32_t first = 0;                      // prims: the run's first primitive; shader: its index in list.shaders;
                                                 // image: its index in list.images; gradient: in list.gradients;
                                                 // text: the first text run's index in list.textRuns
        uint32_t count = 0;                      // prims: how many (>= 1); shader, image, gradient: 1; text: runs (>= 1)
    };

    // The frame's draw calls in drawing order, into out (cleared, capacity kept): the primitives split into runs at
    // every shader and image draw, each of those between the runs at its place, and no empty run. Without shader and
    // image draws it is one run of every primitive (nothing for an empty list): the one draw call a frame always had.
    // Shader and image draws follow each other in recording order (an image draw comes after the list.shaders[i] with
    // i < its shaderAt and before the others). A draw whose `at` is past the end draws after every primitive; one whose
    // `at` is below an earlier draw's (out of order: Canvas never records that) draws right after that earlier one.
    // The dump and SoftRaster follow these steps too.
    // v0.29.0: gradient draws join the same order: one comes after the shader and image draws recorded before it
    // (shaders[0 .. shaderAt), images[0 .. imageAt)) and before the others; a list without them gives the steps it
    // always gave.
    // v0.29.0: text runs join the same order: one comes after the shader, image and gradient draws recorded before it
    // and before the others, and runs recorded one after another with nothing between them are one step (count runs),
    // so a sink draws them with one draw call. A list without text runs gives the steps it always gave.
    void drawSteps(const PrimList&, std::vector<DrawStep>& out);

    // A rectangle of physical pixels (BgfxSink's scissor): x, y from the top-left, w x h of them.
    struct PixelRect
    {
        int x = 0, y = 0, w = 0, h = 0;
    };

    // The pixels a shader draw may write in a physW x physH frame of `info`: those whose centres lie in the
    // half-open rect ∩ clip (SoftRaster's and the rasterisers' rule, so the scissor follows the quad's own edges and a
    // clipped primitive's cut ones), clamped to the frame. Logical px map to physical by physW / logicalW in x and
    // physH / logicalH in y, as the vertex shaders map them. Empty (w or h 0) when no pixel qualifies or the frame
    // has no size.
    PixelRect shaderPixels(const ShaderDraw&, const FrameInfo&, int physW, int physH) noexcept;

    // ---- v0.20.0 additions: image draws (Canvas::image, PrimList::images) -------------------------------------------
    // The image program's half of the work as pure functions, testable headless (fg.canvas.image) and shared by
    // SoftRaster, BgfxSink and WebGlSink, so all three cover, sample and scissor alike.

    // The apron around an image's dst, in logical px on every side: the rrect's (Canvas::rrect pads 1.5), so the
    // antialiased edge is drawn whole at dpi 2 / 3 and above.
    inline constexpr float kImageApron = 1.5f;

    // The six vertices of one image draw's quad into out[0..5], in expand()'s corner order a, b, c, a, c, d over the
    // corners of dst grown by kImageApron: x, y are the corner in logical px and d0 = (u, v, px, py) there, where px,
    // py are logical px from dst's top-left corner (-kImageApron .. w + kImageApron) and u = px / w, v = py / h (0..1
    // across dst itself). Everything else is 0. The vertex shader is the custom programs' (shaders/vs_custom.sc: d0.xy
    // becomes v_uv, d0.zw v_px). The clip is not applied here (the scissor is imagePixels).
    void expandImage(const ImageDraw&, Vtx* out) noexcept;

    // The pixels an image draw may write in a physW x physH frame of `info`: those whose centres lie in dst grown by
    // kImageApron, ∩ the clip when clipped, clamped to the frame (shaderPixels' rule and mapping). Empty when none.
    PixelRect imagePixels(const ImageDraw&, const FrameInfo&, int physW, int physH) noexcept;

    // The level of a picW x picH picture (images::levelCount levels) that an image draw samples at dpi: the largest l
    // with 2^l <= the texels of uv per device px along the axis that has more of them (uv.w * picW / (dst.w * dpi) and
    // uv.h * picH / (dst.h * dpi)), at most the last level; 0 when the picture is shown at its size or larger, or the
    // numbers are not finite. One level for the whole draw, so the level never depends on a pixel's derivatives and
    // every sink samples the same texels.
    int imageLevel(const ImageDraw&, float dpi, int picW, int picH) noexcept;

    // Where an image draw samples level `level` of a picW x picH picture, in the texture's 0..1 coordinates: a point
    // of dst at (u, v) (0..1 across dst) samples (uv.x + u * uv.w, uv.y + v * uv.h), clamped to [lo, hi] per axis,
    // where lo and hi are the centres of the outermost texels of that level that uv covers (half a texel inside uv's
    // edges); when uv is narrower than one texel of the level, lo = hi = its middle. The sinks pass these as uniforms.
    struct ImageSampling
    {
        float u0 = 0.0f, v0 = 0.0f, du = 1.0f, dv = 1.0f;   // uv as given
        float loU = 0.0f, loV = 0.0f, hiU = 1.0f, hiV = 1.0f;
    };
    ImageSampling imageSampling(const ImageDraw&, int level, int picW, int picH) noexcept;

    // ---- v0.26.0 additions: primitives as instances (BgfxSink) ------------------------------------------------------
    // BgfxSink draws a frame's primitives as instances of one quad: each primitive is one 80-byte record (five vec4 of
    // bgfx instance data, i_data0..i_data4), and the instanced UI vertex shader (shaders/vs_ui_inst.sc) makes from it
    // the vertices expand() writes, so 80 bytes per primitive reach the GPU where expand() writes 384. The vertices are
    // the same bit for bit (every corner the shader makes is expand()'s Vtx, its colours the values the vertex fetch
    // makes of Color0 and Color1), so the frame is the same pixel for pixel, and fs_ui.sc is unchanged. expand() stays
    // the reference: fg.canvas.instance proves instanceCorner(instance(p), k) equal to the k-th Vtx of expand(p) for
    // every primitive it records, and fg.gpu.instancing compares the two paths' pixels on the GPU. Pure functions with
    // no bgfx, testable headless.

    struct Inst
    {
        float rect[4];                           // i_data0: x0, y0, x1, y1 (the quad, the Prim's)
        float d0[4];                             // i_data1: Prim::d0 (the TL local x, y, or text u0, v0; hw, hh)
        float e0d2[4];                           // i_data2: Prim::e0[0], e0[1] (the BR local x, y), d2[0], d2[1]
        float d1[4];                             // i_data3: Prim::d1
        float packed[4];                         // i_data4: three integers below 2^24, each exact in a float, and
                                                 // Prim::d2[3] (the flags) as it is:
                                                 // [0] c0's r | g << 8 | b << 16 (Prim::c0's bytes 0..2)
                                                 // [1] c0's a | c1's r << 8 | c1's g << 16
                                                 // [2] c1's b | c1's a << 8 | kind << 16 (the kind: Prim::d2[2])
    };
    static_assert(sizeof(Inst) == 80 && std::is_trivially_copyable_v<Inst>, "Inst is five vec4 of instance data");

    inline constexpr int kInstanceBytes = static_cast<int>(sizeof(Inst));

    // Whether p can be drawn as an instance: its kind, d2[2], is an integer from 0 to 255 held exactly (0 as +0), so
    // that the record gives back its very bits. Every primitive a Canvas records is; a PrimList built by hand with
    // another kind draws as expand()'s vertices instead (instances() below), so it too draws as it always did.
    bool instanceable(const Prim&) noexcept;

    // p's record (for a p that is not instanceable, the kind it gives back is not p's).
    Inst instance(const Prim& p) noexcept;

    // Every primitive of the list, in order, into out (resized to prims.size(), capacity kept). False, with out
    // unspecified, when one is not instanceable: BgfxSink then draws the frame's primitives as expand()'s vertices.
    bool instances(const PrimList&, std::vector<Inst>& out);

    // The vertex shader's half on the CPU: corner k (0..5, expand()'s order a, b, c, a, c, d) of an instance as
    // shaders/vs_ui_inst.sc makes it, step for step, with its colours as the bytes the shader looks up in
    // unorm8Values() (a Vtx holds them packed). For an instanceable p, instanceCorner(instance(p), k) is the k-th Vtx
    // of expand(p), bit for bit.
    Vtx instanceCorner(const Inst&, int k) noexcept;

    // What the instanced shader gives a colour byte c: unorm8Values()[c] = c / 255 rounded to the nearest float, the
    // conversion of a normalised Uint8 that Metal, Vulkan and Direct3D 11 define for the vertex fetch (checked bit for
    // bit on Metal by fg.gpu.instancing). BgfxSink passes the 256 values to the shader as the uniform u_unorm8 (64
    // vec4): a table, so the value never depends on how a shader compiler divides.
    const float* unorm8Values() noexcept;

    // ---- v0.29.0 additions: gradient draws (Canvas::gradient, PrimList::gradients) -------------------------------------
    // The gradient program's half of the work as pure functions, shared by SoftRaster, BgfxSink and WebGlSink.

    // The six vertices of one gradient draw's quad, as expandImage's over rect grown by kImageApron: d0 = (u, v, px, py)
    // with px, py logical px from rect's top-left corner. The vertex shader is shaders/vs_custom.sc.
    void expandGradient(const GradientDraw&, Vtx* out) noexcept;

    // The pixels a gradient draw may write (imagePixels' rule: rect grown by kImageApron, ∩ the clip when clipped).
    PixelRect gradientPixels(const GradientDraw&, const FrameInfo&, int physW, int physH) noexcept;

    // What every sink evaluates a gradient draw with (shaders/fs_gradient.sc's uniforms, in its order), computed once
    // here in double and rounded to float:
    // - geom: linear (A, B, C, 0) with t = A px + B py + C; radial and diamond (Sx, Sy, Ox, Oy) with the point
    //   q = (px Sx + Ox, py Sy + Oy) (t = |q|, or |q.x| + |q.y|); conic (centre x, centre y in px from rect's top-left,
    //   the start in turns 0..1, 0);
    // - params: (kind 1..4 as Gradient::Kind, spread 0..2 as Gradient::Spread, opacity, stop count 1..8);
    // - range: (the first stop's position, the period last - first; 0 when the spread is pad or the period is below
    //   1e-6: no tiling), 0, 0;
    // - pos[i].x: stop i's position (the unused ones repeat the last); col[i]: its colour premultiplied, channels / 255
    //   (the unused ones repeat the last);
    // - radii: tl, tr, br, bl.
    struct GradientShading
    {
        float rect[4] = {};
        float radii[4] = {};
        float geom[4] = {};
        float params[4] = {};
        float range[4] = {};
        float pos[Gradient::kMaxStops][4] = {};
        float col[Gradient::kMaxStops][4] = {};
    };
    GradientShading gradientShading(const GradientDraw&) noexcept;

    // The conic angle every sink takes, in turns 0..1 clockwise from up, of the vector (x, y) (y down): a polynomial
    // arctangent (Abramowitz and Stegun 4.4.49, within about 1e-6 radians in float), the expression fs_gradient.sc
    // evaluates; 0 for (0, 0).
    float gradientTurns(float x, float y) noexcept;

    // ---- v0.29.0 additions: text runs (Canvas::text with font != 0, PrimList::textRuns) ------------------------------
    // Every sink draws a run's glyphs as text primitives of fs_ui.sc's TEXT branch (and SoftRaster's mirror of it), with
    // the dynamic glyph atlas (text/Fonts.h) bound in place of the bundled one: no shader of its own.

    // The text primitive a sink draws for glyph g of run r when the atlas is atlasSide texels square: the quad g.x0..y1,
    // uv = g's texels / atlasSide (exact: the side is a power of two), c0 = c1 = r.colour, d1 = (weight, aa, gamma, 0),
    // d2 = (0, 0, kind text, the live flag when r.live), r's tag; everything else 0. A Canvas records the very same
    // numbers for a bundled glyph (Canvas::text), so the expansion, the instance and the shader treat both alike.
    Prim glyphPrim(const TextRun& r, const RunGlyph& g, int atlasSide) noexcept;

    // The GPU sinks' draw plan (BgfxSink, WebGlSink): steps (drawSteps' order) with each text step moved later, past
    // the runs of primitives after it, while none of their primitives' quads overlaps any of its runs' bounds (so no
    // pixel can tell the two orders apart: blending one over the other happens only where both cover a pixel centre),
    // joining the text steps it meets on the way into one step and the runs of primitives into one; it stops before
    // any shader, image or gradient draw and before an overlapping primitive. A frame of labels over their own boxes
    // becomes two draw calls (every box, then every label) where drawSteps gives two per label. At most `budget`
    // quad-against-bounds tests are made in a frame; past that, a text step stays where drawSteps put it. Without text
    // runs, out == steps. SoftRaster and the dump follow drawSteps itself.
    void coalesceText(const PrimList&, const std::vector<DrawStep>& steps, std::vector<DrawStep>& out,
                      uint32_t budget = 1u << 20);
}

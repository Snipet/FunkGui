#pragma once

// The gradient program for BgfxSink (v0.29.0; canvas/PrimList.h GradientDraw has the rule). Private to src/gpu/: the
// pattern of ImageGpu.h without textures. Process-wide, on bgfx's thread only. Names no JUCE symbol, so it is part of
// FunkGui::gpu with and without JUCE (cmake/FunkGuiTargets.cmake _fg_gpu_without_juce).

#include <funkgui/canvas/Expand.h>

#include <bgfx/bgfx.h>

namespace funkgui::gradients::gpu
{
    // FunkGui's custom vertex shader (shaders/vs_custom.sc) with shaders/fs_gradient.sc, built on first use after bgfx
    // started (and not retried after bgfx refused it, until bgfx starts again). Invalid while bgfx is not running on
    // FunkGui's renderer, or when it refused the program.
    bgfx::ProgramHandle program();

    // Its uniforms (fs_gradient.sc), created with the program. Invalid before.
    struct Uniforms
    {
        bgfx::UniformHandle rect = BGFX_INVALID_HANDLE;       // u_gradRect
        bgfx::UniformHandle radii = BGFX_INVALID_HANDLE;      // u_gradRadii
        bgfx::UniformHandle geom = BGFX_INVALID_HANDLE;       // u_gradGeom
        bgfx::UniformHandle params = BGFX_INVALID_HANDLE;     // u_gradParams
        bgfx::UniformHandle range = BGFX_INVALID_HANDLE;      // u_gradRange
        bgfx::UniformHandle pos = BGFX_INVALID_HANDLE;        // u_gradPos[8]
        bgfx::UniformHandle col = BGFX_INVALID_HANDLE;        // u_gradCol[8]
    };
    const Uniforms& uniforms();

    // Destroys the program, its shaders and uniforms. Called by BgfxContext::destroyResources() while bgfx is still up;
    // the program is built again at the first gradient draw after bgfx starts again.
    void releaseGpu();

    // v0.29.0: for tests (BgfxSink::setTestRefusals): program() answers invalid while set, as when bgfx refused it.
    void refuseForTesting(bool on) noexcept;
    // Whether the program exists and is not refused for a test.
    bool ready() noexcept;

    // ---- v0.29.0: the batched program (gpu/BgfxSink.h "Gradient runs") ---------------------------------------------
    // shaders/vs_gradient_batch.sc with shaders/fs_gradient_batch.sc: a run of gradient draws as instances of
    // BgfxContext's unit quad, each one 80-byte record (Record), their numbers in a table texture (one row of
    // kTableTexels RGBA32F texels each, makeTable). Built on first use after bgfx started, like program(), and only
    // where bgfx reports instancing, RGBA32F 2D textures and a largest texture of at least kTableTexels; invalid
    // otherwise (and not retried before bgfx starts again), and while refused for a test. Then every gradient draws
    // with program(), one call each, as before.
    bgfx::ProgramHandle batchProgram();
    bgfx::UniformHandle tableSampler();              // s_gradTable; invalid before batchProgram() made it

    inline constexpr int kTableTexels = 21;          // a row: fs_gradient_batch.sc's layout
    inline constexpr int kTableRows = 256;           // the most rows one table holds (gpu/BgfxSink.h)

    // One draw's record, i_data0..i_data4 of vs_gradient_batch.sc (the size of canvas/Expand.h Inst).
    struct Record
    {
        float corners[4];                            // expandGradient's a.x, a.y, c.x, c.y
        float px[4];                                 // v_px there: a's d0[2], d0[3], c's
        float clip[4];                               // gradientPixels as x0, y0, x1, y1 (top-left origin)
        float row[4];                                // x: the row in its table
        float unused[4];
    };
    static_assert(sizeof(Record) == 80, "a record is five vec4 of instance data");

    // A table of `rows` rows (1..kTableRows) of kTableTexels texels each from `texels` (rows * kTableTexels * 4
    // floats), immutable, point-sampled; invalid when bgfx refuses it (or a test does). The caller destroys it after
    // its draws are submitted: bgfx frees it after the frame that reads it.
    bgfx::TextureHandle makeTable(const float* texels, int rows);

    // One row of the table: gradientShading's numbers in fs_gradient_batch.sc's order, into out[kTableTexels * 4].
    void tableRow(const GradientShading& sh, float* out) noexcept;

    // For tests (BgfxSink::setTestRefusals): batchProgram() answers invalid while `program` is set, makeTable() while
    // `table` is.
    void refuseBatchForTesting(bool program, bool table) noexcept;
    // Whether the batched program exists and is not refused for a test.
    bool batchReady() noexcept;
}

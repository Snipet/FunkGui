#pragma once

// The gradient program for BgfxSink (v0.29.0; canvas/PrimList.h GradientDraw has the rule). Private to src/gpu/: the
// pattern of ImageGpu.h without textures. Process-wide, on bgfx's thread only. Names no JUCE symbol, so it is part of
// FunkGui::gpu with and without JUCE (cmake/FunkGuiTargets.cmake _fg_gpu_without_juce).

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
}

#pragma once

// The dynamic glyph atlas (text/Fonts.h) as a bgfx texture, for BgfxSink's text runs (v0.29.0; canvas/PrimList.h
// TextRun has the rule). Private to src/gpu/: the pattern of ImageGpu.h with one texture and no program (a run's glyphs
// are text primitives drawn with BgfxContext's UI program, the dynamic atlas bound in place of the bundled one).
// Process-wide (every sink shares it) and on bgfx's thread only. Names no JUCE symbol, so it is part of FunkGui::gpu
// with and without JUCE (cmake/FunkGuiTargets.cmake _fg_gpu_without_juce).

#include <bgfx/bgfx.h>

#include <cstdint>

namespace funkgui::fonts::gpu
{
    // The atlas texture brought up to date with the registry's atlas (fonts::syncAtlas): R8, clamped, linear, no mips,
    // as BgfxContext's font texture; made again when the atlas's side or generation changed (the old one destroyed),
    // else only the changed rectangle updated. generation and side are the atlas's (what the texture now holds).
    // Invalid while bgfx is not running, before the atlas holds a glyph, or when bgfx refused the texture.
    bgfx::TextureHandle texture(uint32_t& generation, int& side);

    // Destroys the texture; the next texture() call after bgfx starts again uploads the whole atlas. Called by
    // BgfxContext::destroyResources() while bgfx is still up.
    void releaseGpu();

    // v0.29.0: for tests (BgfxSink::setTestRefusals): texture() answers invalid while set, as when bgfx refused it.
    void refuseForTesting(bool on) noexcept;
}

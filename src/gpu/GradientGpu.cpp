#include "GradientGpu.h"

#include <funkgui/canvas/Gradient.h>
#include <funkgui/gpu/BgfxContext.h>

#include <bgfx/bgfx.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

// The GPU half of Canvas::gradient (v0.29.0; GradientGpu.h): ImageGpu.cpp's program handling, with no textures. Never
// destroyed (as ImageGpu.cpp's state): a plug-in is unloaded while statics are torn down in an order nothing here
// controls, after bgfx is gone.

#if defined(__APPLE__)
  #include <funkgui/shaders/fs_gradient.mtl.h>
  #include <funkgui/shaders/fs_gradient_batch.mtl.h>
  #include <funkgui/shaders/vs_custom.mtl.h>
  #include <funkgui/shaders/vs_gradient_batch.mtl.h>
#elif defined(_WIN32)
  #include <funkgui/shaders/fs_gradient.dx11.h>
  #include <funkgui/shaders/fs_gradient_batch.dx11.h>
  #include <funkgui/shaders/vs_custom.dx11.h>
  #include <funkgui/shaders/vs_gradient_batch.dx11.h>
#else
  #include <funkgui/shaders/fs_gradient.spv.h>
  #include <funkgui/shaders/fs_gradient_batch.spv.h>
  #include <funkgui/shaders/vs_custom.spv.h>
  #include <funkgui/shaders/vs_gradient_batch.spv.h>
#endif

namespace funkgui::gradients::gpu
{
    namespace
    {
#if defined(__APPLE__)
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Metal;
        constexpr const uint8_t* kVs = vs_custom_mtl;
        constexpr std::size_t    kVsBytes = sizeof vs_custom_mtl;
        constexpr const uint8_t* kFs = fs_gradient_mtl;
        constexpr std::size_t    kFsBytes = sizeof fs_gradient_mtl;
        constexpr const uint8_t* kBatchVs = vs_gradient_batch_mtl;
        constexpr std::size_t    kBatchVsBytes = sizeof vs_gradient_batch_mtl;
        constexpr const uint8_t* kBatchFs = fs_gradient_batch_mtl;
        constexpr std::size_t    kBatchFsBytes = sizeof fs_gradient_batch_mtl;
#elif defined(_WIN32)
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Direct3D11;
        constexpr const uint8_t* kVs = vs_custom_dx11;
        constexpr std::size_t    kVsBytes = sizeof vs_custom_dx11;
        constexpr const uint8_t* kFs = fs_gradient_dx11;
        constexpr std::size_t    kFsBytes = sizeof fs_gradient_dx11;
        constexpr const uint8_t* kBatchVs = vs_gradient_batch_dx11;
        constexpr std::size_t    kBatchVsBytes = sizeof vs_gradient_batch_dx11;
        constexpr const uint8_t* kBatchFs = fs_gradient_batch_dx11;
        constexpr std::size_t    kBatchFsBytes = sizeof fs_gradient_batch_dx11;
#else
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Vulkan;
        constexpr const uint8_t* kVs = vs_custom_spv;
        constexpr std::size_t    kVsBytes = sizeof vs_custom_spv;
        constexpr const uint8_t* kFs = fs_gradient_spv;
        constexpr std::size_t    kFsBytes = sizeof fs_gradient_spv;
        constexpr const uint8_t* kBatchVs = vs_gradient_batch_spv;
        constexpr std::size_t    kBatchVsBytes = sizeof vs_gradient_batch_spv;
        constexpr const uint8_t* kBatchFs = fs_gradient_batch_spv;
        constexpr std::size_t    kBatchFsBytes = sizeof fs_gradient_batch_spv;
#endif

        struct State
        {
            bgfx::ShaderHandle  vs = BGFX_INVALID_HANDLE;
            bgfx::ShaderHandle  fs = BGFX_INVALID_HANDLE;
            bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
            bool                refused = false;     // bgfx refused it in this run: not retried before the next
            Uniforms            uniforms;
            // v0.29.0: the batched program (GradientGpu.h), its shaders and its sampler.
            bgfx::ShaderHandle  batchVs = BGFX_INVALID_HANDLE;
            bgfx::ShaderHandle  batchFs = BGFX_INVALID_HANDLE;
            bgfx::ProgramHandle batch = BGFX_INVALID_HANDLE;
            bgfx::UniformHandle sTable = BGFX_INVALID_HANDLE;
            bool                batchRefused = false;    // refused or unsupported in this run: not retried
        };

        std::atomic<bool> gRefuse{ false };          // v0.29.0: refuseForTesting
        std::atomic<bool> gRefuseBatch{ false }, gRefuseTable{ false };   // v0.29.0: refuseBatchForTesting

        State& state()
        {
            static State* const s = new State();     // never destroyed (the file comment)
            return *s;
        }

        template <typename H> void drop(H& h)
        {
            if (bgfx::isValid(h))
                bgfx::destroy(h);
            h = BGFX_INVALID_HANDLE;
        }
    }

    bgfx::ProgramHandle program()
    {
        State& st = state();
        if (!BgfxContext::get().valid() || bgfx::getRendererType() != kRenderer
            || gRefuse.load(std::memory_order_relaxed))
            return BGFX_INVALID_HANDLE;
        if (bgfx::isValid(st.program) || st.refused)
            return st.program;
        st.vs = bgfx::createShader(bgfx::copy(kVs, static_cast<uint32_t>(kVsBytes)));
        st.fs = bgfx::createShader(bgfx::copy(kFs, static_cast<uint32_t>(kFsBytes)));
        if (bgfx::isValid(st.vs) && bgfx::isValid(st.fs))
            st.program = bgfx::createProgram(st.vs, st.fs, false);
        if (!bgfx::isValid(st.program))
        {
            drop(st.fs);
            drop(st.vs);
            st.refused = true;
            return st.program;
        }
        constexpr uint16_t kStops = static_cast<uint16_t>(Gradient::kMaxStops);
        Uniforms& u = st.uniforms;
        u.rect = bgfx::createUniform("u_gradRect", bgfx::UniformType::Vec4);
        u.radii = bgfx::createUniform("u_gradRadii", bgfx::UniformType::Vec4);
        u.geom = bgfx::createUniform("u_gradGeom", bgfx::UniformType::Vec4);
        u.params = bgfx::createUniform("u_gradParams", bgfx::UniformType::Vec4);
        u.range = bgfx::createUniform("u_gradRange", bgfx::UniformType::Vec4);
        u.pos = bgfx::createUniform("u_gradPos", bgfx::UniformType::Vec4, kStops);
        u.col = bgfx::createUniform("u_gradCol", bgfx::UniformType::Vec4, kStops);
        return st.program;
    }

    const Uniforms& uniforms() { return state().uniforms; }

    void releaseGpu()
    {
        State& st = state();
        drop(st.program);
        drop(st.fs);
        drop(st.vs);
        drop(st.uniforms.rect);
        drop(st.uniforms.radii);
        drop(st.uniforms.geom);
        drop(st.uniforms.params);
        drop(st.uniforms.range);
        drop(st.uniforms.pos);
        drop(st.uniforms.col);
        st.refused = false;
        drop(st.batch);
        drop(st.batchFs);
        drop(st.batchVs);
        drop(st.sTable);
        st.batchRefused = false;
    }
}

namespace funkgui::gradients::gpu
{
    void refuseForTesting(bool on) noexcept { gRefuse.store(on, std::memory_order_relaxed); }

    bool ready() noexcept { return bgfx::isValid(state().program) && !gRefuse.load(std::memory_order_relaxed); }
}

// ---- v0.29.0: the batched program and its tables (GradientGpu.h) ----------------------------------------------------

namespace funkgui::gradients::gpu
{
    bgfx::ProgramHandle batchProgram()
    {
        State& st = state();
        if (!BgfxContext::get().valid() || bgfx::getRendererType() != kRenderer
            || gRefuseBatch.load(std::memory_order_relaxed))
            return BGFX_INVALID_HANDLE;
        if (bgfx::isValid(st.batch) || st.batchRefused)
            return st.batch;
        // What it needs of the device: instances, and RGBA32F 2D textures as wide as a row. Else never built in
        // this run, and every gradient draws one call each.
        const bgfx::Caps* caps = bgfx::getCaps();
        if (caps == nullptr || (caps->supported & BGFX_CAPS_INSTANCING) == 0
            || (caps->formats[bgfx::TextureFormat::RGBA32F] & BGFX_CAPS_FORMAT_TEXTURE_2D) == 0
            || caps->limits.maxTextureSize < static_cast<uint32_t>(kTableTexels))
        {
            st.batchRefused = true;
            return st.batch;
        }
        st.batchVs = bgfx::createShader(bgfx::copy(kBatchVs, static_cast<uint32_t>(kBatchVsBytes)));
        st.batchFs = bgfx::createShader(bgfx::copy(kBatchFs, static_cast<uint32_t>(kBatchFsBytes)));
        if (bgfx::isValid(st.batchVs) && bgfx::isValid(st.batchFs))
            st.batch = bgfx::createProgram(st.batchVs, st.batchFs, false);
        if (bgfx::isValid(st.batch))
            st.sTable = bgfx::createUniform("s_gradTable", bgfx::UniformType::Sampler);
        if (!bgfx::isValid(st.batch) || !bgfx::isValid(st.sTable))
        {
            drop(st.batch);
            drop(st.batchFs);
            drop(st.batchVs);
            drop(st.sTable);
            st.batchRefused = true;
        }
        return st.batch;
    }

    bgfx::UniformHandle tableSampler() { return state().sTable; }

    static_assert(kTableTexels == 5 + 2 * Gradient::kMaxStops, "fs_gradient_batch.sc's row: five vec4, then the stops");
    static_assert(sizeof(GradientShading::col) == sizeof(float) * 4 * Gradient::kMaxStops, "a stop's colour is a vec4");

    bgfx::TextureHandle makeTable(const float* texels, int rows)
    {
        if (gRefuseTable.load(std::memory_order_relaxed) || texels == nullptr || rows < 1 || rows > kTableRows)
            return BGFX_INVALID_HANDLE;
        const auto bytes = static_cast<uint32_t>(rows) * static_cast<uint32_t>(kTableTexels) * 16u;
        return bgfx::createTexture2D(static_cast<uint16_t>(kTableTexels), static_cast<uint16_t>(rows), false, 1,
                                     bgfx::TextureFormat::RGBA32F,
                                     BGFX_SAMPLER_POINT | BGFX_SAMPLER_UVW_CLAMP, bgfx::copy(texels, bytes));
    }

    void tableRow(const GradientShading& sh, float* out) noexcept
    {
        const auto put = [&out](int texel, const float* v) noexcept
        {
            for (int k = 0; k < 4; ++k)
                out[texel * 4 + k] = v[k];
        };
        put(0, sh.rect);
        put(1, sh.radii);
        put(2, sh.geom);
        put(3, sh.params);
        put(4, sh.range);
        for (int i = 0; i < Gradient::kMaxStops; ++i)
        {
            put(5 + i, sh.col[i]);
            put(13 + i, sh.pos[i]);
        }
    }

    void refuseBatchForTesting(bool program, bool table) noexcept
    {
        gRefuseBatch.store(program, std::memory_order_relaxed);
        gRefuseTable.store(table, std::memory_order_relaxed);
    }

    bool batchReady() noexcept
    {
        return bgfx::isValid(state().batch) && !gRefuseBatch.load(std::memory_order_relaxed);
    }
}

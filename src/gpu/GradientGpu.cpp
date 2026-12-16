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
  #include <funkgui/shaders/vs_custom.mtl.h>
#elif defined(_WIN32)
  #include <funkgui/shaders/fs_gradient.dx11.h>
  #include <funkgui/shaders/vs_custom.dx11.h>
#else
  #include <funkgui/shaders/fs_gradient.spv.h>
  #include <funkgui/shaders/vs_custom.spv.h>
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
#elif defined(_WIN32)
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Direct3D11;
        constexpr const uint8_t* kVs = vs_custom_dx11;
        constexpr std::size_t    kVsBytes = sizeof vs_custom_dx11;
        constexpr const uint8_t* kFs = fs_gradient_dx11;
        constexpr std::size_t    kFsBytes = sizeof fs_gradient_dx11;
#else
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Vulkan;
        constexpr const uint8_t* kVs = vs_custom_spv;
        constexpr std::size_t    kVsBytes = sizeof vs_custom_spv;
        constexpr const uint8_t* kFs = fs_gradient_spv;
        constexpr std::size_t    kFsBytes = sizeof fs_gradient_spv;
#endif

        struct State
        {
            bgfx::ShaderHandle  vs = BGFX_INVALID_HANDLE;
            bgfx::ShaderHandle  fs = BGFX_INVALID_HANDLE;
            bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
            bool                refused = false;     // bgfx refused it in this run: not retried before the next
            Uniforms            uniforms;
        };

        std::atomic<bool> gRefuse{ false };          // v0.29.0: refuseForTesting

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
    }
}

namespace funkgui::gradients::gpu
{
    void refuseForTesting(bool on) noexcept { gRefuse.store(on, std::memory_order_relaxed); }

    bool ready() noexcept { return bgfx::isValid(state().program) && !gRefuse.load(std::memory_order_relaxed); }
}

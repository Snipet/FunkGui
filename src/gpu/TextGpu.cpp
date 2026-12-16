#include "TextGpu.h"

#include <funkgui/gpu/BgfxContext.h>
#include <funkgui/text/Fonts.h>

#include <bgfx/bgfx.h>

#include <atomic>
#include <cstdint>

// The GPU half of the dynamic glyph atlas (v0.29.0; TextGpu.h). Never destroyed (as ImageGpu.cpp's state): a plug-in is
// unloaded while statics are torn down in an order nothing here controls, after bgfx is gone. The texture is made with
// no data (bgfx makes a texture given data at creation immutable) and filled with updateTexture2D, the whole atlas once,
// then the rectangles fonts::syncAtlas reports changed.

namespace funkgui::fonts::gpu
{
    namespace
    {
        struct State
        {
            AtlasUpload upload;                      // what the texture holds
            bgfx::TextureHandle texture = BGFX_INVALID_HANDLE;
            int side = 0;
        };

        std::atomic<bool> gRefuse{ false };          // v0.29.0: refuseForTesting

        State& state()
        {
            static State* const s = new State();     // never destroyed (the file comment)
            return *s;
        }

        void drop(State& st)
        {
            if (bgfx::isValid(st.texture))
                bgfx::destroy(st.texture);
            st.texture = BGFX_INVALID_HANDLE;
            st.side = 0;
            st.upload = AtlasUpload{};
        }
    }

    bgfx::TextureHandle texture(uint32_t& generation, int& side)
    {
        State& st = state();
        generation = 0;
        side = 0;
        if (!BgfxContext::get().valid() || gRefuse.load(std::memory_order_relaxed))
            return BGFX_INVALID_HANDLE;
        AtlasUpload& u = st.upload;
        if (syncAtlas(u))
        {
            if (u.whole || st.side != u.side || !bgfx::isValid(st.texture))
            {
                if (bgfx::isValid(st.texture))
                    bgfx::destroy(st.texture);
                st.texture = BGFX_INVALID_HANDLE;
                st.side = u.side;
                if (u.side > 0)
                    st.texture = bgfx::createTexture2D(static_cast<uint16_t>(u.side), static_cast<uint16_t>(u.side),
                                                       false, 1, bgfx::TextureFormat::R8,
                                                       BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP, nullptr);
            }
            if (bgfx::isValid(st.texture) && u.w > 0 && u.h > 0)
                bgfx::updateTexture2D(st.texture, 0, 0, static_cast<uint16_t>(u.x), static_cast<uint16_t>(u.y),
                                      static_cast<uint16_t>(u.w), static_cast<uint16_t>(u.h),
                                      bgfx::copy(u.pixels.data(), static_cast<uint32_t>(u.pixels.size())));
        }
        if (!bgfx::isValid(st.texture))
            return BGFX_INVALID_HANDLE;
        generation = u.generation;
        side = st.side;
        return st.texture;
    }

    void releaseGpu() { drop(state()); }

    void refuseForTesting(bool on) noexcept { gRefuse.store(on, std::memory_order_relaxed); }
}

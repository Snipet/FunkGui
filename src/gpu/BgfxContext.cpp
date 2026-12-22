#include <funkgui/gpu/BgfxContext.h>

#include "BgfxContextDetail.h"
#include "BgfxReset.h"
#include "DrawBudget.h"
#include "GradientGpu.h"
#include "TextGpu.h"
#include "ImageGpu.h"
#include "ShaderLibraryDetail.h"

#include <funkgui/gpu/NativeSurface.h>
#include <funkgui/text/FontService.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Shader binaries produced by shaderc at build time (FunkGuiShaders compiles every profile on every host, and Direct3D
// 11's on Windows hosts), for this platform's renderer: Metal on macOS, SPIR-V for Vulkan on Linux (v0.11.0), DXBC for
// Direct3D 11 on Windows (v0.24.0).
#if defined(__APPLE__)
  #include <funkgui/shaders/vs_ui.mtl.h>
  #include <funkgui/shaders/fs_ui.mtl.h>
  #include <funkgui/shaders/vs_ui_inst.mtl.h>
#elif defined(_WIN32)
  #include <funkgui/shaders/vs_ui.dx11.h>
  #include <funkgui/shaders/fs_ui.dx11.h>
  #include <funkgui/shaders/vs_ui_inst.dx11.h>
#else
  #include <funkgui/shaders/vs_ui.spv.h>
  #include <funkgui/shaders/fs_ui.spv.h>
  #include <funkgui/shaders/vs_ui_inst.spv.h>
#endif

namespace funkgui
{
    namespace detail
    {
        namespace
        {
            bool deferredForTests = false;           // BgfxContextDetail.h
        }

        void setDeferredRebuildForTests(bool on) noexcept
        {
            deferredForTests = on;
        }

        bool deferredRebuild() noexcept
        {
#if defined(_WIN32)
            return true;
#else
            return deferredForTests;
#endif
        }
    }

    namespace
    {
        struct ShaderPair
        {
            const uint8_t* vs;
            std::size_t    vsBytes;
            const uint8_t* fs;
            std::size_t    fsBytes;
            const uint8_t* vsInst;                   // v0.26.0: shaders/vs_ui_inst.sc, linked with fs
            std::size_t    vsInstBytes;
        };

#if defined(__APPLE__)
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Metal;
        constexpr ShaderPair kShaders{ vs_ui_mtl, sizeof vs_ui_mtl, fs_ui_mtl, sizeof fs_ui_mtl,
                                       vs_ui_inst_mtl, sizeof vs_ui_inst_mtl };
#elif defined(_WIN32)
        // Direct3D 11 (v0.24.0): every Windows 10 and 11 has it, where a Vulkan driver is not a given (a VM, an older
        // GPU, a remote session). Its shaders are compiled on a Windows host only (shaderc needs d3dcompiler there).
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Direct3D11;
        constexpr ShaderPair kShaders{ vs_ui_dx11, sizeof vs_ui_dx11, fs_ui_dx11, sizeof fs_ui_dx11,
                                       vs_ui_inst_dx11, sizeof vs_ui_inst_dx11 };
#else
        // Vulkan only. bgfx's OpenGL path on Linux (EGL) aborts the process on any initialisation failure
        // (BGFX_FATAL: no EGL, no config, no surface, no context), which in a host takes the whole session down; its
        // Vulkan path fails softly, so a machine without Vulkan gets EditorHost's fallback screen and nothing worse.
        constexpr bgfx::RendererType::Enum kRenderer = bgfx::RendererType::Vulkan;
        constexpr ShaderPair kShaders{ vs_ui_spv, sizeof vs_ui_spv, fs_ui_spv, sizeof fs_ui_spv,
                                       vs_ui_inst_spv, sizeof vs_ui_inst_spv };
#endif

        // v0.26.0: the unit quad every instance draws (BgfxContext.h): its corners a, b, c, d, and the triangles
        // a, b, c and a, c, d of expand(). Four vertices with indices rather than six: the vertex shader runs four
        // times per primitive instead of six (on Apple silicon, a frame of 5,000 primitives of a pixel or two takes
        // about 12% less GPU time than as vertices this way, and about 6% more with six vertices an instance).
        constexpr float kQuad[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
        constexpr uint16_t kQuadIndices[6] = { 0, 1, 2, 0, 2, 3 };
        constexpr uint16_t kUnorm8Vec4s = 64;        // the 256 values of canvas/Expand.h unorm8Values, four a vec4

        // v0.30.0: what bgfx starts with (the header, "bgfx's memory").
        constexpr uint32_t kUniformBytes = 256u << 10;          // grown by bgfx when a frame needs more
        constexpr uint32_t kTransientIndexBytes = 64u << 10;    // FunkGui allocates none
    }

    BgfxContext& BgfxContext::get()
    {
        static BgfxContext ctx;
        return ctx;
    }

    bool BgfxContext::configure(const Config& c)
    {
        config_ = c;
        config_.maxWindows = std::clamp(c.maxWindows, 1, kMaxWindows);
        return !initialised_ || activeTransientVbBytes_ == config_.transientVbBytes;
    }

    int BgfxContext::maxWindows() const noexcept
    {
        return std::clamp(config_.maxWindows, 1, kMaxWindows);
    }

    int BgfxContext::windowsRegistered() const noexcept
    {
        int n = 0;
        for (int i = 0; i < windowCount_; ++i)
            n += windows_[i].nwh != nullptr ? 1 : 0;
        return n;
    }

    const FontAtlasSdf& BgfxContext::font() const
    {
        return FontService::get().atlas();
    }

    bool BgfxContext::usingBundledFont() const
    {
        return FontService::get().ok();
    }

    bool BgfxContext::initBackend(void* nwh, int physW, int physH)
    {
        // Single-threaded mode: calling renderFrame before init keeps all
        // rendering on the caller's (message) thread — no render thread in a
        // plugin process.
        bgfx::renderFrame();

        bgfx::Init init;
        init.type = kRenderer;
        init.platformData.nwh   = nwh;
#if defined(_WIN32)
        // Windows (v0.24.0): nwh is the render view's HWND, or nullptr for a headless bgfx (no swap chain at all). As
        // on Linux, Direct3D 11 or nothing: without the fallback a failed Direct3D 11 is a failed init(), for
        // EditorHost's fallback screen and retries, never another renderer, for which no shader is compiled.
        init.fallback = false;
#elif !defined(__APPLE__)
        // Linux: nwh is the render view's X11 window, created on JUCE's display connection, which bgfx's Xlib (or
        // XCB) Vulkan surface needs as well. No display, no surface.
        init.platformData.ndt  = nativeDisplay();
        init.platformData.type = bgfx::NativeWindowHandleType::Default;
        if (init.platformData.ndt == nullptr)
            return false;
        // Vulkan or nothing: with bgfx's default (fallback on) a Vulkan that does not come up is followed by the next
        // renderer compiled in, OpenGL through EGL (which aborts the process on an initialisation failure), and in
        // the end by Noop, so init() never failed and the editor never reached its fallback screen. Without the
        // fallback a failed Vulkan is a failed init(), and stays available for EditorHost's retries.
        init.fallback = false;
#endif
        init.resolution.width   = static_cast<uint32_t>(physW);
        init.resolution.height  = static_cast<uint32_t>(physH);
        // No vsync: frame() must never block the message thread, the pump's
        // clock paces us. Each frame presented by the frame() that renders it,
        // not at the next one (v0.25.1, BgfxReset.h): the pump may run no next
        // one for a while.
        init.resolution.reset   = detail::kBgfxResetFlags;
        // One transient vertex buffer for every editor in the process per
        // frame (02 §4.5), 4 MiB by default (v0.30.0; 32 before): room for
        // 50,000 primitives as instances. A frame that does not fit is drawn
        // from a buffer of its own (gpu/BgfxSink.h "Spilled frames").
        init.limits.maxTransientVbSize = config_.transientVbBytes;
        // v0.30.0: the rest of what bgfx allocates up front (the header). The draw calls' room grows when BgfxSink
        // asks (DrawBudget.h) and, observed over 2^32 frames, never shrinks, so that DrawBudget knows it.
        init.limits.numDrawCalls = detail::DrawBudget::kStart;
        init.limits.numDrawCallPeakFrames = UINT32_MAX;
        init.limits.maxEncoders = 1;
        init.limits.minUniformBufferSize = kUniformBytes;
        init.limits.maxTransientIbSize = kTransientIndexBytes;
        if (!bgfx::init(init))
            return false;
        // The shaders are this renderer's alone: anything else (a consumer's bgfx built otherwise, a fallback) is a
        // failed init, so the editor shows its fallback screen instead of an empty frame.
        if (bgfx::getRendererType() != kRenderer)
        {
            bgfx::shutdown();
            return false;
        }

        draws::gpu::start();
        activeTransientVbBytes_ = config_.transientVbBytes;
        primaryW_ = physW;
        primaryH_ = physH;
        initialised_ = true;
        return true;
    }

    bool BgfxContext::createResources()
    {
        if (resourcesReady_) return true;

        layout_.begin()
            .add(bgfx::Attrib::Position,  2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::Color1,    4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord1, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord2, 4, bgfx::AttribType::Float)
            .end();

        auto shader = [](const uint8_t* bin, size_t len)
        {
            return bgfx::createShader(bgfx::copy(bin, static_cast<uint32_t>(len)));
        };
        vsUi_ = shader(kShaders.vs, kShaders.vsBytes);
        fsUi_ = shader(kShaders.fs, kShaders.fsBytes);
        progUi_ = bgfx::createProgram(vsUi_, fsUi_, false);

        uViewSize_ = bgfx::createUniform("u_viewSize", bgfx::UniformType::Vec4);
        sTexColor_ = bgfx::createUniform("s_texColor", bgfx::UniformType::Sampler);

        // v0.26.0: the instanced twin (the header). Optional: without it BgfxSink draws primitives as vertices, so a
        // bgfx without instancing, or one that refuses the program, is never a failed start.
        const bgfx::Caps* caps = bgfx::getCaps();
        if (caps != nullptr && (caps->supported & BGFX_CAPS_INSTANCING) != 0 && bgfx::isValid(fsUi_))
        {
            vsUiInst_ = shader(kShaders.vsInst, kShaders.vsInstBytes);
            if (bgfx::isValid(vsUiInst_))
                progUiInst_ = bgfx::createProgram(vsUiInst_, fsUi_, false);
            quadLayout_.begin().add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float).end();
            quad_ = bgfx::createVertexBuffer(bgfx::makeRef(kQuad, sizeof kQuad), quadLayout_);
            quadIndices_ = bgfx::createIndexBuffer(bgfx::makeRef(kQuadIndices, sizeof kQuadIndices));
            // Named in ShaderLibrary.cpp's kFunkGuiUniforms, so no custom shader's sampler takes the name.
            uUnorm8_ = bgfx::createUniform("u_unorm8", bgfx::UniformType::Vec4, kUnorm8Vec4s);
        }

        // The atlas is FontService's CPU bake (02 §3.4), baked on first use
        // from the bundled face: the recorder laid this frame's text out
        // against exactly these pixels, headless or live. HR baked a private
        // copy here.
        const FontAtlasSdf& atlas = FontService::get().atlas();
        fontBaked_ = atlas.baked();
        if (fontBaked_)
        {
            const auto& px = atlas.pixels();
            fontTex_ = bgfx::createTexture2D(
                FontAtlasSdf::kAtlasW, FontAtlasSdf::kAtlasH, false, 1,
                bgfx::TextureFormat::R8,
                BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                bgfx::copy(px.data(), static_cast<uint32_t>(px.size())));
        }
        else
        {
            // A 1x1 texture so the sampler always has something valid bound.
            // The recorder draws no text from an atlas that is not baked; this
            // only keeps the draw call well formed.
            static const uint8_t blank = 0;
            fontTex_ = bgfx::createTexture2D(1, 1, false, 1,
                bgfx::TextureFormat::R8,
                BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                bgfx::copy(&blank, 1));
        }

        // Deliberately not gated on the font. A failed bake used to make
        // acquire() shut bgfx down and latch the editor into its no-GPU
        // fallback forever — a font problem took down the entire renderer.
        resourcesReady_ = bgfx::isValid(progUi_);
        return resourcesReady_;
    }

    void BgfxContext::destroyResources()
    {
        // Not gated on resourcesReady_: a partially built resource set (the
        // font bake failed, say) still has handles to give back, and the
        // caller reaches here precisely on that path before shutting bgfx
        // down. destroy() on an invalid handle is a no-op in bgfx.
        auto drop = [](auto& h) { if (bgfx::isValid(h)) bgfx::destroy(h); h = BGFX_INVALID_HANDLE; };
        // v0.19.0: the custom programs (gpu/ShaderLibrary.h) go first, while bgfx is still up; their binaries stay, and
        // each is built again the first time it is drawn after the next initialisation.
        shaders::detail::releaseGpu();
        // v0.20.0: the image program and the picture textures likewise (src/gpu/ImageGpu.h); the pictures stay in the
        // registry and are uploaded again at their first draw after the next initialisation.
        images::gpu::releaseGpu();
        gradients::gpu::releaseGpu();                // v0.29.0: the gradient program likewise (src/gpu/GradientGpu.h)
        fonts::gpu::releaseGpu();                    // v0.29.0: the dynamic glyph atlas's texture (src/gpu/TextGpu.h)
        draws::gpu::releaseGpu();                    // v0.30.0: the placeholders' target (DrawBudget.h)
        drop(progUiInst_);                           // v0.26.0, before the fragment shader it shares
        drop(vsUiInst_);
        drop(quad_);
        drop(quadIndices_);
        drop(uUnorm8_);
        drop(progUi_);
        drop(fsUi_);
        drop(vsUi_);
        drop(uViewSize_);
        drop(sTexColor_);
        drop(fontTex_);
        resourcesReady_ = false;
    }

    bgfx::ViewId BgfxContext::allocViewId()
    {
        // View 0 is the default backbuffer's, always taken by the primary.
        for (int i = 1; i <= kMaxWindows; ++i)
            if (!viewUsed_[i]) { viewUsed_[i] = true; return static_cast<bgfx::ViewId>(i); }
        return 0;
    }

    void BgfxContext::freeViewId(bgfx::ViewId v)
    {
        if (v > 0 && v <= kMaxWindows) viewUsed_[v] = false;
    }

    bool BgfxContext::acquire(void* nwh, int physW, int physH)
    {
        // v0.23.1: a window takes one of maxWindows' slots, a headless registration none (the header): its room is
        // kMaxHeadless, beside them.
        const int windows = windowsRegistered();
        if (nwh != nullptr ? windows >= maxWindows() : windowCount_ - windows >= kMaxHeadless) return false;

        if (!initialised_)
        {
            if (!initBackend(nwh, physW, physH)) return false;
            if (!createResources())
            {
                destroyResources();   // createResources may have built some
                bgfx::shutdown();
                initialised_ = false;
                return false;
            }
            Window& w = windows_[windowCount_++];
            w = {};
            w.nwh = nwh; w.primary = true; w.w = physW; w.h = physH;
            w.view = 0;
            w.revision = stamp();
            retainRenderView(nwh);                   // held until bgfx is done with it (the header, v0.21.0)
            return true;
        }

        if (nwh == nullptr)
        {
            // v0.23.0: a headless registration while bgfx runs (a GPU picture's hold, say) draws into no window: no
            // framebuffer and no view, only a registration that keeps bgfx up (the header).
            Window& w = windows_[windowCount_++];
            w = {};
            return true;
        }

        if (windowCount_ > 0 && windows_[0].primary && windows_[0].nwh == nullptr)
        {
            // v0.23.0: a window never joins a headless bgfx (the header). Metal started without a window has no default
            // swapchain, and the window's framebuffer would take its place in bgfx's list of windows, which flip()
            // never presents: the editor would draw every frame and show none. bgfx starts again on the window, and
            // every registration it had follows it (headless ones as above).
            Window was[kMaxRegistrations];
            const int n = windowCount_;
            for (int i = 0; i < n; ++i) was[i] = windows_[i];
            while (windowCount_ > 0)
                release(windows_[windowCount_ - 1].nwh);   // the last one's release shuts bgfx down
            const bool started = acquire(nwh, physW, physH);
            // Started: they register behind the window. Not: they get theirs back (bgfx headless again, if it starts;
            // a registration that cannot come back is noticed by its owner through owns()).
            for (int i = 0; i < n; ++i)
                static_cast<void>(acquire(was[i].nwh, was[i].w, was[i].h));
            return started;
        }

        const bgfx::ViewId view = allocViewId();
        const auto fb = bgfx::createFrameBuffer(nwh,
                                                static_cast<uint16_t>(physW),
                                                static_cast<uint16_t>(physH));
        if (!bgfx::isValid(fb))
        {
            // Do not leave a half-registered window behind. The old code
            // incremented windowCount_ first, so a failed framebuffer left a
            // phantom entry holding an nwh the editor was about to destroy —
            // and because the count could then never fall back to zero,
            // bgfx::shutdown() was never reached again either.
            freeViewId(view);
            return false;
        }

        Window& w = windows_[windowCount_++];
        w = {};
        w.nwh  = nwh;
        w.w    = physW;
        w.h    = physH;
        w.view = view;
        w.fb   = fb;
        w.revision = stamp();
        // The framebuffer is made at the next frame: until then, and until its destruction has run too, bgfx holds a
        // pointer to this view that the editor may free first (the header, v0.21.0).
        retainRenderView(nwh);
        return true;
    }

    void BgfxContext::retire(void* nwh)
    {
        if (nwh == nullptr) return;
        if (retiredCount_ >= kMaxRetired)
        {
            // Never in practice (64 editors closed between two frames); a full list lets the oldest go.
            releaseRenderView(retired_[0].nwh);
            for (int i = 1; i < retiredCount_; ++i) retired_[i - 1] = retired_[i];
            --retiredCount_;
        }
        retired_[retiredCount_++] = { nwh, 2 };
    }

    void BgfxContext::releaseRetired()
    {
        for (int i = 0; i < retiredCount_; ++i)
            releaseRenderView(retired_[i].nwh);
        retiredCount_ = 0;
    }

    void BgfxContext::afterFrame()
    {
        // A resized window's framebuffer, two frames after its old one went (resizeWindow): Direct3D has let the old
        // swap chain go, so the new one is the window's only one when bgfx makes it at the next frame. (Windows only,
        // or a test's BgfxContextDetail.h switch: elsewhere no window waits.)
        for (int i = 0; i < windowCount_; ++i)
        {
            Window& w = windows_[i];
            if (w.rebuild > 0 && --w.rebuild == 0 && w.nwh != nullptr)
            {
                w.fb = bgfx::createFrameBuffer(w.nwh, static_cast<uint16_t>(w.w), static_cast<uint16_t>(w.h));
                w.revision = stamp();
            }
        }
        int kept = 0;
        for (int i = 0; i < retiredCount_; ++i)
        {
            if (--retired_[i].frames <= 0)
                releaseRenderView(retired_[i].nwh);
            else
                retired_[kept++] = retired_[i];
        }
        retiredCount_ = kept;
    }

    void BgfxContext::release(void* nwh)
    {
        int idx = -1;
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].nwh == nwh) { idx = i; break; }
        if (idx < 0) return;

        const bool wasPrimary = windows_[idx].primary;
        if (bgfx::isValid(windows_[idx].fb))
            bgfx::destroy(windows_[idx].fb);
        freeViewId(windows_[idx].view);
        for (int i = idx; i < windowCount_ - 1; ++i)
            windows_[i] = windows_[i + 1];
        --windowCount_;
        retire(nwh);                                 // bgfx may name it until its next frames (the header, v0.21.0)

        if (windowCount_ == 0)
        {
            destroyResources();
            bgfx::shutdown();                        // runs or drops every command left: no view is named after it
            initialised_ = false;
            releaseRetired();
            return;
        }

        if (wasPrimary)
        {
            // v0.23.0: the new primary is the first remaining window, a headless registration only when no window
            // remains (a window never draws behind a headless primary: the header). A headless primary that leaves
            // only headless ones behind moves no swapchain: the next one is the primary, and bgfx runs on.
            int first = 0;
            while (first < windowCount_ && windows_[first].nwh == nullptr) ++first;
            if (first == windowCount_)
            {
                first = 0;
                if (nwh == nullptr)
                {
                    windows_[0].primary = true;
                    return;
                }
            }

            // The default swapchain's window is gone but other editors are
            // still open. Rebuild bgfx on the next remaining window and
            // recreate everything (framebuffers, programs, the atlas).
            for (int i = 0; i < windowCount_; ++i)
                if (bgfx::isValid(windows_[i].fb))
                { bgfx::destroy(windows_[i].fb); windows_[i].fb = BGFX_INVALID_HANDLE; }
            destroyResources();
            bgfx::shutdown();
            initialised_ = false;

            releaseRetired();                        // bgfx is down: nothing names a released view now

            Window survivors[kMaxRegistrations];     // the new primary first, the others in their order
            const int n = windowCount_;
            survivors[0] = windows_[first];
            for (int i = 0, k = 1; i < n; ++i)
                if (i != first) survivors[k++] = windows_[i];
            windowCount_ = 0;
            for (int i = 0; i <= kMaxWindows; ++i) viewUsed_[i] = false;
            // Their registrations end here and their holds with them; registering again holds them again.
            for (int i = 0; i < n; ++i) releaseRenderView(survivors[i].nwh);

            bool rebuilt = initBackend(survivors[0].nwh, survivors[0].w, survivors[0].h);
            if (rebuilt && !createResources())
            {
                // As in acquire(): a backend without its resources is torn
                // down again, so "not initialised" below is really true and
                // the survivors' re-attach re-initialises it (G7).
                destroyResources();
                bgfx::shutdown();
                initialised_ = false;
                rebuilt = false;
            }
            if (rebuilt)
            {
                // Register survivor 0 as the new primary directly. Routing it
                // back through acquire() took the already-initialised branch
                // and built a second swapchain on the very NSView that now
                // backs the default one — and left primary unset on every
                // window, so the next primary close could not rebuild again.
                Window& p = windows_[windowCount_++];
                p = {};
                p.nwh = survivors[0].nwh; p.primary = true;
                p.w = survivors[0].w; p.h = survivors[0].h;
                p.view = 0;
                p.revision = stamp();
                retainRenderView(p.nwh);
                for (int i = 1; i < n; ++i)
                    acquire(survivors[i].nwh, survivors[i].w, survivors[i].h);
            }
            // Otherwise: no window is registered and initialised_ is false.
            // That is deliberately a recoverable state rather than a silent
            // one — each surviving editor notices on its next frame that
            // owns() is false, detaches, and re-attaches through acquire(),
            // whose first caller re-initialises the backend on its own view.
        }
    }

    bgfx::FrameBufferHandle BgfxContext::framebufferFor(void* nwh)
    {
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].nwh == nwh) return windows_[i].fb;
        return BGFX_INVALID_HANDLE;
    }

    bgfx::ViewId BgfxContext::viewIdFor(void* nwh)
    {
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].nwh == nwh) return windows_[i].view;
        return 0;
    }

    void BgfxContext::resizeWindow(void* nwh, int physW, int physH)
    {
        if (nwh == nullptr) return;                  // a headless registration has nothing to resize (v0.23.0)
        for (int i = 0; i < windowCount_; ++i)
        {
            Window& w = windows_[i];
            if (w.nwh != nwh) continue;
            if (w.w == physW && w.h == physH) return;
            w.w = physW; w.h = physH;
            w.revision = stamp();
            if (w.primary)
            {
                primaryW_ = physW; primaryH_ = physH;
                // The init's flags again (v0.25.1): a reset replaces them all.
                bgfx::reset(static_cast<uint32_t>(physW),
                            static_cast<uint32_t>(physH), detail::kBgfxResetFlags);
            }
            else
            {
                if (bgfx::isValid(w.fb)) bgfx::destroy(w.fb);
                if (detail::deferredRebuild())
                {
                    // Direct3D 11 (v0.24.0): one flip-model swap chain per window, and bgfx makes a frame's
                    // framebuffers before it destroys that frame's, so a framebuffer made now would meet the old one
                    // (DXGI refuses the second, a fatal error in bgfx). It is made two frames from now (afterFrame); a
                    // resize meanwhile only changes the size it is made at, and the editor submits nothing until then
                    // (drawable()). The host owes those frames while framePending() says so, drawn or not.
                    w.fb = BGFX_INVALID_HANDLE;
                    if (w.rebuild == 0)
                        w.rebuild = detail::kDeferredRebuildFrames;
                }
                else
                    w.fb = bgfx::createFrameBuffer(nwh,
                                                   static_cast<uint16_t>(physW),
                                                   static_cast<uint16_t>(physH));
            }
            return;
        }
    }

    uint32_t BgfxContext::stamp() noexcept
    {
        if (++revisions_ == 0)
            revisions_ = 1;                          // 0 means "not registered"
        return revisions_;
    }

    uint32_t BgfxContext::surfaceRevision(void* nwh) const
    {
        if (nwh == nullptr) return 0;                // a headless registration has no surface
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].nwh == nwh) return windows_[i].revision;
        return 0;
    }

    bool BgfxContext::framePending() const noexcept
    {
        if (!initialised_) return false;
        if (retiredCount_ > 0) return true;
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].rebuild > 0) return true;
        return false;
    }

    bool BgfxContext::drawable(void* nwh) const
    {
        for (int i = 0; i < windowCount_; ++i)
            if (windows_[i].nwh == nwh)
                return windows_[i].primary || bgfx::isValid(windows_[i].fb);
        return false;
    }
}

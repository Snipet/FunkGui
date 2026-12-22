#pragma once

// Process-wide bgfx state (02 §3.1, §3.4, §4.5; A §6.4.7). bgfx is a global singleton, but a host can open several
// instances of the plugin: the first surface's window backs the default swapchain, later surfaces get their own
// framebuffers via bgfx::createFrameBuffer(nwh). Single-threaded mode (renderFrame before init) so everything happens
// on the message thread.
//
// v0.21.0: a registered window's view is held (retainRenderView) from acquire() until bgfx has run the last command that
// names it. bgfx carries out a framebuffer's creation and destruction at its next frame, not at the call, so an editor
// closed before that frame (opened while no frame ran, or resized and closed within one) used to leave bgfx creating a
// swapchain on a freed NSView: a crash in SwapChainMtl::init. release() retires the view instead of letting it go, and
// afterFrame() lets it go two frames later, or at once when bgfx shuts down.
//
// v0.23.0: the null window. acquire(nullptr, 0, 0) registers a headless user (a GPU picture's hold, gpu/GpuPicture.h):
// with bgfx down it starts bgfx on Metal (Direct3D 11 on Windows, v0.24.0) with no window; with bgfx up it adds a
// registration with no framebuffer and no view. A window never draws behind a headless primary: Metal (or Direct3D 11)
// started without a window has no default swapchain, and
// bgfx never presents a window's framebuffer in its place (the editor drew every frame and showed none). So a window
// acquired while the primary is headless starts bgfx again on itself, the headless registrations following it; and when
// the primary is released, the first remaining window becomes the primary, bgfx going back to headless only when no
// window remains. A restart rebuilds the programs and textures, as the primary's rebuild always has.
//
// v0.23.1: a headless registration takes no window slot. maxWindows (Config) counts windows only, and hasFreeSlot()
// with it; the null window's registrations have room of their own beside them (kMaxHeadless). In v0.23.0 each took a
// slot, alone or behind an editor, so a picture's hold left a product that set maxWindows = N with N - 1 editors (none
// at N = 1: the editor waited for a slot that never freed).
//
// The font texture is FontService's CPU atlas uploaded once (the same bake every Canvas and HeadlessHost reads, so
// a live frame and a headless frame share glyph metrics and UVs), and the transient vertex buffer is sized from
// configure() (default FUNKGUI_TRANSIENT_VB_BYTES, 02 §4.5: 32 MiB before v0.30.0, 4 MiB since) instead of bgfx's
// compiled 6 MiB.
//
// v0.30.0, bgfx's memory: bgfx allocates for the frame it could be asked for, twice (it keeps two copies of a frame),
// and its compiled limits are a game's: room for 65,535 draw calls, 8 encoders of 1 MiB of uniforms, a 2 MiB transient
// index buffer FunkGui never uses. It is started with room for 4,096 draw calls, one encoder (everything is on one
// thread) of 256 KiB, which bgfx grows as needed, 64 KiB of transient indices and 4 MiB of transient vertices. Nothing
// is drawn less for it: a frame of more draw calls is held until bgfx has grown (gpu/BgfxSink.h Result::held), and one
// of more vertices is drawn from a buffer of its own (gpu/BgfxSink.h "Spilled frames"). A consumer that calls bgfx
// itself beside FunkGui has these limits too: no bgfx::begin() on another thread.
//
// v0.26.0: the UI program's instanced twin. With the UI program it makes progUiInstanced() (shaders/vs_ui_inst.sc
// with fs_ui.sc), the unit quad its instances share (quad(): the corners (0, 0), (1, 0), (1, 1), (0, 1) as Position,
// two floats each; quadIndices(): 0, 1, 2, 0, 2, 3, so the triangles are expand()'s a, b, c and a, c, d) and the
// uniform u_unorm8 (64 vec4, canvas/Expand.h unorm8Values). BgfxSink draws a frame's primitives with them, one 80-byte
// instance each, while instancing() and Config::instancing are true; else as expand()'s six vertices each, as before
// v0.26.0. The pixels are the same either way. instancing() is false when bgfx reports no BGFX_CAPS_INSTANCING or
// refuses the program or its buffers: never a failed start, the UI then draws as vertices.

#include <bgfx/bgfx.h>
#include <funkgui/text/FontAtlasSdf.h>

#include <cstdint>

#ifndef FUNKGUI_TRANSIENT_VB_BYTES                   // FunkGui::gpu defines it from FUNKGUI_TRANSIENT_VB_MIB (02 §1.7)
  #define FUNKGUI_TRANSIENT_VB_BYTES (4 << 20)
#endif

namespace funkgui
{
    class BgfxContext
    {
    public:
        static constexpr int kMaxWindows = 16;       // editors per process (A §2.4); the 17th waits for a slot

        // Budgets (A §6.4.7). transientVbBytes is bgfx::Init::limits.maxTransientVbSize: shared by every editor in
        // the process for one bgfx::frame(), 80 B per primitive drawn as an instance (v0.26.0) and 384 B per one drawn
        // as vertices (02 §4.5), plus 384 B per shader or image draw; a frame it has no room for is drawn from a
        // buffer of its own (v0.30.0, gpu/BgfxSink.h). maxWindows is clamped to 1..kMaxWindows; it
        // counts windows, never the null window's registrations (v0.23.1). instancing (v0.26.0): primitives as
        // instances where bgfx can (instancing() above); false draws them as expand()'s vertices, as before v0.26.0
        // (the same pixels, more bytes). It applies at once, from the next BgfxSink::submit().
        struct Config
        {
            uint32_t transientVbBytes = static_cast<uint32_t>(FUNKGUI_TRANSIENT_VB_BYTES);
            int      maxWindows = kMaxWindows;
            bool     instancing = true;
        };

        static BgfxContext& get();

        // Sets the budgets. maxWindows applies at once (to later acquire() calls); transientVbBytes applies when bgfx
        // is next initialised, i.e. now when no window is registered, else after the last one is released. Returns
        // whether the whole configuration is in effect now (false while bgfx already runs with another buffer size).
        // Message thread; call it before the first editor opens.
        bool configure(const Config&);
        const Config& config() const noexcept { return config_; }

        // The transient vertex buffer bgfx was initialised with (0 while it is not initialised). Diagnostics.
        uint32_t transientVbBytes() const noexcept { return initialised_ ? activeTransientVbBytes_ : 0u; }

        // Register a window. Returns false if bgfx cannot initialise (the
        // editor then falls back to a plain JUCE-painted background).
        bool acquire(void* nwh, int physW, int physH);
        void release(void* nwh);

        // After each bgfx::frame() (FramePump::tick): the views released two frames ago are let go (v0.21.0). The
        // views still held for bgfx's commands: diagnostics and fg.editorhost.multi.
        void afterFrame();
        int  retiringViews() const noexcept { return retiredCount_; }

        // Per-window framebuffer. Invalid handle for the primary window
        // (which owns the default backbuffer).
        bgfx::FrameBufferHandle framebufferFor(void* nwh);
        void resizeWindow(void* nwh, int physW, int physH);
        // Whether <nwh>'s editor may submit its view this frame: the primary's (the default backbuffer) always, another
        // window's while it has its framebuffer. v0.24.0: on Windows a window resized after its first frame gets its
        // new framebuffer two frames after the old one goes (Direct3D 11 allows one flip-model swap chain per window,
        // and bgfx makes a frame's framebuffers before it destroys that frame's), and its editor submits nothing
        // meanwhile rather than draw into the primary's backbuffer. Elsewhere a window is always drawable.
        bool drawable(void* nwh) const;

        bgfx::ViewId viewIdFor(void* nwh);

        // 0.25.0 (gpu/EditorHost.h "Unchanged frames"): a number that changes whenever <nwh>'s drawable is made again,
        // so that nothing presented there before is known to be on screen: its registration (acquire(), including the
        // re-registrations of a primary's rebuild and of a restart off a headless primary), a resize to another size,
        // and on Windows the framebuffer made after one. Never 0 for a registered window; 0 for one that is not.
        uint32_t surfaceRevision(void* nwh) const;

        // 0.25.0: whether bgfx has work that waits for a frame although no editor submits one: views released and not
        // yet let go (afterFrame), or on Windows a framebuffer to make. The FramePump then runs a bgfx::frame() that
        // draws and presents nothing, so a closed editor's view is let go while the others leave their pictures up.
        bool framePending() const noexcept;

        bool valid() const { return initialised_; }

        // Whether acquire() can take another window at all. Distinct from a
        // failure: an editor that finds every slot taken waits for one.
        // Headless registrations (the null window) take no slot (v0.23.1).
        bool hasFreeSlot() const { return windowsRegistered() < maxWindows(); }

        // Whether this window is currently registered. False after a primary
        // rebuild that failed: see release().
        bool owns(void* nwh) const
        {
            for (int i = 0; i < windowCount_; ++i)
                if (windows_[i].nwh == nwh) return true;
            return false;
        }

        // Shared draw resources. One program draws every primitive.
        bgfx::ProgramHandle progUi()    const { return progUi_; }
        bgfx::UniformHandle uViewSize() const { return uViewSize_; }
        bgfx::UniformHandle sTexColor() const { return sTexColor_; }
        bgfx::TextureHandle fontTex()   const { return fontTex_; }
        const bgfx::VertexLayout& layout() const { return layout_; }

        // v0.26.0 (the header): the same program drawing primitives as instances, its quad and its colour table.
        // Invalid while instancing() is false.
        bgfx::ProgramHandle      progUiInstanced() const { return progUiInst_; }
        bgfx::VertexBufferHandle quad()            const { return quad_; }
        bgfx::IndexBufferHandle  quadIndices()     const { return quadIndices_; }
        bgfx::UniformHandle      uUnorm8()         const { return uUnorm8_; }
        bool instancing() const
        {
            return bgfx::isValid(progUiInst_) && bgfx::isValid(quad_) && bgfx::isValid(quadIndices_)
                && bgfx::isValid(uUnorm8_);
        }

        // FontService's atlas (text/FontService.h): the CPU bake the recorder lays text out against.
        const FontAtlasSdf& font() const;

        // False when the atlas could not be baked. The GPU path still runs —
        // shapes draw, text is skipped — rather than taking the whole editor
        // down over a font problem.
        bool hasFont() const { return fontBaked_ && bgfx::isValid(fontTex_); }

        // False means the bundled face could not be loaded and the panel is
        // running on a system font — layout will differ from machine to
        // machine. Should be impossible; worth being able to ask.
        bool usingBundledFont() const;

    private:
        BgfxContext() = default;
        bool initBackend(void* nwh, int physW, int physH);
        bool createResources();
        void destroyResources();
        int  maxWindows() const noexcept;
        int  windowsRegistered() const noexcept;     // registrations of a window (nwh != nullptr), v0.23.1

        struct Window
        {
            void* nwh = nullptr;
            bgfx::FrameBufferHandle fb = BGFX_INVALID_HANDLE;
            bgfx::ViewId view = 0;
            int w = 0, h = 0;
            bool primary = false;
            int rebuild = 0;                         // Windows: frames until its framebuffer is made again; 0: none due
            uint32_t revision = 0;                   // 0.25.0: surfaceRevision(); stamped by stamp()
        };

        // v0.23.1: the null window's registrations have room of their own beside the windows' slots (the header): as
        // many as there can be windows, so nothing that v0.23.0 registered is refused.
        static constexpr int kMaxHeadless = kMaxWindows;
        static constexpr int kMaxRegistrations = kMaxWindows + kMaxHeadless;

        Window windows_[kMaxRegistrations];          // windows and headless registrations, in registration order
        uint32_t revisions_ = 0;                     // 0.25.0: the last revision handed out
        uint32_t stamp() noexcept;                   // the next revision (never 0)
        int windowCount_ = 0;                        // registrations of both kinds
        Config config_{};
        uint32_t activeTransientVbBytes_ = 0;        // what the running bgfx was initialised with

        // View ids are allocated from a free list rather than derived from
        // windowCount_. Deriving them collided: release() compacts the array
        // without renumbering, so closing the middle of three editors and
        // opening a new one handed the newcomer an id still in use, and both
        // windows then re-pointed the same view's framebuffer every frame.
        bool viewUsed_[kMaxWindows + 1] = {};
        bgfx::ViewId allocViewId();
        void freeViewId(bgfx::ViewId v);

        bool initialised_ = false;
        bool resourcesReady_ = false;
        int  primaryW_ = 0, primaryH_ = 0;

        bgfx::VertexLayout  layout_{};
        bgfx::ProgramHandle progUi_    = BGFX_INVALID_HANDLE;
        bgfx::UniformHandle uViewSize_ = BGFX_INVALID_HANDLE;
        bgfx::UniformHandle sTexColor_ = BGFX_INVALID_HANDLE;
        bgfx::TextureHandle fontTex_   = BGFX_INVALID_HANDLE;

        // Held explicitly. The program is created with destroyShaders = false,
        // so the shaders are ours to destroy; creating them inline leaked a
        // handle per editor open/close cycle, and bgfx's 512-handle ceiling
        // then killed the GPU path for the rest of the host session.
        bgfx::ShaderHandle vsUi_ = BGFX_INVALID_HANDLE;
        bgfx::ShaderHandle fsUi_ = BGFX_INVALID_HANDLE;

        // v0.26.0: the instanced twin (shares fsUi_), its quad and its table.
        bgfx::ShaderHandle       vsUiInst_ = BGFX_INVALID_HANDLE;
        bgfx::ProgramHandle      progUiInst_ = BGFX_INVALID_HANDLE;
        bgfx::VertexLayout       quadLayout_{};
        bgfx::VertexBufferHandle quad_ = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  quadIndices_ = BGFX_INVALID_HANDLE;
        bgfx::UniformHandle      uUnorm8_ = BGFX_INVALID_HANDLE;

        bool fontBaked_ = false;                     // FontService's atlas was baked when the texture was made

        // Views released while bgfx may still have commands that name them (v0.21.0): each let go after `frames`
        // more bgfx::frame() calls, or at shutdown.
        struct Retired
        {
            void* nwh = nullptr;
            int frames = 0;
        };
        static constexpr int kMaxRetired = 4 * kMaxWindows;
        Retired retired_[kMaxRetired];
        int retiredCount_ = 0;
        void retire(void* nwh);                      // let go two frames from now (at once when the list is full)
        void releaseRetired();                       // let every retired view go: bgfx ran (or dropped) their commands
    };
}

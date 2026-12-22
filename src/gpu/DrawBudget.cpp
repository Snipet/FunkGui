#include "DrawBudget.h"

#include <bgfx/bgfx.h>

namespace funkgui::draws::gpu
{
    namespace
    {
        detail::DrawBudget budget;
        bgfx::FrameBufferHandle placeholder = BGFX_INVALID_HANDLE;   // 1 x 1, made at the first growth
    }

    void start() noexcept
    {
        const bgfx::Caps* caps = bgfx::getCaps();
        budget.reset(caps != nullptr ? caps->limits.maxDrawCalls : detail::DrawBudget::kStart);
        placeholder = BGFX_INVALID_HANDLE;
    }

    void releaseGpu() noexcept
    {
        if (bgfx::isValid(placeholder))
            bgfx::destroy(placeholder);
        placeholder = BGFX_INVALID_HANDLE;
    }

    bool reserve(uint32_t calls) noexcept
    {
        // The statistics belong to the copy of the frame being filled, and the time between frames is written when it
        // starts: together they tell one frame from the next whoever calls bgfx::frame().
        const bgfx::Stats* stats = bgfx::getStats();
        budget.frame(stats, stats->cpuTimeFrame);
        if (budget.take(calls))
            return true;

        // A view of its own, below the two that pictures and captures use (gpu/GpuPicture.cpp, HostWindow::capture),
        // and never the default backbuffer: a view that draws there presents the primary window.
        const auto view = static_cast<bgfx::ViewId>(bgfx::getCaps()->limits.maxViews - 3u);
        if (!bgfx::isValid(placeholder))
        {
            placeholder = bgfx::createFrameBuffer(uint16_t{ 1 }, uint16_t{ 1 }, bgfx::TextureFormat::BGRA8);
            if (!bgfx::isValid(placeholder))
                return true;                         // cannot ask: the frame as far as bgfx has room for it
            bgfx::setViewFrameBuffer(view, placeholder);
            bgfx::setViewRect(view, 0, 0, 1, 1);
            bgfx::setViewClear(view, BGFX_CLEAR_NONE);
        }
        for (uint32_t n = budget.grow(calls); n > 0; --n)
            bgfx::touch(view);
        return false;
    }
}

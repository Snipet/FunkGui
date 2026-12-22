#pragma once

// The draw calls of a bgfx frame, counted before they are made (src/gpu/, private). bgfx is started with room for
// kStart draw calls a frame (BgfxContext.cpp) rather than its compiled 65,535, whose arrays are 32 MiB it zeroes at the
// start. Past its room bgfx drops the rest of the frame's draw calls without a word and grows only for later frames, and
// it keeps two copies of the frame, filled in turn, each growing by itself: left to bgfx, a frame of more calls would be
// shown with holes, twice, and a window that then leaves its picture up would keep them. So BgfxSink asks here first. A
// frame that does not fit is held (BgfxSink::Result::held): nothing of it is submitted, the window keeps the picture it
// has, and the room is asked for with placeholder calls into a 1 x 1 target nobody sees; the host submits the frame
// again after the next bgfx::frame(). The room never shrinks while bgfx runs (Init::Limits::numDrawCallPeakFrames).
//
// DrawBudget is the arithmetic, without bgfx (fg.gpu.draw_budget drives it); draws::gpu below ties it to bgfx. bgfx's
// thread.

#include <algorithm>
#include <cstdint>

namespace funkgui::detail
{
    class DrawBudget
    {
    public:
        static constexpr uint32_t kStart = 4096;     // the draw calls bgfx starts with room for
        static constexpr uint32_t kBlock = 1024;     // bgfx grows by blocks of this (BGFX_CONFIG_DRAW_CALL_BLOCK)
        static constexpr uint32_t kSlack = 64;       // calls not counted here: the touches of a picture's or test's views

        // bgfx started, with room for kStart and never for more than `most` calls a frame.
        void reset(uint32_t most) noexcept
        {
            *this = DrawBudget{};
            most_ = most;
        }

        // The frame being filled: `id` tells bgfx's copies apart, `stamp` changes from one frame to the next. A copy
        // whose growth was asked for has grown when it is filled again.
        void frame(const void* id, int64_t stamp) noexcept
        {
            if (started_ && copies_[at_].id == id && stamp_ == stamp)
                return;
            started_ = true;
            stamp_ = stamp;
            used_ = held_ = 0;
            full_ = false;
            at_ = copies_[0].id == id || copies_[0].id == nullptr ? 0 : 1;
            Copy& c = copies_[at_];
            if (c.id != id)
                c = Copy{ id, kStart, 0 };           // bgfx's second copy (or, were it to have more, one not known)
            c.room = std::max(c.room, c.asked);
            c.asked = 0;
        }

        // Takes room for `calls` more calls in this frame: false when they do not fit, and none is taken. With all the
        // room bgfx can have, always true: past it bgfx drops the rest, as it always has.
        bool take(uint32_t calls) noexcept
        {
            const Copy& c = copies_[at_];
            if (full_ || (c.room < most_ && uint64_t{ used_ } + calls + kSlack > c.room))
                return false;
            used_ = static_cast<uint32_t>(std::min<uint64_t>(uint64_t{ used_ } + calls, most_));
            return true;
        }

        // For `calls` that take() refused: the placeholder calls to make now, so that this copy has room for them, and
        // for everything else this frame holds, when it is filled again. They fill the frame: nothing more fits in it.
        uint32_t grow(uint32_t calls) noexcept
        {
            Copy& c = copies_[at_];
            full_ = true;
            held_ += calls;
            const uint64_t blocks = (used_ + held_ + kSlack + kBlock - 1u) / kBlock;
            const auto want = static_cast<uint32_t>(std::min<uint64_t>(blocks * kBlock, most_));
            if (want <= c.asked)
                return 0;
            const uint32_t more = want - c.asked;
            c.asked = want;
            return more;
        }

        uint32_t room() const noexcept { return copies_[at_].room; }
        uint32_t used() const noexcept { return used_; }

    private:
        struct Copy
        {
            const void* id = nullptr;
            uint32_t room = kStart;
            uint32_t asked = 0;                      // its room when it is filled again; 0: as it is
        };
        Copy     copies_[2]{};
        int      at_ = 0;                            // the copy being filled
        bool     started_ = false;
        bool     full_ = false;                      // placeholders fill it
        int64_t  stamp_ = 0;
        uint32_t used_ = 0;
        uint64_t held_ = 0;                          // the calls refused in this frame
        uint32_t most_ = 0xffff;
    };
}

namespace funkgui::draws::gpu
{
    void start() noexcept;                           // after bgfx::init (BgfxContext::initBackend)
    void releaseGpu() noexcept;                      // before bgfx::shutdown (BgfxContext::destroyResources)
    // Room for `calls` draw calls in the frame being filled. false: none was taken, more was asked for, and the frame
    // is to be submitted again after the next bgfx::frame().
    bool reserve(uint32_t calls) noexcept;
}

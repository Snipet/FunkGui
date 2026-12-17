#pragma once

// Pictures in the registry (v0.29.0): RAII handles over canvas/Images.h, so a decoded picture is drawn with
// Canvas::image(picture.id(), dst) and leaves the registry when its handle goes. Plain C++, every configuration.
//
// ---- Ids ------------------------------------------------------------------------------------------------------------
// The registry's ids are a product's to choose; these handles take theirs from a reserved range, [kFirstId, kLastId] =
// [0x80000000, 0xFFFFFFFE], allocated by allocateId() from one process-wide atomic counter (each id handed out once;
// after kLastId it starts again at kFirstId, skipping ids the registry holds). A product's own ids must stay below
// 0x80000000; then they never collide with a handle's.
//
// ---- Threads --------------------------------------------------------------------------------------------------------
// allocateId() is safe from any thread. The handles are for the message (UI) thread, as images::set() is: create,
// advance and destroy them there. Decoding (media/Bitmap.h) is reentrant, so a worker may decode and the UI thread call
// Picture::fromBitmap() with the result. Nothing here runs inside a draw: draw() only reads id().

#include <funkgui/media/Bitmap.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace funkgui::media
{
    inline constexpr uint32_t kFirstId = 0x80000000u;
    inline constexpr uint32_t kLastId = 0xFFFFFFFEu;

    uint32_t allocateId() noexcept;                  // the next id of the range (never 0)

    // One still picture under one id (the bitmap fitted to images::kMaxSide).
    class Picture
    {
    public:
        Picture() = default;                         // empty: id() 0, false
        ~Picture();                                  // images::remove(id())
        Picture(Picture&& o) noexcept;
        Picture& operator=(Picture&& o) noexcept;
        Picture(const Picture&) = delete;
        Picture& operator=(const Picture&) = delete;

        // Each returns an empty Picture, with *why, when nothing could be decoded or registered.
        static Picture fromFile(const char* utf8Path, std::string* why = nullptr);       // decodeFile()
        static Picture fromMemory(std::span<const uint8_t> bytes, std::string* why = nullptr);   // decode()
        static Picture fromBitmap(const Bitmap& bitmap, std::string* why = nullptr);

        uint32_t id() const noexcept { return id_; }
        int  width() const noexcept { return w_; }   // the registered size (after fitting)
        int  height() const noexcept { return h_; }
        explicit operator bool() const noexcept { return id_ != 0; }
        void reset() noexcept;                       // removes the picture now; empty afterwards

    private:
        uint32_t id_ = 0;
        int w_ = 0, h_ = 0;
    };

    // An animation (an animated GIF, media/Bitmap.h decodeAnimation()) as pictures in the registry.
    //
    // Memory: every frame is registered under an id of its own when the handle is made, so a frame change is only a
    // different id() to draw (no upload per frame: each GPU sink uploads a frame's texture the first time it draws it
    // and keeps it). The total is bounded by decodeAnimation()'s texel cap (kMaxAnimationTexels by default; scaled
    // down, then decimated, beyond it).
    //
    // Time comes only from advance(dt), called from the Panel's tick(dt): deterministic, no clock. A new handle shows
    // frame 0 at time 0, playing.
    class AnimatedPicture
    {
    public:
        AnimatedPicture() = default;
        ~AnimatedPicture();                          // removes every frame
        AnimatedPicture(AnimatedPicture&& o) noexcept;
        AnimatedPicture& operator=(AnimatedPicture&& o) noexcept;
        AnimatedPicture(const AnimatedPicture&) = delete;
        AnimatedPicture& operator=(const AnimatedPicture&) = delete;

        static AnimatedPicture fromFile(const char* utf8Path, std::string* why = nullptr);
        static AnimatedPicture fromMemory(std::span<const uint8_t> bytes, std::string* why = nullptr,
                                          int64_t maxTexels = kMaxAnimationTexels);
        static AnimatedPicture fromAnimation(const Animation& animation, std::string* why = nullptr);

        explicit operator bool() const noexcept { return !ids_.empty(); }
        uint32_t id() const noexcept;                // the registry id of the frame to draw now; 0 when empty
        int   frame() const noexcept { return frame_; }
        int   frameCount() const noexcept { return static_cast<int>(ids_.size()); }
        int   width() const noexcept { return w_; }  // every frame's registered size
        int   height() const noexcept { return h_; }
        int   delayMs(int frame) const noexcept;     // 0 for an index out of range
        float duration() const noexcept;             // one play, in seconds (the sum of the delays)
        int   loops() const noexcept { return loops_; }      // plays in all; 0 = forever
        int   playsDone() const noexcept { return plays_; }  // completed plays
        bool  finished() const noexcept { return finished_; } // the last play ended: frozen on the last frame

        // Moves the animation on by dt seconds (ignored unless finite and > 0, or while paused or finished; a single
        // frame never changes). Returns whether the frame to draw changed. A dt spanning whole plays skips them in
        // one step (a looping animation lands where it would have; a finite one may finish). When the last play
        // ends it stops on the last frame and finished() is true.
        bool advance(float dt) noexcept;
        void setPlaying(bool playing) noexcept { playing_ = playing; }
        bool playing() const noexcept { return playing_; }
        void restart() noexcept;                     // frame 0, time 0, plays 0, not finished (playing unchanged)

    private:
        void release() noexcept;

        std::vector<uint32_t> ids_;
        std::vector<int> delays_;                    // ms
        int64_t totalMs_ = 0;
        double  elapsedMs_ = 0.0;                    // time spent in the current frame
        int frame_ = 0, loops_ = 1, plays_ = 0, w_ = 0, h_ = 0;
        bool playing_ = true, finished_ = false;
    };
}

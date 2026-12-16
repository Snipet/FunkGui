#pragma once

// Private to src/media/: what the translation units that compile a vendored decoder (StbImage.cpp, NanoSvg.cpp) offer
// the rest of the module. No vendored header is included anywhere else.

#include <funkgui/media/Bitmap.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace funkgui::media::detail
{
    // StbImage.cpp. stbInfo: the picture's size from its header (false when stb_image does not recognise it).
    bool stbInfo(std::span<const uint8_t> bytes, int& w, int& h) noexcept;

    // The picture as straight RGBA8 (the caller has checked the size against the caps). False with *why on failure.
    bool stbDecode(std::span<const uint8_t> bytes, Bitmap& out, std::string* why);

    // A GIF's frames in order, each the whole composited canvas (w x h straight RGBA8, valid during the call) with its
    // delay in ms as stored (no clamp), for at most maxFrames frames or until onFrame returns false. A decoding error
    // after the first frame ends the animation (the frames so far stand); one before it is a failure (*why).
    using GifFrameFn = std::function<bool(const uint8_t* rgba, int w, int h, int delayMs)>;
    bool stbGifFrames(std::span<const uint8_t> bytes, int maxFrames, const GifFrameFn& onFrame, std::string* why);

    // Decode.cpp: in-place helpers shared with Picture.cpp and NanoSvg.cpp.
    void setWhy(std::string* why, const std::string& text);

    // The size fitted() gives a w x h picture for maxSide (unchanged when it fits).
    void fittedSize(int w, int h, int maxSide, int& outW, int& outH) noexcept;

    // The box-filter resample of fitted(): src (w x h straight RGBA8) into nw x nh (each <= the source's side).
    void resample(const uint8_t* src, int w, int h, int nw, int nh, Bitmap& out);
}

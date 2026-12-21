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

    // A rectangle of a GIF's canvas, in pixels.
    struct GifRect
    {
        int x = 0, y = 0, w = 0, h = 0;
    };

    // A GIF's frames in order, each the whole composited canvas (w x h straight RGBA8, valid during the call) with its
    // delay in ms as stored (no clamp), for at most maxFrames frames or until onFrame returns false. `changed` holds
    // the rectangles (1 to 2) outside which the canvas is what it was at the previous call (the whole canvas on the
    // first): the previous frame's disposal and this frame's own rectangle. keepPrevious: whether to keep the picture "restore
    // to previous" goes back to (stb_image keeps it always); without it such a frame restores to the background, as
    // stb_image does before it has one. A decoding error after the first frame ends the animation (the frames so far
    // stand); one before it is a failure (*why).
    using GifFrameFn = std::function<bool(const uint8_t* rgba, int w, int h, int delayMs, const GifRect* changed,
                                          int changedCount)>;
    bool stbGifFrames(std::span<const uint8_t> bytes, int maxFrames, bool keepPrevious, const GifFrameFn& onFrame,
                      std::string* why);

    // A PNG, JPEG or PNM header's bytes per pixel at the peak of stb_image's decoding into a Bitmap (media/Bitmap.h
    // kMaxDecodeBytes; the input itself not counted), from its first bytes: 8 for anything stored as 8-bit and not
    // interlaced or progressive, more for 16-bit samples, Adam7 interlacing and progressive JPEG (and less for a
    // baseline JPEG with fewer than 4 full components).
    double stbPeakBytesPerPixel(std::span<const uint8_t> bytes) noexcept;

    // Decode.cpp: in-place helpers shared with Picture.cpp and NanoSvg.cpp.
    void setWhy(std::string* why, const std::string& text);

    // The size fitted() gives a w x h picture for maxSide (unchanged when it fits).
    void fittedSize(int w, int h, int maxSide, int& outW, int& outH) noexcept;

    // The box-filter resample of fitted(): src (w x h straight RGBA8) into nw x nh (each <= the source's side).
    void resample(const uint8_t* src, int w, int h, int nw, int nh, Bitmap& out);

    // The same, for the destination texels ox0 <= x < ox1, oy0 <= y < oy1 of `out` only (already nw x nh): each texel
    // comes out exactly as resample() makes it (its arithmetic depends on that texel's source texels alone).
    void resampleRegion(const uint8_t* src, int w, int h, int ox0, int oy0, int ox1, int oy1, Bitmap& out);
}

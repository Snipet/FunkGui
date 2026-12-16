#pragma once

// Media (v0.29.0): decoding image files into pixels for the picture registry (canvas/Images.h). Plain C++ in
// FunkGui::core with no GPU, no JUCE, no SDL and no Emscripten: the same in every configuration (headless, desktop,
// browser, with and without JUCE). The decoders are vendored (third_party/README.md): stb_image for PNG, JPEG, GIF,
// BMP and PNM, nanosvg for SVG; each is compiled in one translation unit of src/media/ with internal linkage only, so
// a process (a plug-in host) or a consumer target holding its own copy of either never collides with FunkGui's.
//
// Nothing here draws or is called while drawing: decoding is an explicit call, made before a frame (a Panel's
// constructor, an event, a loading step), and media/Picture.h hands the result to the registry.
//
// ---- Threads --------------------------------------------------------------------------------------------------------
// Every function of this header is reentrant and may run on any thread, several at once (no shared state: stb_image's
// failure text is per thread and FunkGui never sets its process-wide flags). Decoding on a worker thread and handing
// the Bitmap to the message thread for media/Picture.h is the intended pattern for large files.
//
// ---- Hostile input --------------------------------------------------------------------------------------------------
// Any bytes may be passed: a truncated, corrupt or malicious file makes decode() return false (with `why` in words),
// never crash, and never allocate beyond the caps below. What is refused before anything is allocated: a file over
// kMaxFileBytes, a picture with a side over kMaxDecodeSide or more than kMaxDecodePixels pixels, or one that would need
// more than kMaxDecodeBytes while decoding (its header is read first), an SVG over kMaxSvgBytes or over media/Svg.h
// kMaxSvgWork. Time is bounded too: decoding a raster picture is linear in its pixels and its file, an animation is
// held to kMaxAnimationWork, an SVG to kMaxSvgWork.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace funkgui::media
{
    inline constexpr std::size_t kMaxFileBytes = std::size_t{ 256 } << 20;      // readFile()'s default cap
    inline constexpr std::size_t kMaxSvgBytes = std::size_t{ 16 } << 20;        // an SVG document's text
    inline constexpr int         kMaxDecodeSide = 16384;                         // a decoded picture's width and height
    inline constexpr int64_t     kMaxDecodePixels = int64_t{ 1 } << 26;         // w * h (64 Mpx: 256 MB of RGBA8)

    // The most memory decode() takes for a raster picture at its peak, the returned Bitmap included: 8 bytes a pixel
    // at kMaxDecodePixels (stb_image's picture and its RGBA8 copy, or the inflated PNG rows and the picture), plus a
    // 16 MB margin (row buffers, JPEG's padding to whole blocks) and up to twice the input's size (PNG gathers its
    // compressed data), the input itself not counted. A picture whose pixels times the bytes a pixel its kind needs at
    // the peak exceed it is refused from its header, before anything is allocated: 8 for 8-bit PNG (not interlaced),
    // baseline JPEG, GIF, BMP and 8-bit PNM, which keep the whole kMaxDecodePixels; 10 for 16-bit PPM (53 Mpx); 14 for
    // Adam7-interlaced 8-bit PNG (38 Mpx); 16 for 16-bit PNG (32 Mpx) and 28 interlaced (19 Mpx); for progressive JPEG
    // 3 per component's share of the pixels and 4 (8.5 for 4:2:0 YCbCr: 63 Mpx; 13 unsubsampled: 41 Mpx; 16 CMYK).
    // stb_image's allocations are also counted as they are made, and one that would pass this bound fails the decode
    // ("out of memory"): a PNG whose data inflates to more than its size needs, which stb_image would grow to 4 GB.
    inline constexpr int64_t     kMaxDecodeBytes = kMaxDecodePixels * 8;        // 512 MB

    // Decoded pixels: w x h straight (not premultiplied) RGBA8 texels, tightly packed rows from the top, exactly what
    // images::set() takes. Empty (0 x 0, no texels) when nothing was decoded.
    struct Bitmap
    {
        int w = 0, h = 0;
        std::vector<uint8_t> rgba;                   // w * h * 4 bytes

        bool empty() const noexcept
        {
            return w < 1 || h < 1 || rgba.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
        }
    };

    // What a file holds, by its first bytes (never by a name's extension).
    enum class Format
    {
        unknown,
        png,                                         // 89 'P' 'N' 'G' 0D 0A 1A 0A
        jpeg,                                        // FF D8 FF (baseline and progressive)
        gif,                                         // "GIF87a" / "GIF89a" (decode(): the first frame)
        bmp,                                         // "BM"
        pnm,                                         // binary PGM / PPM: "P5" / "P6" and a whitespace
        svg                                          // text (an optional UTF-8 BOM, whitespace, '<') with "<svg" in its
                                                     // first 4096 bytes
    };

    const char* formatName(Format) noexcept;          // "png", "jpeg", ...; "unknown"
    Format sniff(std::span<const uint8_t> bytes) noexcept;

    // Decodes a picture: a raster format at its own size, a GIF's first frame (composited as decodeAnimation()
    // composites it), an SVG at its intrinsic size (media/Svg.h SvgDocument::width/height, rounded up; one larger than
    // images::kMaxSide (4096) in either side is scaled down to fit, aspect kept). Every format becomes straight RGBA8:
    // grey and palette pictures are expanded, a missing alpha is 255, 16-bit channels keep their high byte (v >> 8); no
    // colour profile or gamma chunk is applied. On failure `out` is left empty and *why (when given) says what failed.
    bool decode(std::span<const uint8_t> bytes, Bitmap& out, std::string* why = nullptr);

    // Reads a whole file (a UTF-8 path, std::FILE; _wfopen on Windows) into `out`. False, with *why, when it cannot be
    // opened or read, or is larger than maxBytes.
    bool readFile(const char* utf8Path, std::vector<uint8_t>& out, std::string* why = nullptr,
                  std::size_t maxBytes = kMaxFileBytes);

    // readFile() then decode().
    bool decodeFile(const char* utf8Path, Bitmap& out, std::string* why = nullptr);

    // The bitmap scaled down so that neither side exceeds maxSide, aspect kept: the scale is maxSide / max(w, h), each
    // new side max(1, round(side * scale)), and each texel the exact area-weighted mean (a box filter with fractional
    // coverage at its edges) of the source texels under it, averaged premultiplied (no colour bleeds from transparent
    // texels) and rounded back to straight RGBA8. A bitmap that already fits (or maxSide < 1, or an empty one) comes
    // back as a copy. media/Picture.h applies it with images::kMaxSide wherever a picture enters the registry.
    Bitmap fitted(const Bitmap& in, int maxSide);

    // ---- Animations (GIF) -------------------------------------------------------------------------------------------
    // Every frame of an animated GIF, fully composited (each frame is the whole canvas as it shows, the previous
    // frames' disposal applied as stb_image does it: "restore to background" clears to transparent when the GIF has a
    // transparent index, else to its background colour), with its delay and the loop count.
    struct Animation
    {
        std::vector<Bitmap> frames;                  // all the same size
        std::vector<int>    delaysMs;                // one per frame, after the clamp below
        int loops = 1;                               // plays in all; 0 = forever (see below)
        int sourceFrames = 0;                        // frames read (more than frames.size() when decimated)
        int sourceW = 0, sourceH = 0;                // the GIF's canvas size (frames may be scaled down from it)
    };

    // Total texels decodeAnimation() keeps by default: 16 Mpx (64 MB of RGBA8; about 85 MB once registered, with the
    // registry's premultiplied mip chain).
    inline constexpr int64_t kMaxAnimationTexels = int64_t{ 1 } << 24;
    inline constexpr int     kMaxAnimationFrames = 4096;     // frames read from a file; the rest are ignored
    inline constexpr int     kMinAnimationSide = 64;         // the smallest side the texel cap scales frames to

    // The most work decodeAnimation() does for a GIF, in canvas pixels touched, worked out from the file's structure
    // before anything is decoded (planAnimation()): the first frame's whole canvas; each frame's own rectangle and the
    // previous frame's when it is disposed of (twice when the file restores to previous anywhere: the copy kept for it
    // follows the same rectangles); for scaled frames, the source texels under the destination texels those
    // rectangles touch (resampled again there only); each kept frame's texels; 64 more for each row of a rectangle.
    // A GIF over it is read only as far as fits (its first frames; at least one). With 2^30, a GIF at kMaxDecodePixels
    // whose every frame redraws the whole canvas keeps 2 to 4 frames, a 1920 x 1080 one about 130 to 200, a GIF of
    // small changes on a large canvas all 4096. Measured worst cases on a 4-core Linux container under load 12: 2 to
    // 3.7 s (8192 x 8192 canvas, frames of whole rows, whole columns or the whole canvas, disposed to the background);
    // the memory: the canvas once (stb_image's), once more when the file restores to previous, and the kept frames
    // (maxTexels).
    inline constexpr int64_t kMaxAnimationWork = int64_t{ 1 } << 30;

    // The longest delay a kept frame gets when decimation adds the dropped frames' delays to it (about 24 days: the
    // sum is clamped, never wraps).
    inline constexpr int     kMaxAnimationDelayMs = 0x7fffffff / 1000 * 1000;

    // Decodes every frame of a GIF (any other format decode() takes becomes one frame with delay 0 and loops 1).
    // - Delays: a frame's delay in ms is its GIF delay (1/100 s units); one of 10 ms or less (0 or 1 unit, which
    //   browsers treat as "too fast") becomes 100 ms, as Chrome and Firefox do.
    // - Loops (the NETSCAPE2.0 extension): count 0 = forever (loops 0); count n > 0 = the animation repeats n times
    //   after the first play (loops n + 1, as browsers); no extension = it plays once (loops 1).
    // - Memory: frames.size() * w * h never exceeds maxTexels. When all the GIF's frames at its own size (fitted to
    //   images::kMaxSide) would, every frame is scaled down by the same factor (fitted()) far enough to fit, but no
    //   further than kMinAnimationSide on its longer side; if that is still too much, frames are decimated: every k-th
    //   frame is kept (k the smallest step that fits) and the dropped frames' delays are added to the frame shown
    //   before them, so the timing is kept (each sum at most kMaxAnimationDelayMs). Frames past kMaxAnimationFrames,
    //   or past those that fit kMaxAnimationWork, are not read; sourceFrames counts the frames read.
    // - Every texel cap applies to the frames' size as fitted (a still picture of 1 x N or N x 1 too): its longer side
    //   is shrunk until w * h fits.
    bool decodeAnimation(std::span<const uint8_t> bytes, Animation& out, std::string* why = nullptr,
                         int64_t maxTexels = kMaxAnimationTexels);

    // What decodeAnimation() will do with a GIF, worked out from the file's structure alone (its blocks are walked,
    // nothing is decoded or allocated beyond a few bytes a frame; fast whatever the file holds). False, with *why, for
    // anything not a GIF or over the size caps.
    struct AnimationPlan
    {
        int framesInFile = 0;                        // frame descriptors in the file
        int framesRead = 0;                          // at most kMaxAnimationFrames, fewer when kMaxAnimationWork says
        int framesKept = 0;                          // ceil(framesRead / step), unless the file is cut short
        int frameW = 0, frameH = 0;                  // the kept frames' size
        int step = 1;                                // every step-th frame is kept
        double work = 0.0;                           // kMaxAnimationWork's estimate for the frames read
    };
    bool planAnimation(std::span<const uint8_t> bytes, AnimationPlan& out, std::string* why = nullptr,
                       int64_t maxTexels = kMaxAnimationTexels);
}

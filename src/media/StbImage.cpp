// The one translation unit that compiles stb_image (third_party/stb, unmodified; third_party/README.md).
//
// Collision-proof: STB_IMAGE_STATIC gives every stb_image function internal linkage (its few types have no symbols),
// so another copy of stb_image in the same process or the same consumer target never meets this one. Only the formats
// FunkGui offers are compiled (PNG, JPEG incl. progressive, GIF, BMP, PNM), with no stdio (FunkGui reads files itself,
// media/Bitmap.h readFile) and STBI_MAX_DIMENSIONS bounding a side before anything is allocated. Its warnings are
// silenced around the include only (Clang, clang-cl, Apple clang and Emscripten all take the clang pragmas).
//
// stb_image keeps no state between calls here: its failure text is per thread (STBI_THREAD_LOCAL) and FunkGui never
// sets its process-wide flip/unpremultiply/convert flags, so every function below is reentrant.
//
// Its allocations go through a counting allocator (STBI_MALLOC, STBI_REALLOC, STBI_FREE) whose limit is per thread and
// set for the length of one call (media/Bitmap.h kMaxDecodeBytes): an allocation that would take stb_image's live bytes
// past it fails, which stb_image reports as "out of memory". That bounds what the header cannot, such as a PNG whose
// compressed data inflates to far more than its size needs (stb_image grows its buffer by doubling, up to 4 GB).

#include "Detail.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace funkgui::media::detail
{
    namespace
    {
        // The counting allocator: each block carries its size in a header of one max_align_t.
        struct AllocBudget
        {
            std::size_t live = 0;
            std::size_t limit = SIZE_MAX;
        };
        thread_local AllocBudget tAlloc;
        constexpr std::size_t kHead = alignof(std::max_align_t) > sizeof(std::size_t) ? alignof(std::max_align_t)
                                                                                       : sizeof(std::size_t);

        std::size_t sizeOf(void* p) noexcept
        {
            std::size_t n = 0;
            std::memcpy(&n, static_cast<unsigned char*>(p) - kHead, sizeof n);
            return n;
        }

        void* stbMalloc(std::size_t n) noexcept
        {
            AllocBudget& b = tAlloc;
            if (n > SIZE_MAX - kHead || n > b.limit || b.live > b.limit - n)
                return nullptr;
            auto* base = static_cast<unsigned char*>(std::malloc(n + kHead));
            if (base == nullptr)
                return nullptr;
            std::memcpy(base, &n, sizeof n);
            b.live += n;
            return base + kHead;
        }

        void stbFree(void* p) noexcept
        {
            if (p == nullptr)
                return;
            const std::size_t n = sizeOf(p);
            AllocBudget& b = tAlloc;
            b.live = b.live > n ? b.live - n : 0;
            std::free(static_cast<unsigned char*>(p) - kHead);
        }

        // Growing counts the old block and the new one together: realloc may hold both while it copies.
        void* stbRealloc(void* p, std::size_t n) noexcept
        {
            if (p == nullptr)
                return stbMalloc(n);
            const std::size_t old = sizeOf(p);
            AllocBudget& b = tAlloc;
            if (n > old && (n > SIZE_MAX - kHead || n > b.limit || b.live > b.limit - n))
                return nullptr;
            auto* base = static_cast<unsigned char*>(std::realloc(static_cast<unsigned char*>(p) - kHead, n + kHead));
            if (base == nullptr)
                return nullptr;
            std::memcpy(base, &n, sizeof n);
            b.live = b.live - std::min(b.live, old) + n;
            return base + kHead;
        }

        // The allocator's limit for the length of one call, restored after (calls do not nest, but stay correct if
        // they do).
        class AllocScope
        {
        public:
            explicit AllocScope(std::size_t limit) noexcept : saved_(tAlloc) { tAlloc = AllocBudget{ 0, limit }; }
            ~AllocScope() { tAlloc = saved_; }
            AllocScope(const AllocScope&) = delete;
            AllocScope& operator=(const AllocScope&) = delete;

        private:
            AllocBudget saved_;
        };

        // stb_image's limit for one picture: kMaxDecodeBytes, twice the input (PNG gathers its compressed data in a
        // buffer grown by doubling) and a margin for row buffers and JPEG's MCU padding.
        std::size_t allocLimit(std::size_t inputBytes) noexcept
        {
            constexpr std::size_t kMargin = std::size_t{ 16 } << 20;
            return static_cast<std::size_t>(kMaxDecodeBytes) + kMargin + 2u * std::min(inputBytes, kMaxFileBytes);
        }
    }
}

#define STBI_MALLOC(sz) funkgui::media::detail::stbMalloc(sz)
#define STBI_REALLOC(p, newsz) funkgui::media::detail::stbRealloc(p, newsz)
#define STBI_FREE(p) funkgui::media::detail::stbFree(p)

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_FAILURE_USERMSG
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STBI_ONLY_PNM
#define STBI_MAX_DIMENSIONS 16384

#if defined(__clang__)
  #pragma clang diagnostic push
  #pragma clang diagnostic ignored "-Wunknown-warning-option"
  #pragma clang diagnostic ignored "-Wunused-function"
  #pragma clang diagnostic ignored "-Wunused-parameter"
  #pragma clang diagnostic ignored "-Wunused-but-set-variable"
  #pragma clang diagnostic ignored "-Wsign-compare"
  #pragma clang diagnostic ignored "-Wshadow"
  #pragma clang diagnostic ignored "-Wimplicit-fallthrough"
  #pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wunused-but-set-variable"
  #pragma GCC diagnostic ignored "-Wsign-compare"
  #pragma GCC diagnostic ignored "-Wshadow"
  #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
  #pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
  #pragma warning(push, 0)
#endif

#include "../../third_party/stb/stb_image.h"

#if defined(__clang__)
  #pragma clang diagnostic pop
#elif defined(__GNUC__)
  #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
  #pragma warning(pop)
#endif

namespace funkgui::media::detail
{
    namespace
    {
        int clampedLen(std::span<const uint8_t> bytes) noexcept
        {
            // stb_image takes an int length; anything longer is cut (readFile's cap is far below INT_MAX).
            return bytes.size() > 0x7fffffffu ? 0x7fffffff : static_cast<int>(bytes.size());
        }

        std::string reason(const char* what)
        {
            const char* r = stbi_failure_reason();
            return std::string(what) + (r != nullptr && *r != 0 ? std::string(": ") + r : std::string());
        }
    }

    bool stbInfo(std::span<const uint8_t> bytes, int& w, int& h) noexcept
    {
        w = h = 0;
        int comp = 0;
        if (bytes.empty())
            return false;
        const AllocScope scope(allocLimit(bytes.size()));
        return stbi_info_from_memory(bytes.data(), clampedLen(bytes), &w, &h, &comp) != 0 && w > 0 && h > 0;
    }

    double stbPeakBytesPerPixel(std::span<const uint8_t> b) noexcept
    {
        const auto at = [&b](std::size_t i) { return i < b.size() ? static_cast<int>(b[i]) : 0; };
        if (b.size() >= 29 && std::memcmp(b.data(), "\x89PNG\r\n\x1a\n", 8) == 0
            && std::memcmp(b.data() + 12, "IHDR", 4) == 0)
        {
            // Not interlaced: the inflated rows and the picture at its own depth (RGBA at most) live together, then
            // the RGBA8 copy beside stb_image's: 8 bytes a pixel at 8 bits, 16 at 16. Adam7: the passes' rows are more
            // than stb_image's first guess, so its inflate buffer doubles (2 x 4 or 8), and each pass's picture (the
            // largest is half the pixels) lives beside the whole while it is copied in: 14 and 28.
            const bool sixteen = at(24) == 16, interlaced = at(28) != 0;
            return interlaced ? (sixteen ? 28 : 14) : (sixteen ? 16 : 8);
        }
        if (b.size() >= 4 && at(0) == 0xFF && at(1) == 0xD8)
        {
            // The frame header (SOF) gives the components. Baseline: a byte per component and pixel, and the RGBA8
            // output beside them (8 at most). Progressive: each component also keeps its DCT coefficients (2 bytes a
            // pixel) until the output is made: 3 per component and 4 (8.5 for 4:2:0 YCbCr, 13 unsubsampled).
            std::size_t p = 2;
            while (p + 4 <= b.size())
            {
                if (at(p) != 0xFF)
                    break;
                const int marker = at(p + 1);
                if (marker == 0xFF)
                {
                    ++p;                                     // fill bytes
                    continue;
                }
                if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
                {
                    p += 2;
                    continue;
                }
                const std::size_t len = static_cast<std::size_t>(at(p + 2) << 8 | at(p + 3));
                if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
                {
                    // Each component's share of the pixels by its sampling factors (4:2:0 chroma: a quarter each).
                    const int components = std::clamp(at(p + 9), 1, 4);
                    int hMax = 1, vMax = 1;
                    for (int c = 0; c < components; ++c)
                    {
                        hMax = std::max(hMax, std::clamp(at(p + 11 + 3u * c) >> 4, 1, 4));
                        vMax = std::max(vMax, std::clamp(at(p + 11 + 3u * c) & 15, 1, 4));
                    }
                    double share = 0.0;
                    for (int c = 0; c < components; ++c)
                        share += static_cast<double>(std::clamp(at(p + 11 + 3u * c) >> 4, 1, 4))
                                 * std::clamp(at(p + 11 + 3u * c) & 15, 1, 4) / (hMax * vMax);
                    const bool progressive = marker == 0xC2 || marker == 0xC6 || marker == 0xCA || marker == 0xCE;
                    return (progressive ? 3.0 : 1.0) * share + 4.0;
                }
                if (marker == 0xDA || marker == 0xD9 || len < 2)
                    break;
                p += 2 + len;
            }
            return 16.0;                                     // no frame header found: the most a JPEG can need
        }
        if (b.size() >= 2 && at(0) == 'P' && (at(1) == '5' || at(1) == '6')
            && stbi_is_16_bit_from_memory(b.data(), clampedLen(b)) != 0)
            return 10;                                       // 16-bit PPM: 6 bytes, then 6 + 3 while it becomes 8-bit
        return 8;                                            // 8-bit PNM, BMP, GIF: the picture and its RGBA8 copy
    }

    bool stbDecode(std::span<const uint8_t> bytes, Bitmap& out, std::string* why)
    {
        out = Bitmap{};
        int w = 0, h = 0, comp = 0;
        const AllocScope scope(allocLimit(bytes.size()));
        stbi_uc* px = bytes.empty() ? nullptr
                                    : stbi_load_from_memory(bytes.data(), clampedLen(bytes), &w, &h, &comp, 4);
        if (px == nullptr)
        {
            setWhy(why, reason("cannot decode the picture"));
            return false;
        }
        if (w < 1 || h < 1)
        {
            stbi_image_free(px);
            setWhy(why, "the picture has no pixels");
            return false;
        }
        out.w = w;
        out.h = h;
        out.rgba.assign(px, px + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        stbi_image_free(px);
        return true;
    }

    bool stbGifFrames(std::span<const uint8_t> bytes, int maxFrames, bool keepPrevious, const GifFrameFn& onFrame,
                      std::string* why)
    {
        // stbi__load_gif_main's loop (stb_image.h), frame by frame, so that the caller keeps only what it wants: the
        // reference picture for "restore to previous" is the last frame that did not ask for it, as stb keeps it.
        // That copy is brought up to date by the rectangles that changed since it was last taken, not the whole
        // canvas, and is kept only when the file restores to previous anywhere (keepPrevious).
        const AllocScope scope(allocLimit(bytes.size()));
        stbi__context s;
        stbi__start_mem(&s, bytes.data(), clampedLen(bytes));
        if (bytes.empty() || !stbi__gif_test(&s))
        {
            setWhy(why, "not a GIF");
            return false;
        }
        stbi__gif* g = static_cast<stbi__gif*>(stbi__malloc(sizeof(stbi__gif)));
        if (g == nullptr)
        {
            setWhy(why, "out of memory");
            return false;
        }
        std::memset(g, 0, sizeof(stbi__gif));
        std::vector<uint8_t> saved;
        std::vector<GifRect> unsaved;                        // changed since `saved` was taken
        int frames = 0, comp = 0;
        bool ok = true;
        while (frames < maxFrames)
        {
            // What this call changes: the previous frame's disposal (2 background, 3 previous) over its rectangle.
            GifRect changed[2];
            int count = 0;
            const bool first = g->out == nullptr;
            if (!first)
            {
                const int dispose = (g->eflags & 0x1c) >> 2;
                if ((dispose == 2 || dispose == 3) && g->line_size > 0)
                    changed[count++] = { g->start_x / 4, g->start_y / g->line_size, (g->max_x - g->start_x) / 4,
                                         (g->max_y - g->start_y) / g->line_size };
            }
            stbi_uc* px = stbi__gif_load_next(&s, g, &comp, 4, saved.empty() ? nullptr : saved.data());
            if (px == nullptr)
            {
                if (frames == 0)
                {
                    setWhy(why, reason("cannot decode the GIF"));
                    ok = false;
                }
                break;
            }
            if (px == reinterpret_cast<stbi_uc*>(&s))           // the trailer
                break;
            ++frames;
            if (first)
                changed[(count = 1) - 1] = { 0, 0, g->w, g->h };
            else if (g->line_size > 0)
                changed[count++] = { g->start_x / 4, g->start_y / g->line_size, (g->max_x - g->start_x) / 4,
                                     (g->max_y - g->start_y) / g->line_size };
            if (!onFrame(px, g->w, g->h, g->delay, changed, count))
                break;
            if (!keepPrevious)
                continue;
            unsaved.insert(unsaved.end(), changed, changed + count);
            if ((g->eflags & 0x1c) != 0x0c)
            {
                const std::size_t row = static_cast<std::size_t>(g->w) * 4u;
                if (saved.empty())
                    saved.assign(px, px + row * static_cast<std::size_t>(g->h));
                else
                    for (const GifRect& r : unsaved)
                        for (int y = r.y; y < r.y + r.h; ++y)
                        {
                            const std::size_t at = static_cast<std::size_t>(y) * row
                                                   + static_cast<std::size_t>(r.x) * 4u;
                            std::memcpy(saved.data() + at, px + at, static_cast<std::size_t>(r.w) * 4u);
                        }
                unsaved.clear();
            }
        }
        if (ok && frames == 0)
        {
            setWhy(why, "the GIF has no frames");
            ok = false;
        }
        STBI_FREE(g->out);
        STBI_FREE(g);
        return ok;
    }
}

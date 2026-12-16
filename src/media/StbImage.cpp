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

#include "Detail.h"

#include <cstring>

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
        return stbi_info_from_memory(bytes.data(), clampedLen(bytes), &w, &h, &comp) != 0 && w > 0 && h > 0;
    }

    bool stbDecode(std::span<const uint8_t> bytes, Bitmap& out, std::string* why)
    {
        out = Bitmap{};
        int w = 0, h = 0, comp = 0;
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

    bool stbGifFrames(std::span<const uint8_t> bytes, int maxFrames, const GifFrameFn& onFrame, std::string* why)
    {
        // stbi__load_gif_main's loop (stb_image.h), frame by frame, so that the caller keeps only what it wants: the
        // reference picture for "restore to previous" is the last frame that did not ask for it, as stb keeps it.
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
        int frames = 0, comp = 0;
        bool ok = true;
        while (frames < maxFrames)
        {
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
            if (!onFrame(px, g->w, g->h, g->delay))
                break;
            if ((g->eflags & 0x1c) != 0x0c)
                saved.assign(px, px + static_cast<std::size_t>(g->w) * static_cast<std::size_t>(g->h) * 4u);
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

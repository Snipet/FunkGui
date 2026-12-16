// funkgui::media registry handles (media/Picture.h, media/Svg.h SvgPicture).

#include <funkgui/canvas/Images.h>
#include <funkgui/media/Picture.h>
#include <funkgui/media/Svg.h>

#include "Detail.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace funkgui::media
{
    using detail::setWhy;

    uint32_t allocateId() noexcept
    {
        static std::atomic<uint32_t> next{ kFirstId };
        uint32_t id = kFirstId;
        for (int tries = 0; tries < 4096; ++tries)
        {
            uint32_t cur = next.load(std::memory_order_relaxed);
            uint32_t following = 0;
            do
            {
                if (cur < kFirstId || cur > kLastId)
                    cur = kFirstId;
                following = cur >= kLastId ? kFirstId : cur + 1u;
            } while (!next.compare_exchange_weak(cur, following, std::memory_order_relaxed));
            id = cur < kFirstId || cur > kLastId ? kFirstId : cur;
            if (!images::has(id))                // only after a wrap of 2^31 ids can one still be held
                break;
        }
        return id;
    }

    namespace
    {
        // Registers b (fitted to the registry's side) under a new id; 0 with *why when it cannot.
        uint32_t registerBitmap(const Bitmap& b, int& w, int& h, std::string* why)
        {
            if (b.empty())
            {
                setWhy(why, "no pixels");
                return 0;
            }
            const Bitmap* use = &b;
            Bitmap fit;
            if (b.w > images::kMaxSide || b.h > images::kMaxSide)
            {
                fit = fitted(b, images::kMaxSide);
                use = &fit;
            }
            const uint32_t id = allocateId();
            if (!images::set(id, use->w, use->h, use->rgba.data()))
            {
                setWhy(why, "the registry refused the picture");
                return 0;
            }
            w = use->w;
            h = use->h;
            return id;
        }
    }

    // ---- Picture ----------------------------------------------------------------------------------------------------
    Picture::~Picture() { reset(); }

    Picture::Picture(Picture&& o) noexcept
        : id_(std::exchange(o.id_, 0u)), w_(std::exchange(o.w_, 0)), h_(std::exchange(o.h_, 0))
    {
    }

    Picture& Picture::operator=(Picture&& o) noexcept
    {
        if (this != &o)
        {
            reset();
            id_ = std::exchange(o.id_, 0u);
            w_ = std::exchange(o.w_, 0);
            h_ = std::exchange(o.h_, 0);
        }
        return *this;
    }

    void Picture::reset() noexcept
    {
        if (id_ != 0)
            images::remove(id_);
        id_ = 0;
        w_ = h_ = 0;
    }

    Picture Picture::fromBitmap(const Bitmap& bitmap, std::string* why)
    {
        Picture p;
        p.id_ = registerBitmap(bitmap, p.w_, p.h_, why);
        return p;
    }

    Picture Picture::fromMemory(std::span<const uint8_t> bytes, std::string* why)
    {
        Bitmap b;
        if (!decode(bytes, b, why))
            return {};
        return fromBitmap(b, why);
    }

    Picture Picture::fromFile(const char* utf8Path, std::string* why)
    {
        Bitmap b;
        if (!decodeFile(utf8Path, b, why))
            return {};
        return fromBitmap(b, why);
    }

    // ---- AnimatedPicture --------------------------------------------------------------------------------------------
    AnimatedPicture::~AnimatedPicture() { release(); }

    AnimatedPicture::AnimatedPicture(AnimatedPicture&& o) noexcept
        : ids_(std::move(o.ids_)), delays_(std::move(o.delays_)), totalMs_(o.totalMs_), elapsedMs_(o.elapsedMs_),
          frame_(o.frame_), loops_(o.loops_), plays_(o.plays_), w_(o.w_), h_(o.h_), playing_(o.playing_),
          finished_(o.finished_)
    {
        o.ids_.clear();
        o.delays_.clear();
        o.totalMs_ = 0;
        o.frame_ = 0;
    }

    AnimatedPicture& AnimatedPicture::operator=(AnimatedPicture&& o) noexcept
    {
        if (this != &o)
        {
            release();
            ids_ = std::move(o.ids_);
            delays_ = std::move(o.delays_);
            totalMs_ = o.totalMs_;
            elapsedMs_ = o.elapsedMs_;
            frame_ = o.frame_;
            loops_ = o.loops_;
            plays_ = o.plays_;
            w_ = o.w_;
            h_ = o.h_;
            playing_ = o.playing_;
            finished_ = o.finished_;
            o.ids_.clear();
            o.delays_.clear();
            o.totalMs_ = 0;
            o.frame_ = 0;
        }
        return *this;
    }

    void AnimatedPicture::release() noexcept
    {
        for (const uint32_t id : ids_)
            images::remove(id);
        ids_.clear();
        delays_.clear();
        totalMs_ = 0;
        frame_ = 0;
    }

    AnimatedPicture AnimatedPicture::fromAnimation(const Animation& a, std::string* why)
    {
        AnimatedPicture p;
        if (a.frames.empty())
        {
            setWhy(why, "no frames");
            return p;
        }
        for (std::size_t i = 0; i < a.frames.size(); ++i)
        {
            int w = 0, h = 0;
            const uint32_t id = registerBitmap(a.frames[i], w, h, why);
            if (id == 0 || (i > 0 && (w != p.w_ || h != p.h_)))
            {
                if (id != 0)
                {
                    images::remove(id);
                    setWhy(why, "the frames differ in size");
                }
                return AnimatedPicture{};                // p's destructor removes the frames so far
            }
            p.w_ = w;
            p.h_ = h;
            p.ids_.push_back(id);
            const int d = i < a.delaysMs.size() ? a.delaysMs[i] : 0;
            p.delays_.push_back(a.frames.size() > 1 && d <= 10 ? 100 : std::max(0, d));
            p.totalMs_ += p.delays_.back();
        }
        p.loops_ = std::max(0, a.loops);
        return p;
    }

    AnimatedPicture AnimatedPicture::fromMemory(std::span<const uint8_t> bytes, std::string* why, int64_t maxTexels)
    {
        Animation a;
        if (!decodeAnimation(bytes, a, why, maxTexels))
            return {};
        return fromAnimation(a, why);
    }

    AnimatedPicture AnimatedPicture::fromFile(const char* utf8Path, std::string* why)
    {
        std::vector<uint8_t> bytes;
        if (!readFile(utf8Path, bytes, why))
            return {};
        return fromMemory(bytes, why);
    }

    uint32_t AnimatedPicture::id() const noexcept
    {
        return ids_.empty() ? 0u : ids_[static_cast<std::size_t>(frame_)];
    }

    int AnimatedPicture::delayMs(int frame) const noexcept
    {
        return frame >= 0 && frame < frameCount() ? delays_[static_cast<std::size_t>(frame)] : 0;
    }

    float AnimatedPicture::duration() const noexcept
    {
        return static_cast<float>(static_cast<double>(totalMs_) / 1000.0);
    }

    void AnimatedPicture::restart() noexcept
    {
        frame_ = 0;
        elapsedMs_ = 0.0;
        plays_ = 0;
        finished_ = false;
    }

    bool AnimatedPicture::advance(float dt) noexcept
    {
        if (!std::isfinite(dt) || !(dt > 0.0f) || !playing_ || finished_ || ids_.size() < 2 || totalMs_ <= 0)
            return false;
        const int before = frame_;
        const int n = frameCount();
        const int last = n - 1;
        double e = elapsedMs_ + static_cast<double>(dt) * 1000.0;
        const auto finish = [&]() {
            plays_ = loops_;
            finished_ = true;
            frame_ = last;
            elapsedMs_ = static_cast<double>(delays_[static_cast<std::size_t>(last)]);
        };
        // Whole plays in one step: e measured from the current frame's start covers the rest of this play first.
        double toEnd = 0.0;
        for (int i = frame_; i < n; ++i)
            toEnd += delays_[static_cast<std::size_t>(i)];
        if (e >= toEnd + static_cast<double>(totalMs_))
        {
            const double whole = std::floor((e - toEnd) / static_cast<double>(totalMs_));
            const double after = static_cast<double>(plays_) + 1.0 + whole;   // plays done at the end of them
            if (loops_ != 0 && after >= static_cast<double>(loops_))
            {
                finish();
                return frame_ != before;
            }
            plays_ = static_cast<int>(std::min(after, 2.0e9)) - 1;
            e -= whole * static_cast<double>(totalMs_);
        }
        for (int guard = 0; guard < 2 * n + 2; ++guard)
        {
            const double d = static_cast<double>(delays_[static_cast<std::size_t>(frame_)]);
            if (e < d)
                break;
            e -= d;
            if (frame_ == last)
            {
                ++plays_;
                if (loops_ != 0 && plays_ >= loops_)
                {
                    finish();
                    return frame_ != before;
                }
                frame_ = 0;
            }
            else
                ++frame_;
        }
        elapsedMs_ = e;
        return frame_ != before;
    }

    // ---- SvgPicture -------------------------------------------------------------------------------------------------
    SvgPicture::SvgPicture(SvgDocument doc) : doc_(std::move(doc)) {}

    SvgPicture::~SvgPicture() { release(); }

    SvgPicture::SvgPicture(SvgPicture&& o) noexcept
        : doc_(std::move(o.doc_)), id_(std::exchange(o.id_, 0u)), pw_(std::exchange(o.pw_, 0)),
          ph_(std::exchange(o.ph_, 0)), rasters_(o.rasters_), hasTint_(o.hasTint_), tint_(o.tint_), mode_(o.mode_),
          variants_(std::move(o.variants_)), clock_(o.clock_), pass_(o.pass_)
    {
        o.variants_.clear();
    }

    SvgPicture& SvgPicture::operator=(SvgPicture&& o) noexcept
    {
        if (this != &o)
        {
            release();
            doc_ = std::move(o.doc_);
            id_ = std::exchange(o.id_, 0u);
            pw_ = std::exchange(o.pw_, 0);
            ph_ = std::exchange(o.ph_, 0);
            rasters_ = o.rasters_;
            hasTint_ = o.hasTint_;
            tint_ = o.tint_;
            mode_ = o.mode_;
            variants_ = std::move(o.variants_);
            o.variants_.clear();
            clock_ = o.clock_;
            pass_ = o.pass_;
        }
        return *this;
    }

    void SvgPicture::release() noexcept
    {
        if (id_ != 0)
            images::remove(id_);
        id_ = 0;
        pw_ = ph_ = 0;
        for (const Variant& v : variants_)
            images::remove(v.id);
        variants_.clear();
    }

    SvgPicture SvgPicture::fromFile(const char* utf8Path, std::string* why)
    {
        return SvgPicture(SvgDocument::fromFile(utf8Path, why));
    }

    SvgPicture SvgPicture::parse(std::string_view text, std::string* why)
    {
        return SvgPicture(SvgDocument::parse(text, why));
    }

    void SvgPicture::setTint(const Col* tint, Tint mode)
    {
        const bool has = tint != nullptr;
        const bool sameColour = !has || (tint->r == tint_.r && tint->g == tint_.g && tint->b == tint_.b
                                         && tint->a == tint_.a);
        const bool same = has == hasTint_ && mode == mode_ && sameColour;
        if (same)
            return;
        hasTint_ = has;
        tint_ = has ? *tint : Col{};
        mode_ = mode;
        pw_ = ph_ = 0;                                   // the next idFor() rasterises again (same id)
    }

    int SvgPicture::quantisedSide(float L) noexcept
    {
        if (!(L > 0.0f) || !std::isfinite(L))
            return 0;
        if (L >= static_cast<float>(images::kMaxSide))
            return images::kMaxSide;
        const double need = static_cast<double>(L) * (1.0 - 1e-6);      // float noise never climbs a rung
        int k = static_cast<int>(std::ceil(4.0 * std::log2(need)));
        while (std::exp2((k - 1) / 4.0) >= need)
            --k;
        while (std::exp2(k / 4.0) < need)
            ++k;
        if (std::ceil(std::exp2((k - 1) / 4.0) - 1e-9) >= need)        // the rung below, rounded up, is enough
            --k;
        const int side = static_cast<int>(std::ceil(std::exp2(k / 4.0) - 1e-9));
        return std::clamp(side, 1, images::kMaxSide);
    }

    namespace
    {
        // The raster size idFor() makes for a box (Svg.h's ladder rule); false when the ladder answers nothing.
        bool rasterSize(const SvgDocument& doc, float logicalW, float logicalH, float dpi, int& pw, int& ph)
        {
            const double W = doc.width(), H = doc.height();
            const double s = std::min(static_cast<double>(logicalW) * dpi / W, static_cast<double>(logicalH) * dpi / H);
            const int Lq = SvgPicture::quantisedSide(static_cast<float>(std::max(W, H) * s));
            if (Lq < 1)
                return false;
            pw = Lq;
            ph = Lq;
            if (W >= H)
                ph = std::clamp(static_cast<int>(std::lround(Lq * H / W)), 1, images::kMaxSide);
            else
                pw = std::clamp(static_cast<int>(std::lround(Lq * W / H)), 1, images::kMaxSide);
            return true;
        }

        bool sameCol(const Col& a, const Col& b) noexcept { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

        // FIX-UI-D: SvgPicture::pinVariant's table, (id, pins); never destroyed (a View may unpin at exit).
        std::vector<std::pair<uint32_t, uint32_t>>& variantPins()
        {
            static auto* t = new std::vector<std::pair<uint32_t, uint32_t>>();
            return *t;
        }

        bool pinned(uint32_t id) noexcept
        {
            for (const auto& p : variantPins())
                if (p.first == id)
                    return true;
            return false;
        }
    }

    void SvgPicture::pinVariant(uint32_t id)
    {
        if (id == 0)
            return;
        auto& t = variantPins();
        for (auto& p : t)
            if (p.first == id)
            {
                ++p.second;
                return;
            }
        t.push_back({ id, 1u });
    }

    void SvgPicture::unpinVariant(uint32_t id) noexcept
    {
        auto& t = variantPins();
        for (size_t i = 0; i < t.size(); ++i)
            if (t[i].first == id)
            {
                if (--t[i].second == 0)
                {
                    t[i] = t.back();
                    t.pop_back();
                }
                return;
            }
    }

    uint32_t SvgPicture::idFor(float logicalW, float logicalH, float dpi, const Col* tint, Tint mode)
    {
        if (!doc_ || !std::isfinite(logicalW) || !std::isfinite(logicalH) || !std::isfinite(dpi) || !(logicalW > 0.0f)
            || !(logicalH > 0.0f) || !(dpi > 0.0f))
            return 0;
        int pw = 0, ph = 0;
        if (!rasterSize(doc_, logicalW, logicalH, dpi, pw, ph))
            return 0;
        const bool has = tint != nullptr;
        ++clock_;
        for (Variant& v : variants_)
            if (v.pw == pw && v.ph == ph && v.hasTint == has && (!has || (v.mode == mode && sameCol(v.tint, *tint))))
            {
                v.used = clock_;
                v.pass = pass_;
                return v.id;
            }
        // trim to make room: the least recently used variants not pinned by this pass nor by a consumer (FIX-UI-D)
        while (variants_.size() >= static_cast<size_t>(kMaxVariants))
        {
            size_t victim = variants_.size();
            for (size_t i = 0; i < variants_.size(); ++i)
                if (variants_[i].pass != pass_ && (victim == variants_.size() || variants_[i].used < variants_[victim].used)
                    && !pinned(variants_[i].id))
                    victim = i;
            if (victim == variants_.size())
                break;                                   // all pinned: grow past the bound for now
            images::remove(variants_[victim].id);
            variants_.erase(variants_.begin() + static_cast<std::ptrdiff_t>(victim));
        }
        Bitmap b;
        if (!doc_.rasterise(pw, ph, b, tint, mode))
            return 0;
        const uint32_t id = allocateId();
        if (!images::set(id, b.w, b.h, b.rgba.data()))
            return 0;
        Variant v;
        v.id = id;
        v.pw = pw;
        v.ph = ph;
        v.hasTint = has;
        v.tint = has ? *tint : Col{};
        v.mode = mode;
        v.used = clock_;
        v.pass = pass_;
        variants_.push_back(v);
        ++rasters_;
        return id;
    }

    uint32_t SvgPicture::idFor(float logicalW, float logicalH, float dpi)
    {
        if (!doc_ || !std::isfinite(logicalW) || !std::isfinite(logicalH) || !std::isfinite(dpi) || !(logicalW > 0.0f)
            || !(logicalH > 0.0f) || !(dpi > 0.0f))
            return 0;
        int pw = 0, ph = 0;
        if (!rasterSize(doc_, logicalW, logicalH, dpi, pw, ph))
            return id_;
        if (id_ != 0 && pw == pw_ && ph == ph_)
            return id_;
        Bitmap b;
        if (!doc_.rasterise(pw, ph, b, hasTint_ ? &tint_ : nullptr, mode_))
            return id_;
        const uint32_t id = id_ != 0 ? id_ : allocateId();
        if (!images::set(id, b.w, b.h, b.rgba.data()))
            return id_;
        id_ = id;
        pw_ = pw;
        ph_ = ph;
        ++rasters_;
        return id_;
    }
}

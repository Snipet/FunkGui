// images: pictures from files. A JPEG photograph cropped, letterboxed and stretched into boxes, with rounded corners
// and at half opacity; a PNG with transparency; an animated GIF playing; SVG icons drawn sharp at several sizes and
// tinted; a file dropped onto the window shown; and what a file that cannot be read says.
//
// What to look at:
// - funkgui::media::Picture::fromFile(path, &why) (media/Picture.h): decodes a PNG, JPEG, GIF, BMP or SVG file and
//   registers it; picture.id() is what Canvas::image draws. An empty Picture (false) has the reason in `why`.
// - Canvas::image(id, dst, radius, opacity, uv): the picture stretched over dst; uv is the part of the picture drawn
//   (0..1), which is how a picture is cropped to cover a box of another shape (coverUv below, CSS's object-fit).
// - media::AnimatedPicture: every frame of a GIF registered once; advance(dt) from tick() moves it on.
// - media::SvgPicture: an SVG parsed once and rasterised at the size it is drawn at (idFor(w, h, dpi)), in tick(),
//   never in draw(), at HostServices::dpi(): the dpi the coming frame draws at (a zoom step or another display changes
//   it, and the Panel is ticked before that frame). setTint() colours its `currentColor`. One SvgPicture holds one
//   raster, so each size drawn at once has its own.
// - Panel::filesInterest and filesDropped: a file dropped onto the window.
// Decoding happens outside draw(): in the constructor and when a file is dropped.

#include <funkgui/canvas/Canvas.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Theme.h>
#include <funkgui/core/TypeScale.h>
#include <funkgui/media/Media.h>
#include <funkgui/panel/HostServices.h>
#include <funkgui/panel/Panel.h>
#include <funkgui/text/FontService.h>
#include <funkgui/text/TextFit.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

class ImagesPanel final : public funkgui::Panel
{
public:
    // `assets`: the folder holding photo.jpg, badge.png, spinner.gif and the icons (examples/images/assets).
    explicit ImagesPanel(const std::filesystem::path& assets)
    {
        namespace media = funkgui::media;
        photo_ = media::Picture::fromFile(path(assets, "photo.jpg").c_str(), &photoWhy_);
        badge_ = media::Picture::fromFile(path(assets, "badge.png").c_str(), &badgeWhy_);
        spinner_ = media::AnimatedPicture::fromFile(path(assets, "spinner.gif").c_str(), &spinnerWhy_);

        // The house at each size it is drawn at (one SvgPicture per raster), and each icon once more, tinted.
        const char* names[3] = { "house.svg", "star.svg", "heart.svg" };
        for (int i = 0; i < 3; ++i)
        {
            std::vector<uint8_t> bytes;                              // the file's text, parsed once per raster
            std::string why;
            media::readFile(path(assets, names[i]).c_str(), bytes, &why);
            const std::string text(bytes.begin(), bytes.end());
            if (i == 0)
                for (media::SvgPicture& house : houses_)
                    house = media::SvgPicture::parse(text);
            tinted_[i] = media::SvgPicture::parse(text, &why);
            if (!tinted_[i])
                iconWhy_ = std::string(names[i]) + ": " + shortened(why, assets);
        }

        // Two files that cannot be shown, and why.
        std::string why;
        media::Picture::fromFile(path(assets, "missing.png").c_str(), &why);
        failures_.push_back("MISSING.PNG: " + shortened(why, assets));
        media::Picture::fromFile(path(assets, "corrupt.png").c_str(), &why);
        failures_.push_back("CORRUPT.PNG: " + shortened(why, assets));
    }

    void attach(funkgui::HostServices& host) override
    {
        host_ = &host;
        rasteriseIcons();
    }
    int  width() const override { return 776; }
    int  height() const override { return 604; }

    void tick(float dt) override
    {
        spinner_.advance(dt);                                       // the GIF's clock is the Panel's
        rasteriseIcons();
    }
    bool wantsFullRate() const override { return spinner_.frameCount() > 1; }

    void draw(funkgui::Canvas& c, const funkgui::Theme& th) override
    {
        namespace type = funkgui::type;
        c.text("IMAGES", 16.0f, 18.0f, type::kWordmark, th.ink100);
        c.text("PNG, JPEG, GIF AND SVG FILES, DECODED BY FUNKGUI::MEDIA", 104.0f, 20.0f, type::kCaption, th.ink52);

        // ---- A photograph, three ways into a square, then rounded and translucent ----------------------------------
        heading(c, th, 16.0f, 52.0f, "PHOTO.JPG (320 X 200) IN 112 X 112 BOXES");
        const float top = 72.0f, s = 112.0f;
        if (photo_)
        {
            const float pw = static_cast<float>(photo_.width()), ph = static_cast<float>(photo_.height());
            const funkgui::Rect cover{ 16.0f, top, s, s }, contain{ 144.0f, top, s, s }, stretch{ 272.0f, top, s, s };
            c.image(photo_.id(), cover, 0.0f, 1.0f, coverUv(pw, ph, cover));
            frame(c, th, contain);
            c.image(photo_.id(), containRect(pw, ph, contain));
            c.image(photo_.id(), stretch);
            label(c, th, cover, "COVER (UV CROP)");
            label(c, th, contain, "CONTAIN");
            label(c, th, stretch, "STRETCH");

            const funkgui::Rect round{ 400.0f, top, s, s }, faded{ 528.0f, top, s, s };
            c.image(photo_.id(), round, 24.0f, 1.0f, coverUv(pw, ph, round));
            checker(c, th, faded);
            c.image(photo_.id(), faded, 8.0f, 0.5f, coverUv(pw, ph, faded));
            label(c, th, round, "RADIUS 24");
            label(c, th, faded, "OPACITY 0.5");
        }
        else
            failure(c, th, 16.0f, top, photoWhy_);
        const funkgui::Rect badgeBox{ 656.0f, top, s, s };
        checker(c, th, badgeBox);
        if (badge_)
            c.image(badge_.id(), containRect(96.0f, 96.0f, badgeBox.reduced(8.0f)));
        else
            fitted(c, th, badgeWhy_, badgeBox.x, badgeBox.y, badgeBox.w, th.accent);
        label(c, th, badgeBox, "BADGE.PNG, ALPHA");

        // ---- An animated GIF -----------------------------------------------------------------------------------
        heading(c, th, 16.0f, 236.0f, "SPINNER.GIF, PLAYED BY TICK(DT)");
        if (spinner_)
        {
            c.image(spinner_.id(), { 16.0f, 260.0f, 48.0f, 48.0f }, 6.0f);
            c.image(spinner_.id(), { 80.0f, 260.0f, 96.0f, 96.0f }, 12.0f);
            char line[64];
            std::snprintf(line, sizeof line, "FRAME %d OF %d", spinner_.frame() + 1, spinner_.frameCount());
            c.text(line, 192.0f, 264.0f, type::kLabel, th.ink70);
            std::snprintf(line, sizeof line, "%d MS A PLAY, LOOPS %s", static_cast<int>(spinner_.duration() * 1000.0f),
                          spinner_.loops() == 0 ? "FOREVER" : "ONCE");
            c.text(line, 192.0f, 282.0f, type::kMicro, th.ink52);
        }
        else
            failure(c, th, 16.0f, 260.0f, spinnerWhy_);

        // ---- SVG icons: sharp at every size, tinted ------------------------------------------------------------
        heading(c, th, 400.0f, 236.0f, "SVG ICONS: ONE FILE, EVERY SIZE SHARP");
        float x = 400.0f;
        for (int i = 0; i < kSizes; ++i)                             // the house at five sizes, on one baseline
        {
            const float px = kIconPx[i];
            const funkgui::Rect box{ x, 324.0f - px, px, px };
            if (houses_[i].id() != 0)
                c.image(houses_[i].id(), houses_[i].fit(box));
            char size[8];
            std::snprintf(size, sizeof size, "%d", static_cast<int>(px));
            c.text(size, x + px * 0.5f, 332.0f, type::kMicro, th.ink32, funkgui::Align::centre);
            x += px + 18.0f;
        }
        for (int i = 0; i < 3; ++i)                                  // three icons, tinted
        {
            const funkgui::Rect box{ 664.0f + static_cast<float>(i) * 36.0f, 300.0f, 24.0f, 24.0f };
            if (tinted_[i].id() != 0)
                c.image(tinted_[i].id(), tinted_[i].fit(box));
        }
        c.text("TINTED", 712.0f, 332.0f, type::kMicro, th.ink32, funkgui::Align::centre);
        if (!iconWhy_.empty())
            failure(c, th, 400.0f, 350.0f, iconWhy_);

        // ---- A dropped file ------------------------------------------------------------------------------------
        heading(c, th, 16.0f, 384.0f, "DROP A PICTURE FILE ONTO THE WINDOW");
        const funkgui::Rect zone = dropZone();
        c.rrect(zone.x, zone.y, zone.w, zone.h, 10.0f, dragging_ ? th.accentDim : funkgui::Col{ 0, 0, 0, 0 }, 1.5f,
                dragging_ ? th.accent : th.ink32);
        if (dropped_)
        {
            const funkgui::Rect inner = zone.reduced(12.0f);
            c.image(dropped_.id(), containRect(static_cast<float>(dropped_.width()),
                                               static_cast<float>(dropped_.height()), inner), 4.0f);
        }
        else
            c.text(droppedWhy_.empty() ? "PNG, JPEG, GIF, BMP OR SVG" : "", zone.centreX(),
                   c.capCentreTop(zone.centreY(), type::kLabel), type::kLabel, th.ink32, funkgui::Align::centre);
        if (!droppedName_.empty())
            fitted(c, th, droppedName_, zone.x, zone.bottom() + 8.0f, zone.w, th.ink70);
        if (!droppedWhy_.empty())
            fitted(c, th, droppedWhy_, zone.x, zone.bottom() + 24.0f, zone.w, th.accent);

        // ---- Files that cannot be read: the reason, in words ---------------------------------------------------
        heading(c, th, 400.0f, 384.0f, "WHEN A FILE CANNOT BE READ");
        float y = 408.0f;
        for (const std::string& f : failures_)
        {
            fitted(c, th, f, 400.0f, y, 360.0f, th.ink70);
            y += 20.0f;
        }
    }

    // ---- Dropped files -----------------------------------------------------------------------------------------
    bool filesInterest(const std::vector<std::string>& files) const override { return files.size() == 1; }
    void filesDragEnter(const std::vector<std::string>&, float, float) override { dragging_ = true; }
    void filesDragExit() override { dragging_ = false; }
    void filesDropped(const std::vector<std::string>& files) override
    {
        dragging_ = false;
        droppedWhy_.clear();
        dropped_ = funkgui::media::Picture::fromFile(files.front().c_str(), &droppedWhy_);
        const std::filesystem::path file(files.front());
        droppedWhy_ = shortened(droppedWhy_, file.parent_path());
        droppedName_ = file.filename().string();
        if (dropped_)
            droppedName_ += "  (" + std::to_string(dropped_.width()) + " x " + std::to_string(dropped_.height()) + ")";
    }

    void accessibility(std::vector<funkgui::A11yItem>&) const override {}
    uint32_t a11yRevision() const override { return 0; }
    void a11yAction(uint32_t, funkgui::A11yAction, double) override {}
    void closeGestures() override {}

private:
    static constexpr int   kSizes = 5;
    static constexpr float kIconPx[kSizes] = { 16.0f, 24.0f, 32.0f, 48.0f, 64.0f };

    static std::string path(const std::filesystem::path& dir, const char* name) { return (dir / name).string(); }

    // A reason without the folder in it: "cannot open /long/path/missing.png" -> "cannot open missing.png".
    static std::string shortened(std::string why, const std::filesystem::path& dir)
    {
        const std::string folder = (dir / "").string();
        for (std::size_t at = why.find(folder); at != std::string::npos; at = why.find(folder))
            why.erase(at, folder.size());
        return why;
    }

    // CSS's object-fit: cover. The part of a pw x ph picture that fills `box` at the picture's own aspect, centred.
    static funkgui::Rect coverUv(float pw, float ph, const funkgui::Rect& box)
    {
        const float picture = pw / ph, boxAspect = box.w / box.h;
        if (picture > boxAspect)                                  // wider than the box: crop the sides
        {
            const float u = boxAspect / picture;
            return { (1.0f - u) * 0.5f, 0.0f, u, 1.0f };
        }
        const float v = picture / boxAspect;                      // taller: crop the top and bottom
        return { 0.0f, (1.0f - v) * 0.5f, 1.0f, v };
    }

    // CSS's object-fit: contain. The largest rectangle of the picture's aspect inside `box`, centred.
    static funkgui::Rect containRect(float pw, float ph, const funkgui::Rect& box)
    {
        const float k = std::min(box.w / pw, box.h / ph);
        return { box.centreX() - pw * k * 0.5f, box.centreY() - ph * k * 0.5f, pw * k, ph * k };
    }

    // The icons are rasterised here, at the dpi the next frame draws at (HostServices::dpi(), which a host answers
    // from attach() on): only a size or a dpi not yet rasterised costs work.
    void rasteriseIcons()
    {
        const float dpi = host_ != nullptr ? host_->dpi() : 1.0f;
        const int theme = host_ != nullptr ? host_->themeIndex() : 0;
        if (theme != tintTheme_)                                  // the tint follows the theme's ink
        {
            const funkgui::Theme th = funkgui::Theme::byIndex(theme);
            const funkgui::Col tints[3] = { th.accent, th.signal, th.ink70 };
            for (funkgui::media::SvgPicture& house : houses_)
                house.setTint(&th.ink100);
            for (int i = 0; i < 3; ++i)
                tinted_[i].setTint(&tints[i]);
            tintTheme_ = theme;
        }
        for (int i = 0; i < kSizes; ++i)
            houses_[i].idFor(kIconPx[i], kIconPx[i], dpi);
        for (funkgui::media::SvgPicture& icon : tinted_)
            icon.idFor(24.0f, 24.0f, dpi);
    }

    funkgui::Rect dropZone() const { return { 16.0f, 408.0f, 368.0f, 140.0f }; }

    static void heading(funkgui::Canvas& c, const funkgui::Theme& th, float x, float y, const char* s)
    {
        c.text(s, x, y, funkgui::type::kCaption, th.ink52);
    }
    static void label(funkgui::Canvas& c, const funkgui::Theme& th, const funkgui::Rect& r, const char* s)
    {
        c.text(s, r.centreX(), r.bottom() + 8.0f, funkgui::type::kMicro, th.ink32, funkgui::Align::centre);
    }
    static void frame(funkgui::Canvas& c, const funkgui::Theme& th, const funkgui::Rect& r)
    {
        c.rrect(r.x, r.y, r.w, r.h, 0.0f, funkgui::Col{ 0, 0, 0, 0 }, 1.0f, th.ink16);
    }
    static void failure(funkgui::Canvas& c, const funkgui::Theme& th, float x, float y, const std::string& why)
    {
        fitted(c, th, why, x, y, 360.0f, th.accent);
    }
    static void fitted(funkgui::Canvas& c, const funkgui::Theme& th, const std::string& s, float x, float y,
                       float w, funkgui::Col ink)
    {
        static_cast<void>(th);
        char out[160];
        funkgui::text::fitEllipsis(funkgui::FontService::get().atlas(), s.c_str(), funkgui::type::kLabel, w, out,
                                   sizeof out);
        c.text(out, x, y, funkgui::type::kLabel, ink);
    }
    static void checker(funkgui::Canvas& c, const funkgui::Theme& th, const funkgui::Rect& r)
    {
        constexpr float k = 14.0f;
        for (int y = 0; static_cast<float>(y) * k < r.h; ++y)
            for (int x = 0; static_cast<float>(x) * k < r.w; ++x)
                c.rrect(r.x + static_cast<float>(x) * k, r.y + static_cast<float>(y) * k,
                        std::min(k, r.w - static_cast<float>(x) * k), std::min(k, r.h - static_cast<float>(y) * k),
                        0.0f, (x + y) % 2 ? th.ink16 : th.ground);
    }

    funkgui::HostServices* host_ = nullptr;
    funkgui::media::Picture photo_, badge_, dropped_;
    funkgui::media::AnimatedPicture spinner_;
    std::array<funkgui::media::SvgPicture, kSizes> houses_;
    std::array<funkgui::media::SvgPicture, 3> tinted_;
    std::string photoWhy_, badgeWhy_, spinnerWhy_, iconWhy_, droppedName_, droppedWhy_;
    std::vector<std::string> failures_;
    int   tintTheme_ = -1;
    bool  dragging_ = false;
};

// ---- The application ------------------------------------------------------------------------------------------------
// (FunkGui's own smoke test, fg.examples, compiles this file with FUNKGUI_EXAMPLES_NO_MAIN to run the Panel headless.)
#ifndef FUNKGUI_EXAMPLES_NO_MAIN
#include "../common/ExampleApp.h"   // examples::App: funkgui::desktop::App plus the examples' command line

int main(int argc, char** argv)
{
    examples::App app(argc, argv);                                   // in your application: funkgui::desktop::App app;
    // The pictures are copied beside the executable by examples/CMakeLists.txt (App::basePath() finds that folder).
    ImagesPanel panel(examples::besideExecutable("assets/images"));
    if (app.open(panel, { .title = "FunkGui: images" }) == nullptr)
    {
        std::fprintf(stderr, "images: %s\n", app.lastError().c_str());
        return 1;
    }
    return app.run();
}
#endif

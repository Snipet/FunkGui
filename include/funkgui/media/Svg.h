#pragma once

// SVG documents (v0.29.0; media/Bitmap.h's rules apply: plain C++, every configuration, hostile input refused, never a
// crash). Parsed once by nanosvg (third_party/nanosvg), rasterised on demand at any pixel size, so an icon stays sharp
// at every scale and DPI. nanosvg's subset: shapes, paths, transforms, solid fills and strokes (joins, caps, dashes),
// linear and radial gradients, fill-opacity / stroke-opacity / opacity, viewBox with preserveAspectRatio, and a <style>
// block's simple class rules; no text, no filters, no masks or clip paths, no <use>, no images. The unsupported parts
// are left out, never an error. Two of nanosvg's departures from SVG: a gradient in objectBoundingBox units (the
// default) reads a bare number as user units, so write its x1/x2/y1/y2/cx/cy/r as percentages ("100%", not "1"); and
// FunkGui writes preserveAspectRatio="xMidYMid meet" (SVG's default) into a root <svg> that has none, which nanosvg
// would otherwise stretch to width x height.
//
// Thread rules: an SvgDocument may be parsed and rasterised on any thread; rasterise() of one document is serialised by
// a mutex of its own (it may be called from several threads, one at a time does the work). SvgPicture, which owns a
// registry id, is for the message (UI) thread, as Picture is (media/Picture.h).

#include <funkgui/core/Col.h>
#include <funkgui/core/Geometry.h>
#include <funkgui/media/Bitmap.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace funkgui::media
{
    // How rasterise()'s tint colour is applied.
    enum class Tint
    {
        currentColor,                                // only paints written as `currentColor` (fill, stroke, stop-color)
        everything                                   // every solid paint and gradient stop: a monochrome rendition
    };

    // The most rasterisation work parse() accepts: nanosvg's cost, estimated once at parse time for the largest raster
    // the document can be asked for (its longer side images::kMaxSide), in edge steps (one active edge stepped on one
    // of a row's 5 sub-scanlines; a row cleared, an edge inserted into the sorted active list, flattened and sorted are
    // counted in the same unit; src/media/NanoSvg.cpp has the formula). It bounds what grows faster than the text:
    // many canvas-high curves (each flattened into up to 1024 edges, all active on every row), a fan of crossing
    // edges, thousands of shapes (each walks every row: about 3000 at the budget), wide round-joined strokes. Just
    // under it, the worst families measured rasterise at 4096 px in 0.5 to 0.65 s of CPU on a 4-core Linux container
    // under load 12, and nanosvg holds at most about 64 MB of edges. Ordinary icons estimate far below it (a few
    // shapes: about 10^5..10^6).
    inline constexpr int64_t kMaxSvgWork = int64_t{ 1 } << 27;

    class SvgDocument
    {
    public:
        SvgDocument();                               // empty: false, 0 x 0
        ~SvgDocument();
        SvgDocument(SvgDocument&&) noexcept;
        SvgDocument& operator=(SvgDocument&&) noexcept;
        SvgDocument(const SvgDocument&) = delete;
        SvgDocument& operator=(const SvgDocument&) = delete;

        // Parses SVG text (UTF-8; a BOM is skipped). An empty document, with *why, when the text is over kMaxSvgBytes,
        // is not an SVG nanosvg can read, or has no usable size (width/height, else viewBox, else its shapes' bounds,
        // must give a finite size within 1e-4 .. 1e6 px on each side). Units are CSS px at 96 dpi.
        // Sanitised once here, so that rasterising never meets a non-finite or absurd number: a shape with a
        // non-finite point, bound or opacity is hidden, a non-finite or negative stroke width is 0, a gradient with a
        // non-finite (or larger than 1e12) transform is painted with its first stop's colour, a stop's non-finite
        // offset is 0, and a dash pattern that is non-finite, not positive or would cut the shape's outline into more
        // than 10000 dashes is dropped (a solid stroke), and a stroke wider than twice the diagonal of the box holding
        // the canvas and the shape (which already covers every pixel) is narrowed to that. A document whose
        // estimatedWork() exceeds kMaxSvgWork is refused (empty, with *why).
        static SvgDocument parse(std::string_view text, std::string* why = nullptr);
        static SvgDocument parse(std::span<const uint8_t> bytes, std::string* why = nullptr);
        static SvgDocument fromFile(const char* utf8Path, std::string* why = nullptr);   // readFile(), kMaxSvgBytes

        explicit operator bool() const noexcept { return impl_ != nullptr; }

        // The intrinsic size in CSS px: width/height (else the viewBox's size, else the shapes' bounds). The content
        // is already mapped into 0..width x 0..height by the viewBox and preserveAspectRatio, as nanosvg does it.
        float width() const noexcept;
        float height() const noexcept;
        bool  usesCurrentColor() const noexcept;     // whether the text names currentColor anywhere
        double estimatedWork() const noexcept;       // kMaxSvgWork's estimate for this document; 0 when empty

        // The contain rectangle (preserveAspectRatio="xMidYMid meet") of the document in `box`: the largest rectangle
        // of the document's aspect inside box, centred in it. An empty document or box gives box as it is.
        Rect fit(const Rect& box) const noexcept;

        // Rasterises into a wPx x hPx bitmap (each side 1 .. images::kMaxSide, else false): the document scaled by
        // s = min(wPx / width, hPx / height) and centred (xMidYMid meet; the rest is transparent), antialiased by
        // nanosvg (straight RGBA8 out). `tint`, when given, replaces the colour of the paints `mode` selects, keeping
        // each paint's own opacity and multiplying it by tint->a / 255. With no tint, currentColor is black (CSS's
        // initial `color`). Shapes that would land beyond +-1e6 px at this scale are left out.
        bool rasterise(int wPx, int hPx, Bitmap& out, const Col* tint = nullptr, Tint mode = Tint::currentColor,
                       std::string* why = nullptr) const;

        struct Impl;

    private:
        std::unique_ptr<Impl> impl_;
    };

    // An SvgDocument registered as pictures at the sizes it is drawn at (media/Picture.h's id range and rules; the
    // message thread). idFor() may rasterise, so call it where state changes (tick(), layout), never inside draw();
    // then draw with Canvas::image(svg.id(), svg.fit(box)).
    class SvgPicture
    {
    public:
        SvgPicture() = default;
        explicit SvgPicture(SvgDocument doc);
        ~SvgPicture();                               // removes its picture from the registry
        SvgPicture(SvgPicture&&) noexcept;
        SvgPicture& operator=(SvgPicture&&) noexcept;
        SvgPicture(const SvgPicture&) = delete;
        SvgPicture& operator=(const SvgPicture&) = delete;

        static SvgPicture fromFile(const char* utf8Path, std::string* why = nullptr);
        static SvgPicture parse(std::string_view text, std::string* why = nullptr);

        explicit operator bool() const noexcept { return static_cast<bool>(doc_); }
        const SvgDocument& document() const noexcept { return doc_; }

        // The tint rasterise() applies (none by default). A change drops the current raster: the next idFor() makes a
        // new one.
        void setTint(const Col* tint, Tint mode = Tint::currentColor);

        // The registry id of a raster sharp for drawing the document contained in a logicalW x logicalH box at dpi
        // (physical px per logical px), registering one when needed; 0 for an empty document or a box with a side
        // that is not finite and > 0 (or dpi not > 0).
        // The rule: the box's contain rectangle in physical px has the longer side L = max(width, height) * s (s as
        // fit()); the raster's longer side is L rounded up to the quarter-octave ladder: Lq is the smallest
        // ceil(2^(k / 4)) >= L over integers k (1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 23, 27, 32, 39, 46, ...),
        // at most images::kMaxSide; its shorter side max(1, round(Lq * shorter / longer)). The id is kept, and nothing
        // is rasterised, while Lq is unchanged: a box resized within a step of about 19% (an animated resize) reuses
        // the raster, drawn at most 19% smaller than it was rasterised (the registry's mipmaps keep that smooth).
        // When Lq changes the same id is set again (one upload), so the id is stable for the SvgPicture's life.
        uint32_t idFor(float logicalW, float logicalH, float dpi);

        // Variants (v0.29.0, FIX-UI-B): one picture drawn at several sizes and tints at once (one SvgPicture in several
        // ui::svg() elements). Each (raster size on the ladder above, tint colour and mode, or no tint) is a variant
        // with a registry id of its own, rasterised once and kept: this call answers that variant's id (0 as idFor()
        // above), rasterising only when the variant is new. setTint() and id() are not involved (the single-raster API
        // above keeps its own id, unchanged). At most kMaxVariants are kept: a new one removes the least recently used
        // variant from the registry, except a variant used since the last beginPlacement(), which is pinned (the cache
        // then grows past the bound; a new variant asked for after the next beginPlacement() trims it back). A caller that rasterises for
        // a frame calls beginPlacement() once before asking for that frame's variants, so no id it will draw is
        // removed under it. rasterCount() counts these rasterisations too.
        static constexpr int kMaxVariants = 8;
        uint32_t idFor(float logicalW, float logicalH, float dpi, const Col* tint, Tint mode = Tint::currentColor);
        void     beginPlacement() noexcept { ++pass_; }
        // FIX-UI-D: pins held by a consumer across other consumers' placements. A consumer that keeps drawing a variant
        // (each ui::View pins the ids its svg elements show, for as long as they show them) pins its id here: a pinned
        // variant of any SvgPicture is never trimmed, so one picture shown by two Views (two windows) keeps both Views'
        // variants (the cache holds more than kMaxVariants while pins and the current pass need them). Counted (each
        // pin needs one unpin); an id no variant has is ignored. Process-wide, for the thread that calls idFor().
        static void pinVariant(uint32_t id);
        static void unpinVariant(uint32_t id) noexcept;
        int      variantCount() const noexcept { return static_cast<int>(variants_.size()); }

        uint32_t id() const noexcept { return id_; } // the last id idFor() registered; 0 before
        int  pixelWidth() const noexcept { return pw_; }     // the current raster's size; 0 before
        int  pixelHeight() const noexcept { return ph_; }
        int  rasterCount() const noexcept { return rasters_; }  // rasterisations so far (for tests)
        Rect fit(const Rect& box) const noexcept { return doc_.fit(box); }

        // The ladder step idFor() uses for a needed longer side L (physical px): Lq above; 0 when L is not > 0.
        static int quantisedSide(float L) noexcept;

    private:
        void release() noexcept;

        SvgDocument doc_;
        uint32_t id_ = 0;
        int  pw_ = 0, ph_ = 0, rasters_ = 0;
        bool hasTint_ = false;
        Col  tint_{};
        Tint mode_ = Tint::currentColor;

        struct Variant
        {
            uint32_t id = 0;
            int      pw = 0, ph = 0;
            bool     hasTint = false;
            Col      tint{};
            Tint     mode = Tint::currentColor;
            uint64_t used = 0, pass = 0;             // the clock at its last use; the pass it was last used in
        };
        std::vector<Variant> variants_;
        uint64_t clock_ = 0, pass_ = 1;
    };
}

#pragma once

// The CPU recorder (02 §3.3): every draw call appends Prims to a PrimList; nothing here touches a GPU. The HR
// primitives keep SdfCanvas.cpp's maths byte for byte, so BgfxSink's expansion of the list is bit-identical to what HR
// submitted for the same calls (the recorder-parity spike, G3). The canvas is a member of its host, never constructed
// per frame, so the list keeps its capacity (A §2.1). Text needs only atlas.baked() (C §3.1), no texture.
//
// Declared in G2 (v0.2.0, frozen at FZ1). Implemented by G3 (src/canvas/Canvas.cpp: the HR primitives, begin/end,
// tags, text) and G4 (src/canvas/CanvasShapes.cpp: area, areaStrip, polyline, disc, dotted, axis); both append through
// emit(), which stamps the current tag and live flag.

#include <funkgui/canvas/Axis.h>
#include <funkgui/canvas/Gradient.h>
#include <funkgui/canvas/Prim.h>
#include <funkgui/canvas/PrimList.h>
#include <funkgui/core/Col.h>
#include <funkgui/core/Flatten.h>                    // FSynth G1: the curves' default tolerances
#include <funkgui/core/Geometry.h>
#include <funkgui/text/FontAtlasSdf.h>
#include <funkgui/text/TextStyle.h>

#include <array>
#include <cstddef>

namespace funkgui
{
    class Canvas
    {
    public:
        explicit Canvas(const FontAtlasSdf& atlas);

        void begin(const FrameInfo&);                  // clears the list (capacity kept) and takes the frame's info
        const PrimList& end();                         // valid until the next begin()

        // HR primitives; maths byte-identical to SdfCanvas.cpp
        void  rrect (float x, float y, float w, float h, float radius, Col fill,
                     float borderW = 0, Col border = {}, float softness = 0);
        void  rrect4(float x, float y, float w, float h, float rTL, float rTR, float rBR, float rBL,
                     Col fill, float borderW = 0, Col border = {}, float softness = 0);
        void  hairlineH(float x, float y, float w, Col);   // 1 device px tall; floors y to a device px (HR)
        void  hairlineV(float x, float y, float h, Col);   // 1 device px wide; floors x
        void  segment(float x0, float y0, float x1, float y1, float width, Col, float softness = 0);
        float snapY(float y) const;                    // round to a device px
        float snapX(float x) const;
        void  text(const char* utf8, float x, float yTop, const TextStyle&, Col, Align = Align::left);
        float textWidth(const char* utf8, const TextStyle&) const;         // == text::width (text/TextFit.h)
        float capCentreTop(float centreY, const TextStyle&) const;
        float sharedBaselineTop(float otherTop, const TextStyle& other, const TextStyle& mine) const;
        // v0.29.0: a style whose font is not 0 (text/Fonts.h) is drawn in that face as a text run (canvas/PrimList.h
        // TextRun, src/canvas/CanvasText.cpp), never as text primitives: laid out as text::width measures it (kerning,
        // fallback faces), the baseline at yTop + text::metrics(style).ascent, each glyph placed at the pen as a bundled
        // glyph is (its cell's bearing * px / 48 from the pen on the baseline, a tabular digit centred in the widest
        // digit's slot), with the colour, weight, the feather aa = 1 / (dpi * 2 * kSpread * px / 48) and the frame's
        // textGamma of bundled text; aligned as bundled text is. The glyphs are cut to the clip in force (as popClip
        // cuts text primitives) and the run is recorded at this point in the order; a call none of whose glyphs is
        // drawn records nothing. Codepoints that no face has, of an unloaded face, whose outline was refused, or that
        // did not fit the full atlas count in missingGlyphs (with the first ones in PrimList::missingFirst), as for
        // font 0. textWidth, capCentreTop and sharedBaselineTop answer for the style's face (text::metrics); with
        // font 0 on both sides they are exactly what they were.

        // new primitives (02 §4)
        void area(float x0, float x1, float yTop0, float yTop1, float yBot0, float yBot1,
                  Col fill, float strokeW = 0, Col stroke = {}, AreaEdge edge = AreaEdge::top);
        void areaStrip(const float* xs, int n, const float* yTop, const float* yBot /*nullable*/, float yBase,
                       Col fill, float strokeW = 0, Col stroke = {}, AreaEdge edge = AreaEdge::top);
        void polyline(const float* xs, const float* ys, int n, float width, Col opaque);
        void disc(float cx, float cy, float r, Col fill, float ringW = 0, Col ring = {});
        void dotted(float x, float y, float w, float step, Col);             // 1-device-px dots
        void axis(Tag, const AxisMap* x, const AxisMap* y);                  // recorded for probes, not drawn

        // Stamped onto every primitive until changed.
        void setTag(Tag);
        Tag  tag() const;
        void setLive(bool);
        bool live() const;

        // Sets a tag and the live flag for a scope and restores the previous ones on exit.
        struct Scope
        {
            Scope(Canvas&, Tag, bool live);
            ~Scope();
            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;

            Canvas& c;
            Tag     t;                                 // the tag to restore
            bool    l;                                 // the live flag to restore
        };

        // ---- v0.9.0 addition: clipping (FCompressor's smooth-scrolling lists) ---------------------------------------
        // Every primitive recorded from pushClip() to its popClip() is cropped to the rectangle, intersected with the
        // clips around it. A primitive's quad is cut at the rectangle's edges and its local coordinates (a glyph's
        // atlas uvs) are interpolated to the new corners, so each sample inside draws as the uncropped primitive's did;
        // a primitive wholly outside is dropped, and one wholly inside is left bit for bit. It happens on the CPU, at
        // popClip(): the PrimList, the dump, the fingerprints, SoftRaster and BgfxSink see ordinary primitives, and no
        // shader or vertex changes. The cut is a hard edge: put it on a device px with snapX/snapY (whole logical px
        // are on one only at dpi 1 and 2, and a web host's dpi is physical height / logical height). An edge through
        // device pixel centres in y is filled one row further down by WebGlSink than by SoftRaster and the native
        // sinks (web/WebGlSink.h).
        // Clips nest kMaxClips deep; a push beyond that is ignored, and so is its pop. begin() drops the clips left
        // open and end() closes them. Axis records are never clipped.
        static constexpr int kMaxClips = 8;
        void pushClip(const Rect&);
        void popClip();
        int  clipDepth() const noexcept;               // pushes not yet popped (those beyond kMaxClips included)

        // pushClip for a scope, popClip on exit.
        struct ClipScope
        {
            ClipScope(Canvas&, const Rect&);
            ~ClipScope();
            ClipScope(const ClipScope&) = delete;
            ClipScope& operator=(const ClipScope&) = delete;

            Canvas& c;
        };

        float dpi() const;
        int   missingGlyphs() const;                   // this frame's codepoints not in the atlas

        // ---- FSynth G1 additions: curves as runs of capsule segments (src/canvas/CanvasCurves.cpp) ------------------
        // Flattened with geom:: (core/Flatten.h) at the frame's dpi() and recorded through polyline(), so there is no
        // new primitive kind, shader, dump field or SoftRaster branch, and BgfxSink and WebGlSink draw them as they
        // draw any segment. The colour must be opaque (premix() it over the ground): translucent capsules bead where
        // their ends overlap, as polyline() says. Angles are radians, 0 = +x, increasing clockwise on screen.
        // The last argument of arc and cubic, tolDevicePx, is the largest chord error in device px (how far a chord may
        // stray from its curve), turned into logical px by dpi(): rings default to geom::kArcDevicePx (0.1), cables to
        // geom::kFlattenDevicePx (0.6). A finer tolerance records more, shorter pieces, at most
        // geom::kMaxCurvePoints - 1 per call. A tolerance that is not > 0 (or is NaN) records nothing. arcDotted
        // records no chords and takes no tolerance.
        // On Linux, without JUCE and on a web host: the same source and the same primitives (platform-neutral).
        //
        // arc: geom::arcSegments(r, a0, a1, dpi(), tolDevicePx) capsules of `width` along the circle of radius r, from
        // a0 to a1. A radius or a width that is not > 0 records nothing; no sweep records one zero-length capsule, a
        // round dot.
        void arc(Point centre, float r, float a0, float a1, float width, Col opaque,
                 float tolDevicePx = geom::kArcDevicePx);
        // arcDotted: one round dot (a zero-length capsule of diameter dotW) every stepPx of arc length, from a0
        // towards a1: at the lengths k * stepPx for every k with k * stepPx < r * |a1 - a0| (the half-open arc, as
        // dotted()'s track), so a0 always carries a dot when the arc has any length and a1 never does. A radius, a
        // step or a dot width that is not > 0 records nothing; at most 4096 dots. Each dot's centre is placed on the
        // circle itself (sine and cosine in double), so the dots do not depend on dpi().
        void arcDotted(Point centre, float r, float a0, float a1, float stepPx, float dotW, Col opaque);
        // cubic: the Bezier p[0..3] as geom::flattenCubic's pieces at dpi() and tolDevicePx, capsules of `width`. A
        // null p or a width that is not > 0 records nothing.
        void cubic(const Point p[4], float width, Col opaque, float tolDevicePx = geom::kFlattenDevicePx);

        // ---- v0.19.0 addition: custom shaders (src/canvas/Canvas.cpp) -----------------------------------------------
        // Records a shader draw (canvas/PrimList.h ShaderDraw): the rectangle r (logical px) filled by the fragment
        // shader the host registered under `id` (gpu/ShaderLibrary.h), at this point in the order: what was recorded
        // before it draws under it, what is recorded after it over it. Kept with it: the clip in force (the open clips
        // intersected, or none), the current tag and live flag, and params[0..nParams) as u_params, the rest 0
        // (nParams is clamped to 0..ShaderDraw::kMaxParams; a null params gives none).
        // Records nothing when r is not finite or not > 0 wide and high, or when the clip in force leaves none of it.
        // The rectangle itself is never cut: v_uv runs 0..1 across all of r, and the clip becomes the GPU's scissor
        // when the frame is drawn. A clip popped later moves `at` to the primitives that clip kept, so the order holds.
        // Drawn by BgfxSink with the registered program; by SoftRaster as a placeholder; by WebGlSink not at all.
        // Plain C++: the same on Linux, without JUCE and on a web host.
        void shader(uint32_t id, const Rect& r, const float* params = nullptr, int nParams = 0);

        // ---- v0.20.0 addition: images (src/canvas/Canvas.cpp) -------------------------------------------------------
        // Records an image draw (canvas/PrimList.h ImageDraw): the picture registered under `id` (canvas/Images.h)
        // stretched over dst (logical px), sampling its sub-rectangle uv (0..1 of the picture: a caller crops to cover
        // a dst of another aspect with it), with corners rounded to `radius` logical px (antialiased as an rrect's are)
        // and its alpha multiplied by opacity; at this point in the order, as shader() is: what was recorded before it
        // draws under it, what is recorded after it over it. Kept with it: the clip in force (a scissor when drawn;
        // the quad is never cut), the current tag and live flag.
        // - Records nothing (and counts nothing) when dst is not finite or not > 0 wide and high, or when uv is empty
        //   once clamped to 0..1 (a uv with a coordinate that is not finite is taken as the whole picture).
        // - Otherwise an id the registry does not hold now records nothing and counts one in PrimList::missingImages,
        //   inside the clip or not (the draw statistics HeadlessHost::draw() returns; images.size() counts the image
        //   draws recorded), and a dst the clip in force leaves nothing of records nothing.
        // - A radius that is negative or not finite is 0 (one larger than half the shorter side makes a pill or a
        //   disc, as rrect()); an opacity is clamped to 0..1 (not finite: 0) and recorded even when 0, so a fading
        //   picture keeps its place in the layout.
        // Drawn by every sink: SoftRaster, BgfxSink and WebGlSink. Plain C++: the same on Linux, without JUCE and on a
        // web host.
        void image(uint32_t id, const Rect& dst, float radius = 0.0f, float opacity = 1.0f,
                   const Rect& uv = { 0.0f, 0.0f, 1.0f, 1.0f });

        // ---- v0.29.0 additions: gradients and shadows (src/canvas/CanvasPaint.cpp) ------------------------------------
        // gradient: records a gradient draw (canvas/PrimList.h GradientDraw, whose rule every sink draws by): the
        // rounded rectangle r (logical px) filled with g (canvas/Gradient.h, whose geometry is relative to r), its edge
        // antialiased as rrect()'s, its alpha multiplied by opacity, at this point in the order as image() is. Kept
        // with it: the clip in force (a scissor when drawn; the quad is never cut), the current tag and live flag.
        // - Records nothing when r is not finite or not > 0 wide and high, when g is none (Kind::none, a kind outside
        //   the enum, or no stop), or when the clip in force leaves nothing of r.
        // - g is sanitised as canvas/Gradient.h says (stops clamped and ascending, geometry finite) and recorded so.
        // - A radius that is negative or not finite is 0, and one larger than half the shorter side is that half (a
        //   pill, as rrect()); opacity is clamped to 0..1 (not finite: 0) and recorded even when 0.
        // Drawn by every sink: SoftRaster, BgfxSink and WebGlSink. Plain C++: the same everywhere.
        void gradient(const Rect& r, const Gradient& g, float radius = 0.0f, float opacity = 1.0f);
        void gradient(const Rect& r, const Gradient& g, float rTL, float rTR, float rBR, float rBL,
                      float opacity = 1.0f);

        // shadow: CSS's outer box-shadow of the box `box` with corner radius `radius` (or four radii, as rrect4):
        // offset (dx, dy), blur radius `blur` (CSS's: a Gaussian of standard deviation sigma = blur / 2) and spread
        // `spread` (grows the box on every side, shrinks it when negative; the radii grow by CSS's rule, so a sharp
        // corner stays sharp), in `colour`. One rrect primitive with softness (the main batch: no new kind, no shader,
        // no dump field), so it is drawn wherever an rrect is:
        // - the shadow's box = box grown by spread and moved by (dx, dy); its radii are CSS's spread radii, then at
        //   least kShadowCornerPerSigma * sigma (a Gaussian rounds a sharp corner), at most half the shorter side;
        // - softness = kShadowSoftPerSigma * sigma, the width at which the rrect's smoothstep edge is nearest to the
        //   Gaussian's (the largest difference over a straight edge is 0.02 of the colour's alpha);
        // - the colour's alpha times erf(hw / (sigma sqrt 2)) erf(hh / (sigma sqrt 2)) / (the rrect's own coverage at
        //   its centre), at most 1 (hw, hh: the shadow box's half sizes), so a box small against the blur is as faint
        //   at its middle as the Gaussian makes it.
        // Measured against a Gaussian blur of the same box at one sample a pixel (fg.canvas.shadow, nine boxes): the
        // largest difference is 0.1 of the colour's alpha (at a rounded corner), 0.06 for a sharp box, 0.02 along a
        // straight edge far from corners; the mean over the frame is below 0.01.
        // CSS paints the shadow only outside the box's border box; this primitive cannot cut a hole, so the shadow
        // also lies under the box: draw the box over it (an opaque box hides that; a translucent one shows it). There
        // is no inset shadow. Records nothing when the box or an argument is not finite, the shadow's box is empty,
        // blur < 0 or the colour's alpha is 0. Blur 0 is a crisp shadow (rrect()'s antialiased edge).
        static constexpr float kShadowSoftPerSigma = 2.1f;
        static constexpr float kShadowCornerPerSigma = 1.75f;
        void shadow(const Rect& box, float radius, float dx, float dy, float blur, float spread, Col colour);
        void shadow(const Rect& box, float rTL, float rTR, float rBR, float rBL, float dx, float dy, float blur,
                    float spread, Col colour);

        // ---- v0.29.0 addition: values that are not finite (the recorder as the last line of defence) ----------------
        // No call records a primitive, a side draw or a glyph with a coordinate, size or varying that is not finite,
        // and none hands a sink a clip that is not. A call with finite arguments that records only finite numbers
        // records exactly what it always did, bit for bit. Otherwise the call records nothing at all (a composite
        // call such as polyline, areaStrip, dotted, disc, the curves, hairlines or shadow: none of its pieces) and
        // counts one in PrimList::rejected (rejected() here), when
        // - a coordinate, size, radius, width, softness, the text's px, tracking or weight, a curve's angle or
        //   tolerance, a shader draw's parameter, a polyline or area point is NaN or infinite; or
        // - what it would record is not finite although its arguments are (a float overflow near FLT_MAX: a quad's
        //   edge x + w; text whose px is 0, whose feather 1 / px is infinite).
        // Kept as they were, because they are stated above and record finite numbers: image()'s and gradient()'s
        // radius and opacity and image()'s uv, gradient()'s sanitised geometry, shadow()'s radii, area()'s stroke
        // width that is NaN (no stroke). A text call that is refused still counts the codepoints it found missing.
        // pushClip() of a rectangle that is not finite (or whose right or bottom edge overflows) pushes an empty clip
        // (everything until its popClip is dropped, as a NaN clip always did) and counts one. begin() takes a dpi or a
        // textGamma that is not finite as 1. Finite but huge values (1e30) are recorded: every sink bounds its work by
        // the frame, never by a primitive (SoftRaster's loops run over the frame's samples only).
        uint32_t rejected() const noexcept;            // this frame's refused calls (PrimList::rejected)

    protected:
        // Appends one Prim stamped with the current tag and live flag and with d2[2] = kind (K3 #16): the HR
        // primitives (Canvas.cpp, G3) and the new ones (CanvasShapes.cpp, G4) both append through it.
        Prim& emit(PrimKind);

    private:
        // v0.20.0: the clip in force for a draw of r (shader() and image()): false when it leaves nothing of r, else
        // clip and clipped as a ShaderDraw or an ImageDraw keeps them.
        bool clipFor(const Rect& r, Rect& clip, bool& clipped) const noexcept;

        // v0.29.0: Canvas::text for a style whose font is not 0 (src/canvas/CanvasText.cpp).
        void textRun(const char* utf8, float x, float yTop, const TextStyle&, Col, Align);

        // v0.29.0: one public record call, outermost only (a call made by another, such as rrect by dotted, belongs to
        // it): at its end, when reject() was called during it or a primitive it recorded is not finite, every
        // primitive it recorded is removed and PrimList::rejected counts one.
        struct Call
        {
            explicit Call(Canvas&) noexcept;
            ~Call();
            Call(const Call&) = delete;
            Call& operator=(const Call&) = delete;

            Canvas&     c;
            std::size_t first;                         // list_.prims.size() when the outermost call began
            bool        outer;
        };
        void reject() noexcept;                        // inside a Call: refuse it whole; outside: count one

        // Private state: completed by the implementing card (G3); not part of the frozen API.
        const FontAtlasSdf& atlas_;
        PrimList list_;
        Tag      tag_ = 0;
        bool     live_ = false;

        // v0.9.0: the open clips, innermost last (each already intersected with the one before), and where each one's
        // primitives start in list_.prims. No allocation: a fixed stack.
        struct Clip
        {
            Rect        r{};
            std::size_t first = 0;
        };
        std::array<Clip, kMaxClips> clips_{};
        int clipDepth_ = 0;

        int  callDepth_ = 0;                           // v0.29.0: open Calls
        bool refused_ = false;                         // v0.29.0: reject() inside the outermost open Call

    };
}

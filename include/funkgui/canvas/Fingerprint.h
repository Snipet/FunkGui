#pragma once

// Frame fingerprints (02 §3.9): FNV-1a hashes of a PrimList's geometry and text, with the live primitives left out and
// every float quantised, so a probe can pin a frame's layout as golden rows. A live capture and a headless frame of the
// same state give equal hashes (C G1).
//
// Declared in G2 (v0.2.0, frozen at FZ1); implemented by G3 (src/canvas/Fingerprint.cpp).

#include <funkgui/canvas/PrimList.h>
#include <funkgui/canvas/Tags.h>

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace funkgui
{
    namespace test
    {
        class Probe;                             // FunkGui::harness (test/Harness.h)
    }

    struct FingerprintOptions
    {
        bool  excludeLive = true;                // flags bit 0 (pflag::live)
        bool  themeInvariant = true;             // text d1[2] (gamma) hashed as 0 -> hash(theme 0) == hash(theme 1)
        float quantum = 1.0f / 1024.0f;          // every float hashed as int32 lrint(v / quantum)
        bool  legacyHr = false;                  // HR FrameRender.cpp:108-150 algorithm, for HR's migration proof only
    };

    struct Fingerprint
    {
        uint64_t geometry = 0;                   // FNV-1a over non-text, non-live prims: x0 y0 x1 y1 d0[4] e0[2] d1 d2
        uint64_t text = 0;                       // the same fields for text prims
        int   statics = 0, live = 0, texts = 0, rrects = 0, segments = 0, areas = 0;
        float maxX = 0.0f, maxY = 0.0f;
        std::vector<std::pair<Tag, int>> tagCounts;   // ascending tag, tags that occur only
        // v0.19.0: shader draws (PrimList::shaders) hashed into `geometry`, after every primitive, in order. Each mixes
        // its id, its position `at`, its rect, whether it was clipped and its clip ({} when not), quantised as the
        // primitives' floats are; its params are not hashed (values, like colours) and its tag is counted in tagCounts.
        // A live one (Canvas::setLive) is left out under excludeLive and counted in `live` either way; the hashed ones
        // count here and stretch maxX / maxY to their rect's right and bottom edges. A frame without shader draws
        // hashes exactly as before v0.19.0. legacyHr ignores them (HR had none).
        int   shaders = 0;
        // v0.20.0: image draws (PrimList::images) hashed into `geometry` after the shader draws, in order, as those
        // are: each mixes its id, `at`, `shaderAt`, whether it was clipped, its dst, uv, radius and clip ({} when not),
        // quantised; its opacity is not hashed (a value, like a colour), nor are the picture's pixels or whether it is
        // registered when the frame is drawn. Live ones, tags and extents as for shader draws. A frame without image
        // draws hashes exactly as before v0.20.0; legacyHr ignores them.
        int   images = 0;
        // v0.29.0: gradient draws (PrimList::gradients) hashed into `geometry` after the image draws, in order, as
        // those are: each mixes `at`, `shaderAt`, `imageAt`, whether it was clipped, its rect, radii, the gradient's
        // kind, spread, stop count, angle, centre, radii and stop positions, and its clip ({} when not), quantised;
        // the stops' colours and the opacity are not hashed (values, like colours). Live ones, tags and extents as for
        // shader draws. A frame without gradient draws hashes exactly as before v0.29.0; legacyHr ignores them.
        int   gradients = 0;
        // v0.29.0: text runs (PrimList::textRuns) hashed into `text` after the text primitives, in order: each mixes
        // `at`, `shaderAt`, `imageAt`, `gradientAt`, its font, whether it was clipped, its glyph count, its weight, aa,
        // gamma (0 under themeInvariant, as a text primitive's) and clip ({} when not), quantised, then per glyph its
        // face and glyph index and its quad x0 y0 x1 y1, quantised: the run's geometry and which glyphs it draws, not
        // its colour, nor the glyphs' atlas texels (they depend on what the process drew before) nor the atlas
        // generation. Live ones, tags and extents (its bounds) as for shader draws. A frame without text runs hashes
        // exactly as before v0.29.0; legacyHr ignores them. runGlyphs counts the hashed runs' glyphs.
        int   textRuns = 0;
        int   runGlyphs = 0;
    };

    Fingerprint fingerprint(const PrimList&, const FingerprintOptions& = {});

    // The fingerprint as golden rows of a Harness v2 probe: <prefix>.geometry and <prefix>.text as hash rows, the
    // counts and extents as exact num rows, and <prefix>.tag.<NAME> per tag. (02 §3.9 wrote this against a
    // test::Metric list; Harness v2, frozen at FZ0, records rows on the Probe itself, so the sink is the Probe.)
    // v0.19.0: <prefix>.shaders (exact) only when it is not 0, so a frame without shader draws has the rows it had.
    // v0.20.0: <prefix>.images likewise; v0.29.0: <prefix>.gradients likewise, and <prefix>.textruns with
    // <prefix>.runglyphs.
    void addMetrics(test::Probe&, std::string_view prefix, const Fingerprint&);
}

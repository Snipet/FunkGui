#pragma once

// The one Objective-C call of FunkGui::desktop (v0.29.0): src/desktop/ is plain C++ (CLAUDE.md), so the
// CAMetalLayer SDL makes for a window (SDL_Metal_CreateView, SDL_Metal_GetLayer) is set up here, in
// src/gpu/MetalLayerSetup.mm, which cmake/FunkGuiTargets.cmake compiles only into FunkGui::desktop on Apple's
// platforms (never into a JUCE build's FunkGui::gpu). No Objective-C type in this header.
//
// anchorMetalLayer: the layer's contentsGravity, so that a frame whose drawable is not the layer's current size (a
// live resize: AppKit sizes the layer at once, the frame drawn for the new size is presented by Metal some time later,
// outside AppKit's Core Animation transaction) is shown unscaled from the window's top-left corner, cropped or with
// an uncovered strip at the right and bottom, instead of stretched to the layer's bounds (Core Animation's default,
// kCAGravityResize, which bgfx and SDL both keep; bgfx sets a nearest-neighbour filter, so the stretch also jitters).
// CALayer.h: "bottom" always means minimum Y and "top" maximum Y in the layer's own coordinates; a layer whose
// contents are flipped when rendered ([CALayer contentsAreFlipped]: its geometry, or an ancestor's, is flipped) has
// its visual top at minimum Y.
//   Gravity::automatic  the visual top-left: kCAGravityBottomLeft when contentsAreFlipped, else kCAGravityTopLeft
//   Gravity::top        kCAGravityTopLeft, whatever the geometry (a diagnosis switch)
//   Gravity::bottom     kCAGravityBottomLeft, whatever the geometry (a diagnosis switch)
//   Gravity::resize     kCAGravityResize: the layer as SDL made it (v0.28.0's behaviour)
// Returns the gravity's name as Core Animation spells it ("topLeft", "bottomLeft", "resize"), or "" when `layer` is
// null or not a CAMetalLayer (nothing set). Main thread only (AppKit's rule for a view's layer).
//
// setMetalLayerBackground: the layer's backgroundColor, opaque, from red, green and blue in 0..1 (sRGB; values outside
// are clamped): what Core Animation shows in the strip a top-left-anchored frame of a smaller size leaves uncovered,
// which an opaque layer with no background leaves undefined (black, as a rule). The desktop host gives it the window's
// clear colour (the theme's ground) when it anchors the layer and whenever the theme changes. Returns false when
// `layer` is null or not a CAMetalLayer (nothing set). Main thread only.
//
// Off Apple's platforms the functions are not defined, and src/desktop/ does not call them.

namespace funkgui::detail
{
    enum class MetalGravity
    {
        automatic,
        top,
        bottom,
        resize
    };

    const char* anchorMetalLayer(void* layer, MetalGravity gravity);
    bool        setMetalLayerBackground(void* layer, float red, float green, float blue);
}

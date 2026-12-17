#include "MetalLayerSetup.h"

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>

// MetalLayerSetup.h says what and why. Compiled without ARC, like the other .mm files here: the one object made here
// is setMetalLayerBackground's CGColor, released once the layer has retained it (the layer is SDL's view's; the
// gravity constants are Core Animation's).

namespace funkgui::detail
{
    const char* anchorMetalLayer(void* layer, MetalGravity gravity)
    {
        if (layer == nullptr)
            return "";
        @autoreleasepool
        {
            id object = static_cast<id>(layer);
            if (![object isKindOfClass:[CAMetalLayer class]])
                return "";
            CAMetalLayer* metal = static_cast<CAMetalLayer*>(object);
            NSString* chosen = kCAGravityResize;
            const char* name = "resize";
            switch (gravity)
            {
                case MetalGravity::automatic:
                    if ([metal contentsAreFlipped])
                    {
                        chosen = kCAGravityBottomLeft;
                        name = "bottomLeft";
                    }
                    else
                    {
                        chosen = kCAGravityTopLeft;
                        name = "topLeft";
                    }
                    break;
                case MetalGravity::top:
                    chosen = kCAGravityTopLeft;
                    name = "topLeft";
                    break;
                case MetalGravity::bottom:
                    chosen = kCAGravityBottomLeft;
                    name = "bottomLeft";
                    break;
                case MetalGravity::resize:
                    break;
            }
            [metal setContentsGravity:chosen];
            return name;
        }
    }

    bool setMetalLayerBackground(void* layer, float red, float green, float blue)
    {
        if (layer == nullptr)
            return false;
        const auto unit = [](float v) { return static_cast<CGFloat>(v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f); };
        @autoreleasepool
        {
            id object = static_cast<id>(layer);
            if (![object isKindOfClass:[CAMetalLayer class]])
                return false;
            CGColorRef colour = CGColorCreateSRGB(unit(red), unit(green), unit(blue), 1.0);
            if (colour == nullptr)
                return false;
            [CATransaction begin];
            [CATransaction setDisableActions:YES];   // no implicit fade between two grounds
            [static_cast<CAMetalLayer*>(object) setBackgroundColor:colour];
            [CATransaction commit];
            CGColorRelease(colour);                  // the layer retains its own reference
            return true;
        }
    }
}

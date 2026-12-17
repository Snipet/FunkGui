#include "MetalLayerSetup.h"

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>

// MetalLayerSetup.h says what and why. Compiled without ARC, like the other .mm files here: nothing is made or
// retained here (the layer is SDL's view's; the gravity constants are Core Animation's).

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
}

//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#include <vector>
#include <memory>
#include "Scene/Layer.h"

#import <Metal/Metal.h>

#import "include/LightmorphLayer.h"


NS_ASSUME_NONNULL_BEGIN

@class LightmorphLayerRenderer;

struct LightmorphLayerPtrHash {
    size_t operator()(const LightmorphLayer * _Nonnull layer) const noexcept {
        return reinterpret_cast<size_t>(layer);
    }
};

struct LightmorphLayerPtrEqual {
    bool operator()(const LightmorphLayer * _Nonnull lhs, const LightmorphLayer * _Nonnull rhs) const noexcept {
        return lhs == rhs;
    }
};

@interface LightmorphLayer () {
@package
    std::shared_ptr<lightmorph::Layer> _coreLayer;

}

+ (nullable LightmorphLayer *)_existingBridgeForCppLayer:(const lightmorph::Layer *)layer;
+ (LightmorphLayer *)_bridgeForCppLayer:(std::shared_ptr<lightmorph::Layer>)layer;
- (instancetype)_initWithCppLayer:(std::shared_ptr<lightmorph::Layer>)layer NS_DESIGNATED_INITIALIZER;
- (std::shared_ptr<lightmorph::Layer>)_cppLayer;
- (const std::vector<LightmorphLayer *> &)_sublayers;

- (void)_setNeedsLayout;
- (void)_setNeedsContentUpdate;
- (void)_contentDidChangeFromCore;
/// Drops the content wrapper when the engine's content no longer matches it.
- (void)_refreshContentBridge;
/// Posts the public content notification for content the layer owns, without invalidating the
/// engine's content revision a second time from the notification handler.
- (void)_publishCoreContentChangeForContent:(id<LightmorphLayerContent>)content;

/// Notification handlers (also used by subclasses that register internal contents / filters).
- (void)_contentDidChangeNotification:(NSNotification *)notification;

@end

NS_ASSUME_NONNULL_END

//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphPortalLayer.h"
#import "Bridge/LightmorphLayer+Private.h"
#include "Scene/PortalLayer.h"

@implementation LightmorphPortalLayer
- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::PortalLayer>()];
}
- (LightmorphLayer *)sourceLayer {
    return [LightmorphLayer _bridgeForCppLayer:static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->sourceLayer()];
}
- (void)setSourceLayer:(LightmorphLayer *)sourceLayer {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setSourceLayer(sourceLayer ? [sourceLayer _cppLayer] : nullptr);
}

- (BOOL)hidesSourceLayer {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->hidesSourceLayer();
}

- (void)setHidesSourceLayer:(BOOL)hides {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setHidesSourceLayer(hides);
}

- (BOOL)hidesSourceLayerInOtherPortals {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->hidesSourceLayerInOtherPortals();
}

- (void)setHidesSourceLayerInOtherPortals:(BOOL)hides {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setHidesSourceLayerInOtherPortals(hides);
}

- (BOOL)allowsBackdropGroups {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->allowsBackdropGroups();
}

- (void)setAllowsBackdropGroups:(BOOL)allows {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setAllowsBackdropGroups(allows);
}

- (BOOL)matchesOpacity {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->matchesOpacity();
}

- (void)setMatchesOpacity:(BOOL)matches {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setMatchesOpacity(matches);
}

- (BOOL)matchesPosition {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->matchesPosition();
}

- (void)setMatchesPosition:(BOOL)matches {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setMatchesPosition(matches);
}

- (BOOL)matchesTransform {
    return static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->matchesTransform();
}

- (void)setMatchesTransform:(BOOL)matches {
    static_cast<lightmorph::PortalLayer *>(_coreLayer.get())->setMatchesTransform(matches);
}
@end

//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphShapeLayer.h"
#import "Bridge/Contents/LightmorphIntrinsicLayerContent.h"

NS_ASSUME_NONNULL_BEGIN

/// The content of a `LightmorphShapeLayer`: the layer's path, rasterized by the engine.
@interface LightmorphShapeLayerContent : LightmorphIntrinsicLayerContent

- (instancetype)initWithLayer:(LightmorphShapeLayer *)layer;

@end

NS_ASSUME_NONNULL_END

//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "LightmorphColor.h"

#import "LightmorphLayer.h"
#import "LightmorphPath.h"

NS_ASSUME_NONNULL_BEGIN

/// A layer that draws a vector path: a fill, a stroke, or a stroke over a fill.
///
/// Path coordinates are points in the layer's local (bounds) space; the raster covers `bounds`,
/// so size the bounds to contain the stroke. Coverage is the exact pixel area of the prepared
/// polygons, and stroke over fill is integrated per pixel (a translucent stroke shows the fill
/// beneath it exactly). The layer owns its content; `content` cannot be set.
///
/// `path` is copied on set and a copy is returned on get: mutate a path and set it again to
/// change the shape.
NS_SWIFT_NAME(ShapeLayer)
@interface LightmorphShapeLayer : LightmorphLayer

@property (nonatomic, copy, nullable) LightmorphPath *path;
@property (nonatomic, assign) LightmorphPathFillRule fillRule;
/// Whether the path is filled. Default: YES.
@property (nonatomic, assign) BOOL fills;
/// Straight-alpha fill color. Default: opaque black.
@property (nonatomic, assign) LightmorphColor fillColor;
/// Stroke style, or nil for no stroke.
@property (nonatomic, copy, nullable) LightmorphPathStrokeStyle *stroke;
/// Straight-alpha stroke color. Default: opaque black.
@property (nonatomic, assign) LightmorphColor strokeColor;

@end

NS_ASSUME_NONNULL_END

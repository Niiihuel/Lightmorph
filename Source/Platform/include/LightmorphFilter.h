//
//  Created by ktiays on 2025/11/10.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import <Metal/Metal.h>

#import "LightmorphLayerRenderContent.h"

NS_ASSUME_NONNULL_BEGIN

@class LightmorphLayer;
@class LightmorphRenderContext;

/// Posted (with the filter as `object`) whenever a filter parameter changes. Built-in filters post
/// it; external filters must post it after any mutation so observing layers can redraw.
FOUNDATION_EXPORT NSNotificationName const LightmorphFilterDidChangeNotification;

/// What a filter receives for one application.
///
/// Every region is expressed in the filtered layer's raster space: the top-left of the layer's
/// raster rect is (0, 0), units are points, and `context.size` / `context.drawableSize` describe
/// the output the filter must produce. The raster covers the layer's bounding box (its bounds,
/// content and overflowing sublayers) grown by the chain's output extent (see
/// `-[LightmorphFilter outputBoundsForInputBounds:]`), so it may be larger than the layer's bounds.
NS_SWIFT_NAME(FilterInputs)
@interface LightmorphFilterInputs : NSObject

/// The subject of the filter: the layer's raster, or the previous filter's output. For an ordinary
/// layer that is premultiplied color; for a `LightmorphSDFLayer` its effect's output (the field under
/// `LightmorphSDFOutputEffect`); for a `LightmorphBackdropLayer` the capture of the render target beneath it
/// (with drawn sublayers over it), whose `frame` may extend past the raster rect by the chain's
/// `inputMargin`, clamped at the target edge. Its `encoding` says what the texels hold; an `empty`
/// field is still a typed field.
@property (nonatomic, readonly) LightmorphLayerRenderContent *result;

/// The rendered result of a layer the filter declared in `sourceLayers`, or nil when the source
/// produced nothing this frame (zero size, fully clipped).
- (nullable LightmorphLayerRenderContent *)sourceForLayer:(LightmorphLayer *)layer;

@end

/// What a filter returns: a texture whose top-left `context.drawableSize` pixels are valid (the
/// pool may hand out a larger texture) and the encoding of those texels.
NS_SWIFT_NAME(FilterOutput)
@interface LightmorphFilterOutput : NSObject

@property (nonatomic, readonly) id<MTLTexture> texture;
@property (nonatomic, readonly) LightmorphContentEncoding encoding;

+ (instancetype)outputWithTexture:(id<MTLTexture>)texture encoding:(LightmorphContentEncoding)encoding;

@end

/// A texture-to-texture filter.
///
/// A filter transforms `inputs.result` into a new texture of `context.drawableSize` pixels. It may
/// also read the rendered results of layers it declares in `sourceLayers`. Returning nil is a
/// generation failure: the layer is not drawn. Returning
/// `inputs.result.texture` with its encoding is an intentional no-op.
NS_SWIFT_NAME(Filter)
@protocol LightmorphFilter <NSObject>

- (nullable LightmorphFilterOutput *)applyWithInputs:(LightmorphFilterInputs *)inputs context:(LightmorphRenderContext *)context;

@optional

/// Layers whose rendered results this filter reads. Multiple consumers may share a source.
/// References resolve to the corresponding replay instance, or the original scene instance.
/// Binding does not hide a source; use `compositesInParent` to control ordinary display.
/// Missing sources and dependency cycles fail the consumer. Backdrop sources retain the
/// capture context of their resolved instance.
- (NSArray<LightmorphLayer *> *)sourceLayers;

/// Points beyond the layer's raster rect that the input must include. Honoured by
/// `LightmorphBackdropLayer` captures (a refraction or blur reads outside the layer); an ordinary
/// layer's raster has nothing beyond its bounding box. Default 0.
- (CGFloat)inputMargin;

/// The extent this filter's output covers when its input covers `inputBounds`, in the same space
/// as `inputBounds` (the filtered layer's local points). Default: `inputBounds`. A blur returns it
/// dilated by its reach; a drop shadow returns its union with the shifted, dilated copy. The
/// renderer grows the layer's raster by the chain's extent so the output is drawn in full and the
/// enclosing bounding boxes include it; `clipToBounds` still crops the output to the bounds. Not
/// honoured on a `LightmorphBackdropLayer`, whose raster is a window onto the capture: growth within the
/// chain's `inputMargin` is the reach that the capture already supplies (a blur), growth beyond it
/// is cropped and reported once. Must be translation-covariant (`f(r + t) == f(r) + t`) and cheap:
/// it runs every frame in the layout pass.
- (CGRect)outputBoundsForInputBounds:(CGRect)inputBounds;

@end

NS_ASSUME_NONNULL_END

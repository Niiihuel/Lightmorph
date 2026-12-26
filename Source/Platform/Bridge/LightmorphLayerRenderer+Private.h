//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#include <unordered_map>
#include <unordered_set>
#include <vector>

#import <Metal/Metal.h>

#import "include/LightmorphLayerRenderer.h"
#import "Bridge/Contents/LightmorphLayerContent+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#include "Rendering/FrameMetrics.h"
#include "Metal/Shapes/PathSegmentCache.h"

@class LightmorphRenderContext;

NS_ASSUME_NONNULL_BEGIN

namespace lightmorph::metal { class LayerRenderer; }

@interface LightmorphLayerRenderer ()
- (lightmorph::metal::LayerRenderer &)_cppRenderer;

/// Internal diagnostics. Enabling collection does not request a frame or enable stderr logging.
- (void)_setRecordsFrameMetrics:(BOOL)enabled;
/// Per-pass and per-draw records in the frame metrics; see the C++ renderer.
- (void)_setRecordsPasses:(BOOL)enabled;
- (lightmorph::FrameMetrics)_lastFrameMetrics;
/// Receives each frame's final metrics while collection is enabled; see the C++ renderer.
- (void)_setFrameMetricsHandler:(std::function<void(const lightmorph::FrameMetrics &)>)handler;
/// Differential validation switch; disabling drops persistent raster results.
- (void)_setRasterCacheEnabled:(BOOL)enabled;
/// Replaces the command queue the renderer encodes into.
- (void)_setCommandQueue:(id<MTLCommandQueue>)queue;
/// Enables or disables the SDF cross-frame cache (default on, controlled by `LIGHTMORPH_SDF_CACHE=0`).
- (void)_setSDFCacheEnabled:(BOOL)enabled;
/// Disabling forces eligible SDF fields to be redrawn every frame (controlled by `LIGHTMORPH_SDF_INTERFRAME_CACHE=0`).
- (void)_setSDFInterframeCacheEnabled:(BOOL)enabled;
/// The time the next frame is rendered for, in seconds; see the C++ renderer's `setUpdateTime`.
- (void)_setUpdateTime:(CFTimeInterval)time;
/// Path cache counters of the rasterizer this renderer holds for the content of `layer`.
- (lightmorph::metal::PathCacheStatistics)_pathCacheStatisticsForLayer:(LightmorphLayer *)layer;
/// Transient pool budget in bytes; 0 restores the automatic budget. Measurement and test hook.
- (void)_setTexturePoolBudget:(uint64_t)bytes;
/// Clears every released pool texture to magenta so a read encoded after a release is visible.
- (void)_setPoisonsReleasedTextures:(BOOL)poisons;
/// NO forces a mip chain for every color projection; the default samples non-minifying affine
/// projections directly.
/// Bytes of evicted pool textures still retained by incomplete submissions.
- (uint64_t)_retiredInFlightBytes;
/// Releases every transient resource (pool, raster cache, image mips) and requests a redraw.
- (void)_releaseTransientResources;

@end

NS_ASSUME_NONNULL_END

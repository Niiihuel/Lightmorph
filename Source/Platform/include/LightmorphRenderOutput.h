//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#import "LightmorphRenderContext.h"

NS_ASSUME_NONNULL_BEGIN

NS_SWIFT_NAME(RenderOutput)
@protocol LightmorphRenderOutput <NSObject>

/// Invokes `drawingActions` synchronously with this frame's drawable. Encoding completes inside
/// the block; GPU execution finishes later unless the renderer waits for completion, so an
/// output that reads the texture back after this returns must set `waitsForCompletion`.
- (void)renderInContext:(LightmorphRenderContext *)renderContext
            drawActions:(void (NS_NOESCAPE ^)(id<MTLTexture> currentDrawable))drawingActions NS_SWIFT_NAME(render(in:actions:));

@optional

/// Called after the frame is encoded and before `commandBuffer` is committed, so the output can
/// schedule presentation on it, for example with `presentDrawable:`.
- (void)schedulePresentationInContext:(LightmorphRenderContext *)renderContext
                        commandBuffer:(id<MTLCommandBuffer>)commandBuffer NS_SWIFT_NAME(schedulePresentation(in:commandBuffer:));

@end

NS_ASSUME_NONNULL_END

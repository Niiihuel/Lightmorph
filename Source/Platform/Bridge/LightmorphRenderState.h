//
//  Created by ktiays on 2026/9/5.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import <Foundation/Foundation.h>

enum LightmorphRenderState : unsigned long {
    LightmorphRenderStateReady,
    LightmorphRenderStateEmpty,
    LightmorphRenderStateFailed,
};

/// Internal preparation status, separate from the meaning of a successfully generated field.
@protocol LightmorphContentPreparation <NSObject>
@property (nonatomic, readonly) LightmorphRenderState lightmorph_preparationState;
@end

#ifdef __cplusplus
#include "Rendering/RenderState.h"
static_assert(static_cast<unsigned>(lightmorph::RenderState::Ready) == LightmorphRenderStateReady);
static_assert(static_cast<unsigned>(lightmorph::RenderState::Empty) == LightmorphRenderStateEmpty);
static_assert(static_cast<unsigned>(lightmorph::RenderState::Failed) == LightmorphRenderStateFailed);
#endif

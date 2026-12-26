//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import "include/LightmorphLayerContent.h"

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT const CGSize LightmorphLayerContentEmptyContentSize;
FOUNDATION_EXPORT NSString *const LightmorphContentLayoutOnlyKey;

static inline CGSize LightmorphContentRasterSize(id<LightmorphLayerContent> content, CGFloat scale) {
    return [content respondsToSelector:@selector(rasterSizeForRenderScale:)]
        ? [content rasterSizeForRenderScale:scale] : [content contentSizeForRenderScale:scale];
}

NS_ASSUME_NONNULL_END

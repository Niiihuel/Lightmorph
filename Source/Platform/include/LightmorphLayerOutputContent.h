//
//  Created by ktiays on 2026/9/18.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once
#import "LightmorphLayerContent.h"
#import "LightmorphLayerOutput.h"
NS_ASSUME_NONNULL_BEGIN
NS_SWIFT_NAME(LayerOutputContent)
@interface LightmorphLayerOutputContent : NSObject <LightmorphLayerContent>
- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithOutput:(LightmorphLayerOutput *)output NS_SWIFT_NAME(init(output:));
@property (nonatomic, readonly, strong) LightmorphLayerOutput *output;
@end
NS_ASSUME_NONNULL_END

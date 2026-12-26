//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphSDFVisualizationEffect.h"
#import "Bridge/SDF/LightmorphSDFEffect+Private.h"

@implementation LightmorphSDFVisualizationEffect

- (instancetype)init {
    return [self _initWithCppEffect:lightmorph::SDFVisualizationEffect{}];
}

@end

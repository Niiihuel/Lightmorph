//
//  Created by ktiays on 2026/11/14.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphChromaticAberrationFilter.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#include "Scene/ChromaticAberrationFilter.h"

@implementation LightmorphChromaticAberrationFilter

- (instancetype)init {
    return [self _initWithCppFilter:std::make_shared<lightmorph::ChromaticAberrationFilter>()];
}

- (lightmorph::ChromaticAberrationFilter &)_aberration {
    return static_cast<lightmorph::ChromaticAberrationFilter &>([self _model]);
}

- (CGPoint)redOffset {
    const auto offset = [self _aberration].redOffset();
    return CGPointMake(offset.x, offset.y);
}

- (void)setRedOffset:(CGPoint)value {
    [self _aberration].setRedOffset({value.x, value.y});
}

- (CGPoint)greenOffset {
    const auto offset = [self _aberration].greenOffset();
    return CGPointMake(offset.x, offset.y);
}

- (void)setGreenOffset:(CGPoint)value {
    [self _aberration].setGreenOffset({value.x, value.y});
}

- (CGPoint)blueOffset {
    const auto offset = [self _aberration].blueOffset();
    return CGPointMake(offset.x, offset.y);
}

- (void)setBlueOffset:(CGPoint)value {
    [self _aberration].setBlueOffset({value.x, value.y});
}

- (BOOL)extendsEdges {
    return [self _aberration].extendsEdges();
}

- (void)setExtendsEdges:(BOOL)value {
    [self _aberration].setExtendsEdges(value);
}

@end

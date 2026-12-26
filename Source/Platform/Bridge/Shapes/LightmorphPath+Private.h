//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "include/LightmorphPath.h"

#include "Path/PathGeometry.h"
#include "Path/Path.h"
#include "Path/PathStroke.h"
#include "Path/PathTopology.h"

NS_ASSUME_NONNULL_BEGIN

@interface LightmorphPath ()

+ (instancetype)_pathWithCppPath:(lightmorph::Path)path;
+ (instancetype)_pathWithData:(const lightmorph::path::Data &)data;

/// The verb and point storage.
- (const lightmorph::path::Data &)_data;

@end

@interface LightmorphPathStrokeStyle ()

- (lightmorph::path::StrokeStyle)_style;

@end

/// Conversions.
static inline lightmorph::path::FillRule LightmorphFillRuleFromPublic(LightmorphPathFillRule rule) {
    return rule == LightmorphPathFillRuleEvenOdd ? lightmorph::path::FillRule::EvenOdd : lightmorph::path::FillRule::NonZero;
}

NS_ASSUME_NONNULL_END

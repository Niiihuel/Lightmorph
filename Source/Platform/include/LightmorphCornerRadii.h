//
//  Created by ktiays on 2026/9/20.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#import <Foundation/Foundation.h>
#include <CoreGraphics/CoreGraphics.h>

/// Corner radii for a rounded rectangle.
/// Order: topLeft, bottomLeft, bottomRight, topRight (around the perimeter from top-left).
/// Left and right are physical directions in local coordinates, independent of layout direction.
typedef struct {
    CGFloat topLeft;
    CGFloat bottomLeft;
    CGFloat bottomRight;
    CGFloat topRight;
} LightmorphCornerRadii NS_SWIFT_NAME(CornerRadii);

NS_INLINE LightmorphCornerRadii LightmorphCornerRadiiMake(CGFloat topLeft, CGFloat bottomLeft, CGFloat bottomRight, CGFloat topRight) {
    return (LightmorphCornerRadii){ topLeft, bottomLeft, bottomRight, topRight };
}

NS_INLINE LightmorphCornerRadii LightmorphCornerRadiiMakeUniform(CGFloat radius) {
    return (LightmorphCornerRadii){ radius, radius, radius, radius };
}

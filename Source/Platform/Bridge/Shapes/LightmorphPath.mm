//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Geometry.h"
#import "Bridge/Shapes/LightmorphPath+Private.h"

#include <cmath>

using namespace lightmorph::path;

NSErrorDomain const LightmorphPathErrorDomain = @"LightmorphPathErrorDomain";

static NSError *LightmorphPathError(LightmorphPathErrorCode code, NSString *message) {
    return [NSError errorWithDomain:LightmorphPathErrorDomain code:code userInfo:@{ NSLocalizedDescriptionKey: message }];
}

static inline Vec2 LightmorphVec(CGPoint p) {
    return { (double)p.x, (double)p.y };
}

@implementation LightmorphPathStrokeStyle {
    StrokeStyle _value;
}

- (instancetype)initWithWidth:(CGFloat)width lineJoin:(LightmorphPathLineJoin)lineJoin lineCap:(LightmorphPathLineCap)lineCap miterLimit:(CGFloat)miterLimit {
    self = [super init];
    if (self) {
        _value.width = width;
        _value.join = static_cast<LineJoin>(lineJoin);
        _value.cap = static_cast<LineCap>(lineCap);
        _value.miterLimit = miterLimit;
    }
    return self;
}

- (instancetype)initWithWidth:(CGFloat)width {
    return [self initWithWidth:width lineJoin:LightmorphPathLineJoinMiter lineCap:LightmorphPathLineCapButt miterLimit:10.0];
}

- (id)copyWithZone:(NSZone *)zone {
    return self;  // immutable
}

- (BOOL)isEqual:(id)object {
    if (![object isKindOfClass:[LightmorphPathStrokeStyle class]]) {
        return NO;
    }
    LightmorphPathStrokeStyle *other = object;
    return _value.width == other->_value.width && _value.join == other->_value.join && _value.cap == other->_value.cap && _value.miterLimit == other->_value.miterLimit;
}

- (NSUInteger)hash {
    return [@(_value.width) hash] ^ ((NSUInteger)_value.join << 8) ^ ((NSUInteger)_value.cap << 12) ^ [@(_value.miterLimit) hash];
}

- (CGFloat)width { return _value.width; }
- (LightmorphPathLineJoin)lineJoin { return static_cast<LightmorphPathLineJoin>(_value.join); }
- (LightmorphPathLineCap)lineCap { return static_cast<LightmorphPathLineCap>(_value.cap); }
- (CGFloat)miterLimit { return _value.miterLimit; }
- (StrokeStyle)_style {
    auto style = _value;
    if (style.join != LineJoin::Miter && style.join != LineJoin::Bevel && style.join != LineJoin::Round) {
        style.join = LineJoin::Miter;
    }
    if (style.cap != LineCap::Butt && style.cap != LineCap::Square && style.cap != LineCap::Round) {
        style.cap = LineCap::Butt;
    }
    return style;
}

@end


@implementation LightmorphPath {
    lightmorph::Path _path;
}
- (instancetype)init {
    return [super init];
}
+ (instancetype)_pathWithData:(const Data &)data {
    return [self _pathWithCppPath:lightmorph::Path(data)];
}
+ (instancetype)_pathWithCppPath:(lightmorph::Path)path {
    LightmorphPath *bridge = [[self alloc] init];
    bridge->_path = std::move(path);
    return bridge;
}
+ (instancetype)pathWithRect:(CGRect)rect {
    return [self _pathWithCppPath:lightmorph::Path::rectangle(lightmorph::metal::rect(rect))];
}
+ (instancetype)pathWithEllipseInRect:(CGRect)rect {
    return [self _pathWithCppPath:lightmorph::Path::ellipse(lightmorph::metal::rect(rect))];
}
+ (instancetype)pathWithRoundedRect:(CGRect)rect cornerRadius:(CGFloat)radius {
    return [self _pathWithCppPath:lightmorph::Path::roundedRectangle(lightmorph::metal::rect(rect), radius)];
}
- (id)copyWithZone:(NSZone *)zone {
    LightmorphPath *copy = [[LightmorphPath allocWithZone:zone] init];
    copy->_path = _path;
    return copy;
}
- (const Data &)_data { return _path.data(); }
- (void)moveToPoint:(CGPoint)point { _path.moveToPoint(LightmorphVec(point)); }
- (void)addLineToPoint:(CGPoint)point { _path.addLineToPoint(LightmorphVec(point)); }
- (void)addQuadCurveToPoint:(CGPoint)point controlPoint:(CGPoint)control { _path.addQuadCurveToPoint(LightmorphVec(point), LightmorphVec(control)); }
- (void)addCurveToPoint:(CGPoint)point controlPoint1:(CGPoint)first controlPoint2:(CGPoint)second { _path.addCurveToPoint(LightmorphVec(point), LightmorphVec(first), LightmorphVec(second)); }
- (void)closeSubpath { _path.closeSubpath(); }
- (void)appendPath:(LightmorphPath *)path { _path.appendPath(path->_path); }
- (void)removeAllPoints { _path.removeAllPoints(); }
- (BOOL)isEmpty { return _path.empty(); }
- (NSUInteger)elementCount { return _path.elementCount(); }
- (CGRect)boundingBox {
    const auto bounds = _path.boundingBox();
    return bounds ? CGRectMake(bounds->origin.x, bounds->origin.y, bounds->size.width, bounds->size.height) : CGRectNull;
}
- (void)enumerateElementsUsingBlock:(void (NS_NOESCAPE ^)(LightmorphPathElementType, const CGPoint *, NSUInteger, BOOL *))block {
    _path.enumerateElements([block](Verb verb, const Vec2 *values, size_t count) {
        CGPoint points[3];
        for (size_t index = 0; index < count; ++index) {
            points[index] = CGPointMake(values[index].x, values[index].y);
        }
        BOOL stop = NO;
        block(static_cast<LightmorphPathElementType>(verb), points, count, &stop);
        return !stop;
    });
}
- (void)applyTransform:(CGAffineTransform)t {
    _path.applyTransform(t.a, t.b, t.c, t.d, t.tx, t.ty);
}
- (LightmorphPath *)pathByApplyingTransform:(CGAffineTransform)t {
    LightmorphPath *copy = [self copy];
    [copy applyTransform:t];
    return copy;
}
+ (CGFloat)defaultTolerance { return lightmorph::Path::defaultTolerance; }
static LightmorphPath *pathResult(std::optional<lightmorph::Path> result, const lightmorph::PathError &failure, NSError **error) {
    if (!result) {
        if (error) {
            *error = LightmorphPathError(static_cast<LightmorphPathErrorCode>(failure.code), [NSString stringWithUTF8String:failure.message.c_str()]);
        }
        return nil;
    }
    return [LightmorphPath _pathWithCppPath:std::move(*result)];
}
- (LightmorphPath *)_booleanWithPath:(LightmorphPath *)other operation:(BooleanOperation)op fillRule:(LightmorphPathFillRule)rule tolerance:(CGFloat)tolerance error:(NSError **)error {
    lightmorph::PathError failure{};
    auto result = _path.booleanWithPath(other ? &other->_path : nullptr, op, LightmorphFillRuleFromPublic(rule), tolerance, &failure);
    return pathResult(std::move(result), failure, error);
}
- (LightmorphPath *)strokedOutlineWithStyle:(LightmorphPathStrokeStyle *)style tolerance:(CGFloat)tolerance error:(NSError **)error {
    lightmorph::PathError failure{};
    const auto value = style ? [style _style] : StrokeStyle();
    auto result = _path.strokedOutline(style ? &value : nullptr, tolerance, &failure);
    return pathResult(std::move(result), failure, error);
}
- (nullable LightmorphPath *)unionWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule tolerance:(CGFloat)tolerance error:(NSError **)error {
    return [self _booleanWithPath:other operation:BooleanOperation::Union fillRule:fillRule tolerance:tolerance error:error];
}

- (nullable LightmorphPath *)intersectionWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule tolerance:(CGFloat)tolerance error:(NSError **)error {
    return [self _booleanWithPath:other operation:BooleanOperation::Intersection fillRule:fillRule tolerance:tolerance error:error];
}

- (nullable LightmorphPath *)differenceWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule tolerance:(CGFloat)tolerance error:(NSError **)error {
    return [self _booleanWithPath:other operation:BooleanOperation::Difference fillRule:fillRule tolerance:tolerance error:error];
}

- (nullable LightmorphPath *)symmetricDifferenceWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule tolerance:(CGFloat)tolerance error:(NSError **)error {
    return [self _booleanWithPath:other operation:BooleanOperation::SymmetricDifference fillRule:fillRule tolerance:tolerance error:error];
}

- (nullable LightmorphPath *)simplifiedWithFillRule:(LightmorphPathFillRule)fillRule tolerance:(CGFloat)tolerance error:(NSError **)error {
    return [self _booleanWithPath:nil operation:BooleanOperation::Union fillRule:fillRule tolerance:tolerance error:error];
}

- (nullable LightmorphPath *)unionWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule error:(NSError **)error {
    return [self unionWithPath:other fillRule:fillRule tolerance:LightmorphPath.defaultTolerance error:error];
}

- (nullable LightmorphPath *)intersectionWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule error:(NSError **)error {
    return [self intersectionWithPath:other fillRule:fillRule tolerance:LightmorphPath.defaultTolerance error:error];
}

- (nullable LightmorphPath *)differenceWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule error:(NSError **)error {
    return [self differenceWithPath:other fillRule:fillRule tolerance:LightmorphPath.defaultTolerance error:error];
}

- (nullable LightmorphPath *)symmetricDifferenceWithPath:(LightmorphPath *)other fillRule:(LightmorphPathFillRule)fillRule error:(NSError **)error {
    return [self symmetricDifferenceWithPath:other fillRule:fillRule tolerance:LightmorphPath.defaultTolerance error:error];
}

- (nullable LightmorphPath *)simplifiedWithFillRule:(LightmorphPathFillRule)fillRule error:(NSError **)error {
    return [self simplifiedWithFillRule:fillRule tolerance:LightmorphPath.defaultTolerance error:error];
}

- (nullable LightmorphPath *)strokedOutlineWithStyle:(LightmorphPathStrokeStyle *)style error:(NSError **)error {
    return [self strokedOutlineWithStyle:style tolerance:LightmorphPath.defaultTolerance error:error];
}

@end

//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

//
//  Public LightmorphPath API: building, queries, transforms, copy and snapshot semantics, the geometry
//  operations with their error contract.
//

#import <XCTest/XCTest.h>

#import "include/LightmorphPath.h"

@interface LightmorphPathTests : XCTestCase
@end

@implementation LightmorphPathTests

static double LightmorphPolygonArea(LightmorphPath *path) {
    // Shoelace over polygonal subpaths (the geometry operations return only lines).
    __block double area = 0.0;
    __block CGPoint start = CGPointZero, pen = CGPointZero;
    [path enumerateElementsUsingBlock:^(LightmorphPathElementType type, const CGPoint *points, NSUInteger count, BOOL *stop) {
        switch (type) {
            case LightmorphPathElementMoveToPoint:
                start = pen = points[0];
                break;
            case LightmorphPathElementAddLineToPoint:
                area += pen.x * points[0].y - points[0].x * pen.y;
                pen = points[0];
                break;
            case LightmorphPathElementCloseSubpath:
                area += pen.x * start.y - start.x * pen.y;
                pen = start;
                break;
            default:
                XCTFail(@"polygonal result expected");
        }
    }];
    return 0.5 * area;
}

- (void)testBuildingAndQueries {
    LightmorphPath *path = [[LightmorphPath alloc] init];
    XCTAssertTrue(path.isEmpty);
    XCTAssertTrue(CGRectIsNull(path.boundingBox));
    [path moveToPoint:CGPointMake(1, 2)];
    [path addLineToPoint:CGPointMake(11, 2)];
    [path addQuadCurveToPoint:CGPointMake(11, 12) controlPoint:CGPointMake(14, 7)];
    [path addCurveToPoint:CGPointMake(1, 12) controlPoint1:CGPointMake(8, 15) controlPoint2:CGPointMake(4, 9)];
    [path closeSubpath];
    XCTAssertFalse(path.isEmpty);
    XCTAssertEqual(path.elementCount, 5u);
    CGRect box = path.boundingBox;
    XCTAssertEqualWithAccuracy(CGRectGetMinX(box), 1, 1e-12);
    XCTAssertEqualWithAccuracy(CGRectGetMaxX(box), 14, 1e-12);
    XCTAssertEqualWithAccuracy(CGRectGetMaxY(box), 15, 1e-12);
    __block NSUInteger seen = 0;
    [path enumerateElementsUsingBlock:^(LightmorphPathElementType type, const CGPoint *points, NSUInteger count, BOOL *stop) {
        if (seen == 2) {
            XCTAssertEqual(type, LightmorphPathElementAddQuadCurveToPoint);
            XCTAssertEqual(count, 2u);
            XCTAssertEqual(points[0].x, 14);
            XCTAssertEqual(points[1].y, 12);
        }
        ++seen;
    }];
    XCTAssertEqual(seen, 5u);
    __block NSUInteger stopped = 0;
    [path enumerateElementsUsingBlock:^(LightmorphPathElementType type, const CGPoint *points, NSUInteger count, BOOL *stop) {
        ++stopped;
        *stop = YES;
    }];
    XCTAssertEqual(stopped, 1u);
}

- (void)testCopyIsIndependent {
    LightmorphPath *path = [LightmorphPath pathWithRect:CGRectMake(0, 0, 10, 10)];
    LightmorphPath *copy = [path copy];
    [path addLineToPoint:CGPointMake(50, 50)];
    XCTAssertEqual(copy.elementCount, 5u);
    XCTAssertEqual(path.elementCount, 6u);
}

- (void)testTransforms {
    LightmorphPath *path = [LightmorphPath pathWithRect:CGRectMake(0, 0, 10, 10)];
    LightmorphPath *moved = [path pathByApplyingTransform:CGAffineTransformMakeTranslation(5, -3)];
    XCTAssertEqualWithAccuracy(CGRectGetMinX(moved.boundingBox), 5, 1e-12);
    XCTAssertEqualWithAccuracy(CGRectGetMinY(moved.boundingBox), -3, 1e-12);
    XCTAssertEqualWithAccuracy(CGRectGetMinX(path.boundingBox), 0, 1e-12);
    [path applyTransform:CGAffineTransformMakeScale(2, 3)];
    XCTAssertEqualWithAccuracy(CGRectGetWidth(path.boundingBox), 20, 1e-12);
    XCTAssertEqualWithAccuracy(CGRectGetHeight(path.boundingBox), 30, 1e-12);
}

- (void)testShapeConstructors {
    NSError *error = nil;
    LightmorphPath *ellipse = [[LightmorphPath pathWithEllipseInRect:CGRectMake(0, 0, 200, 100)] simplifiedWithFillRule:LightmorphPathFillRuleNonZero tolerance:0.01 error:&error];
    XCTAssertNotNil(ellipse, @"%@", error);
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(ellipse), M_PI * 100 * 50, M_PI * 100 * 50 * 0.001);
    LightmorphPath *rounded = [[LightmorphPath pathWithRoundedRect:CGRectMake(0, 0, 100, 100) cornerRadius:20] simplifiedWithFillRule:LightmorphPathFillRuleNonZero tolerance:0.01 error:&error];
    XCTAssertNotNil(rounded, @"%@", error);
    // Square minus the four corner pieces outside the quarter circles.
    const double expected = 100.0 * 100.0 - (4.0 - M_PI) * 20.0 * 20.0;
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(rounded), expected, expected * 0.001);
}

- (void)testBooleans {
    LightmorphPath *a = [LightmorphPath pathWithRect:CGRectMake(0, 0, 10, 10)];
    LightmorphPath *b = [LightmorphPath pathWithRect:CGRectMake(5, 5, 10, 10)];
    NSError *error = nil;
    LightmorphPath *u = [a unionWithPath:b fillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertNotNil(u, @"%@", error);
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(u), 175.0, 1e-6);
    LightmorphPath *i = [a intersectionWithPath:b fillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(i), 25.0, 1e-6);
    LightmorphPath *d = [a differenceWithPath:b fillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(d), 75.0, 1e-6);
    LightmorphPath *x = [a symmetricDifferenceWithPath:b fillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(x), 150.0, 1e-6);
    // Disjoint intersection: a valid empty result, not an error.
    LightmorphPath *far = [LightmorphPath pathWithRect:CGRectMake(100, 100, 5, 5)];
    LightmorphPath *none = [a intersectionWithPath:far fillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertNotNil(none);
    XCTAssertTrue(none.isEmpty);
}

- (void)testSimplifyResolvesFillRules {
    // Nested squares with the same orientation: a hole under even-odd, solid under non-zero.
    LightmorphPath *nested = [LightmorphPath pathWithRect:CGRectMake(0, 0, 20, 20)];
    [nested appendPath:[LightmorphPath pathWithRect:CGRectMake(5, 5, 10, 10)]];
    NSError *error = nil;
    LightmorphPath *evenOdd = [nested simplifiedWithFillRule:LightmorphPathFillRuleEvenOdd error:&error];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(evenOdd), 300.0, 1e-6);
    LightmorphPath *nonZero = [nested simplifiedWithFillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(nonZero), 400.0, 1e-6);
    // A self-crossing bow tie fills both lobes.
    LightmorphPath *bow = [[LightmorphPath alloc] init];
    [bow moveToPoint:CGPointMake(0, 0)];
    [bow addLineToPoint:CGPointMake(8, 8)];
    [bow addLineToPoint:CGPointMake(8, 0)];
    [bow addLineToPoint:CGPointMake(0, 8)];
    [bow closeSubpath];
    LightmorphPath *lobes = [bow simplifiedWithFillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertNotNil(lobes, @"%@", error);
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(lobes), 32.0, 1e-6);
}

- (void)testStrokedOutline {
    LightmorphPath *line = [[LightmorphPath alloc] init];
    [line moveToPoint:CGPointMake(0, 0)];
    [line addLineToPoint:CGPointMake(100, 0)];
    NSError *error = nil;
    LightmorphPath *butt = [line strokedOutlineWithStyle:[[LightmorphPathStrokeStyle alloc] initWithWidth:10] error:&error];
    XCTAssertNotNil(butt, @"%@", error);
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(butt), 1000.0, 1e-3);
    LightmorphPathStrokeStyle *square = [[LightmorphPathStrokeStyle alloc] initWithWidth:10 lineJoin:LightmorphPathLineJoinMiter lineCap:LightmorphPathLineCapSquare miterLimit:10];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea([line strokedOutlineWithStyle:square error:&error]), 1100.0, 1e-3);
    LightmorphPathStrokeStyle *round = [[LightmorphPathStrokeStyle alloc] initWithWidth:10 lineJoin:LightmorphPathLineJoinRound lineCap:LightmorphPathLineCapRound miterLimit:10];
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea([line strokedOutlineWithStyle:round error:&error]), 1000.0 + M_PI * 25.0, 0.5);
    // The R = 10, h = 20 circle: a solid disc of radius 30.
    LightmorphPath *circle = [LightmorphPath pathWithEllipseInRect:CGRectMake(40, 40, 20, 20)];
    LightmorphPath *disc = [circle strokedOutlineWithStyle:[[LightmorphPathStrokeStyle alloc] initWithWidth:40] error:&error];
    XCTAssertNotNil(disc, @"%@", error);
    XCTAssertEqualWithAccuracy(LightmorphPolygonArea(disc), M_PI * 900.0, M_PI * 900.0 * 0.002);
    XCTAssertEqual(disc.elementCount > 0, YES);
}

- (void)testErrors {
    LightmorphPath *a = [LightmorphPath pathWithRect:CGRectMake(0, 0, 10, 10)];
    NSError *error = nil;
    XCTAssertNil([a unionWithPath:a fillRule:LightmorphPathFillRuleNonZero tolerance:0 error:&error]);
    XCTAssertEqualObjects(error.domain, LightmorphPathErrorDomain);
    XCTAssertEqual(error.code, LightmorphPathErrorInvalidInput);
    error = nil;
    LightmorphPath *nan = [[LightmorphPath alloc] init];
    [nan moveToPoint:CGPointMake(NAN, 0)];
    [nan addLineToPoint:CGPointMake(1, 1)];
    XCTAssertNil([nan simplifiedWithFillRule:LightmorphPathFillRuleNonZero error:&error]);
    XCTAssertEqual(error.code, LightmorphPathErrorInvalidInput);
    error = nil;
    LightmorphPath *huge = [LightmorphPath pathWithRect:CGRectMake(0, 0, 1e15, 1e15)];
    XCTAssertNil([huge simplifiedWithFillRule:LightmorphPathFillRuleNonZero tolerance:1e-6 error:&error]);
    XCTAssertEqual(error.code, LightmorphPathErrorCoordinateRange);
    error = nil;
    XCTAssertNil([a strokedOutlineWithStyle:[[LightmorphPathStrokeStyle alloc] initWithWidth:0] error:&error]);
    XCTAssertEqual(error.code, LightmorphPathErrorInvalidInput);
    // An empty path has an empty, non-nil result.
    error = nil;
    LightmorphPath *empty = [[[LightmorphPath alloc] init] simplifiedWithFillRule:LightmorphPathFillRuleNonZero error:&error];
    XCTAssertNotNil(empty);
    XCTAssertTrue(empty.isEmpty);
}

- (void)testStrokeStyleEquality {
    LightmorphPathStrokeStyle *a = [[LightmorphPathStrokeStyle alloc] initWithWidth:3];
    LightmorphPathStrokeStyle *b = [[LightmorphPathStrokeStyle alloc] initWithWidth:3 lineJoin:LightmorphPathLineJoinMiter lineCap:LightmorphPathLineCapButt miterLimit:10];
    XCTAssertEqualObjects(a, b);
    XCTAssertEqual(a.hash, b.hash);
    XCTAssertNotEqualObjects(a, [[LightmorphPathStrokeStyle alloc] initWithWidth:4]);
}

@end

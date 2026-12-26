//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphColorAddFilter.h"
#import "include/LightmorphColorBrightnessFilter.h"
#import "include/LightmorphAlphaThresholdFilter.h"
#import "include/LightmorphAlphaSmoothThresholdFilter.h"
#import "include/LightmorphMultiplyColorFilter.h"
#import "include/LightmorphLuminanceCurveMapFilter.h"
#import "include/LightmorphLuminanceColorMapFilter.h"
#import "include/LightmorphChromaticAberrationFilter.h"
#import "include/LightmorphOpacityPairFilter.h"
#import "include/LightmorphVibrantColorMatrixFilter.h"
#import "include/LightmorphVariableBlurFilter.h"
#import "include/LightmorphDisplacementMapFilter.h"
#import "include/LightmorphGlassBackgroundFilter.h"
#import "include/LightmorphGlassForegroundFilter.h"
#import "include/LightmorphLayerImageContent.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/Filters/LightmorphFilterBridge.h"
#import "Bridge/Contents/LightmorphLayerContentBridge.h"
#import "Bridge/Shapes/LightmorphShapeLayer+Private.h"
#include "Scene/BlurFilter.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/ImageContent.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"

namespace {
/// A Core filter with no Objective-C class.
class UnknownFilter : public lightmorph::Filter {};
/// A Core content with no Objective-C class.
class UnknownContent : public lightmorph::LayerContent {
public:
    lightmorph::Size contentSize(double) override { return {1, 1}; }
};
} // namespace

@interface LightmorphProbingBlurFilter : LightmorphBlurFilter
@end
@implementation LightmorphProbingBlurFilter
- (LightmorphFilterOutput *)applyWithInputs:(LightmorphFilterInputs *)inputs context:(LightmorphRenderContext *)context {
    return [super applyWithInputs:inputs context:context];
}
@end

/// The tables joining Objective-C objects and Core models: one wrapper per model, one model per
/// external object, nil for types without a counterpart.
@interface LightmorphBridgeRegistryTests : XCTestCase
@end

@implementation LightmorphBridgeRegistryTests

- (void)testBuiltInFiltersRoundTripThroughTheirModels {
    NSArray<LightmorphBuiltInFilter *> *filters = @[
        [LightmorphGlassForegroundFilter new], [LightmorphDisplacementMapFilter new], [LightmorphBlurFilter new], [LightmorphVariableBlurFilter new], [LightmorphColorMatrixFilter new], [LightmorphColorAddFilter new], [LightmorphColorBrightnessFilter new], [LightmorphAlphaThresholdFilter new],
        [LightmorphAlphaSmoothThresholdFilter new], [LightmorphMultiplyColorFilter new], [LightmorphLuminanceCurveMapFilter new], [LightmorphLuminanceColorMapFilter new], [LightmorphChromaticAberrationFilter new], [LightmorphOpacityPairFilter new], [LightmorphVibrantColorMatrixFilter new],
        [LightmorphGlassBackgroundFilter new],
    ];
    for (LightmorphBuiltInFilter *filter in filters) {
        XCTAssertTrue(lightmorph::bridge::isBuiltInFilter(filter), @"%@", filter);
        const auto model = lightmorph::bridge::filter(filter);
        XCTAssertEqual(model, [filter _cppFilter], @"%@", filter);
        XCTAssertEqual(lightmorph::bridge::filterBridge(model), filter, @"the live wrapper is returned");
    }
}

- (void)testCoreFilterGetsAWrapperOfItsClass {
    const auto blur = std::make_shared<lightmorph::BlurFilter>();
    blur->setRadius(3);
    id<LightmorphFilter> wrapper = lightmorph::bridge::filterBridge(blur);
    XCTAssertTrue([wrapper isKindOfClass:LightmorphBlurFilter.class]);
    XCTAssertEqual([(LightmorphBlurFilter *)wrapper radius], 3);
    XCTAssertEqual([(LightmorphBuiltInFilter *)wrapper _cppFilter], blur);
    XCTAssertEqual(lightmorph::bridge::filterBridge(blur), wrapper, @"one wrapper per live model");
    XCTAssertNil(lightmorph::bridge::filterBridge(std::make_shared<UnknownFilter>()));
}

// Subclassing a built-in filter and overriding `applyWithInputs:context:` routes through the external path.
- (void)testSubclassOfABuiltInFilterIsExternal {
    LightmorphProbingBlurFilter *probe = [LightmorphProbingBlurFilter new];
    XCTAssertFalse(lightmorph::bridge::isBuiltInFilter(probe));
    const auto model = lightmorph::bridge::filter(probe);
    XCTAssertNotEqual(model, [probe _cppFilter], @"the external model forwards to the object");
    XCTAssertEqual(lightmorph::bridge::filterBridge(model), probe);
    XCTAssertEqual(model->inputMargin(), [probe inputMargin], @"inherited methods still answer");
}

- (void)testExternalFilterKeepsItsObject {
    LightmorphIdentityFilter *filter = [LightmorphIdentityFilter new];
    filter.inputMargin = 4;
    XCTAssertFalse(lightmorph::bridge::isBuiltInFilter(filter));
    const auto model = lightmorph::bridge::filter(filter);
    XCTAssertEqual(std::dynamic_pointer_cast<lightmorph::BlurFilter>(model), nullptr, @"an external filter is not a built-in model");
    XCTAssertEqual(model->inputMargin(), 4);
    XCTAssertEqual(lightmorph::bridge::filterBridge(model), filter);
}

- (void)testContentsRoundTrip {
    LightmorphLayerImageContent *image = [[LightmorphLayerImageContent alloc] initWithCGImage:nullptr];
    XCTAssertTrue(lightmorph::bridge::isBuiltInContent(image));
    const auto imageModel = lightmorph::bridge::content(image);
    XCTAssertNotEqual(std::dynamic_pointer_cast<lightmorph::ImageContent>(imageModel), nullptr);
    XCTAssertEqual(lightmorph::bridge::contentBridge(imageModel), image);

    LightmorphShapeLayer *shape = [LightmorphShapeLayer new];
    XCTAssertTrue([shape.content isKindOfClass:LightmorphShapeLayerContent.class]);
    XCTAssertTrue(lightmorph::bridge::isBuiltInContent(shape.content));
    XCTAssertEqual(lightmorph::bridge::content(shape.content), [shape _cppLayer]->content());
    XCTAssertEqual(lightmorph::bridge::contentBridge([shape _cppLayer]->content()), shape.content);

    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    XCTAssertNil(field.content, @"an SDF layer has no content object");
    XCTAssertEqual([field _cppLayer]->content(), nullptr);
    XCTAssertThrowsSpecificNamed(field.content = image, NSException, NSInvalidArgumentException, @"an SDF layer's content cannot be set");
    XCTAssertNil(field.content);

    LightmorphSolidColorContent *external = [[LightmorphSolidColorContent alloc] initWithPixelSize:CGSizeMake(2, 2) color:LightmorphRed];
    XCTAssertFalse(lightmorph::bridge::isBuiltInContent(external));
    const auto externalModel = lightmorph::bridge::content(external);
    XCTAssertEqual(lightmorph::bridge::content(external), externalModel, @"one model per live external object");
    XCTAssertEqual(lightmorph::bridge::contentBridge(externalModel), external);
    XCTAssertNil(lightmorph::bridge::contentBridge(std::make_shared<UnknownContent>()));
}

// Legacy field filter and field content classes are not part of the SDF layer-effect API.
- (void)testRemovedFieldFiltersAndContentHaveNoClass {
    NSArray<NSString *> *removed = @[
        @"LightmorphSDFGenerationFilter", @"LightmorphSDFGlassDisplacementFilter", @"LightmorphSDFKeyFillHighlightFilter",
        @"LightmorphSDFVisualizationFilter", @"LightmorphSDFLayerContent",
    ];
    for (NSString *name in removed) {
        XCTAssertNil(NSClassFromString(name), @"%@", name);
    }
}

- (void)testCoreSDFLayersGetWrappersOfTheirClass {
    const auto element = std::make_shared<lightmorph::SDFElementLayer>();
    element->setOperation(lightmorph::SDFElementOperation::Subtraction);
    element->setGradientOvalization(0.75);
    element->setHitTestsAsFill(true);
    LightmorphLayer *wrapper = [LightmorphLayer _bridgeForCppLayer:element];
    XCTAssertEqual([wrapper class], LightmorphSDFElementLayer.class);
    XCTAssertEqual([wrapper _cppLayer], element);
    XCTAssertEqual([LightmorphLayer _bridgeForCppLayer:element], wrapper, @"one wrapper per live model");
    LightmorphSDFElementLayer *elementLayer = (LightmorphSDFElementLayer *)wrapper;
    XCTAssertEqual(elementLayer.operation, LightmorphSDFElementOperationSubtraction);
    XCTAssertEqual(elementLayer.gradientOvalization, 0.75);
    XCTAssertTrue(elementLayer.hitTestsAsFill);

    elementLayer.operation = LightmorphSDFElementOperationUnion;
    elementLayer.gradientOvalization = 0.25;
    elementLayer.hitTestsAsFill = NO;
    XCTAssertEqual(element->operation(), lightmorph::SDFElementOperation::Union);
    XCTAssertEqual(element->gradientOvalization(), 0.25);
    XCTAssertFalse(element->hitTestsAsFill());
    elementLayer.gradientOvalization = NAN;
    XCTAssertEqual(element->gradientOvalization(), 0, @"non-finite values are treated as zero");
    XCTAssertThrowsSpecificNamed(elementLayer.operation = (LightmorphSDFElementOperation)7, NSException, NSInvalidArgumentException);
    XCTAssertEqual(elementLayer.operation, LightmorphSDFElementOperationUnion);

    const auto field = std::make_shared<lightmorph::SDFLayer>();
    XCTAssertEqual([[LightmorphLayer _bridgeForCppLayer:field] class], LightmorphSDFLayer.class);
}

- (void)testSDFElementLayerDefaults {
    LightmorphSDFElementLayer *element = [LightmorphSDFElementLayer new];
    XCTAssertEqual(element.operation, LightmorphSDFElementOperationUnion);
    XCTAssertEqual(element.gradientOvalization, 0);
    XCTAssertFalse(element.hitTestsAsFill);
    XCTAssertNil(element.content, @"an element draws nothing itself");
    XCTAssertNotEqual(std::dynamic_pointer_cast<lightmorph::SDFElementLayer>([element _cppLayer]), nullptr);
}

- (void)testSDFLayerEffectDefaultsAndCopies {
    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    const auto model = std::static_pointer_cast<lightmorph::SDFLayer>([field _cppLayer]);
    XCTAssertEqual(field.smoothness, 0);
    XCTAssertEqual(field.gaussianRadius, 0);
    XCTAssertEqual(field.effectOffset, 0);
    XCTAssertEqual([field.effect class], LightmorphSDFVisualizationEffect.class, @"the default effect is the visualization");
    XCTAssertTrue(std::holds_alternative<lightmorph::SDFVisualizationEffect>(model->effect()));

    LightmorphSDFOutputEffect *output = [LightmorphSDFOutputEffect new];
    XCTAssertEqual(output.minimum, -10000);
    XCTAssertEqual(output.maximum, 100);
    output.minimum = -40;
    output.maximum = 12;
    field.effect = output;
    output.maximum = 99;
    XCTAssertEqual([field.effect class], LightmorphSDFOutputEffect.class);
    XCTAssertEqual(((LightmorphSDFOutputEffect *)field.effect).maximum, 12, @"the effect is copied on assignment");
    XCTAssertEqual(std::get<lightmorph::SDFOutputEffect>(model->effect()).minimum, -40);
    XCTAssertEqual(std::get<lightmorph::SDFOutputEffect>(model->effect()).maximum, 12);
    XCTAssertNotEqual(field.effect, field.effect, @"reading returns a new object");
    XCTAssertEqualObjects(field.effect, field.effect, @"equal to the effect in use");

    field.effect = nil;
    XCTAssertEqual([field.effect class], LightmorphSDFVisualizationEffect.class, @"nil restores the visualization");
    XCTAssertTrue(std::holds_alternative<lightmorph::SDFVisualizationEffect>(model->effect()));
}

- (void)testSDFEffectClassesMapToTheirKinds {
    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    const auto model = std::static_pointer_cast<lightmorph::SDFLayer>([field _cppLayer]);

    LightmorphSDFGlassDisplacementEffect *displacement = [LightmorphSDFGlassDisplacementEffect new];
    XCTAssertEqual(displacement.height, 20);
    XCTAssertEqual(displacement.curvature, 1);
    XCTAssertEqual(displacement.angle, 0);
    XCTAssertEqual(displacement.maskOffset, 0);
    displacement.height = 36;
    displacement.curvature = 0.5;
    displacement.angle = 0.25;
    displacement.maskOffset = -2;
    field.effect = displacement;
    XCTAssertEqual([field.effect class], LightmorphSDFGlassDisplacementEffect.class);
    XCTAssertEqualObjects(field.effect, displacement);
    const auto &displacementModel = std::get<lightmorph::SDFGlassDisplacementEffect>(model->effect());
    XCTAssertEqual(displacementModel.height, 36);
    XCTAssertEqual(displacementModel.curvature, 0.5);
    XCTAssertEqual(displacementModel.angle, 0.25);
    XCTAssertEqual(displacementModel.maskOffset, -2);

    LightmorphSDFKeyFillHighlightEffect *highlight = [LightmorphSDFKeyFillHighlightEffect new];
    const lightmorph::SDFKeyFillHighlightEffect defaults;
    XCTAssertTrue(LightmorphColorEqualToColor(highlight.keyColor, LightmorphColorMake(1, 1, 1, 1)));
    XCTAssertEqual(highlight.keyHeightScale, defaults.keyHeightScale);
    XCTAssertEqual(highlight.keyHeightOffset, defaults.keyHeightOffset);
    XCTAssertEqual(highlight.keySpreadScale, defaults.keySpreadScale);
    XCTAssertEqual(highlight.keySpreadOffset, defaults.keySpreadOffset);
    XCTAssertTrue(LightmorphColorEqualToColor(highlight.fillColor, LightmorphColorMake(1, 1, 1, 1)));
    XCTAssertEqual(highlight.fillHeightScale, defaults.fillHeightScale);
    XCTAssertEqual(highlight.fillHeightOffset, defaults.fillHeightOffset);
    XCTAssertEqual(highlight.fillSpreadScale, defaults.fillSpreadScale);
    XCTAssertEqual(highlight.fillSpreadOffset, defaults.fillSpreadOffset);
    XCTAssertEqual(highlight.keyHeight, 20);
    XCTAssertEqual(highlight.keyAngle, defaults.keyAngle);
    XCTAssertEqual(highlight.keySpread, defaults.keySpread);
    XCTAssertEqual(highlight.keyAmount, 0.5);
    XCTAssertEqual(highlight.fillHeight, 20);
    XCTAssertEqual(highlight.fillAngle, defaults.fillAngle);
    XCTAssertEqual(highlight.fillSpread, defaults.fillSpread);
    XCTAssertEqual(highlight.fillAmount, 0.5);
    XCTAssertEqual(highlight.diffuseHeightScale, 0);
    XCTAssertEqual(highlight.diffuseAmountScale, 0);
    XCTAssertEqual(highlight.diffuseSpreadScale, 0);
    XCTAssertEqual(highlight.curvature, 1);
    XCTAssertFalse(highlight.isGlobal);
    highlight.keyColor = LightmorphColorMake(0.25f, 0.5f, 0.75f, 1);
    highlight.keyHeight = 12;
    highlight.fillAmount = 0.125;
    highlight.diffuseSpreadScale = 2;
    highlight.global = YES;
    field.effect = highlight;
    XCTAssertEqual([field.effect class], LightmorphSDFKeyFillHighlightEffect.class);
    XCTAssertEqualObjects(field.effect, highlight);
    const auto &highlightModel = std::get<lightmorph::SDFKeyFillHighlightEffect>(model->effect());
    XCTAssertEqual(highlightModel.keyColor.red, 0.25f);
    XCTAssertEqual(highlightModel.keyHeight, 12);
    XCTAssertEqual(highlightModel.fillAmount, 0.125);
    XCTAssertEqual(highlightModel.diffuseSpreadScale, 2);
    XCTAssertTrue(highlightModel.global);

    field.effect = [LightmorphSDFVisualizationEffect new];
    XCTAssertEqual([field.effect class], LightmorphSDFVisualizationEffect.class);
    XCTAssertTrue(std::holds_alternative<lightmorph::SDFVisualizationEffect>(model->effect()));
    XCTAssertNotEqualObjects([LightmorphSDFOutputEffect new], [LightmorphSDFVisualizationEffect new], @"effects of different classes differ");
}

- (void)testValueTypesConvertFieldForField {
    LightmorphColorMatrixFilter *colorMatrix = [LightmorphColorMatrixFilter new];
    LightmorphColorMatrix matrix = {
        1, 2, 3, 4, 5,
        6, 7, 8, 9, 10,
        11, 12, 13, 14, 15,
        16, 17, 18, 19, 20,
    };
    colorMatrix.colorMatrix = matrix;
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(colorMatrix.colorMatrix, matrix));

    LightmorphColorAddFilter *colorAdd = [LightmorphColorAddFilter new];
    colorAdd.color = LightmorphColorMake(0.5f, 0.25f, 0.125f, 0.75f);
    XCTAssertTrue(LightmorphColorEqualToColor(colorAdd.color, LightmorphColorMake(0.5f, 0.25f, 0.125f, 0.75f)));
    LightmorphColorBrightnessFilter *brightness = [LightmorphColorBrightnessFilter new];
    brightness.amount = -0.375;
    XCTAssertEqual(brightness.amount, -0.375);
    LightmorphAlphaThresholdFilter *threshold = [LightmorphAlphaThresholdFilter new];
    threshold.amount = 0.625;
    threshold.color = LightmorphColorMake(0.2f, 0.4f, 0.6f, 0.8f);
    XCTAssertEqual(threshold.amount, 0.625);
    XCTAssertTrue(LightmorphColorEqualToColor(threshold.color, LightmorphColorMake(0.2f, 0.4f, 0.6f, 0.8f)));
    LightmorphAlphaSmoothThresholdFilter *smooth = [LightmorphAlphaSmoothThresholdFilter new];
    smooth.start = 0.125;
    smooth.end = 0.875;
    smooth.amount = 0.375;
    smooth.color = LightmorphColorMake(0.8f, 0.6f, 0.4f, 0.2f);
    XCTAssertEqual(smooth.start, 0.125);
    XCTAssertEqual(smooth.end, 0.875);
    XCTAssertEqual(smooth.amount, 0.375);
    XCTAssertTrue(LightmorphColorEqualToColor(smooth.color, LightmorphColorMake(0.8f, 0.6f, 0.4f, 0.2f)));
    LightmorphMultiplyColorFilter *multiply = [LightmorphMultiplyColorFilter new];
    multiply.color = LightmorphColorMake(0.1f, 0.3f, 0.5f, 0.7f);
    XCTAssertTrue(LightmorphColorEqualToColor(multiply.color, LightmorphColorMake(0.1f, 0.3f, 0.5f, 0.7f)));
    LightmorphVibrantColorMatrixFilter *vibrant = [LightmorphVibrantColorMatrixFilter new];
    vibrant.colorMatrix = matrix;
    vibrant.clampLimit = 1.25;
    vibrant.preservesHue = YES;
    XCTAssertFalse(vibrant.backdropAware);
    vibrant.backdropAware = YES;
    XCTAssertTrue(LightmorphColorMatrixEqualToMatrix(vibrant.colorMatrix, matrix));
    XCTAssertEqual(vibrant.clampLimit, 1.25);
    XCTAssertTrue(vibrant.preservesHue);
    XCTAssertTrue(vibrant.backdropAware);
    XCTAssertEqual(vibrant.sourceLayers.count, 0u);
    LightmorphLayer *mask = [LightmorphLayer new];
    LightmorphVariableBlurFilter *variableBlur = [LightmorphVariableBlurFilter new];
    XCTAssertEqual(variableBlur.radius, 8);
    XCTAssertEqual(variableBlur.inputMargin, 0, @"the blur reads only its input");
    XCTAssertFalse(variableBlur.normalizesEdges);
    XCTAssertFalse(variableBlur.fade);
    variableBlur.radius = 5.5;
    variableBlur.normalizesEdges = YES;
    variableBlur.fade = YES;
    variableBlur.mask = mask;
    XCTAssertEqual(variableBlur.radius, 5.5);
    XCTAssertEqual(variableBlur.inputMargin, 0);
    XCTAssertTrue(variableBlur.normalizesEdges);
    XCTAssertTrue(variableBlur.fade);
    XCTAssertEqual(variableBlur.mask, mask);
    XCTAssertEqualObjects(variableBlur.sourceLayers, @[ mask ]);
    XCTAssertTrue(CGRectEqualToRect([variableBlur outputBoundsForInputBounds:CGRectMake(1, 2, 3, 4)], CGRectMake(1, 2, 3, 4)), @"the output does not grow");
    variableBlur.radius = -2;
    XCTAssertEqual(variableBlur.radius, 0);
    variableBlur.mask = nil;
    XCTAssertNil(variableBlur.mask);
    XCTAssertEqual(variableBlur.sourceLayers.count, 0u);

    LightmorphGlassBackgroundFilter *glass = [LightmorphGlassBackgroundFilter new];
    LightmorphGlassOuterRefraction outer = {2, 3, {-4, 5}, 0.5};
    glass.outerRefraction = outer;
    XCTAssertEqual(glass.outerRefraction.amount, 2);
    XCTAssertEqual(glass.outerRefraction.height, 3);
    XCTAssertEqual(glass.outerRefraction.distances.start, -4);
    XCTAssertEqual(glass.outerRefraction.distances.end, 5);
    XCTAssertEqual(glass.outerRefraction.opacity, 0.5);
    LightmorphGlassBlur blur = {6, {-7, -6, -5, -4}, {0.1f, 0.2f, 0.3f, 0.4f}};
    glass.blur = blur;
    XCTAssertEqual(glass.blur.radius, 6);
    XCTAssertEqual(glass.blur.distances.third, -5);
    XCTAssertEqual(glass.blur.widths.fourth, 0.4f);
    LightmorphGlassFace face = {{0.9f, 0.1f, 1.1f}, {0.2f, 0.3f, 0.4f, 0.5f}, 0.75};
    glass.face = face;
    XCTAssertEqual(glass.face.colorTransfer.saturation, 1.1f);
    XCTAssertTrue(LightmorphColorEqualToColor(glass.face.fillColor, LightmorphColorMake(0.2f, 0.3f, 0.4f, 0.5f)));
    XCTAssertEqual(glass.face.opacity, 0.75);
    LightmorphGlassBleed bleed = {1, 2, 3, 0.25, {4, 5}, {0.6f, 0.7f, 0.8f}, false};
    glass.bleed = bleed;
    XCTAssertEqual(glass.bleed.blurRadius, 3);
    XCTAssertEqual(glass.bleed.opacity, 0.25);
    XCTAssertEqual(glass.bleed.distances.end, 5);
    XCTAssertEqual(glass.bleed.colorTransfer.black, 0.7f);
    XCTAssertFalse(glass.bleed.darkenBlend);
}

@end

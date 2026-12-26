//
//  Created by ktiays on 2026/9/7.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Shapes/LightmorphShapeLayer+Private.h"
#import "Bridge/Shapes/LightmorphPath+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphValueBridge.h"
#include "Scene/ShapeContent.h"
#include "Scene/ShapeLayer.h"

@implementation LightmorphShapeLayerContent

- (instancetype)initWithLayer:(LightmorphShapeLayer *)layer {
    return [self _initWithCppContent:lightmorph::contentForLayer([layer _cppLayer])];
}

@end

@implementation LightmorphShapeLayer {
    LightmorphShapeLayerContent *_shapeContent;
    LightmorphPathStrokeStyle *_strokeBridge;
}
- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::ShapeLayer>()];
}
- (instancetype)_initWithCppLayer:(std::shared_ptr<lightmorph::Layer>)layer {
    lightmorph::contentForLayer(layer);
    self = [super _initWithCppLayer:std::move(layer)];
    if (self) {
        _shapeContent = [[LightmorphShapeLayerContent alloc] initWithLayer:self];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(_contentDidChangeNotification:)
                                                     name:LightmorphLayerContentDidChangeNotification
                                                   object:_shapeContent];
    }
    return self;
}
- (lightmorph::ShapeLayer &)_shape {
    return *static_cast<lightmorph::ShapeLayer *>(_coreLayer.get());
}
- (id<LightmorphLayerContent>)content {
    return _shapeContent;
}
- (LightmorphPath *)path {
    const auto &data = [self _shape].pathData();
    return data ? [LightmorphPath _pathWithData:*data] : nil;
}
- (void)setPath:(LightmorphPath *)path {
    [self _shape].setPath(path ? std::optional<lightmorph::path::Data>([path _data]) : std::nullopt);
}
- (LightmorphPathFillRule)fillRule {
    return static_cast<LightmorphPathFillRule>([self _shape].fillRule());
}
- (void)setFillRule:(LightmorphPathFillRule)rule {
    [self _shape].setFillRule(static_cast<lightmorph::path::FillRule>(rule));
}
- (BOOL)fills {
    return [self _shape].fills();
}
- (void)setFills:(BOOL)fills {
    [self _shape].setFills(fills);
}
- (LightmorphColor)fillColor {
    return lightmorph::bridge::objcColor([self _shape].fillColor());
}
- (void)setFillColor:(LightmorphColor)color {
    [self _shape].setFillColor(lightmorph::bridge::cppColor(color));
}
- (LightmorphColor)strokeColor {
    return lightmorph::bridge::objcColor([self _shape].strokeColor());
}
- (void)setStrokeColor:(LightmorphColor)color {
    [self _shape].setStrokeColor(lightmorph::bridge::cppColor(color));
}
- (LightmorphPathStrokeStyle *)stroke {
    const auto &style = [self _shape].stroke();
    if (!style) {
        _strokeBridge = nil;
    } else if (!_strokeBridge || [_strokeBridge _style] != *style) {
        _strokeBridge = [[LightmorphPathStrokeStyle alloc] initWithWidth:style->width
                                                      lineJoin:static_cast<LightmorphPathLineJoin>(style->join)
                                                       lineCap:static_cast<LightmorphPathLineCap>(style->cap)
                                                    miterLimit:style->miterLimit];
    }
    return _strokeBridge;
}
- (void)setStroke:(LightmorphPathStrokeStyle *)stroke {
    if (self.stroke == stroke || [self.stroke isEqual:stroke]) {
        return;
    }
    _strokeBridge = [stroke copy];
    [self _shape].setStroke(stroke ? std::optional<lightmorph::path::StrokeStyle>([stroke _style]) : std::nullopt);
}
- (void)_contentDidChangeFromCore {
    [self _publishCoreContentChangeForContent:_shapeContent];
}
@end

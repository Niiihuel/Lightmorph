//
//  Created by ktiays on 2025/10/29.
//  Copyright (c) 2025 ktiays. All rights reserved.
//

#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/Filters/LightmorphFilterBridge.h"
#import "Bridge/Contents/LightmorphLayerContentBridge.h"
#import "Bridge/Contents/LightmorphLayerContent+Private.h"
#import "include/LightmorphSDFLayer.h"
#include "Scene/SDFLayer.h"
#import "include/LightmorphSDFElementLayer.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/PortalLayer.h"
#import "include/LightmorphPortalLayer.h"
#include "Scene/ShapeLayer.h"
#include "Scene/BackdropLayer.h"
#import "include/LightmorphBackdropLayer.h"
#include "Scene/GradientLayer.h"
#import "include/LightmorphGradientLayer.h"
#import "include/LightmorphShapeLayer.h"
#include "Metal/Geometry.h"
#import "Bridge/LightmorphValueBridge.h"
#import "Bridge/Shapes/LightmorphPath+Private.h"
#include "Bridge/DiagnosticSink.h"
#include <array>
#include <stdexcept>

static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Bottom) == LightmorphLayerContentGravityBottom);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::BottomLeft) == LightmorphLayerContentGravityBottomLeft);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::BottomRight) == LightmorphLayerContentGravityBottomRight);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Center) == LightmorphLayerContentGravityCenter);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Left) == LightmorphLayerContentGravityLeft);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Resize) == LightmorphLayerContentGravityResize);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::ResizeAspect) == LightmorphLayerContentGravityResizeAspect);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::ResizeAspectFill) == LightmorphLayerContentGravityResizeAspectFill);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Right) == LightmorphLayerContentGravityRight);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::Top) == LightmorphLayerContentGravityTop);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::TopLeft) == LightmorphLayerContentGravityTopLeft);
static_assert(static_cast<unsigned>(lightmorph::ContentGravity::TopRight) == LightmorphLayerContentGravityTopRight);

static_assert(static_cast<unsigned>(lightmorph::LayerProperty::None) == LightmorphLayerPropertyNone);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::Bounds) == LightmorphLayerPropertyBounds);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::Position) == LightmorphLayerPropertyPosition);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::AnchorPoint) == LightmorphLayerPropertyAnchorPoint);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::Transform) == LightmorphLayerPropertyTransform);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::Opacity) == LightmorphLayerPropertyOpacity);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::CornerRadii) == LightmorphLayerPropertyCornerRadii);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::CornerCurve) == LightmorphLayerPropertyCornerCurve);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::ClipToBounds) == LightmorphLayerPropertyClipToBounds);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::CompositesInParent) == LightmorphLayerPropertyCompositesInParent);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::CompositingMode) == LightmorphLayerPropertyCompositingMode);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::IsolatesCompositing) == LightmorphLayerPropertyIsolatesCompositing);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::ContentGravity) == LightmorphLayerPropertyContentGravity);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::MinificationFilter) == LightmorphLayerPropertyMinificationFilter);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::MagnificationFilter) == LightmorphLayerPropertyMagnificationFilter);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::MeshTransform) == LightmorphLayerPropertyMeshTransform);
static_assert(static_cast<unsigned>(lightmorph::ContentFilter::Linear) == LightmorphLayerContentFilterLinear);
static_assert(static_cast<unsigned>(lightmorph::ContentFilter::Nearest) == LightmorphLayerContentFilterNearest);
static_assert(static_cast<unsigned>(lightmorph::ContentFilter::Trilinear) == LightmorphLayerContentFilterTrilinear);
static_assert(static_cast<unsigned>(lightmorph::LayerProperty::All) == LightmorphLayerPropertyAll);

static NSString *_layerPointDescription(CGPoint point) {
    return [NSString stringWithFormat:@"CGPoint (x: %.2lf, y: %.2lf)", point.x, point.y];
}

static NSString *_layerRectDescription(CGRect rect) {
    return [NSString stringWithFormat:@"CGRect (x: %.2lf, y: %.2lf, width: %.2lf, height: %.2lf)", CGRectGetMinX(rect), CGRectGetMinY(rect), CGRectGetWidth(rect), CGRectGetHeight(rect)];
}

namespace {
struct LayerBridgeEntry {
    Class bridgeClass;
    bool (*matches)(const lightmorph::Layer &layer);
};

template <typename Model>
bool matchesLayer(const lightmorph::Layer &layer) {
    return dynamic_cast<const Model *>(&layer) != nullptr;
}

/// Most derived first: the first matching row wins. A plain `lightmorph::Layer` gets `LightmorphLayer`.
const std::array<LayerBridgeEntry, 6> &builtInLayers() {
    static const std::array<LayerBridgeEntry, 6> entries = {{
        {LightmorphPortalLayer.class, matchesLayer<lightmorph::PortalLayer>},
        {LightmorphBackdropLayer.class, matchesLayer<lightmorph::BackdropLayer>},
        {LightmorphShapeLayer.class, matchesLayer<lightmorph::ShapeLayer>},
        {LightmorphGradientLayer.class, matchesLayer<lightmorph::GradientLayer>},
        {LightmorphSDFLayer.class, matchesLayer<lightmorph::SDFLayer>},
        {LightmorphSDFElementLayer.class, matchesLayer<lightmorph::SDFElementLayer>},
    }};
    return entries;
}
} // namespace

// Wrapper identity is Apple bridge state; the authoritative hierarchy lives in C++.
static NSMapTable<NSValue *, LightmorphLayer *> *layerBridges() {
    static NSMapTable<NSValue *, LightmorphLayer *> *bridges;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        bridges = [NSMapTable strongToWeakObjectsMapTable];
    });
    return bridges;
}

@implementation LightmorphLayer {
    /// Requests made while no renderer was reachable; forwarded when the layer is attached.
    std::vector<LightmorphLayer *> _sublayerBridges;
    /// The mask's wrapper, retained as the sublayers' are.
    LightmorphLayer *_maskBridge;
    id<LightmorphLayerContent> _content;
    std::weak_ptr<lightmorph::LayerContent> _contentBridgeCore;
    NSArray<id<LightmorphFilter>> *_filters;
    BOOL _publishingCoreContentChange;
    CGColorRef _shadowColorBridge;
    std::optional<lightmorph::Color> _shadowColorBridgeValue;
}

- (void)matchProperties:(LightmorphLayerProperty)properties fromLayer:(LightmorphLayer *)source {
    try {
        _coreLayer->setPropertyMatch(source ? [source _cppLayer] : nullptr, static_cast<lightmorph::LayerProperty>(properties));
    } catch (const std::invalid_argument &error) {
        [NSException raise:NSInvalidArgumentException format:@"%s", error.what()];
    }
}

- (void)removePropertyMatches:(LightmorphLayerProperty)properties {
    try {
        _coreLayer->removePropertyMatches(static_cast<lightmorph::LayerProperty>(properties));
    } catch (const std::invalid_argument &error) {
        [NSException raise:NSInvalidArgumentException format:@"%s", error.what()];
    }
}

- (LightmorphLayer *)propertyMatchSource:(LightmorphLayerProperty)property {
    try {
        return [LightmorphLayer _bridgeForCppLayer:_coreLayer->propertyMatchSource(static_cast<lightmorph::LayerProperty>(property))];
    } catch (const std::invalid_argument &error) {
        [NSException raise:NSInvalidArgumentException format:@"%s", error.what()];
        return nil;
    }
}

- (instancetype)init {
    return [self _initWithCppLayer:std::make_shared<lightmorph::Layer>()];
}

+ (LightmorphLayer *)_existingBridgeForCppLayer:(const lightmorph::Layer *)layer {
    NSMapTable *bridges = layerBridges();
    @synchronized (bridges) {
        return [bridges objectForKey:[NSValue valueWithPointer:layer]];
    }
}

+ (LightmorphLayer *)_bridgeForCppLayer:(std::shared_ptr<lightmorph::Layer>)layer {
    if (!layer) {
        return nil;
    }
    NSMapTable *bridges = layerBridges();
    @synchronized (bridges) {
        LightmorphLayer *bridge = [bridges objectForKey:[NSValue valueWithPointer:layer.get()]];
        if (bridge) {
            return bridge;
        }
        Class bridgeClass = LightmorphLayer.class;
        for (const auto &entry : builtInLayers()) {
            if (entry.matches(*layer)) {
                bridgeClass = entry.bridgeClass;
                break;
            }
        }
        return [[bridgeClass alloc] _initWithCppLayer:std::move(layer)];
    }
}

- (instancetype)_initWithCppLayer:(std::shared_ptr<lightmorph::Layer>)layer {
    self = [super init];
    if (self) {
        lightmorph::bridge::installSystemLogSink();
        _coreLayer = std::move(layer);
        NSMapTable *bridges = layerBridges();
        @synchronized (bridges) {
            [bridges setObject:self forKey:[NSValue valueWithPointer:_coreLayer.get()]];
        }
        __weak LightmorphLayer *weakSelf = self;
        _coreLayer->addChangeObserver((__bridge const void *)self, [weakSelf](lightmorph::LayerChange change) {
            LightmorphLayer *bridge = weakSelf;
            if (!bridge) {
                return;
            }
            if (change == lightmorph::LayerChange::Content) {
                [bridge _contentDidChangeFromCore];
                return;
            }
            if (change == lightmorph::LayerChange::Filters) {
                const auto &filters = bridge->_coreLayer->filters();
                bool matches = bridge->_filters.count == filters.size();
                for (size_t index = 0; matches && index < filters.size(); ++index) {
                    matches = bridge->_filters[index] == lightmorph::bridge::filterBridge(filters[index]);
                }
                if (!matches) {
                    bridge->_filters = nil;
                }
            }
            if (change == lightmorph::LayerChange::Hierarchy) {
                [bridge _updateSublayerBridges];
            }
        });
        [self _updateSublayerBridges];
    }
    return self;
}

- (void)_updateSublayerBridges {
    std::vector<LightmorphLayer *> bridges;
    for (const auto &child : _coreLayer->sublayers()) {
        bridges.push_back([LightmorphLayer _bridgeForCppLayer:child]);
    }
    _sublayerBridges = std::move(bridges);
    const auto &mask = _coreLayer->mask();
    _maskBridge = mask ? [LightmorphLayer _bridgeForCppLayer:mask] : nil;
}

- (const std::vector<LightmorphLayer *> &)_sublayers {
    return _sublayerBridges;
}

- (std::shared_ptr<lightmorph::Layer>)_cppLayer {
    return _coreLayer;
}

- (void)dealloc {
    CGColorRelease(_shadowColorBridge);
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    NSMapTable *bridges = layerBridges();
    @synchronized (bridges) {
        LightmorphLayer *current = [bridges objectForKey:[NSValue valueWithPointer:_coreLayer.get()]];
        if (!current || current == self) {
            [bridges removeObjectForKey:[NSValue valueWithPointer:_coreLayer.get()]];
        }
    }
    _coreLayer->removeChangeObserver((__bridge const void *)self);
}

- (NSString *)description {
    NSMutableArray *components = [NSMutableArray array];
    auto addressInfo = [NSString stringWithFormat:@"%@: %p", NSStringFromClass([self class]), self];
    [components addObject:addressInfo];
    if (self.name != nil) {
        auto nameInfo = [NSString stringWithFormat:@"name: \"%@\"", self.name];
        [components addObject:nameInfo];
    }
    auto frameInfo = [NSString stringWithFormat:@"frame: %@", _layerRectDescription(self.frame)];
    [components addObject:frameInfo];

    auto positionInfo = [NSString stringWithFormat:@"position: %@", _layerPointDescription(self.position)];
    [components addObject:positionInfo];

    auto boundsInfo = [NSString stringWithFormat:@"bounds: %@", _layerRectDescription(self.bounds)];
    [components addObject:boundsInfo];

    if (_content != nil) {
        auto contentInfo = [NSString stringWithFormat:@"content: %@", _content];
        [components addObject:contentInfo];
    }

    return [NSString stringWithFormat:@"<%@>", [components componentsJoinedByString:@"; "]];
}

- (id<LightmorphLayerContent>)content {
    _content = lightmorph::bridge::contentBridge(_coreLayer->content());
    _contentBridgeCore = _coreLayer->content();
    return _content;
}

- (NSString *)name {
    const auto &name = _coreLayer->name();
    return name ? [[NSString alloc] initWithBytes:name->data() length:name->size() encoding:NSUTF8StringEncoding] : nil;
}

- (void)setName:(NSString *)name {
    _coreLayer->setName(name ? std::optional<std::string>(std::string(name.UTF8String, [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding])) : std::nullopt);
}

- (void)setContent:(id<LightmorphLayerContent>)content {
    if (self.content == content) {
        return;
    }
    const auto native = lightmorph::bridge::content(content);
    try {
        _coreLayer->setContent(native);
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
    _content = content;
    _contentBridgeCore = native;
}

- (NSArray<id<LightmorphFilter>> *)filters {
    const auto &filters = _coreLayer->filters();
    bool matches = _filters.count == filters.size();
    for (size_t index = 0; matches && index < filters.size(); ++index) {
        matches = _filters[index] == lightmorph::bridge::filterBridge(filters[index]);
    }
    if (!matches) {
        NSMutableArray *values = [NSMutableArray arrayWithCapacity:filters.size()];
        for (const auto &filter : filters) {
            id<LightmorphFilter> bridge = lightmorph::bridge::filterBridge(filter);
            if (bridge) {
                [values addObject:bridge];
            }
        }
        _filters = [values copy];
    }
    return _filters;
}

- (void)setFilters:(NSArray<id<LightmorphFilter>> *)filters {
    _filters = [filters copy];
    std::vector<std::shared_ptr<lightmorph::Filter>> values;
    for (id<LightmorphFilter> filter in _filters) {
        values.push_back(lightmorph::bridge::filter(filter));
    }
    _coreLayer->setFilters(std::move(values));
}

- (BOOL)compositesInParent {
    return _coreLayer->compositesInParent();
}

- (void)setCompositesInParent:(BOOL)value {
    _coreLayer->setCompositesInParent(value);
}

- (LightmorphCompositingMode)compositingMode {
    switch (_coreLayer->compositingMode()) {
        case lightmorph::CompositingMode::SourceOver:
            return LightmorphCompositingModeSourceOver;
        case lightmorph::CompositingMode::DestinationOut:
            return LightmorphCompositingModeDestinationOut;
        case lightmorph::CompositingMode::DestinationIn:
            return LightmorphCompositingModeDestinationIn;
        case lightmorph::CompositingMode::Multiply:
            return LightmorphCompositingModeMultiply;
    }
}

- (void)setCompositingMode:(LightmorphCompositingMode)mode {
    switch (mode) {
        case LightmorphCompositingModeSourceOver:
            _coreLayer->setCompositingMode(lightmorph::CompositingMode::SourceOver);
            break;
        case LightmorphCompositingModeDestinationOut:
            _coreLayer->setCompositingMode(lightmorph::CompositingMode::DestinationOut);
            break;
        case LightmorphCompositingModeDestinationIn:
            _coreLayer->setCompositingMode(lightmorph::CompositingMode::DestinationIn);
            break;
        case LightmorphCompositingModeMultiply:
            _coreLayer->setCompositingMode(lightmorph::CompositingMode::Multiply);
            break;
        default:
            [NSException raise:NSInvalidArgumentException format:@"Invalid compositing mode"];
    }
}

- (BOOL)isolatesCompositing {
    return _coreLayer->isolatesCompositing();
}

- (void)setIsolatesCompositing:(BOOL)isolates {
    _coreLayer->setIsolatesCompositing(isolates);
}

- (BOOL)allowsGroupBlending {
    return _coreLayer->allowsGroupBlending();
}

- (void)setAllowsGroupBlending:(BOOL)allowsGroupBlending {
    _coreLayer->setAllowsGroupBlending(allowsGroupBlending);
}

- (LightmorphLayer *)mask {
    const auto &mask = _coreLayer->mask();
    return mask ? [LightmorphLayer _bridgeForCppLayer:mask] : nil;
}

- (void)setMask:(LightmorphLayer *)mask {
    try {
        _coreLayer->setMask(mask ? mask->_coreLayer : nullptr);
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
}

- (BOOL)invertsMask {
    return _coreLayer->invertsMask();
}

- (void)setInvertsMask:(BOOL)inverts {
    _coreLayer->setInvertsMask(inverts);
}

- (CGFloat)opacity {
    return _coreLayer->opacity();
}

- (void)setOpacity:(CGFloat)opacity {
    _coreLayer->setOpacity(opacity);
}

- (float)shadowOpacity {
    return _coreLayer->shadowOpacity();
}

- (void)setShadowOpacity:(float)value {
    _coreLayer->setShadowOpacity(value);
}

- (CGColorRef)shadowColor {
    const auto &value = _coreLayer->shadowColor();
    if (value == _shadowColorBridgeValue) {
        return _shadowColorBridge;
    }
    _shadowColorBridgeValue = value;
    CGColorRelease(_shadowColorBridge);
    _shadowColorBridge = nullptr;
    if (const auto &color = _coreLayer->shadowColor()) {
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
        const CGFloat components[] = {color->red, color->green, color->blue, color->alpha};
        _shadowColorBridge = CGColorCreate(space, components);
        CGColorSpaceRelease(space);
    }
    return _shadowColorBridge;
}

- (void)setShadowColor:(CGColorRef)value {
    if (!value) {
        _coreLayer->setShadowColor(std::nullopt);
        return;
    }
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
    CGColorRef converted =
        CGColorCreateCopyByMatchingToColorSpace(space, kCGRenderingIntentDefault, value, nullptr);
    CGColorSpaceRelease(space);
    if (converted) {
        const CGFloat *components = CGColorGetComponents(converted);
        _coreLayer->setShadowColor(
            lightmorph::Color{(float)components[0], (float)components[1], (float)components[2], (float)components[3]}
        );
        CGColorRelease(converted);
    }
}

- (CGSize)shadowOffset {
    const auto value = _coreLayer->shadowOffset();
    return CGSizeMake(value.x, value.y);
}

- (void)setShadowOffset:(CGSize)value {
    _coreLayer->setShadowOffset({value.width, value.height});
}

- (CGFloat)shadowRadius {
    return _coreLayer->shadowRadius();
}

- (void)setShadowRadius:(CGFloat)value {
    _coreLayer->setShadowRadius(value);
}

- (LightmorphPath *)shadowPath {
    const auto &data = _coreLayer->shadowPath();
    return data ? [LightmorphPath _pathWithData:*data] : nil;
}

- (void)setShadowPath:(LightmorphPath *)value {
    _coreLayer->setShadowPath(value ? std::optional<lightmorph::path::Data>{[value _data]} : std::nullopt);
}

- (BOOL)shadowPathIsBounds {
    return _coreLayer->shadowPathIsBounds();
}

- (void)setShadowPathIsBounds:(BOOL)value {
    _coreLayer->setShadowPathIsBounds(value);
}

- (BOOL)invertsShadow {
    return _coreLayer->invertsShadow();
}

- (void)setInvertsShadow:(BOOL)value {
    _coreLayer->setInvertsShadow(value);
}

- (BOOL)punchoutShadow {
    return _coreLayer->punchoutShadow();
}

- (void)setPunchoutShadow:(BOOL)value {
    _coreLayer->setPunchoutShadow(value);
}

- (CGFloat)contentsScale {
    return _coreLayer->contentsScale();
}

- (void)setContentsScale:(CGFloat)value {
    _coreLayer->setContentsScale(value);
}

- (void)_contentDidChangeNotification:(NSNotification *)notification {
    if (_publishingCoreContentChange) {
        // The engine raised this change itself; only the wrapper state needs refreshing.
        [self _refreshContentBridge];
        return;
    }
    if ([notification.userInfo[LightmorphContentLayoutOnlyKey] boolValue]) {
        [self _setNeedsLayout];
    } else {
        [self _setNeedsContentUpdate];
    }
}

- (void)addSublayer:(__kindof LightmorphLayer *)sublayer {
    try {
        _coreLayer->addSublayer(sublayer ? sublayer->_coreLayer : nullptr);
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
}

- (LightmorphLayer *)superlayer {
    auto *parent = _coreLayer->superlayer();
    return parent ? [LightmorphLayer _bridgeForCppLayer:parent->shared_from_this()] : nil;
}

- (void)removeFromSuperlayer {
    _coreLayer->removeFromSuperlayer();
}

- (void)setBounds:(CGRect)bounds {
    if (CGRectEqualToRect(self.bounds, bounds)) {
        return;
    }
    _coreLayer->setBounds(lightmorph::metal::rect(bounds));
}

- (CGRect)bounds {
    const auto &bounds = _coreLayer->bounds();
    return CGRectMake(bounds.origin.x, bounds.origin.y, bounds.size.width, bounds.size.height);
}

- (CGPoint)position {
    const auto position = _coreLayer->position();
    return CGPointMake(position.x, position.y);
}

- (void)setPosition:(CGPoint)position {
    _coreLayer->setPosition({position.x, position.y});
}

- (void)setFrame:(CGRect)frame {
    try {
        _coreLayer->setFrame(lightmorph::metal::rect(frame));
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
}

- (CGRect)frame {
    return lightmorph::metal::frameForLayer(*_coreLayer);
}

- (CGPoint)anchorPoint {
    const auto anchorPoint = _coreLayer->anchorPoint();
    return CGPointMake(anchorPoint.x, anchorPoint.y);
}

- (void)setAnchorPoint:(CGPoint)anchorPoint {
    try {
        _coreLayer->setAnchorPoint({anchorPoint.x, anchorPoint.y});
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
}

- (BOOL)flipsHorizontalAxis {
    return _coreLayer->flipsHorizontalAxis();
}

- (void)setFlipsHorizontalAxis:(BOOL)flipsHorizontalAxis {
    _coreLayer->setFlipsHorizontalAxis(flipsHorizontalAxis);
}

- (BOOL)allowsEdgeAntialiasing {
    return _coreLayer->allowsEdgeAntialiasing();
}

- (void)setAllowsEdgeAntialiasing:(BOOL)allowsEdgeAntialiasing {
    _coreLayer->setAllowsEdgeAntialiasing(allowsEdgeAntialiasing);
}

- (unsigned int)edgeAntialiasingMask {
    return _coreLayer->edgeAntialiasingMask();
}

- (void)setEdgeAntialiasingMask:(unsigned int)edgeAntialiasingMask {
    _coreLayer->setEdgeAntialiasingMask(static_cast<uint8_t>(edgeAntialiasingMask & 15u));
}

- (CATransform3D)transform {
    return lightmorph::bridge::objcTransform3D(_coreLayer->transform());
}

- (void)setTransform:(CATransform3D)transform {
    try {
        _coreLayer->setTransform(lightmorph::bridge::cppTransform3D(transform));
    } catch (const std::invalid_argument &error) {
        @throw [NSException exceptionWithName:NSInvalidArgumentException reason:@(error.what()) userInfo:nil];
    }
}

- (LightmorphLayerContentGravity)contentGravity {
    return static_cast<LightmorphLayerContentGravity>(_coreLayer->contentGravity());
}

- (void)setContentGravity:(LightmorphLayerContentGravity)contentGravity {
    _coreLayer->setContentGravity(static_cast<lightmorph::ContentGravity>(contentGravity));
}

- (LightmorphLayerContentFilter)minificationFilter {
    return static_cast<LightmorphLayerContentFilter>(_coreLayer->minificationFilter());
}

- (void)setMinificationFilter:(LightmorphLayerContentFilter)minificationFilter {
    _coreLayer->setMinificationFilter(static_cast<lightmorph::ContentFilter>(minificationFilter));
}

- (LightmorphLayerContentFilter)magnificationFilter {
    return static_cast<LightmorphLayerContentFilter>(_coreLayer->magnificationFilter());
}

- (void)setMagnificationFilter:(LightmorphLayerContentFilter)magnificationFilter {
    _coreLayer->setMagnificationFilter(static_cast<lightmorph::ContentFilter>(magnificationFilter));
}

- (LightmorphCornerRadii)cornerRadii {
    return lightmorph::bridge::objcCornerRadii(_coreLayer->cornerRadii());
}

- (void)setCornerRadii:(LightmorphCornerRadii)radii {
    const auto value = lightmorph::bridge::cppCornerRadii(radii);
    if (!value.isValid()) {
        [NSException raise:NSInvalidArgumentException format:@"corner radii must be finite and nonnegative"];
    }
    _coreLayer->setCornerRadii(value);
}

- (CGFloat)cornerRadius {
    return _coreLayer->cornerRadius();
}

- (void)setCornerRadius:(CGFloat)radius {
    if (!std::isfinite(radius) || radius < 0) {
        [NSException raise:NSInvalidArgumentException format:@"corner radius must be finite and nonnegative"];
    }
    _coreLayer->setCornerRadius(radius);
}

- (LightmorphCornerCurve)cornerCurve {
    return _coreLayer->cornerCurve() == lightmorph::CornerCurve::Continuous ? LightmorphCornerCurveContinuous : LightmorphCornerCurveCircular;
}

- (void)setCornerCurve:(LightmorphCornerCurve)curve {
    if (curve != LightmorphCornerCurveCircular && curve != LightmorphCornerCurveContinuous) {
        [NSException raise:NSInvalidArgumentException format:@"invalid corner curve"];
    }
    _coreLayer->setCornerCurve(curve == LightmorphCornerCurveContinuous ? lightmorph::CornerCurve::Continuous : lightmorph::CornerCurve::Circular);
}

- (BOOL)clipToBounds {
    return _coreLayer->clipToBounds();
}

- (void)setClipToBounds:(BOOL)clipToBounds {
    _coreLayer->setClipToBounds(clipToBounds);
}

- (void)setNeedsRedraw {
    _coreLayer->setNeedsRedraw();
}

- (void)_setNeedsLayout {
    [self setNeedsRedraw];
}

- (void)_setNeedsContentUpdate {
    _coreLayer->setNeedsContentUpdate();
}

- (void)_contentDidChangeFromCore {
    [self _refreshContentBridge];
}

- (void)_refreshContentBridge {
    if (!_coreLayer->content() || _contentBridgeCore.lock() != _coreLayer->content()) {
        _content = nil;
        _contentBridgeCore.reset();
    }
}

- (void)_publishCoreContentChangeForContent:(id<LightmorphLayerContent>)content {
    const BOOL wasPublishing = _publishingCoreContentChange;
    _publishingCoreContentChange = YES;
    @try {
        [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphLayerContentDidChangeNotification object:content];
    } @finally {
        _publishingCoreContentChange = wasPublishing;
    }
}

@end

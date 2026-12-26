//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Filters/LightmorphFilterBridge.h"
#import "Bridge/LightmorphContentEncodingBridge.h"
#import "Bridge/Filters/LightmorphFilter+Private.h"
#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphLayerRenderContent+Private.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphVariableBlurFilter.h"
#import "include/LightmorphColorMatrixFilter.h"
#import "include/LightmorphColorAddFilter.h"
#import "include/LightmorphColorBrightnessFilter.h"
#import "include/LightmorphAlphaThresholdFilter.h"
#import "include/LightmorphAlphaSmoothThresholdFilter.h"
#import "include/LightmorphChromaticAberrationFilter.h"
#import "include/LightmorphMultiplyColorFilter.h"
#import "include/LightmorphLuminanceCurveMapFilter.h"
#import "include/LightmorphOpacityPairFilter.h"
#import "include/LightmorphVibrantColorMatrixFilter.h"
#import "include/LightmorphGlassBackgroundFilter.h"
#include "Metal/Filters/FilterRegistry.h"
#include "Metal/TaskRecorder.h"
#include "Metal/Geometry.h"
#include "Scene/BlurFilter.h"
#include "Scene/VariableBlurFilter.h"
#include "Scene/ColorMatrixFilter.h"
#include "Scene/ColorAddFilter.h"
#include "Scene/ColorBrightnessFilter.h"
#include "Scene/AlphaThresholdFilter.h"
#include "Scene/AlphaSmoothThresholdFilter.h"
#include "Scene/ChromaticAberrationFilter.h"
#include "Scene/MultiplyColorFilter.h"
#include "Scene/LuminanceCurveMapFilter.h"
#include "Scene/OpacityPairFilter.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include "Scene/GlassBackgroundFilter.h"
#include "Scene/DisplacementMapFilter.h"
#import "include/LightmorphDisplacementMapFilter.h"
#include "Scene/GlassForegroundFilter.h"
#import "include/LightmorphGlassForegroundFilter.h"
#include "Scene/LuminanceColorMapFilter.h"
#import "include/LightmorphLuminanceColorMapFilter.h"
#include <array>

namespace lightmorph::bridge {
namespace {
NSMapTable<NSValue *, id<LightmorphFilter>> *bridges() {
    static NSMapTable *values;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        values = [NSMapTable strongToWeakObjectsMapTable];
    });
    return values;
}

/// The model of an external Objective-C filter: parameters, bounds and invalidation
/// forwarded to the object. Execution belongs to `AppleFilterPass`.
///
/// A copy (a scene commit's render copy) shares the object, whose parameters live on the owning
/// thread, so it is only drawn by synchronous commits; only its source layers are frozen, as
/// reference slots that resolve to render copies.
class AppleFilter : public lightmorph::Filter {
public:
    explicit AppleFilter(id<LightmorphFilter> value) : value_(value) {
        observer_ = [[NSNotificationCenter defaultCenter] addObserverForName:LightmorphFilterDidChangeNotification object:value queue:nil usingBlock:^(NSNotification *) {
            didChange();
        }];
    }
    AppleFilter(const AppleFilter &other) : Filter(other), value_(other.value_), sources_(other.sources_), copied_(true) {}
    ~AppleFilter() override {
        if (observer_) {
            [[NSNotificationCenter defaultCenter] removeObserver:observer_];
        }
    }
    std::shared_ptr<Filter> makeCopy() const override { return std::make_shared<AppleFilter>(*this); }
    void copyParameters(const Filter &source) override { sources_ = static_cast<const AppleFilter &>(source).sources_; }
    std::vector<std::shared_ptr<Layer>> referencedLayers() const override { return copied_ ? sources_ : objectSourceLayers(); }
    void setReferencedLayers(const std::vector<std::shared_ptr<Layer>> &layers) override { sources_ = layers; }
    id<LightmorphFilter> bridge() const { return value_; }
    bool isCopy() const { return copied_; }
    /// A copy's source slots, in the order of the object's `sourceLayers`.
    const std::vector<std::shared_ptr<Layer>> &copiedSources() const { return sources_; }
    std::vector<std::shared_ptr<Layer>> sourceLayers() const override {
        if (!copied_) {
            return objectSourceLayers();
        }
        std::vector<std::shared_ptr<Layer>> result;
        for (const auto &layer : sources_) {
            if (layer) {
                result.push_back(layer);
            }
        }
        return result;
    }
    double inputMargin() const override {
        return [value_ respondsToSelector:@selector(inputMargin)] ? [value_ inputMargin] : 0;
    }
    Rect outputBounds(Rect bounds) const override {
        return [value_ respondsToSelector:@selector(outputBoundsForInputBounds:)] ? metal::rect([value_ outputBoundsForInputBounds:metal::rect(bounds)]) : bounds;
    }
private:
    std::vector<std::shared_ptr<Layer>> objectSourceLayers() const {
        std::vector<std::shared_ptr<Layer>> result;
        if ([value_ respondsToSelector:@selector(sourceLayers)]) {
            for (LightmorphLayer *layer in [value_ sourceLayers]) {
                result.push_back([layer _cppLayer]);
            }
        }
        return result;
    }

    id<LightmorphFilter> value_;
    id observer_;
    std::vector<std::shared_ptr<Layer>> sources_;
    bool copied_ = false;
};

/// The pass of an external Objective-C filter: `applyWithInputs:context:` with the render context
/// copied in and out, so the callback's context mutations reach the renderer. The pass references
/// the model, which owns the Objective-C object.
class AppleFilterPass : public metal::FilterPass {
public:
    explicit AppleFilterPass(const AppleFilter &filter) : filter_(filter) {}
    std::optional<metal::FilterOutput> apply(const metal::FilterInputs &inputs, metal::RenderContext &context) override {
        // The object encodes into the command buffer itself: the frame's earlier work is encoded
        // first, and what the renderer encodes for it meanwhile is encoded as it asks.
        const metal::TaskRecordingSuspension suspension;
        const metal::RenderPassTask openOnEntry = context.currentRenderTask;
        LightmorphLayerRenderContent *result = inputs.result ? [[LightmorphLayerRenderContent alloc] _initWithCppContent:inputs.result] : nil;
        LightmorphFilterInputs *arguments = [[LightmorphFilterInputs alloc] initWithResult:result];
        [arguments _cppFilterInputs] = inputs;
        if (filter_.isCopy() && [filter_.bridge() respondsToSelector:@selector(sourceLayers)]) {
            // The object names its sources by their models; the renderer drew their render copies.
            NSArray<LightmorphLayer *> *models = [filter_.bridge() sourceLayers];
            const auto &copies = filter_.copiedSources();
            auto &translated = [arguments _cppFilterInputs];
            for (NSUInteger index = 0; index < models.count && index < copies.size(); ++index) {
                if (auto source = inputs.sourceForLayer(copies[index])) {
                    translated.sources[[models[index] _cppLayer]] = source;
                }
            }
        }
        LightmorphRenderContext *pass = [LightmorphRenderContext _contextWithCppContext:context];
        LightmorphFilterOutput *output = [filter_.bridge() applyWithInputs:arguments context:pass];
        context = [pass _cppRenderContext];
        metal::endRenderPassLeftOpenByCallback(context, openOnEntry, "an external filter's apply", openPassGate_);
        return output ? std::optional<metal::FilterOutput>({context.surface(output.texture), cppEncoding(output.encoding)}) : std::nullopt;
    }
private:
    const AppleFilter &filter_;
    DiagnosticGate openPassGate_;
};

std::unique_ptr<metal::FilterPass> createAppleFilterPass(const lightmorph::Filter &filter) {
    return std::make_unique<AppleFilterPass>(static_cast<const AppleFilter &>(filter));
}

void registerAppleFilterPass() {
    static const bool registered = [] {
        // The Objective-C filter is shared with its copies and read while encoding.
        metal::registerFilterPassFactory(
            {.matches = metal::matchesFilter<AppleFilter>, .create = createAppleFilterPass, .frozenInput = false}
        );
        return true;
    }();
    (void)registered;
}

struct FilterBridgeEntry {
    Class bridgeClass;
    bool (*matches)(const lightmorph::Filter &filter);
};

/// Adding a built-in filter: its Core header, one row here, and one row in the Metal filter registry.
const std::array<FilterBridgeEntry, 16> &builtInFilters() {
    static const std::array<FilterBridgeEntry, 16> entries = {{
        {LightmorphGlassForegroundFilter.class, metal::matchesFilter<lightmorph::GlassForegroundFilter>},
        {LightmorphDisplacementMapFilter.class, metal::matchesFilter<lightmorph::DisplacementMapFilter>},
        {LightmorphBlurFilter.class, metal::matchesFilter<lightmorph::BlurFilter>},
        {LightmorphVariableBlurFilter.class, metal::matchesFilter<lightmorph::VariableBlurFilter>},
        {LightmorphColorMatrixFilter.class, metal::matchesFilter<lightmorph::ColorMatrixFilter>},
        {LightmorphColorAddFilter.class, metal::matchesFilter<lightmorph::ColorAddFilter>},
        {LightmorphColorBrightnessFilter.class, metal::matchesFilter<lightmorph::ColorBrightnessFilter>},
        {LightmorphAlphaThresholdFilter.class, metal::matchesFilter<lightmorph::AlphaThresholdFilter>},
        {LightmorphAlphaSmoothThresholdFilter.class, metal::matchesFilter<lightmorph::AlphaSmoothThresholdFilter>},
        {LightmorphMultiplyColorFilter.class, metal::matchesFilter<lightmorph::MultiplyColorFilter>},
        {LightmorphLuminanceCurveMapFilter.class, metal::matchesFilter<lightmorph::LuminanceCurveMapFilter>},
        {LightmorphLuminanceColorMapFilter.class, metal::matchesFilter<lightmorph::LuminanceColorMapFilter>},
        {LightmorphChromaticAberrationFilter.class, metal::matchesFilter<lightmorph::ChromaticAberrationFilter>},
        {LightmorphOpacityPairFilter.class, metal::matchesFilter<lightmorph::OpacityPairFilter>},
        {LightmorphVibrantColorMatrixFilter.class, metal::matchesFilter<lightmorph::VibrantColorMatrixFilter>},
        {LightmorphGlassBackgroundFilter.class, metal::matchesFilter<lightmorph::GlassBackgroundFilter>},
    }};
    return entries;
}
} // namespace

// Exact classes only: a subclass overriding `applyWithInputs:` keeps its own behavior through the
// external path.
bool isBuiltInFilter(id<LightmorphFilter> value) {
    Class type = [value class];
    for (const auto &entry : builtInFilters()) {
        if (entry.bridgeClass == type) {
            return true;
        }
    }
    return false;
}

void registerFilterBridge(id<LightmorphFilter> bridge, const lightmorph::Filter *value) {
    @synchronized (bridges()) {
        [bridges() setObject:bridge forKey:[NSValue valueWithPointer:value]];
    }
}

void unregisterFilterBridge(const lightmorph::Filter *value, id bridge) {
    @synchronized (bridges()) {
        id current = [bridges() objectForKey:[NSValue valueWithPointer:value]];
        if (!current || current == bridge) {
            [bridges() removeObjectForKey:[NSValue valueWithPointer:value]];
        }
    }
}

std::shared_ptr<lightmorph::Filter> filter(id<LightmorphFilter> value) {
    if (!value) {
        return nullptr;
    }
    if (isBuiltInFilter(value)) {
        return [(LightmorphBuiltInFilter *)value _cppFilter];
    }
    registerAppleFilterPass();
    return std::make_shared<AppleFilter>(value);
}

id<LightmorphFilter> filterBridge(std::shared_ptr<lightmorph::Filter> value) {
    if (!value) {
        return nil;
    }
    if (auto external = std::dynamic_pointer_cast<AppleFilter>(value)) {
        return external->bridge();
    }
    @synchronized (bridges()) {
        id<LightmorphFilter> existing = [bridges() objectForKey:[NSValue valueWithPointer:value.get()]];
        if (existing) {
            return existing;
        }
        for (const auto &entry : builtInFilters()) {
            if (entry.matches(*value)) {
                return [(LightmorphBuiltInFilter *)[entry.bridgeClass alloc] _initWithCppFilter:value];
            }
        }
        return nil;
    }
}
} // namespace lightmorph::bridge

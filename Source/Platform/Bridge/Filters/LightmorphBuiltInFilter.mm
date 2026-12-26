//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "Bridge/Filters/LightmorphBuiltInFilter+Private.h"
#import "Bridge/Filters/LightmorphFilter+Private.h"
#import "Bridge/Filters/LightmorphFilterBridge.h"
#import "Bridge/LightmorphLayer+Private.h"
#import "Bridge/LightmorphRenderContext+Private.h"
#include "Metal/Filters/FilterPass.h"
#include "Metal/Filters/FilterRegistry.h"
#include "Metal/Filters/ColorMatrixNode.h"
#include "Rendering/FilterChain.h"

@implementation LightmorphBuiltInFilter {
    std::shared_ptr<lightmorph::Filter> _filter;
    /// The pass behind the direct `applyWithInputs:context:` call; the renderer executes the
    /// filter through its own pass.
    std::unique_ptr<lightmorph::metal::FilterPass> _pass;
}

- (instancetype)init {
    [NSException raise:NSInvalidArgumentException format:@"%@ cannot be instantiated; use a concrete built-in filter", self.class];
    return nil;
}

- (instancetype)_initWithCppFilter:(std::shared_ptr<lightmorph::Filter>)filter {
    self = [super init];
    if (self) {
        _filter = std::move(filter);
        lightmorph::bridge::registerFilterBridge(self, _filter.get());
        __weak LightmorphBuiltInFilter *weakSelf = self;
        _filter->addChangeObserver((__bridge const void *)self, [weakSelf]() {
            LightmorphBuiltInFilter *bridge = weakSelf;
            if (bridge) {
                [[NSNotificationCenter defaultCenter] postNotificationName:LightmorphFilterDidChangeNotification object:bridge];
            }
        });
    }
    return self;
}

- (void)dealloc {
    lightmorph::bridge::unregisterFilterBridge(_filter.get(), self);
    _filter->removeChangeObserver((__bridge const void *)self);
}

- (std::shared_ptr<lightmorph::Filter>)_cppFilter {
    return _filter;
}

- (lightmorph::Filter &)_model {
    return *_filter;
}

- (NSArray<LightmorphLayer *> *)sourceLayers {
    NSMutableArray<LightmorphLayer *> *result = [NSMutableArray array];
    for (const auto &layer : _filter->sourceLayers()) {
        if (layer) {
            [result addObject:[LightmorphLayer _bridgeForCppLayer:layer]];
        }
    }
    return result;
}

- (CGFloat)inputMargin {
    return _filter->inputMargin();
}

- (CGRect)outputBoundsForInputBounds:(CGRect)bounds {
    return lightmorph::metal::outputBounds(*_filter, bounds);
}

- (LightmorphFilterOutput *)applyWithInputs:(LightmorphFilterInputs *)inputs context:(LightmorphRenderContext *)context {
    // A color filter has no pass: preparation makes it a matrix node (`rendering::prepareOneFilter`),
    // drawn here into a surface of its own; one with no effect passes its input through.
    if (const auto chain = lightmorph::rendering::prepareFilters({_filter}, lightmorph::rendering::FilterArray::BackgroundFilters);
        chain.nodes.size() <= 1 && (chain.empty() || !chain.nodes.front().filter)) {
        const auto &input = [inputs _cppFilterInputs].result;
        if (!input || !input->surface) {
            return nil;
        }
        if (chain.empty()) {
            return [LightmorphFilterOutput outputWithTexture:lightmorph::metal::texture(input->surface) encoding:lightmorph::bridge::objcEncoding(input->encoding)];
        }
        const auto output = lightmorph::metal::emitColorMatrixNode(chain.nodes.front(), *input, [context _cppRenderContext], false);
        return output ? [LightmorphFilterOutput outputWithTexture:lightmorph::metal::texture(output->surface) encoding:lightmorph::bridge::objcEncoding(output->encoding)] : nil;
    }
    if (!_pass) {
        _pass = lightmorph::metal::filterPassForFilter(*_filter);
    }
    if (!_pass) {
        return nil;
    }
    const auto output = _pass->apply([inputs _cppFilterInputs], [context _cppRenderContext]);
    return output ? [LightmorphFilterOutput outputWithTexture:lightmorph::metal::texture(output->surface) encoding:lightmorph::bridge::objcEncoding(output->encoding)] : nil;
}

@end

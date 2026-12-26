//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Filters/FilterRegistry.h"
#include "Metal/Geometry.h"
#include "Metal/Filters/BlurFilter.h"
#include "Metal/Filters/VariableBlurFilter.h"
#include "Metal/Filters/PointwiseFilter.h"
#include "Scene/AlphaSmoothThresholdFilter.h"
#include "Scene/AlphaThresholdFilter.h"
#include "Scene/ChromaticAberrationFilter.h"
#include "Scene/DisplacementMapFilter.h"
#include "Scene/LuminanceColorMapFilter.h"
#include "Scene/LuminanceCurveMapFilter.h"
#include "Scene/OpacityPairFilter.h"
#include "Scene/VibrantColorMatrixFilter.h"
#include "Metal/Filters/GlassBackgroundFilter.h"
#include "Metal/Filters/GlassForegroundFilter.h"
#include "Metal/FrozenInput.h"
#include <algorithm>
#include <mutex>
#include <vector>

namespace lightmorph::metal {

namespace {

template <typename Model, typename Pass>
std::unique_ptr<FilterPass> createPass(const lightmorph::Filter &filter) {
    return std::make_unique<Pass>(static_cast<const Model &>(filter));
}

const FilterPassFactory builtInFactories[] = {
    {matchesFilter<lightmorph::GlassForegroundFilter>, createPass<lightmorph::GlassForegroundFilter, GlassForegroundFilter>},
    {matchesFilter<lightmorph::DisplacementMapFilter>, createPass<lightmorph::DisplacementMapFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::BlurFilter>, createPass<lightmorph::BlurFilter, BlurFilter>},
    {matchesFilter<lightmorph::VariableBlurFilter>, createPass<lightmorph::VariableBlurFilter, VariableBlurFilter>},
    {matchesFilter<lightmorph::AlphaThresholdFilter>, createPass<lightmorph::AlphaThresholdFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::AlphaSmoothThresholdFilter>, createPass<lightmorph::AlphaSmoothThresholdFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::OpacityPairFilter>, createPass<lightmorph::OpacityPairFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::LuminanceCurveMapFilter>, createPass<lightmorph::LuminanceCurveMapFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::LuminanceColorMapFilter>, createPass<lightmorph::LuminanceColorMapFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::ChromaticAberrationFilter>, createPass<lightmorph::ChromaticAberrationFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::VibrantColorMatrixFilter>, createPass<lightmorph::VibrantColorMatrixFilter, PointwiseFilter>},
    {matchesFilter<lightmorph::GlassBackgroundFilter>, createPass<lightmorph::GlassBackgroundFilter, GlassBackgroundFilter>},
};

struct RegisteredFactories {
    std::mutex mutex;
    std::vector<FilterPassFactory> factories;
};

RegisteredFactories &registeredFactories() {
    static RegisteredFactories registered;
    return registered;
}

} // namespace

std::unique_ptr<FilterPass> filterPassForFilter(const lightmorph::Filter &filter) {
    for (const auto &factory : builtInFactories) {
        if (factory.matches(filter)) {
            return factory.create(filter);
        }
    }
    auto &registered = registeredFactories();
    std::vector<FilterPassFactory> factories;
    {
        std::lock_guard lock(registered.mutex);
        factories = registered.factories;
    }
    const bool frozenOnly = requiresFrozenInput();
    for (const auto &factory : factories) {
        if (factory.matches(filter) && (factory.frozenInput || !frozenOnly)) {
            return factory.create(filter);
        }
    }
    return nullptr;
}

void registerFilterPassFactory(FilterPassFactory factory) {
    checkFactoryRegistration(factory.frozenInput, "filter pass");
    auto &registered = registeredFactories();
    std::lock_guard lock(registered.mutex);
    registered.factories.push_back(factory);
}

bool registeredFilterPassFactoriesAcceptFrozenInput() {
    auto &registered = registeredFactories();
    std::lock_guard lock(registered.mutex);
    return std::all_of(registered.factories.begin(), registered.factories.end(), [](const auto &factory) {
        return factory.frozenInput;
    });
}

CGRect outputBounds(const lightmorph::Filter &filter, CGRect bounds) {
    return rect(filter.outputBounds(rect(bounds)));
}

} // namespace lightmorph::metal

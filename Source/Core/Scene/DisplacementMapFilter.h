//
//  Created by ktiays on 2026/9/15.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Scene/Filter.h"

namespace lightmorph {

/// Samples the input at position + amount * (map.rg - offset) and multiplies it by map.b.
class DisplacementMapFilter : public Filter {
public:
    std::shared_ptr<Filter> makeCopy() const override { return std::make_shared<DisplacementMapFilter>(*this); }
    void copyParameters(const Filter &source) override { *this = static_cast<const DisplacementMapFilter &>(source); }
    std::vector<std::shared_ptr<Layer>> referencedLayers() const override { return {map_}; }
    void setReferencedLayers(const std::vector<std::shared_ptr<Layer>> &layers) override {
        map_ = referencedLayer<Layer>(layers, 0);
    }
    bool allowsRasterCaching() const override { return true; }
    std::vector<std::shared_ptr<Layer>> sourceLayers() const override {
        return map_ ? std::vector<std::shared_ptr<Layer>>{map_} : std::vector<std::shared_ptr<Layer>>{};
    }
    std::shared_ptr<Layer> map() const { return map_; }
    bool setMap(std::shared_ptr<Layer> value);
    double amount() const { return amount_; }
    bool setAmount(double value);
    /// The map value that displaces nothing on each axis: a map drawn as an image has no negative values and
    /// takes one half. Defaults to (0, 0). Non-finite components are rejected.
    Point offset() const { return offset_; }
    bool setOffset(Point value);
    double inputMargin() const override { return reach(); }
    double regionOfInterestOutset() const override { return reach(); }
    Rect outputBounds(Rect bounds) const override;
    /// The input sampled anywhere transparent gives a transparent result.
    bool generatesPixelsWithoutInput() const override { return false; }
    bool carriesAxisScale() const override { return true; }
    bool readsSourcesInPlace() const override { return true; }
private:
    /// How far from its position a point can read: the map's values lie between -1 and 1.
    double reach() const;

    std::shared_ptr<Layer> map_;
    double amount_ = 0;
    Point offset_;
};

} // namespace lightmorph

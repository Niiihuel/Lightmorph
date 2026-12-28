//
//  Created by ktiays on 2026/9/22.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Scene/DisplacementMapFilter.h"
#include <algorithm>
#include <cmath>

namespace lightmorph {
bool DisplacementMapFilter::setAmount(double value) {
    return std::isfinite(value) && assign(amount_, value);
}

bool DisplacementMapFilter::setOffset(Point value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && assign(offset_, value);
}

double DisplacementMapFilter::reach() const {
    return std::abs(amount_) * (1 + std::max(std::abs(offset_.x), std::abs(offset_.y)));
}

Rect DisplacementMapFilter::outputBounds(Rect bounds) const {
    if (std::isinf(bounds.origin.x) || std::isinf(bounds.origin.y)) {
        return bounds;
    }
    const double reach = this->reach();
    const double x = std::min(bounds.origin.x, bounds.origin.x + bounds.size.width);
    const double y = std::min(bounds.origin.y, bounds.origin.y + bounds.size.height);
    return {x - reach, y - reach, std::fabs(bounds.size.width) + 2 * reach, std::fabs(bounds.size.height) + 2 * reach};
}

bool DisplacementMapFilter::setMap(std::shared_ptr<Layer> value) {
    return assign(map_, std::move(value));
}
} // namespace lightmorph

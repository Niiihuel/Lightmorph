//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/AtlasPolicy.h"
#include "MaxRects/MaxRectsBinPack.h"
#include <algorithm>
#include <cmath>

namespace lightmorph::rendering {

AtlasKind atlasKindForContent(bool highPrecisionColor) {
    return highPrecisionColor ? AtlasKind::ColorHigh : AtlasKind::ColorLow;
}

int slotDimension(double extent, double maxDimension) {
    const double ceiled = std::ceil(extent);
    if (!(ceiled >= 1.0) || ceiled > maxDimension) {
        return 0;
    }
    return static_cast<int>(ceiled);
}

bool atlasAdmitsSlot(int width, int height, int sharedMaxDimension) {
    const int limit = sharedMaxDimension / 2;
    return width > 0 && height > 0 && width <= limit && height <= limit && width * height <= limit * limit / 32;
}

int nextPowerOfTwo(int value) {
    int result = 1;
    while (result < value) {
        result <<= 1;
    }
    return result;
}

bool slotNeedsRefresh(const AtlasSlot &slot, const AtlasSlotRequest &request, bool invalidated, bool rasterChangedWithScale) {
    const bool encodingChanged = slot.encoding.kind != request.encoding.kind ||
        slot.encoding.empty != request.encoding.empty;
    return invalidated || !(slot.contentSize == request.contentSize) || encodingChanged || rasterChangedWithScale || !slot.valid;
}

AtlasLayout packAtlas(const std::vector<AtlasSlotRequest> &requests, int maxDimension) {
    struct Entry {
        size_t index;
        int area;
    };
    AtlasLayout layout;
    layout.rects.resize(requests.size());
    std::vector<Entry> entries;
    entries.reserve(requests.size());
    int maxWidth = 1;
    int maxHeight = 1;
    double totalArea = 0;
    for (size_t index = 0; index < requests.size(); ++index) {
        const auto &request = requests[index];
        int area = 0;
        if (request.width <= 0 || request.height <= 0 || __builtin_mul_overflow(request.width, request.height, &area)) {
            layout.skipped.push_back(index);
            continue;
        }
        entries.push_back({index, area});
        totalArea += area;
        maxWidth = std::max(maxWidth, request.width);
        maxHeight = std::max(maxHeight, request.height);
    }
    if (entries.empty()) {
        return layout;
    }
    const int maxSide = std::max(maxWidth, maxHeight);
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &lhs, const Entry &rhs) { return lhs.area > rhs.area; });
    for (const auto &entry : entries) {
        layout.order.push_back(entry.index);
    }
    const auto tryPack = [&](int width, int height) -> bool {
        if (width < maxWidth || height < maxHeight || double(width) * height < totalArea) {
            return false;
        }
        rbp::MaxRectsBinPack packer(width, height, false);
        for (const auto &entry : entries) {
            const auto &request = requests[entry.index];
            const rbp::Rect rect = packer.Insert(request.width, request.height, rbp::MaxRectsBinPack::RectBestShortSideFit);
            if (rect.height == 0) {
                return false;
            }
            layout.rects[entry.index] = {static_cast<double>(rect.x), static_cast<double>(rect.y), static_cast<double>(rect.width), static_cast<double>(rect.height)};
        }
        layout.size = width;
        layout.height = height;
        layout.fits = true;
        return true;
    };
    for (int size = nextPowerOfTwo(static_cast<int>(std::max<double>(maxSide, std::ceil(std::sqrt(totalArea))))); size <= maxDimension; size <<= 1) {
        // Try a half-height rectangular atlas first to cut VRAM in half when slots fit in the top half.
        if (size >= 2 && tryPack(size, size / 2)) {
            return layout;
        }
        if (tryPack(size, size)) {
            return layout;
        }
    }
    // No square holds them all: the largest one takes what fits.
    layout.rects.assign(requests.size(), {});
    layout.order.clear();
    if (maxDimension <= 0) {
        for (const auto &entry : entries) {
            layout.unplaced.push_back(entry.index);
        }
        return layout;
    }
    rbp::MaxRectsBinPack packer(maxDimension, maxDimension, false);
    std::vector<AtlasSlotRequest> fitting = requests;
    for (const auto &entry : entries) {
        const auto &request = requests[entry.index];
        const rbp::Rect rect = packer.Insert(request.width, request.height, rbp::MaxRectsBinPack::RectBestShortSideFit);
        if (rect.height == 0) {
            layout.unplaced.push_back(entry.index);
            fitting[entry.index].width = 0;
        }
    }
    if (layout.unplaced.size() == entries.size()) {
        return layout;
    }
    // The ones that fit are packed again into the smallest square that holds them; the same
    // insertion order at `maxDimension` holds them, so this always fits.
    const AtlasLayout subset = packAtlas(fitting, maxDimension);
    layout.size = subset.size;
    layout.height = subset.height;
    layout.order = subset.order;
    layout.rects = subset.rects;
    return layout;
}

namespace {

/// The smallest power-of-two side that could hold `requests`, ignoring the ones `packAtlas` skips.
int minimumAtlasSide(const std::vector<AtlasSlotRequest> &requests) {
    int maxSide = 1;
    double totalArea = 0;
    for (const auto &request : requests) {
        int area = 0;
        if (request.width <= 0 || request.height <= 0 || __builtin_mul_overflow(request.width, request.height, &area)) {
            continue;
        }
        maxSide = std::max(maxSide, std::max(request.width, request.height));
        totalArea += area;
    }
    return nextPowerOfTwo(static_cast<int>(std::max<double>(maxSide, std::ceil(std::sqrt(totalArea)))));
}

AtlasPlacement repackedPlacement(const std::vector<AtlasSlotRequest> &requests, int maxDimension) {
    const auto layout = packAtlas(requests, maxDimension);
    AtlasPlacement placement;
    placement.size = layout.size;
    placement.height = layout.height;
    placement.fits = layout.fits;
    placement.repacked = true;
    placement.skipped = layout.skipped;
    placement.unplaced = layout.unplaced;
    placement.rects = layout.rects;
    placement.placed = layout.order;
    return placement;
}

} // namespace

AtlasPlacement placeAtlasSlots(
    int currentSize,
    const std::vector<AtlasSlotRequest> &requests,
    const std::vector<const AtlasSlot *> &held,
    int maxDimension,
    int currentHeight
) {
    const int effectiveHeight = currentHeight > 0 ? currentHeight : currentSize;
    if (currentSize <= 0 || currentSize >= 4 * minimumAtlasSide(requests)) {
        return repackedPlacement(requests, maxDimension);
    }
    struct Entry {
        size_t index;
        int area;
    };
    AtlasPlacement placement;
    placement.rects.resize(requests.size());
    std::vector<size_t> kept;
    std::vector<Entry> pending;
    double totalArea = 0;
    for (size_t index = 0; index < requests.size(); ++index) {
        const auto &request = requests[index];
        int area = 0;
        if (request.width <= 0 || request.height <= 0 || __builtin_mul_overflow(request.width, request.height, &area)) {
            placement.skipped.push_back(index);
            continue;
        }
        totalArea += area;
        const AtlasSlot *slot = index < held.size() ? held[index] : nullptr;
        const bool keeps = slot && slot->width == request.width && slot->height == request.height &&
            slot->rect.size.width == request.width && slot->rect.size.height == request.height &&
            slot->rect.origin.x >= 0 && slot->rect.origin.y >= 0 &&
            slot->rect.origin.x + slot->rect.size.width <= currentSize &&
            slot->rect.origin.y + slot->rect.size.height <= effectiveHeight;
        if (keeps) {
            placement.rects[index] = slot->rect;
            kept.push_back(index);
        } else {
            pending.push_back({index, area});
        }
    }
    std::stable_sort(pending.begin(), pending.end(), [](const Entry &lhs, const Entry &rhs) { return lhs.area > rhs.area; });
    // Packing again gains room only from scattered free space.
    const bool full = currentSize >= maxDimension && effectiveHeight >= maxDimension &&
        totalArea > 0.75 * double(currentSize) * effectiveHeight;
    const auto tryDimensions = [&](int width, int height) -> bool {
        if (width < currentSize || height < effectiveHeight || width > maxDimension || height > maxDimension) {
            return false;
        }
        rbp::MaxRectsBinPack packer(width, height, false);
        for (const size_t index : kept) {
            const Rect &rect = placement.rects[index];
            packer.Occupy({static_cast<int>(rect.origin.x), static_cast<int>(rect.origin.y),
                static_cast<int>(rect.size.width), static_cast<int>(rect.size.height)});
        }
        std::vector<Rect> rects;
        rects.reserve(pending.size());
        for (const auto &entry : pending) {
            const auto &request = requests[entry.index];
            const rbp::Rect rect = packer.Insert(request.width, request.height, rbp::MaxRectsBinPack::RectBestShortSideFit);
            if (rect.height == 0 && !full) {
                return false;
            }
            rects.push_back({static_cast<double>(rect.x), static_cast<double>(rect.y), static_cast<double>(rect.width), static_cast<double>(rect.height)});
        }
        placement.size = width;
        placement.height = height;
        for (size_t entry = 0; entry < pending.size(); ++entry) {
            placement.rects[pending[entry].index] = rects[entry];
            (rects[entry].size.height > 0 ? placement.placed : placement.unplaced).push_back(pending[entry].index);
        }
        placement.fits = placement.unplaced.empty();
        return true;
    };
    if (tryDimensions(currentSize, effectiveHeight)) {
        return placement;
    }
    if (effectiveHeight < currentSize && tryDimensions(currentSize, currentSize)) {
        return placement;
    }
    for (int size = currentSize << 1; size <= maxDimension; size <<= 1) {
        if (size >= 2 && tryDimensions(size, size / 2)) {
            return placement;
        }
        if (tryDimensions(size, size)) {
            return placement;
        }
    }
    return repackedPlacement(requests, maxDimension);
}

StagingLayout layoutStagingRegions(const std::vector<Size> &sizes, int maxDimension) {
    StagingLayout layout;
    layout.pageOfRequest.assign(sizes.size(), 0);
    layout.rects.assign(sizes.size(), Rect{});
    if (sizes.empty()) {
        return layout;
    }
    double area = 0;
    int widest = 0;
    std::vector<size_t> order(sizes.size());
    for (size_t index = 0; index < sizes.size(); ++index) {
        order[index] = index;
        area += sizes[index].width * sizes[index].height;
        widest = std::max(widest, static_cast<int>(sizes[index].width));
    }
    const int width = std::min(maxDimension, std::max(widest, static_cast<int>(std::ceil(std::sqrt(area)))));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (sizes[a].height != sizes[b].height) {
            return sizes[a].height > sizes[b].height;
        }
        return sizes[a].width > sizes[b].width;
    });
    StagingPage page;
    page.width = width;
    int shelfY = 0;
    int shelfHeight = 0;
    int cursor = 0;
    const auto closeShelf = [&]() {
        shelfY += shelfHeight;
        shelfHeight = 0;
        cursor = 0;
    };
    for (const size_t index : order) {
        const int regionWidth = static_cast<int>(sizes[index].width);
        const int regionHeight = static_cast<int>(sizes[index].height);
        if (shelfHeight > 0 && cursor + regionWidth > width) {
            closeShelf();
        }
        if (shelfHeight == 0 && shelfY + regionHeight > maxDimension) {
            page.height = shelfY;
            layout.pages.push_back(std::move(page));
            page = {};
            page.width = width;
            shelfY = 0;
        }
        if (shelfHeight == 0) {
            shelfHeight = regionHeight;
        }
        layout.pageOfRequest[index] = layout.pages.size();
        layout.rects[index] = {static_cast<double>(cursor), static_cast<double>(shelfY), static_cast<double>(regionWidth),
            static_cast<double>(regionHeight)};
        cursor += regionWidth;
    }
    closeShelf();
    page.height = shelfY;
    layout.pages.push_back(std::move(page));
    return layout;
}

} // namespace lightmorph::rendering

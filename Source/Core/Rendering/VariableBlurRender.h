//
//  Created by ktiays on 2026/11/9.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Rendering/RenderContent.h"
#include "Rendering/TextureDescriptor.h"
#include "Scene/VariableBlurFilter.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace lightmorph::rendering {

/// Standard Gaussian deviation per point-space blur radius (sigma = 2 * radius).
inline constexpr double kVariableBlurSigmaScale = 2.0;
/// Pyramid border padding in radius units (3 * radius = 1.5 * sigma).
inline constexpr double kVariableBlurOutset = 3.0;
/// Maximum power-of-two grid alignment exponent for pyramid bounds (2^6 = 64 px).
inline constexpr int kVariableBlurAlignmentLevels = 6;
/// Texels that a level reads past the edge of the one above.
inline constexpr uint32_t kVariableBlurEdge = 2;

/// Continuous mip level corresponding to Gaussian standard deviation `sigma` (in pixels)
/// for a 9-tap separable binomial [1,2,1]/4 mip pyramid (sigma^2(L) = 3/4 * (4^L - 1)).
double variableBlurLodForSigma(double sigma);

int variableBlurLevels(double radius, double side);

/// How far around itself a pixel of `filter` reads, in points (`pixel` is a target pixel in points). The levels reach
/// farther, up to seven deviations, but what lies beyond 4.25 of them and the two pixels moves a pixel by less than
/// half a level of 8 bits, however strong the contrast.
double variableBlurReach(const VariableBlurFilter &filter, double pixel);

struct VariableBlurChain {
    /// Where full-resolution texel (0, 0) lies, in the pixels of the region the frame was given in.
    double originX = 0;
    double originY = 0;
    /// The full-resolution extent: the region's frame outset by `kVariableBlurOutset` times the
    /// largest radius, aligned to the pyramid grid.
    uint32_t fullWidth = 0;
    uint32_t fullHeight = 0;
    int levels = 0;
    /// True when level 0 stores the half-resolution binomial downsample directly: the smallest required blur stays at
    /// or above level 1, or a variable blur reads the input itself where it blurs less (`VariableBlurDraw`).
    bool skipsBaseLevel = false;
    /// Whether the chain may fill a part of a larger surface, which the pool then gives again to a chain of another
    /// size. The edge is repeated for `kVariableBlurEdge` texels past the part, as far as the level below reads, so
    /// that what lies beyond never enters.
    bool fillsPart = false;

    /// The surface's level-0 size and its level count.
    uint32_t width() const { return skipsBaseLevel ? fullWidth / 2 : fullWidth; }
    uint32_t height() const { return skipsBaseLevel ? fullHeight / 2 : fullHeight; }
    int count() const { return skipsBaseLevel ? levels - 1 : levels; }
    /// Whether level 0 can be left out: the one below is exactly half of it.
    bool canSkipBaseLevel() const { return levels > 1 && ((fullWidth | fullHeight) & 1) == 0; }
    /// Whether a part can hold more than the first level, which the tail does not start with. The small blurs of a
    /// backdrop drawn at a quarter have odd sides.
    bool canFillPart() const { return ((width() | height()) & 1) == 0; }
    /// The last level that a part of a larger surface can hold: up to it every size halves exactly, in the part and
    /// in the surface, whose sides are multiples of 64. Where a size was rounded down its level is read stretched, so
    /// that one and those after it need a surface of the chain's own size, which starts with a copy of this level.
    int lastSharedLevel() const {
        return fillsPart
            ? std::min(count() - 1, std::countr_zero(width() | height() | 1u << kVariableBlurAlignmentLevels))
            : count() - 1;
    }
};

/// How much of a side of `allocated` texels a level that uses `used` of them writes: its edge too, where there is more.
inline uint32_t variableBlurExtent(uint32_t used, uint32_t allocated) {
    return std::min(used + kVariableBlurEdge, allocated);
}

/// One level made from the one above. The levels after the last shared one lie in a surface of their own, the tail.
struct VariableBlurReduction {
    bool readsTail = false;
    bool writesTail = false;
    uint32_t readLevel = 0;
    uint32_t writeLevel = 0;
    /// The level's size, and with its edge.
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t writtenWidth = 0;
    uint32_t writtenHeight = 0;
    /// A texel of the level, in the coordinates of the surface that it reads.
    std::array<float, 2> texel{};
};

/// The reductions of `chain` in order, in a surface of `surfaceWidth` x `surfaceHeight` texels.
std::vector<VariableBlurReduction> variableBlurReductions(
    const VariableBlurChain &chain, uint32_t surfaceWidth, uint32_t surfaceHeight
);

/// Parameters describing a mip-pyramid layout request for `variableBlurChain`.
struct VariableBlurChainRequest {
    /// The region's frame, in its pixels.
    double frameMinX = 0;
    double frameMinY = 0;
    double frameMaxX = 0;
    double frameMaxY = 0;
    /// The larger side used to bound the pyramid depth.
    double side = 0;
    /// Target pixel grid anchor used to keep pyramid alignment stable under translation.
    double anchorX = 0;
    double anchorY = 0;
    /// Extra alignment shift ceil(log2(bufferScale)) when rendering into a scaled buffer.
    int alignmentShift = 0;
    /// Maximum alignment exponent (defaults to `kVariableBlurAlignmentLevels`).
    int alignmentCap = kVariableBlurAlignmentLevels;
    /// Largest blur radius in the region's pixels.
    double largest = 0;
    /// Smallest blur radius, when base level skipping is permitted.
    std::optional<double> smallest;
};

std::optional<VariableBlurChain> variableBlurChain(const VariableBlurChainRequest &request);

/// Backend execution description for a variable blur: builds the binomial mip pyramid, then
/// composites each pixel from its mask-weighted Gaussian level of detail.
struct VariableBlurDraw {
    /// No mask is bound: returns a transparent surface of the drawable's size without drawing.
    bool transparent = false;
    /// Input content; samples outside its frame evaluate as transparent.
    std::shared_ptr<RenderContent> input;
    /// Mask and fill-mask contents (null if absent this frame).
    std::shared_ptr<RenderContent> mask;
    std::shared_ptr<RenderContent> fillMask;
    bool hasMask = false;
    bool hasFillMask = false;
    /// Pyramid layout in drawable pixels. When it skips the base level, the draw reads the input in its place.
    VariableBlurChain chain;
    PixelFormat format = PixelFormat::Invalid;
    /// Target Gaussian sigmas in pixels (`kVariableBlurSigmaScale * radius`).
    float maxBlur = 0;
    float fillRadius = 0;
    /// Fill opacities, with darken and lighten normalized to sum to at most 1.
    float darkenOpacity = 0;
    float lightenOpacity = 0;
    float normalOpacity = 0;
    bool drawsFill = false;
    bool normalizesEdges = false;
    bool fade = false;
};

} // namespace lightmorph::rendering

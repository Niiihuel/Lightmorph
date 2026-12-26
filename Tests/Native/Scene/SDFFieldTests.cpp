//
//  Created by ktiays on 2026/10/6.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Rendering/ContinuousCorner.h"
#include "Rendering/SDFDraw.h"
#include "Rendering/SDFField.h"
#include "Scene/SDFElementLayer.h"
#include "Scene/SDFLayer.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

#include "Support/TestSupport.h"
using lightmorphtest::require;

namespace {

bool near(double a, double b, double tolerance = 1e-9) {
    return std::abs(a - b) <= tolerance;
}

std::shared_ptr<lightmorph::SDFElementLayer> element(lightmorph::Rect frame, double radius) {
    auto layer = std::make_shared<lightmorph::SDFElementLayer>();
    layer->setFrame(frame);
    layer->setCornerRadius(radius);
    return layer;
}

} // namespace

int main() {
    try {
        {
            // `sdfPadding`: smoothness + 3.0 × gaussianRadius + the
            // effect's reach, moved by effectOffset.
            lightmorph::SDFLayer layer;
            layer.setSmoothness(6);
            layer.setGaussianRadius(2);
            auto padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 6 + 6.0 + 200) && near(padding.inner, 6 + 6.0 + 200), "visualization reaches 200");
            layer.setEffect(lightmorph::SDFOutputEffect{});
            padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 12.0 + 100) && near(padding.inner, 12.0 + 10000), "output reaches maximum and -minimum");
            lightmorph::SDFGlassDisplacementEffect displacement;
            displacement.maskOffset = -3;
            layer.setEffect(displacement);
            padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 12.0 + 3) && std::isinf(padding.inner), "displacement reaches -maskOffset");
            lightmorph::SDFKeyFillHighlightEffect highlight;
            highlight.keyHeight = 12;
            highlight.fillHeight = 30;
            highlight.diffuseHeightScale = 2;
            layer.setEffect(highlight);
            padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 12.0 + 1) && near(padding.inner, 12.0 + 60), "key-fill reaches its deepest light");
            layer.setEffectOffset(-4);
            padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 12.0 + 1 + 4) && near(padding.inner, 12.0 + 60), "a negative offset grows the outer padding");
            layer.setEffectOffset(4);
            padding = lightmorph::rendering::sdfPadding(layer);
            require(near(padding.outer, 12.0 + 1) && near(padding.inner, 12.0 + 64), "a positive offset grows the inner padding");
        }
        {
            // One union element without a blur is evaluated where it is read; a second element,
            // a blur or a subtraction gives the field a surface.
            auto layer = std::make_shared<lightmorph::SDFLayer>();
            layer->setEffect(lightmorph::SDFOutputEffect{});
            layer->setSmoothness(6);
            auto first = element({10, 20, 100, 40}, 20);
            layer->addSublayer(first);
            auto field = lightmorph::rendering::sdfField(*layer);
            require(field && field->elements.size() == 1 && field->inlinesElement, "one element is inlined");
            const auto &only = field->elements.front();
            require(near(only.distanceScale, 1) && near(only.halfSize[0], 50) && near(only.halfSize[1], 20), "element half size");
            require(!only.perCorner && near(only.radii[0], -20), "continuous radii are negated");
            // Continuous blend: clamp((E - side / r_sum) / (E - 1), 0, 1) per axis.
            const double extent = 20 * lightmorph::rendering::kContinuousCornerExpansion;
            require(
                near(only.blend[0], lightmorph::rendering::continuousCornerCircularBlendForExpandedRadius(100, extent)),
                "blend x"
            );
            require(
                near(only.blend[1], lightmorph::rendering::continuousCornerCircularBlendForExpandedRadius(40, extent)),
                "blend y"
            );
            // The quad grows by the outer padding (6 + 100) in the element's points.
            require(near(only.quad[0].x, 10 - 106) && near(only.quad[2].y, 60 + 106), "quad grown by the padding");
            require(near(only.quadCoordinates[0].x, -50 - 106), "coordinates are centered");
            require(near(only.domain.origin.x, 10 - 106) && near(only.domain.size.width, 100 + 212), "domain");
            layer->setGaussianRadius(4);
            require(!lightmorph::rendering::sdfField(*layer)->inlinesElement, "a blurred field has a surface");
            layer->setGaussianRadius(0);
            auto second = element({300, 20, 40, 40}, 20);
            layer->addSublayer(second);
            field = lightmorph::rendering::sdfField(*layer);
            require(field && field->elements.size() == 2 && !field->inlinesElement, "two elements are drawn into a surface");
            require(field->elements[0].blendMode == lightmorph::rendering::SDFElementBlend::Write, "the first element is written");
            require(field->elements[1].blendMode == lightmorph::rendering::SDFElementBlend::Union, "an element meeting an earlier one is united");
            second->setOperation(lightmorph::SDFElementOperation::Subtraction);
            field = lightmorph::rendering::sdfField(*layer);
            require(field->elements[1].blendMode == lightmorph::rendering::SDFElementBlend::Subtraction, "subtraction reads the field");
        }
        {
            // The element's own transform gives the distance scale s = det / max column length: the smaller
            // axis scale for an axis-aligned scale.
            auto layer = std::make_shared<lightmorph::SDFLayer>();
            auto scaled = element({0, 0, 274, 62}, 31);
            scaled->setTransform(lightmorph::Transform3D::scale(1.015449, 1.013748));
            layer->addSublayer(scaled);
            const auto field = lightmorph::rendering::sdfField(*layer);
            require(field && field->elements.size() == 1, "the scaled element");
            const auto &e = field->elements.front();
            require(near(e.distanceScale, 1.013748, 1e-9), "s is the smaller scale");
            require(near(e.gradientMatrix[0], 1.013748 / 1.015449, 1e-12) && near(e.gradientMatrix[3], 1, 1e-12), "gradient matrix");
            require(near(e.halfSize[0], 137 * 1.013748, 1e-9), "half size × s");
            // The element's centre maps to its position.
            const auto center = e.placement.apply({137, 31});
            require(near(center.x, scaled->position().x, 1e-9) && near(center.y, scaled->position().y, 1e-9), "placement");
            // The inline element maps target points back to the element's centered point × s.
            const auto inlined = lightmorph::rendering::sdfInlineElement(e, lightmorph::rendering::ContextMapping{{5, 7}, 3, 3, {}});
            const double tx = 5 + 3 * (center.x + 10);
            const double ty = 7 + 3 * center.y;
            const auto &m = inlined.targetToElement;
            const double ex = m[0] * tx + m[2] * ty + m[4];
            const double ey = m[1] * tx + m[3] * ty + m[5];
            require(near(ex, 10 / 1.015449 * 1.013748, 1e-6) && near(ey, 0, 1e-6), "target to element");
        }
        {
            auto layer = std::make_shared<lightmorph::SDFLayer>();
            layer->setGaussianRadius(8);
            auto shape = element({40, 60, 124, 104}, 20);
            layer->addSublayer(shape);
            const auto plain = lightmorph::rendering::sdfField(*layer, lightmorph::rendering::SDFPadding{30.4, 30.4});
            require(plain && !plain->elements[0].antialiasesEdges, "plain element domain");
            const auto plainDomain = lightmorph::rendering::sdfRasterDomain(*plain, {}, 1);
            require(plainDomain == lightmorph::Rect(10, 30, 184, 164), "non-AA domain rounds at pixel centers");
            shape->setAllowsEdgeAntialiasing(true);
            const auto antialiased = lightmorph::rendering::sdfField(*layer, lightmorph::rendering::SDFPadding{30.4, 30.4});
            require(antialiased && antialiased->elements[0].antialiasesEdges, "AA element domain");
            const auto aaDomain = lightmorph::rendering::sdfRasterDomain(*antialiased, {}, 1);
            require(aaDomain == lightmorph::Rect(9, 29, 186, 166), "AA domain includes touched boundary pixels");
            shape->setEdgeAntialiasingMask(0);
            const auto noEdges = lightmorph::rendering::sdfField(*layer, lightmorph::rendering::SDFPadding{30.4, 30.4});
            require(
                noEdges && lightmorph::rendering::sdfRasterDomain(*noEdges, {}, 1) == plainDomain,
                "empty edge mask restores the non-AA domain"
            );
        }
        {
            // Non-overlapping Union downgrades to Write in the first pass with zero copies;
            // overlapping Union opens a load pass copying only its clamped pixel bounds, and
            // a disjoint overlapping Union shares that same pass with a second disjoint copy rect.
            auto makeElement = [](lightmorph::rendering::SDFElementBlend mode, float x0, float y0, float x1, float y1) {
                lightmorph::rendering::SDFElementDraw el;
                el.blendMode = mode;
                el.smoothness = 20.0f;
                el.halfSize = {(x1 - x0) * 0.5f, (y1 - y0) * 0.5f};
                el.targetSize = {1000.0f, 200.0f};
                el.vertices = {{{x0, y0}, {0, 0}}, {{x1, y0}, {0, 0}}, {{x1, y1}, {0, 0}}, {{x0, y1}, {0, 0}}};
                return el;
            };
            lightmorph::rendering::SDFFieldDraw disjoint;
            disjoint.scissorWidth = 1000;
            disjoint.scissorHeight = 200;
            disjoint.elements.push_back(makeElement(lightmorph::rendering::SDFElementBlend::Write, 20, 20, 120, 100));
            disjoint.elements.push_back(makeElement(lightmorph::rendering::SDFElementBlend::Union, 800, 20, 920, 100));
            const auto disjointBatches = lightmorph::rendering::sdfFieldPassBatches(disjoint);
            require(disjointBatches.size() == 1 && !disjointBatches[0].needsCopy, "disjoint union stays in pass 0");
            require(
                disjointBatches[0].steps.size() == 2 && !disjointBatches[0].steps[0].readsCopy &&
                    !disjointBatches[0].steps[1].readsCopy,
                "disjoint union downgrades to write"
            );

            lightmorph::rendering::SDFFieldDraw paired = disjoint;
            paired.elements.push_back(makeElement(lightmorph::rendering::SDFElementBlend::Union, 80, 20, 180, 100));
            paired.elements.push_back(makeElement(lightmorph::rendering::SDFElementBlend::Union, 860, 20, 960, 100));
            const auto pairedBatches = lightmorph::rendering::sdfFieldPassBatches(paired);
            require(pairedBatches.size() == 2 && pairedBatches[1].needsCopy, "two disjoint overlapping pairs share one copy pass");
            require(pairedBatches[1].steps.size() == 2 && pairedBatches[1].steps[0].readsCopy && pairedBatches[1].steps[1].readsCopy,
                "both overlapping unions read the shared copy");
            require(pairedBatches[1].copyRects.size() == 2, "disjoint copy rects stay separate");
            require(pairedBatches[1].copyRects[0] == lightmorph::rendering::PixelBounds{79, 19, 102, 82}, "left subrect clamped with 1px guard");
            require(pairedBatches[1].copyRects[1] == lightmorph::rendering::PixelBounds{859, 19, 102, 82}, "right subrect clamped with 1px guard");
        }
        {
            // A GPU places vertices on a grid of 1/256 of a pixel: off it, the same field lies on one step or the next with the
            // size of the texture it is drawn in.
            auto layer = std::make_shared<lightmorph::SDFLayer>();
            layer->setEffect(lightmorph::SDFOutputEffect{});
            layer->addSublayer(element({10.0 / 3, 20.0 / 7, 100.0 / 3, 40.0 / 7}, 2));
            layer->addSublayer(element({200.0 / 3, 20.0 / 7, 400.0 / 3, 500.0 / 7}, 9));
            layer->sublayers()[1]->setTransform(lightmorph::Transform3D::rotation(0.3, 0, 0, 1));
            const auto field = lightmorph::rendering::sdfField(*layer);
            lightmorph::RenderContext context;
            context.renderScale = 1.7;
            context.drawablePixelSize = {500, 300};
            require(field.has_value(), "two elements make a field");
            const auto draw = lightmorph::rendering::sdfFieldDraw(*field, *layer, context, 512, 320);
            require(draw.elements.size() == 2, "both elements are drawn");
            for (const auto &drawn : draw.elements) {
                for (const auto *vertices : {&drawn.vertices, &drawn.boxVertices}) {
                    for (const auto &vertex : *vertices) {
                        for (const float position : vertex.position) {
                            require(position * 256 == std::round(position * 256), "a field's vertices lie on the GPU's grid");
                        }
                    }
                }
            }
        }
        std::cout << "SDF field tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

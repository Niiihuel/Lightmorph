//
//  Created by ktiays on 2026/11/17.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Diagnostics/Diagnostics.h"
#include "Rendering/EncodedContentDraw.h"
#include "Scene/EncodedContent.h"
#include "Vulkan/Contents/ContentRasterizer.h"
#include "Vulkan/DescriptorArena.h"
#include "Vulkan/FrameEncoder.h"
#include "Vulkan/UploadArena.h"

namespace lightmorph::vulkan {

/// Vulkan execution of an encoded content (`lightmorph::EncodedContent`): records the content's render task
/// (`rendering::EncodedContentDraw`) as one draw operation whose native draw invokes the client encoder
/// registered for the content on the renderer's `VkDevice` (`ContentEncoder`).
class EncodedContent final : public ContentRasterizer {
public:
    explicit EncodedContent(lightmorph::EncodedContent &content)
        : content_(content) {}

    LayerContent &model() const override {
        return content_;
    }

    bool providesStandaloneSurface() const override {
        return false;
    }

    bool encode(
        const rendering::EncodedContentDraw &draw,
        FrameEncoder &encoder,
        DescriptorArena &descriptors,
        UploadArena &uploads,
        uint32_t offsetAlignment,
        VkDevice device
    );

private:
    lightmorph::EncodedContent &content_;
    DiagnosticGate encoderGate_;
};

} // namespace lightmorph::vulkan

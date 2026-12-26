//
//  Created by ktiays on 2026/11/24.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

#include "Diagnostics/Diagnostics.h"
#include "Rendering/EncodedContentDraw.h"
#include "Scene/EncodedContent.h"
#include "WebGL/Contents/ContentRasterizer.h"
#include "WebGL/FrameEncoder.h"
#include "WebGL/UploadArena.h"

namespace lightmorph::webgl {

/// The WebGL execution of an encoded content (`lightmorph::EncodedContent`): records the content's render task
/// (`rendering::EncodedContentDraw`) as one draw operation whose native body invokes the client encoder
/// registered for the content on the renderer's device (`ContentEncoder`) and invalidates `StateCache` afterwards.
class EncodedContent final : public ContentRasterizer {
public:
    explicit EncodedContent(lightmorph::EncodedContent &content) : content_(content) {}

    LayerContent &model() const override {
        return content_;
    }

    bool encode(
        const rendering::EncodedContentDraw &draw,
        FrameEncoder &encoder,
        UploadArena &parameters,
        uint32_t uniformAlignment,
        Device &device
    );

private:
    lightmorph::EncodedContent &content_;
    DiagnosticGate encoderGate_;
};

} // namespace lightmorph::webgl

//
//  Created by ktiays on 2026/9/11.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Metal/Shapes/PathSegmentCache.h"
#include <cmath>
#include <cstddef>
#include <type_traits>
#include "Metal/Shaders/ShaderTypes.h"

static_assert(std::is_trivially_copyable_v<lightmorph::path::PathSegment>);
static_assert(std::is_standard_layout_v<lightmorph::path::PathSegment>);
static_assert(sizeof(lightmorph::path::PathSegment) == sizeof(lightmorph::shader::PathSegment));
static_assert(alignof(lightmorph::path::PathSegment) == alignof(lightmorph::shader::PathSegment));
static_assert(offsetof(lightmorph::path::PathSegment, a) == offsetof(lightmorph::shader::PathSegment, a));
static_assert(offsetof(lightmorph::path::PathSegment, b) == offsetof(lightmorph::shader::PathSegment, b));
static_assert(offsetof(lightmorph::path::PathSegment, set) == offsetof(lightmorph::shader::PathSegment, set));
static_assert(offsetof(lightmorph::path::PathSegment, padding) == offsetof(lightmorph::shader::PathSegment, padding));
static_assert(static_cast<uint32_t>(lightmorph::path::FieldSet::Union) == lightmorph::shader::PathFieldSetUnion);
static_assert(static_cast<uint32_t>(lightmorph::path::FieldSet::Fill) == lightmorph::shader::PathFieldSetFill);
static_assert(static_cast<uint32_t>(lightmorph::path::FieldSet::Stroke) == lightmorph::shader::PathFieldSetStroke);

namespace lightmorph::metal {

id<MTLBuffer> PathSegmentCache::bufferForEntry(const std::shared_ptr<PathSegmentCacheEntry> &entry, id<MTLDevice> device) {
    if (entry->diagnostic) {
        return nil;
    }
    if (entry->buffer && entry->device == device) {
        return entry->buffer;
    }
    const auto &segments = entry->segments.segments;
    id<MTLBuffer> buffer = [device newBufferWithLength:std::max<size_t>(segments.size(), 1) * sizeof(lightmorph::shader::PathSegment)
                                             options:MTLResourceStorageModeShared];
    if (!buffer) {
        return nil;
    }
    if (!segments.empty()) {
        memcpy(buffer.contents, segments.data(), segments.size() * sizeof(lightmorph::shader::PathSegment));
    }
    entry->buffer = buffer;
    entry->device = device;
    ++uploadCount_;
    return buffer;
}


} // namespace lightmorph::metal

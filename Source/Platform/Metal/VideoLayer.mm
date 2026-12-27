//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Metal/VideoLayer.h"

#include "Scene/VideoFrame.h"
#include <CoreVideo/CoreVideo.h>
#include <IOSurface/IOSurfaceRef.h>
#include <utility>

namespace lightmorph::metal {

VideoLayer::VideoLayer(CAMetalLayer *window, std::function<CGColorSpaceRef()> colorSpace)
    : window_(window), colorSpace_(std::move(colorSpace)), part_([CALayer layer]), picture_([CALayer layer]) {
    // None of its changes is an animation.
    NSNull *none = [NSNull null];
    NSDictionary *actions = @{@"bounds" : none, @"position" : none, @"contents" : none, @"hidden" : none, @"masksToBounds" : none};
    part_.actions = actions;
    picture_.actions = actions;
    picture_.opaque = YES;
    picture_.contentsGravity = kCAGravityResize;
    part_.hidden = YES;
    [part_ addSublayer:picture_];
    [window addSublayer:part_];
}

VideoLayer::~VideoLayer() {
    [part_ removeFromSuperlayer];
}

bool VideoLayer::show(const std::shared_ptr<const ImageSource> &video, Rect picture, rendering::PixelBounds seen) {
    CAMetalLayer *window = window_;
    const VideoFrame *frame = video ? video->videoFrame() : nullptr;
    const auto buffer = frame ? static_cast<CVPixelBufferRef>(frame->native) : nullptr;
    IOSurfaceRef surface = buffer ? CVPixelBufferGetIOSurface(buffer) : nullptr;
    // Seen at less than half its size, a pixel would be made of four of the picture, which are not all that it covers.
    if (!window || !surface || CVPixelBufferGetPixelFormatType(buffer) != kCVPixelFormatType_32BGRA || frame->turns != 0 ||
        frame->transfer != VideoTransfer::Standard || frame->width > 2 * picture.size.width + 1 ||
        frame->height > 2 * picture.size.height + 1) {
        return false;
    }
    CGColorSpaceRef colorSpace = colorSpace_();
    CFPropertyListRef colors = colorSpace ? CGColorSpaceCopyPropertyList(colorSpace) : nullptr;
    if (!colors) {
        return false;
    }
    IOSurfaceSetValue(surface, kIOSurfaceColorSpace, colors);
    CFRelease(colors);

    const double scale = window.contentsScale;
    const double height = window.bounds.size.height;
#if TARGET_OS_OSX
    const bool goesUp = !window.contentsAreFlipped;
#else
    const bool goesUp = false;
#endif
    const Rect part{double(seen.x), double(seen.y), double(seen.width), double(seen.height)};
    const auto points = [scale](Rect rect) {
        return CGRectMake(rect.origin.x / scale, rect.origin.y / scale, rect.size.width / scale, rect.size.height / scale);
    };
    CGRect frameOfPart = points(part);
    CGRect frameOfPicture = CGRectOffset(points(picture), -frameOfPart.origin.x, -frameOfPart.origin.y);
    if (goesUp) {
        frameOfPicture.origin.y = CGRectGetHeight(frameOfPart) - CGRectGetMaxY(frameOfPicture);
        frameOfPart.origin.y = height - CGRectGetMaxY(frameOfPart);
    }
    part_.frame = frameOfPart;
    part_.masksToBounds = !CGRectContainsRect(part_.bounds, frameOfPicture);
    picture_.frame = frameOfPicture;
    if (video != shown_) {
        picture_.contents = (__bridge id)surface;
        last_ = std::exchange(shown_, video);
    }
    part_.hidden = NO;
    return true;
}

void VideoLayer::hide() {
    part_.hidden = YES;
    picture_.contents = nil;
    last_ = std::exchange(shown_, nullptr);
}

} // namespace lightmorph::metal

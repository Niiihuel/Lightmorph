//
//  Created by niihuel on 2026/12/27.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

// The functions of a layer came with Android 10, and `create` gives none before it.
#define __ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__
#pragma clang diagnostic ignored "-Wunguarded-availability"

#include "Android/VideoSurface.h"
#include "Scene/VideoFrame.h"
#include <algorithm>
#include <android/data_space.h>
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <android/surface_control.h>
#include <cmath>
#include <poll.h>
#include <unistd.h>
#include <utility>

namespace lightmorph::android {

namespace {

/// The data space of a picture for a layer over a window, or 0 when it would not look as if it were drawn: only the
/// colors of BT.709 are the window's own. The curve is the window's too, for drawing does not change it.
int32_t layerDataSpace(int32_t dataSpace) {
    const int32_t range = dataSpace & RANGE_MASK;
    const int32_t transfer = dataSpace & TRANSFER_MASK;
    if ((dataSpace & STANDARD_MASK) != STANDARD_BT709 || (range != RANGE_LIMITED && range != RANGE_FULL) ||
        (transfer != TRANSFER_SMPTE_170M && transfer != TRANSFER_SRGB && transfer != TRANSFER_UNSPECIFIED)) {
        return 0;
    }
    return STANDARD_BT709 | TRANSFER_SRGB | range;
}

/// What a transaction takes away, until the display does not read it.
struct Replaced {
    std::shared_ptr<const ImageSource> video;
    ASurfaceControl *layer;
    bool isLast;
};

/// Runs on a thread of the system.
void complete(void *context, ASurfaceTransactionStats *stats) {
    const std::unique_ptr<Replaced> replaced(static_cast<Replaced *>(context));
    ASurfaceControl **layers = nullptr;
    size_t count = 0;
    ASurfaceTransactionStats_getASurfaceControls(stats, &layers, &count);
    // To ask for the fence of a layer that is not among them ends the application.
    const bool hasFence = std::find(layers, layers + count, replaced->layer) != layers + count;
    const int fence = hasFence ? ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, replaced->layer) : -1;
    if (layers) {
        ASurfaceTransactionStats_releaseASurfaceControls(layers);
    }
    if (fence >= 0) {
        pollfd released{fence, POLLIN, 0};
        // A display that takes longer has stopped.
        poll(&released, 1, 1000);
        close(fence);
    }
    if (replaced->isLast) {
        ASurfaceControl_release(replaced->layer);
    }
}

} // namespace

struct VideoSurface::State {
    /// The frames that a video is seen in, still and with nothing over it, before it has a layer: more than those that
    /// wait for the display.
    static constexpr int steadyFrames = 3;

    ANativeWindow *window;
    std::function<int()> frameFence;
    int width = 0;
    int height = 0;
    Rect place;
    int steady = 0;
    /// While a video is shown. A new one each time: a layer cannot be left without a buffer.
    ASurfaceControl *layer = nullptr;
    std::shared_ptr<const ImageSource> shown;

    /// The last frame asked for the video where it was. The renderer hides what `show` has refused.
    bool wasAsked = false;

    /// Applies what `change` asks for, and keeps what is shown now until the display has let go of it.
    template <typename Change>
    void transact(bool isLast, Change &&change) {
        ASurfaceTransaction *transaction = ASurfaceTransaction_create();
        change(transaction);
        ASurfaceTransaction_setOnComplete(transaction, new Replaced{shown, layer, isLast}, complete);
        ASurfaceTransaction_apply(transaction);
        ASurfaceTransaction_delete(transaction);
    }
};

std::shared_ptr<VideoSurface> VideoSurface::create(ANativeWindow *window, std::function<int()> frameFence) {
    int fence = -1;
    if (__builtin_available(android 29, *)) {
        fence = window && frameFence ? frameFence() : -1;
    }
    if (fence < 0) {
        return nullptr;
    }
    close(fence);
    return std::shared_ptr<VideoSurface>(new VideoSurface(std::unique_ptr<State>(new State{window, std::move(frameFence)})));
}

VideoSurface::VideoSurface(std::unique_ptr<State> state) : state_(std::move(state)) {
    ANativeWindow_acquire(state_->window);
}

VideoSurface::~VideoSurface() {
    hide();
    ANativeWindow_release(state_->window);
}

void VideoSurface::setWindowSize(int width, int height) {
    state_->width = width;
    state_->height = height;
}

bool VideoSurface::show(const std::shared_ptr<const ImageSource> &video, Rect picture, rendering::PixelBounds seen) {
    State &state = *state_;
    state.wasAsked = false;
    const VideoFrame *frame = video ? video->videoFrame() : nullptr;
    if (!frame || !frame->native || frame->turns != 0 || frame->transfer != VideoTransfer::Standard) {
        return false;
    }
    const int32_t dataSpace = layerDataSpace(frame->dataSpace);
    const ARect target{int32_t(std::lround(picture.origin.x)), int32_t(std::lround(picture.origin.y)),
        int32_t(std::lround(picture.origin.x + picture.size.width)), int32_t(std::lround(picture.origin.y + picture.size.height))};
    const auto isWhole = [](double value) { return std::abs(value - std::round(value)) <= 1.0 / 64; };
    // The window cuts the layer off, and nothing else does. A display takes the color of a pixel from four of the
    // picture, which are not all of those it covers when it is seen at less than half its size.
    if (!dataSpace || !isWhole(picture.origin.x) || !isWhole(picture.origin.y) || !isWhole(picture.size.width) ||
        !isWhole(picture.size.height) || seen.x != std::max(target.left, 0) || seen.y != std::max(target.top, 0) ||
        seen.x + seen.width != std::min(target.right, state.width) || seen.y + seen.height != std::min(target.bottom, state.height) ||
        frame->width > 2 * picture.size.width + 1 || frame->height > 2 * picture.size.height + 1) {
        return false;
    }
    state.wasAsked = true;
    if (picture != state.place) {
        state.place = picture;
        state.steady = 0;
    }
    if (++state.steady <= State::steadyFrames) {
        return false;
    }
    state.steady = State::steadyFrames;
    if (state.layer && video == state.shown) {
        return true;
    }

    const bool isNew = !state.layer;
    if (isNew) {
        state.layer = ASurfaceControl_createFromWindow(state.window, "Lightmorph video");
        if (!state.layer) {
            return false;
        }
    }
    state.transact(false, [&](ASurfaceTransaction *transaction) {
        if (isNew) {
            ASurfaceTransaction_setBufferTransparency(transaction, state.layer, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
        }
        ASurfaceTransaction_setBuffer(transaction, state.layer, static_cast<AHardwareBuffer *>(frame->native), -1);
        ASurfaceTransaction_setBufferDataSpace(transaction, state.layer, static_cast<ADataSpace>(dataSpace));
        ASurfaceTransaction_setGeometry(transaction, state.layer, {0, 0, int32_t(frame->width), int32_t(frame->height)}, target, 0);
    });
    state.shown = video;
    return true;
}

void VideoSurface::hide() {
    State &state = *state_;
    if (!std::exchange(state.wasAsked, false)) {
        state.steady = 0;
    }
    if (!state.layer) {
        return;
    }
    state.steady = 0;
    // A transaction waits for the fences of its buffers, so this one is seen with the window's frame.
    const int fence = state.frameFence();
    state.transact(true, [&](ASurfaceTransaction *transaction) {
        ASurfaceTransaction_setBuffer(transaction, state.layer, static_cast<AHardwareBuffer *>(state.shown->videoFrame()->native), fence);
        ASurfaceTransaction_reparent(transaction, state.layer, nullptr);
    });
    state.layer = nullptr;
    state.shown.reset();
}

} // namespace lightmorph::android

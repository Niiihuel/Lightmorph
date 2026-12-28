//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <span>

namespace lightmorph::vulkan {

/// The refresh of the display that a frame is for, in nanoseconds of the monotonic clock. By default the first one
/// once it is drawn.
struct PresentationTime {
    uint64_t refresh = 0;
    /// From one refresh to the next.
    uint64_t interval = 0;
    /// When the window system needs the frame for that refresh.
    uint64_t deadline = 0;
};

/// Says when to show each image of a window (`VK_GOOGLE_display_timing`). One that is drawn early waits for its
/// refresh, so that how long each takes to draw does not make motion uneven. One that comes late would be lost, for
/// by then the next one is due: after it they all get one more refresh to arrive, until they no longer need it.
class PresentationPacer {
public:
    /// The time of the next image, presented `now`; zero for none. `shown` is what the display says of images before.
    VkPresentTimeGOOGLE
    next(const PresentationTime &time, uint64_t now, std::span<const VkPastPresentationTimingGOOGLE> shown) {
        // Motion paused, so that no one sees that an image takes the refresh of the one before.
        const bool isFirst = time.refresh > lastRefresh_ + 2 * time.interval;
        lastRefresh_ = time.refresh;
        if (isFirst && imagesToTrust_ == 0) {
            isDelayed_ = false;
        }
        for (const VkPastPresentationTimingGOOGLE &image : shown) {
            // How long it was ready before the display took it, whatever refresh the driver counts with.
            const uint64_t spare = image.actualPresentTime - image.earliestPresentTime + image.presentMargin;
            const bool usedMore = (image.presentID & 1) && static_cast<int64_t>(spare) < static_cast<int64_t>(time.interval);
            // One that was lost has no times.
            if (usedMore || image.actualPresentTime == 0 ||
                image.actualPresentTime > image.desiredPresentTime + time.interval) {
                isDelayed_ = true;
                imagesToTrust_ = kImagesToTrust;
            }
        }
        if (time.interval == 0 || time.refresh <= time.interval) {
            return {};
        }
        identifier_ += 2;
        // Halfway from the refresh before, as both are predictions.
        const VkPresentTimeGOOGLE result{
            identifier_ | uint32_t(isDelayed_), time.refresh - time.interval / 2 + (isDelayed_ ? time.interval : 0)
        };
        // The graphics card has yet to draw it. When it takes longer than this, the display says so later.
        if (now + time.interval / 2 > time.deadline) {
            isDelayed_ = true;
            imagesToTrust_ = kImagesToTrust;
        } else if (imagesToTrust_ > 0) {
            --imagesToTrust_;
        }
        return result;
    }

private:
    /// How many images in a row have to be in time for their own refresh to get it again.
    static constexpr uint32_t kImagesToTrust = 120;

    uint64_t lastRefresh_ = 0;
    uint32_t imagesToTrust_ = 0;
    /// Its lowest bit says whether the image got one more refresh.
    uint32_t identifier_ = 0;
    bool isDelayed_ = false;
};

} // namespace lightmorph::vulkan

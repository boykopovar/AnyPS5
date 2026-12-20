#define SDL_MAIN_HANDLED
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "video_out_buffer_and_flip_wakeup failed: %s\n", message);
        std::abort();
    }
}

void ExpectDescribeThrows(const VideoOutBuffer& buffer, const BufferAttributeGroup& group, const char* reason) {
    bool threw = false;
    try {
        static_cast<void>(DescribeVideoOutBuffer(buffer, group));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw, reason);
}

void CheckPs4VrDescribe() {
    VideoOutBuffer buffer{};
    buffer.groupIndex = 0;
    buffer.dataAddress = 0x100000;

    BufferAttributeGroup group{};
    group.occupied = true;
    group.category = VIDEO_OUT_BUFFER_ATTRIBUTE_CATEGORY_UNCOMPRESSED;
    group.attribute.pixel_format = 0x8000000000000000ull;
    group.attribute.tiling_mode = 1;
    group.attribute.aspect_ratio = 0;
    group.attribute.width = 64;
    group.attribute.height = 64;
    group.attribute.pitch_in_pixel = 64;
    group.ps4 = true;

    constexpr std::array<std::uint64_t, 4> validPs4Options{0, 7, 8, 15};
    for (const auto option : validPs4Options) {
        group.attribute.option = option;
        const auto display = DescribeVideoOutBuffer(buffer, group);
        Require(display.address == buffer.dataAddress, "PS4 VR display address mismatch");
        Require(display.alignment == 4096, "PS4 VR alignment mismatch");
        Require(display.width == 64 && display.height == 64, "PS4 VR dimensions mismatch");
    }

    constexpr std::array<std::uint64_t, 7> invalidPs4Options{1, 2, 3, 4, 5, 6, 0x17};
    for (const auto option : invalidPs4Options) {
        group.attribute.option = option;
        ExpectDescribeThrows(buffer, group, "partial or unknown PS4 buffer option was accepted");
    }

    group.ps4 = false;
    constexpr std::array<std::uint64_t, 2> ps5RejectedVrOptions{7, 15};
    for (const auto option : ps5RejectedVrOptions) {
        group.attribute.option = option;
        ExpectDescribeThrows(buffer, group, "PS5 buffer accepted PS4 VR option bits");
    }
}

enum class ReleaseAction {
    Destroy,
    Cancel,
    Fail,
};

void CheckFlipQueueWakeup(ReleaseAction action) {
    auto cfg = std::make_shared<VideoOutConfig>();
    auto queue = std::make_shared<FlipQueue>();
    cfg->opened = true;

    for (int iteration = 0; iteration < 40; ++iteration) {
        {
            std::lock_guard cfgLock(cfg->mutex);
            cfg->failure = nullptr;
            cfg->flipStatus.flipPendingNum = VIDEO_OUT_FLIP_QUEUE_CAPACITY;
        }
        queue->reservations.store(VIDEO_OUT_FLIP_QUEUE_CAPACITY);

        auto req = std::make_shared<FlipRequest>();
        req->cfg = cfg;
        req->queue = queue;
        req->index = -1;
        req->reserved = true;

        std::atomic<bool> waiterEntered{false};
        std::atomic<bool> waiterWoke{false};
        std::thread waiter([&] {
            std::unique_lock queueLock(queue->mutex);
            waiterEntered.store(true, std::memory_order_release);
            const bool room = queue->changed.WaitUntil(queueLock, TimedWait::DeadlineNanos(3000000), [&] {
                return queue->reservations.load() < VIDEO_OUT_FLIP_QUEUE_CAPACITY;
            });
            waiterWoke.store(room, std::memory_order_release);
        });

        while (!waiterEntered.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        if ((iteration & 1) != 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }

        if (action == ReleaseAction::Destroy) {
            req.reset();
        } else if (action == ReleaseAction::Cancel) {
            req->Cancel();
        } else {
            req->Fail(std::make_exception_ptr(std::runtime_error("simulated flip error")));
        }

        waiter.join();
        Require(waiterWoke.load(std::memory_order_acquire), "waiter missed FlipQueue wakeup");
        Require(queue->reservations.load() == VIDEO_OUT_FLIP_QUEUE_CAPACITY - 1, "reservation count was not decremented");
    }
}

}

int main() {
    CheckPs4VrDescribe();
    CheckFlipQueueWakeup(ReleaseAction::Destroy);
    CheckFlipQueueWakeup(ReleaseAction::Cancel);
    CheckFlipQueueWakeup(ReleaseAction::Fail);
    std::puts("video_out_buffer_and_flip_wakeup: ok");
    return 0;
}

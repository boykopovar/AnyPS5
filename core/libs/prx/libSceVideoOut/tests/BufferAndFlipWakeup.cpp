#define SDL_MAIN_HANDLED
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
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

constexpr std::uint64_t VblankNanos = 16683333;
constexpr std::chrono::milliseconds LateVblank(9);

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "video_out_buffer_and_flip_wakeup failed: %s\n", message);
        std::abort();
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
        std::atomic<std::int64_t> waitMillis{0};
        std::thread waiter([&] {
            std::unique_lock queueLock(queue->mutex);
            const auto start = std::chrono::steady_clock::now();
            waiterEntered.store(true, std::memory_order_release);
            const bool room = queue->changed.WaitUntil(queueLock, TimedWait::DeadlineNanos(3000000), [&] {
                return queue->reservations.load() < VIDEO_OUT_FLIP_QUEUE_CAPACITY;
            });
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            waitMillis.store(elapsed, std::memory_order_relaxed);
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
        Require(waitMillis.load(std::memory_order_relaxed) < 1000, "waiter hit deadline instead of waking promptly");
        Require(queue->reservations.load() == VIDEO_OUT_FLIP_QUEUE_CAPACITY - 1, "reservation count was not decremented");
    }
}

void CheckVblankTimesIgnoreALateThread() {
    VideoOutConfig cfg;
    const auto first = KernelGuestClockNanos_nid_no_patch();
    KernelGuestInstant due;
    KernelGuestInstantAt_nid_no_patch(first, &due);
    std::this_thread::sleep_for(LateVblank);
    CountVblank_nid_no_patch(cfg, first);
    const auto one = cfg.vblankStatus;
    Require(one.count == 1 && cfg.preVblankStatus.count == 1, "the vblank was not counted");
    Require(one.processTime == due.processTime && one.processTimeCounter == due.processTimeCounter, "the vblank time is not the time the vblank was due");
    Require(cfg.preVblankStatus.processTime == due.processTime, "the pre-vblank time is not the time the vblank was due");
    CountVblank_nid_no_patch(cfg, first + VblankNanos);
    const auto distance = cfg.vblankStatus.processTime - one.processTime;
    Require(distance == VblankNanos / 1000 || distance == VblankNanos / 1000 + 1, "two vblank times are not one period apart");
    Require(cfg.vblankStatus.reserved > one.reserved, "the vblank's time stamp counter did not advance");
    CountVblank_nid_no_patch(cfg, first);
    Require(cfg.vblankStatus.processTime == one.processTime + distance, "a vblank time went back");
}

void CheckFlipTakesTheTimeOfItsVblank() {
    VideoOutConfig cfg;
    const auto vblank = KernelGuestClockNanos_nid_no_patch();
    CountVblank_nid_no_patch(cfg, vblank);
    TakeVblankForFlip_nid_no_patch(cfg, vblank - 1000, vblank + 5000000);
    Require(cfg.lastFlipVblank == 1, "the flip did not take the vblank it was released at");
    Require(cfg.flipClockNanos == vblank, "a flip that was ready before its vblank does not carry the time of the vblank");
    CountVblank_nid_no_patch(cfg, vblank + VblankNanos);
    TakeVblankForFlip_nid_no_patch(cfg, vblank + VblankNanos + 2000000, vblank + VblankNanos + 3000000);
    Require(cfg.flipClockNanos == vblank + VblankNanos + 3000000, "a flip that was ready after the vblank carries a time before it was ready");
    TakeVblankForFlip_nid_no_patch(cfg, vblank + VblankNanos - 1000, vblank + VblankNanos + 4000000);
    Require(cfg.flipClockNanos == vblank + VblankNanos + 4000000, "two flips carry the same time, or a flip time went back");
}

}

int main() {
    CheckVblankTimesIgnoreALateThread();
    CheckFlipTakesTheTimeOfItsVblank();
    CheckFlipQueueWakeup(ReleaseAction::Destroy);
    CheckFlipQueueWakeup(ReleaseAction::Cancel);
    CheckFlipQueueWakeup(ReleaseAction::Fail);
    std::puts("video_out_buffer_and_flip_wakeup: ok");
    return 0;
}

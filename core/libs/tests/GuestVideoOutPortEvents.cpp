#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Event.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <thread>

#undef main

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int OverlayBus = 1;
constexpr int BlankBuffer = -1;
constexpr int VsyncMode = 1;
constexpr std::uint16_t ClearFlag = 0x20;
constexpr std::uint32_t EventTimeoutMicros = 15000000;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

void RequireFlipEvent(KernelEqueue queue, int handle, std::int64_t argument, void* udata) {
    Require(sceVideoOutSubmitFlip(handle, BlankBuffer, VsyncMode, argument) == 0, "a blank flip was not accepted");
    KernelEvent event{};
    int count = 0;
    KernelUseconds timeout = EventTimeoutMicros;
    Require(sceKernelWaitEqueue(queue, &event, 1, &count, &timeout) == 0 && count == 1, "no event arrived for the flip");
    Require(event.udata == udata, "the flip event carries the user data of another registration");
    Require(event.ident == (std::uintptr_t{0x0006} << 48u | static_cast<std::uintptr_t>(handle) << 40u), "the flip event does not name its port");
    Require(event.flags == ClearFlag, "the flags of the flip event are wrong");
    Require(event.fflags == 0, "the flip event fflags are wrong");
    std::int64_t data = 0;
    Require(sceVideoOutGetEventId(&event) == 0, "the flip event id is wrong");
    Require(sceVideoOutGetEventCount(&event) == 1, "the flip event did not count the flip");
    Require(sceVideoOutGetEventData(&event, &data) == 0 && data == argument, "the flip event does not hold the flip argument");
}

void TestTwoPorts(KernelEqueue queue, int handle) {
    const int overlay = sceVideoOutOpen(SystemUser, OverlayBus, 0, nullptr);
    Require(overlay > 0 && overlay != handle, "the overlay port was not opened");
    int mainData = 0;
    int overlayData = 0;
    Require(sceVideoOutAddFlipEvent(queue, handle, &mainData) == 0, "the flip event of the main port was not added");
    Require(sceVideoOutAddFlipEvent(queue, overlay, &overlayData) == 0, "the flip event of the overlay port was not added");
    RequireFlipEvent(queue, handle, 5, &mainData);
    RequireFlipEvent(queue, overlay, 6, &overlayData);
    Require(sceVideoOutDeleteFlipEvent(queue, overlay) == 0, "the flip event of the overlay port was not deleted");
    RequireFlipEvent(queue, handle, 7, &mainData);
    Require(sceVideoOutAddFlipEvent(queue, overlay, &overlayData) == 0, "the flip event of the overlay port was not added again");
    Require(sceVideoOutClose(overlay) == 0, "closing the overlay port failed");
    RequireFlipEvent(queue, handle, 8, &mainData);
    Require(sceVideoOutDeleteFlipEvent(queue, handle) == 0, "the flip event of the main port was removed with the overlay port");
}

void TestAddDuringDelete(KernelEqueue queue, int handle) {
    constexpr int Rounds = 20000;
    constexpr std::chrono::seconds Time{5};
    const auto cfg = VideoOutDriver::Get().GetConfig(handle);
    std::barrier step(2);
    int added = 0;
    bool more = true;
    std::jthread adder([&] {
        for (;;) {
            step.arrive_and_wait();
            if (!more) return;
            added = sceVideoOutAddFlipEvent(queue, handle, nullptr);
            step.arrive_and_wait();
        }
    });
    int split = 0;
    const auto end = std::chrono::steady_clock::now() + Time;
    for (int round = 0; round == 0 || (round < Rounds && std::chrono::steady_clock::now() < end); ++round) {
        Require(sceVideoOutAddFlipEvent(queue, handle, nullptr) == 0, "a flip event was not added");
        step.arrive_and_wait();
        const int deleted = sceVideoOutDeleteFlipEvent(queue, handle);
        step.arrive_and_wait();
        Require(added == 0 && deleted == 0, "adding or deleting a flip event failed beside the other");
        const bool listed = [&] {
            std::lock_guard lock(cfg->mutex);
            return !cfg->flipEvents.empty();
        }();
        const bool queued = sceVideoOutDeleteFlipEvent(queue, handle) == 0;
        if (listed != queued) ++split;
    }
    more = false;
    step.arrive_and_wait();
    Require(split == 0, "a flip event added during a delete is registered on the port but not in the queue");
}

}

int main() {
    VideoOutTestEnvironment environment;
    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");
    KernelEqueue queue = 0;
    Require(sceKernelCreateEqueue(&queue, "port events") == 0, "event queue creation failed");
    TestTwoPorts(queue, handle);
    TestAddDuringDelete(queue, handle);
    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    Require(sceKernelDeleteEqueue(queue) == 0, "event queue deletion failed");
    std::printf("guest VideoOut port event tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

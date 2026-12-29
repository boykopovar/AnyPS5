#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

static constexpr int SYSTEM_USER = 255;
static constexpr int MAIN_BUS = 0;
static constexpr std::uint64_t VBLANK_NANOS = 16683333;
static constexpr std::uint64_t TOLERANCE_NANOS = 1000000;

static void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

static VideoOutVblankStatus ReadStatus(int handle) {
    VideoOutVblankStatus status;
    std::memset(&status, 0xff, sizeof(status));
    Require(sceVideoOutGetVblankStatus(handle, &status) == 0, "sceVideoOutGetVblankStatus failed");
    return status;
}

int main() {
    const std::uint64_t start = sceKernelReadTsc();
    VideoOutTestEnvironment environment;
    int handle = 0;
    try {
        handle = sceVideoOutOpen(SYSTEM_USER, MAIN_BUS, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(sceVideoOutWaitVblank(handle) == 0, "the first vblank wait failed");
    const auto first = ReadStatus(handle);
    Require(sceVideoOutWaitVblank(handle) == 0, "the second vblank wait failed");
    const auto second = ReadStatus(handle);
    const std::uint64_t end = sceKernelReadTsc();
    std::printf("vblank %llu third word 0x%llx, vblank %llu third word 0x%llx, TSC at the start 0x%llx, at the end 0x%llx\n",
                static_cast<unsigned long long>(first.count), static_cast<unsigned long long>(first.reserved),
                static_cast<unsigned long long>(second.count), static_cast<unsigned long long>(second.reserved),
                static_cast<unsigned long long>(start), static_cast<unsigned long long>(end));
    Require(first.reserved != 0, "the third word of the vblank status is 0");
    Require(first.count < second.count, "the vblank wait returned without a new vblank");
    Require(start <= first.reserved && first.reserved < second.reserved && second.reserved <= end, "the third word is not the TSC of a vblank of this run");
    const auto frequency = HostTscFrequency_nid_no_patch();
    const auto distance = second.reserved - first.reserved;
    const auto expected = TicksFromNanos((second.count - first.count) * VBLANK_NANOS, frequency);
    const auto tolerance = TicksFromNanos(TOLERANCE_NANOS, frequency);
    Require(distance + tolerance >= expected && distance <= expected + tolerance, "the third words are not as far apart as their vblanks");
    Require(sceVideoOutClose(handle) == 0, "close failed");
    LibcRunShutdown_nid_postfix();
    std::printf("guest VideoOut vblank status tests passed\n");
}

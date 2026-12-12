#include "prx/libSceVideoOut/include/Buffer.hpp"
#include "prx/libSceVideoOut/include/Event.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int LabelCount = 16;
constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr std::uintptr_t Unreadable = 0x10;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

template <typename Call>
int Code(Call call, const char* what) {
    try {
        return call();
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "FAIL: %s threw: %s (the console returns an error code for this call, not an exception)\n", what, error.what());
        std::abort();
    }
}

template <typename Call>
bool Faults(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

int main() {
    VideoOutTestEnvironment environment;

    KernelEvent event{};
    Require(Code([&] { return sceVideoOutGetEventCount(nullptr); }, "sceVideoOutGetEventCount(NULL)") == InvalidAddress, "a null event is not refused with the address error");
    Require(Faults([&] { sceVideoOutGetEventCount(reinterpret_cast<const KernelEvent*>(Unreadable)); }), "an unreadable event does not fault");
    Require(sceVideoOutGetEventCount(&event) == 0, "a readable event with no count is not 0");

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device for the open-port rows: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");

    std::uintptr_t labels = 0x1234;
    Require(Code([&] { return sceVideoOutGetBufferLabelAddress(handle, nullptr); }, "sceVideoOutGetBufferLabelAddress(NULL)") == InvalidAddress, "a null label output is not refused with the address error");
    Require(Faults([&] { sceVideoOutGetBufferLabelAddress(handle, reinterpret_cast<std::uintptr_t*>(Unreadable)); }), "an unwritable label output does not fault");
    Require(sceVideoOutGetBufferLabelAddress(handle, &labels) == LabelCount && labels != 0x1234, "a writable label output is not filled");

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    std::printf("guest VideoOut pointer argument tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

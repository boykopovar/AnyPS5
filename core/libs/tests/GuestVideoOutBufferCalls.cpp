#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr int SystemUser = 255;
constexpr int MainBus = 0;
constexpr int InvalidValue = static_cast<int>(0x80290001u);
constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr int InvalidHandle = static_cast<int>(0x8029000Bu);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

void RequireUnknownHandle(int handle) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    const std::uint64_t attribute[8] = {};
    Require(sceVideoOutGetBufferInformation(handle, 0, &first, &second, &third, nullptr) == InvalidHandle, "GetBufferInformation on a handle that is not open");
    Require(sceVideoOutLockBuffer(handle, 0) == InvalidHandle, "LockBuffer on a handle that is not open");
    Require(sceVideoOutUnlockBuffer(handle, 0) == InvalidHandle, "UnlockBuffer on a handle that is not open");
    Require(sceVideoOutRegisterBufferAttribute(handle, 0, attribute) == InvalidHandle, "RegisterBufferAttribute on a handle that is not open");
    Require(sceVideoOutUnregisterBufferAttribute(handle, 0) == InvalidHandle, "UnregisterBufferAttribute on a handle that is not open");
}

void RequireArgumentChecks(int handle) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    const int reserved = 0;
    Require(sceVideoOutGetBufferInformation(handle, 0, nullptr, &second, &third, nullptr) == InvalidAddress, "a null first output was not refused first");
    Require(sceVideoOutGetBufferInformation(handle, 0, &first, nullptr, &third, nullptr) == InvalidAddress, "a null second output was not refused first");
    Require(sceVideoOutGetBufferInformation(handle, 0, &first, &second, &third, &reserved) == InvalidValue, "a non-null sixth argument was not refused before the handle");
    Require(sceVideoOutGetBufferInformation(handle, 0, nullptr, &second, &third, &reserved) == InvalidAddress, "the outputs were not checked before the sixth argument");
    Require(sceVideoOutRegisterBufferAttribute(handle, 0, nullptr) == InvalidAddress, "a null attribute was not refused before the handle");
}

}

int main() {
    VideoOutTestEnvironment environment;

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SystemUser, MainBus, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device for the open-port rows: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");

    for (const int unknown : {-1, 0, handle + 1, 0x7fffffff}) {
        RequireUnknownHandle(unknown);
        RequireArgumentChecks(unknown);
    }
    RequireArgumentChecks(handle);

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    RequireUnknownHandle(handle);
    std::printf("guest VideoOut buffer call tests passed\n");
    LibcRunShutdown_nid_postfix();
    return 0;
}

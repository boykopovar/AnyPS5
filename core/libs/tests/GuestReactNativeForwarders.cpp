#include "prx/libReactNative.Modules.Vsh/include/InventoryExports.hpp"
#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include <cstdint>
#include <cstdlib>

namespace {

constexpr int RN_REMOTEPLAY_ERROR_INVALID_ARG = static_cast<int>(0x80FC0001);
constexpr int RN_REMOTEPLAY_ERROR_NOT_INITIALIZED = static_cast<int>(0x80FC0004);
constexpr int RN_KERNEL_ERROR_EFAULT = static_cast<int>(0x8002000Eu);

void Require(bool value) {
    if (!value) std::abort();
}

void RemotePlayConnectionStatus() {
    Require(RemotePlayGetConnectionStatus(0, nullptr) == RN_REMOTEPLAY_ERROR_INVALID_ARG);
    int status = 0x5A5A5A5A;
    Require(RemotePlayGetConnectionStatus(0, &status) == RN_REMOTEPLAY_ERROR_NOT_INITIALIZED);
}

void ProcessTime() {
    Require(GetProcessTime(nullptr) == RN_KERNEL_ERROR_EFAULT);
    std::uint64_t value = 0;
    Require(GetProcessTime(&value) == 0);
}

}

int main() {
    RemotePlayConnectionStatus();
    ProcessTime();
}

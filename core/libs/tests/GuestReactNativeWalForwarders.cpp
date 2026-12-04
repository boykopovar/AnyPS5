#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include <cstdint>
#include <cstdlib>

namespace {

constexpr int RN_KERNEL_ERROR_EFAULT = static_cast<int>(0x8002000Eu);

void Require(bool value) {
    if (!value) std::abort();
}

void ProcessTime() {
    Require(GetProcessTime(nullptr) == RN_KERNEL_ERROR_EFAULT);
    std::uint64_t value = 0;
    Require(GetProcessTime(&value) == 0);
}

void WalShare() {
    Require(ShareTerminate() == 0);
    Require(ShareFeaturePermit(1, nullptr) == 0);
    Require(ShareFeatureProhibit(1, nullptr) == 0);
    char status = static_cast<char>(0x5A);
    Require(ShareGetCurrentStatus(1, &status, nullptr) == 0);
    Require(status == 0);
    Require(ShareGetCurrentStatus(4, &status, nullptr) == 0);
    Require(status == 0);
    Require(ShareGetCurrentStatus(9, &status, nullptr) == 0);
    Require(status == 0);
    Require(ShareInitialize() == 0);
    Require(ShareTerminate() == 0);
}

}

int main() {
    ProcessTime();
    WalShare();
}

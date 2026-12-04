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
    Require(libReactNativeWebAppLauncherShareTerminate_nid_no_patch() == 0);
    Require(libReactNativeWebAppLauncherShareFeaturePermit_nid_no_patch(1, nullptr) == 0);
    Require(libReactNativeWebAppLauncherShareFeatureProhibit_nid_no_patch(1, nullptr) == 0);
    char status = static_cast<char>(0x5A);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(1, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(4, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(9, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareInitialize_nid_no_patch() == 0);
    Require(libReactNativeWebAppLauncherShareTerminate_nid_no_patch() == 0);
}

}

int main() {
    ProcessTime();
    WalShare();
}

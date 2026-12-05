#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "ProcessParametersFixture.hpp"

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

void AccountBasics() {
    std::uint64_t accountId = 0x5A5A5A5A5A5A5A5Au;
    Require(GetAccountIdA(&accountId) != 0);
    char online[0x11] = {};
    Require(GetOnlineId(online) != 0);
    char country[4] = {};
    Require(GetAccountCountryA(country) != 0);
    char language[0x24] = {};
    Require(GetAccountLanguage2(language) != 0);
    std::uint8_t age = 0x5A;
    Require(GetAccountAgeA(&age) != 0);
    bool member = true;
    Require(GetAccountPsPlusStatus(&member) == 0);
    Require(!member);
    Require(GetAccountPsPlusStatus(nullptr) == 0);
    char code[0x81] = {};
    int issuer = 0;
    Require(GetAuthorizationCode("x", nullptr, code, &issuer) != 0);
}

void DialogBasics() {
    Require(ErrorDialogInit() == 0);
    Require(CommerceDialogInit() == static_cast<int>(0x80B80002u));
    Require(CommerceDialogBrowsePsPlus() == 1);
    Require(ErrorDialogOpen(0) == 0);
    int out = 0x5A5A5A5A;
    Require(SystemDialogOpen(0, &out) == 0);
    Require(out == 0);
}

void SystemEvents() {
    RegisterSystemEventCallback(nullptr, nullptr);
    CheckSystemEvents();
    Require(IsDebuggingSupported() == 1);
}

void NpWebCycle() {
    Require(NpWebTerminate() == 0);
    Require(NpWebInitialize() == static_cast<int>(0x8055A282u));
    Require(NpWebTerminate() == 0);
    Require(NpWebTerminate() == 0);
    std::int64_t request = 0x5A5A5A5A5A5A5A5ALL;
    Require(NpWebCreateRequest("g", "p", "m", nullptr, 0, &request) != 0);
    std::int32_t status = -1;
    char error[64] = {};
    Require(NpWebSendRequest(0, nullptr, 0, &status, error) != 0);
    Require(status == 0);
}

}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    const std::uint32_t sdkVersion = 0x03200000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    ProcessTime();
    WalShare();
    AccountBasics();
    DialogBasics();
    SystemEvents();
    NpWebCycle();
}

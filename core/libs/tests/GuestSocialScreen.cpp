#include "prx/libSceSocialScreen/include/Api.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

void Require(bool value) { if (!value) std::abort(); }

constexpr int kErrNotInitialized = static_cast<int>(0x81440001);
constexpr int kErrAlreadyInitialized = static_cast<int>(0x81440002);
constexpr int kErrInvalidArg = static_cast<int>(0x81440003);

void TestArgumentChecks() {
    for (const std::int32_t mode : {0, 3, -1, 0x7fffffff}) Require(sceSocialScreenSetMode(mode) == kErrInvalidArg);
    for (const std::int32_t ignore : {2, -1, 0x7fffffff}) Require(sceSocialScreenSetIgnoreSeparateMode(ignore) == kErrInvalidArg);
    Require(sceSocialScreenGetIgnoreSeparateMode(nullptr) == kErrInvalidArg);
    Require(sceSocialScreenConfigureSeparateMode(nullptr) == kErrInvalidArg);
    Require(sceSocialScreenConfigureSeparateMode(reinterpret_cast<const void*>(0x10)) == kErrInvalidArg);
    std::array<std::uint8_t, 0x20> parameter{};
    for (const std::uint32_t mode : {0u, 3u, 0xffffffffu}) {
        parameter.fill(0);
        std::memcpy(parameter.data(), &mode, sizeof(mode));
        Require(sceSocialScreenConfigureSeparateMode(parameter.data()) == kErrInvalidArg);
    }
    for (const std::size_t index : {std::size_t{4}, std::size_t{0x10}, std::size_t{0x1f}}) {
        parameter.fill(0);
        parameter[0] = 2;
        parameter[index] = 1;
        Require(sceSocialScreenConfigureSeparateMode(parameter.data()) == kErrInvalidArg);
    }
}

void TestLifecycle() {
    Require(sceSocialScreenTerminate() == kErrNotInitialized);
    Require(sceSocialScreenCloseSeparateMode() == kErrNotInitialized);
    Require(sceSocialScreenConfigureSeparateMode(nullptr) == kErrNotInitialized);
    Require(sceSocialScreenCrashDaemon() == kErrNotInitialized);
    Require(sceSocialScreenGetIgnoreSeparateMode(nullptr) == kErrNotInitialized);
    Require(sceSocialScreenOpenSeparateMode() == kErrNotInitialized);
    Require(sceSocialScreenReserveHighFrameRateVideoCaptureRequest() == kErrNotInitialized);
    Require(sceSocialScreenSetIgnoreSeparateMode(7) == kErrNotInitialized);
    Require(sceSocialScreenSetMode(0) == kErrNotInitialized);

    Require(sceSocialScreenInitialize() == 0);
    Require(sceSocialScreenInitialize() == kErrAlreadyInitialized);
    TestArgumentChecks();

    Require(sceSocialScreenTerminate() == 0);
    Require(sceSocialScreenTerminate() == kErrNotInitialized);
    Require(sceSocialScreenCloseSeparateMode() == kErrNotInitialized);

    Require(sceSocialScreenInitialize() == 0);
    Require(sceSocialScreenTerminate() == 0);
}

}

int main() {
    TestLifecycle();
    Require(sceSocialScreenInitializeSeparateModeParameter(nullptr) == kErrInvalidArg);
    Require(sceSocialScreenInitializeSeparateModeParameter(reinterpret_cast<void*>(0x10)) == kErrInvalidArg);
    std::array<std::uint8_t, 0x40> parameter{};
    parameter.fill(0xaa);
    Require(sceSocialScreenInitializeSeparateModeParameter(parameter.data()) == 0);
    Require(parameter[0] == 1 && parameter[1] == 0 && parameter[2] == 0 && parameter[3] == 0);
    for (std::size_t i = 4; i < 0x20; ++i) Require(parameter[i] == 0);
    for (std::size_t i = 0x20; i < parameter.size(); ++i) Require(parameter[i] == 0xaa);
    return 0;
}

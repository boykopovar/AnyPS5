#include "prx/libSceUsbStorageDialog/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <array>
#include <barrier>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include "ProcessParametersFixture.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libSceUserService/UserService.hpp"

namespace {

void Require(bool value) { if (!value) std::abort(); }

template <typename Callable>
bool Faults(const char* function, Callable&& callable) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t length = std::strlen(function);
        return std::strncmp(message, function, length) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

constexpr int kStatusNone = 0;
constexpr int kStatusInitialized = 1;
constexpr int kStatusRunning = 2;
constexpr int kStatusFinished = 3;
constexpr int kErrNotInitialized = static_cast<int>(0x80B80003);
constexpr int kErrAlreadyInitialized = static_cast<int>(0x80B80004);
constexpr int kErrNotFinished = static_cast<int>(0x80B80005);
constexpr int kErrInvalidState = static_cast<int>(0x80B80006);
constexpr int kResultNone = static_cast<int>(0x80B80007);
constexpr int kErrNotRunning = static_cast<int>(0x80B8000B);
constexpr int kErrArgNull = static_cast<int>(0x80B8000D);
constexpr int kResultUserCanceled = 1;

void CheckConcurrentUsbDialogLifecycle(const UsbStorageDialogParam& param) {
    const auto raceOpen = [&](auto operation) {
        std::barrier start(2);
        int opened = 0;
        std::thread caller([&] {
            start.arrive_and_wait();
            opened = sceUsbStorageDialogOpen(&param);
        });
        start.arrive_and_wait();
        const int other = operation();
        caller.join();
        return std::pair{opened, other};
    };

    for (int round = 0; round < 16; ++round) {
        Require(sceUsbStorageDialogInitialize() == 0);
        const auto [opened, terminated] = raceOpen(sceUsbStorageDialogTerminate);
        Require(terminated == 0 && (opened == 0 || opened == kErrNotInitialized));
        Require(sceUsbStorageDialogGetStatus() == kStatusNone);

        Require(sceUsbStorageDialogInitialize() == 0);
        const auto [first, second] = raceOpen([&] { return sceUsbStorageDialogOpen(&param); });
        Require((first == 0 && second == kErrInvalidState) || (second == 0 && first == kErrInvalidState));
        Require(sceUsbStorageDialogGetStatus() == kStatusRunning);

        const auto [reopened, closed] = raceOpen(sceUsbStorageDialogClose);
        Require(closed == 0);
        UsbStorageDialogResult result{};
        if (reopened == 0) {
            Require(sceUsbStorageDialogGetStatus() == kStatusRunning);
            Require(sceUsbStorageDialogGetResult(&result) == kErrNotFinished);
        } else {
            Require(reopened == kErrInvalidState);
            Require(sceUsbStorageDialogGetStatus() == kStatusFinished);
            Require(sceUsbStorageDialogGetResult(&result) == 0);
            Require(result.result == kErrNotFinished && result.status == 0);
        }
        Require(sceUsbStorageDialogTerminate() == 0);
    }
}

}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    std::uint32_t sdkVersion = 0x04500000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    Require(sceUserServiceInitialize(nullptr) == 0);
    UsbStorageDialogParam param{};
    param.base.size = sizeof(param.base);
    param.base.magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&param)) - 1060003575u;
    param.size = sizeof(param);
    param.userId = USER_SERVICE_INITIAL_USER_ID;
    std::strcpy(param.path, "test");
    UsbStorageDialogResult result;
    std::memset(&result, 0x5a, sizeof(result));
    result.size = sizeof(result);
    result.result = kResultNone;

    Require(sceUsbStorageDialogTerminate() == kErrNotInitialized);
    Require(sceUsbStorageDialogOpen(nullptr) == kErrArgNull);
    Require(Faults("sceUsbStorageDialogOpen", [] { sceUsbStorageDialogOpen(reinterpret_cast<const UsbStorageDialogParam*>(0x10)); }));
    Require(sceUsbStorageDialogOpen(&param) == kErrNotInitialized);
    Require(sceUsbStorageDialogClose() == kErrNotInitialized);
    Require(sceUsbStorageDialogGetResult(nullptr) == kErrArgNull);
    Require(sceUsbStorageDialogGetResult(&result) == kErrNotInitialized);
    Require(sceUsbStorageDialogGetStatus() == kStatusNone);
    Require(sceUsbStorageDialogUpdateStatus() == kStatusNone);

    Require(sceUsbStorageDialogInitialize() == 0);
    Require(sceUsbStorageDialogInitialize() == kErrAlreadyInitialized);
    Require(sceUsbStorageDialogGetStatus() == kStatusInitialized);

    Require(sceUsbStorageDialogOpen(nullptr) == kErrArgNull);
    Require(Faults("sceUsbStorageDialogOpen", [] { sceUsbStorageDialogOpen(reinterpret_cast<const UsbStorageDialogParam*>(0x10)); }));
    Require(sceUsbStorageDialogGetResult(&result) == kErrNotFinished);

    param.path[1023] = 'a';
    Require(sceUsbStorageDialogOpen(&param) == static_cast<int>(0x80B8000Au));
    param.path[1023] = 0;
    std::strcpy(param.path, "a..b");
    Require(sceUsbStorageDialogOpen(&param) == static_cast<int>(0x812D0003u));
    for (const char invalid : std::string(",*?\"<>|")) {
        param.path[0] = invalid;
        param.path[1] = 0;
        Require(sceUsbStorageDialogOpen(&param) == static_cast<int>(0x812D0003u));
    }
    std::strcpy(param.path, "test");
    Require(sceUsbStorageDialogOpen(&param) == 0);
    Require(sceUsbStorageDialogOpen(&param) == kErrInvalidState);
    Require(sceUsbStorageDialogGetStatus() == kStatusRunning);
    Require(sceUsbStorageDialogGetResult(&result) == kErrNotFinished);

    Require(sceUsbStorageDialogUpdateStatus() == kStatusFinished);
    Require(sceUsbStorageDialogGetStatus() == kStatusFinished);

    Require(sceUsbStorageDialogGetResult(nullptr) == kErrArgNull);
    Require(Faults("sceUsbStorageDialogGetResult", [] { sceUsbStorageDialogGetResult(reinterpret_cast<UsbStorageDialogResult*>(0x10)); }));
    result.size = 79;
    Require(sceUsbStorageDialogGetResult(&result) == static_cast<int>(0x80B8000Au));
    result.size = sizeof(result);
    result.result = 0;
    Require(sceUsbStorageDialogGetResult(&result) == static_cast<int>(0x80B8000Au));
    result.result = kResultNone;
    Require(sceUsbStorageDialogGetResult(&result) == kResultUserCanceled);
    Require(result.result == kResultUserCanceled);
    Require(result.size == sizeof(result) && result.status == 0x5a5a5a5a);
    for (const auto value : result.reserved) Require(value == 0x5a);

    Require(sceUsbStorageDialogClose() == kErrNotRunning);
    Require(sceUsbStorageDialogTerminate() == 0);
    Require(sceUsbStorageDialogTerminate() == kErrNotInitialized);
    Require(sceUsbStorageDialogOpen(nullptr) == kErrArgNull);
    Require(Faults("sceUsbStorageDialogOpen", [] { sceUsbStorageDialogOpen(reinterpret_cast<const UsbStorageDialogParam*>(0x10)); }));
    Require(sceUsbStorageDialogGetResult(nullptr) == kErrArgNull);
    Require(sceUsbStorageDialogGetStatus() == kStatusNone);

    Require(sceUsbStorageDialogInitialize() == 0);
    Require(sceUsbStorageDialogOpen(&param) == 0);
    Require(sceUsbStorageDialogGetStatus() == kStatusRunning);
    Require(sceUsbStorageDialogClose() == 0);
    Require(sceUsbStorageDialogGetStatus() == kStatusFinished);
    result.result = 0;
    Require(sceUsbStorageDialogGetResult(&result) == 0);
    Require(result.result == kErrNotFinished && result.status == 0);
    Require(Faults("sceUsbStorageDialogGetResult", [] { sceUsbStorageDialogGetResult(reinterpret_cast<UsbStorageDialogResult*>(0x10)); }));
    Require(sceUsbStorageDialogTerminate() == 0);
    CheckConcurrentUsbDialogLifecycle(param);
    sdkVersion = 0x04400000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    Require(sceUsbStorageDialogInitialize() == 0);
    std::strcpy(param.path, "a..b");
    Require(sceUsbStorageDialogOpen(&param) == 0);
    Require(sceUsbStorageDialogUpdateStatus() == kStatusFinished);
    result.size = 0;
    result.result = 0;
    Require(sceUsbStorageDialogGetResult(&result) == kResultUserCanceled);
    Require(result.size == 0 && result.result == kResultUserCanceled);
    Require(Faults("sceUsbStorageDialogGetResult", [] { sceUsbStorageDialogGetResult(reinterpret_cast<UsbStorageDialogResult*>(0x10)); }));
    Require(sceUsbStorageDialogTerminate() == 0);
    Require(sceUsbStorageDialogOpen(nullptr) == kErrArgNull);
    Require(Faults("sceUsbStorageDialogOpen", [] { sceUsbStorageDialogOpen(reinterpret_cast<const UsbStorageDialogParam*>(0x10)); }));
    Require(sceUsbStorageDialogGetResult(nullptr) == kErrArgNull);
    Require(sceUserServiceTerminate() == 0);
    return 0;
}

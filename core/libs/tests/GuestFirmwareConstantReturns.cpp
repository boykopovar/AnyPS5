#include "SceTypes.hpp"
#include "prx/libSceAvSetting/libSceAvSetting.hpp"
#include "prx/libSceComposite/libSceComposite.hpp"
#include "prx/libSceFsInternalForVsh/libSceFsInternalForVsh.hpp"
#include "prx/libSceHttpCache/libSceHttpCache.hpp"
#include "prx/libScePlayReady/libScePlayReady.hpp"
#include "prx/libScePSNowGkp/libScePSNowGkp.hpp"
#include "prx/libSceSdma/libSceSdma.hpp"
#include "prx/libSceSsl/libSceSsl.hpp"
#include "prx/libSceSystemLogger2/libSceSystemLogger2.hpp"
#include "prx/libSceVisionManager/libSceVisionManager.hpp"
#include "prx/libmdbg_syscore/libmdbg_syscore.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool value) { if (!value) std::abort(); }

void CheckAvSetting() {
    constexpr int AvSettingError = static_cast<int>(0x802A00FF);
    Require(sceAvSettingSetDisplayBlackLevel() == AvSettingError);
    Require(sceAvSettingTerm() == AvSettingError);
    Require(libSceAvSettingUnknown_Iv3zoMND6xU_nid_no_patch() == AvSettingError);
}

void CheckAvSettingCallbackFuncsInit(void (APS5_VABI* initialize)(void*), std::size_t size) {
    initialize(nullptr);
    constexpr std::size_t Offset = 8;
    for (const std::uint8_t fill : {std::uint8_t{0xaa}, std::uint8_t{0x00}, std::uint8_t{0xff}}) {
        std::array<std::uint8_t, 0x40> buffer{};
        buffer.fill(fill);
        initialize(buffer.data() + Offset);
        for (std::size_t i = 0; i < buffer.size(); ++i) {
            const bool inside = i >= Offset && i < Offset + size;
            const std::uint8_t expected = !inside ? fill : i == Offset ? static_cast<std::uint8_t>(size) : 0;
            Require(buffer[i] == expected);
        }
    }
}

void CheckAvSettingCallbackFuncs() {
    CheckAvSettingCallbackFuncsInit(sceAvSettingCallbackFuncsInit, 0x20);
    CheckAvSettingCallbackFuncsInit(sceAvSettingCallbackFuncsInit_, 0x20);
    CheckAvSettingCallbackFuncsInit(sceAvSettingCallbackFuncsInitForLnc, 0x10);
    CheckAvSettingCallbackFuncsInit(sceAvSettingCallbackFuncsInitForLnc_, 0x10);
    sceAvSettingCallbackFuncsInit(reinterpret_cast<void*>(0x10));
    sceAvSettingCallbackFuncsInit_(reinterpret_cast<void*>(0x10));
    sceAvSettingCallbackFuncsInitForLnc(reinterpret_cast<void*>(0x10));
    sceAvSettingCallbackFuncsInitForLnc_(reinterpret_cast<void*>(0x10));
}

void CheckAvSettingModeHelpers() {
    constexpr std::uint8_t Fill = 0xaa;
    const auto check = [Fill](void (APS5_VABI* helper)(void*, std::int32_t), std::uint8_t fill) {
        std::array<std::uint8_t, 8> buffer{};
        buffer.fill(Fill);
        helper(buffer.data(), 8);
        Require(buffer[0] == 8 && buffer[1] == 0 && buffer[2] == 0 && buffer[3] == 0);
        for (std::size_t i = 4; i < buffer.size(); ++i) Require(buffer[i] == fill);
        buffer.fill(Fill);
        helper(buffer.data(), 4);
        Require(buffer[0] == 4 && buffer[1] == 0 && buffer[2] == 0 && buffer[3] == 0);
        for (std::size_t i = 4; i < buffer.size(); ++i) Require(buffer[i] == Fill);
        buffer.fill(Fill);
        helper(buffer.data(), 0);
        for (std::size_t i = 0; i < 4; ++i) Require(buffer[i] == 0);
        for (std::size_t i = 4; i < buffer.size(); ++i) Require(buffer[i] == Fill);
        buffer.fill(Fill);
        helper(nullptr, 8);
        for (const auto value : buffer) Require(value == Fill);
    };
    check(sceAvSettingSetAudioOutModeAny_, 0xff);
    check(sceAvSettingSetAudioOutModeInvalid_, 0x00);
    check(sceAvSettingSetVideoOutModeAny_, 0xff);
    check(sceAvSettingSetVideoOutModeInvalid_, 0x00);
    sceAvSettingSetAudioOutModeAny_(reinterpret_cast<void*>(0x10), 8);
    sceAvSettingSetAudioOutModeInvalid_(reinterpret_cast<void*>(0x10), 8);
    sceAvSettingSetVideoOutModeAny_(reinterpret_cast<void*>(0x10), 8);
    sceAvSettingSetVideoOutModeInvalid_(reinterpret_cast<void*>(0x10), 8);
    std::int32_t source = 0x12345678;
    sceAvSettingSetVideoOutSource(&source, 7);
    Require(source == 7);
    source = 0x12345678;
    sceAvSettingSetVideoOutSource(nullptr, 7);
    Require(source == 0x12345678);
    bool unreadableFaulted = false;
    try {
        sceAvSettingSetVideoOutSource(reinterpret_cast<std::int32_t*>(0x10), 7);
    } catch (const std::runtime_error& error) {
        unreadableFaulted = std::strstr(error.what(), "sceAvSettingSetVideoOutSource called with an input the console module faults on") != nullptr;
    }
    Require(unreadableFaulted);
}

void CheckComposite() {
    constexpr int Unsupported = static_cast<int>(0x80d40006);
    Require(sceCompositorCreateIndirectRenderTarget() == Unsupported);
    Require(sceCompositorDeleteIndirectRenderTarget() == Unsupported);
    Require(sceCompositorSetIndirectCanvasCommand() == 0);
    Require(sceCompositorSetIndirectCompositionCommand() == 0);
    Require(sceCompositorSetIndirectRenderTargetConfigCommand() == 0);
    Require(sceCompositorGetDummySize() == 0x400);
    Require(sceCompositorGetMemoryPoolAddress() == 0);
    Require(sceCompositorGetMemoryPoolSize() == 0);
    Require(sceCompositorGetNullCanvasHandle() == 0);
    Require(sceCompositorGetSecondaryMemoryAddress() == 0);
    Require(sceCompositorGetSecondaryMemorySize() == 0);
    Require(libSceCompositeUnknown_NMGq0MJ2iGo_nid_no_patch() == 0);
    const std::uint32_t virtualHandles[] = {0xff00, 0xff01, 0xffff, 0xffffff00, 0x1234ff78, 0xffffffff, 0x8000ff00};
    const std::uint32_t otherHandles[] = {0, 0xfe00, 0x7f00, 0x12345678, 0x100, 0xff};
    for (const std::uint32_t handle : virtualHandles) Require(sceCompositorIsVirtualCanvasHandle(handle));
    for (const std::uint32_t handle : otherHandles) Require(!sceCompositorIsVirtualCanvasHandle(handle));
}

void CheckFsInternal() {
    constexpr int KernelNotSupported = static_cast<int>(0x8002002d);
    Require(sceFsErriCtl() == KernelNotSupported);
    Require(sceFsErriGetState() == KernelNotSupported);
}

void CheckHttpCacheAndPlayReady() {
    Require(sceHttpCacheDebugSetUrl() == 0);
    Require(scePlayReadyMemGetStats() == static_cast<int>(0x80004001));
}

void CheckSdma() {
    constexpr int SdmaError = static_cast<int>(0x809900c9);
    Require(sceSdmaInitialize() == 0);
    Require(sceSdmaFinalize() == 0);
    Require(sceSdmaQueryWorkingBufferSize() == 0x8000);
    Require(sceSdmaFlushAllWithEvent() == SdmaError);
    Require(sceSdmaWaitForEvent() == SdmaError);
}

void CheckSsl() {
    Require(CRYPTO_uninitAsymmetricKey() == 0);
    Require(VLONG_freeVlongQueue() == 0);

    for (const int context : {0, 1, -1, 0x7fffffff, static_cast<int>(0x80000000u)}) {
        int moduleId = 0x5a5a5a5a;
        Require(sceSslGetNanoSSLModuleId(context, &moduleId) == 0);
        Require(moduleId == context);
        Require(sceSslGetNanoSSLModuleId(context, nullptr) == 0);
    }

    constexpr int InvalidArgument = static_cast<int>(0x8095177a);
    unsigned char key[24];
    const unsigned char blob[4] = {1, 2, 3, 4};
    std::memset(key, 0xa5, sizeof(key));
    Require(CA_MGMT_extractKeyBlobEx(0, nullptr, 4, key) == InvalidArgument);
    Require(CA_MGMT_extractKeyBlobEx(0, blob, 4, nullptr) == InvalidArgument);
    Require(CA_MGMT_extractKeyBlobEx(0, nullptr, 0, nullptr) == InvalidArgument);
    for (unsigned char byte : key) Require(byte == 0xa5);
    Require(CA_MGMT_extractKeyBlobEx(-1, blob, 0, key) == 0);
    const void* stored = nullptr;
    std::memcpy(&stored, key + 8, sizeof(stored));
    Require(stored == blob);
    for (int index = 0; index < 8; ++index) Require(key[index] == 0xa5);
    for (int index = 16; index < 24; ++index) Require(key[index] == 0xa5);

    std::memset(key, 0xa5, sizeof(key));
    Require(CRYPTO_initAsymmetricKey(key) == 0);
    std::uint32_t initialized = 0;
    std::memcpy(&initialized, key, sizeof(initialized));
    Require(initialized == 1);
    for (int index = 4; index < 24; ++index) Require(key[index] == 0xa5);

    const auto sslFaults = [](auto call, const char* function) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            const char* message = error.what();
            return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
        }
        return false;
    };
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    errno = 71;
    Require(sslFaults([&] { CRYPTO_initAsymmetricKey(nullptr); }, "CRYPTO_initAsymmetricKey") && errno == 71);
    Require(sslFaults([&] { CRYPTO_initAsymmetricKey(unmapped); }, "CRYPTO_initAsymmetricKey") && errno == 71);
    Require(sslFaults([&] { sceSslGetNanoSSLModuleId(7, static_cast<int*>(unmapped)); }, "sceSslGetNanoSSLModuleId") && errno == 71);
    Require(sslFaults([&] { CA_MGMT_extractKeyBlobEx(0, blob, 4, unmapped); }, "CA_MGMT_extractKeyBlobEx") && errno == 71);
}

void CheckVisionManager() {
    constexpr int VisionError = static_cast<int>(0x80e70004);
    Require(sceVisionManagerOpen() == VisionError);
    Require(sceVisionManagerClose() == VisionError);
    Require(sceVisionManagerRequestFindUser() == VisionError);
    Require(sceVisionManagerRequestFindUserInRegion() == VisionError);
    Require(sceVisionManagerRequestFindUserWithoutIdentify() == VisionError);
    Require(sceVisionManagerRequestRegisterUserInRegion() == VisionError);
    Require(sceVisionManagerGetResultOfFindUser() == VisionError);
    Require(sceVisionManagerGetResultOfFindUserInRegion() == VisionError);
    Require(sceVisionManagerGetResultOfFindUserWithoutIdentify() == VisionError);
    Require(sceVisionManagerGetResultOfRegisterUserInRegion() == VisionError);
    Require(sceVisionManagerLoadSettings() == 0);

    constexpr int VisionInvalid = static_cast<int>(0x80e70000);
    constexpr std::uint64_t LibraryVersion = 0x1020000214072421;
    constexpr std::uint64_t RegisterUserDataVersion = 0x1017000014043000;
    std::uint64_t version[3] = {~0ull, ~0ull, ~0ull};
    Require(sceVisionManagerGetLibraryVersion(nullptr) == VisionInvalid);
    Require(sceVisionManagerGetLibraryVersion(&version[1]) == 0);
    Require(version[0] == ~0ull && version[1] == LibraryVersion && version[2] == ~0ull);

    const std::uint64_t versions[] = {0, 1, RegisterUserDataVersion, LibraryVersion, LibraryVersion - 1, RegisterUserDataVersion + 1, ~0ull};
    const std::uint32_t slots[] = {0, 0, 16, 30, 0, 0, 0};
    for (std::size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        std::uint32_t count = 0xaaaaaaaa;
        const int result = sceVisionManagerGetNumOfRegisterUserDataSlot(versions[i], &count);
        Require(slots[i] == 0 ? result == VisionInvalid && count == 0xaaaaaaaa : result == 0 && count == slots[i]);
    }
    Require(sceVisionManagerGetNumOfRegisterUserDataSlot(LibraryVersion, nullptr) == VisionInvalid);
    Require(sceVisionManagerGetNumOfRegisterUserDataSlot(RegisterUserDataVersion, nullptr) == VisionInvalid);

    const std::uint32_t fills[] = {0xaaaaaaaau, 0u, ~0u};
    for (const std::uint32_t fill : fills) {
        std::uint32_t sizes[3] = {fill, fill, fill};
        Require(sceVisionManagerGetWorkingMemorySize(&sizes[0], &sizes[1], &sizes[2]) == 0);
        Require(sizes[0] == 0 && sizes[1] == 0x1600000 && sizes[2] == 0x4200000);
    }
    const auto workingMemorySizeFaults = [](std::uint32_t* first, std::uint32_t* second, std::uint32_t* third) {
        try {
            sceVisionManagerGetWorkingMemorySize(first, second, third);
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "sceVisionManagerGetWorkingMemorySize called with an input the console module faults on") != nullptr;
        }
        return false;
    };
    auto* const unmapped = reinterpret_cast<std::uint32_t*>(0x10);
    for (std::uint32_t* const bad : {static_cast<std::uint32_t*>(nullptr), unmapped}) {
        std::uint32_t mem1 = 0xaaaaaaaa, mem2 = 0xaaaaaaaa, mem3 = 0xaaaaaaaa;
        errno = 71;
        Require(workingMemorySizeFaults(bad, &mem2, &mem3) && errno == 71);
        Require(mem2 == 0xaaaaaaaa && mem3 == 0xaaaaaaaa);
        Require(workingMemorySizeFaults(&mem1, bad, &mem3) && errno == 71);
        Require(mem1 == 0 && mem3 == 0xaaaaaaaa);
        mem1 = 0xaaaaaaaa;
        Require(workingMemorySizeFaults(&mem1, &mem2, bad) && errno == 71);
        Require(mem1 == 0 && mem2 == 0x1600000);
    }

    int context = 0;
    const std::int32_t parameters[] = {0, 1, 3, 4, 5, 6, -1, 0x7fffffff, static_cast<std::int32_t>(0x80000000)};
    for (const std::int32_t parameter : parameters) {
        const bool findPad = parameter != 0 && parameter < 5;
        const bool padTracking = parameter != 0 && parameter < 4;
        Require(sceVisionManagerRequestFindPad(&context, &parameter) == (findPad ? VisionError : VisionInvalid));
        Require(sceVisionManagerRequestFindPad(nullptr, &parameter) == VisionInvalid);
        Require(sceVisionManagerRequestPadTracking(nullptr, &parameter) == (padTracking ? VisionError : VisionInvalid));
        Require(sceVisionManagerRequestPadTracking(&context, &parameter) == (padTracking ? VisionError : VisionInvalid));
        const std::int32_t regions[] = {-1, 0, 1, 2, 4, 5, 100};
        for (const std::int32_t region : regions) {
            const bool accepted = findPad && region >= 1 && region <= 4;
            Require(sceVisionManagerRequestFindPadCorrespondRegion(&context, &parameter, region, &context) == (accepted ? VisionError : VisionInvalid));
        }
        Require(sceVisionManagerRequestFindPadCorrespondRegion(nullptr, &parameter, 1, &context) == VisionInvalid);
        Require(sceVisionManagerRequestFindPadCorrespondRegion(&context, &parameter, 1, nullptr) == VisionInvalid);
    }
    Require(sceVisionManagerRequestFindPad(&context, nullptr) == VisionInvalid);
    Require(sceVisionManagerRequestPadTracking(&context, nullptr) == VisionInvalid);
    Require(sceVisionManagerRequestFindPadCorrespondRegion(&context, nullptr, 1, &context) == VisionInvalid);

    for (int mask = 0; mask < 8; ++mask) {
        void* const first = (mask & 1) ? &context : nullptr;
        void* const second = (mask & 2) ? &context : nullptr;
        void* const third = (mask & 4) ? &context : nullptr;
        const int expected = mask == 7 ? VisionError : VisionInvalid;
        Require(sceVisionManagerGetResultOfFindPad(first, second, third) == expected);
        Require(sceVisionManagerGetResultOfFindPadCorrespondRegion(first, second, third) == expected);
    }

    const std::uint32_t inputs[][2] = {{0, 0}, {9, 0}, {0, 9}, {10, 0}, {0, 10}, {29, 3}, {3, 29}, {30, 0}, {0, 30}, {~0u, 0}, {0x80000000, 1}, {100, 200}};
    const std::uint32_t levels[] = {0, 0, 0, 5, 5, 5, 5, 10, 10, 10, 10, 10};
    for (std::size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        std::uint32_t output[10];
        for (auto& value : output) value = 0xaaaaaaaa;
        Require(libSceVisionManagerUnknown__minus_R5dI6KjYpY_nid_no_patch(inputs[i], &output[1]) == 0);
        Require(output[0] == 0xaaaaaaaa && output[1] == levels[i] && output[9] == 0xaaaaaaaa);
        for (std::size_t k = 2; k < 9; ++k) Require(output[k] == 0);
    }
    std::uint32_t output[8] = {0xaaaaaaaa};
    Require(libSceVisionManagerUnknown__minus_R5dI6KjYpY_nid_no_patch(nullptr, output) == VisionInvalid);
    Require(libSceVisionManagerUnknown__minus_R5dI6KjYpY_nid_no_patch(inputs[0], nullptr) == VisionInvalid);
    Require(output[0] == 0xaaaaaaaa);
}

void CheckDebugSyscore() {
    Require(sceDebugGetProcessEventCntlFlag() == 1);
    Require(sceDebugSetProcessEventCntlFlag() == 1);
}

void CheckTerminates() {
    Require(sceCloudClientTerminate() == 0);
    Require(sceSystemLogger2Terminate() == 0);
}

}

int main() {
    CheckAvSetting();
    CheckAvSettingCallbackFuncs();
    CheckAvSettingModeHelpers();
    CheckComposite();
    CheckFsInternal();
    CheckHttpCacheAndPlayReady();
    CheckSdma();
    CheckSsl();
    CheckVisionManager();
    CheckDebugSyscore();
    CheckTerminates();
    return 0;
}

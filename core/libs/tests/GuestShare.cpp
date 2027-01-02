#include "prx/libSceShare/include/Api.hpp"
#include "prx/libSceShare/include/InventoryExports.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {

void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

void Require(bool value) { if (!value) std::abort(); }

}

int main() {
    {
        constexpr std::int32_t alreadyInitialized = static_cast<std::int32_t>(0x8196000d);
        Require(sceShareInitialize(0x20000, 700, 0x1fff) == 0);
        Require(sceShareInitialize(0x20000, 700, 0x1fff) == alreadyInitialized);
        Require(sceShareInitialize(0x20000, 700, 0x1fff) == alreadyInitialized);
        Require(sceShareTerminate() == 0);
    }
    Require(sceShareInitialize(0, 0, 0) == 0);
    Require(sceShareFeaturePermit(0) == 0);
    Require(sceShareFeaturePermit(1) == 0);
    Require(sceShareFeatureProhibit(0) == 0);
    Require(sceShareFeatureProhibit(1) == 0);
    Require(sceShareFeatureExPermit(0) == 0);
    Require(sceShareFeatureExPermit(1) == 0);
    Require(sceShareFeatureExProhibit(0) == 0);
    Require(sceShareFeatureExProhibit(1) == 0);
    {
        constexpr std::int32_t invalid = static_cast<std::int32_t>(0x81960002);
        int first = 0;
        int second = 0;
        int data = 0;
        Require(sceShareRegisterUploadCallback(nullptr, &data) == invalid);
        Require(sceShareUnregisterUploadCallback(nullptr) == invalid);
        Require(sceShareUnregisterUploadCallback(&first) == invalid);
        Require(sceShareRegisterUploadCallback(&first, nullptr) == 0);
        Require(sceShareRegisterUploadCallback(&first, &data) == invalid);
        Require(sceShareRegisterUploadCallback(&second, &data) == 0);
        Require(sceShareUnregisterUploadCallback(&first) == 0);
        Require(sceShareUnregisterUploadCallback(&first) == invalid);
        Require(sceShareRegisterUploadCallback(&first, &data) == 0);
        Require(sceShareTerminate() == 0);
        Require(sceShareInitialize(0x20000, 700, 0x1fff) == 0);
        Require(sceShareRegisterUploadCallback(&first, &data) == 0);
        Require(sceShareUnregisterUploadCallback(&first) == 0);
        Require(sceShareUnregisterUploadCallback(&second) == invalid);
    }
    {
        constexpr std::int32_t invalid = static_cast<std::int32_t>(0x81960002);
        void* first[6]{};
        void* second[6]{};
        Require(sceShareRegisterContentEventCallback(first, nullptr) == 0);
        Require(sceShareRegisterContentEventCallback(first, nullptr) == invalid);
        Require(sceShareRegisterContentEventCallback(second, nullptr) == 0);
        Require(sceShareUnregisterContentEventCallback(first) == 0);
        Require(sceShareRegisterContentEventCallback(first, nullptr) == 0);
        Require(sceShareRegisterContentEventCallback(second, nullptr) == invalid);
        Require(sceShareTerminate() == 0);
        Require(sceShareInitialize(0x20000, 700, 0x1fff) == 0);
        Require(sceShareRegisterContentEventCallback(first, nullptr) == 0);
        Require(sceShareUnregisterContentEventCallback(first) == 0);
        Require(sceShareUnregisterContentEventCallback(second) == 0);
    }
    Require(sceShareRegisterContentEventCallback(nullptr, nullptr) == 0);
    Require(sceShareRegisterContentEventCallback(nullptr, nullptr) == 0);
    Require(sceShareUnregisterContentEventCallback(nullptr) == 0);
    Require(sceShareSetCaptureSource(0, nullptr) == 0);
    Require(sceShareSetContentParam(nullptr) == 0);
    Require(sceShareSetContentParam("test") == 0);
    Require(sceShareSetScreenshotOverlayImage(nullptr, 0, 0, 0) == 0);
    constexpr std::int32_t notSupported = static_cast<std::int32_t>(0x81960007);
    std::uint8_t param[64]{};

    using Capture = int (APS5_VABI*)(const void*, std::int32_t*);
    std::int32_t reqId = 7;
    constexpr std::int32_t invalidParam = static_cast<std::int32_t>(0x81960002);
    const auto checkExtended = [&]<typename TParam>(int (APS5_VABI* capture)(const TParam*, std::int32_t*), std::uint64_t size) {
        std::uint64_t fields[5]{};
        reqId = 7;
        Require(capture(reinterpret_cast<const TParam*>(fields), &reqId) == invalidParam && reqId == 7);
        Require(capture(nullptr, &reqId) == invalidParam && reqId == 7);
        fields[0] = size;
        Require(capture(reinterpret_cast<const TParam*>(fields), &reqId) == notSupported && reqId == -1);
        Require(capture(reinterpret_cast<const TParam*>(fields), nullptr) == notSupported);
        if (size == 40) {
            fields[2] = 1;
            reqId = 7;
            Require(capture(reinterpret_cast<const TParam*>(fields), &reqId) == invalidParam && reqId == -1);
            fields[3] = 1;
            Require(capture(reinterpret_cast<const TParam*>(fields), nullptr) == notSupported);
            fields[3] |= std::uint64_t{1} << 32;
            Require(capture(reinterpret_cast<const TParam*>(fields), nullptr) == invalidParam);
        }
    };
    checkExtended(sceShareCaptureScreenshotExtended, 24);
    checkExtended(sceShareCaptureVideoClipExtended, 40);

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    ShareScreenshotParamExtended screenshot{};
    screenshot.size = sizeof(screenshot);
    reqId = 7;
    errno = 71;
    Require(sceShareCaptureScreenshotExtended(reinterpret_cast<const ShareScreenshotParamExtended*>(0x10), &reqId) == invalidParam && reqId == 7 && errno == 71);
    errno = 71;
    Require(sceShareCaptureScreenshotExtended(&screenshot, reinterpret_cast<std::int32_t*>(0x10)) == invalidParam && errno == 71);
    errno = 71;
    Require(sceShareCaptureScreenshotExtended(&screenshot, &reqId) == static_cast<std::int32_t>(0x81960007) && reqId == -1 && errno == 71);

    ShareVideoClipParamExtended clip{};
    clip.size = sizeof(clip);
    reqId = 7;
    errno = 71;
    Require(sceShareCaptureVideoClipExtended(reinterpret_cast<const ShareVideoClipParamExtended*>(0x10), &reqId) == invalidParam && reqId == 7 && errno == 71);
    errno = 71;
    Require(sceShareCaptureVideoClipExtended(&clip, reinterpret_cast<std::int32_t*>(0x10)) == invalidParam && errno == 71);
    errno = 71;
    Require(sceShareCaptureVideoClipExtended(&clip, &reqId) == static_cast<std::int32_t>(0x81960007) && reqId == -1 && errno == 71);
    reqId = 7;

    errno = 71;
    Require(sceShareCaptureScreenshot(param, reinterpret_cast<std::int32_t*>(0x10)) == invalidParam && errno == 71);
    errno = 71;
    Require(sceShareCaptureVideoClip(param, reinterpret_cast<std::int32_t*>(0x10)) == invalidParam && errno == 71);

    for (Capture capture : {sceShareCaptureScreenshot, sceShareCaptureVideoClip}) {
        reqId = 7;
        Require(capture(param, &reqId) == notSupported);
        Require(reqId == -1);
        reqId = 7;
        Require(capture(nullptr, &reqId) == notSupported);
        Require(reqId == -1);
        Require(capture(param, nullptr) == notSupported);
    }

    Require(sceShareOpenMenuForContent(param) == notSupported);
    Require(sceShareOpenMenuForContent(nullptr) == notSupported);

    std::uint8_t status[18];
    std::memset(status, 0x5a, sizeof(status));
    Require(sceShareGetCurrentStatus(1, reinterpret_cast<ShareCurrentStatus*>(status)) == 0);
    for (std::size_t index = 0; index < sizeof(status); ++index) Require(status[index] == (index < 16 ? 0 : 0x5a));
    std::memset(status, 0x5a, sizeof(status));
    Require(sceShareGetCurrentStatus(0xffffffffu, reinterpret_cast<ShareCurrentStatus*>(status)) == 0);
    Require(status[0] == 0 && status[15] == 0 && status[16] == 0x5a);
    std::memset(status, 0x5a, sizeof(status));
    Require(sceShareGetCurrentStatus(0, reinterpret_cast<ShareCurrentStatus*>(status)) == invalidParam);
    Require(status[0] == 0x5a);
    Require(sceShareGetCurrentStatus(1, nullptr) == invalidParam);
    Require(sceShareGetCurrentStatus(1, reinterpret_cast<ShareCurrentStatus*>(0x10)) == invalidParam);
    std::uint32_t running[2]{0xffffffffu, 0x5a5a5a5au};
    Require(sceShareGetRunningStatus(running) == 0);
    Require(running[0] == 0 && running[1] == 0x5a5a5a5au);
    Require(sceShareGetRunningStatus(nullptr) == invalidParam);
    Require(sceShareGetRunningStatus(reinterpret_cast<std::uint32_t*>(0x10)) == invalidParam);
    errno = 71;
    Require(sceShareSetContentParamForApplicationTitle("title") == 0 && errno == 71);
    Require(sceShareSetContentParamForApplicationTitle(nullptr) == invalidParam);
    errno = 71;
    Require(sceShareSetContentParamForApplicationTitle(reinterpret_cast<const char*>(0x10)) == invalidParam && errno == 71);
    errno = 71;
    Require(sceShareSetContentParamForApplicationTitle("") == invalidParam && errno == 71);
    std::string title(5119, 'a');
    errno = 71;
    Require(sceShareSetContentParamForApplicationTitle(title.c_str()) == 0 && errno == 71);
    title.push_back('a');
    errno = 71;
    Require(sceShareSetContentParamForApplicationTitle(title.c_str()) == invalidParam && errno == 71);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(sceShareTerminate() == 0);
    return 0;
}

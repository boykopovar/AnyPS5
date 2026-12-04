#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceErrorDialog/include/Api.hpp"
#include "prx/libSceNpAuth/include/Api.hpp"
#include "prx/libSceNpCommerce/include/Api.hpp"
#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libSceNpWebApi2/include/Api.hpp"
#include "prx/libSceShare/include/Api.hpp"
#include "prx/libSceSysmodule/include/Api.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceTextToSpeech2/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

bool StageIn_nid_no_patch(std::vector<unsigned char>& staged, const unsigned char* guest, std::size_t size) {
    if (!guest) return false;
    if (size == 0) {
        staged.clear();
        return true;
    }
    try {
        staged.assign(size, 0);
    } catch (const std::exception&) {
        return false;
    }
    return GuestCopyIn_nid_no_patch(staged.data(), guest, size);
}

int npUserId_nid_no_patch = -1;

int EnsureNpUserId_nid_no_patch(int* slot) {
    UserServiceInitParam params{0x2BC};
    const int initialized = sceUserServiceInitialize(&params);
    if (initialized != 0 && initialized != USER_SERVICE_ERROR_ALREADY_INITIALIZED) return initialized;
    int userId = -1;
    const int got = sceUserServiceGetInitialUser(&userId);
    if (got != 0) return got;
    if (userId == -1) return -1;
    *slot = userId;
    return 0;
}

bool CopyCStringOut_nid_no_patch(char* out, const char* str, std::size_t max) {
    if (!out || max == 0) return false;
    std::size_t length = 0;
    while (length < max && str[length] != '\0') ++length;
    const std::size_t count = length < max ? length + 1 : max;
    if (!GuestCopyOut_nid_no_patch(out, str, count)) return false;
    if (count == max) {
        const char terminator = '\0';
        if (!GuestCopyOut_nid_no_patch(out + max - 1, &terminator, 1)) return false;
    }
    return true;
}

}

namespace {

bool shareLogReady = false;
bool shareFeature2Hidden = false;
constexpr int RN_SHARE_ERROR_INVALID_PARAM = static_cast<int>(0x81960002);

void ShareCopyMessage_nid_no_patch(char* destination, const char* text) {
    std::size_t length = 0;
    while (text[length] != '\0') ++length;
    std::size_t count = length + 1;
    if (count > 0x400) count = 0x400;
    if (!GuestCopyOut_nid_no_patch(destination, text, count - 1)) return;
    const char terminator = '\0';
    GuestCopyOut_nid_no_patch(destination + count - 1, &terminator, 1);
}

int ShareReportError_nid_no_patch(char* message, int code, bool permitSpecial) {
    if (!message) return code;
    const int folded = code + 0x7E69FFFF;
    const char* text = "Unknown error";
    int mapped = code;
    if (folded >= 0 && folded <= 0xB && ((0xC03 >> folded) & 1) != 0) {
        text = "Internal error";
    } else if (folded == 7) {
        text = "Unsupported feature";
        if (permitSpecial) mapped = 0x81960008;
    }
    ShareCopyMessage_nid_no_patch(message, text);
    return mapped;
}

}

extern "C" {

int APS5_VABI CheckSystemEvents() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceDialogBrowseCategory() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceDialogBrowseProduct() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceDialogInit() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceDialogRedeemPromotionCode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceHidePsStoreIcon() {
    return sceNpCommerceHidePsStoreIcon();
}

int APS5_VABI CommerceSetPsStoreIconLayout(int layout) {
    if (layout != 2) layout = (layout == 1) ? 1 : 0;
    return sceNpCommerceSetPsStoreIconLayout(layout);
}

int APS5_VABI CommerceShowPsStoreIcon(int pos) {
    if (pos != 2) pos = (pos == 1) ? 1 : 0;
    return sceNpCommerceShowPsStoreIcon(pos);
}

int APS5_VABI DisableSystemMedia() {
    return sceSystemServiceDisableMediaPlay();
}

int APS5_VABI ErrorDialogClose() {
    return sceErrorDialogClose();
}

int APS5_VABI ErrorDialogInit() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI ErrorDialogOpen() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAccountAgeA(std::uint8_t* age) {
    const int reqId = sceNpCreateRequest();
    if (reqId < 0) return reqId;
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) {
            sceNpDeleteRequest(reqId);
            return ensured;
        }
    }
    const int result = sceNpGetAccountAge(reqId, npUserId_nid_no_patch, age);
    sceNpDeleteRequest(reqId);
    return result;
}

int APS5_VABI GetAccountCountryA(char* countryCode) {
    char local[4] = {};
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    const int result = sceNpGetAccountCountryA(npUserId_nid_no_patch, local);
    if (result < 0) return result;
    if (countryCode) CopyCStringOut_nid_no_patch(countryCode, local, 3);
    return result;
}

int APS5_VABI GetAccountIdA(std::uint64_t* accountId) {
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    return sceNpGetAccountIdA(npUserId_nid_no_patch, accountId);
}

int APS5_VABI GetAccountLanguage2(char* language) {
    const int reqId = sceNpCreateRequest();
    if (reqId < 0) return reqId;
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) {
            sceNpDeleteRequest(reqId);
            return ensured;
        }
    }
    char local[0x24] = {};
    const int result = sceNpGetAccountLanguage2(reqId, npUserId_nid_no_patch, local);
    sceNpDeleteRequest(reqId);
    if (result < 0) return result;
    if (language) CopyCStringOut_nid_no_patch(language, local, sizeof(local));
    return result;
}

int APS5_VABI GetAuthorizationCode(const char* apiGroup, const void* issuer, char* code, int* issuerId) {
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    std::vector<unsigned char> hostGroup;
    if (!StageIn_nid_no_patch(hostGroup, reinterpret_cast<const unsigned char*>(apiGroup), 0x81)) return 0;
    hostGroup.resize(0x81, 0);
    const int reqId = sceNpAuthCreateRequest();
    if (reqId < 0) return reqId;
    struct AuthCodeParam {
        std::uint64_t structSize;
        int userId;
        int reserved;
        const char* group;
        const void* extra;
    };
    static_assert(sizeof(AuthCodeParam) == 0x20);
    AuthCodeParam params{0x20, npUserId_nid_no_patch, 0, reinterpret_cast<const char*>(hostGroup.data()), issuer};
    std::vector<unsigned char> hostCode(0x81, 0);
    const int result = sceNpAuthGetAuthorizationCodeV3(reqId, &params, hostCode.data(), issuerId);
    sceNpAuthDeleteRequest(reqId);
    if (result < 0) return result;
    if (code) CopyCStringOut_nid_no_patch(code, reinterpret_cast<const char*>(hostCode.data()), hostCode.size());
    return result;
}

int APS5_VABI GetClosedCaptionSettings(int* value) {
    return sceSystemServiceParamGetInt(0x64, value);
}

int APS5_VABI GetOnlineId(char* onlineId) {
    NpOnlineId local{};
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    const int result = sceNpGetOnlineId(npUserId_nid_no_patch, &local);
    if (result < 0) return result;
    if (onlineId) CopyCStringOut_nid_no_patch(onlineId, local.data, 0x11);
    return result;
}

int APS5_VABI GetProcessTime(std::uint64_t* processTime) {
    const std::uint64_t value = sceKernelGetProcessTime();
    if (!GuestCopyOut_nid_no_patch(processTime, &value, sizeof(value))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI GetVideoOutputStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetVideoOutputStatusInt() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI Hide() {
    return sceSystemServiceHideSplashScreen();
}

int APS5_VABI IsDebuggingSupported() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpWebAbortRequest(std::int64_t requestId) {
    return sceNpWebApi2AbortRequest(requestId);
}

int APS5_VABI NpWebDeleteRequest(std::int64_t requestId) {
    return sceNpWebApi2DeleteRequest(requestId);
}

int APS5_VABI NpWebInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpWebReadData(std::int64_t requestId, void* data, std::size_t size) {
    return sceNpWebApi2ReadData(requestId, data, size);
}

int APS5_VABI NpWebTerminate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI OpenClosedCaptionAdvancedSettings() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI OpenClosedCaptionSettings() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libReactNativeWebAppLauncherShareFeaturePermit_nid_no_patch(std::uint32_t featureFlags, char* message) {
    if ((featureFlags & 2u) != 0 && shareLogReady) {
        shareFeature2Hidden = false;
        return 0;
    }
    const int result = sceShareFeaturePermit(featureFlags);
    if (result == 0) {
        if ((featureFlags & 2u) != 0) shareFeature2Hidden = false;
        return 0;
    }
    return ShareReportError_nid_no_patch(message, result, true);
}
APS5_EXPORT("wTMarn0GErU", libReactNativeWebAppLauncherShareFeaturePermit_nid_no_patch);

int APS5_VABI libReactNativeWebAppLauncherShareFeatureProhibit_nid_no_patch(std::uint32_t featureFlags, char* message) {
    const int result = sceShareFeatureProhibit(featureFlags);
    if (result == 0) {
        if ((featureFlags & 2u) != 0) shareFeature2Hidden = true;
        return 0;
    }
    return ShareReportError_nid_no_patch(message, result, false);
}
APS5_EXPORT("4Lx3K-A682o", libReactNativeWebAppLauncherShareFeatureProhibit_nid_no_patch);

int APS5_VABI libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(std::uint32_t featureFlag, char* status, char* message) {
    ShareCurrentStatus current{};
    const int result = sceShareGetCurrentStatus(featureFlag, &current);
    if (result != 0) {
        if (!message) return result;
        return ShareReportError_nid_no_patch(message, result, false);
    }
    if (!status) return RN_SHARE_ERROR_INVALID_PARAM;
    const char zero = 0;
    if (!GuestCopyOut_nid_no_patch(status, &zero, 1)) return RN_SHARE_ERROR_INVALID_PARAM;
    if (featureFlag == 4) {
        if (current.reserved[0] != 0) {
            const char shown = 2;
            if (!GuestCopyOut_nid_no_patch(status, &shown, 1)) return RN_SHARE_ERROR_INVALID_PARAM;
        }
        return 0;
    }
    if (featureFlag != 1) return 0;
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    for (int i = 0; i < 4; ++i) {
        first |= static_cast<std::uint32_t>(current.reserved[i]) << (i * 8);
        second |= static_cast<std::uint32_t>(current.reserved[4 + i]) << (i * 8);
    }
    char value = 0;
    if (first != 0) {
        value = static_cast<char>(first & 0xFFu);
    } else if (second != 0) {
        value = static_cast<char>(second & 0xFFu);
    } else {
        return 0;
    }
    if (!GuestCopyOut_nid_no_patch(status, &value, 1)) return RN_SHARE_ERROR_INVALID_PARAM;
    return 0;
}
APS5_EXPORT("EZb6o3iQ36c", libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch);

int APS5_VABI libReactNativeWebAppLauncherShareInitialize_nid_no_patch() {
    if (sceSysmoduleLoadModule(0x10F) != 0) return -1;
    return sceShareInitialize(0x20000, 0x2BC, 0x1FFF);
}
APS5_EXPORT("+GG9O5nkoLg", libReactNativeWebAppLauncherShareInitialize_nid_no_patch);

int APS5_VABI libReactNativeWebAppLauncherShareTerminate_nid_no_patch() {
    return sceShareTerminate();
}
APS5_EXPORT("9PxZzPbFSAo", libReactNativeWebAppLauncherShareTerminate_nid_no_patch);

int APS5_VABI SoundInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SoundLoad() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SoundPlay() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SoundTerminate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SpeechCancel() {
    return sceTextToSpeech2Cancel();
}

int APS5_VABI SpeechClose() {
    return sceTextToSpeech2Close();
}

int APS5_VABI SpeechInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SpeechSpeak() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SpeechStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SpeechTerminate() {
    return sceTextToSpeech2Terminate();
}

int APS5_VABI SystemDialogInit() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SystemDialogOpen() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SystemServiceParamGetInt(int paramId, int* value) {
    return sceSystemServiceParamGetInt(paramId, value);
}

int APS5_VABI SystemServiceParamGetString(int paramId, char* buf, std::size_t bufSize) {
    return sceSystemServiceParamGetString(paramId, buf, bufSize);
}

}

extern "C" {

int APS5_VABI EnableSystemMusic() {
    return sceSystemServiceReenableMusicPlayer();
}

int APS5_VABI SpeechSystemSettings() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libReactNativeWebAppLauncherInventory_41blU2JCqLQ_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("41blU2JCqLQ", libReactNativeWebAppLauncherInventory_41blU2JCqLQ_nid_no_patch);

int APS5_VABI GetAccountPsPlusStatus(bool* isMember) {
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    bool member = false;
    const int result = sceNpIsPlusMember(npUserId_nid_no_patch, &member);
    if (result != 0) return result;
    if (!isMember) return 0;
    const std::uint8_t value = member ? 1 : 0;
    if (!GuestCopyOut_nid_no_patch(isMember, &value, sizeof(value))) return result;
    return 0;
}

int APS5_VABI RegisterSystemEventCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetNetworkConnectionType() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpWebSendRequest() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI DisableSystemMusic() {
    return sceSystemServiceDisableMusicPlayer();
}

int APS5_VABI EnableSystemMedia() {
    return sceSystemServiceReenableMediaPlay();
}

int APS5_VABI CommerceDialogCheckout() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CommerceDialogBrowsePsPlus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpWebCreateRequest() {
    NotImplemented_nid_no_patch(__func__);
}

}

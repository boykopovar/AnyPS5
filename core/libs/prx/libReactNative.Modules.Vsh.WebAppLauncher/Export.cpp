#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libSceCommonDialog/include/Api.hpp"
#include "prx/libSceErrorDialog/include/Api.hpp"
#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceNetCtl/include/NetCtl.hpp"
#include "prx/libSceNgs2/include/Api.hpp"
#include "prx/libSceNpAuth/include/Api.hpp"
#include "prx/libSceNpCommerce/include/Api.hpp"
#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libSceNpWebApi2/include/Api.hpp"
#include "prx/libSceMsgDialog/include/Api.hpp"
#include "prx/libSceShare/include/Api.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include "prx/libSceSysmodule/include/Api.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceTextToSpeech2/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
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
void* sysEventCallback_nid_no_patch = nullptr;
void* sysEventUserdata_nid_no_patch = nullptr;
bool sysUiNotified_nid_no_patch = false;
bool sysBackgroundNotified_nid_no_patch = false;
int npWebNetPool_nid_no_patch = -1;
int npWebSslId_nid_no_patch = -1;
int npWebHttp2Id_nid_no_patch = -1;
int npWebHttpId_nid_no_patch = -1;
int npWebLibCtxId_nid_no_patch = -1;
int npWebUserCtxId_nid_no_patch = -1;
int npWebAsmCtxId_nid_no_patch = -1;
unsigned char npWebScratch_nid_no_patch[0x410] = {};

using SysEventCallback_nid_no_patch = void (APS5_VABI*)(const char* name, const void* data, void* userdata);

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
bool commerceInitDone = false;

int NpCommerceDialogRun_nid_no_patch(NpCommerceDialogParam* param) {
    int result = sceNpCommerceDialogInitialize();
    if (result < 0 && result != COMMON_DIALOG_ERROR_ALREADY_INITIALIZED &&
        result != COMMON_DIALOG_ERROR_ALREADY_SYSTEM_INITIALIZED) {
        return result;
    }
    param->base.magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(param) - 0x3F2E5EF7u);
    result = sceNpCommerceDialogOpen(param);
    if (result < 0) return result;
    for (;;) {
        result = sceNpCommerceDialogUpdateStatus();
        if (result == 3) break;
        sceKernelUsleep_nid_postfix(0x2710);
    }
    NpCommerceDialogResult dialogResult{};
    result = sceNpCommerceDialogGetResult(&dialogResult);
    if (result < 0) return result;
    sceNpCommerceDialogTerminate();
    return dialogResult.result;
}

int EnsureCommerceUser_nid_no_patch() {
    if (npUserId_nid_no_patch != -1) return 0;
    return EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
}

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

void APS5_VABI CheckSystemEvents() {
    SystemServiceStatus status{};
    if (sceSystemServiceGetStatus(&status) == 0 && status.event_num > 0) {
        for (int i = 0; i < status.event_num; ++i) {
            SystemServiceEvent event{};
            if (sceSystemServiceReceiveEvent(&event) != 0) continue;
            auto callback = reinterpret_cast<SysEventCallback_nid_no_patch>(sysEventCallback_nid_no_patch);
            if (!callback) continue;
            if (event.event_type == 0x10000000) {
                callback("AppResume", nullptr, sysEventUserdata_nid_no_patch);
            } else if (event.event_type == 0x10000007) {
                callback("AppLaunch", event.data + 4, sysEventUserdata_nid_no_patch);
            }
        }
    }
    auto callback = reinterpret_cast<SysEventCallback_nid_no_patch>(sysEventCallback_nid_no_patch);
    if (status.is_system_ui_overlaid) {
        if (sysUiNotified_nid_no_patch) return;
        sysUiNotified_nid_no_patch = true;
        if (callback) callback("SystemUI", nullptr, sysEventUserdata_nid_no_patch);
        return;
    }
    if (status.is_in_background_execution) {
        if (sysBackgroundNotified_nid_no_patch) return;
        sysBackgroundNotified_nid_no_patch = true;
        if (callback) callback("Background", nullptr, sysEventUserdata_nid_no_patch);
        return;
    }
    if (!sysUiNotified_nid_no_patch && !sysBackgroundNotified_nid_no_patch) return;
    sysUiNotified_nid_no_patch = false;
    sysBackgroundNotified_nid_no_patch = false;
    if (callback) callback("Foreground", nullptr, sysEventUserdata_nid_no_patch);
}

int APS5_VABI CommerceDialogBrowseCategory(const void* unused, int option, const char* name) {
    (void)unused;
    NpCommerceDialogParam param{};
    param.base.size = sizeof(param.base);
    param.size = sizeof(param);
    param.userId = npUserId_nid_no_patch;
    param.mode = 0;
    param.option = static_cast<std::uint32_t>(option);
    if (name && name[0] != '\0') {
        param.products = &name;
        param.productCount = 1;
        param.padding = 1;
    }
    return NpCommerceDialogRun_nid_no_patch(&param);
}

int APS5_VABI CommerceDialogBrowseProduct(const void* unused, int option, const char* name) {
    (void)unused;
    NpCommerceDialogParam param{};
    param.base.size = sizeof(param.base);
    param.size = sizeof(param);
    param.userId = npUserId_nid_no_patch;
    param.mode = 1;
    param.option = static_cast<std::uint32_t>(option);
    param.products = &name;
    param.productCount = 1;
    param.padding = 1;
    return NpCommerceDialogRun_nid_no_patch(&param);
}

int APS5_VABI CommerceDialogInit() {
    const int ensured = EnsureCommerceUser_nid_no_patch();
    if (ensured != 0) return ensured;
    const int result = sceCommonDialogInitialize();
    if (result < 0 && result != COMMON_DIALOG_ERROR_ALREADY_INITIALIZED &&
        result != COMMON_DIALOG_ERROR_ALREADY_SYSTEM_INITIALIZED) {
        return result;
    }
    commerceInitDone = true;
    return result;
}

int APS5_VABI CommerceDialogRedeemPromotionCode(const void* unused, const char* code, const void* unused2) {
    (void)unused;
    (void)unused2;
    NpCommerceDialogParam param{};
    param.base.size = sizeof(param.base);
    param.size = sizeof(param);
    param.userId = npUserId_nid_no_patch;
    param.mode = 2;
    if (code && code[0] != '\0') {
        param.products = &code;
        param.productCount = 1;
        param.padding = 1;
    }
    return NpCommerceDialogRun_nid_no_patch(&param);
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
    const int loaded = sceSysmoduleLoadModule(0xAC);
    if (loaded != 0) return loaded;
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    return sceCommonDialogInitialize();
}

int APS5_VABI ErrorDialogOpen(int errorCode) {
    const int initialized = sceErrorDialogInitialize();
    if (initialized < 0 && initialized != 0x80ED0002) return initialized;
    struct ErrorDialogParam {
        std::int32_t size;
        std::int32_t code;
        std::int32_t userId;
        std::int32_t reserved;
    };
    static_assert(sizeof(ErrorDialogParam) == 16);
    ErrorDialogParam param{16, errorCode, npUserId_nid_no_patch, 0};
    const int opened = sceErrorDialogOpen(&param);
    if (opened < 0) return opened;
    for (;;) {
        const int status = sceErrorDialogUpdateStatus();
        if (status == 3) break;
        sceKernelUsleep_nid_postfix(0x2710);
    }
    return sceErrorDialogTerminate();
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

int APS5_VABI GetVideoOutputStatus(std::int32_t* resolution, std::int32_t* dynamicRange, std::int32_t* fieldA, std::int32_t* fieldB, std::uint64_t* refreshRate) {
    (void)resolution;
    (void)dynamicRange;
    (void)fieldA;
    (void)fieldB;
    (void)refreshRate;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetVideoOutputStatusInt(std::int32_t* resolution, std::int32_t* dynamicRange, std::int32_t* fieldA, std::int32_t* fieldB, std::uint64_t* refreshRate) {
    (void)resolution;
    (void)dynamicRange;
    (void)fieldA;
    (void)fieldB;
    (void)refreshRate;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI Hide() {
    return sceSystemServiceHideSplashScreen();
}

int ReadDipsw_nid_no_patch(int index, std::uint64_t request) {
    const int fd = _open_nid_postfix("/dev/dipsw", 0);
    if (fd < 0) {
        const int error = sceKernelError(errno);
        printf_nid_postfix("dipsw [0x%02x]: %s failed, err = 0x%08x\n", index, "open", error);
        return error;
    }
    int value = 0;
    const int result = _ioctl_nid_postfix(fd, request, &value);
    if (result < 0) {
        const int error = sceKernelError(errno);
        printf_nid_postfix("dipsw [0x%02x]: %s failed, err = 0x%08x\n", index, "ioctl", error);
        _close_nid_postfix(fd);
        return error;
    }
    _close_nid_postfix(fd);
    return value;
}

int APS5_VABI IsDebuggingSupported() {
    if (ReadDipsw_nid_no_patch(6, 0x40048806u) != 0) return 1;
    return ReadDipsw_nid_no_patch(7, 0x40048807u) != 0 ? 1 : 0;
}

int APS5_VABI NpWebAbortRequest(std::int64_t requestId) {
    return sceNpWebApi2AbortRequest(requestId);
}

int APS5_VABI NpWebDeleteRequest(std::int64_t requestId) {
    return sceNpWebApi2DeleteRequest(requestId);
}

int APS5_VABI NpWebInitialize() {
    std::memset(npWebScratch_nid_no_patch, 0, sizeof(npWebScratch_nid_no_patch));
    const int pool = sceNetPoolCreate("WebAppLauncher", 0x4000, 0);
    if (pool < 0) return pool;
    npWebNetPool_nid_no_patch = pool;
    const int ssl = sceSslInit_nid_postfix(0x60000);
    if (ssl < 0) return ssl;
    npWebSslId_nid_no_patch = ssl;
    const int http2 = sceHttp2Init(pool, ssl, 0x80000, 1);
    if (http2 < 0) return http2;
    npWebHttp2Id_nid_no_patch = http2;
    const int http = sceHttpInit_nid_postfix(pool, ssl, 0x80000);
    if (http < 0) return http;
    npWebHttpId_nid_no_patch = http;
    NpWebApi2IntInitializeArgs args{};
    args.lib_http_ctx_id = http2;
    args.pool_size = 0;
    args.name = "SceWebAppLauncher";
    args.struct_size = sizeof(NpWebApi2IntInitializeArgs);
    const int libCtx = sceNpWebApi2IntInitialize(&args);
    if (libCtx < 0) return libCtx;
    npWebLibCtxId_nid_no_patch = libCtx;
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
        if (npUserId_nid_no_patch == -1) return -1;
    }
    const int userCtx = sceNpWebApi2CreateUserContext(libCtx, npUserId_nid_no_patch);
    if (userCtx < 0) return userCtx;
    npWebUserCtxId_nid_no_patch = userCtx;
    SceNpAsmClientResourceContextParams asmParams{};
    asmParams.httpCtxId = http;
    asmParams.mallocFn = std::malloc;
    asmParams.reallocFn = std::realloc;
    asmParams.freeFn = std::free;
    const int asmResult =
        sceNpAsmClientCreateResourceContext(&asmParams, &npWebAsmCtxId_nid_no_patch, std::malloc);
    if (asmResult < 0) return asmResult;
    return 0;
}

int APS5_VABI NpWebReadData(std::int64_t requestId, void* data, std::size_t size) {
    return sceNpWebApi2ReadData(requestId, data, size);
}

int APS5_VABI NpWebTerminate() {
    if (npWebUserCtxId_nid_no_patch != -1) {
        sceNpWebApi2DeleteUserContext(npWebUserCtxId_nid_no_patch);
        npWebUserCtxId_nid_no_patch = -1;
    }
    if (npWebLibCtxId_nid_no_patch != -1) {
        sceNpWebApi2Terminate(npWebLibCtxId_nid_no_patch);
        npWebLibCtxId_nid_no_patch = -1;
    }
    if (npWebAsmCtxId_nid_no_patch != -1) {
        sceNpAsmClientDeleteResourceContext(npWebAsmCtxId_nid_no_patch);
        npWebAsmCtxId_nid_no_patch = -1;
    }
    if (npWebHttp2Id_nid_no_patch != -1) {
        sceHttp2Term(npWebHttp2Id_nid_no_patch);
        npWebHttp2Id_nid_no_patch = -1;
    }
    if (npWebHttpId_nid_no_patch != -1) {
        sceHttpTerm_nid_postfix(npWebHttpId_nid_no_patch);
        npWebHttpId_nid_no_patch = -1;
    }
    if (npWebSslId_nid_no_patch != -1) {
        sceSslTerm_nid_postfix(npWebSslId_nid_no_patch);
        npWebSslId_nid_no_patch = -1;
    }
    if (npWebNetPool_nid_no_patch != -1) {
        sceNetPoolDestroy(npWebNetPool_nid_no_patch);
        npWebNetPool_nid_no_patch = -1;
    }
    return 0;
}

int APS5_VABI OpenClosedCaptionAdvancedSettings() {
    return sceSystemServiceShowClosedCaptionAdvancedSettings();
}

int APS5_VABI OpenClosedCaptionSettings() {
    return sceSystemServiceShowClosedCaptionSettings();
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

namespace {

struct SoundWaveEntry {
    void* image;
    void* samples;
    std::uint64_t imageSize;
    std::uint64_t dataSize;
    std::uint8_t unitByte;
    std::uint8_t pad[7];
    Ngs2WaveformInfo info;
};

struct SoundPlayerState {
    std::uint64_t unused;
    PthreadRwlock lock;
    std::int16_t* buffer;
    std::uint32_t capacity;
    std::uint32_t readPos;
    std::uint32_t writePos;
};

bool soundInit_nid_no_patch = false;
AudioOut2UserHandle soundUser_nid_no_patch = static_cast<AudioOut2UserHandle>(-1);
AudioOut2PortHandle soundPort_nid_no_patch = static_cast<AudioOut2PortHandle>(-1);
AudioOut2ContextHandle soundCtx_nid_no_patch = static_cast<AudioOut2ContextHandle>(-1);
void* soundCtxMem_nid_no_patch = nullptr;
std::uint8_t soundResample_nid_no_patch = 0x02;
std::map<std::string, SoundWaveEntry> soundRegistry_nid_no_patch;
bool soundRun_nid_no_patch = false;
Pthread soundThread_nid_no_patch = nullptr;
SoundPlayerState soundPlayer_nid_no_patch{};

bool SoundStagePath_nid_no_patch(std::string& staged, const char* guest) {
    staged.clear();
    if (guest == nullptr) return false;
    for (std::size_t i = 0; i < 0x1000; ++i) {
        char c = 0;
        if (!GuestCopyIn_nid_no_patch(&c, guest + i, 1)) return false;
        if (c == '\0') return true;
        staged.push_back(c);
    }
    return false;
}

std::int16_t SoundSaturate_nid_no_patch(std::int32_t sum) {
    if (sum > 0x7FFF) return 0x7FFF;
    if (sum < -0x8000) return static_cast<std::int16_t>(0x8000);
    return static_cast<std::int16_t>(sum);
}

int SoundReadWholeFile_nid_no_patch(const char* path, void** outBuf, std::uint64_t* outSize) {
    const int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0) return fd;
    FileStat sb{};
    const int sized = sceKernelFstat(fd, &sb);
    if (sized < 0) {
        sceKernelClose(fd);
        return sized;
    }
    void* const buf = std::malloc(static_cast<std::size_t>(sb.st_size));
    if (buf == nullptr) {
        sceKernelClose(fd);
        return -2;
    }
    const std::int32_t got = static_cast<std::int32_t>(sceKernelRead(fd, buf, static_cast<std::size_t>(sb.st_size)));
    sceKernelClose(fd);
    if (got < 0) {
        std::free(buf);
        return got;
    }
    *outBuf = buf;
    *outSize = static_cast<std::uint64_t>(sb.st_size);
    return 0;
}

int SoundIsDirectory_nid_no_patch(const char* path) {
    if (path == nullptr) return -1;
    FileStat sb{};
    if (stat_nid_postfix(path, &sb) != 0) return 0;
    return ((sb.st_mode & 0xF000u) == 0x4000u) ? 1 : 0;
}

int SoundEnumerate_nid_no_patch(const char* path, std::vector<std::string>& out) {
    const int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    if (fd < 0) return fd;
    FileStat sb{};
    const int sized = sceKernelFstat(fd, &sb);
    if (sized < 0) {
        sceKernelClose(fd);
        return sized;
    }
    const std::uint64_t bounded = static_cast<std::uint64_t>(sb.st_size) < 0x10000u ? static_cast<std::uint64_t>(sb.st_size) : 0x10000u;
    const std::uint64_t block = sb.st_blksize;
    std::uint64_t bufSize = ((block + bounded - 1) / block) * block;
    if (bufSize == 0) bufSize = block;
    char* const buf = static_cast<char*>(std::malloc(static_cast<std::size_t>(bufSize)));
    if (buf == nullptr) {
        sceKernelClose(fd);
        return -2;
    }
    const int got = sceKernelGetdents(fd, buf, static_cast<int>(bufSize));
    if (got < 0) {
        std::free(buf);
        sceKernelClose(fd);
        return got;
    }
    std::uint32_t offset = 0;
    while (offset < static_cast<std::uint32_t>(got)) {
        const char* const entry = buf + offset;
        std::uint32_t number = 0;
        std::uint16_t reclen = 0;
        std::memcpy(&number, entry, sizeof(number));
        std::memcpy(&reclen, entry + 4, sizeof(reclen));
        if (number != 0 && entry[6] == 8) {
            std::string full = path;
            if (!full.empty() && full.back() != '/') full += '/';
            full += entry + 8;
            out.push_back(full);
        }
        offset += reclen;
    }
    std::free(buf);
    sceKernelClose(fd);
    return 0;
}

int SoundFormat_nid_no_patch(const SoundWaveEntry* entry) {
    const std::uint32_t type = entry->info.format.waveform_type;
    const std::uint32_t channels = entry->info.format.num_channels;
    if (type == 0x18) {
        if (channels == 1) return 0x100;
        if (channels == 8) return 0x880;
        if (channels == 2) return 0x200;
        return -1;
    }
    if (type == 0x12) {
        if (channels == 1) return 0x101;
        if (channels == 8) return 0x881;
        if (channels == 2) return 0x201;
        return -1;
    }
    return 0;
}

int SoundTruncate_nid_no_patch(float value) {
    if (!(value > -2147483649.0f) || !(value < 2147483648.0f)) return INT32_MIN;
    return static_cast<int>(value);
}

int SoundShapePcm_nid_no_patch(SoundWaveEntry* entry, int mode) {
    const void* samples = entry->samples;
    if (samples == nullptr) return 0;
    const std::uint32_t channels = entry->info.format.num_channels;
    if (channels == 0) return 0;
    if (mode != 2) return 0;
    if (entry->unitByte / channels != 2) return 0;
    if (channels - 1u > 7u) return 0;
    if (channels == 2) return 1;
    if (channels != 1 && channels != 6 && channels != 8) return 0;
    const std::uint32_t count = entry->info.num_samples;
    const std::uint64_t bytes = static_cast<std::uint64_t>(count) * 4u;
    void* const fresh = std::malloc(static_cast<std::size_t>(bytes));
    if (fresh == nullptr) return 0;
    const auto* in = static_cast<const std::int16_t*>(samples);
    auto* out = static_cast<std::int16_t*>(fresh);
    if (channels == 1) {
        const std::uintptr_t srcBegin = reinterpret_cast<std::uintptr_t>(in);
        const std::uintptr_t dstBegin = reinterpret_cast<std::uintptr_t>(out);
        bool overlap = false;
        if (count > 3) {
            const std::uintptr_t srcEnd = srcBegin + static_cast<std::uintptr_t>(count) * 2u;
            const std::uintptr_t dstEnd = dstBegin + static_cast<std::uintptr_t>(count) * 4u;
            overlap = dstBegin < srcEnd && srcBegin < dstEnd;
        }
        if (overlap) {
            std::vector<std::int16_t> staged(in, in + count);
            for (std::uint32_t i = 0; i < count; ++i) {
                out[i * 2] = staged[i];
                out[i * 2 + 1] = staged[i];
            }
        } else {
            for (std::uint32_t i = 0; i < count; ++i) {
                out[i * 2] = in[i];
                out[i * 2 + 1] = in[i];
            }
        }
    } else {
        std::uint32_t mixBits = 0x3F34FDF4u;
        float mix = 0.0f;
        std::memcpy(&mix, &mixBits, sizeof(mix));
        const std::uint32_t stride = channels == 6 ? 6u : 8u;
        const std::uint32_t rear = channels == 6 ? 4u : 6u;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::int16_t* frame = in + i * stride;
            const float left =
                (static_cast<float>(frame[0]) + static_cast<float>(frame[2]) * mix) + static_cast<float>(frame[rear]) * mix;
            const float right =
                (static_cast<float>(frame[1]) + static_cast<float>(frame[2]) * mix) + static_cast<float>(frame[rear + 1]) * mix;
            out[i * 2] = SoundSaturate_nid_no_patch(SoundTruncate_nid_no_patch(left));
            out[i * 2 + 1] = SoundSaturate_nid_no_patch(SoundTruncate_nid_no_patch(right));
        }
    }
    std::free(entry->image);
    entry->image = fresh;
    entry->imageSize = bytes;
    entry->samples = fresh;
    entry->dataSize = bytes;
    entry->info.format.num_channels = 2;
    return 1;
}

int SoundProduce_nid_no_patch(SoundPlayerState* player, const std::int16_t* src, std::uint32_t count) {
    std::uint32_t done = 0;
    if (src == nullptr || player->buffer == nullptr || count == 0) return 0;
    for (;;) {
        const std::uint32_t size = player->capacity;
        const std::uint32_t read = player->readPos;
        const std::uint32_t write = player->writePos;
        const std::int32_t space = static_cast<std::int32_t>(~write + read + size) % static_cast<std::int32_t>(size);
        if (space <= 0) {
            scePthreadRwlockUnlock(&player->lock);
            sceKernelUsleep_nid_postfix(0x2710);
            scePthreadRwlockWrlock(&player->lock);
            continue;
        }
        std::uint32_t span = count - done;
        if (span > static_cast<std::uint32_t>(space)) span = static_cast<std::uint32_t>(space);
        std::uint32_t head = size - write;
        if (span < head) head = span;
        if (head != 0) std::memmove(player->buffer + write, src + done, head * sizeof(std::int16_t));
        player->writePos = write + head;
        const std::uint32_t tail = span - head;
        if (tail != 0) {
            std::memmove(player->buffer, src + done + head, tail * sizeof(std::int16_t));
            player->writePos = tail;
        }
        done += span;
        if (done >= count) return static_cast<int>(done);
    }
}

int SoundMix_nid_no_patch(SoundPlayerState* player, const std::int16_t* src, std::uint32_t count) {
    if (src == nullptr) return 0;
    scePthreadRwlockWrlock(&player->lock);
    std::int16_t* const buffer = player->buffer;
    if (buffer == nullptr) {
        scePthreadRwlockUnlock(&player->lock);
        return 0;
    }
    const std::int32_t size = static_cast<std::int32_t>(player->capacity);
    const std::int32_t read = static_cast<std::int32_t>(player->readPos);
    const std::uint32_t write = player->writePos;
    std::int32_t chunk = static_cast<std::int32_t>(write + static_cast<std::uint32_t>(size) - static_cast<std::uint32_t>(read)) % size;
    if (chunk > static_cast<std::int32_t>(count)) chunk = static_cast<std::int32_t>(count);
    std::int32_t first = static_cast<std::int32_t>(static_cast<std::uint32_t>(size) - static_cast<std::uint32_t>(read));
    if (chunk < first) first = chunk;
    if (chunk != 0) {
        const std::int16_t* mixed = src;
        if (first > 0) {
            for (std::int32_t i = 0; i < first; ++i) buffer[read + i] = SoundSaturate_nid_no_patch(buffer[read + i] + mixed[i]);
            mixed += first;
        }
        const std::int32_t rest = chunk - first;
        if (rest > 0) {
            for (std::int32_t i = 0; i < rest; ++i) buffer[i] = SoundSaturate_nid_no_patch(buffer[i] + mixed[i]);
            mixed += rest;
        }
        const std::int32_t tail = static_cast<std::int32_t>(count) - chunk;
        if (tail > 0) SoundProduce_nid_no_patch(player, mixed, static_cast<std::uint32_t>(tail));
    } else if (count != 0) {
        SoundProduce_nid_no_patch(player, src, count);
    }
    scePthreadRwlockUnlock(&player->lock);
    return static_cast<int>(count);
}

void* APS5_VABI SoundThreadEntry_nid_no_patch(void* arg) {
    std::int16_t local[0x800];
    for (;;) {
        if (soundRegistry_nid_no_patch.empty()) return arg;
        std::uint32_t channels = soundRegistry_nid_no_patch.begin()->second.info.format.num_channels;
        if (channels == 0) channels = 1;
        if (channels > 8) return arg;
        if (!soundRun_nid_no_patch) {
            scePthreadExit(nullptr);
            return arg;
        }
        const std::uint32_t frames = channels << 8;
        std::memset(local, 0, sizeof(local));
        SoundPlayerState* const player = &soundPlayer_nid_no_patch;
        scePthreadRwlockRdlock(&player->lock);
        bool ready = player->buffer != nullptr;
        std::uint32_t size = 0;
        std::uint32_t write = 0;
        std::uint32_t read = 0;
        std::uint32_t take = 0;
        if (ready) {
            size = player->capacity;
            write = player->writePos;
            read = player->readPos;
            const std::int32_t avail = static_cast<std::int32_t>(write + size - read) % static_cast<std::int32_t>(size);
            scePthreadRwlockUnlock(&player->lock);
            if (avail <= 0) {
                ready = false;
            } else {
                scePthreadRwlockRdlock(&player->lock);
                take = static_cast<std::uint32_t>(avail);
                if (take > frames) take = frames;
                if (player->buffer == nullptr) {
                    scePthreadRwlockUnlock(&player->lock);
                    ready = false;
                } else {
                    size = player->capacity;
                    write = player->writePos;
                    read = player->readPos;
                    const std::int32_t again = static_cast<std::int32_t>(write + size - read) % static_cast<std::int32_t>(size);
                    if (again < static_cast<std::int32_t>(take)) {
                        scePthreadRwlockUnlock(&player->lock);
                        ready = false;
                    }
                }
            }
        } else {
            scePthreadRwlockUnlock(&player->lock);
        }
        if (ready) {
            std::uint32_t head = size - read;
            if (take < head) head = take;
            if (head > 0) {
                std::memmove(local, player->buffer + read, head * sizeof(std::int16_t));
                player->readPos = read + head;
            }
            const std::uint32_t tail = take - head;
            if (static_cast<std::int32_t>(tail) > 0) {
                std::memmove(local + head, player->buffer, tail * sizeof(std::int16_t));
                player->readPos = tail;
            }
            scePthreadRwlockUnlock(&player->lock);
        }
        sceAudioOut2ContextAdvance(soundCtx_nid_no_patch);
        sceAudioOut2ContextPush(soundCtx_nid_no_patch, 1);
        if (soundRun_nid_no_patch) continue;
        scePthreadExit(nullptr);
        return arg;
    }
}

void SoundCleanupAll_nid_no_patch() {
    for (const auto& entry : soundRegistry_nid_no_patch) std::free(entry.second.image);
    soundRegistry_nid_no_patch.clear();
    if (soundPort_nid_no_patch != static_cast<AudioOut2PortHandle>(-1)) {
        sceAudioOut2PortDestroy(soundPort_nid_no_patch);
        soundPort_nid_no_patch = static_cast<AudioOut2PortHandle>(-1);
    }
    if (soundUser_nid_no_patch != static_cast<AudioOut2UserHandle>(-1)) {
        sceAudioOut2UserDestroy(soundUser_nid_no_patch);
        soundUser_nid_no_patch = static_cast<AudioOut2UserHandle>(-1);
    }
    if (soundCtx_nid_no_patch != static_cast<AudioOut2ContextHandle>(-1)) {
        sceAudioOut2ContextDestroy(soundCtx_nid_no_patch);
        soundCtx_nid_no_patch = static_cast<AudioOut2ContextHandle>(-1);
    }
    if (soundCtxMem_nid_no_patch != nullptr) {
        std::free(soundCtxMem_nid_no_patch);
        soundCtxMem_nid_no_patch = nullptr;
    }
    SoundPlayerState* const player = &soundPlayer_nid_no_patch;
    scePthreadRwlockWrlock(&player->lock);
    delete[] player->buffer;
    player->buffer = nullptr;
    player->capacity = 0;
    player->readPos = 0;
    player->writePos = 0;
    scePthreadRwlockUnlock(&player->lock);
    soundRun_nid_no_patch = false;
}

int SoundLoadSingle_nid_no_patch(const char* path) {
    if (path == nullptr) return -1;
    const std::string key = path;
    if (soundRegistry_nid_no_patch.find(key) != soundRegistry_nid_no_patch.end()) return 0;
    void* image = nullptr;
    std::uint64_t imageSize = 0;
    const int read = SoundReadWholeFile_nid_no_patch(path, &image, &imageSize);
    if (read < 0) {
        std::free(image);
        return read;
    }
    Ngs2WaveformInfo info{};
    const int parsed = sceNgs2ParseWaveformData(image, static_cast<std::size_t>(imageSize), &info);
    if (parsed < 0) {
        std::free(image);
        return parsed;
    }
    if (info.num_samples == 0 || info.format.num_channels == 0) {
        std::free(image);
        return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    }
    const std::uint32_t unit =
        static_cast<std::uint32_t>(info.data_size) / info.num_samples;
    soundResample_nid_no_patch = static_cast<std::uint8_t>(unit / info.format.num_channels);
    SoundWaveEntry entry{};
    entry.image = image;
    entry.imageSize = imageSize;
    entry.samples = static_cast<std::uint8_t*>(image) + info.data_offset;
    entry.dataSize = imageSize - info.data_offset;
    entry.unitByte = static_cast<std::uint8_t>(unit);
    entry.info = info;
    SoundShapePcm_nid_no_patch(&entry, 2);
    soundRegistry_nid_no_patch.emplace(key, entry);
    if (!soundRun_nid_no_patch) {
        AudioOut2PortParam portParam{};
        portParam.port_type = 0;
        portParam.data_format = static_cast<std::uint32_t>(SoundFormat_nid_no_patch(&entry));
        portParam.sampling_freq = 0xBB80;
        portParam.flags = 0;
        portParam.user_handle = soundUser_nid_no_patch;
        const int ported = sceAudioOut2PortCreate(soundCtx_nid_no_patch, &portParam, &soundPort_nid_no_patch);
        if (ported < 0) return ported;
        PthreadAttr attr = nullptr;
        scePthreadAttrInit(&attr);
        scePthreadAttrSetstacksize(&attr, 0x20000);
        scePthreadAttrSetinheritsched(&attr, 0);
        const KernelSchedParam sched{0x100};
        scePthreadAttrSetschedparam(&attr, &sched);
        soundRun_nid_no_patch = true;
        const int started = scePthreadCreate(&soundThread_nid_no_patch, &attr, SoundThreadEntry_nid_no_patch, nullptr, "WAL-SoundEffects");
        if (started < 0) {
            soundRun_nid_no_patch = false;
            return started;
        }
        return started;
    }
    return 0;
}

}

int APS5_VABI SoundInitialize() {
    if (soundInit_nid_no_patch) return 0;
    int status = sceSysmoduleLoadModuleInternal(0x80000001);
    if (status != 0) return status;
    status = sceSysmoduleLoadModule(0x0B);
    if (status != 0) return status;
    status = sceAudioOut2Initialize();
    if (status < 0 && status != static_cast<int>(0x80268004)) return status;
    AudioOut2ContextParam params{};
    sceAudioOut2ContextResetParam(&params);
    params.max_ports = 8;
    params.queue_depth = 1;
    params.num_grains = 256;
    params.flags = 1;
    std::size_t memSize = 0;
    status = sceAudioOut2ContextQueryMemory(&params, &memSize);
    if (status < 0) {
        SoundCleanupAll_nid_no_patch();
        return 0;
    }
    soundCtxMem_nid_no_patch = std::malloc(memSize);
    if (soundCtxMem_nid_no_patch == nullptr) {
        SoundCleanupAll_nid_no_patch();
        return 0;
    }
    status = sceAudioOut2ContextCreate(&params, soundCtxMem_nid_no_patch, memSize, &soundCtx_nid_no_patch);
    if (status < 0) {
        SoundCleanupAll_nid_no_patch();
        return status;
    }
    status = sceAudioOut2UserCreate(0xFF, &soundUser_nid_no_patch);
    if (status < 0) {
        SoundCleanupAll_nid_no_patch();
        return status;
    }
    SoundPlayerState* const player = &soundPlayer_nid_no_patch;
    if (player->lock == nullptr) scePthreadRwlockInit(&player->lock, nullptr, nullptr);
    scePthreadRwlockWrlock(&player->lock);
    delete[] player->buffer;
    player->buffer = nullptr;
    const std::uint32_t samples = 0x200000u / soundResample_nid_no_patch;
    player->buffer = new std::int16_t[samples * 2];
    player->capacity = samples;
    scePthreadRwlockUnlock(&player->lock);
    soundInit_nid_no_patch = true;
    return 0;
}

int APS5_VABI SoundLoad(const char* path) {
    std::string staged;
    if (!SoundStagePath_nid_no_patch(staged, path)) return -1;
    if (!soundInit_nid_no_patch) {
        const int inited = SoundInitialize();
        if (inited != 0) return inited;
    }
    if (SoundIsDirectory_nid_no_patch(staged.c_str()) == 0) return SoundLoadSingle_nid_no_patch(staged.c_str());
    std::vector<std::string> entries;
    const int listed = SoundEnumerate_nid_no_patch(staged.c_str(), entries);
    if (listed < 0) return listed;
    int loaded = 0;
    for (const auto& entry : entries) {
        if (SoundLoadSingle_nid_no_patch(entry.c_str()) == 0) ++loaded;
    }
    return loaded == 0 ? -4 : 0;
}

int APS5_VABI SoundPlay(const char* path) {
    std::string staged;
    if (!SoundStagePath_nid_no_patch(staged, path)) return -1;
    const auto found = soundRegistry_nid_no_patch.find(staged);
    if (found == soundRegistry_nid_no_patch.end()) return -3;
    const SoundWaveEntry& entry = found->second;
    SoundMix_nid_no_patch(&soundPlayer_nid_no_patch, static_cast<const std::int16_t*>(entry.samples), entry.info.format.num_channels * entry.info.num_samples);
    return 0;
}

void APS5_VABI SoundTerminate() {
    soundRun_nid_no_patch = false;
    scePthreadJoin(soundThread_nid_no_patch, nullptr);
    SoundCleanupAll_nid_no_patch();
    sceSysmoduleUnloadModule(0x0B);
    sceSysmoduleUnloadModuleInternal(0x80000001);
    soundInit_nid_no_patch = false;
}

int APS5_VABI SpeechCancel() {
    return sceTextToSpeech2Cancel();
}

int APS5_VABI SpeechClose() {
    return sceTextToSpeech2Close();
}

int APS5_VABI SpeechInitialize() {
    const int loaded = sceSysmoduleLoadModule(0x125);
    if (loaded != 0) return loaded;
    TextToSpeechInitParameter param{};
    param.version = 0x02000000;
    param.threadPriority = 0x6C02C0;
    param.cpuAffinity = 1;
    const int result = sceTextToSpeech2Initialize(&param);
    if (result != 0 && result != 0x81A10002) return result;
    return result;
}

int APS5_VABI SpeechSpeak(const char16_t* text, std::int32_t voice, std::int32_t volume, std::int32_t speed) {
    if (!text) return static_cast<int>(0x81A10001);
    TextToSpeechOpenParameter open{};
    open.language = 1;
    open.voiceType = static_cast<std::uint32_t>(voice);
    const int opened = sceTextToSpeech2Open(&open);
    if (opened != 0 && opened != 0x81A10005) return opened;
    const std::size_t length = wcsnlen_s_nid_postfix(text, 0x800);
    TextToSpeechSpeakParameter speak{};
    speak.text = text;
    speak.length = static_cast<std::uint32_t>(length);
    speak.mode = 2;
    speak.volume = static_cast<std::uint32_t>(volume);
    speak.speed = speed;
    return sceTextToSpeech2Speak(&speak);
}

int APS5_VABI SpeechStatus(std::int32_t* status) {
    if (!status) return static_cast<int>(0x81A10001);
    std::int32_t value = 0;
    const int result = sceTextToSpeech2GetSpeechStatus(&value);
    if (result != 0) return result;
    *status = value;
    return 0;
}

int APS5_VABI SpeechTerminate() {
    return sceTextToSpeech2Terminate();
}

int APS5_VABI SystemDialogInit() {
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    return sceCommonDialogInitialize();
}

int APS5_VABI SystemDialogOpen(int userData, int* result) {
    if (npUserId_nid_no_patch == -1) {
        const int ensured = EnsureNpUserId_nid_no_patch(&npUserId_nid_no_patch);
        if (ensured != 0) return ensured;
    }
    unsigned char param[0x60] = {};
    auto store32 = [&](std::size_t at, std::uint32_t value) {
        param[at] = static_cast<unsigned char>(value);
        param[at + 1] = static_cast<unsigned char>(value >> 8);
        param[at + 2] = static_cast<unsigned char>(value >> 16);
        param[at + 3] = static_cast<unsigned char>(value >> 24);
    };
    auto store64 = [&](std::size_t at, std::uint64_t value) {
        for (int i = 0; i < 8; ++i) param[at + i] = static_cast<unsigned char>(value >> (i * 8));
    };
    store64(0x00, 0x30);
    const std::uint32_t magic = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(param) - 0x3F2E5EF7u);
    store32(0x2C, magic);
    store64(0x30, 0x88);
    store32(0x38, 3);
    store64(0x50, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&userData)));
    store32(0x58, static_cast<std::uint32_t>(npUserId_nid_no_patch));
    const int initialized = sceMsgDialogInitialize();
    if (initialized < 0 && initialized != COMMON_DIALOG_ERROR_ALREADY_INITIALIZED) return initialized;
    const int opened = sceMsgDialogOpen(param);
    if (opened < 0) return opened;
    for (;;) {
        const int status = sceMsgDialogUpdateStatus();
        if (status == 3) break;
        sceKernelUsleep_nid_postfix(0x2710);
    }
    MsgDialogResult dialogResult{};
    const int got = sceMsgDialogGetResult(&dialogResult);
    if (got < 0) return got;
    if (result) {
        if (!GuestCopyOut_nid_no_patch(result, &dialogResult.result, sizeof(dialogResult.result))) return got;
    }
    return sceMsgDialogTerminate();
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

int APS5_VABI SpeechSystemSettings(int* closedCaption, int* language, int* voice, int* speechRate) {
    if (!closedCaption || !language || !voice || !speechRate) return static_cast<int>(0x81A10001);
    int result = sceSystemServiceParamGetInt(0xD0, closedCaption);
    if (result != 0) return result;
    result = sceSystemServiceParamGetInt(0xD3, language);
    if (result != 0) return result;
    result = sceSystemServiceParamGetInt(0xD1, voice);
    if (result != 0) return result;
    return sceSystemServiceParamGetInt(0xD2, speechRate);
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

int APS5_VABI RegisterSystemEventCallback(void* callback, void* userdata) {
    sysEventCallback_nid_no_patch = callback;
    sysEventUserdata_nid_no_patch = userdata;
    return 0;
}

int APS5_VABI GetNetworkConnectionType(unsigned char* connectionType) {
    NetCtlInfo info{};
    const int result = sceNetCtlGetInfo(1, &info);
    if (connectionType && result == 0) {
        if (!GuestCopyOut_nid_no_patch(connectionType, info.opaque, 1)) return result;
    }
    return result;
}

int APS5_VABI NpWebSendRequest(std::int64_t requestId, const void* data, std::size_t dataSize, std::int32_t* statusOut, char* errorBuf) {
    unsigned char stackBuf[0x400] = {};
    NpWebApi2ResponseInformationOption option{};
    option.error_object = reinterpret_cast<char*>(stackBuf);
    option.error_object_size = sizeof(stackBuf);
    const int result = sceNpWebApi2SendRequest(requestId, data, dataSize, &option);
    if (result < 0 && errorBuf) {
        std::size_t length = 0;
        while (length < option.response_data_size && option.error_object[length] != '\0') ++length;
        std::size_t count = length + 1;
        if (count > option.response_data_size + 1) count = option.response_data_size + 1;
        if (count > 0) {
            GuestCopyOut_nid_no_patch(errorBuf, option.error_object, count - 1);
            const char terminator = '\0';
            GuestCopyOut_nid_no_patch(errorBuf + count - 1, &terminator, 1);
        }
    }
    if (statusOut) GuestCopyOut_nid_no_patch(statusOut, &option.http_status, sizeof(option.http_status));
    return result;
}

int APS5_VABI DisableSystemMusic() {
    return sceSystemServiceDisableMusicPlayer();
}

int APS5_VABI EnableSystemMedia() {
    return sceSystemServiceReenableMediaPlay();
}

int APS5_VABI CommerceDialogCheckout(const void* unused, int option, const char* const* products, int flag) {
    (void)unused;
    NpCommerceDialogParam param{};
    param.base.size = sizeof(param.base);
    param.size = sizeof(param);
    param.userId = npUserId_nid_no_patch;
    param.mode = 3;
    param.option = static_cast<std::uint32_t>(option);
    param.products = products;
    param.productCount = static_cast<std::uint32_t>(flag);
    param.padding = static_cast<std::uint32_t>(flag);
    return NpCommerceDialogRun_nid_no_patch(&param);
}

int APS5_VABI CommerceDialogBrowsePsPlus() {
    NpCommerceDialogParam param{};
    param.base.size = sizeof(param.base);
    param.size = sizeof(param);
    param.userId = npUserId_nid_no_patch;
    param.mode = 5;
    param.argument = 1;
    return NpCommerceDialogRun_nid_no_patch(&param);
}

int APS5_VABI NpWebCreateRequest(const char* apiGroup, const char* path, const char* method, const void* contentPtr, std::int64_t contentLen, std::int64_t* requestId) {
    std::uint64_t blob[4] = {};
    if (contentPtr && contentLen > 0) {
        blob[0] = static_cast<std::uint64_t>(contentLen);
        blob[1] = reinterpret_cast<std::uint64_t>(contentPtr);
    }
    return sceNpWebApi2CreateRequest(npWebUserCtxId_nid_no_patch, apiGroup, path, method, &blob, requestId);
}

}

#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceErrorDialog/include/Api.hpp"
#include "prx/libSceNpCommerce/include/Api.hpp"
#include "prx/libSceNpWebApi2/include/Api.hpp"
#include "prx/libSceSystemService/include/SystemService.hpp"
#include "prx/libSceTextToSpeech2/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/KernelErrors.hpp"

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

int APS5_VABI GetAccountAgeA() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAccountCountryA() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAccountIdA() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAccountLanguage2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAuthorizationCode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetClosedCaptionSettings(int* value) {
    return sceSystemServiceParamGetInt(0x64, value);
}

int APS5_VABI GetOnlineId() {
    NotImplemented_nid_no_patch(__func__);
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

int APS5_VABI GetAccountPsPlusStatus() {
    NotImplemented_nid_no_patch(__func__);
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

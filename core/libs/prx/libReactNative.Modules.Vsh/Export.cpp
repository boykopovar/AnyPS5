#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libReactNative.Modules.Vsh/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceLoginMgrServer/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceRemoteplay/include/Api.hpp"
#include "prx/libSceRtc/include/Rtc.hpp"
#include "prx/libSceShare/include/Api.hpp"
#include "prx/libSceSysmodule/include/Api.hpp"

namespace {

constexpr int RN_REMOTEPLAY_ERROR_INVALID_ARG = static_cast<int>(0x80FC0001);
constexpr int RN_REMOTEPLAY_ERROR_UNEXPECTED_STATUS = static_cast<int>(0x80FC0005);
constexpr int RN_EVP_CTRL_GCM_SET_IVLEN = 0x9;
constexpr int RN_EVP_CTRL_GCM_GET_TAG = 0x10;
constexpr int RN_EVP_CTRL_GCM_SET_TAG = 0x11;
constexpr int RN_GCM_IV_LENGTH = 12;
constexpr int RN_GCM_TAG_LENGTH = 16;

}

extern "C" {

int APS5_VABI CreateWebApiLibCtx() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyDecryptAES128CBC() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyDecryptAES128CBC_HS256() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyDecryptAES128GCM(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv, const unsigned char* tag) {
    if (!out || !in || !aad || !key || !iv || !tag) return 0;
    LibreSslEvpCipherCtx* ctx = EVP_CIPHER_CTX_new_nid_postfix();
    if (!ctx) return 0;
    int length = 0;
    if (EVP_DecryptInit_ex_nid_postfix(ctx, EVP_aes_128_gcm_nid_postfix(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_SET_IVLEN, RN_GCM_IV_LENGTH, nullptr) != 1 ||
        EVP_DecryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) != 1 ||
        EVP_DecryptUpdate_nid_postfix(ctx, nullptr, &length, aad, aadLength) != 1 ||
        EVP_DecryptUpdate_nid_postfix(ctx, out, &length, in, inLength) != 1) {
        EVP_CIPHER_CTX_free_nid_postfix(ctx);
        return 0;
    }
    int total = length;
    if (EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_SET_TAG, RN_GCM_TAG_LENGTH, const_cast<unsigned char*>(tag)) != 1 ||
        EVP_DecryptFinal_ex_nid_postfix(ctx, out + total, &length) != 1) {
        EVP_CIPHER_CTX_free_nid_postfix(ctx);
        return 0;
    }
    total += length;
    EVP_CIPHER_CTX_free_nid_postfix(ctx);
    return total;
}

int APS5_VABI CryptographyEncryptAES128CBC() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyEncryptAES128GCM(unsigned char* out, unsigned char* tag, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv) {
    if (!out || !tag || !in || !aad || !key || !iv) return 0;
    LibreSslEvpCipherCtx* ctx = EVP_CIPHER_CTX_new_nid_postfix();
    if (!ctx) return 0;
    int length = 0;
    if (EVP_EncryptInit_ex_nid_postfix(ctx, EVP_aes_128_gcm_nid_postfix(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_SET_IVLEN, RN_GCM_IV_LENGTH, nullptr) != 1 ||
        EVP_EncryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) != 1 ||
        EVP_EncryptUpdate_nid_postfix(ctx, nullptr, &length, aad, aadLength) != 1 ||
        EVP_EncryptUpdate_nid_postfix(ctx, out, &length, in, inLength) != 1) {
        EVP_CIPHER_CTX_free_nid_postfix(ctx);
        return 0;
    }
    int total = length;
    if (EVP_EncryptFinal_ex_nid_postfix(ctx, out + total, &length) != 1) {
        EVP_CIPHER_CTX_free_nid_postfix(ctx);
        return 0;
    }
    total += length;
    if (EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_GET_TAG, RN_GCM_TAG_LENGTH, tag) != 1) {
        EVP_CIPHER_CTX_free_nid_postfix(ctx);
        return 0;
    }
    EVP_CIPHER_CTX_free_nid_postfix(ctx);
    return total;
}

int APS5_VABI CryptographyGenerateHmacSha256(unsigned char* out, const unsigned char* data, int dataLength, const unsigned char* key, int keyLength) {
    if (!out || !data || !key) return 0;
    std::uint32_t length = 0x20;
    return HMAC_nid_postfix(EVP_sha256_nid_postfix(), key, keyLength, data, static_cast<std::size_t>(dataLength), out, &length) == out ? 1 : 0;
}

int APS5_VABI DestroyWebApiLibCtx() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetLibHttpCtxId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetPs4AppCategoryForTitleId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatGetResultNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatGetStateNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatStartTestNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InitializeNetLib() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI LoginMgrCreateUser() {
    return sceLoginMgrServerCreateUser();
}

int APS5_VABI LoginMgrDestroyUser() {
    return sceLoginMgrServerDestroyUser();
}

int APS5_VABI LoginMgrInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI LoginMgrSetLoginFlag() {
    return sceLoginMgrServerSetLoginFlag();
}

int APS5_VABI LoginMgrSetUserStatus() {
    return sceLoginMgrServerSetUserStatus();
}

int APS5_VABI LoginMgrTerminate() {
    return sceLoginMgrServerTerminate();
}

int APS5_VABI NpStateManagerRegisterCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpStateManagerRtcSetTick(RtcDateTime* time, const RtcTick* tick) {
    return sceRtcSetTick(time, tick);
}

int APS5_VABI NpStateManagerStart() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpStateManagerStop() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI NpStateManagerUnregisterCallback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowGetStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowGetStreamingStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowReset() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSendCommand() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSetAuthCodes() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSetSettings() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowTerminate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayClearConnectHistory() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayConfirmDeviceRegist() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayDisconnect() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGeneratePinCode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectHistory() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectUserId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectionStatus(int userId, int* status) {
    if (!status) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
    int inner = 0;
    const int result = sceRemoteplayGetConnectionStatus(userId, &inner);
    if (result < 0) return result;
    if (inner == 1) {
        const int connected = 1;
        if (!GuestCopyOut_nid_no_patch(status, &connected, sizeof(connected))) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
        return result;
    }
    if (inner != 0) return RN_REMOTEPLAY_ERROR_UNEXPECTED_STATUS;
    const int disconnected = 0;
    if (!GuestCopyOut_nid_no_patch(status, &disconnected, sizeof(disconnected))) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
    return result;
}

int APS5_VABI RemotePlayGetRemoteplayStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetRpMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayIsRemotePlaying() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyCanWakeup() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyPinCodeError() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyUserDelete() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayProhibitStreaming() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetProhibition() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetProhibitionForVsh() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetRpMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RtcGetCurrentAdNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentAdNetworkTick(tick);
}

int APS5_VABI RtcGetCurrentDebugNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentDebugNetworkTick(tick);
}

int APS5_VABI RtcGetCurrentNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentNetworkTick(tick);
}

int APS5_VABI TerminateNetLib() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI WebBrowserGetEnvelopeData() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientAddEventListener() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientAttachVirtualMicrophone() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientDetachVirtualMicrophone() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientGetClientStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientRemoveController() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientShowHomeScreen() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientStartMicCapture() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientStopMicCapture() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientTerminateStreaming() {
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI CryptographyEncryptAES128CBC_HS256() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowRequestClientId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InitializeAsmNetLib() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSetFeedbackResult() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientShowControlCenter() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyDecryptRSA_OAEP_256() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowCancelRequestGame() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI TerminateAsmNetLib() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientShowQuickMenu() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowTestConnection() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyEncryptRSA_OAEP_256() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientWaitConnectionAsync() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libReactNativeModulesVshInventory_bbsP8_minus_e8GZA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bbsP8-e8GZA", libReactNativeModulesVshInventory_bbsP8_minus_e8GZA_nid_no_patch);

int APS5_VABI PSNowShouldAskFeedback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI LoginMgrDisablePadKeyRemappingNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowIsEntitledToStream() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientRemoveEventListener() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAsmLibHttpCtxId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI ShareFeaturePermit(std::uint32_t featureFlags) {
    return sceShareFeaturePermit(featureFlags);
}

int APS5_VABI ShareFeatureProhibit(std::uint32_t featureFlags) {
    return sceShareFeatureProhibit(featureFlags);
}

int APS5_VABI ShareGetCurrentStatus(std::uint32_t featureFlag, ShareCurrentStatus* status) {
    return sceShareGetCurrentStatus(featureFlag, status);
}

int APS5_VABI ShareInitialize() {
    if (sceSysmoduleLoadModule(0x10F) != 0) return -1;
    return sceShareInitialize(0x20000, 0x2BC, 0x1FFF);
}

int APS5_VABI ShareTerminate() {
    return sceShareTerminate();
}

}

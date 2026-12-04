#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libSceRtc/include/Rtc.hpp"

extern "C" {

struct ReactNativeRsaKeyMaterial {
    const unsigned char* e;
    const unsigned char* n;
    const unsigned char* p;
    const unsigned char* q;
    const unsigned char* dp;
    const unsigned char* dq;
    const unsigned char* qinv;
    const unsigned char* d;
    int eLength;
    int nLength;
    int pLength;
    int qLength;
    int reserved50;
    int dpdqLength;
    int dLength;
    int qinvLength;
};

int APS5_VABI CreateWebApiLibCtx();
int APS5_VABI CryptographyDecryptAES128CBC(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* key, const unsigned char* iv);
int APS5_VABI CryptographyDecryptAES128CBC_HS256(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* authData, int authDataLength, const unsigned char* keyMaterial, const unsigned char* hmacKey, const unsigned char* tag);
int APS5_VABI CryptographyDecryptAES128GCM(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv, const unsigned char* tag);
int APS5_VABI CryptographyEncryptAES128CBC(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* key, const unsigned char* iv);
int APS5_VABI CryptographyEncryptAES128GCM(unsigned char* out, unsigned char* tag, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv);
int APS5_VABI CryptographyGenerateHmacSha256(unsigned char* out, const unsigned char* data, int dataLength, const unsigned char* key, int keyLength);
int APS5_VABI DestroyWebApiLibCtx(int context);
int APS5_VABI GetLibHttpCtxId();
int APS5_VABI GetPs4AppCategoryForTitleId();
int APS5_VABI InetStatGetResultNative();
int APS5_VABI InetStatGetStateNative();
int APS5_VABI InetStatStartTestNative();
int APS5_VABI InitializeNetLib();
int APS5_VABI LoginMgrCreateUser();
int APS5_VABI LoginMgrDestroyUser();
int APS5_VABI LoginMgrInitialize();
int APS5_VABI LoginMgrSetLoginFlag();
int APS5_VABI LoginMgrSetUserStatus();
int APS5_VABI LoginMgrTerminate();
int APS5_VABI NpStateManagerRegisterCallback(NpStateCallbackA callback, void* userdata);
int APS5_VABI NpStateManagerRtcSetTick(RtcDateTime* time, const RtcTick* tick);
int APS5_VABI NpStateManagerStart();
int APS5_VABI NpStateManagerStop();
int APS5_VABI NpStateManagerUnregisterCallback(NpStateCallbackA callback, void* userdata);
int APS5_VABI PSNowGetStatus();
int APS5_VABI PSNowGetStreamingStatus();
int APS5_VABI PSNowInitialize();
int APS5_VABI PSNowReset();
int APS5_VABI PSNowSendCommand();
int APS5_VABI PSNowSetAuthCodes();
int APS5_VABI PSNowSetSettings();
int APS5_VABI PSNowTerminate();
int APS5_VABI RemotePlayClearConnectHistory();
int APS5_VABI RemotePlayConfirmDeviceRegist();
int APS5_VABI RemotePlayDisconnect();
int APS5_VABI RemotePlayGeneratePinCode();
int APS5_VABI RemotePlayGetConnectHistory();
int APS5_VABI RemotePlayGetConnectUserId();
int APS5_VABI RemotePlayGetConnectionStatus(int userId, int* status);
int APS5_VABI RemotePlayGetRemoteplayStatus();
int APS5_VABI RemotePlayGetRpMode();
int APS5_VABI RemotePlayIsRemotePlaying();
int APS5_VABI RemotePlayNotifyCanWakeup();
int APS5_VABI RemotePlayNotifyPinCodeError();
int APS5_VABI RemotePlayNotifyUserDelete();
int APS5_VABI RemotePlayProhibitStreaming();
int APS5_VABI RemotePlaySetProhibition();
int APS5_VABI RemotePlaySetProhibitionForVsh();
int APS5_VABI RemotePlaySetRpMode();
int APS5_VABI RtcGetCurrentAdNetworkTickNative(RtcTick* tick);
int APS5_VABI RtcGetCurrentDebugNetworkTickNative(RtcTick* tick);
int APS5_VABI RtcGetCurrentNetworkTickNative(RtcTick* tick);
int APS5_VABI ShareFeaturePermit(std::uint32_t featureFlags);
int APS5_VABI ShareFeatureProhibit(std::uint32_t featureFlags);
int APS5_VABI ShareGetCurrentStatus(std::uint32_t featureFlag, ShareCurrentStatus* status);
int APS5_VABI ShareInitialize();
int APS5_VABI ShareTerminate();
int APS5_VABI TerminateNetLib();
int APS5_VABI WebBrowserGetEnvelopeData();
int APS5_VABI sceRemotePlayClientAddEventListener();
int APS5_VABI sceRemotePlayClientAttachVirtualMicrophone();
int APS5_VABI sceRemotePlayClientDetachVirtualMicrophone();
int APS5_VABI sceRemotePlayClientGetClientStatus();
int APS5_VABI sceRemotePlayClientInitialize();
int APS5_VABI sceRemotePlayClientRemoveController();
int APS5_VABI sceRemotePlayClientShowHomeScreen();
int APS5_VABI sceRemotePlayClientStartMicCapture();
int APS5_VABI sceRemotePlayClientStopMicCapture();
int APS5_VABI sceRemotePlayClientTerminateStreaming();


int APS5_VABI CryptographyEncryptAES128CBC_HS256(unsigned char* out, unsigned char* mac, const unsigned char* in, int inLength, const unsigned char* authData, int authDataLength, const unsigned char* keyMaterial, const unsigned char* iv);
int APS5_VABI PSNowRequestClientId();
int APS5_VABI InitializeAsmNetLib();
int APS5_VABI PSNowSetFeedbackResult();
int APS5_VABI sceRemotePlayClientShowControlCenter();
int APS5_VABI CryptographyDecryptRSA_OAEP_256(unsigned char* out, const unsigned char* in, int inLength, const ReactNativeRsaKeyMaterial* key);
int APS5_VABI PSNowCancelRequestGame();
int APS5_VABI TerminateAsmNetLib();
int APS5_VABI sceRemotePlayClientShowQuickMenu();
int APS5_VABI PSNowTestConnection();
int APS5_VABI CryptographyEncryptRSA_OAEP_256(unsigned char* out, const unsigned char* in, int inLength, const ReactNativeRsaKeyMaterial* key);
int APS5_VABI sceRemotePlayClientWaitConnectionAsync();
int APS5_VABI libReactNativeModulesVshInventory_bbsP8_minus_e8GZA_nid_no_patch();
int APS5_VABI PSNowShouldAskFeedback();
int APS5_VABI LoginMgrDisablePadKeyRemappingNative();
int APS5_VABI PSNowIsEntitledToStream();
int APS5_VABI sceRemotePlayClientRemoveEventListener();
int APS5_VABI GetAsmLibHttpCtxId();

}

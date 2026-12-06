#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI CheckSystemEvents();
int APS5_VABI CommerceDialogBrowseCategory(const void* unused, int option, const char* name);
int APS5_VABI CommerceDialogBrowseProduct(const void* unused, int option, const char* name);
int APS5_VABI CommerceDialogInit();
int APS5_VABI CommerceDialogRedeemPromotionCode(const void* unused, const char* code, const void* unused2);
int APS5_VABI CommerceHidePsStoreIcon();
int APS5_VABI CommerceSetPsStoreIconLayout(int layout);
int APS5_VABI CommerceShowPsStoreIcon(int pos);
int APS5_VABI DisableSystemMedia();
int APS5_VABI ErrorDialogClose();
int APS5_VABI ErrorDialogInit();
int APS5_VABI ErrorDialogOpen(int errorCode);
int APS5_VABI GetAccountAgeA(std::uint8_t* age);
int APS5_VABI GetAccountCountryA(char* countryCode);
int APS5_VABI GetAccountIdA(std::uint64_t* accountId);
int APS5_VABI GetAccountLanguage2(char* language);
int APS5_VABI GetAuthorizationCode(const char* apiGroup, const void* issuer, char* code, int* issuerId);
int APS5_VABI GetClosedCaptionSettings(int* value);
int APS5_VABI GetOnlineId(char* onlineId);
int APS5_VABI GetProcessTime(std::uint64_t* processTime);
int APS5_VABI GetVideoOutputStatus(std::int32_t* resolution, std::int32_t* dynamicRange, std::int32_t* fieldA, std::int32_t* fieldB, std::uint64_t* refreshRate);
int APS5_VABI GetVideoOutputStatusInt(std::int32_t* resolution, std::int32_t* dynamicRange, std::int32_t* fieldA, std::int32_t* fieldB, std::uint64_t* refreshRate);
int APS5_VABI Hide();
int APS5_VABI IsDebuggingSupported();
int APS5_VABI NpWebAbortRequest(std::int64_t requestId);
int APS5_VABI NpWebDeleteRequest(std::int64_t requestId);
int APS5_VABI NpWebInitialize();
int APS5_VABI NpWebReadData(std::int64_t requestId, void* data, std::size_t size);
int APS5_VABI NpWebTerminate();
int APS5_VABI OpenClosedCaptionAdvancedSettings();
int APS5_VABI OpenClosedCaptionSettings();
int APS5_VABI libReactNativeWebAppLauncherShareFeaturePermit_nid_no_patch(std::uint32_t featureFlags, char* message);
int APS5_VABI libReactNativeWebAppLauncherShareFeatureProhibit_nid_no_patch(std::uint32_t featureFlags, char* message);
int APS5_VABI libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(std::uint32_t featureFlag, char* status, char* message);
int APS5_VABI libReactNativeWebAppLauncherShareInitialize_nid_no_patch();
int APS5_VABI libReactNativeWebAppLauncherShareTerminate_nid_no_patch();
int APS5_VABI SoundInitialize();
int APS5_VABI SoundLoad(const char* path);
int APS5_VABI SoundPlay(const char* path);
void APS5_VABI SoundTerminate();
int APS5_VABI SpeechCancel();
int APS5_VABI SpeechClose();
int APS5_VABI SpeechInitialize();
int APS5_VABI SpeechSpeak(const char16_t* text, std::int32_t voice, std::int32_t volume, std::int32_t speed);
int APS5_VABI SpeechStatus(std::int32_t* status);
int APS5_VABI SpeechTerminate();
int APS5_VABI SystemDialogInit();
int APS5_VABI SystemDialogOpen(int userData, int* result);
int APS5_VABI SystemServiceParamGetInt(int paramId, int* value);
int APS5_VABI SystemServiceParamGetString(int paramId, char* buf, std::size_t bufSize);


int APS5_VABI EnableSystemMusic();
int APS5_VABI SpeechSystemSettings(int* closedCaption, int* language, int* voice, int* speechRate);
int APS5_VABI libReactNativeWebAppLauncherInventory_41blU2JCqLQ_nid_no_patch();
int APS5_VABI GetAccountPsPlusStatus(bool* isMember);
int APS5_VABI RegisterSystemEventCallback(void* callback, void* userdata);
int APS5_VABI GetNetworkConnectionType(unsigned char* connectionType);
int APS5_VABI NpWebSendRequest(std::int64_t requestId, const void* data, std::size_t dataSize, std::int32_t* statusOut, char* errorBuf);
int APS5_VABI DisableSystemMusic();
int APS5_VABI EnableSystemMedia();
int APS5_VABI CommerceDialogCheckout(const void* unused, int option, const char* const* products, int flag);
int APS5_VABI CommerceDialogBrowsePsPlus();
int APS5_VABI NpWebCreateRequest(const char* apiGroup, const char* path, const char* method, const void* contentPtr, std::int64_t contentLen, std::int64_t* requestId);

}

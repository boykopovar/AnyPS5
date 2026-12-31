#pragma once

#include "prx/libc/include/General.hpp"

#include <cstdint>

extern "C" {

using WKHTTPCookieStoreCallback = void(APS5_VABI*)(void* context);

void APS5_VABI WKContextClearCachedCredentials(const void* context);
const void* APS5_VABI WKContextGetCookieManager(const void* context);
void APS5_VABI WKContextSetPrimaryWebsiteDataStore(const void* context, const void* dataStore);
void APS5_VABI WKCookieManagerSetCookieForHostname(const void* cookieManager, const void* hostname, const void* value);
void APS5_VABI WKCookieManagerSetStorageAccessAPIEnabled(const void* cookieManager, bool enabled);
void APS5_VABI WKHTTPCookieStoreDeleteAllCookies(const void* cookieStore, void* context, WKHTTPCookieStoreCallback callback);
void APS5_VABI WKHTTPCookieStoreSetCookieForHostname(const void* cookieStore, const void* hostname, const void* value);
void APS5_VABI WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(const void* cookieStore, std::uint32_t policy, void* context, WKHTTPCookieStoreCallback callback);
const void* APS5_VABI WKWebsiteDataStoreCreateNonPersistentDataStore();
const void* APS5_VABI WKWebsiteDataStoreCreateWithConfiguration(const void* configuration);
void APS5_VABI WKWebsiteDataStoreDisableNetworkProxySettings(const void* dataStore);
void APS5_VABI WKWebsiteDataStoreEnableCustomNetworkProxySettings(const void* dataStore, const void* proxyURL, const void* ignoredHosts);
void APS5_VABI WKWebsiteDataStoreEnableDefaultNetworkProxySettings(const void* dataStore);
const void* APS5_VABI WKWebsiteDataStoreGetHTTPCookieStore(const void* dataStore);
void APS5_VABI WKWebsiteDataStoreSetAdditionalRootCA(const void* dataStore, const void* rootCA);

}

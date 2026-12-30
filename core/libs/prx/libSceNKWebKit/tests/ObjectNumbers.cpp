#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

struct Numbers {
    const char* name;
    std::uint32_t (APS5_VABI *get)();
    std::uint32_t expected[3];
};

constexpr std::uint32_t kSdkVersions[] = {0x05000000, 0x08000000, 0x09000000};

const Numbers numbers[]{
    {"WKAXObjectGetTypeID", WKAXObjectGetTypeID, {133, 132, 132}},
    {"WKBackForwardListGetTypeID", WKBackForwardListGetTypeID, {42, 40, 40}},
    {"WKBackForwardListItemGetTypeID", WKBackForwardListItemGetTypeID, {43, 41, 41}},
    {"WKBooleanGetTypeID", WKBooleanGetTypeID, {32, 30, 30}},
    {"WKBundleBackForwardListGetTypeID", WKBundleBackForwardListGetTypeID, {0, 0, 0}},
    {"WKBundleBackForwardListItemGetTypeID", WKBundleBackForwardListItemGetTypeID, {0, 0, 0}},
    {"WKBundleDOMWindowExtensionGetTypeID", WKBundleDOMWindowExtensionGetTypeID, {117, 117, 118}},
    {"WKBundleFrameGetTypeID", WKBundleFrameGetTypeID, {118, 118, 119}},
    {"WKBundleGetTypeID", WKBundleGetTypeID, {113, 113, 114}},
    {"WKBundleHitTestResultGetTypeID", WKBundleHitTestResultGetTypeID, {119, 119, 120}},
    {"WKBundleInspectorGetTypeID", WKBundleInspectorGetTypeID, {120, 120, 121}},
    {"WKBundleNavigationActionGetTypeID", WKBundleNavigationActionGetTypeID, {121, 121, 0}},
    {"WKBundlePageOverlayGetTypeID", WKBundlePageOverlayGetTypeID, {126, 125, 125}},
    {"WKBundleRangeHandleGetTypeID", WKBundleRangeHandleGetTypeID, {127, 126, 126}},
    {"WKBundleScriptWorldGetTypeID", WKBundleScriptWorldGetTypeID, {128, 127, 127}},
    {"WKCertificateInfoGetTypeID", WKCertificateInfoGetTypeID, {4, 4, 0}},
    {"WKContextGetTypeID", WKContextGetTypeID, {87, 85, 85}},
    {"WKDoubleGetTypeID", WKDoubleGetTypeID, {33, 31, 31}},
    {"WKDownloadGetTypeID", WKDownloadGetTypeID, {55, 52, 52}},
    {"WKFormSubmissionListenerGetTypeID", WKFormSubmissionListenerGetTypeID, {57, 54, 54}},
    {"WKFrameGetTypeID", WKFrameGetTypeID, {58, 55, 55}},
    {"WKFrameInfoGetTypeID", WKFrameInfoGetTypeID, {59, 56, 56}},
    {"WKFramePolicyListenerGetTypeID", WKFramePolicyListenerGetTypeID, {60, 57, 57}},
    {"WKGeolocationManagerGetTypeID", WKGeolocationManagerGetTypeID, {63, 60, 60}},
    {"WKGeolocationPermissionRequestGetTypeID", WKGeolocationPermissionRequestGetTypeID, {64, 61, 61}},
    {"WKGeolocationPositionGetTypeID", WKGeolocationPositionGetTypeID, {67, 64, 64}},
    {"WKHTTPCookieStoreGetTypeID", WKHTTPCookieStoreGetTypeID, {65, 62, 62}},
    {"WKHitTestResultGetTypeID", WKHitTestResultGetTypeID, {66, 63, 63}},
    {"WKIconDatabaseGetTypeID", WKIconDatabaseGetTypeID, {69, 66, 66}},
    {"WKInspectorGetTypeID", WKInspectorGetTypeID, {70, 67, 67}},
    {"WKMessageListenerGetTypeID", WKMessageListenerGetTypeID, {73, 71, 71}},
    {"WKNavigationActionGetTypeID", WKNavigationActionGetTypeID, {75, 73, 73}},
    {"WKNavigationDataGetTypeID", WKNavigationDataGetTypeID, {76, 74, 74}},
    {"WKNavigationGetTypeID", WKNavigationGetTypeID, {74, 72, 72}},
    {"WKNavigationResponseGetTypeID", WKNavigationResponseGetTypeID, {77, 75, 75}},
    {"WKNotificationGetTypeID", WKNotificationGetTypeID, {78, 76, 76}},
    {"WKNotificationManagerGetTypeID", WKNotificationManagerGetTypeID, {79, 77, 77}},
    {"WKNotificationPermissionRequestGetTypeID", WKNotificationPermissionRequestGetTypeID, {80, 78, 78}},
    {"WKOpenPanelParametersGetTypeID", WKOpenPanelParametersGetTypeID, {81, 79, 79}},
    {"WKOpenPanelResultListenerGetTypeID", WKOpenPanelResultListenerGetTypeID, {60, 57, 57}},
    {"WKPageConfigurationGetTypeID", WKPageConfigurationGetTypeID, {85, 83, 83}},
    {"WKPageGetTypeID", WKPageGetTypeID, {84, 82, 82}},
    {"WKPageGroupGetTypeID", WKPageGroupGetTypeID, {86, 84, 84}},
    {"WKPageRequestStorageAccessConfirmResultListenerGetTypeID", WKPageRequestStorageAccessConfirmResultListenerGetTypeID, {91, 89, 89}},
    {"WKPageRunBeforeUnloadConfirmPanelResultListenerGetTypeID", WKPageRunBeforeUnloadConfirmPanelResultListenerGetTypeID, {95, 93, 93}},
    {"WKPageRunJavaScriptAlertResultListenerGetTypeID", WKPageRunJavaScriptAlertResultListenerGetTypeID, {96, 94, 94}},
    {"WKPageRunJavaScriptConfirmResultListenerGetTypeID", WKPageRunJavaScriptConfirmResultListenerGetTypeID, {97, 95, 95}},
    {"WKPageRunJavaScriptPromptResultListenerGetTypeID", WKPageRunJavaScriptPromptResultListenerGetTypeID, {98, 96, 96}},
    {"WKPopupMenuItemGetTypeID", WKPopupMenuItemGetTypeID, {132, 131, 131}},
    {"WKPreferencesGetTypeID", WKPreferencesGetTypeID, {90, 88, 88}},
    {"WKProtectionSpaceGetTypeID", WKProtectionSpaceGetTypeID, {16, 14, 14}},
    {"WKSecurityOriginGetTypeID", WKSecurityOriginGetTypeID, {20, 18, 18}},
    {"WKSerializedScriptValueGetTypeID", WKSerializedScriptValueGetTypeID, {22, 20, 20}},
    {"WKSessionStateGetTypeID", WKSessionStateGetTypeID, {21, 19, 19}},
    {"WKStringGetTypeID", WKStringGetTypeID, {23, 21, 21}},
    {"WKUInt64GetTypeID", WKUInt64GetTypeID, {34, 32, 32}},
    {"WKURLGetTypeID", WKURLGetTypeID, {24, 22, 22}},
    {"WKURLRequestGetTypeID", WKURLRequestGetTypeID, {25, 23, 23}},
    {"WKURLResponseGetTypeID", WKURLResponseGetTypeID, {26, 24, 24}},
    {"WKUserContentControllerGetTypeID", WKUserContentControllerGetTypeID, {101, 100, 100}},
    {"WKUserContentURLPatternGetTypeID", WKUserContentURLPatternGetTypeID, {27, 25, 25}},
    {"WKUserMediaPermissionCheckGetTypeID", WKUserMediaPermissionCheckGetTypeID, {103, 102, 102}},
    {"WKUserMediaPermissionRequestGetTypeID", WKUserMediaPermissionRequestGetTypeID, {104, 103, 103}},
    {"WKUserScriptGetTypeID", WKUserScriptGetTypeID, {28, 26, 26}},
    {"WKViewportAttributesGetTypeID", WKViewportAttributesGetTypeID, {105, 104, 104}},
    {"WKWebsiteDataStoreConfigurationGetTypeID", WKWebsiteDataStoreConfigurationGetTypeID, {110, 109, 109}},
    {"WKWebsiteDataStoreGetTypeID", WKWebsiteDataStoreGetTypeID, {109, 108, 108}},
    {"WKWebsitePoliciesGetTypeID", WKWebsitePoliciesGetTypeID, {111, 110, 110}},
    {"WKWindowFeaturesGetTypeID", WKWindowFeaturesGetTypeID, {112, 111, 111}},
};

std::array<std::byte, 0x60> processParameters{};

}

int main() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) return 1;
    int wrong = 0;
    const auto check = [&](const char* name, std::uint32_t sdkVersion, std::uint32_t number, std::uint32_t expected) {
        if (number == expected) return;
        std::fprintf(stderr, "%s is %u in a program of SDK version %08x, expected %u\n", name, number, sdkVersion, expected);
        ++wrong;
    };
    for (std::size_t program = 0; program < std::size(kSdkVersions); ++program) {
        const auto sdkVersion = kSdkVersions[program];
        std::memcpy(processParameters.data() + 0x14, &sdkVersion, sizeof(sdkVersion));
        for (const auto& entry : numbers) check(entry.name, sdkVersion, entry.get(), entry.expected[program]);
        if (program == 0) {
            using enum NKWebKit::ObjectType;
            check("WKBundlePageGroupGetTypeID", sdkVersion, WKBundlePageGroupGetTypeID(), 125);
            check("WKMediaSessionMetadataGetTypeID", sdkVersion, WKMediaSessionMetadataGetTypeID(), 0);
            check("a cookie manager", sdkVersion, NKWebKit::TypeID(CookieManager), NKWebKit::TypeID(ContextMenuListener) + 1);
            check("the type after a cookie manager", sdkVersion, NKWebKit::TypeID(CustomHeaderFields), NKWebKit::TypeID(CookieManager) + 1);
            for (const auto later : {InspectorConfiguration, SpeechRecognitionPermissionCallback, MediaKeySystemPermissionCallback})
                check("a type that 610 does not have", sdkVersion, NKWebKit::TypeID(later), 0);
        }
        if (program != 0) check("a cookie manager", sdkVersion, NKWebKit::TypeID(NKWebKit::ObjectType::CookieManager), 0);
        const auto certificate = NKWebKit::Make<NKWebKit::CertificateInfo>();
        check("a certificate object", sdkVersion, WKGetTypeID(certificate.Get()), 4);
        const auto listener = NKWebKit::Make<NKWebKit::OpenPanelResultListener>();
        check("an open panel listener", sdkVersion, WKGetTypeID(listener.Get()), WKFramePolicyListenerGetTypeID());
        const auto context = NKWebKit::Retained<NKWebKit::Object>::Adopt(static_cast<NKWebKit::Object*>(const_cast<void*>(WKContextCreate())));
        check("a context", sdkVersion, WKGetTypeID(context.Get()), WKContextGetTypeID());
    }
    std::memcpy(processParameters.data() + 0x14, &kSdkVersions[0], sizeof(kSdkVersions[0]));
    return wrong != 0;
}

// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/WKPage.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKView.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/neko/PlayStationWebView.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebProcessPool.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2010-2023 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/JscExports.hpp"
#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"

#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/ClientReader.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace NKWebKit {

View::~View() {
    if (page) static_cast<Page&>(*page).view = nullptr;
}

}  // namespace NKWebKit

namespace {

bool HasRemovedCallback(const WKPageLoaderClientV6& client) {
    return client.didFinishDocumentLoadForFrame || client.didSameDocumentNavigationForFrame || client.didReceiveTitleForFrame
        || client.didFirstLayoutForFrame || client.didRemoveFrameFromHierarchy || client.didDisplayInsecureContentForFrame
        || client.didRunInsecureContentForFrame || client.canAuthenticateAgainstProtectionSpaceInFrame
        || client.didReceiveAuthenticationChallengeInFrame || client.didStartProgress || client.didChangeProgress || client.didFinishProgress
        || client.processDidBecomeUnresponsive || client.processDidBecomeResponsive || client.shouldGoToBackForwardListItem
        || client.didFailToInitializePlugin_deprecatedForUseWithV0 || client.didDetectXSSForFrame
        || client.didNewFirstVisuallyNonEmptyLayout_unavailable || client.willGoToBackForwardListItem
        || client.interactionOccurredWhileProcessUnresponsive || client.pluginDidFail_deprecatedForUseWithV1
        || client.didReceiveIntentForFrame_unavailable || client.registerIntentServiceForFrame_unavailable
        || client.pluginLoadPolicy_deprecatedForUseWithV2 || client.pluginDidFail || client.pluginLoadPolicy
        || client.navigationGestureDidBegin || client.navigationGestureWillEnd || client.navigationGestureDidEnd;
}

std::optional<std::u16string> StringOf(const void* stringRef, const char* function) {
    return stringRef ? NKWebKit::OptionalString(stringRef, function) : std::nullopt;
}

std::string AddressOf(const void* urlRef, const char* function) {
    const auto* url = NKWebKit::CastOrNull<NKWebKit::URL>(urlRef, function);
    return url ? url->text : std::string();
}

struct EncodedText {
    std::vector<std::uint8_t> data;
    const char16_t* encoding;
};

EncodedText EncodedTextOf(const void* stringRef, const char* function) {
    const auto string = StringOf(stringRef, function);
    const auto text = string.value_or(std::u16string());
    const bool isWide = !string || std::ranges::any_of(text, [](char16_t unit) { return unit >= 0x80; });
    std::vector<std::uint8_t> data;
    data.reserve(isWide ? text.size() * 2 : text.size());
    for (const auto unit : text) {
        data.push_back(static_cast<std::uint8_t>(unit));
        if (isWide) data.push_back(static_cast<std::uint8_t>(unit >> 8));
    }
    return {std::move(data), isWide ? u"utf-16" : u"latin1"};
}

void LoadString(const void* pageRef, const void* stringRef, const char* mimeType, std::string baseURL, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    const auto text = EncodedTextOf(stringRef, function);
    loader.LoadData(text.data, mimeType, text.encoding, std::move(baseURL), function);
}

void LoadAlternateString(const void* pageRef, const void* stringRef, const void* baseURLRef, const void* unreachableURLRef, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    const auto unreachableURL = unreachableURLRef ? std::optional(AddressOf(unreachableURLRef, function)) : std::nullopt;
    const auto text = EncodedTextOf(stringRef, function);
    loader.LoadAlternateHTML(text.data, text.encoding, AddressOf(baseURLRef, function), unreachableURL, function);
}

void LoadURL(const void* pageRef, const void* urlRef, NKWebKit::ExternalAddresses externalAddresses, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    loader.LoadURL(AddressOf(urlRef, function), externalAddresses, function);
}

void LoadURLRequest(const void* pageRef, const void* urlRequestRef, NKWebKit::ExternalAddresses externalAddresses, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    loader.LoadURL(AddressOf(NKWebKit::Cast<NKWebKit::URLRequest>(urlRequestRef, function)->url.Get(), function), externalAddresses, function);
}

void LoadFile(const void* pageRef, const void* fileURLRef, const void* resourceDirectoryURLRef, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    const auto resourceDirectory = resourceDirectoryURLRef ? std::optional(AddressOf(resourceDirectoryURLRef, function)) : std::nullopt;
    loader.LoadFile(AddressOf(fileURLRef, function), resourceDirectory, function);
}

void LoadData(const void* pageRef, const void* dataRef, const void* mimeTypeRef, const void* encodingRef, const void* baseURLRef, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    if (!dataRef) GuestFault_nid_no_patch(function);
    const auto* data = NKWebKit::Cast<NKWebKit::Data>(dataRef, function);
    const auto mimeType = NKWebKit::EncodeUtf8(StringOf(mimeTypeRef, function).value_or(std::u16string()));
    loader.LoadData(data->bytes, mimeType, StringOf(encodingRef, function), AddressOf(baseURLRef, function), function);
}

NKWebKit::ProcessPool& FillConfiguration(NKWebKit::PageConfiguration& configuration, const char* function) {
    using namespace NKWebKit;
    if (!configuration.preferences && configuration.pageGroup) configuration.preferences = static_cast<PageGroup&>(*configuration.pageGroup).preferences;
    if (configuration.preferences) static_cast<Preferences&>(*configuration.preferences).Set(u"ForceCompositingMode", true);
    if (!configuration.context) GuestFault_nid_no_patch(function);

    auto& pool = static_cast<ProcessPool&>(*configuration.context);
    if (!pool.defaultPageGroup) pool.defaultPageGroup = Make<PageGroup>(std::u16string());
    if (!configuration.pageGroup) configuration.pageGroup = pool.defaultPageGroup;
    const auto& group = static_cast<PageGroup&>(*configuration.pageGroup);
    if (!configuration.preferences) configuration.preferences = group.preferences;
    if (!configuration.preferences) GuestFault_nid_no_patch(function);
    if (!configuration.userContentController) configuration.userContentController = Retained<Object>::Share(group.userContentController.Get());
    if (!configuration.websiteDataStore) configuration.websiteDataStore = pool.PrimaryDataStore();
    return pool;
}

bool ViewsStartInUse() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t firstSdkVersionWithViewsInUse = 0x05000000;
    static const auto* const parameters = NKWebKit::ProgramParameters();
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, parameters + prosperoSdkVersionOffset, sizeof(sdkVersion));
    return !sdkVersion || sdkVersion >= firstSdkVersionWithViewsInUse;
}

}  // namespace

extern "C" {

const void* APS5_VABI WKViewCreate(const void* configurationRef) {
    using namespace NKWebKit;
    const auto configuration = Cast<PageConfiguration>(configurationRef, __func__)->Duplicate();
    auto& pool = FillConfiguration(*configuration, __func__);
    auto* related = static_cast<Page*>(configuration->relatedPage.Get());

    auto page = Make<Page>();
    page->configuration = configuration;
    page->backForwardList = Make<BackForwardList>();
    page->allowsRemoteInspection = ProgramWebKitVersion() != WebKitVersion::V616 || JSRemoteInspectorGetInspectionEnabledByDefault();
    page->isControlledByAutomation = related && related->isControlledByAutomation;
    auto view = Make<View>(Retained<Object>::Share(page.Get()));
    const bool startsInUse = ViewsStartInUse();
    view->isActive = startsInUse;
    view->isFocused = startsInUse;
    view->isVisible = startsInUse;
    page->view = view.Get();

    std::shared_ptr<WebProcess> process;
    if (related && !related->isClosed) {
        process = PageLoader::Of(related, __func__).EnsureRunningProcess(__func__);
    } else {
        if (!pool.unlaunchedProcess) pool.unlaunchedProcess = std::make_shared<WebProcess>();
        process = pool.unlaunchedProcess;
    }
    page->loader = std::make_shared<PageLoader>(*page, std::move(process));
    pool.AddSessionOf(static_cast<const WebsiteDataStore&>(*configuration->websiteDataStore));
    pool.configuration->processSwapsOnNavigationFromExperimentalFeatures =
        static_cast<const Preferences&>(*configuration->preferences).GetBool(u"ProcessSwapOnCrossSiteNavigationEnabled");
    page->loader->InitializeWebPage();
    return ToRef(std::move(view));
}

const void* APS5_VABI WKViewGetPage(const void* viewRef) {
    return NKWebKit::Cast<NKWebKit::View>(viewRef, __func__)->page.Get();
}

void APS5_VABI WKPageCallAfterNextPresentationUpdate(const void* pageRef, void* context, WKPagePostPresentationUpdateFunction callback) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).CallAfterNextPresentationUpdate(callback, context);
}

const void* APS5_VABI WKPageGetBackForwardList(const void* pageRef) {
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->backForwardList.Get();
}

const void* APS5_VABI WKPageGetContext(const void* pageRef) {
    return &NKWebKit::PageLoader::Of(pageRef, __func__).Context();
}

const void* APS5_VABI WKPageGetFocusedFrame(const void* pageRef) {
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->focusedFrame.Get();
}

const void* APS5_VABI WKPageGetMainFrame(const void* pageRef) {
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->mainFrame.Get();
}

std::uint32_t APS5_VABI WKPageGetPageCount(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (page->loader) page->loader->RequireNoPages(__func__);
    return 0;
}

const void* APS5_VABI WKPageGetPageGroup(const void* pageRef) {
    NKWebKit::PageLoader::Of(pageRef, __func__);
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->configuration->pageGroup.Get();
}

std::uint64_t APS5_VABI WKPageGetRenderTreeSize(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (page->loader) page->loader->RequireNoRenderTree(__func__);
    return 0;
}

void APS5_VABI WKPageLoadAlternateHTMLString(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void* unreachableURLRef) {
    LoadAlternateString(pageRef, htmlStringRef, baseURLRef, unreachableURLRef, __func__);
}

void APS5_VABI WKPageLoadAlternateHTMLStringWithUserData(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void* unreachableURLRef, const void*) {
    LoadAlternateString(pageRef, htmlStringRef, baseURLRef, unreachableURLRef, __func__);
}

void APS5_VABI WKPageLoadData(const void* pageRef, const void* dataRef, const void* mimeTypeRef, const void* encodingRef, const void* baseURLRef) {
    LoadData(pageRef, dataRef, mimeTypeRef, encodingRef, baseURLRef, __func__);
}

void APS5_VABI WKPageLoadDataWithUserData(const void* pageRef, const void* dataRef, const void* mimeTypeRef, const void* encodingRef, const void* baseURLRef, const void*) {
    LoadData(pageRef, dataRef, mimeTypeRef, encodingRef, baseURLRef, __func__);
}

void APS5_VABI WKPageLoadURL(const void* pageRef, const void* urlRef) {
    LoadURL(pageRef, urlRef, NKWebKit::ExternalAddresses::OnlyOtherSchemes, __func__);
}

void APS5_VABI WKPageLoadURLWithUserData(const void* pageRef, const void* urlRef, const void*) {
    LoadURL(pageRef, urlRef, NKWebKit::ExternalAddresses::NotAllowed, __func__);
}

void APS5_VABI WKPageLoadURLWithShouldOpenExternalURLsPolicy(const void* pageRef, const void* urlRef, bool shouldOpenExternalURLs) {
    LoadURL(pageRef, urlRef, shouldOpenExternalURLs ? NKWebKit::ExternalAddresses::Allowed : NKWebKit::ExternalAddresses::NotAllowed, __func__);
}

void APS5_VABI WKPageLoadURLRequest(const void* pageRef, const void* urlRequestRef) {
    LoadURLRequest(pageRef, urlRequestRef, NKWebKit::ExternalAddresses::OnlyOtherSchemes, __func__);
}

void APS5_VABI WKPageLoadURLRequestWithUserData(const void* pageRef, const void* urlRequestRef, const void*) {
    LoadURLRequest(pageRef, urlRequestRef, NKWebKit::ExternalAddresses::NotAllowed, __func__);
}

void APS5_VABI WKPageLoadFile(const void* pageRef, const void* fileURLRef, const void* resourceDirectoryURLRef) {
    LoadFile(pageRef, fileURLRef, resourceDirectoryURLRef, __func__);
}

void APS5_VABI WKPageLoadFileWithUserData(const void* pageRef, const void* fileURLRef, const void* resourceDirectoryURLRef, const void*) {
    LoadFile(pageRef, fileURLRef, resourceDirectoryURLRef, __func__);
}

void APS5_VABI WKPageLoadHTMLString(const void* pageRef, const void* htmlStringRef, const void* baseURLRef) {
    LoadString(pageRef, htmlStringRef, "text/html", AddressOf(baseURLRef, __func__), __func__);
}

void APS5_VABI WKPageLoadHTMLStringWithUserData(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void*) {
    LoadString(pageRef, htmlStringRef, "text/html", AddressOf(baseURLRef, __func__), __func__);
}

void APS5_VABI WKPageLoadPlainTextString(const void* pageRef, const void* plainTextStringRef) {
    LoadString(pageRef, plainTextStringRef, "text/plain", "about:blank", __func__);
}

void APS5_VABI WKPageLoadPlainTextStringWithUserData(const void* pageRef, const void* plainTextStringRef, const void*) {
    LoadString(pageRef, plainTextStringRef, "text/plain", "about:blank", __func__);
}

void APS5_VABI WKPageSetPageDiagnosticLoggingClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    loader.SetDiagnosticLoggingClient(NKWebKit::ReadClient<WKPageDiagnosticLoggingClientV1, WKPageDiagnosticLoggingClientV0>(client, __func__));
}

void APS5_VABI WKPageSetPageLoaderClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    const auto loaderClient = NKWebKit::ReadClient<WKPageLoaderClientV6, WKPageLoaderClientV0, WKPageLoaderClientV1, WKPageLoaderClientV2, WKPageLoaderClientV3, WKPageLoaderClientV4, WKPageLoaderClientV5>(client, __func__);
    if (HasRemovedCallback(loaderClient)) GuestFault_nid_no_patch(__func__);
    loader.SetLoaderClient(loaderClient);
}

void APS5_VABI WKPageSetPageNavigationClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    constexpr std::size_t latestSizeOfWebKit610 = sizeof(WKPageNavigationClientV2) + sizeof(WKPageUnusedCallback);
    const auto latestSize = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? latestSizeOfWebKit610 : sizeof(WKPageNavigationClientV3);
    loader.SetNavigationClient(NKWebKit::ReadClient<WKPageNavigationClientV3, WKPageNavigationClientV0, WKPageNavigationClientV1, WKPageNavigationClientV2>(client, __func__, latestSize));
}

void APS5_VABI WKPageSetPagePolicyClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    const auto policyClient = NKWebKit::ReadClient<WKPagePolicyClientV2, WKPagePolicyClientV0, WKPagePolicyClientV1>(client, __func__);
    if (policyClient.unableToImplementPolicy && NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) GuestFault_nid_no_patch(__func__);
    loader.SetPolicyClient(policyClient);
}

void APS5_VABI WKPageSetPageStateClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    loader.SetStateClient(NKWebKit::ReadClient<WKPageStateClientV0>(client, __func__));
}

bool APS5_VABI WKPageTryClose(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    return true;
}

void APS5_VABI WKPageReload(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).Reload(NKWebKit::LoadType::Reload, __func__);
}

void APS5_VABI WKPageReloadFromOrigin(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).Reload(NKWebKit::LoadType::ReloadFromOrigin, __func__);
}

void APS5_VABI WKPageReloadExpiredOnly(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).Reload(NKWebKit::LoadType::ReloadExpiredOnly, __func__);
}

void APS5_VABI WKPageReloadWithoutContentBlockers(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).Reload(NKWebKit::LoadType::Reload, __func__);
}

void APS5_VABI WKPageStopLoading(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).StopLoading();
}

}

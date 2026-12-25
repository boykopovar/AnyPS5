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

#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"

#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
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

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

void CopyInClient(void* destination, const void* source, std::size_t size, const char* function) {
    const ErrnoGuard guard;
    if (size - 1 > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(source)) GuestFault_nid_no_patch(function);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size) || !GuestCopyIn_nid_no_patch(destination, source, size)) GuestFault_nid_no_patch(function);
}

template <typename TLatest, typename... TOlder>
TLatest ReadClient(const WKPageClientBase* source, const char* function, std::size_t latestSize = sizeof(TLatest)) {
    const std::size_t sizes[] = {sizeof(TOlder)..., latestSize};
    TLatest client{};
    if (!source) return client;
    WKPageClientBase base{};
    CopyInClient(&base, source, sizeof(base), function);
    if (base.version < 0) GuestFault_nid_no_patch(function);
    if (static_cast<std::size_t>(base.version) < std::size(sizes)) CopyInClient(&client, source, sizes[base.version], function);
    return client;
}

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

std::vector<std::uint8_t> CodeUnitsOf(const void* stringRef, const char* function) {
    const auto text = StringOf(stringRef, function).value_or(std::u16string());
    std::vector<std::uint8_t> data;
    data.reserve(text.size() * 2);
    for (const auto unit : text) {
        data.push_back(static_cast<std::uint8_t>(unit));
        data.push_back(static_cast<std::uint8_t>(unit >> 8));
    }
    return data;
}

void LoadString(const void* pageRef, const void* stringRef, const char* mimeType, std::string baseURL, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    loader.LoadData(CodeUnitsOf(stringRef, function), mimeType, u"utf-16", std::move(baseURL), function);
}

void LoadAlternateString(const void* pageRef, const void* stringRef, const void* baseURLRef, const void* unreachableURLRef, const char* function) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, function);
    const auto unreachableURL = unreachableURLRef ? std::optional(AddressOf(unreachableURLRef, function)) : std::nullopt;
    loader.LoadAlternateHTML(CodeUnitsOf(stringRef, function), u"utf-16", AddressOf(baseURLRef, function), unreachableURL, function);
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
    if (!configuration.websiteDataStore) configuration.websiteDataStore = DefaultWebsiteDataStore();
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
    pool.configuration->processSwapsOnNavigationFromExperimentalFeatures =
        static_cast<const Preferences&>(*configuration->preferences).GetBool(u"ProcessSwapOnCrossSiteNavigationEnabled");
    page->loader->InitializeWebPage();
    return ToRef(std::move(view));
}

const void* APS5_VABI WKViewGetPage(const void* viewRef) {
    return NKWebKit::Cast<NKWebKit::View>(viewRef, __func__)->page.Get();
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

void APS5_VABI WKPageSetPageLoaderClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    const auto loaderClient = ReadClient<WKPageLoaderClientV6, WKPageLoaderClientV0, WKPageLoaderClientV1, WKPageLoaderClientV2, WKPageLoaderClientV3, WKPageLoaderClientV4, WKPageLoaderClientV5>(client, __func__);
    if (HasRemovedCallback(loaderClient)) GuestFault_nid_no_patch(__func__);
    loader.SetLoaderClient(loaderClient);
}

void APS5_VABI WKPageSetPageNavigationClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    constexpr std::size_t latestSizeOfWebKit610 = sizeof(WKPageNavigationClientV2) + sizeof(WKPageUnusedCallback);
    const auto latestSize = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? latestSizeOfWebKit610 : sizeof(WKPageNavigationClientV3);
    loader.SetNavigationClient(ReadClient<WKPageNavigationClientV3, WKPageNavigationClientV0, WKPageNavigationClientV1, WKPageNavigationClientV2>(client, __func__, latestSize));
}

void APS5_VABI WKPageSetPagePolicyClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    loader.SetPolicyClient(ReadClient<WKPagePolicyClientV2, WKPagePolicyClientV0, WKPagePolicyClientV1>(client, __func__));
}

void APS5_VABI WKPageSetPageStateClient(const void* pageRef, const WKPageClientBase* client) {
    auto& loader = NKWebKit::PageLoader::OfMutable(pageRef, __func__);
    loader.SetStateClient(ReadClient<WKPageStateClientV0>(client, __func__));
}

void APS5_VABI WKPageStopLoading(const void* pageRef) {
    NKWebKit::PageLoader::OfMutable(pageRef, __func__).StopLoading();
}

}

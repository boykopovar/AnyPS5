// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/WKPageNavigationClient.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/WKPageLoaderClient.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/WKPageStateClient.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKPagePolicyClient.h@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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
 * Copyright (C) 2013 Apple Inc. All rights reserved.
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
 * Copyright (C) 2019 Sony Interactive Entertainment Inc.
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

#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>

struct WKPageClientBase {
    std::int32_t version;
    const void* clientInfo;
};

using WKPagePolicyCallback = void (APS5_VABI*)(const void* page, const void* subject, const void* listener, const void* userData, const void* clientInfo);
using WKPageNavigationCallback = void (APS5_VABI*)(const void* page, const void* navigation, const void* userData, const void* clientInfo);
using WKPageNavigationFailCallback = void (APS5_VABI*)(const void* page, const void* navigation, const void* error, const void* userData, const void* clientInfo);
using WKPageFrameLoadCallback = void (APS5_VABI*)(const void* page, const void* frame, const void* userData, const void* clientInfo);
using WKPageFrameLoadFailCallback = void (APS5_VABI*)(const void* page, const void* frame, const void* error, const void* userData, const void* clientInfo);
using WKPageStateCallback = void (APS5_VABI*)(const void* clientInfo);
using WKPageProcessTerminatedCallback = void (APS5_VABI*)(const void* page, std::uint32_t reason, const void* clientInfo);
using WKPageBackForwardListCallback = void (APS5_VABI*)(const void* page, const void* addedItem, const void* removedItems, const void* clientInfo);
using WKPageKeepBackForwardListItemCallback = bool (APS5_VABI*)(const void* page, const void* item, const void* clientInfo);
using WKPageUnusedCallback = void (APS5_VABI*)();
using WKPageNavigationPolicyCallbackV0 = void (APS5_VABI*)(const void* page, const void* frame, std::uint32_t navigationType, std::uint32_t modifiers, std::int32_t mouseButton,
    const void* request, const void* listener, const void* userData, const void* clientInfo);
using WKPageNavigationPolicyCallbackV1 = void (APS5_VABI*)(const void* page, const void* frame, std::uint32_t navigationType, std::uint32_t modifiers, std::int32_t mouseButton,
    const void* originatingFrame, const void* request, const void* listener, const void* userData, const void* clientInfo);
using WKPageNavigationPolicyCallbackV2 = void (APS5_VABI*)(const void* page, const void* frame, std::uint32_t navigationType, std::uint32_t modifiers, std::int32_t mouseButton,
    const void* originatingFrame, const void* originalRequest, const void* request, const void* listener, const void* userData, const void* clientInfo);

using WKPageResponsePolicyCallbackV0 = void (APS5_VABI*)(const void* page, const void* frame, const void* response, const void* request, const void* listener, const void* userData, const void* clientInfo);
using WKPageResponsePolicyCallbackV1 = void (APS5_VABI*)(const void* page, const void* frame, const void* response, const void* request, bool canShowMIMEType, const void* listener, const void* userData, const void* clientInfo);

using WKPageSameDocumentNavigationCallback = void (APS5_VABI*)(const void* page, const void* navigation, std::uint32_t type, const void* userData, const void* clientInfo);

struct WKPageNavigationClientV0 {
    WKPageClientBase base;
    WKPagePolicyCallback decidePolicyForNavigationAction;
    WKPagePolicyCallback decidePolicyForNavigationResponse;
    WKPageUnusedCallback decidePolicyForPluginLoad;
    WKPageNavigationCallback didStartProvisionalNavigation;
    WKPageNavigationCallback didReceiveServerRedirectForProvisionalNavigation;
    WKPageNavigationFailCallback didFailProvisionalNavigation;
    WKPageNavigationCallback didCommitNavigation;
    WKPageNavigationCallback didFinishNavigation;
    WKPageNavigationFailCallback didFailNavigation;
    WKPageUnusedCallback didFailProvisionalLoadInSubframe;
    WKPageNavigationCallback didFinishDocumentLoad;
    WKPageSameDocumentNavigationCallback didSameDocumentNavigation;
    WKPageUnusedCallback renderingProgressDidChange;
    WKPageUnusedCallback canAuthenticateAgainstProtectionSpace;
    WKPageUnusedCallback didReceiveAuthenticationChallenge;
    WKPageUnusedCallback webProcessDidCrash;
    WKPageUnusedCallback copyWebCryptoMasterKey;
    WKPageUnusedCallback didBeginNavigationGesture;
    WKPageUnusedCallback willEndNavigationGesture;
    WKPageUnusedCallback didEndNavigationGesture;
    WKPageUnusedCallback didRemoveNavigationGestureSnapshot;
};

struct WKPageNavigationClientV1 : WKPageNavigationClientV0 {
    WKPageProcessTerminatedCallback webProcessDidTerminate;
};

struct WKPageNavigationClientV2 : WKPageNavigationClientV1 {
    WKPageUnusedCallback contentRuleListNotification;
};

struct WKPageNavigationClientV3 : WKPageNavigationClientV2 {
    WKPageUnusedCallback copySignedPublicKeyAndChallengeString;
    WKPageUnusedCallback navigationActionDidBecomeDownload;
    WKPageUnusedCallback navigationResponseDidBecomeDownload;
    WKPageUnusedCallback contextMenuDidCreateDownload;
};

struct WKPageLoaderClientV0 {
    WKPageClientBase base;
    WKPageFrameLoadCallback didStartProvisionalLoadForFrame;
    WKPageFrameLoadCallback didReceiveServerRedirectForProvisionalLoadForFrame;
    WKPageFrameLoadFailCallback didFailProvisionalLoadWithErrorForFrame;
    WKPageFrameLoadCallback didCommitLoadForFrame;
    WKPageUnusedCallback didFinishDocumentLoadForFrame;
    WKPageFrameLoadCallback didFinishLoadForFrame;
    WKPageFrameLoadFailCallback didFailLoadWithErrorForFrame;
    WKPageUnusedCallback didSameDocumentNavigationForFrame;
    WKPageUnusedCallback didReceiveTitleForFrame;
    WKPageUnusedCallback didFirstLayoutForFrame;
    WKPageUnusedCallback didFirstVisuallyNonEmptyLayoutForFrame;
    WKPageUnusedCallback didRemoveFrameFromHierarchy;
    WKPageUnusedCallback didDisplayInsecureContentForFrame;
    WKPageUnusedCallback didRunInsecureContentForFrame;
    WKPageUnusedCallback canAuthenticateAgainstProtectionSpaceInFrame;
    WKPageUnusedCallback didReceiveAuthenticationChallengeInFrame;
    WKPageUnusedCallback didStartProgress;
    WKPageUnusedCallback didChangeProgress;
    WKPageUnusedCallback didFinishProgress;
    WKPageUnusedCallback processDidBecomeUnresponsive;
    WKPageUnusedCallback processDidBecomeResponsive;
    WKPageUnusedCallback processDidCrash;
    WKPageBackForwardListCallback didChangeBackForwardList;
    WKPageUnusedCallback shouldGoToBackForwardListItem;
    WKPageUnusedCallback didFailToInitializePlugin_deprecatedForUseWithV0;
};

struct WKPageLoaderClientV1 : WKPageLoaderClientV0 {
    WKPageUnusedCallback didDetectXSSForFrame;
    WKPageUnusedCallback didNewFirstVisuallyNonEmptyLayout_unavailable;
    WKPageUnusedCallback willGoToBackForwardListItem;
    WKPageUnusedCallback interactionOccurredWhileProcessUnresponsive;
    WKPageUnusedCallback pluginDidFail_deprecatedForUseWithV1;
};

struct WKPageLoaderClientV2 : WKPageLoaderClientV1 {
    WKPageUnusedCallback didReceiveIntentForFrame_unavailable;
    WKPageUnusedCallback registerIntentServiceForFrame_unavailable;
    WKPageUnusedCallback didLayout;
    WKPageUnusedCallback pluginLoadPolicy_deprecatedForUseWithV2;
    WKPageUnusedCallback pluginDidFail;
};

struct WKPageLoaderClientV3 : WKPageLoaderClientV2 {
    WKPageUnusedCallback pluginLoadPolicy;
};

struct WKPageLoaderClientV4 : WKPageLoaderClientV3 {
    WKPageUnusedCallback webGLLoadPolicy;
    WKPageUnusedCallback resolveWebGLLoadPolicy;
};

struct WKPageLoaderClientV5 : WKPageLoaderClientV4 {
    WKPageKeepBackForwardListItemCallback shouldKeepCurrentBackForwardListItemInList;
};

struct WKPageLoaderClientV6 : WKPageLoaderClientV5 {
    WKPageUnusedCallback navigationGestureDidBegin;
    WKPageUnusedCallback navigationGestureWillEnd;
    WKPageUnusedCallback navigationGestureDidEnd;
};

using WKPageLogDiagnosticMessageCallback = void (APS5_VABI*)(const void* page, const void* message, const void* description, const void* clientInfo);

struct WKPageDiagnosticLoggingClientV0 {
    WKPageClientBase base;
    WKPageLogDiagnosticMessageCallback logDiagnosticMessage;
    WKPageUnusedCallback logDiagnosticMessageWithResult;
    WKPageUnusedCallback logDiagnosticMessageWithValue;
};

struct WKPageDiagnosticLoggingClientV1 : WKPageDiagnosticLoggingClientV0 {
    WKPageUnusedCallback logDiagnosticMessageWithEnhancedPrivacy;
};

struct WKPagePolicyClientV0 {
    WKPageClientBase base;
    WKPageNavigationPolicyCallbackV0 decidePolicyForNavigationAction_deprecatedForUseWithV0;
    WKPageUnusedCallback decidePolicyForNewWindowAction;
    WKPageResponsePolicyCallbackV0 decidePolicyForResponse_deprecatedForUseWithV0;
    WKPageUnusedCallback unableToImplementPolicy;
};

struct WKPagePolicyClientV1 : WKPagePolicyClientV0 {
    WKPageNavigationPolicyCallbackV1 decidePolicyForNavigationAction_deprecatedForUseWithV1;
    WKPageResponsePolicyCallbackV1 decidePolicyForResponse;
};

struct WKPagePolicyClientV2 : WKPagePolicyClientV1 {
    WKPageNavigationPolicyCallbackV2 decidePolicyForNavigationAction;
};

struct WKPageStateClientV0 {
    WKPageClientBase base;
    WKPageStateCallback willChangeIsLoading;
    WKPageStateCallback didChangeIsLoading;
    WKPageStateCallback willChangeTitle;
    WKPageStateCallback didChangeTitle;
    WKPageStateCallback willChangeActiveURL;
    WKPageStateCallback didChangeActiveURL;
    WKPageStateCallback willChangeHasOnlySecureContent;
    WKPageStateCallback didChangeHasOnlySecureContent;
    WKPageStateCallback willChangeEstimatedProgress;
    WKPageStateCallback didChangeEstimatedProgress;
    WKPageStateCallback willChangeCanGoBack;
    WKPageStateCallback didChangeCanGoBack;
    WKPageStateCallback willChangeCanGoForward;
    WKPageStateCallback didChangeCanGoForward;
    WKPageStateCallback willChangeNetworkRequestsInProgress;
    WKPageStateCallback didChangeNetworkRequestsInProgress;
    WKPageStateCallback willChangeCertificateInfo;
    WKPageStateCallback didChangeCertificateInfo;
    WKPageStateCallback willChangeWebProcessIsResponsive;
    WKPageStateCallback didChangeWebProcessIsResponsive;
    WKPageStateCallback didSwapWebProcesses;
};

using WKPagePostPresentationUpdateFunction = void (APS5_VABI*)(const void* error, void* context);
using WKPageSessionStateFilterCallback = bool (APS5_VABI*)(const void* pageRef, const void* valueType, const void* value, void* context);

extern "C" {

const void* APS5_VABI WKContextGetApplicationCacheManager(const void* contextRef);
const void* APS5_VABI WKContextGetKeyValueStorageManager(const void* contextRef);
const void* APS5_VABI WKContextGetResourceCacheManager(const void* contextRef);
const void* APS5_VABI WKContextGetWebsiteDataStore(const void* contextRef);
const void* APS5_VABI WKErrorCopyDomain(const void* errorRef);
const void* APS5_VABI WKErrorCopyFailingURL(const void* errorRef);
const void* APS5_VABI WKErrorCopyLocalizedDescription(const void* errorRef);
std::int32_t APS5_VABI WKErrorGetErrorCode(const void* errorRef);
const void* APS5_VABI WKFrameGetCertificateInfo(const void* frameRef);
const void* APS5_VABI WKInspectorGetPage(const void* inspectorRef);
void APS5_VABI WKPageCallAfterNextPresentationUpdate(const void* pageRef, void* context, WKPagePostPresentationUpdateFunction callback);
const void* APS5_VABI WKPageCopySessionState(const void* pageRef, void* context, WKPageSessionStateFilterCallback filter);
const void* APS5_VABI WKPageGetBackForwardList(const void* pageRef);
const void* APS5_VABI WKPageGetContext(const void* pageRef);
const void* APS5_VABI WKPageGetFocusedFrame(const void* pageRef);
const void* APS5_VABI WKPageGetMainFrame(const void* pageRef);
std::uint32_t APS5_VABI WKPageGetPageCount(const void* pageRef);
const void* APS5_VABI WKPageGetPageGroup(const void* pageRef);
std::uint64_t APS5_VABI WKPageGetRenderTreeSize(const void* pageRef);
void APS5_VABI WKPageLoadAlternateHTMLString(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void* unreachableURLRef);
void APS5_VABI WKPageLoadAlternateHTMLStringWithUserData(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void* unreachableURLRef, const void* userDataRef);
void APS5_VABI WKPageLoadData(const void* pageRef, const void* dataRef, const void* mimeTypeRef, const void* encodingRef, const void* baseURLRef);
void APS5_VABI WKPageLoadDataWithUserData(const void* pageRef, const void* dataRef, const void* mimeTypeRef, const void* encodingRef, const void* baseURLRef, const void* userDataRef);
void APS5_VABI WKPageLoadURL(const void* pageRef, const void* urlRef);
void APS5_VABI WKPageLoadURLWithUserData(const void* pageRef, const void* urlRef, const void* userDataRef);
void APS5_VABI WKPageLoadURLWithShouldOpenExternalURLsPolicy(const void* pageRef, const void* urlRef, bool shouldOpenExternalURLs);
void APS5_VABI WKPageLoadURLRequest(const void* pageRef, const void* urlRequestRef);
void APS5_VABI WKPageLoadURLRequestWithUserData(const void* pageRef, const void* urlRequestRef, const void* userDataRef);
void APS5_VABI WKPageLoadFile(const void* pageRef, const void* fileURLRef, const void* resourceDirectoryURLRef);
void APS5_VABI WKPageLoadFileWithUserData(const void* pageRef, const void* fileURLRef, const void* resourceDirectoryURLRef, const void* userDataRef);
void APS5_VABI WKPageLoadHTMLString(const void* pageRef, const void* htmlStringRef, const void* baseURLRef);
void APS5_VABI WKPageLoadHTMLStringWithUserData(const void* pageRef, const void* htmlStringRef, const void* baseURLRef, const void* userDataRef);
void APS5_VABI WKPageLoadPlainTextString(const void* pageRef, const void* plainTextStringRef);
void APS5_VABI WKPageLoadPlainTextStringWithUserData(const void* pageRef, const void* plainTextStringRef, const void* userDataRef);
void APS5_VABI WKPageRestoreFromSessionState(const void* pageRef, const void* sessionStateRef);
void APS5_VABI WKPageRestoreFromSessionStateWithoutNavigation(const void* pageRef, const void* sessionStateRef);
void APS5_VABI WKPageSetPageDiagnosticLoggingClient(const void* pageRef, const WKPageClientBase* client);
void APS5_VABI WKPageSetPageLoaderClient(const void* pageRef, const WKPageClientBase* client);
void APS5_VABI WKPageSetPageNavigationClient(const void* pageRef, const WKPageClientBase* client);
void APS5_VABI WKPageSetPagePolicyClient(const void* pageRef, const WKPageClientBase* client);
void APS5_VABI WKPageSetPageStateClient(const void* pageRef, const WKPageClientBase* client);
void APS5_VABI WKPageReload(const void* pageRef);
void APS5_VABI WKPageReloadFromOrigin(const void* pageRef);
void APS5_VABI WKPageReloadExpiredOnly(const void* pageRef);
void APS5_VABI WKPageReloadWithoutContentBlockers(const void* pageRef);
void APS5_VABI WKPageStopLoading(const void* pageRef);
bool APS5_VABI WKPageTryClose(const void* pageRef);
const void* APS5_VABI WKViewCreate(const void* configurationRef);
const void* APS5_VABI WKViewGetPage(const void* viewRef);
const void* APS5_VABI WKWebsiteDataStoreGetDefaultDataStore();

}

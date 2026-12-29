// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKContextHistoryClient.h@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKContextConnectionClient.h@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKContextInjectedBundleClient.h@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from WebKit/WebKit/Source/WebKit/Shared/API/c/WKConnectionRef.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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

#include "prx/libc/include/General.hpp"

#include <cstdint>

struct WKContextClientBase {
    std::int32_t version;
    const void* clientInfo;
};

using WKContextUnusedCallback = void (APS5_VABI*)();
using WKContextNavigationDataCallback = void (APS5_VABI*)(const void* context, const void* page, const void* navigationData, const void* frame, const void* clientInfo);
using WKContextServerRedirectCallback = void (APS5_VABI*)(const void* context, const void* page, const void* sourceURL, const void* destinationURL, const void* sourceFrame, const void* clientInfo);
using WKContextHistoryTitleCallback = void (APS5_VABI*)(const void* context, const void* page, const void* title, const void* url, const void* frame, const void* clientInfo);
using WKContextPopulateVisitedLinksCallback = void (APS5_VABI*)(const void* context, const void* clientInfo);
using WKContextDidCreateConnectionCallback = void (APS5_VABI*)(const void* context, const void* connection, const void* clientInfo);
using WKContextInitializationUserDataCallback = const void* (APS5_VABI*)(const void* context, const void* clientInfo);
using WKConnectionDidCloseCallback = void (APS5_VABI*)(const void* connection, const void* clientInfo);

struct WKContextHistoryClientV0 {
    WKContextClientBase base;
    WKContextNavigationDataCallback didNavigateWithNavigationData;
    WKContextUnusedCallback didPerformClientRedirect;
    WKContextServerRedirectCallback didPerformServerRedirect;
    WKContextHistoryTitleCallback didUpdateHistoryTitle;
    WKContextPopulateVisitedLinksCallback populateVisitedLinks;
};

struct WKContextConnectionClientV0 {
    WKContextClientBase base;
    WKContextDidCreateConnectionCallback didCreateConnection;
};

struct WKContextInjectedBundleClientV0 {
    WKContextClientBase base;
    WKContextUnusedCallback didReceiveMessageFromInjectedBundle;
    WKContextUnusedCallback didReceiveSynchronousMessageFromInjectedBundle;
};

struct WKContextInjectedBundleClientV1 : WKContextInjectedBundleClientV0 {
    WKContextInitializationUserDataCallback getInjectedBundleInitializationUserData;
};

struct WKContextInjectedBundleClientV2 : WKContextInjectedBundleClientV1 {
    WKContextUnusedCallback didReceiveSynchronousMessageFromInjectedBundleWithListener;
};

struct WKConnectionClientV0 {
    WKContextClientBase base;
    WKContextUnusedCallback didReceiveMessage;
    WKConnectionDidCloseCallback didClose;
};

extern "C" {

void APS5_VABI WKContextSetConnectionClient(const void* contextRef, const WKContextClientBase* client);
void APS5_VABI WKContextSetHistoryClient(const void* contextRef, const WKContextClientBase* client);
void APS5_VABI WKContextSetInjectedBundleClient(const void* contextRef, const WKContextClientBase* client);

}

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKContext.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010, 2011, 2012 Apple Inc. All rights reserved.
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
#include "prx/libSceNKWebKit/include/ContextClientExports.hpp"

#include "prx/libSceNKWebKit/src/ClientReader.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"

#include <memory>

namespace {

void SetAddsVisitedLinks(const std::shared_ptr<NKWebKit::WebProcess>& process, bool addsVisitedLinks) {
    if (!process) return;
    for (auto* page : process->pages) page->addsVisitedLinks = addsVisitedLinks;
}

}  // namespace

extern "C" {

void APS5_VABI WKContextSetConnectionClient(const void* contextRef, const WKContextClientBase* client) {
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    pool->connectionClient = NKWebKit::ReadClient<WKContextConnectionClientV0>(client, __func__);
}

void APS5_VABI WKContextSetHistoryClient(const void* contextRef, const WKContextClientBase* client) {
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    pool->historyClient = NKWebKit::ReadClient<WKContextHistoryClientV0>(client, __func__);
    const bool addsVisitedLinks = pool->historyClient.populateVisitedLinks;
    SetAddsVisitedLinks(pool->unlaunchedProcess, addsVisitedLinks);
    for (const auto& candidate : pool->webProcesses) {
        const auto process = candidate.lock();
        if (process && process->running) SetAddsVisitedLinks(process, addsVisitedLinks);
    }
}

void APS5_VABI WKContextSetInjectedBundleClient(const void* contextRef, const WKContextClientBase* client) {
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    pool->injectedBundleClient = NKWebKit::ReadClient<WKContextInjectedBundleClientV2, WKContextInjectedBundleClientV0, WKContextInjectedBundleClientV1>(client, __func__);
}

}

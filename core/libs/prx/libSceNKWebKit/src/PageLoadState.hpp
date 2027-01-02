// Derived from WebKit/WebKit/Source/WebKit/UIProcess/PageLoadState.h@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2013-2015 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <string>

namespace NKWebKit {

class Page;

class PageLoadState {
public:
    enum class State : std::uint8_t { Provisional, Committed, Finished };

    struct PendingAPIRequest {
        std::uint64_t navigationID = 0;
        std::optional<std::string> url;
    };

    class Transaction {
    public:
        explicit Transaction(PageLoadState& pageLoadState);
        Transaction(const Transaction&) = delete;
        Transaction& operator=(const Transaction&) = delete;
        ~Transaction() noexcept(false);

    private:
        PageLoadState& pageLoadState;
        int exceptions = std::uncaught_exceptions();
    };

    explicit PageLoadState(Page& page) : page(page) {}

    void SetClient(const WKPageStateClientV0& stateClient);
    void CommitChanges();
    void Reset();

    std::optional<std::string> ActiveURL() const;
    std::optional<std::string> CommittedURL() const;
    std::optional<std::string> ResourceDirectory() const;

    void SetPendingAPIRequest(PendingAPIRequest request, std::optional<std::string> resourceDirectory = std::nullopt);
    void ClearPendingAPIRequest();
    void ClearPendingAPIRequestOf(std::uint64_t navigationID);
    void ClearPendingAPIRequestUnlessFor(const std::string& url);
    void SetUnreachableURL(std::optional<std::string> unreachableURL);
    void DidStartProvisionalLoad(const std::string& url, std::optional<std::string> unreachableURL);
    void DidReceiveServerRedirectForProvisionalLoad(const std::string& url);
    void DidFailProvisionalLoad();
    void DidCommitLoad(Retained<CertificateInfo> certificateInfo);
    void DidFinishLoad();
    void DidDisplayInsecureContent();
    void DidFailLoad();
    void SetTitle(std::optional<std::u16string> title);
    void SetCanGoBack(bool canGoBack);
    void SetCanGoForward(bool canGoForward);
    void DidStartProgress();
    void DidChangeProgress(double value);
    void DidFinishProgress();
    void SetNetworkRequestsInProgress(bool networkRequestsInProgress);
    void DidSwapWebProcesses();

private:
    struct Data {
        State state = State::Finished;
        PendingAPIRequest pendingAPIRequest;
        std::optional<std::string> resourceDirectory;
        std::optional<std::string> provisionalURL;
        std::optional<std::string> url;
        bool hasInsecureContent = false;
        std::optional<std::string> unreachableURL;
        std::optional<std::u16string> title;
        bool canGoBack = false;
        bool canGoForward = false;
        double estimatedProgress = 0.0;
        bool networkRequestsInProgress = false;
        Retained<CertificateInfo> certificateInfo;
    };

    static bool isLoading(const Data& data);
    static const std::optional<std::string>& activeURL(const Data& data);
    static bool hasOnlySecureContent(const Data& data);
    static double estimatedProgress(const Data& data);

    std::unique_lock<std::mutex> lockState() const;
    Data& uncommittedChanges();
    void setUnreachableURL(std::optional<std::string> unreachableURL);
    void commitChanges(std::unique_lock<std::mutex>& lock);
    void publish();
    void callClient(std::unique_lock<std::mutex>& lock, WKPageStateCallback WKPageStateClientV0::*callback);

    Page& page;
    WKPageStateClientV0 client{};
    Data committed;
    Data uncommitted;
    std::optional<std::string> lastUnreachableURL;
    bool mayHaveUncommittedChanges = false;
    unsigned outstandingTransactionCount = 0;
};

}  // namespace NKWebKit

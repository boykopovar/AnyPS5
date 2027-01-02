// Derived from WebKit/WebKit/Source/WebKit/UIProcess/PageLoadState.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/PageLoadState.hpp"

#include "prx/libSceNKWebKit/src/Configuration.hpp"

#include <algorithm>
#include <mutex>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr double kInitialProgressValue = 0.1;

bool ProtocolIsHTTPS(const std::optional<std::string>& url) {
    constexpr std::string_view scheme = "https:";
    return url && url->size() >= scheme.size() && std::equal(scheme.begin(), scheme.end(), url->begin(), [](char expected, char actual) {
        return expected == (actual >= 'A' && actual <= 'Z' ? actual - 'A' + 'a' : actual);
    });
}

void Publish(Retained<URL>& target, const std::optional<std::string>& url) {
    if (!url) target = nullptr;
    else if (!target || target->text != *url) target = Make<URL>(*url);
}

}  // namespace

PageLoadState::Transaction::Transaction(PageLoadState& pageLoadState) : pageLoadState(pageLoadState) {
    const auto lock = pageLoadState.lockState();
    ++pageLoadState.outstandingTransactionCount;
}

PageLoadState::Transaction::~Transaction() noexcept(false) {
    auto lock = pageLoadState.lockState();
    if (--pageLoadState.outstandingTransactionCount == 0 && std::uncaught_exceptions() == exceptions)
        pageLoadState.commitChanges(lock);
}

void PageLoadState::SetClient(const WKPageStateClientV0& stateClient) {
    const auto lock = lockState();
    client = stateClient;
}

void PageLoadState::CommitChanges() {
    auto lock = lockState();
    commitChanges(lock);
}

std::unique_lock<std::mutex> PageLoadState::lockState() const {
    return std::unique_lock(page.loadStateMutex);
}

void PageLoadState::commitChanges(std::unique_lock<std::mutex>& lock) {
    if (!mayHaveUncommittedChanges) return;
    mayHaveUncommittedChanges = false;

    const bool canGoBackChanged = committed.canGoBack != uncommitted.canGoBack;
    const bool canGoForwardChanged = committed.canGoForward != uncommitted.canGoForward;
    const bool titleChanged = committed.title != uncommitted.title;
    const bool isLoadingChanged = isLoading(committed) != isLoading(uncommitted);
    const bool activeURLChanged = activeURL(committed) != activeURL(uncommitted);
    const bool hasOnlySecureContentChanged = hasOnlySecureContent(committed) != hasOnlySecureContent(uncommitted);
    const bool estimatedProgressChanged = estimatedProgress(committed) != estimatedProgress(uncommitted);
    const bool networkRequestsInProgressChanged = committed.networkRequestsInProgress != uncommitted.networkRequestsInProgress;
    const bool certificateInfoChanged = committed.certificateInfo.Get() != uncommitted.certificateInfo.Get();

    if (canGoBackChanged) callClient(lock, &WKPageStateClientV0::willChangeCanGoBack);
    if (canGoForwardChanged) callClient(lock, &WKPageStateClientV0::willChangeCanGoForward);
    if (titleChanged) callClient(lock, &WKPageStateClientV0::willChangeTitle);
    if (isLoadingChanged) callClient(lock, &WKPageStateClientV0::willChangeIsLoading);
    if (activeURLChanged) callClient(lock, &WKPageStateClientV0::willChangeActiveURL);
    if (hasOnlySecureContentChanged) callClient(lock, &WKPageStateClientV0::willChangeHasOnlySecureContent);
    if (estimatedProgressChanged) callClient(lock, &WKPageStateClientV0::willChangeEstimatedProgress);
    if (networkRequestsInProgressChanged) callClient(lock, &WKPageStateClientV0::willChangeNetworkRequestsInProgress);
    if (certificateInfoChanged) callClient(lock, &WKPageStateClientV0::willChangeCertificateInfo);

    committed = uncommitted;
    publish();

    if (certificateInfoChanged) callClient(lock, &WKPageStateClientV0::didChangeCertificateInfo);
    if (networkRequestsInProgressChanged) callClient(lock, &WKPageStateClientV0::didChangeNetworkRequestsInProgress);
    if (estimatedProgressChanged) callClient(lock, &WKPageStateClientV0::didChangeEstimatedProgress);
    if (hasOnlySecureContentChanged) callClient(lock, &WKPageStateClientV0::didChangeHasOnlySecureContent);
    if (activeURLChanged) callClient(lock, &WKPageStateClientV0::didChangeActiveURL);
    if (isLoadingChanged) callClient(lock, &WKPageStateClientV0::didChangeIsLoading);
    if (titleChanged) callClient(lock, &WKPageStateClientV0::didChangeTitle);
    if (canGoForwardChanged) callClient(lock, &WKPageStateClientV0::didChangeCanGoForward);
    if (canGoBackChanged) callClient(lock, &WKPageStateClientV0::didChangeCanGoBack);
}

const std::optional<std::string>& PageLoadState::activeURL(const Data& data) {
    if (data.pendingAPIRequest.url) return data.pendingAPIRequest.url;
    if (data.unreachableURL && !data.unreachableURL->empty()) return data.unreachableURL;
    return data.state == State::Provisional ? data.provisionalURL : data.url;
}

bool PageLoadState::hasOnlySecureContent(const Data& data) {
    return !data.hasInsecureContent && ProtocolIsHTTPS(data.state == State::Provisional ? data.provisionalURL : data.url);
}

double PageLoadState::estimatedProgress(const Data& data) {
    return data.pendingAPIRequest.url ? kInitialProgressValue : data.estimatedProgress;
}

bool PageLoadState::isLoading(const Data& data) {
    return data.pendingAPIRequest.url || data.state != State::Finished;
}

std::optional<std::string> PageLoadState::ActiveURL() const {
    const auto lock = lockState();
    return activeURL(committed);
}

std::optional<std::string> PageLoadState::CommittedURL() const {
    const auto lock = lockState();
    return committed.url;
}

std::optional<std::string> PageLoadState::ResourceDirectory() const {
    const auto lock = lockState();
    return committed.resourceDirectory;
}

void PageLoadState::Reset() {
    const auto lock = lockState();
    auto& data = uncommittedChanges();
    Data afterReset;
    afterReset.canGoBack = data.canGoBack;
    afterReset.canGoForward = data.canGoForward;
    afterReset.certificateInfo = std::move(data.certificateInfo);
    afterReset.resourceDirectory = std::move(data.resourceDirectory);
    data = std::move(afterReset);
    lastUnreachableURL.reset();
}

void PageLoadState::SetPendingAPIRequest(PendingAPIRequest request, std::optional<std::string> resourceDirectory) {
    const auto lock = lockState();
    auto& data = uncommittedChanges();
    data.pendingAPIRequest = std::move(request);
    data.resourceDirectory = std::move(resourceDirectory);
}

void PageLoadState::ClearPendingAPIRequest() {
    const auto lock = lockState();
    uncommittedChanges().pendingAPIRequest = {};
}

void PageLoadState::ClearPendingAPIRequestOf(std::uint64_t navigationID) {
    const auto lock = lockState();
    if (committed.pendingAPIRequest.navigationID == navigationID) uncommittedChanges().pendingAPIRequest = {};
}

void PageLoadState::ClearPendingAPIRequestUnlessFor(const std::string& url) {
    const auto lock = lockState();
    if (committed.pendingAPIRequest.url != url) uncommittedChanges().pendingAPIRequest = {};
}

void PageLoadState::SetUnreachableURL(std::optional<std::string> unreachableURL) {
    const auto lock = lockState();
    setUnreachableURL(std::move(unreachableURL));
}

void PageLoadState::setUnreachableURL(std::optional<std::string> unreachableURL) {
    lastUnreachableURL = std::exchange(uncommittedChanges().unreachableURL, std::move(unreachableURL));
}

void PageLoadState::DidStartProvisionalLoad(const std::string& url, std::optional<std::string> unreachableURL) {
    const auto lock = lockState();
    auto& data = uncommittedChanges();
    data.state = State::Provisional;
    data.provisionalURL = url;
    setUnreachableURL(std::move(unreachableURL));
}

void PageLoadState::DidReceiveServerRedirectForProvisionalLoad(const std::string& url) {
    const auto lock = lockState();
    uncommittedChanges().provisionalURL = url;
}

void PageLoadState::DidFailProvisionalLoad() {
    const auto lock = lockState();
    auto& data = uncommittedChanges();
    data.state = State::Finished;
    data.provisionalURL.reset();
    data.unreachableURL = lastUnreachableURL;
}

void PageLoadState::DidCommitLoad(Retained<CertificateInfo> certificateInfo) {
    const auto lock = lockState();
    auto& data = uncommittedChanges();
    data.state = State::Committed;
    data.certificateInfo = std::move(certificateInfo);
    data.hasInsecureContent = false;
    data.url = std::exchange(data.provisionalURL, std::nullopt);
    data.title.reset();
}

void PageLoadState::DidFinishLoad() {
    const auto lock = lockState();
    uncommittedChanges().state = State::Finished;
}

void PageLoadState::DidDisplayInsecureContent() {
    const auto lock = lockState();
    uncommittedChanges().hasInsecureContent = true;
}

void PageLoadState::DidFailLoad() {
    const auto lock = lockState();
    uncommittedChanges().state = State::Finished;
}

void PageLoadState::SetTitle(std::optional<std::u16string> title) {
    const auto lock = lockState();
    uncommittedChanges().title = std::move(title);
}

void PageLoadState::SetCanGoBack(bool canGoBack) {
    const auto lock = lockState();
    uncommittedChanges().canGoBack = canGoBack;
}

void PageLoadState::SetCanGoForward(bool canGoForward) {
    const auto lock = lockState();
    uncommittedChanges().canGoForward = canGoForward;
}

void PageLoadState::DidStartProgress() {
    const auto lock = lockState();
    uncommittedChanges().estimatedProgress = kInitialProgressValue;
}

void PageLoadState::DidChangeProgress(double value) {
    const auto lock = lockState();
    uncommittedChanges().estimatedProgress = value;
}

void PageLoadState::DidFinishProgress() {
    const auto lock = lockState();
    uncommittedChanges().estimatedProgress = 1.0;
}

void PageLoadState::SetNetworkRequestsInProgress(bool networkRequestsInProgress) {
    const auto lock = lockState();
    uncommittedChanges().networkRequestsInProgress = networkRequestsInProgress;
}

void PageLoadState::DidSwapWebProcesses() {
    auto lock = lockState();
    callClient(lock, &WKPageStateClientV0::didSwapWebProcesses);
}

PageLoadState::Data& PageLoadState::uncommittedChanges() {
    mayHaveUncommittedChanges = true;
    return uncommitted;
}

void PageLoadState::publish() {
    page.title = committed.title;
    page.estimatedProgress = estimatedProgress(committed);
    Publish(page.activeURL, activeURL(committed));
    Publish(page.provisionalURL, committed.provisionalURL);
    Publish(page.committedURL, committed.url);
    Publish(page.pendingAPIRequestURL, committed.pendingAPIRequest.url);
}

void PageLoadState::callClient(std::unique_lock<std::mutex>& lock, WKPageStateCallback WKPageStateClientV0::*callback) {
    const auto function = client.*callback;
    if (!function) return;
    const auto* clientInfo = client.base.clientInfo;
    lock.unlock();
    function(clientInfo);
    lock.lock();
}

}  // namespace NKWebKit

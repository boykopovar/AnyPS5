// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebPageProxy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/FrameLoader.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2010-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Intel Corporation. All rights reserved.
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
 * Copyright (C) 2006-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008 Alp Toker <alp@atoker.com>
 * Copyright (C) Research In Motion Limited 2009. All rights reserved.
 * Copyright (C) 2011 Kris Jordan <krisjordan@gmail.com>
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/Object.hpp"
#include "prx/libSceNKWebKit/src/PageLoadState.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace NKWebKit {

class BackForwardListItem;
struct SessionHistory;
class FirstError;
class Page;

struct NumberedMessage {
    std::uint64_t number;
    std::function<void()> deliver;
};

struct WebProcess {
    using Answer = std::function<void(bool isFromWebPage)>;

    WebProcess() = default;
    WebProcess(const WebProcess&) = delete;
    WebProcess& operator=(const WebProcess&) = delete;
    ~WebProcess();

    bool launched = false;
    std::atomic<bool> running = false;
    std::int32_t identifier = 0;
    std::uint64_t objectIdentifier = 0;
    std::uint64_t lastItemIdentifier = 0;
    Retained<Object> context;
    std::vector<Page*> pages;
    std::size_t shutdownPreventingScopes = 0;
    bool hasCommittedLoad = false;
    bool hasCommittedLoadBesidesAbout = false;
    std::optional<std::string> site;
    Retained<Connection> connection;

    std::size_t synchronousMessages = 0;
    std::deque<NumberedMessage> waitingMessages;

    bool MustWait(std::uint64_t message) const;
    void DidAnswerSynchronousMessage();
    void Join(Page& page);
    void Leave(Page& page);
    bool IsReadable() const;
    std::optional<std::uint64_t> Ask(Answer& answer);
    void AnswerQuestion(std::uint64_t question);
    void AnswerOpenQuestions();
    void End();
    void MaybeShutDown() {
        if (pages.empty() && shutdownPreventingScopes == 0) End();
    }

private:
    mutable std::mutex questionsMutex;
    std::map<std::uint64_t, Answer> openQuestions;
    std::uint64_t lastQuestion = 0;
};

class LaunchSettings {
public:
    using Change = std::function<void(WebCoreAbi::Settings&)>;

    void SetStart(Change change) { start = std::move(change); }
    WebCoreAbi::Settings& Started();

private:
    Change start;
    std::shared_ptr<WebCoreAbi::Settings> settings;
};

struct DocumentLoad {
    Retained<Navigation> navigation;
    std::string url;
    std::optional<std::string> unreachableURL;
    std::string mimeType;
    DocumentSource source;
    DocumentSettings settings;
    std::shared_ptr<LaunchSettings> pageSettings;
    LoadedDocument content;
    bool usesNetwork = false;
    bool reloadsCurrentItem = false;
    Retained<BackForwardListItem> targetItem;
    bool isFirstPageOfProcess = false;
    bool isBlobOfShownDocument = false;

    bool IsAlternate() const { return unreachableURL && !unreachableURL->empty(); }
};

class PageLoader {
public:
    struct AskedDocument {
        std::shared_ptr<const DocumentLoad> load;
        std::shared_ptr<const DocumentLoad> provisionalLoad;
        DecodedDocument emptyDocument;
        bool hasUserStyle = false;
    };

    using DocumentAnswer = std::function<void(bool isFromWebPage, const AskedDocument& document)>;

    PageLoader(Page& page, std::shared_ptr<WebProcess> process);
    PageLoader(const PageLoader&) = delete;
    PageLoader& operator=(const PageLoader&) = delete;
    ~PageLoader();

    static PageLoader& Of(const void* pageRef, const char* function);
    static PageLoader& OfMutable(const void* pageRef, const char* function);

    void InitializeWebPage();
    void LoadData(const std::vector<std::uint8_t>& data, const std::string& mimeType, const std::optional<std::u16string>& encoding, std::string baseURL, const char* function);
    void LoadAlternateHTML(const std::vector<std::uint8_t>& data, const std::optional<std::u16string>& encoding, std::string baseURL, const std::optional<std::string>& unreachableURL, const char* function);
    void GoToItem(const Retained<BackForwardListItem>& item, const char* function);
    void StopLoading();
    void SetPageScaleFactor(double scale);
    void CallAfterNextPresentationUpdate(WKPagePostPresentationUpdateFunction callback, void* context);
    bool ShouldKeepCurrentBackForwardListItem(const BackForwardListItem& item) const;
    void LogBackNavigation(std::size_t delta);
    void DidChangeBackForwardList(const Retained<BackForwardListItem>& added, std::vector<Retained<Object>> removed);
    void RestoreBackForwardList(SessionHistory history);
    void FocusMainFrame();
    void Close();
    void Terminate();
    void RequireNoWebPage(const char* function) const;
    static void RequireTextDocument(const DocumentLoad& document, bool hasUserStyle, const char* function);
    void AskWebPage(WebProcess::Answer answer, bool endsWithCommit);
    void AskForDocument(const PageLoader* shown, DocumentAnswer answer, bool endsWithCommit);
    bool HasReadableWebPage() const;
    const DocumentLoad* ShownDocument() const { return link->document.get(); }
    bool HasUserStyle() const;
    void AskWebPageForText(std::function<void()> answerEmpty, const char* function);
    void RequireNoDocument(const char* function) const;
    void RequireNoRenderTree(const char* function) const;
    void RequireNoPages(const char* function) const;
    std::shared_ptr<WebProcess> EnsureRunningProcess(const char* function);
    std::vector<Page*> RelatedPages() const;
    std::int32_t ProcessIdentifier() const;
    Object& Context() const;
    bool HidesScales() const;

    void SetPreferences(Retained<Object> preferences);
    void PreferencesDidChange();
    void BackgroundExtendsBeyondPageDidChange();
    void UseFixedLayoutDidChange();
    void SetStateClient(const WKPageStateClientV0& client) { pageLoadState.SetClient(client); }
    void SetNavigationClient(const WKPageNavigationClientV3& client) { navigationClient = client; }
    void SetLoaderClient(const WKPageLoaderClientV6& client) { loaderClient = client; }
    void SetDiagnosticLoggingClient(const WKPageDiagnosticLoggingClientV1& client) { diagnosticLoggingClient = client; }
    void SetPolicyClient(const WKPagePolicyClientV2& client) { policyClient = client; }

private:
    using Load = std::shared_ptr<DocumentLoad>;
    using Message = std::function<void(PageLoader&)>;

    struct Link {
        explicit Link(Page* page) : page(page) {}

        Page* page;
        Load document;
        DecodedDocument emptyDocument;
        std::size_t messageHolds = 0;
        std::deque<NumberedMessage> heldMessages;
        std::size_t pendingDeliveries = 0;
        std::optional<std::pair<WKPagePostPresentationUpdateFunction, void*>> presentationCallback;
        std::weak_ptr<WebProcess> presentingProcess;
        std::uint64_t lastPresentationTimer = 0;
        bool presentationIsDue = false;
        std::atomic<std::size_t> waitingTasks = 0;
        std::uint64_t deliveredMessage = 0;

        void Show(Load load);
        static void Dispatch(std::shared_ptr<Link> link, std::function<void()> message);
        static void Release(const std::shared_ptr<Link>& link);
        static void DispatchDeliveries(const std::shared_ptr<Link>& link);
        static void DeliverToWebProcess(const std::shared_ptr<Link>& link, const std::weak_ptr<WebProcess>& receiver, const std::function<void()>& message);
        static void RunAfterEarlierMessagesOf(const std::shared_ptr<Link>& other, const std::shared_ptr<Link>& link, const std::weak_ptr<WebProcess>& receiver, std::function<void()> task);
        void Receive(std::function<void()> message);
        bool CanPresent(const std::weak_ptr<WebProcess>& asked) const;
        void ForgetDocuments();
        void DeliverHeldMessage();
        void Present();
        void EndPresentation();
    };

    class MessageHold {
    public:
        explicit MessageHold(std::vector<std::shared_ptr<Link>> links);
        MessageHold(const MessageHold&) = delete;
        MessageHold& operator=(const MessageHold&) = delete;
        ~MessageHold() noexcept(false);

    private:
        std::vector<std::shared_ptr<Link>> links;
    };

    struct Question {
        std::uint64_t identifier;
        WebProcess::Answer answer;
        bool endsWithCommit;
    };

    DocumentSettings documentSettings() const;
    void startSettings();
    void changeSettings(LaunchSettings::Change change);
    bool hasRunningProcess() const;
    std::weak_ptr<WebProcess> currentProcess() const;
    std::shared_ptr<WebProcess> replaceProcess(std::shared_ptr<WebProcess> next);
    bool isInProcessOf(const PageLoader& other) const;
    void dispatchInOrder(std::function<void()> message);
    void runInOrder(std::function<void()> task);
    void updateCanGoBackAndForward();
    std::function<void()> deliveryOf(Message message) const;
    void post(Message message);
    void dispatchToWebPage(std::function<void()> message);
    void postToWebPage(Message message);
    void postToWebPageByWayOfNetworkProcess(Message message);
    void answerQuestion(std::uint64_t question, bool isFromWebPage);
    void endQuestions();
    void endQuestionsWithCommit();
    Load loadOfData(const std::vector<std::uint8_t>& data, const std::string& mimeType, const std::optional<std::u16string>& encoding, const std::string& baseURL, const char* function) const;
    void readBeforeStart(DocumentLoad& load, const std::string& address, const char* function);
    Message startOf(const Load& load, const std::string& address, const char* function) const;
    void launchProcess(const char* function);
    void leaveProcess();
    void disconnectFrame();
    void resetStateAfterProcessExited();
    static void resetPagesAndDispatchTermination(std::span<const Retained<Page>> pages, const std::function<void()>& dispatch, FirstError& error);
    void dispatchProcessDidTerminate();
    bool swapsProcess(const DocumentLoad& load) const;
    void requireNoProcessSwap(const DocumentLoad& load) const;
    void setUpPolicyListener(const Load& load, FramePolicyListener& listener);
    void receivedPolicyDecision(const Load& load, const FramePolicyListener& listener);
    void askPolicyClient(const Load& load, const Retained<FramePolicyListener>& listener) const;
    void callNavigationClient(WKPageNavigationCallback WKPageNavigationClientV0::*callback, const Load& load);
    void callLoaderClient(WKPageFrameLoadCallback WKPageLoaderClientV0::*callback, const Retained<Frame>& frame);

    void didCreateMainFrame(bool isFocused, const std::u16string& defaultEncoding);
    void decidePolicyForNavigationAction(const Load& load);
    void didStartProgress();
    void didFinishProgress();
    void setNetworkRequestsInProgress(bool networkRequestsInProgress);
    void didStartProvisionalLoad(const Load& load);
    void didFailProvisionalLoad(const Load& load);
    void didCommitLoad(const Load& load);
    void didFinishDocumentLoad(const Load& load);
    void didReachLayoutMilestone();
    void didFinishLoad(const Load& load);
    void didDisplayInsecureContent();
    void endPresentation();
    void logDiagnosticMessage(std::u16string_view message, std::u16string_view description);
    void reportPageLoadResult(bool cancelled);
    void requireNoWebPageDiagnostics() const;
    void didNavigateWithNavigationData(const Load& load);
    void didUpdateHistoryTitle(const Load& load);
    void didReceiveTitle(const std::u16string& title);

    void webPageLoadData(const Load& load);
    void webPageGoToItem(const Load& load);
    void webPageLoadItem(const Load& load);
    void webPageMoveList(const Retained<BackForwardListItem>& item, Message next);
    void webPageIgnorePolicyLoad(Message next);
    void webPageStopLoading(Message next);
    void webPageCancelProvisionalLoad();
    void webPageReceivedPolicyDecision(const Load& load, bool use);
    void webPageLoadSubstituteData(const Load& load);
    void webPageSetPageScaleFactor(double scale);
    void webPageUpdateTitle(const Load& load);
    void webPageTellWaitingTitle();

    Page& page;
    PageLoadState pageLoadState;
    WKPageNavigationClientV3 navigationClient{};
    std::optional<WKPageLoaderClientV6> loaderClient;
    std::optional<WKPagePolicyClientV2> policyClient;
    WKPageDiagnosticLoggingClientV1 diagnosticLoggingClient{};
    std::optional<std::chrono::steady_clock::time_point> pageLoadStart;
    std::shared_ptr<WebProcess> process;
    bool isAttachedToProcess = false;
    std::atomic<bool> isWebPageClosed = false;
    bool lostDocument = false;
    bool lostPagedDocument = false;
    std::shared_ptr<Link> link;
    Retained<FramePolicyListener> activeListener;
    std::atomic<std::uint64_t> lastNavigationID = 0;
    mutable std::mutex questionsMutex;
    std::vector<Question> openQuestions;
    std::uint64_t lastQuestion = 0;
    bool isHandlingFailedLoad = false;
    bool isLoadingAlternateHTMLForFailedLoad = false;

    std::shared_ptr<LaunchSettings> settings;
    bool supportsAsyncScrolling = false;
    Load policyLoad;
    Load provisionalLoad;
    Load loadWithWaitingTitle;
    Retained<BackForwardListItem> currentItem;
    bool webPageReloads = false;
    float webPageScaleFactor = 1.0f;
};

}  // namespace NKWebKit

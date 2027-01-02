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
#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/LoadError.hpp"
#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"
#include "prx/libSceNKWebKit/src/Object.hpp"
#include "prx/libSceNKWebKit/src/PageFiles.hpp"
#include "prx/libSceNKWebKit/src/PageLoadState.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/UrlSchemes.hpp"
#include "prx/libSceNKWebKit/src/ViewPainting.hpp"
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
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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
    bool mayReadAnyFile = false;
    std::optional<std::string> site;
    std::set<std::string> readableDirectories;
    Retained<Connection> connection;
    UrlSchemes schemesAtLaunch;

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

class LoadProgress {
public:
    using Item = std::uint64_t;

    static constexpr Item kDocument = 0;

    void Expect(Item item, std::int64_t length);
    std::optional<double> Receive(Item item, std::size_t length);
    void Complete(Item item);
    void SetRequests(std::size_t count) { requests = static_cast<std::int64_t>(count); }
    void EndFirstLayout() { isFirstLayoutDone = true; }
    void ContinueFrom(const LoadProgress& previous, bool isFirstLayoutAhead);

private:
    struct Part {
        std::int64_t expected = 0;
        std::int64_t received = 0;
    };

    double value = 0.1;
    std::map<Item, Part> parts;
    std::int64_t total = 0;
    std::int64_t received = 0;
    std::int64_t requests = 0;
    bool isFirstLayoutDone = false;
    std::optional<std::chrono::steady_clock::time_point> lastNotice;
};

enum class LoadType : std::uint8_t { Standard, BackForward, Same, Reload, ReloadFromOrigin, ReloadExpiredOnly };

constexpr bool IsReload(LoadType type) {
    return type == LoadType::Reload || type == LoadType::ReloadFromOrigin || type == LoadType::ReloadExpiredOnly;
}

struct RequestFields {
    std::string firstPartyURL;
    std::vector<std::string> cacheHeaders;
    std::vector<std::string> keptHeaders;
    std::vector<std::string> reloadHeaders;
    bool asksForUpgrade = false;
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

enum class ExternalAddresses : std::uint8_t { NotAllowed, OnlyOtherSchemes, Allowed };

struct DocumentLoad {
    Retained<Navigation> navigation;
    ExternalAddresses externalAddresses{};
    std::string url;
    std::string requestURL;
    std::optional<std::string> unreachableURL;
    std::string mimeType;
    DocumentSource source;
    DocumentSettings settings;
    std::shared_ptr<LaunchSettings> pageSettings;
    std::unique_ptr<DocumentReader> content;
    bool usesNetwork = false;
    bool readsAddress = false;
    bool readsFile = false;
    LoadType type = LoadType::Standard;
    Retained<BackForwardListItem> targetItem;
    Retained<BackForwardListItem> reloadedItem;
    std::string failedURL;
    bool isFirstPageOfProcess = false;
    bool isBlobOfShownDocument = false;
    std::string originalURL;
    std::string originalFirstPartyURL;
    bool isErrorPage = false;
    HttpResponse response;
    LoadProgress progress;
    std::unique_ptr<PageFiles> files;
    std::unique_ptr<NetworkTransfer> transfer;
    int redirects = 0;
    bool isRedirecting = false;
    bool hasSignIn = false;
    RequestFields fields;
    std::string userAgent;
    DocumentTitle title;
    DocumentTitle toldTitle;
    bool isTitleWaiting = false;
    bool hasOpenQuestion = false;
    bool hasLostData = false;
    bool isStillParsing = false;

    const std::string& CurrentURL() const { return readsAddress ? requestURL : url; }
    bool IsAlternate() const { return unreachableURL && !unreachableURL->empty(); }
    bool AddsItem() const { return type == LoadType::Standard && (readsAddress || IsAlternate()); }
    bool SavesScaleOfItem() const { return type == LoadType::Reload || type == LoadType::ReloadFromOrigin; }
};

class PageLoader {
public:
    struct AskedDocument {
        std::shared_ptr<const DocumentLoad> load;
        std::shared_ptr<const DocumentLoad> provisionalLoad;
        DocumentEncoding emptyEncoding;
        bool hasUserStyle = false;
        bool hasLostData = false;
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
    void LoadURL(const std::string& address, ExternalAddresses externalAddresses, const char* function);
    void LoadFile(const std::string& address, const std::optional<std::string>& resourceDirectory, const char* function);
    void GoToItem(const Retained<BackForwardListItem>& item, const char* function);
    void Reload(LoadType type, const char* function);
    void StopLoading();
    void SetPageScaleFactor(double scale);
    void CallAfterNextPresentationUpdate(WKPagePostPresentationUpdateFunction callback, void* context);
    bool ShouldKeepCurrentBackForwardListItem(const BackForwardListItem& item) const;
    void LogBackNavigation(std::size_t delta);
    void DidChangeBackForwardList(const Retained<BackForwardListItem>& added, std::vector<Retained<Object>> removed);
    void RestoreBackForwardList(SessionHistory history);
    void FocusMainFrame();
    void ViewSizeDidChange();
    void ViewVisibilityDidChange();
    void DeviceScaleFactorDidChange();
    void DrawingSettingsDidChange();
    DrawingArea::Picture PictureToPaint() const { return finishedPicture.Get(); }
    bool HasFixedLayoutWithoutSize() const;
    void ViewClientWillChange(const WKViewClientV0& client, const char* function) const;
    void Close();
    void Terminate();
    void RequireNoWebPage(const char* function) const;
    static void RequireTextDocument(const DocumentLoad& document, bool hasUserStyle, const char* function);
    void AskWebPage(WebProcess::Answer answer, bool endsWithCommit);
    void AskForDocument(const PageLoader* shown, DocumentAnswer answer, bool endsWithCommit);
    bool HasReadableWebPage() const;
    const DocumentLoad* ShownDocument() const { return link->document.get(); }
    bool HasUserStyle() const;
    void AskForLoadedDomains(std::function<void(const std::vector<std::string>&)> answer, const char* function);
    void ClearLoadedDomains();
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
    using File = PageFiles::File;
    using Message = std::function<void(PageLoader&)>;

    struct Link {
        explicit Link(Page* page) : page(page) {}

        Page* page;
        Load document;
        DocumentEncoding emptyEncoding;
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

    enum class LoadResult : std::uint8_t { Succeeded, Failed, Cancelled };

    struct PolicyQuestion {
        Load load;
        std::string address;
        std::uint64_t navigationID;
        Retained<BackForwardListItem> item;
        bool isBlobOfShownDocument;
        bool needsUserAgent;
    };

    struct Question {
        std::uint64_t identifier;
        WebProcess::Answer answer;
        bool endsWithCommit;
    };

    UrlSchemes schemesOfProcess() const;
    DocumentSettings documentSettings() const;
    bool usesCanvas() const;
    void requireNoCanvas(const WKViewClientV0& client, const char* function) const;
    void startDrawing();
    void stopDrawing();
    const char* undrawnSetting() const;
    ViewPicture webPageDescribe(ViewSize size, float deviceScale) const;
    void webPageMayHaveChanged();
    void webPageSetFrozen(bool isFrozen);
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
    static Message stepOf(const Load& load, Message step);
    void post(Message message);
    void dispatchToWebPage(std::function<void()> message);
    void postToWebPage(Message message);
    void postToWebPageByWayOfNetworkProcess(Message message);
    void askNetworkProcess(Message message);
    void answerQuestion(std::uint64_t question, bool isFromWebPage);
    void endQuestions();
    void endQuestionsWithCommit();
    Load loadOfData(const std::vector<std::uint8_t>& data, const std::string& mimeType, const std::optional<std::u16string>& encoding, const std::string& baseURL, const char* function) const;
    void setPendingReload(std::uint64_t navigationID, const std::string& address);
    void postLoadOfItem(const Load& load);
    void launchProcess(const char* function);
    void leaveProcess();
    void disconnectFrame();
    void resetStateAfterProcessExited();
    static void resetPagesAndDispatchTermination(std::span<const Retained<Page>> pages, const std::function<void()>& dispatch, FirstError& error);
    void dispatchProcessDidTerminate();
    bool swapsProcess(const PolicyQuestion& question) const;
    void requireNoProcessSwap(const PolicyQuestion& question) const;
    void assumeReadAccess(const std::string& address);
    void assumeReadAccessForFile(const std::string& address, const std::optional<std::string>& resourceDirectory);
    std::string currentURL() const;
    std::optional<std::string> currentResourceDirectory() const;
    bool mayLoad(const std::string& address) const;
    void setUpPolicyListener(FramePolicyListener& listener, std::function<void(PageLoader&, const FramePolicyListener&)> receive);
    void receivedPolicyDecision(const PolicyQuestion& question, const FramePolicyListener& listener);
    void receivedResponsePolicyDecision(const PolicyQuestion& question, const FramePolicyListener& listener);
    void askPolicyClient(const Load& load, const Retained<FramePolicyListener>& listener) const;
    void callNavigationClient(WKPageNavigationCallback WKPageNavigationClientV0::*callback, const Load& load);
    void callLoaderClient(WKPageFrameLoadCallback WKPageLoaderClientV0::*callback, const Retained<Frame>& frame);

    void didCreateMainFrame(bool isFocused, const std::u16string& defaultEncoding);
    void decidePolicyForNavigationAction(const Load& load);
    void decidePolicyForResponse(const Load& load);
    void didStartProgress();
    void didChangeProgress(double value);
    void didFinishProgress();
    void setNetworkRequestsInProgress(bool networkRequestsInProgress);
    void didStartProvisionalLoad(const Load& load);
    void didChangeProvisionalURL(const std::string& address);
    void didReceiveServerRedirect(const Load& load, const std::string& address);
    void didFailProvisionalLoad(const Load& load, const LoadError& reason);
    void didCommitLoad(const Load& load);
    void didFinishDocumentLoad(const Load& load);
    void didReachLayoutMilestone();
    void didFinishLoad(const Load& load);
    void didDisplayInsecureContent();
    void didFailLoad(const Load& load, const LoadError& reason);
    void endPresentation();
    void logDiagnosticMessage(std::u16string_view message, std::u16string_view description);
    void reportPageLoadResult(LoadResult result);
    void requireNoWebPageDiagnostics() const;
    void didNavigateWithNavigationData(const Load& load);
    void didPerformServerRedirect(const Load& load);
    void didUpdateHistoryTitle(const Load& load, const std::u16string& title);
    void didReceiveTitle(const std::u16string& title);

    void webPageLoad(const Load& load);
    void webPageReload(const Retained<Navigation>& navigation, const Retained<BackForwardListItem>& item, LoadType type);
    void webPageGoToItem(const Load& load);
    void webPageLoadItem(const Load& load);
    void webPageAskPolicy(const Load& load);
    void webPageRequireNoFragmentOfShownPage(const DocumentLoad& load) const;
    void webPageMoveList(const Retained<BackForwardListItem>& item, Message next);
    void webPageIgnorePolicyLoad(Message next);
    void webPageStopLoading(Message next);
    void webPageCancelProvisionalLoad();
    void webPageCancelArrivingLoad();
    void webPageEndProvisionalLoad(const LoadError& reason, bool isNetworkFailure = false);
    void webPageLoadErrorPage(const DocumentLoad& failed, const LoadError& reason);
    void webPageReceivedPolicyDecision(const Load& load, bool use);
    void webPageReceiveRedirect(const Load& load, const std::string& address);
    void webPageReceivedRedirectPolicyDecision(const Load& load, bool use);
    void webPageReceiveResponse(const Load& load);
    void webPageReceivedResponsePolicyDecision(const Load& load, bool use);
    void webPageReceiveFile(const Load& load, const std::optional<LoadError>& error);
    void webPageReceiveData(const Load& load, const std::vector<std::uint8_t>& bytes);
    void webPageReadArrivingDocument(const Load& load, bool isComplete);
    void webPageFinishTransfer(const Load& load, const std::optional<LoadError>& error);
    void webPageShowDocument(const Load& load);
    std::pair<DocumentFindings, DocumentFindings> webPageCommitDocument(const Load& load, bool isComplete);
    void webPageSavePolicyOfItem();
    void webPageSaveScaleOfItem();
    void webPageCommitArrivingDocument(const Load& load);
    void webPageFinishDocument(const Load& load);
    void webPageShowFirstLayout(const Load& load);
    void webPageFinishLoad(const Load& load);
    void webPageCheckFiles(const Load& load);
    void webPageReadLinkHeader(DocumentLoad& load, Dom::Document& document);
    void webPageFindFiles(const Load& load);
    void webPageRequestFile(const Load& load, DocumentFile request, SheetUse use);
    void webPageUseFile(const Load& load, const File& file, SheetUse use);
    bool webPageMayRequestFile(const Load& load, const DocumentFile& request, const WtfAbi::URL& url, bool isRedirected);
    void webPageClearDomains();
    void webPageAddDomain(const Load& load, const WtfAbi::URL& url);
    void webPageStartFile(const Load& load, const File& file);
    void webPageQueueFile(const Load& load, const File& file);
    void webPageReceiveFileResponse(const Load& load, const File& file, HttpResponse response);
    void webPageRedirectFile(const Load& load, const File& file, const HttpResponse& response);
    void webPageReceiveFileData(const Load& load, const File& file, const std::vector<std::uint8_t>& bytes);
    void webPageReceiveMultipartData(const Load& load, const File& file, const std::vector<std::uint8_t>& bytes);
    void webPageTellFileData(const Load& load, const File& file);
    void webPageEndFile(const Load& load, const File& file, bool hasFailed);
    void webPageReadSheet(const Load& load, const PageFile& file, SheetUse use);
    void webPageReadSheetText(const Load& load, const std::u16string& text, const WtfAbi::URL& base, const std::u16string& charset, const SheetUse& use);
    void webPageStopBrokenDocument();
    void webPageCancelFiles(const Load& load);
    void webPageLeaveOpenLoad(const Load& load, DocumentLoad& next);
    void webPageTellNetworkRequests();
    void webPageTellWhatParsingFinds(const Load& load, const DocumentFindings& found);
    void webPageChangeTitle(const Load& load, const DocumentTitle& title);
    void webPageSetPageScaleFactor(double scale);
    void webPageRestorePageScaleFactor(const DocumentLoad& load);
    void webPageUpdateTitle(const Load& load);
    void webPageTellWaitingTitle(const Load& load);

    void networkStartTransfer(const Load& load);
    void networkReceiveResponse(const Load& load, HttpResponse response);
    void networkFinishTransfer(const Load& load, std::optional<LoadError> error);
    void networkStartFile(const Load& load, const File& file);
    void networkReceiveFileResponse(const Load& load, const File& file, HttpResponse response);
    void networkRequireNoChallenge(const std::string& subject) const;
    static std::chrono::seconds networkTimeout();
    std::function<std::string(const std::string& address)> userAgentOfPage() const;

    Page& page;
    PageLoadState pageLoadState;
    WKPageNavigationClientV3 navigationClient{};
    std::optional<WKPageLoaderClientV6> loaderClient;
    std::optional<WKPagePolicyClientV2> policyClient;
    WKPageDiagnosticLoggingClientV1 diagnosticLoggingClient{};
    std::optional<std::chrono::steady_clock::time_point> pageLoadStart;
    std::shared_ptr<WebProcess> process;
    std::set<std::string> visitedDirectories;
    bool mayReadAnyFile = false;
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
    std::string failingURL;
    bool isLoadingAlternateHTMLForFailedLoad = false;
    std::weak_ptr<DocumentLoad> alternateLoadForFailedLoad;

    std::shared_ptr<LaunchSettings> settings;
    std::shared_ptr<DrawingArea> drawingArea;
    FinishedPicture finishedPicture;
    bool supportsAsyncScrolling = false;
    Load policyLoad;
    Load provisionalLoad;
    Load arrivingLoad;
    Retained<BackForwardListItem> currentItem;
    Retained<BackForwardListItem> provisionalItem;
    LoadType askedLoadType = LoadType::Standard;
    LoadType webPageLoadType = LoadType::Standard;
    float webPageScaleFactor = 1.0f;
};

}  // namespace NKWebKit

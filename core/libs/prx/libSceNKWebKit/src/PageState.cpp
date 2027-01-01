#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <utility>

namespace {

std::optional<std::u16string> NullableString(const void* stringRef, const char* function) {
    const auto* text = NKWebKit::CastOrNull<NKWebKit::String>(stringRef, function);
    if (!text || text->null) return std::nullopt;
    return text->characters;
}

bool HasInspectorTarget(const NKWebKit::Page& page, const char* function) {
    if (!page.isClosed) return true;
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) GuestFault_nid_no_patch(function);
    return false;
}

}

extern "C" {

bool APS5_VABI WKPageIsClosed(const void* pageRef) {
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->isClosed;
}

const void* APS5_VABI WKPageCopyTitle(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return NKWebKit::ToCopiedStringRef(page->title);
}

const void* APS5_VABI WKPageCopyActiveURL(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return page->activeURL ? NKWebKit::ToRef(page->activeURL) : nullptr;
}

const void* APS5_VABI WKPageCopyProvisionalURL(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return page->provisionalURL ? NKWebKit::ToRef(page->provisionalURL) : nullptr;
}

const void* APS5_VABI WKPageCopyCommittedURL(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return page->committedURL ? NKWebKit::ToRef(page->committedURL) : nullptr;
}

double APS5_VABI WKPageGetEstimatedProgress(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return page->estimatedProgress;
}

const void* APS5_VABI WKPageCopyApplicationNameForUserAgent(const void* pageRef) {
    return NKWebKit::ToCopiedStringRef(NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->applicationNameForUserAgent);
}

void APS5_VABI WKPageSetApplicationNameForUserAgent(const void* pageRef, const void* applicationNameRef) {
    auto* page = NKWebKit::MutablePage(pageRef, __func__);
    page->applicationNameForUserAgent = NullableString(applicationNameRef, __func__);
}

const void* APS5_VABI WKPageCopyCustomUserAgent(const void* pageRef) {
    return NKWebKit::ToCopiedStringRef(NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->customUserAgent);
}

void APS5_VABI WKPageSetCustomUserAgent(const void* pageRef, const void* userAgentRef) {
    auto* page = NKWebKit::MutablePage(pageRef, __func__);
    page->customUserAgent = NullableString(userAgentRef, __func__);
}

const void* APS5_VABI WKPageCopyCustomTextEncodingName(const void* pageRef) {
    return NKWebKit::ToCopiedStringRef(NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->customTextEncodingName);
}

void APS5_VABI WKPageSetCustomTextEncodingName(const void* pageRef, const void* encodingNameRef) {
    auto* page = NKWebKit::MutablePage(pageRef, __func__);
    auto encodingName = NullableString(encodingNameRef, __func__);
    if (page->loader && page->customTextEncodingName != encodingName) page->loader->RequireNoWebPage(__func__);
    page->customTextEncodingName = std::move(encodingName);
}

void APS5_VABI WKPageSetBackgroundExtendsBeyondPage(const void* pageRef, bool backgroundExtendsBeyondPage) {
    auto* page = NKWebKit::MutablePage(pageRef, __func__);
    if (page->backgroundExtendsBeyondPage == backgroundExtendsBeyondPage) return;
    page->backgroundExtendsBeyondPage = backgroundExtendsBeyondPage;
    if (page->loader) page->loader->BackgroundExtendsBeyondPageDidChange();
}

bool APS5_VABI WKPageBackgroundExtendsBeyondPage(const void* pageRef) {
    return NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__)->backgroundExtendsBeyondPage;
}

bool APS5_VABI WKPageGetAllowsRemoteInspection(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return HasInspectorTarget(*page, __func__) && page->allowsRemoteInspection;
}

void APS5_VABI WKPageSetAllowsRemoteInspection(const void* pageRef, bool allowsRemoteInspection) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    if (HasInspectorTarget(*page, __func__)) page->allowsRemoteInspection = allowsRemoteInspection;
}

const void* APS5_VABI WKPageCopyPendingAPIRequestURL(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const std::lock_guard lock(page->loadStateMutex);
    return page->pendingAPIRequestURL ? NKWebKit::ToRef(page->pendingAPIRequestURL) : nullptr;
}

const void* APS5_VABI WKPageCopyPageConfiguration(const void* pageRef) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    return page->configuration ? NKWebKit::ToRef(page->configuration->Duplicate()) : nullptr;
}

}

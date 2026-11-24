#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

bool ShouldIncludeSessionState(const NKWebKit::Page* page, const void* pageRef, void* userContext, bool (APS5_VABI *filter)(const void*, const void*, const void*, void*)) {
    if (!filter) {
        return true;
    }
    if (page->currentBackForwardListItem && page->currentBackForwardListItem->Type() == NKWebKit::ObjectType::BackForwardListItem) {
        if (!filter(pageRef, WKPageGetSessionBackForwardListItemValueType(), page->currentBackForwardListItem.Get(), userContext)) {
            return false;
        }
        const auto* item = static_cast<const NKWebKit::BackForwardListItem*>(page->currentBackForwardListItem.Get());
        if (const auto& urlStr = item->originalURL ? item->originalURL : item->url) {
            auto urlObj = NKWebKit::Make<NKWebKit::URL>(*urlStr);
            if (!filter(pageRef, WKPageGetSessionHistoryURLValueType(), urlObj.Get(), userContext)) {
                return false;
            }
        }
        return true;
    }
    if (const auto& urlRef = page->activeURL ? page->activeURL : page->committedURL) {
        return filter(pageRef, WKPageGetSessionHistoryURLValueType(), urlRef.Get(), userContext);
    }
    if (!page->sessionStateData.empty()) {
        return filter(pageRef, WKPageGetSessionBackForwardListItemValueType(), nullptr, userContext);
    }
    return true;
}

void RestoreSessionState(const void* pageRef, const void* sessionStateRef, bool withNavigation, const char* function) {
    auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, function);
    const auto* object = NKWebKit::ToObject(sessionStateRef, function);
    if (object->Type() != NKWebKit::ObjectType::SessionState && object->Type() != NKWebKit::ObjectType::Data) {
        throw std::invalid_argument(std::string(function) + ": invalid session state object type");
    }
    if (page->isClosed) {
        return;
    }
    page->sessionStateData = object->Type() == NKWebKit::ObjectType::SessionState
        ? static_cast<const NKWebKit::SessionState*>(object)->data
        : static_cast<const NKWebKit::Data*>(object)->bytes;
    page->sessionStateRestored = true;
    page->sessionStateRestoredWithNavigation = withNavigation;
}

}

extern "C" {

const void* APS5_VABI WKPageCopySessionState(const void* pageRef, void* context, bool (APS5_VABI *filter)(const void*, const void*, const void*, void*)) {
    const auto* page = NKWebKit::Cast<NKWebKit::Page>(pageRef, __func__);
    const bool shouldReturnData = (reinterpret_cast<std::uintptr_t>(context) & 1) == 0;
    void* userContext = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(context) & ~std::uintptr_t{1});
    std::vector<std::uint8_t> copiedData = ShouldIncludeSessionState(page, pageRef, userContext, filter)
        ? page->sessionStateData
        : std::vector<std::uint8_t>{};
    if (shouldReturnData) {
        return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Data>(std::move(copiedData)));
    }
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::SessionState>(std::move(copiedData)));
}

void APS5_VABI WKPageRestoreFromSessionState(const void* pageRef, const void* sessionStateRef) {
    RestoreSessionState(pageRef, sessionStateRef, true, __func__);
}

void APS5_VABI WKPageRestoreFromSessionStateWithoutNavigation(const void* pageRef, const void* sessionStateRef) {
    RestoreSessionState(pageRef, sessionStateRef, false, __func__);
}

}

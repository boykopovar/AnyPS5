#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "WKPage session state check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

struct FilterState {
    bool allow = true;
    int calls = 0;
    const void* lastValueType = nullptr;
    const void* lastValue = nullptr;
};

bool APS5_VABI TestFilter(const void*, const void* valueType, const void* value, void* context) {
    auto* state = static_cast<FilterState*>(context);
    state->calls++;
    state->lastValueType = valueType;
    state->lastValue = value;
    return state->allow;
}

bool APS5_VABI RejectBlockedHostFilter(const void*, const void* valueType, const void* value, void* context) {
    auto* state = static_cast<FilterState*>(context);
    state->calls++;
    state->lastValueType = valueType;
    state->lastValue = value;
    if (valueType == WKPageGetSessionHistoryURLValueType() && value != nullptr) {
        const auto* url = static_cast<const NKWebKit::URL*>(NKWebKit::ToObject(value, "filter"));
        return url->text != "https://blocked.example/";
    }
    return true;
}

}

int main() {
    auto page = NKWebKit::Make<NKWebKit::Page>();
    const void* pageRef = page.Get();
    auto frame = NKWebKit::Make<NKWebKit::Frame>();

    Require(!page->sessionStateRestored);
    Require(!page->sessionStateRestoredWithNavigation);
    Require(page->sessionStateData.empty());

    {
        const void* copied = WKPageCopySessionState(pageRef, nullptr, nullptr);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKDataGetTypeID());
        const auto* copiedData = static_cast<const NKWebKit::Data*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedData->bytes.empty());
        WKRelease(copied);
    }

    {
        int callerContext = 42;
        const void* copied = WKPageCopySessionState(pageRef, &callerContext, nullptr);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKDataGetTypeID());
        const auto* copiedData = static_cast<const NKWebKit::Data*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedData->bytes.empty());
        WKRelease(copied);
    }

    {
        FilterState filterState{true, 0, nullptr, nullptr};
        void* taggedContext = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(&filterState) | 1);
        const void* copied = WKPageCopySessionState(pageRef, taggedContext, TestFilter);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKSessionStateGetTypeID());
        Require(filterState.calls == 0);
        WKRelease(copied);
    }

    {
        std::vector<std::uint8_t> payload = {10, 20, 30, 40};
        auto state = NKWebKit::Make<NKWebKit::SessionState>(payload);
        WKPageRestoreFromSessionState(pageRef, state.Get());
        Require(page->sessionStateRestored);
        Require(page->sessionStateRestoredWithNavigation);
        Require(page->sessionStateData == payload);
    }

    {
        std::vector<std::uint8_t> dataPayload = {50, 60, 70};
        auto dataObj = NKWebKit::Make<NKWebKit::Data>(dataPayload);
        WKPageRestoreFromSessionState(pageRef, dataObj.Get());
        Require(page->sessionStateRestored);
        Require(page->sessionStateRestoredWithNavigation);
        Require(page->sessionStateData == dataPayload);
    }

    std::vector<std::uint8_t> noNavPayload = {80, 90};
    {
        auto state = NKWebKit::Make<NKWebKit::SessionState>(noNavPayload);
        WKPageRestoreFromSessionStateWithoutNavigation(pageRef, state.Get());
        Require(page->sessionStateRestored);
        Require(!page->sessionStateRestoredWithNavigation);
        Require(page->sessionStateData == noNavPayload);
    }

    {
        FilterState allowState{true, 0, nullptr, nullptr};
        void* taggedContext = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(&allowState) | 1);
        const void* copied = WKPageCopySessionState(pageRef, taggedContext, TestFilter);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKSessionStateGetTypeID());
        Require(allowState.calls == 1);
        Require(allowState.lastValueType == WKPageGetSessionBackForwardListItemValueType());
        const auto* copiedState = static_cast<const NKWebKit::SessionState*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedState->data == noNavPayload);
        WKRelease(copied);
    }

    {
        FilterState denyState{false, 0, nullptr, nullptr};
        const void* copied = WKPageCopySessionState(pageRef, &denyState, TestFilter);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKDataGetTypeID());
        Require(denyState.calls == 1);
        const auto* copiedData = static_cast<const NKWebKit::Data*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedData->bytes.empty());
        WKRelease(copied);
    }

    {
        auto item = NKWebKit::Make<NKWebKit::BackForwardListItem>(
            std::string("https://blocked.example/"),
            NKWebKit::String::FromUtf8("Blocked"),
            std::string("https://blocked.example/")
        );
        page->currentBackForwardListItem = NKWebKit::Retained<NKWebKit::Object>::Share(item.Get());

        FilterState rejectUrlState{true, 0, nullptr, nullptr};
        void* taggedContext = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(&rejectUrlState) | 1);
        const void* copied = WKPageCopySessionState(pageRef, taggedContext, RejectBlockedHostFilter);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKSessionStateGetTypeID());
        Require(rejectUrlState.calls == 2);
        Require(rejectUrlState.lastValueType == WKPageGetSessionHistoryURLValueType());
        const auto* copiedState = static_cast<const NKWebKit::SessionState*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedState->data.empty());
        WKRelease(copied);
        page->currentBackForwardListItem = nullptr;
    }

    {
        const void* copied = WKPageCopySessionState(pageRef, reinterpret_cast<void*>(1), nullptr);
        Require(copied != nullptr);
        Require(WKGetTypeID(copied) == WKSessionStateGetTypeID());
        const auto* copiedState = static_cast<const NKWebKit::SessionState*>(NKWebKit::ToObject(copied, "test"));
        Require(copiedState->data == noNavPayload);
        WKRelease(copied);
    }

    page->isClosed = true;
    page->sessionStateRestored = false;
    page->sessionStateRestoredWithNavigation = false;
    page->sessionStateData.clear();

    {
        std::vector<std::uint8_t> closedPayload = {1, 2, 3};
        auto state = NKWebKit::Make<NKWebKit::SessionState>(closedPayload);
        WKPageRestoreFromSessionState(pageRef, state.Get());
        Require(!page->sessionStateRestored);
        Require(!page->sessionStateRestoredWithNavigation);
        Require(page->sessionStateData.empty());

        WKPageRestoreFromSessionStateWithoutNavigation(pageRef, state.Get());
        Require(!page->sessionStateRestored);
        Require(!page->sessionStateRestoredWithNavigation);
        Require(page->sessionStateData.empty());
    }

    page->isClosed = false;

    RequireInvalidArgument([] { WKPageCopySessionState(nullptr, nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageCopySessionState(frame.Get(), nullptr, nullptr); });

    RequireInvalidArgument([] { WKPageRestoreFromSessionState(nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionState(pageRef, nullptr); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionState(frame.Get(), frame.Get()); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionState(pageRef, frame.Get()); });

    RequireInvalidArgument([] { WKPageRestoreFromSessionStateWithoutNavigation(nullptr, nullptr); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionStateWithoutNavigation(pageRef, nullptr); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionStateWithoutNavigation(frame.Get(), frame.Get()); });
    RequireInvalidArgument([&] { WKPageRestoreFromSessionStateWithoutNavigation(pageRef, frame.Get()); });

    return 0;
}

#pragma once

#include "prx/libSceNKWebKit/src/SessionState.hpp"
#include "prx/libSceNKWebKit/tests/PageLoadServer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace PageLoadServer {

using NKWebKit::SessionHistory;
using NKWebKit::SessionItem;

inline SessionHistory SavedListOf(const Scene& scene) {
    const Owned saved(WKPageCopySessionState(scene.page, nullptr, nullptr));
    auto history = NKWebKit::ReadSessionState(*static_cast<const NKWebKit::Data*>(saved.Get()));
    Require(history.has_value());
    return *std::move(history);
}

inline std::string TextOf(const NKWebKit::SessionText& text) {
    const auto characters = NKWebKit::CharactersOf(text);
    return std::string(characters.begin(), characters.end());
}

struct RestoredScene : NetworkScene {
    RestoredScene() = default;
    explicit RestoredScene(const void* state) { Restore(state); }

    void Restore(const void* state) { WKPageRestoreFromSessionStateWithoutNavigation(page, state); }

    void EndProcess() {
        WKPageTerminate(page);
        RunUntilIdle();
        Take();
    }

    std::string Go(int offset) {
        WKPageGoToBackForwardListItem(page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(page), offset));
        return Wait();
    }

    void Expect(const char* title, double scale) const {
        RequireText(TitleOf(*this), title);
        Require(WKPageGetScaleFactor(page) == scale);
    }
};

inline NKWebKit::SessionText SavedText(const std::string& text) { return NKWebKit::ToSessionText({text.begin(), text.end()}); }

inline SessionHistory ShortListOf(const std::string& address, SessionItem entry, std::size_t current) {
    SessionHistory history{{std::move(entry), {}}, current};
    for (std::int64_t i = 0; i < 2; ++i) {
        auto& item = history.items[i];
        item.processIdentifier = 1;
        item.itemIdentifier = i + 1;
        item.externalURLsPolicy = 1;
        auto& frame = item.mainFrame;
        frame.url = frame.originalURL = SavedText(i ? server->root + "b.html" : address);
        frame.itemSequenceNumber = 2 * i + 1;
        frame.documentSequenceNumber = 2 * i + 2;
        frame.pageScaleFactor = 1.5f;
    }
    return history;
}

struct ShortListScene : RestoredScene {
    ShortListScene(const std::string& address, SessionItem entry = {}) {
        Restore(NKWebKit::EncodeSessionState(ShortListOf(address, std::move(entry), 1)).Get());
        Reload();
    }

    void ExpectNumbersOfFirst(bool areKept) const {
        const auto history = SavedListOf(*this);
        Require((history.items[0].mainFrame.itemSequenceNumber == 1) == areKept && (history.items[0].mainFrame.documentSequenceNumber == 2) == areKept);
        Require(history.items[1].mainFrame.itemSequenceNumber == 3 && history.items[1].mainFrame.documentSequenceNumber == 4);
    }
};

}  // namespace PageLoadServer

#pragma once

#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace NKWebKit {

class Page;
struct WebProcess;

class BackForwardListItem final : public ObjectOf<ObjectType::BackForwardListItem> {
public:
    BackForwardListItem() = default;
    explicit BackForwardListItem(SessionItem state) : state(std::move(state)) {}
    BackForwardListItem(const std::optional<std::string>& url, const Retained<String>& title, const std::optional<std::string>& originalURL);

    std::optional<std::string> Address() const;
    std::optional<std::string> OriginalAddress() const;

    SessionItem state;
    std::weak_ptr<WebProcess> processWithCachedPage;
};

class BackForwardList final : public ObjectOf<ObjectType::BackForwardList> {
public:
    BackForwardList() = default;
    BackForwardList(std::vector<Retained<BackForwardListItem>> entries, std::optional<std::size_t> currentIndex)
        : entries(std::move(entries)), currentIndex(currentIndex) {}

    std::size_t BackCount() const;
    std::size_t ForwardCount() const;
    Retained<BackForwardListItem> ItemFromCurrent(int offset) const;
    bool Contains(const BackForwardListItem& item) const;
    void AddItem(Retained<BackForwardListItem> item);
    void GoToItem(const Retained<BackForwardListItem>& item);
    void Clear();
    void Restore(std::vector<SessionItem> items, std::size_t index);
    void Detach();

    std::vector<Retained<BackForwardListItem>> entries;
    std::optional<std::size_t> currentIndex;
    bool attached = true;
    Page* page = nullptr;
};

}  // namespace NKWebKit

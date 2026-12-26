#pragma once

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
    BackForwardListItem(std::optional<std::string> url, Retained<String> title, std::optional<std::string> originalURL)
        : title(std::move(title)), url(std::move(url)), originalURL(std::move(originalURL)) {}

    Retained<String> title;
    std::optional<std::string> url;
    std::optional<std::string> originalURL;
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
    void Detach();

    std::vector<Retained<BackForwardListItem>> entries;
    std::optional<std::size_t> currentIndex;
    bool attached = true;
    Page* page = nullptr;
};

}  // namespace NKWebKit

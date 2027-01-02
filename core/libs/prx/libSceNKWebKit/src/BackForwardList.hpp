#pragma once

#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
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
    explicit BackForwardListItem(SessionItem state);
    BackForwardListItem(const std::optional<std::string>& url, const Retained<String>& title, const std::optional<std::string>& originalURL);

    static bool AnyOf(const std::function<bool(const std::string& url)>& isWanted);

    std::optional<std::string> Address() const;
    std::optional<std::string> OriginalAddress() const;
    void SendPolicy();

    SessionItem state;
    std::optional<std::uint8_t> unsentPolicy;
    std::weak_ptr<WebProcess> lastProcess;
    std::weak_ptr<WebProcess> processWithCachedPage;
    std::optional<std::string> resourceDirectory;
    std::optional<float> pageScaleFactor;

private:
    class Registration {
    public:
        explicit Registration(const BackForwardListItem& item);
        Registration(const Registration&) = delete;
        Registration& operator=(const Registration&) = delete;
        ~Registration();

    private:
        const BackForwardListItem& item;
    };

    const Registration registration{*this};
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebBackForwardList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/SessionState.hpp"
#include "prx/libSceNKWebKit/src/WtfObjectIdentifier.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <iterator>
#include <mutex>

namespace NKWebKit {

namespace {

constexpr std::size_t kCapacity = 100;

struct Items {
    std::mutex mutex;
    std::vector<const BackForwardListItem*> all;
};

Items& AllItems() {
    static auto& items = *new Items;
    return items;
}

std::optional<std::string> AddressOfText(const SessionText& text) {
    if (std::holds_alternative<std::monostate>(text)) return std::nullopt;
    return EncodeUtf8(CharactersOf(text));
}

SessionItem StateOf(const std::optional<std::string>& url, const Retained<String>& title, const std::optional<std::string>& originalURL) {
    SessionItem state;
    if (url) state.mainFrame.url = SessionTextOfAddress(*url);
    if (originalURL) state.mainFrame.originalURL = SessionTextOfAddress(*originalURL);
    if (title && !title->null) state.title = ToSessionText(title->characters);
    return state;
}

const Retained<BackForwardListItem>& EntryAt(const std::vector<Retained<BackForwardListItem>>& entries, std::size_t index) {
    if (index >= entries.size()) GuestFault_nid_no_patch("NKWebKit back-forward list: no item at the index");
    return entries[index];
}

}  // namespace

BackForwardListItem::Registration::Registration(const BackForwardListItem& item) : item(item) {
    auto& items = AllItems();
    const std::lock_guard lock(items.mutex);
    items.all.push_back(&item);
}

BackForwardListItem::Registration::~Registration() {
    auto& items = AllItems();
    const std::lock_guard lock(items.mutex);
    std::erase(items.all, &item);
}

bool BackForwardListItem::AnyOf(const std::function<bool(const std::string& url)>& isWanted) {
    auto& items = AllItems();
    const std::lock_guard lock(items.mutex);
    return std::ranges::any_of(items.all, [&isWanted](const BackForwardListItem* item) {
        const auto address = item->Address();
        const auto original = item->OriginalAddress();
        return (address && isWanted(*address)) || (original && isWanted(*original));
    });
}

BackForwardListItem::BackForwardListItem(SessionItem saved) : state(std::move(saved)) {
    if (state.mainFrame.pageScaleFactor != 0) pageScaleFactor = state.mainFrame.pageScaleFactor;
}

BackForwardListItem::BackForwardListItem(const std::optional<std::string>& url, const Retained<String>& title, const std::optional<std::string>& originalURL)
    : BackForwardListItem(StateOf(url, title, originalURL)) {}

std::optional<std::string> BackForwardListItem::Address() const {
    return AddressOfText(state.mainFrame.url);
}

std::optional<std::string> BackForwardListItem::OriginalAddress() const {
    return AddressOfText(state.mainFrame.originalURL);
}

void BackForwardListItem::SendPolicy() {
    if (unsentPolicy) state.externalURLsPolicy = *std::exchange(unsentPolicy, std::nullopt);
}

std::size_t BackForwardList::BackCount() const {
    return attached && currentIndex ? std::min(*currentIndex, entries.size()) : 0;
}

std::size_t BackForwardList::ForwardCount() const {
    return attached && currentIndex ? static_cast<std::uint32_t>(entries.size() - *currentIndex - 1) : 0;
}

Retained<BackForwardListItem> BackForwardList::ItemFromCurrent(int offset) const {
    if (!attached || !currentIndex) return nullptr;
    const auto index = *currentIndex + static_cast<std::size_t>(offset);
    return index < entries.size() ? entries[index] : nullptr;
}

bool BackForwardList::Contains(const BackForwardListItem& item) const {
    return std::ranges::find(entries, &item, &Retained<BackForwardListItem>::Get) != entries.end();
}

void BackForwardList::AddItem(Retained<BackForwardListItem> item) {
    if (!attached) return;
    const auto protectedThis = Retained<BackForwardList>::Share(this);
    std::vector<Retained<Object>> removed;
    if (currentIndex) {
        while (entries.size() > *currentIndex + 1) {
            removed.push_back(std::move(entries.back()));
            entries.pop_back();
        }
        if (entries.size() >= kCapacity && *currentIndex) {
            removed.push_back(std::move(entries.front()));
            entries.erase(entries.begin());
            --*currentIndex;
        }
    } else {
        std::ranges::move(entries, std::back_inserter(removed));
        entries.clear();
    }

    if (!currentIndex) {
        currentIndex = 0;
        entries.push_back(item);
    } else {
        const auto current = EntryAt(entries, *currentIndex);
        const bool shouldKeep = !page || page->loader->ShouldKeepCurrentBackForwardListItem(*current);
        if (!attached) return;
        EntryAt(entries, *currentIndex);
        if (shouldKeep) {
            entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(++*currentIndex), item);
        } else {
            removed.push_back(std::move(entries[*currentIndex]));
            entries[*currentIndex] = item;
        }
    }
    if (page) page->loader->DidChangeBackForwardList(item, std::move(removed));
}

void BackForwardList::GoToItem(const Retained<BackForwardListItem>& item) {
    if (!attached || !page || !currentIndex) return;
    const auto protectedThis = Retained<BackForwardList>::Share(this);
    const auto indexOfItem = [&]() -> std::optional<std::size_t> {
        const auto found = std::ranges::find(entries, item.Get(), &Retained<BackForwardListItem>::Get);
        if (found == entries.end()) return std::nullopt;
        return static_cast<std::size_t>(found - entries.begin());
    };
    auto targetIndex = indexOfItem();
    if (!targetIndex) return;
    if (*targetIndex < *currentIndex) page->loader->LogBackNavigation(entries.size() - *targetIndex - 1);
    if (!attached) return;

    std::vector<Retained<Object>> removed;
    const auto current = EntryAt(entries, *currentIndex);
    const bool shouldKeep = current.Get() == item.Get() || page->loader->ShouldKeepCurrentBackForwardListItem(*current);
    if (!attached) return;
    if (!shouldKeep) {
        EntryAt(entries, *currentIndex);
        const auto left = entries.begin() + static_cast<std::ptrdiff_t>(*currentIndex);
        removed.push_back(std::move(*left));
        entries.erase(left);
    }
    const auto movedIndex = indexOfItem();
    if (movedIndex) targetIndex = movedIndex;
    if ((!shouldKeep && !movedIndex) || *targetIndex >= entries.size()) GuestFault_nid_no_patch("NKWebKit back-forward list: the item left the list while the list moved to it");
    currentIndex = targetIndex;
    page->loader->DidChangeBackForwardList(nullptr, std::move(removed));
}

void BackForwardList::Clear() {
    if (!attached || entries.size() <= 1) return;
    const auto current = currentIndex ? EntryAt(entries, *currentIndex) : nullptr;
    auto cleared = std::exchange(entries, {});
    if (current) {
        entries.push_back(current);
        cleared.erase(cleared.begin() + static_cast<std::ptrdiff_t>(*currentIndex));
        currentIndex = 0;
    } else {
        currentIndex.reset();
    }
    std::vector<Retained<Object>> removed(std::make_move_iterator(cleared.begin()), std::make_move_iterator(cleared.end()));
    if (page) page->loader->DidChangeBackForwardList(nullptr, std::move(removed));
}

void BackForwardList::Restore(std::vector<SessionItem> items, std::size_t index) {
    if (!attached) return;
    if (index > items.size()) GuestFault_nid_no_patch("NKWebKit back-forward list: the restored index is past the end");
    if (!(items.empty() && entries.empty()) && !_ZN3WTF13isMainRunLoopEv()) WTFCrash();
    std::vector<Retained<BackForwardListItem>> restored;
    restored.reserve(items.size());
    for (auto& item : items) {
        item.processIdentifier = _ZN7WebCore7Process10identifierEv();
        item.itemIdentifier = WtfAbi::GenerateObjectIdentifier();
        restored.push_back(Make<BackForwardListItem>(std::move(item)));
    }
    currentIndex = index;
    entries.swap(restored);
}

void BackForwardList::Detach() {
    attached = false;
    page = nullptr;
    entries.clear();
    currentIndex.reset();
}

}  // namespace NKWebKit

namespace {

std::optional<std::size_t> CurrentIndex(const NKWebKit::BackForwardList* list) {
    return list->attached ? list->currentIndex : std::nullopt;
}

std::uint32_t BackCount(const NKWebKit::BackForwardList* list) {
    return static_cast<std::uint32_t>(list->BackCount());
}

std::uint32_t ForwardCount(const NKWebKit::BackForwardList* list) {
    return static_cast<std::uint32_t>(list->ForwardCount());
}

const void* ItemAt(const NKWebKit::BackForwardList* list, std::size_t index) {
    return NKWebKit::EntryAt(list->entries, index).Get();
}

const void* CopyURL(const std::optional<std::string>& url) {
    if (!url) return nullptr;
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::URL>(*url));
}

const void* CopyItems(const NKWebKit::BackForwardList* list, std::size_t first, std::size_t count) {
    if (count != 0) NKWebKit::EntryAt(list->entries, first + count - 1);
    std::vector<NKWebKit::Retained<NKWebKit::Object>> elements;
    elements.reserve(count);
    for (std::size_t index = first; index < first + count; ++index) {
        elements.push_back(NKWebKit::Retained<NKWebKit::Object>::Share(list->entries[index].Get()));
    }
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::Array>(std::move(elements)));
}

}  // namespace

extern "C" {

const void* APS5_VABI WKBackForwardListGetCurrentItem(const void* listRef) {
    const auto* list = NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__);
    auto current = CurrentIndex(list);
    return current ? ItemAt(list, *current) : nullptr;
}

const void* APS5_VABI WKBackForwardListGetBackItem(const void* listRef) {
    const auto* list = NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__);
    const auto back = BackCount(list);
    return back ? ItemAt(list, back - 1) : nullptr;
}

const void* APS5_VABI WKBackForwardListGetForwardItem(const void* listRef) {
    return NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__)->ItemFromCurrent(1).Get();
}

const void* APS5_VABI WKBackForwardListGetItemAtIndex(const void* listRef, int index) {
    const auto* list = NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__);
    auto current = CurrentIndex(list);
    if (!current) return nullptr;
    if (index < 0 && static_cast<std::int64_t>(-static_cast<std::int64_t>(index)) > BackCount(list)) return nullptr;
    if (index > 0 && static_cast<std::uint32_t>(index) > ForwardCount(list)) return nullptr;
    return ItemAt(list, static_cast<std::size_t>(static_cast<std::int64_t>(*current) + index));
}

void APS5_VABI WKBackForwardListClear(const void* listRef) {
    NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__)->Clear();
}

std::uint32_t APS5_VABI WKBackForwardListGetBackListCount(const void* listRef) {
    return BackCount(NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__));
}

std::uint32_t APS5_VABI WKBackForwardListGetForwardListCount(const void* listRef) {
    return ForwardCount(NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__));
}

const void* APS5_VABI WKBackForwardListCopyBackListWithLimit(const void* listRef, std::uint32_t limit) {
    const auto* list = NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__);
    std::size_t back = BackCount(list);
    std::size_t size = std::min<std::size_t>(back, limit);
    return CopyItems(list, back - size, size);
}

const void* APS5_VABI WKBackForwardListCopyForwardListWithLimit(const void* listRef, std::uint32_t limit) {
    const auto* list = NKWebKit::Cast<NKWebKit::BackForwardList>(listRef, __func__);
    auto current = CurrentIndex(list);
    std::size_t size = std::min<std::size_t>(ForwardCount(list), limit);
    return CopyItems(list, current ? *current + 1 : 0, size);
}

const void* APS5_VABI WKBackForwardListItemCopyURL(const void* itemRef) {
    return CopyURL(NKWebKit::Cast<NKWebKit::BackForwardListItem>(itemRef, __func__)->Address());
}

const void* APS5_VABI WKBackForwardListItemCopyOriginalURL(const void* itemRef) {
    return CopyURL(NKWebKit::Cast<NKWebKit::BackForwardListItem>(itemRef, __func__)->OriginalAddress());
}

const void* APS5_VABI WKBackForwardListItemCopyTitle(const void* itemRef) {
    const auto* item = NKWebKit::Cast<NKWebKit::BackForwardListItem>(itemRef, __func__);
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>(NKWebKit::CharactersOf(item->state.title)));
}

}

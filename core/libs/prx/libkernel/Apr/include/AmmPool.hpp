#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace AmmPool {

template <class K, class V>
class FlatSortedMap {
public:
    using Entry = std::pair<K, V>;
    using iterator = typename std::vector<Entry>::iterator;
    using const_iterator = typename std::vector<Entry>::const_iterator;

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    std::size_t capacity() const noexcept { return items_.capacity(); }
    void reserve(std::size_t cap) { items_.reserve(cap); }
    void clear() noexcept { items_.clear(); }

    iterator begin() noexcept { return items_.begin(); }
    iterator end() noexcept { return items_.end(); }
    const_iterator begin() const noexcept { return items_.begin(); }
    const_iterator end() const noexcept { return items_.end(); }
    const_iterator cbegin() const noexcept { return items_.cbegin(); }
    const_iterator cend() const noexcept { return items_.cend(); }

    iterator lower_bound(const K& key) noexcept {
        return std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
    }

    const_iterator lower_bound(const K& key) const noexcept {
        return std::lower_bound(items_.begin(), items_.end(), key, [](const Entry& a, const K& b) { return a.first < b; });
    }

    iterator upper_bound(const K& key) noexcept {
        return std::upper_bound(items_.begin(), items_.end(), key, [](const K& a, const Entry& b) { return a < b.first; });
    }

    const_iterator upper_bound(const K& key) const noexcept {
        return std::upper_bound(items_.begin(), items_.end(), key, [](const K& a, const Entry& b) { return a < b.first; });
    }

    iterator find(const K& key) noexcept {
        auto it = lower_bound(key);
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    const_iterator find(const K& key) const noexcept {
        auto it = lower_bound(key);
        return (it != items_.end() && it->first == key) ? it : items_.end();
    }

    bool contains(const K& key) const noexcept { return find(key) != items_.end(); }

    V& at(const K& key) {
        auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("FlatSortedMap::at");
        return it->second;
    }

    const V& at(const K& key) const {
        auto it = find(key);
        if (it == items_.end()) throw std::out_of_range("FlatSortedMap::at");
        return it->second;
    }

    template <class... Args>
    std::pair<iterator, bool> emplace(const K& key, Args&&... args) {
        auto it = lower_bound(key);
        if (it != items_.end() && it->first == key) return {it, false};
        it = items_.emplace(it, key, V(std::forward<Args>(args)...));
        return {it, true};
    }

    template <class... Args>
    std::pair<iterator, bool> try_emplace(const K& key, Args&&... args) {
        return emplace(key, std::forward<Args>(args)...);
    }

    V& operator[](const K& key) {
        auto it = lower_bound(key);
        if (it == items_.end() || it->first != key) it = items_.emplace(it, key, V{});
        return it->second;
    }

    iterator erase(const_iterator it) { return items_.erase(it); }
    iterator erase(const_iterator first, const_iterator last) { return items_.erase(first, last); }

    std::size_t erase(const K& key) {
        auto it = find(key);
        if (it == items_.end()) return 0u;
        items_.erase(it);
        return 1u;
    }

    void merge(FlatSortedMap& src) {
        if (src.items_.empty()) return;
        const std::size_t oldSize = items_.size();
        items_.reserve(oldSize + src.items_.size());
        std::size_t kept = 0;
        auto existingIt = items_.begin();
        const auto existingEnd = items_.begin() + static_cast<std::ptrdiff_t>(oldSize);
        for (std::size_t i = 0; i < src.items_.size(); ++i) {
            while (existingIt != existingEnd && existingIt->first < src.items_[i].first) ++existingIt;
            if (existingIt != existingEnd && existingIt->first == src.items_[i].first) {
                if (kept != i) src.items_[kept] = std::move(src.items_[i]);
                ++kept;
            } else {
                items_.push_back(std::move(src.items_[i]));
            }
        }
        src.items_.resize(kept);
        const auto mid = items_.begin() + static_cast<std::ptrdiff_t>(oldSize);
        if (oldSize != 0 && mid != items_.end() && mid->first < (mid - 1)->first) {
            MergeSortedNoAlloc(items_.begin(), mid, items_.end());
        }
    }

    friend bool operator==(const FlatSortedMap& a, const FlatSortedMap& b) {
        if (a.items_.size() != b.items_.size()) return false;
        for (std::size_t i = 0; i < a.items_.size(); ++i) {
            if (a.items_[i].first != b.items_[i].first || !(a.items_[i].second == b.items_[i].second)) return false;
        }
        return true;
    }

    friend bool operator==(const std::map<K, V>& a, const FlatSortedMap& b) {
        if (a.size() != b.items_.size()) return false;
        auto ait = a.begin();
        for (const auto& entry : b.items_) {
            if (ait->first != entry.first || !(ait->second == entry.second)) return false;
            ++ait;
        }
        return true;
    }

    friend bool operator==(const FlatSortedMap& a, const std::map<K, V>& b) {
        return b == a;
    }

private:
    static void MergeSortedNoAlloc(iterator first, iterator mid, iterator last) {
        if (first == mid || mid == last) return;
        if ((mid - 1)->first < mid->first) return;
        const auto leftSize = mid - first;
        const auto rightSize = last - mid;
        if (leftSize <= rightSize) {
            const auto leftMid = first + leftSize / 2;
            const auto rightCut = std::lower_bound(mid, last, leftMid->first, [](const Entry& e, const K& k) { return e.first < k; });
            const auto newMid = std::rotate(leftMid, mid, rightCut);
            MergeSortedNoAlloc(first, leftMid, newMid);
            MergeSortedNoAlloc(newMid + 1, rightCut, last);
        } else {
            const auto rightMid = mid + rightSize / 2;
            const auto leftCut = std::upper_bound(first, mid, rightMid->first, [](const K& k, const Entry& e) { return k < e.first; });
            const auto newMid = std::rotate(leftCut, mid, rightMid + 1);
            MergeSortedNoAlloc(first, leftCut, newMid - 1);
            MergeSortedNoAlloc(newMid, rightMid + 1, last);
        }
    }

    std::vector<Entry> items_;
};

constexpr std::uint64_t PageBytes = 0x4000;

struct Page {
    std::uint64_t physical;
    std::int32_t type;
    std::int32_t protection;
    bool pooled;
};

struct Records {
    FlatSortedMap<std::uint64_t, std::uint64_t> pool;
    FlatSortedMap<std::uintptr_t, Page> pages;
    FlatSortedMap<std::uint64_t, std::uint32_t> pooledUses;
};

inline void ReturnPages(Records& records, std::uint64_t offset, std::uint64_t bytes) {
    if (bytes == 0) return;
    const auto next = records.pool.lower_bound(offset);
    const bool hasNext = next != records.pool.end() && next->first == offset + bytes;
    if (next != records.pool.begin()) {
        const auto previous = std::prev(next);
        if (previous->first + previous->second == offset) {
            previous->second += bytes + (hasNext ? next->second : 0);
            if (hasNext) records.pool.erase(next);
            return;
        }
    }
    if (hasNext) {
        next->first = offset;
        next->second += bytes;
        return;
    }
    records.pool.emplace(offset, bytes);
}

inline bool TryTakeRun(Records& records, std::uint64_t bytes, std::uint64_t& offset) {
    for (auto it = records.pool.begin(); it != records.pool.end(); ++it) {
        if (it->second < bytes) continue;
        offset = it->first;
        const auto remaining = it->second - bytes;
        if (remaining == 0) {
            records.pool.erase(it);
        } else {
            it->first = offset + bytes;
            it->second = remaining;
        }
        return true;
    }
    return false;
}

inline void AddPage(Records& records, std::uint64_t address, const Page& page) {
    if (!page.pooled) {
        records.pages[address] = page;
        return;
    }
    records.pooledUses.reserve(records.pooledUses.size() + 1);
    records.pages.reserve(records.pages.size() + 1);
    ++records.pooledUses[page.physical];
    records.pages[address] = page;
}

template <class MapRun>
void MapScattered(Records& records, std::uint64_t address, std::uint64_t bytes, std::int32_t type, std::int32_t protection, MapRun&& mapRun) {
    std::uint64_t free = 0;
    for (const auto& [offset, size] : records.pool) free += size;
    if (free < bytes) throw std::runtime_error("AMM: no free run of " + std::to_string(bytes) + " bytes in the direct memory given to the mapper");
    std::vector<Page> pages;
    pages.reserve(bytes / PageBytes);
    std::size_t runCount = 0;
    std::uint64_t remainderOffset = 0;
    std::uint64_t remainderBytes = 0;
    std::uint64_t remaining = bytes;
    for (auto it = records.pool.begin(); remaining != 0; ++it) {
        const auto take = std::min(it->second, remaining);
        for (std::uint64_t page = 0; page < take; page += PageBytes) pages.push_back({it->first + page, type, protection, true});
        ++runCount;
        if (take < it->second) {
            remainderOffset = it->first + take;
            remainderBytes = it->second - take;
        }
        remaining -= take;
    }
    FlatSortedMap<std::uintptr_t, Page> stagedPages;
    FlatSortedMap<std::uint64_t, std::uint32_t> stagedUses;
    for (std::size_t index = 0; index < pages.size(); ++index) {
        stagedPages.emplace(address + index * PageBytes, pages[index]);
        stagedUses.emplace(pages[index].physical, 1);
    }
    records.pages.reserve(records.pages.size() + stagedPages.size());
    records.pooledUses.reserve(records.pooledUses.size() + stagedUses.size());
    for (std::size_t first = 0; first < pages.size();) {
        std::size_t last = first + 1;
        while (last < pages.size() && pages[last].physical == pages[last - 1].physical + PageBytes) ++last;
        mapRun(address + first * PageBytes, pages[first].physical, (last - first) * PageBytes);
        first = last;
    }
    if (remainderBytes != 0) {
        if (runCount > 1) records.pool.erase(records.pool.begin(), records.pool.begin() + static_cast<std::ptrdiff_t>(runCount - 1));
        records.pool.begin()->first = remainderOffset;
        records.pool.begin()->second = remainderBytes;
    } else if (runCount != 0) {
        records.pool.erase(records.pool.begin(), records.pool.begin() + static_cast<std::ptrdiff_t>(runCount));
    }
    records.pages.merge(stagedPages);
    records.pooledUses.merge(stagedUses);
}

}

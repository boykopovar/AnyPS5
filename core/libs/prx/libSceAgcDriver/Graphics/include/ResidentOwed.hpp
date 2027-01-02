#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RESIDENTOWED_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RESIDENTOWED_HPP

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics::ResidentOwed {

using Range = std::pair<std::uint64_t, std::uint64_t>;
using Ranges = std::vector<Range>;

inline void Add(Ranges& ranges, std::uint64_t begin, std::uint64_t end) {
    if (end <= begin) return;
    ranges.emplace_back(begin, end);
    std::sort(ranges.begin(), ranges.end());
    std::size_t out = 0;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto range = ranges[index];
        if (out != 0 && range.first <= ranges[out - 1].second) ranges[out - 1].second = std::max(ranges[out - 1].second, range.second);
        else ranges[out++] = range;
    }
    ranges.resize(out);
}

inline std::uint64_t Bytes(std::span<const Range> ranges) {
    std::uint64_t bytes = 0;
    for (const auto& [begin, end] : ranges) bytes += end - begin;
    return bytes;
}

inline bool Overlaps(std::span<const Range> ranges, std::uint64_t begin, std::uint64_t end) {
    return std::any_of(ranges.begin(), ranges.end(), [&](const Range& range) { return range.first < end && begin < range.second; });
}

inline Ranges Outside(std::span<const Range> ranges, std::uint64_t begin, std::uint64_t end) {
    Ranges rest;
    auto cursor = begin;
    for (const auto& [from, to] : ranges) {
        if (to <= cursor) continue;
        if (from >= end) break;
        if (from > cursor) rest.emplace_back(cursor, from);
        cursor = to;
    }
    if (cursor < end) rest.emplace_back(cursor, end);
    return rest;
}

template<typename TUnchanged>
void AddChangedBlocks(std::uint64_t begin, std::uint64_t end, std::uint64_t block, const TUnchanged& unchanged, Ranges& changed) {
    if (end <= begin || unchanged(begin, end)) return;
    const auto first = begin / block;
    const auto last = (end - 1) / block;
    if (first == last) {
        Add(changed, begin, end);
        return;
    }
    const auto middle = (first + (last - first + 1) / 2) * block;
    AddChangedBlocks(begin, middle, block, unchanged, changed);
    AddChangedBlocks(middle, end, block, unchanged, changed);
}

enum class Landing : std::uint8_t { Submit, Label, Command, Dispatch, Draw, Use, Count };

enum class CopyIn : std::uint8_t { First, Moved, Foreign, Unwatched, CpuStore, Count };

struct Use {
    bool valid = false;
    bool unfinished = false;
    bool sameRecorder = false;
    bool sameImport = false;
    bool singleView = false;
    bool sameMapping = false;
    bool sameForget = false;
    bool foreignWriter = false;
    bool watched = false;
    std::uint64_t staleBytes = 0;
    std::uint64_t bytes = 0;
};

enum class Action : std::uint8_t { Keep, Blocks, Whole, Refuse };

struct Decision {
    Action action = Action::Whole;
    CopyIn reason = CopyIn::First;
};

constexpr Decision Decide(const Use& use) {
    if (!use.singleView) return {Action::Refuse, CopyIn::Moved};
    if (!use.valid || use.unfinished) return {Action::Whole, CopyIn::First};
    if (!use.sameRecorder || !use.sameImport || !use.sameMapping || !use.sameForget) return {Action::Whole, CopyIn::Moved};
    if (use.foreignWriter) return {Action::Whole, CopyIn::Foreign};
    if (!use.watched) return {Action::Whole, CopyIn::Unwatched};
    if (use.staleBytes == 0) return {Action::Keep, CopyIn::CpuStore};
    return {use.staleBytes <= use.bytes / 2 ? Action::Blocks : Action::Whole, CopyIn::CpuStore};
}

constexpr bool Invalidated(const Use& use) {
    return use.valid && !use.unfinished && use.sameRecorder && use.sameForget && (!use.sameMapping || use.foreignWriter || !use.watched || use.staleBytes != 0);
}

struct Key {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const void* buffer = nullptr;
    bool operator==(const Key&) const = default;
};

template<typename TState>
class Ledger {
public:
    struct Entry {
        Key key;
        std::uint64_t mapping = 0;
        Ranges owed;
        std::shared_ptr<TState> state;
    };

    bool Any() const { return count.load(std::memory_order_acquire) != 0; }

    std::size_t Size() const { return count.load(std::memory_order_acquire); }

    void Owe(const Key& key, std::uint64_t mapping, const std::shared_ptr<TState>& state, std::span<const Range> writes) {
        Ranges owed;
        for (const auto& [begin, end] : writes) Add(owed, std::max(begin, key.begin), std::min(end, key.end));
        if (owed.empty()) return;
        std::lock_guard lock(mutex);
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.state == state; });
        if (found == entries.end()) {
            entries.push_back({key, mapping, std::move(owed), state});
        } else {
            if (found->mapping != mapping) found->mapping = Moved;
            for (const auto& [begin, end] : owed) Add(found->owed, begin, end);
        }
        count.store(entries.size(), std::memory_order_release);
    }

    template<typename TSelected>
    bool Has(const TSelected& selected) const {
        if (!Any()) return false;
        std::lock_guard lock(mutex);
        return std::any_of(entries.begin(), entries.end(), selected);
    }

    template<typename TSelected>
    std::vector<Entry> Take(const TSelected& selected) {
        std::vector<Entry> taken;
        if (!Any()) return taken;
        std::lock_guard lock(mutex);
        const auto chosen = std::count_if(entries.begin(), entries.end(), selected);
        if (chosen == 0) return taken;
        taken.reserve(static_cast<std::size_t>(chosen));
        for (std::size_t index = 0; index < entries.size();) {
            if (!selected(entries[index])) {
                ++index;
                continue;
            }
            taken.push_back(std::move(entries[index]));
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
        }
        count.store(entries.size(), std::memory_order_release);
        return taken;
    }

    void Restore(Entry&& entry) {
        std::lock_guard lock(mutex);
        entries.push_back(std::move(entry));
        count.store(entries.size(), std::memory_order_release);
    }

    template<typename TSelected>
    std::size_t Drop(const TSelected& selected) {
        if (!Any()) return 0;
        std::lock_guard lock(mutex);
        const auto dropped = std::erase_if(entries, selected);
        count.store(entries.size(), std::memory_order_release);
        return dropped;
    }

    static bool Touches(const Entry& entry, std::uint64_t begin, std::uint64_t end, std::uint64_t mapping) {
        return end > begin && (entry.mapping != mapping || ResidentOwed::Overlaps(entry.owed, begin, end));
    }

    static bool Owns(std::span<const Key> own, const Entry& entry) {
        return std::find(own.begin(), own.end(), entry.key) != own.end();
    }

private:
    static constexpr std::uint64_t Moved = ~std::uint64_t{0};

    mutable std::mutex mutex;
    std::vector<Entry> entries;
    std::atomic<std::size_t> count{0};
};

}

#endif

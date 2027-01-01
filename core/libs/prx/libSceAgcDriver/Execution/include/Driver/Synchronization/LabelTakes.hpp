#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELTAKES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELTAKES_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <utility>

namespace AgcDriver::DriverDetail {

class LabelTakes {
public:
    void Pass(std::uint32_t queue, std::uint64_t dword, std::uint64_t serial) {
        const auto key = queueDword(queue, dword);
        auto& entry = entries[key];
        if (entry.passed == 0) passCounts[slot(key)].fetch_add(1, std::memory_order_relaxed);
        entry.passed = serial;
        passes[queue].emplace_back(serial, key);
    }

    bool MayHavePass(std::uint32_t queue, std::uint64_t dword) const {
        return passCounts[slot(queueDword(queue, dword))].load(std::memory_order_relaxed) != 0;
    }

    void Take(std::uint32_t queue, std::uint64_t dword) {
        const auto key = queueDword(queue, dword);
        const auto found = entries.find(key);
        if (found != entries.end()) take(key, found->second);
    }

    void TakeWithin(std::uint32_t queue, std::uint64_t begin, std::uint64_t end) {
        const auto first = queueDword(queue, begin & ~std::uint64_t{3});
        const auto last = queueDword(queue, end);
        for (auto& [key, entry] : entries) {
            if (key >= first && key < last) take(key, entry);
        }
    }

    std::uint64_t Taken(std::uint32_t queue, std::uint64_t dword) const {
        const auto found = entries.find(queueDword(queue, dword));
        return found == entries.end() ? 0 : found->second.taken;
    }

    void Issue(std::uint32_t queue, std::uint64_t serial) {
        late[queue].stores.push_back({serial, 0});
    }

    void Note(std::uint32_t queue, std::uint64_t issued, std::uint64_t stamp) {
        const auto found = late.find(queue);
        if (found == late.end()) return;
        auto& [stores, noted] = found->second;
        while (noted < stores.size() && stores[noted].issued <= issued) stores[noted++].stamp = stamp;
    }

    void Retire(std::uint32_t queue, std::uint64_t received) {
        if (const auto found = late.find(queue); found != late.end()) {
            auto& [stores, noted] = found->second;
            for (; noted != 0 && stores.front().stamp <= received; --noted) stores.pop_front();
            if (!stores.empty()) received = std::min(received, stores.front().issued - 1u);
        }
        const auto queued = passes.find(queue);
        if (queued == passes.end()) return;
        auto& order = queued->second;
        while (!order.empty() && order.front().first <= received) {
            const auto [serial, key] = order.front();
            order.pop_front();
            const auto found = entries.find(key);
            if (found == entries.end()) continue;
            if (found->second.passed == serial) {
                found->second.passed = 0;
                passCounts[slot(key)].fetch_sub(1, std::memory_order_relaxed);
            }
            if (found->second.taken == serial) found->second.taken = 0;
            if (found->second.passed == 0 && found->second.taken == 0) entries.erase(found);
        }
        if (order.empty()) passes.erase(queued);
    }

    bool Empty() const {
        return entries.empty() && passes.empty();
    }

private:
    struct Entry {
        std::uint64_t passed = 0;
        std::uint64_t taken = 0;
    };

    struct LateStore {
        std::uint64_t issued = 0;
        std::uint64_t stamp = 0;
    };

    struct LateStores {
        std::deque<LateStore> stores;
        std::size_t noted = 0;
    };

    static constexpr std::size_t PassSlotBits = 12;

    static std::uint64_t queueDword(std::uint32_t queue, std::uint64_t dword) {
        return dword | (static_cast<std::uint64_t>(queue) << 56u);
    }

    void take(std::uint64_t key, Entry& entry) {
        if (entry.passed == 0) return;
        entry.taken = entry.passed;
        entry.passed = 0;
        passCounts[slot(key)].fetch_sub(1, std::memory_order_relaxed);
    }

    static std::size_t slot(std::uint64_t key) {
        return static_cast<std::size_t>(((key >> 2u) * 0x9e3779b97f4a7c15ull) >> (64u - PassSlotBits));
    }

    std::unordered_map<std::uint64_t, Entry> entries;
    std::unordered_map<std::uint32_t, LateStores> late;
    std::unordered_map<std::uint32_t, std::deque<std::pair<std::uint64_t, std::uint64_t>>> passes;
    std::array<std::atomic<std::uint32_t>, std::size_t{1} << PassSlotBits> passCounts{};
};

}

#endif

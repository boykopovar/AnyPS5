#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SUBMISSION_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SUBMISSION_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionProgress.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/QueueCensus.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelStores.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

class RegisterLists {
public:
    void clear() { entries.clear(); }
    void append(std::size_t cursor, std::vector<std::uint32_t> pairs) {
        if (entries.empty()) entries.reserve(16);
        entries.emplace_back(cursor, std::move(pairs));
    }
    const std::vector<std::uint32_t>& at(std::size_t cursor) const {
        const auto* found = find(cursor);
        if (found == nullptr) throw std::out_of_range("map::at:  key not found");
        return *found;
    }
    const std::vector<std::uint32_t>* find(std::size_t cursor) const {
        const auto found = std::lower_bound(entries.begin(), entries.end(), cursor, [](const auto& entry, std::size_t key) { return entry.first < key; });
        return found == entries.end() || found->first != cursor ? nullptr : &found->second;
    }
    void replace(std::size_t start, std::size_t end, std::ptrdiff_t delta, RegisterLists&& inner) {
        std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>> replaced;
        replaced.reserve(entries.size() + inner.entries.size());
        auto entry = entries.begin();
        for (; entry != entries.end() && entry->first < start; ++entry) replaced.push_back(std::move(*entry));
        for (auto& listed : inner.entries) replaced.emplace_back(start + listed.first, std::move(listed.second));
        for (; entry != entries.end(); ++entry) {
            if (entry->first >= end) replaced.emplace_back(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(entry->first) + delta), std::move(entry->second));
        }
        entries = std::move(replaced);
    }
    std::size_t size() const { return entries.size(); }

private:
    std::vector<std::pair<std::size_t, std::vector<std::uint32_t>>> entries;
};

class StoredMemory {
public:
    void Add(std::uint64_t address, std::uint64_t bytes) {
        if (address % 4 != 0 || bytes > LabelStoreBytes) {
            ranges.emplace_back(address, address + bytes);
            return;
        }
        for (std::uint64_t offset = 0; offset < bytes; offset += 4) dwords.insert(address + offset);
    }
    void Add(StoredMemory other) {
        dwords.merge(other.dwords);
        ranges.insert(ranges.end(), other.ranges.begin(), other.ranges.end());
    }
    bool Empty() const { return dwords.empty() && ranges.empty(); }
    bool Overlaps(std::uint64_t address, std::uint64_t bytes) const {
        for (std::uint64_t offset = 0; offset < bytes; offset += 4) {
            if (dwords.contains(address + offset)) return true;
        }
        return std::ranges::any_of(ranges, [&](const auto& range) { return range.first < address + bytes && address < range.second; });
    }

private:
    std::unordered_set<std::uint64_t> dwords;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
};

struct FlipWork {
    bool finished = false;
    std::uint64_t serial = 0;
    std::shared_ptr<FlipWork> previous;
};

struct Submission {
    std::uint64_t serial;
    std::uint32_t queue;
    std::vector<std::uint32_t> commands;
    std::shared_ptr<const std::vector<std::uint32_t>> censusCommands;
    std::shared_ptr<SubmissionProgress> progress;

    std::shared_ptr<const ShaderRegistry> shaders;
    std::map<std::size_t, std::shared_ptr<IFlipRequest>> flips;
    std::map<std::size_t, std::uint32_t> flipHandles;
    std::map<std::size_t, std::shared_ptr<IRenderingWait>> renderingWaits;
    std::map<std::size_t, std::size_t> conditionalEnds;
    RegisterLists registerLists;
    std::vector<std::size_t> scanCursors;
    bool scanAll = true;
    bool suspend = false;
    bool waitFree = false;
    bool holdsFlip = false;
    std::shared_ptr<FlipWork> flipWork;

    std::uint64_t received = 0;
    StoredMemory stores;
    std::set<std::size_t> heldAtSubmit;
    std::chrono::steady_clock::time_point receivedAt{};
    std::chrono::steady_clock::time_point copiedAt{};
    std::chrono::steady_clock::time_point validatedAt{};
    std::chrono::steady_clock::time_point roomReadyAt{};
    std::chrono::steady_clock::time_point enqueuedAt{};
    std::chrono::steady_clock::time_point dequeuedAt{};
    std::chrono::steady_clock::time_point orderedAt{};
    const std::uint32_t* rewindTail = nullptr;
    std::size_t rewindWords = 0;
    struct RewindReturn {
        std::shared_ptr<const std::vector<std::uint32_t>> words;
        const std::uint32_t* origin = nullptr;
    };
    std::vector<RewindReturn> rewindReturns;
    struct IndirectSegment {
        std::size_t start;
        const std::uint32_t* target;
        std::size_t words;
        std::uint64_t copiedAt = 0;
        bool copiedUnderWrite = false;
        std::size_t copiedWords = 0;
        std::shared_ptr<const std::vector<std::uint32_t>> source{};
        bool chained = false;
    };
    std::vector<IndirectSegment> indirectSegments;
    std::map<std::uint32_t, std::shared_ptr<IVideoOutput>> outputs;
    const std::uint32_t* root = nullptr;
    std::size_t rootWords = 0;
    std::uint64_t rootCopiedAt = 0;
    bool rootCopiedUnderWrite = false;
    bool rootUnread = false;
};

struct QueueWorker {
    std::deque<Submission> pending;

    std::atomic<std::uint64_t> queued{0};
    std::map<std::uint64_t, StoredMemory> unfinishedStores;
    bool Stores(std::uint64_t address, std::uint64_t bytes) const {
        return std::ranges::any_of(unfinishedStores, [&](const auto& entry) { return entry.second.Overlaps(address, bytes); });
    }
    std::uint64_t executingWaitFree = 0;
    bool executingWaits = false;
    bool executing = false;
    alignas(64) std::atomic<std::uint64_t> executingPacket{0};
    QueueCensusSegment census;
    std::thread thread;
};

struct ReferencedProgramScan {
    std::vector<std::uint64_t> addresses;
    bool complete = true;
};

ReferencedProgramScan ReferencedPrograms(std::span<const std::uint32_t> commands, const RegisterLists& registerLists);

}

#endif

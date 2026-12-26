#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SUBMISSION_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SUBMISSION_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionProgress.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/QueueCensus.hpp"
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
        entries.push_back({cursor, std::move(pairs)});
    }
    const std::vector<std::uint32_t>& at(std::size_t cursor) const {
        const auto* found = find(cursor);
        if (found == nullptr) throw std::out_of_range("map::at:  key not found");
        return *found;
    }
    const std::vector<std::uint32_t>* find(std::size_t cursor) const {
        const auto found = std::lower_bound(entries.begin(), entries.end(), cursor, [](const auto& entry, std::size_t key) { return entry.cursor < key; });
        return found == entries.end() || found->cursor != cursor || found->runtimeRead ? nullptr : &found->pairs;
    }
    void markRuntimeReads(std::span<const std::uint32_t> commands);
    void replace(std::size_t start, std::size_t end, std::ptrdiff_t delta, RegisterLists&& inner) {
        std::vector<Entry> replaced;
        replaced.reserve(entries.size() + inner.entries.size());
        auto entry = entries.begin();
        for (; entry != entries.end() && entry->cursor < start; ++entry) replaced.push_back(std::move(*entry));
        for (auto& listed : inner.entries) {
            listed.cursor += start;
            replaced.push_back(std::move(listed));
        }
        for (; entry != entries.end(); ++entry) {
            if (entry->cursor < end) continue;
            entry->cursor = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(entry->cursor) + delta);
            replaced.push_back(std::move(*entry));
        }
        entries = std::move(replaced);
    }
    std::size_t size() const { return entries.size(); }

private:
    struct Entry {
        std::size_t cursor;
        std::vector<std::uint32_t> pairs;
        bool runtimeRead = false;
    };
    std::vector<Entry> entries;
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
    std::vector<std::uint64_t> labelWrites;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> storedRanges;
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
    using PreparedWaits = std::map<std::pair<std::uint32_t, std::uint32_t>, std::shared_ptr<IRenderingWait>>;
    struct IndirectSegment {
        std::size_t start;
        const std::uint32_t* target;
        std::size_t words;
        std::shared_ptr<const PreparedWaits> waits{};
        std::uint64_t copiedAt = 0;
        bool copiedUnderWrite = false;
        std::size_t copiedWords = 0;
        std::shared_ptr<const std::vector<std::uint32_t>> source{};
    };
    std::vector<IndirectSegment> indirectSegments;
    const std::uint32_t* root = nullptr;
    std::size_t rootWords = 0;
    std::uint64_t rootCopiedAt = 0;
    bool rootCopiedUnderWrite = false;
    bool rootUnread = false;
    PreparedWaits rootWaits;
    std::size_t loweredPackets = 0;
};

struct QueueWorker {
    std::deque<Submission> pending;

    std::atomic<std::uint64_t> queued{0};
    std::unordered_map<std::uint64_t, std::uint32_t> unfinishedWrites;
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

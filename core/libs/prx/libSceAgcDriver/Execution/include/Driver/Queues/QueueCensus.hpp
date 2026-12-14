#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_QUEUES_QUEUECENSUS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_QUEUES_QUEUECENSUS_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <set>
#include <span>
#include <vector>

namespace AgcDriver::DriverDetail {

std::chrono::seconds QueueCensusPeriod();
inline bool QueueCensusEnabled() { return QueueCensusPeriod().count() != 0; }

struct QueueCensusSegment {
    std::shared_ptr<const std::vector<std::uint32_t>> commands;
    std::vector<std::size_t> flips;
    std::uint64_t serial = 0;
    bool rewind = false;
};

struct QueueCensusLabel {
    std::uint64_t serial;
    std::size_t offset;
    std::uint32_t opcode;
    std::uint64_t address;
    std::uint64_t value;
};

struct QueueCensusWait {
    std::uint64_t serial;
    std::size_t offset;
    std::uint32_t opcode;
    std::uint64_t address;
    std::uint64_t reference;
    std::uint32_t function;
};

template <typename T>
struct QueueCensusKept {
    static constexpr std::size_t Ends = 8;
    std::vector<T> first;
    std::deque<T> last;
    std::size_t total = 0;
    void Add(const T& item) {
        ++total;
        if (first.size() < Ends) {
            first.push_back(item);
            return;
        }
        last.push_back(item);
        if (last.size() > Ends) last.pop_front();
    }
};

struct QueueCensus {
    std::size_t draws = 0;
    std::size_t dispatches = 0;
    std::size_t indirectDispatches = 0;
    std::size_t renderingWaits = 0;
    std::size_t branches = 0;
    std::size_t dwords = 0;
    std::size_t segments = 0;
    QueueCensusKept<QueueCensusLabel> labels;
    QueueCensusKept<QueueCensusWait> waits;
    bool flip = false;
    std::uint64_t flipSerial = 0;
    std::size_t flipOffset = 0;
    std::uint32_t flipHeader = 0;
    std::uint64_t frontierSerial = 0;
    std::size_t frontierOffset = 0;
    bool rewind = false;
    std::size_t behindRewind = 0;
    bool unparsed = false;
};

QueueCensus TakeQueueCensus(std::span<const QueueCensusSegment> submitted, std::size_t cursor, const std::set<std::uint32_t>& eopTokens);

void PrintQueueCensus(const char* reason, std::uint32_t queue, std::uint64_t packet, bool executing, std::size_t queued, const QueueCensus& census);

}

#endif

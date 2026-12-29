#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/QueueCensus.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelLedger.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {
struct DriverTestAccess {
    static void NoteStore(std::uint64_t address, std::span<const std::byte> bytes) {
        Driver::Get().noteLabelStore(address, bytes, 1, 0);
    }
};
}

namespace {

using AgcDriver::DriverDetail::QueueCensusSegment;

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

std::uint32_t Header(std::uint32_t opcode, std::uint32_t words) {
    return (3u << 30u) | ((words - 2u) << 16u) | (opcode << 8u);
}

struct Stream {
    std::vector<std::uint32_t> words;
    std::size_t Add(std::uint32_t opcode, std::uint32_t count) {
        const auto at = words.size();
        words.push_back(Header(opcode, count));
        words.resize(at + count, 0);
        return at;
    }
    std::size_t Draw() { return Add(0x2d, 3); }
    std::size_t Dispatch() { return Add(0x15, 5); }
    std::size_t IndirectDispatch() { return Add(0x16, 3); }
    std::size_t Branch() { return Add(0x22, 5); }
    std::size_t WriteData(const volatile std::uint32_t* address, std::uint32_t value) {
        const auto at = words.size();
        const auto target = reinterpret_cast<std::uintptr_t>(address);
        words.insert(words.end(), {0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(static_cast<std::uint64_t>(target) >> 32u), value});
        return at;
    }
    std::size_t Release(const volatile std::uint32_t* address, std::uint32_t value, std::uint32_t token = 0, bool interrupt = false) {
        const auto at = words.size();
        const auto target = reinterpret_cast<std::uintptr_t>(address);
        words.insert(words.end(), {0xc0064900u, 0u, (address != nullptr ? 1u << 29u : 0u) | (interrupt ? 2u << 24u : 0u), static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(static_cast<std::uint64_t>(target) >> 32u), value, 0u, token});
        return at;
    }
    std::size_t Wait(const volatile std::uint32_t* address, std::uint32_t value) {
        const auto at = words.size();
        const auto target = reinterpret_cast<std::uintptr_t>(address);
        words.insert(words.end(), {0xc0053c00u, 0x13u, static_cast<std::uint32_t>(target), static_cast<std::uint32_t>(static_cast<std::uint64_t>(target) >> 32u), value, 0xffffffffu, 0x19u});
        return at;
    }
    std::size_t Flip() {
        const auto at = words.size();
        words.insert(words.end(), {AgcDriver::FlipPacketHeader, 1u, 0u, 1u, 0u, 0u});
        return at;
    }
    std::size_t Rewind(bool released) {
        const auto at = words.size();
        words.insert(words.end(), {Header(0x59, 2), released ? AgcDriver::Pm4::RewindValid : 0u});
        return at;
    }
};

struct alignas(64) Labels {
    volatile std::uint32_t a = 0;
    std::array<std::uint32_t, 15> gap{};
    volatile std::uint32_t b = 0;
};

Labels labels;
volatile std::uint32_t& labelA = labels.a;
volatile std::uint32_t& labelB = labels.b;
alignas(64) volatile std::uint32_t outside = 0;
std::atomic<bool> pollTriedGpuMutex{false};

void CensusAtRewind() {
    using AgcDriver::DriverDetail::TakeQueueCensus;
    Stream first;
    first.Draw();
    const auto cursor = first.Dispatch();
    first.IndirectDispatch();
    first.WriteData(&labelA, 1);
    first.Wait(&labelB, 2);
    first.Branch();
    first.Rewind(false);

    Stream next;
    next.Draw();
    next.Release(&labelB, 3);
    const auto flip = next.Flip();
    next.Draw();

    std::array<QueueCensusSegment, 2> submitted{{
        {std::make_shared<const std::vector<std::uint32_t>>(first.words), {}, 7, true},
        {std::make_shared<const std::vector<std::uint32_t>>(next.words), {}, 8, false},
    }};
    auto census = TakeQueueCensus(submitted, cursor, {});
    Check(!census.flip && census.rewind && census.behindRewind == 1, "an outstanding continuation blocks access to later submissions");
    Check(census.draws == 0 && census.dispatches == 1 && census.indirectDispatches == 1, "the current cursor excludes previously executed work");
    Check(census.labels.total == 1 && census.labels.first[0].address == reinterpret_cast<std::uintptr_t>(&labelA) &&
          census.labels.first[0].value == 1, "the label address and value read back");
    Check(census.waits.total == 1 && census.waits.first[0].address == reinterpret_cast<std::uintptr_t>(&labelB) &&
          census.waits.first[0].reference == 2 && census.waits.first[0].function == 3, "the wait address, reference and function read back");
    Check(census.branches == 1, "COND_EXEC is counted as a branch");

    census = TakeQueueCensus(std::span(submitted).subspan(1), 0, {});
    Check(census.flip && census.flipSerial == 8 && census.flipOffset == flip, "the next flip is found when the queue enters the continuation");
    Check(census.draws == 1 && census.labels.total == 1, "the census stops at the flip");
}

void CensusRetention() {
    using AgcDriver::DriverDetail::TakeQueueCensus;
    for (const auto count : {8u, 9u, 16u, 17u}) {
        Stream first;
        Stream next;
        std::array<std::size_t, 18> offsets{};
        std::array<std::size_t, 18> waitOffsets{};
        std::array<std::uint64_t, 18> serials{};
        for (std::uint32_t value = 1; value <= count; ++value) {
            auto& stream = value <= 8u ? first : next;
            offsets[value] = stream.WriteData(&labelA, value);
            waitOffsets[value] = stream.Wait(&labelB, value);
            serials[value] = value <= 8u ? 41u : 42u;
        }
        const auto flip = next.Flip();
        next.WriteData(&labelA, 1000u);
        next.Wait(&labelB, 1000u);
        std::array<QueueCensusSegment, 2> submitted{{
            {std::make_shared<const std::vector<std::uint32_t>>(first.words), {}, 41, false},
            {std::make_shared<const std::vector<std::uint32_t>>(next.words), {}, 42, false},
        }};
        const auto census = TakeQueueCensus(submitted, 0, {});
        const auto firstCount = std::min<std::size_t>(count, 8u);
        const auto lastCount = std::min<std::size_t>(count > 8u ? count - 8u : 0u, 8u);
        Check(census.flip && census.flipSerial == 42u && census.flipOffset == flip, "the census identifies the terminating flip");
        Check(census.labels.total == count, "the census retains the label total and stops counting at the flip");
        Check(census.labels.first.size() == firstCount && census.labels.last.size() == lastCount, "the census retains the first and last eight label writes");
        Check(census.waits.total == count, "the census retains the wait total and stops counting at the flip");
        Check(census.waits.first.size() == firstCount && census.waits.last.size() == lastCount, "the census retains the first and last eight waits");
        for (std::size_t i = 0; i < census.labels.first.size(); ++i) {
            const auto& label = census.labels.first[i];
            const auto& wait = census.waits.first[i];
            const auto value = static_cast<std::uint32_t>(i + 1);
            Check(label.value == value && label.serial == serials[value] && label.offset == offsets[value], "a leading label retains its value, segment serial and packet offset");
            Check(wait.reference == value && wait.serial == serials[value] && wait.offset == waitOffsets[value], "a leading wait retains its reference, segment serial and packet offset");
        }
        for (std::size_t i = 0; i < census.labels.last.size(); ++i) {
            const auto value = static_cast<std::uint32_t>(count - census.labels.last.size() + i + 1);
            const auto& label = census.labels.last[i];
            const auto& wait = census.waits.last[i];
            Check(label.value == value && label.serial == serials[value] && label.offset == offsets[value], "a trailing label retains its value, segment serial and packet offset");
            Check(wait.reference == value && wait.serial == serials[value] && wait.offset == waitOffsets[value], "a trailing wait retains its reference, segment serial and packet offset");
        }
    }
}

void CensusFlipKinds() {
    using AgcDriver::DriverDetail::TakeQueueCensus;
    Stream stream;
    stream.Draw();
    const auto reserved = stream.Release(nullptr, 0, 0x04000001u, true);
    stream.Draw();
    const auto tokened = stream.Release(nullptr, 0, 0x04000002u, true);
    QueueCensusSegment segment;
    segment.commands = std::make_shared<const std::vector<std::uint32_t>>(stream.words);
    segment.serial = 3;
    segment.flips = {tokened};
    std::vector<QueueCensusSegment> submitted{segment};
    auto census = TakeQueueCensus(submitted, 0, {});
    Check(census.flip && census.flipOffset == tokened && census.draws == 2, "a reserved flip offset of a submitted segment ends the walk");
    census = TakeQueueCensus(submitted, 0, {0x04000001u});
    Check(census.flip && census.flipOffset == reserved && census.draws == 1, "an EOP release with a pending flip token ends the walk");
    submitted[0].flips.clear();
    census = TakeQueueCensus(submitted, 0, {});
    Check(!census.flip && census.frontierSerial == 3 && census.frontierOffset == stream.words.size() && census.labels.total == 0, "without a flip the frontier is the end of the last segment; interrupt-only releases are not label writes");
    census = TakeQueueCensus({}, 0, {});
    Check(!census.flip && census.segments == 0, "an empty queue has no segments");
}

void Ledger() {
    using namespace AgcDriver::DriverDetail;
    const auto range = ParseLabelLedgerRange("0x10-ff");
    Check(range.has_value() && range->low == 0x10 && range->high == 0xff, "a hex range parses with or without 0x");
    bool threw = false;
    try {
        ParseLabelLedgerRange("20-10");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Check(threw, "a reversed range is refused");
    Check(LabelLedgerEnabled(), "the ledger reads APS5_TRACE_LABEL_RANGE");
    Stream stream;
    stream.Draw();
    const auto inside = stream.WriteData(&labelA, 5);
    stream.WriteData(&outside, 6);
    const auto hits = LedgerScan(stream.words);
    Check(hits.size() == 1 && hits[0].offset == inside && hits[0].value == 5, "only label writes in the range are queued");
    const std::array<std::size_t, 1> flips{3};
    LedgerQueued(0, 11, hits, flips, false);
    LedgerReached(0, 11, inside, std::span(stream.words).subspan(inside, 5));
    LedgerReached(0, 11, inside + 5, std::span(stream.words).subspan(inside + 5, 5));
    labelA = 0;
    const std::uint32_t five = 5;
    LedgerStored(0, reinterpret_cast<std::uintptr_t>(&labelA), std::as_bytes(std::span(&five, 1)));
    LedgerStored(0, reinterpret_cast<std::uintptr_t>(&outside), std::as_bytes(std::span(&five, 1)));
    Check(PollLabelLedger() == 0, "a store not yet in memory is not observed");
    labelA = 5;
    namespace GuestMemory = AgcDriver::GuestMemory;
    const auto savedFlush = GuestMemory::CurrentFlushHook();
    GuestMemory::SetFlushHook([](std::uint64_t address, std::size_t) {
        if (address != reinterpret_cast<std::uintptr_t>(&labelA)) return;
        std::unique_lock gpu(GuestMemory::GpuMutex(), std::try_to_lock);
        if (!gpu.owns_lock()) pollTriedGpuMutex.store(true, std::memory_order_relaxed);
    });
    std::size_t observed = 0;
    {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        std::jthread poll([&] { observed = PollLabelLedger(); });
    }
    GuestMemory::SetFlushHook(savedFlush);
    Check(!pollTriedGpuMutex.load(std::memory_order_relaxed), "polling a label must not enter the flush hook while a writer holds the GPU mutex");
    Check(observed == 1, "the store is observed once memory holds its value");
    Check(PollLabelLedger() == 0, "an observed store is observed once");
    LedgerFlip("test flip %u", 1u);
    const auto totals = LabelLedgerCounts();
    Check(totals.queued == 1 && totals.reached == 1 && totals.stored == 1 && totals.observed == 1, "each phase is recorded once for the label in the range");
    Check(totals.flips == 2, "the queued flip and the flip line are counted");
    const std::array<std::uint32_t, 17> wide{five};
    DriverTestAccess::NoteStore(reinterpret_cast<std::uintptr_t>(&labelA), std::as_bytes(std::span(wide)));
    Check(PollLabelLedger() == 1, "the ledger observes a store larger than the label history limit");
    const auto afterWide = LabelLedgerCounts();
    Check(afterWide.stored == totals.stored + 1 && afterWide.observed == totals.observed + 1, "the wide store contributes both ledger phases");
}

}

int main() {
    char range[64];
    const auto low = reinterpret_cast<std::uintptr_t>(&labels);
    const auto high = low + sizeof(Labels) - 1;
    std::snprintf(range, sizeof(range), "%llx-%llx", static_cast<unsigned long long>(low), static_cast<unsigned long long>(high));
#ifdef _WIN32
    _putenv_s("APS5_TRACE_LABEL_RANGE", range);
#else
    setenv("APS5_TRACE_LABEL_RANGE", range, 1);
#endif
    CensusAtRewind();
    CensusRetention();
    CensusFlipKinds();
    if (reinterpret_cast<std::uintptr_t>(&outside) >= low && reinterpret_cast<std::uintptr_t>(&outside) <= high) {
        std::fprintf(stderr, "FAIL: the out-of-range label landed inside the range\n");
        return 1;
    }
    Ledger();
    if (failures != 0) {
        std::fprintf(stderr, "%d queue census check(s) failed\n", failures);
        return 1;
    }
    std::printf("queue census tests passed\n");
    return 0;
}

#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELLEDGER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELLEDGER_HPP

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace AgcDriver::DriverDetail {

inline constexpr std::uint32_t LabelLedgerLinesPerSecond = 400;
inline constexpr std::size_t LabelLedgerWatches = 256;

struct LabelLedgerRange {
    std::uint64_t low;
    std::uint64_t high;
};

std::optional<LabelLedgerRange> ParseLabelLedgerRange(const char* text);
std::optional<LabelLedgerRange> LabelLedgerBounds();
inline bool LabelLedgerEnabled() { return LabelLedgerBounds().has_value(); }

struct LabelLedgerHit {
    std::size_t offset;
    std::uint32_t opcode;
    std::uint64_t address;
    std::uint64_t value;
};

struct LabelLedgerTotals {
    std::uint64_t queued = 0;
    std::uint64_t reached = 0;
    std::uint64_t stored = 0;
    std::uint64_t observed = 0;
    std::uint64_t flips = 0;
    std::uint64_t suppressed = 0;
};

LabelLedgerTotals LabelLedgerCounts();
std::vector<LabelLedgerHit> LedgerScan(std::span<const std::uint32_t> commands);
void LedgerQueued(std::uint32_t queue, std::uint64_t serial, std::span<const LabelLedgerHit> hits, std::span<const std::size_t> flips, bool tail);
void LedgerReached(std::uint32_t queue, std::uint64_t serial, std::size_t offset, std::span<const std::uint32_t> packet);
void LedgerStored(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes);
std::size_t PollLabelLedger();
[[gnu::format(printf, 1, 2)]] void LedgerFlip(const char* format, ...);

}

#endif

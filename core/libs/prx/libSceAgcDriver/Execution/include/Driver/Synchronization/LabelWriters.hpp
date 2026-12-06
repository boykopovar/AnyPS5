#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELWRITERS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELWRITERS_HPP

#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace AgcDriver::DriverDetail {

struct LabelWriter {
    std::uint64_t address = 0;
    std::uint32_t value = 0;
    std::uint32_t queue = 0;
    std::chrono::steady_clock::time_point time{};
};

class LabelWriters {
public:
    static constexpr std::size_t Ways = 8;
    static constexpr std::size_t Sets = 1024;
    static std::size_t SetOf(std::uint64_t address);
    void Note(std::uint64_t address, std::span<const std::byte> bytes, std::uint32_t queue);
    std::optional<LabelWriter> Find(std::uint64_t address) const;
    std::uint64_t Evictions() const { return evictions.load(std::memory_order_relaxed); }

private:
    struct Slot {
        LabelWriter writer;
        std::uint64_t written = 0;
    };

    mutable AgcDriver::Mutex mutex;
    std::array<std::array<Slot, Ways>, Sets> sets{};
    std::uint64_t clock = 0;
    std::atomic<std::uint64_t> evictions{0};
};

LabelWriters* TracedLabelWriters();

}

#endif

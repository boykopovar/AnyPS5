#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelWriters.hpp"
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace AgcDriver::DriverDetail {

std::size_t LabelWriters::SetOf(std::uint64_t address) {
    return static_cast<std::size_t>(((address >> 2u) * 0x9e3779b97f4a7c15ull) >> 54u);
}

void LabelWriters::Note(std::uint64_t address, std::span<const std::byte> bytes, std::uint32_t queue) {
    const std::lock_guard lock(mutex);
    const auto now = std::chrono::steady_clock::now();
    for (std::size_t word = 0; word < bytes.size() / sizeof(std::uint32_t); ++word) {
        const auto offset = word * sizeof(std::uint32_t);
        const auto target = address + offset;
        auto& set = sets[SetOf(target)];
        auto* chosen = &set.front();
        for (auto& slot : set) {
            if (slot.written != 0 && slot.writer.address == target) {
                chosen = &slot;
                break;
            }
            if (slot.written < chosen->written) chosen = &slot;
        }
        if (chosen->written != 0 && chosen->writer.address != target) evictions.fetch_add(1, std::memory_order_relaxed);
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        chosen->writer = {target, value, queue, now};
        chosen->written = ++clock;
    }
}

std::optional<LabelWriter> LabelWriters::Find(std::uint64_t address) const {
    const std::lock_guard lock(mutex);
    for (const auto& slot : sets[SetOf(address)]) {
        if (slot.written != 0 && slot.writer.address == address) return slot.writer;
    }
    return std::nullopt;
}

LabelWriters* TracedLabelWriters() {
    static const bool enabled = std::getenv("APS5_TRACE_FRAME_WAITS") != nullptr;
    if (!enabled) return nullptr;
    static auto* const writers = new LabelWriters;
    return writers;
}

}

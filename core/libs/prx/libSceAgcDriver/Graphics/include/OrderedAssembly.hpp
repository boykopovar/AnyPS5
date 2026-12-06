#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_ORDEREDASSEMBLY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_ORDEREDASSEMBLY_HPP

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <utility>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

namespace AgcDriver::Graphics {

template<typename T>
class OrderedAssembly {
public:
    static constexpr std::size_t InlineSlots = 64;

    ~OrderedAssembly() {
        while (activeSubmitters.load(std::memory_order_acquire) != 0) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
            _mm_pause();
#endif
        }
    }

    std::uint64_t Reserve() { return next.fetch_add(1, std::memory_order_relaxed); }

    void Submit(std::uint64_t sequence, T result) {
        activeSubmitters.fetch_add(1, std::memory_order_acq_rel);
        if (sequence < InlineSlots) {
            auto& slot = slots[static_cast<std::size_t>(sequence)];
            slot.value = std::move(result);
            slot.ready.store(true, std::memory_order_seq_cst);
            if (waiters.load(std::memory_order_seq_cst) != 0) {
                std::lock_guard lock(mutex);
                cv.notify_all();
            }
            activeSubmitters.fetch_sub(1, std::memory_order_release);
            return;
        }
        {
            std::lock_guard lock(mutex);
            overflow.emplace(sequence, std::move(result));
            cv.notify_all();
        }
        activeSubmitters.fetch_sub(1, std::memory_order_release);
    }

    T Take(std::uint64_t sequence) {
        if (sequence < InlineSlots) {
            auto& slot = slots[static_cast<std::size_t>(sequence)];
            for (std::uint32_t spin = 0; spin < 4096u; ++spin) {
                if (slot.ready.load(std::memory_order_acquire)) return std::move(slot.value);
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                _mm_pause();
#endif
            }
            waiters.fetch_add(1, std::memory_order_seq_cst);
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return slot.ready.load(std::memory_order_acquire); });
            }
            waiters.fetch_sub(1, std::memory_order_release);
            return std::move(slot.value);
        }
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return overflow.find(sequence) != overflow.end(); });
        auto node = overflow.extract(sequence);
        return std::move(node.mapped());
    }

    bool Ready(std::uint64_t sequence) const {
        if (sequence < InlineSlots) return slots[static_cast<std::size_t>(sequence)].ready.load(std::memory_order_acquire);
        std::lock_guard lock(mutex);
        return overflow.find(sequence) != overflow.end();
    }

private:
    struct Slot {
        T value{};
        std::atomic<bool> ready{false};
    };
    std::array<Slot, InlineSlots> slots{};
    mutable std::mutex mutex;
    std::condition_variable cv;
    std::atomic<std::uint32_t> waiters{0};
    std::atomic<std::uint32_t> activeSubmitters{0};
    std::atomic<std::uint64_t> next{0};
    std::unordered_map<std::uint64_t, T> overflow;
};

}

#endif
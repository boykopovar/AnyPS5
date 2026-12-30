#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_ARMINGENDS_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_ARMINGENDS_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace GuestArena {

class ArmingEnds {
public:
    using Sink = void (*)(std::uintptr_t begin, std::uintptr_t end) noexcept;

    static Sink SetSink(Sink value) { return sink.exchange(value, std::memory_order_acq_rel); }
    static void Await(std::ptrdiff_t change) { waiting.fetch_add(change); }
    static bool Awaited() noexcept { return waiting.load() > 0; }

    static void Note(std::uintptr_t begin, std::uintptr_t end) noexcept {
        if (begin >= end || !Awaited()) return;
        if (const auto target = sink.load(std::memory_order_acquire)) target(begin, end);
    }

private:
    static inline std::atomic<Sink> sink{nullptr};
    static inline std::atomic<std::ptrdiff_t> waiting{0};
};

}

#endif

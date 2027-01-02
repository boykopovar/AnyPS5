#pragma once

#include <cstdint>
#include <optional>
#include <utility>

void EndThreadSignals();
extern "C" std::int64_t PinThreadSignals_nid_no_patch();
extern "C" void UnpinThreadSignals_nid_no_patch(std::int64_t thread);

class ThreadSignalsPin {
public:
    ThreadSignalsPin() = default;
    ThreadSignalsPin(ThreadSignalsPin&& other) noexcept : thread(std::exchange(other.thread, std::nullopt)) {}
    ThreadSignalsPin& operator=(ThreadSignalsPin&& other) noexcept {
        std::swap(thread, other.thread);
        return *this;
    }
    ~ThreadSignalsPin() { Release(); }

    void HoldCurrentThread() {
        const auto previous = std::exchange(thread, PinThreadSignals_nid_no_patch());
        if (previous) UnpinThreadSignals_nid_no_patch(*previous);
    }

    void Release() {
        if (const auto held = std::exchange(thread, std::nullopt)) UnpinThreadSignals_nid_no_patch(*held);
    }

private:
    std::optional<std::int64_t> thread;
};

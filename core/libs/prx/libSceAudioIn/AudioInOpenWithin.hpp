#pragma once

#include "prx/libc/include/HostThread.hpp"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

namespace audioin::detail {

struct OpenWithinResult {
    std::uint32_t device = 0;
    bool timedOut = false;
    bool failed = false;
};

template <typename TOpen, typename TClose, typename TAbandoned = void (*)(), typename TSettled = void (*)()>
OpenWithinResult openWithin(std::chrono::milliseconds limit, TOpen open, TClose close, TAbandoned abandoned = +[] {},
                            TSettled settled = +[] {}) {
    struct State {
        std::mutex mutex;
        std::condition_variable done;
        bool finished = false;
        bool abandoned = false;
        bool failed = false;
        std::uint32_t device = 0;
    };
    auto state = std::make_shared<State>();
    Libc::StartDetachedHostThread([state, open = std::move(open), close = std::move(close), settled = std::move(settled)]() mutable {
        std::uint32_t device = 0;
        bool failed = false;
        try {
            device = open();
        } catch (...) {
            failed = true;
        }
        std::lock_guard lock(state->mutex);
        if (state->abandoned) {
            if (device != 0) close(device);
            settled();
            return;
        }
        state->device = device;
        state->failed = failed;
        state->finished = true;
        state->done.notify_all();
    });
    std::unique_lock lock(state->mutex);
    if (!state->done.wait_for(lock, limit, [&state] { return state->finished; })) {
        state->abandoned = true;
        abandoned();
        return {0, true};
    }
    return {state->device, false, state->failed};
}

}

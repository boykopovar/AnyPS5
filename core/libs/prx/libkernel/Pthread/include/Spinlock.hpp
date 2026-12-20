#pragma once

#include <atomic>
#include <thread>

struct PthreadSpinlockPrivate {
    std::atomic<std::thread::id> owner{};
};

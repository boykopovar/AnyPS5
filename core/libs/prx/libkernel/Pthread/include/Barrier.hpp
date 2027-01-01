#pragma once

#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <cstdint>
#include <mutex>
#include <string>

struct PthreadBarrierPrivate {
    std::mutex mutex;
    TimedWait::Condition changed;
    unsigned count;
    unsigned arrived = 0;
    unsigned active = 0;
    std::uint64_t generation = 0;
    std::string name;
    bool named = false;
};

struct PthreadBarrierattrPrivate {
    int pshared = 0;
};

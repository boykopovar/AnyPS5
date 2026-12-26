#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

struct PthreadBarrierPrivate {
    std::mutex mutex;
    std::condition_variable changed;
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

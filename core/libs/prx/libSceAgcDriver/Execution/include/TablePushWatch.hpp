#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TABLEPUSHWATCH_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_TABLEPUSHWATCH_HPP

#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include <cstdint>
#include <limits>
#include <mutex>
#include <unordered_map>

namespace AgcDriver {

class TablePushWatch {
public:
    static constexpr std::uint64_t Deferred = std::numeric_limits<std::uint64_t>::max();

    explicit TablePushWatch(PushPages& pages);

    std::uint64_t Watch(std::uint64_t address, std::uint64_t bytes);
    bool Unchanged(std::uint64_t address, std::uint64_t bytes, std::uint64_t token);

private:
    struct Marked {
        std::uint64_t epoch = 0;
        std::uint16_t pages = 0;
    };

    void drain();

    std::mutex mutex;
    PushPages& pages;
    PushSubscription subscription;
    std::unordered_map<std::uint64_t, Marked> blocks;
    std::uint64_t epoch = 0;
    std::uint64_t floor = 0;
    std::uint64_t seenLayout;
};

}

#endif

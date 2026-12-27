#pragma once

#include "prx/libc/include/PrimedSharedMutex.hpp"
#include <shared_mutex>

namespace Icu {

inline PrimedSharedMutex hostCurrencyRegistryMutex;

[[nodiscard]] inline std::shared_lock<std::shared_mutex> KeepCurrencyRegistrations() {
    return std::shared_lock<std::shared_mutex>(hostCurrencyRegistryMutex);
}

}

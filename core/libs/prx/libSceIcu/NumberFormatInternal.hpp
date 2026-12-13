#pragma once
#include <memory>
#include <mutex>

namespace Icu {

struct NumberFormatLock {
    std::shared_ptr<void> owner;
    std::unique_lock<std::mutex> lock;
    const void* handle = nullptr;
};

NumberFormatLock AcquireNumberFormat(const void* fmt);

}

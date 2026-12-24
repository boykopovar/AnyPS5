#pragma once
#include "prx/libSceIcu/FieldPositionIterator.hpp"
#include <cstdint>
#include <memory>
#include <mutex>

namespace Icu {

struct FieldPositionIteratorLock {
    std::shared_ptr<void> owner;
    std::unique_lock<std::mutex> lock;
};

struct StagingFieldPositionIterator {
    void* native = nullptr;
    StagingFieldPositionIterator() = default;
    ~StagingFieldPositionIterator();
    StagingFieldPositionIterator(const StagingFieldPositionIterator&) = delete;
    StagingFieldPositionIterator& operator=(const StagingFieldPositionIterator&) = delete;
    StagingFieldPositionIterator(StagingFieldPositionIterator&& other) noexcept;
    StagingFieldPositionIterator& operator=(StagingFieldPositionIterator&& other) noexcept;
    void Reset(void* replacement = nullptr) noexcept;
};

FieldPositionIteratorLock AcquireFieldPositionIterator(UFieldPositionIterator* fpositer, const char* caller);
StagingFieldPositionIterator CreateStagingFieldPositionIterator(std::int32_t* status);
void CommitFieldPositionIterator(FieldPositionIteratorLock& locked, StagingFieldPositionIterator& staging) noexcept;

}

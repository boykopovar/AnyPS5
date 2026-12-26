#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>

namespace NKWebKit::BmallocAbi {

struct PerProcessData {
    const char* disambiguator;
    void* memory;
    std::size_t size;
    std::size_t alignment;
};

struct PerProcessData613 {
    PerProcessData data;
    void* mutex;
    alignas(8) bool mutexCreated;
    alignas(8) bool isInitialized;
    PerProcessData613* next;
};

struct PerProcessData616 {
    PerProcessData data;
    void* mutex;
    bool isInitialized;
    PerProcessData616* next;
};

static_assert(sizeof(PerProcessData) == 32);
static_assert(offsetof(PerProcessData, memory) == 8);
static_assert(offsetof(PerProcessData, size) == 16);
static_assert(offsetof(PerProcessData, alignment) == 24);
static_assert(sizeof(PerProcessData613) == 64);
static_assert(offsetof(PerProcessData613, mutex) == 32);
static_assert(offsetof(PerProcessData613, mutexCreated) == 40);
static_assert(offsetof(PerProcessData613, isInitialized) == 48);
static_assert(offsetof(PerProcessData613, next) == 56);
static_assert(sizeof(PerProcessData616) == 56);
static_assert(offsetof(PerProcessData616, mutex) == 32);
static_assert(offsetof(PerProcessData616, isInitialized) == 40);
static_assert(offsetof(PerProcessData616, next) == 48);

}  // namespace NKWebKit::BmallocAbi

extern "C" {

NKWebKit::BmallocAbi::PerProcessData* APS5_VABI _ZN7bmalloc17getPerProcessDataEjPKcmm(unsigned hash, const char* disambiguator, std::size_t size, std::size_t alignment);

}

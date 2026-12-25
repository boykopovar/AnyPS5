#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>

namespace NKWebKit::BmallocAbi {

struct Mutex {
    void* handle;
    bool created;
};

struct PerProcessData {
    const char* disambiguator;
    void* memory;
    std::size_t size;
    std::size_t alignment;
    Mutex mutex;
    bool isInitialized;
    PerProcessData* next;
};

static_assert(sizeof(Mutex) == 16);
static_assert(offsetof(Mutex, created) == 8);
static_assert(sizeof(PerProcessData) == 64);
static_assert(offsetof(PerProcessData, memory) == 8);
static_assert(offsetof(PerProcessData, size) == 16);
static_assert(offsetof(PerProcessData, alignment) == 24);
static_assert(offsetof(PerProcessData, mutex) == 32);
static_assert(offsetof(PerProcessData, isInitialized) == 48);
static_assert(offsetof(PerProcessData, next) == 56);

}  // namespace NKWebKit::BmallocAbi

extern "C" {

NKWebKit::BmallocAbi::PerProcessData* APS5_VABI _ZN7bmalloc17getPerProcessDataEjPKcmm(unsigned hash, const char* disambiguator, std::size_t size, std::size_t alignment);

}

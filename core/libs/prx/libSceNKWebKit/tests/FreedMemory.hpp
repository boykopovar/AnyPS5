#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <array>
#include <cstddef>
#include <cstring>

inline void FillFreedMemory() {
    for (std::size_t size = 16; size <= 160; size += 8) {
        std::array<void*, 32> blocks;
        for (void*& block : blocks) block = std::memset(_ZN3WTF10fastMallocEm(size), 0xAA, size);
        for (void* block : blocks) _ZN3WTF8fastFreeEPv(block);
    }
}

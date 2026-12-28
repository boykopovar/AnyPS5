#pragma once

#include "LibraryHeap.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <span>
#include <vector>

namespace NKWebKitTest {

#ifdef _WIN32

constexpr bool CanKeepFreedLibraryBlocks = true;

struct FreedBlock {
    std::span<std::byte> bytes;
    std::byte value;
};

inline std::mutex freedBlocksMutex;
inline std::vector<FreedBlock> freedBlocks;
inline std::byte freedByte;
inline void (*libraryDelete)(void*, std::size_t);

inline void KeepFreedBlock(void* pointer, std::size_t size) {
    if (!pointer) return;
    const std::lock_guard lock(freedBlocksMutex);
    std::memset(pointer, std::to_integer<int>(freedByte), size);
    freedBlocks.push_back({{static_cast<std::byte*>(pointer), size}, freedByte});
}

inline bool KeepFreedLibraryBlocks() {
    return InspectorTest::ReplaceLibraryImport("_ZdlPvy", &KeepFreedBlock, libraryDelete);
}

inline void FillFreedLibraryBlocksWith(std::byte value) {
    const std::lock_guard lock(freedBlocksMutex);
    freedByte = value;
}

inline bool AreFreedLibraryBlocksUntouched() {
    const std::lock_guard lock(freedBlocksMutex);
    return !freedBlocks.empty() && std::ranges::all_of(freedBlocks, [](const FreedBlock& block) {
        return std::ranges::all_of(block.bytes, [&](std::byte value) { return value == block.value; });
    });
}

#else

constexpr bool CanKeepFreedLibraryBlocks = false;

inline bool KeepFreedLibraryBlocks() { return false; }
inline void FillFreedLibraryBlocksWith(std::byte) {}
inline bool AreFreedLibraryBlocksUntouched() { return false; }

#endif

}  // namespace NKWebKitTest

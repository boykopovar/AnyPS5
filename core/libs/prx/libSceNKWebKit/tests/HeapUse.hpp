#pragma once

#include <cstddef>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#if defined(__SANITIZE_ADDRESS__)
#define HEAP_USE_ADDRESS_SANITIZER
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HEAP_USE_ADDRESS_SANITIZER
#endif
#endif

#ifdef HEAP_USE_ADDRESS_SANITIZER
std::size_t SanitizerHeapBytes() asm("__sanitizer_get_current_allocated_bytes");
#endif

inline std::size_t LiveHeapBytes() {
#if defined(HEAP_USE_ADDRESS_SANITIZER)
    return SanitizerHeapBytes();
#elif defined(_WIN32)
    _HEAPINFO entry{};
    std::size_t bytes = 0;
    while (_heapwalk(&entry) == _HEAPOK) {
        if (entry._useflag == _USEDENTRY) bytes += entry._size;
    }
    return bytes;
#elif defined(__APPLE__)
    malloc_statistics_t statistics{};
    malloc_zone_statistics(nullptr, &statistics);
    return statistics.size_in_use;
#else
    const auto use = mallinfo2();
    return use.uordblks + use.hblkhd;
#endif
}

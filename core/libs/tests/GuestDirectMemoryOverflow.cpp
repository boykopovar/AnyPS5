#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Direct memory overflow check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

int main() {
    constexpr std::int64_t page = PS5_PAGE_SIZE;
    const auto size = static_cast<std::int64_t>(sceKernelGetDirectMemorySize());
    Require(size == static_cast<std::int64_t>(DIRECT_MEMORY_SIZE - DIRECT_MEMORY_OVERFLOW_SIZE));

    std::int64_t phys = -7;
    Require(sceKernelAllocateDirectMemory(size - page, INT64_MAX, 2 * page, 0, 0, &phys) == SCE_KERNEL_ERROR_EAGAIN && phys == -7);
    std::int64_t freeStart = -7;
    std::size_t freeSize = 0;
    Require(sceKernelAvailableDirectMemorySize(0, INT64_MAX, 0, &freeStart, &freeSize) == 0 && freeStart + static_cast<std::int64_t>(freeSize) == size);

    Require(sceKernelAllocateDirectMemory(0, size, page, 0, 0, &phys) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);

    phys = -7;
    Require(sceKernelAllocateDirectMemory(size - 2 * page, size - page, 2 * page, 0, 0, &phys) == SCE_KERNEL_ERROR_EAGAIN && phys == -7);
    Require(sceKernelAllocateDirectMemory(size - page, INT64_MAX, (256 << 20) + page, 0, 0, &phys) == SCE_KERNEL_ERROR_EAGAIN && phys == -7);
    Require(sceKernelAllocateDirectMemory(static_cast<std::int64_t>(DIRECT_MEMORY_SIZE), INT64_MAX, page, 0, 0, &phys) == SCE_KERNEL_ERROR_EAGAIN && phys == -7);
    Require(sceKernelAllocateDirectMemory(size - page, size, 2 * page, 0, 0, &phys) == 0 && phys == size - page);
    Require(sceKernelAllocateDirectMemory(size, size + page, page, 0, 0, &phys) == SCE_KERNEL_ERROR_EAGAIN && phys == size - page);
    Require(sceKernelAvailableDirectMemorySize(0, INT64_MAX, 0, &freeStart, &freeSize) == 0 && freeStart + static_cast<std::int64_t>(freeSize) <= size - page);
    Require(sceKernelReleaseDirectMemory(phys, 2 * page) == 0);
    return 0;
}

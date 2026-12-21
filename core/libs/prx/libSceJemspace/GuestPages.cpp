#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>

extern "C" {

bool JemspaceUnmapPages_nid_no_patch(void* address, std::size_t bytes) {
    const int result = sceKernelMunmap(reinterpret_cast<std::uintptr_t>(address), bytes);
    if (result != 0) {
        std::fprintf(stderr, "Jemspace page unmap failed: 0x%x\n", static_cast<unsigned>(result));
    }
    return result != 0;
}

void* JemspaceMapPages_nid_no_patch(void* address, std::size_t bytes, std::size_t alignment, bool committed) {
    void* reserved = nullptr;
    if (!address && alignment > 16384 &&
        (sceKernelReserveVirtualRange(&reserved, bytes, 0, alignment) != 0 || !reserved)) {
        return nullptr;
    }

    void* expected = address ? address : reserved;
    const int flags = address ? 0x5012 : reserved ? 0x1012 : 0x1002;
    void* mapped = mmap_nid_postfix(expected, bytes, committed ? 3 : 0, flags, -1, 0);
    if (mapped && mapped != reinterpret_cast<void*>(-1)) {
        if (!expected || mapped == expected) {
            return mapped;
        }
        JemspaceUnmapPages_nid_no_patch(mapped, bytes);
    }
    if (reserved) {
        JemspaceUnmapPages_nid_no_patch(reserved, bytes);
    }
    return nullptr;
}

bool JemspaceSetPages_nid_no_patch(void* address, std::size_t bytes, bool committed) {
    void* mapped = mmap_nid_postfix(address, bytes, committed ? 3 : 0, 0x1012, -1, 0);
    if (mapped == reinterpret_cast<void*>(-1)) {
        return true;
    }
    if (mapped != address) {
        JemspaceUnmapPages_nid_no_patch(mapped, bytes);
        return true;
    }
    sceKernelSetVirtualRangeName(address, bytes, "jemalloc page");
    return false;
}

bool JemspacePurgePages_nid_no_patch(void* address, std::size_t bytes) {
    return madvise_nid_postfix(address, bytes, 5) != 0;
}
}

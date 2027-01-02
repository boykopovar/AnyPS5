#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>

extern "C" void* APS5_VABI _ZNSt3__15alignEmmRPvRm_nid_postfix(std::uint64_t alignment, std::uint64_t size, void** pointer, std::uint64_t* space) {
    void* start = nullptr;
    std::uint64_t available = 0;
    if (!GuestCopyIn_nid_no_patch(&available, space, sizeof(available))) GuestFault_nid_no_patch(__func__);
    if (size > available) return nullptr;
    if (!GuestCopyIn_nid_no_patch(&start, pointer, sizeof(start))) GuestFault_nid_no_patch(__func__);
    const auto address = reinterpret_cast<std::uintptr_t>(start);
    const auto aligned = (address + (alignment - 1)) & (0 - alignment);
    const auto skipped = aligned - address;
    if (skipped > available - size) return nullptr;
    void* const result = reinterpret_cast<void*>(static_cast<std::uintptr_t>(aligned));
    available -= skipped;
    if (!GuestCopyOut_nid_no_patch(pointer, &result, sizeof(result)) || !GuestCopyOut_nid_no_patch(space, &available, sizeof(available))) {
        GuestFault_nid_no_patch(__func__);
    }
    return result;
}

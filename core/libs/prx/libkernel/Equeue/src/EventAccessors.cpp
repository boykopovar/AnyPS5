#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <stdexcept>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"

template <typename TMember>
static TMember requireMember(const KernelEvent* ev, std::size_t offset, const char* caller) {
    if (ev == nullptr) {
        throw std::runtime_error(std::string(caller) + ": null event");
    }
    TMember copy{};
    const int savedErrno = errno;
    const auto* source = reinterpret_cast<const unsigned char*>(ev) + offset;
    const bool copied = GuestCopyIn_nid_no_patch(&copy, source, sizeof(copy));
    errno = savedErrno;
    if (!copied) {
        GuestFault_nid_no_patch(caller);
    }
    return copy;
}

extern "C" {

intptr_t APS5_VABI sceKernelGetEventData(const KernelEvent* ev) {
    return requireMember<std::intptr_t>(ev, offsetof(KernelEvent, data), __func__);
}

int APS5_VABI sceKernelGetEventError(const KernelEvent* ev) {
    const auto fflags = requireMember<std::uint32_t>(ev, offsetof(KernelEvent, fflags), __func__);
    if (fflags == 0) {
        return 0;
    }
    return static_cast<int>(0x80020000u + fflags);
}

intptr_t APS5_VABI sceKernelGetEventFflags(const KernelEvent* ev) {
    return static_cast<intptr_t>(requireMember<std::uint32_t>(ev, offsetof(KernelEvent, fflags), __func__));
}

int APS5_VABI sceKernelGetEventFilter(const KernelEvent* ev) {
    return requireMember<std::int16_t>(ev, offsetof(KernelEvent, filter), __func__);
}

uintptr_t APS5_VABI sceKernelGetEventId(const KernelEvent* ev) {
    return requireMember<std::uintptr_t>(ev, offsetof(KernelEvent, ident), __func__);
}

void* APS5_VABI sceKernelGetEventUserData(const KernelEvent* ev) {
    return requireMember<void*>(ev, offsetof(KernelEvent, udata), __func__);
}

}

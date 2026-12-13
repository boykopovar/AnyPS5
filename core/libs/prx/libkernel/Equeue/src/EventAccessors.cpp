#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <stdexcept>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"

static KernelEvent requireEvent(const KernelEvent* ev, const char* caller) {
    if (ev == nullptr) {
        throw std::runtime_error(std::string(caller) + ": null event");
    }
    KernelEvent event{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&event, ev, sizeof(event));
    errno = savedErrno;
    if (!copied) {
        throw std::runtime_error(std::string(caller) + ": unreadable event");
    }
    return event;
}

extern "C" {

intptr_t APS5_VABI sceKernelGetEventData(const KernelEvent* ev) {
    return requireEvent(ev, __func__).data;
}

int APS5_VABI sceKernelGetEventError(const KernelEvent* ev) {
    const KernelEvent event = requireEvent(ev, __func__);
    if (event.fflags == 0) {
        return 0;
    }
    return static_cast<int>(0x80020000u + static_cast<std::uint32_t>(event.fflags));
}

intptr_t APS5_VABI sceKernelGetEventFflags(const KernelEvent* ev) {
    return static_cast<intptr_t>(requireEvent(ev, __func__).fflags);
}

int APS5_VABI sceKernelGetEventFilter(const KernelEvent* ev) {
    return requireEvent(ev, __func__).filter;
}

uintptr_t APS5_VABI sceKernelGetEventId(const KernelEvent* ev) {
    return requireEvent(ev, __func__).ident;
}

void* APS5_VABI sceKernelGetEventUserData(const KernelEvent* ev) {
    return requireEvent(ev, __func__).udata;
}

}

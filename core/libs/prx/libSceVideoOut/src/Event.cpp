#include "prx/libSceVideoOut/include/Event.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <cerrno>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"

std::uintptr_t VideoOutEventIdent(int eventKind, int handle) {
    const auto kernelEvent = [eventKind]() -> std::uint16_t {
        switch (eventKind) {
        case VIDEO_OUT_EVENT_FLIP: return VIDEO_OUT_KERNEL_EVENT_FLIP;
        case VIDEO_OUT_EVENT_VBLANK: return VIDEO_OUT_KERNEL_EVENT_VBLANK;
        case VIDEO_OUT_EVENT_PRE_VBLANK_START: return VIDEO_OUT_KERNEL_EVENT_PRE_VBLANK_START;
        case VIDEO_OUT_EVENT_SET_MODE: return VIDEO_OUT_KERNEL_EVENT_SET_MODE;
        case VIDEO_OUT_EVENT_DISPLAY_POSITION: return VIDEO_OUT_KERNEL_EVENT_DISPLAY_POSITION;
        case VIDEO_OUT_EVENT_VRR_STATUS: return VIDEO_OUT_KERNEL_EVENT_VRR_STATUS;
        default: throw std::runtime_error("VideoOutEventIdent: unknown event kind");
        }
    }();
    return static_cast<std::uintptr_t>(kernelEvent) << 48u | static_cast<std::uintptr_t>(static_cast<std::uint8_t>(handle)) << 40u;
}

static std::vector<EventRegistration>* getEventList(VideoOutConfig& cfg, int16_t eventKind) {
    if (eventKind == VIDEO_OUT_EVENT_FLIP) return &cfg.flipEvents;
    if (eventKind == VIDEO_OUT_EVENT_VBLANK) return &cfg.vblankEvents;
    if (eventKind == VIDEO_OUT_EVENT_PRE_VBLANK_START) return &cfg.preVblankEvents;
    if (eventKind == VIDEO_OUT_EVENT_SET_MODE) return &cfg.outputModeEvents;
    if (eventKind == VIDEO_OUT_EVENT_VRR_STATUS) return &cfg.vrrStatusEvents;
    throw std::runtime_error("getEventList: unknown event kind");
}

static int registerVideoOutEvent(int handle, KernelEqueue eq, int16_t eventKind, void* udata, bool firmwareCodes = false, bool mainBusOnly = false) {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (cfg == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_HANDLE");
    }
    if (mainBusOnly && cfg->busType != VIDEO_OUT_BUS_TYPE_MAIN) return VIDEO_OUT_ERROR_NOT_MAIN_BUS;
    if (eq == 0 || !EqueuePin_nid_postfix(eq)) {
        if (firmwareCodes) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE");
    }
    std::unique_lock lock(cfg->mutex);
    cfg->Check();
    auto* registrations = getEventList(*cfg, eventKind);
    const auto existing = std::find_if(registrations->begin(), registrations->end(), [eq](const auto& item) { return item.eq == eq; });
    const bool replace = existing != registrations->end();
    if (!replace) registrations->reserve(registrations->size() + 1);
    KernelEqueueEvent event{};
    event.event.ident = VideoOutEventIdent(eventKind, handle);
    event.event.filter = EVFILT_VIDEO_OUT;
    event.event.flags = EV_CLEAR;
    event.event.udata = udata;
    if (eventKind == VIDEO_OUT_EVENT_SET_MODE) {
        event.triggered = true;
        event.event.fflags = 1;
        event.event.data = static_cast<intptr_t>((cfg->outputMode << 16u) | (1u << 12u));
    }
    event.filter.triggerFunc = [](KernelEqueueEvent* e, void* data) {
        const uint64_t old = static_cast<uint64_t>(e->event.data);
        uint64_t counter = (old >> 12u) & 0xfu;
        if (counter != 0xfu) {
            counter++;
        }
        const uint64_t tsc = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count()
        ) & 0xfffu;
        const uint64_t payload = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data));
        const uint64_t newData = tsc | (counter << 12u) | ((payload & 0x0000ffffffffffffULL) << 16u);
        KernelEvent triggered = e->event;
        triggered.fflags = triggered.fflags < 0xfu ? triggered.fflags + 1u : triggered.fflags;
        triggered.data = static_cast<intptr_t>(newData);
        if (e->triggered) {
            e->pendingEvents.push_back(triggered);
        } else {
            e->event = triggered;
            e->triggered = true;
        }
    };
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        e->triggered = false;
        e->event.fflags = 0;
        e->event.data = 0;
    };
    const int result = EqueueAddEvent_nid_postfix(eq, event);
    if (result == SCE_KERNEL_ERROR_EBADF) {
        if (firmwareCodes) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE");
    }
    if (result != EQUEUE_OK) throw std::runtime_error("VideoOut: event registration failed");
    EventRegistration reg;
    reg.eq = eq;
    reg.generation = cfg->generation;
    if (replace) *existing = reg;
    else registrations->push_back(reg);
    return result;
}

static int deleteVideoOutEvent(int handle, KernelEqueue eq, int16_t eventKind, bool firmwareCodes = false, bool mainBusOnly = false) {
    if (!VideoOutDriver::Get().HasConfig(handle)) return VIDEO_OUT_ERROR_INVALID_HANDLE;
    auto cfg = VideoOutDriver::Get().GetConfig(handle);
    if (mainBusOnly && cfg != nullptr && cfg->busType != VIDEO_OUT_BUS_TYPE_MAIN) return VIDEO_OUT_ERROR_NOT_MAIN_BUS;
    if (eq == 0 || !EqueuePin_nid_postfix(eq)) {
        if (firmwareCodes) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE");
    }
    std::unique_lock<std::mutex> lock;
    if (cfg != nullptr) {
        lock = std::unique_lock(cfg->mutex);
        cfg->Check();
        auto* events = getEventList(*cfg, eventKind);
        events->erase(std::remove_if(events->begin(), events->end(), [eq](const EventRegistration& r) { return r.eq == eq; }), events->end());
    }
    const int result = EqueueDeleteEvent_nid_postfix(eq, VideoOutEventIdent(eventKind, handle), EVFILT_VIDEO_OUT);
    if (result == SCE_KERNEL_ERROR_EBADF) {
        if (firmwareCodes) return VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE;
        throw std::runtime_error(std::string(__func__) + ": VIDEO_OUT_ERROR_INVALID_EVENT_QUEUE");
    }
    if (result == SCE_KERNEL_ERROR_ENOENT) return firmwareCodes ? VIDEO_OUT_ERROR_INVALID_EVENT : 0;
    return result;
}

extern "C" {

int APS5_VABI sceVideoOutAddFlipEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_FLIP, udata, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddVblankEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_VBLANK, udata, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddPreVblankStartEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_PRE_VBLANK_START, udata, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddOutputModeEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_SET_MODE, udata, true, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddSetModeEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_SET_MODE, udata, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutAddVrrActiveStatusEvent(KernelEqueue eq, int handle, void* udata) try {
    return registerVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_VRR_STATUS, udata, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeleteFlipEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_FLIP, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeleteOutputModeEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_SET_MODE, true, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeleteSetModeEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_SET_MODE, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeleteVblankEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_VBLANK, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeletePreVblankStartEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_PRE_VBLANK_START, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutDeleteVrrActiveStatusEvent(KernelEqueue eq, int handle) try {
    return deleteVideoOutEvent(handle, eq, VIDEO_OUT_EVENT_VRR_STATUS, true);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutSysAddSetModeEvent2(KernelEqueue eq, int index, void* udata) try {
    if (index != 0 && index != 1) return VIDEO_OUT_ERROR_INVALID_VALUE;
    return registerVideoOutEvent(index + 1, eq, VIDEO_OUT_EVENT_SET_MODE, udata);
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceVideoOutGetEventId(const KernelEvent* ev) {
    if (ev == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    KernelEvent localEv{};
    const bool evCopied = GuestCopyIn_nid_no_patch(&localEv, ev, sizeof(localEv));
    if (!evCopied) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    if (localEv.filter != EVFILT_VIDEO_OUT) return VIDEO_OUT_ERROR_INVALID_EVENT;
    switch (localEv.ident >> 48u) {
    case VIDEO_OUT_KERNEL_EVENT_FLIP:
    case 0x65: return VIDEO_OUT_EVENT_FLIP;
    case VIDEO_OUT_KERNEL_EVENT_VBLANK:
    case 0x63:
    case 0x64:
    case 0x70: return VIDEO_OUT_EVENT_VBLANK;
    case VIDEO_OUT_KERNEL_EVENT_PRE_VBLANK_START:
    case 0x76: return VIDEO_OUT_EVENT_PRE_VBLANK_START;
    case VIDEO_OUT_KERNEL_EVENT_SET_MODE:
    case 0x66:
    case 0x73: return VIDEO_OUT_EVENT_SET_MODE;
    case 0x0a:
    case 0x67: return 10;
    case VIDEO_OUT_KERNEL_EVENT_DISPLAY_POSITION: return VIDEO_OUT_EVENT_DISPLAY_POSITION;
    case 0x60: return 14;
    case 0x62:
    case 0x77: return 15;
    case VIDEO_OUT_KERNEL_EVENT_VRR_STATUS: return VIDEO_OUT_EVENT_VRR_STATUS;
    default: return VIDEO_OUT_ERROR_INVALID_EVENT;
    }
}

int APS5_VABI sceVideoOutGetEventData(const KernelEvent* ev, int64_t* data) {
    if (ev == nullptr || data == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    KernelEvent localEv{};
    const int savedErrno = errno;
    const bool evCopied = GuestCopyIn_nid_no_patch(&localEv, ev, sizeof(localEv));
    if (!evCopied) {
        errno = savedErrno;
        return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    }
    if (localEv.filter != EVFILT_VIDEO_OUT) {
        errno = savedErrno;
        return VIDEO_OUT_ERROR_INVALID_EVENT;
    }
    uint64_t eventData = static_cast<uint64_t>(localEv.data) >> 16u;
    if (localEv.ident >> 48u == VIDEO_OUT_KERNEL_EVENT_FLIP && (static_cast<uint64_t>(localEv.data) & 0x8000000000000000ULL) != 0) {
        eventData |= 0xffff000000000000ULL;
    }
    const int64_t outVal = static_cast<int64_t>(eventData);
    const bool dataCopied = GuestCopyOut_nid_no_patch(data, &outVal, sizeof(outVal));
    errno = savedErrno;
    if (!dataCopied) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    return 0;
}

int APS5_VABI sceVideoOutGetEventCount(const KernelEvent* ev) {
    if (ev == nullptr) return VIDEO_OUT_ERROR_INVALID_ADDRESS;
    KernelEvent event{};
    if (!GuestPtr<const KernelEvent>(ev).CopyIn(event)) GuestFault_nid_no_patch(__func__);
    return static_cast<int>((static_cast<uint64_t>(event.data) >> 12u) & 0xfu);
}

}

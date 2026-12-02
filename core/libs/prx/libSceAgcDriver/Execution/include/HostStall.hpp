#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTSTALL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTSTALL_HPP

#include "prx/libkernel/Time/include/Time.hpp"

namespace AgcDriver::HostStall {

inline thread_local bool guestBlocking = false;

inline void MarkGuestBlockingThread() {
    guestBlocking = true;
}

class Scope {
public:
    explicit Scope(bool enabled = true) : active(enabled && guestBlocking) {
        if (active) KernelBeginHostStall_nid_no_patch();
    }
    ~Scope() {
        if (active) KernelEndHostStall_nid_no_patch();
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    const bool active;
};

}

#endif

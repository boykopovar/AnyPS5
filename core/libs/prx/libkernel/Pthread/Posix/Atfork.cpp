#include "prx/libkernel/Pthread/include/Atfork.hpp"
#include "../include/Atfork.hpp"
#include <mutex>
#include <new>

extern "C" void LockGuestThreadsForFork_nid_no_patch();
extern "C" void UnlockGuestThreadsAfterForkParent_nid_no_patch();
extern "C" void ResetGuestThreadsAfterForkChild_nid_no_patch();
extern "C" void LockGuestSignalsForFork_nid_no_patch();
extern "C" void UnlockGuestSignalsAfterForkParent_nid_no_patch();
extern "C" void ResetGuestSignalsAfterForkChild_nid_no_patch();
extern "C" void LockGuestTimersForFork_nid_no_patch();
extern "C" void UnlockGuestTimersAfterForkParent_nid_no_patch();
extern "C" void ResetGuestTimersAfterForkChild_nid_no_patch();

namespace {
constexpr int GuestNoMemory = 12;
std::mutex atforkLock;
std::vector<PthreadAtforkHandlers> atforkHandlers;
}

extern "C" int APS5_VABI pthread_atfork_nid_postfix(PthreadAtforkHandler prepare, PthreadAtforkHandler parent, PthreadAtforkHandler child) {
    std::lock_guard lock(atforkLock);
    try {
        atforkHandlers.push_back({prepare, parent, child});
    } catch (const std::bad_alloc&) {
        return GuestNoMemory;
    }
    return 0;
}

extern "C" std::vector<PthreadAtforkHandlers> PthreadAtforkHandlers_nid_no_patch() {
    std::lock_guard lock(atforkLock);
    return atforkHandlers;
}

extern "C" void LockGuestKernelForFork_nid_no_patch() {
    atforkLock.lock();
    LockGuestTimersForFork_nid_no_patch();
    LockGuestThreadsForFork_nid_no_patch();
    LockGuestSignalsForFork_nid_no_patch();
}

extern "C" void UnlockGuestKernelAfterForkParent_nid_no_patch() {
    UnlockGuestSignalsAfterForkParent_nid_no_patch();
    UnlockGuestThreadsAfterForkParent_nid_no_patch();
    UnlockGuestTimersAfterForkParent_nid_no_patch();
    atforkLock.unlock();
}

extern "C" void ResetGuestKernelAfterForkChild_nid_no_patch() {
    new (&atforkLock) std::mutex();
    ResetGuestTimersAfterForkChild_nid_no_patch();
    ResetGuestThreadsAfterForkChild_nid_no_patch();
    ResetGuestSignalsAfterForkChild_nid_no_patch();
}

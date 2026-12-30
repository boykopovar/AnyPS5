#include "prx/libc/include/General.hpp"

extern "C" void LockGuestHeapForFork_nid_no_patch();
extern "C" void UnlockGuestHeapAfterForkParent_nid_no_patch();
extern "C" void ResetGuestHeapAfterForkChild_nid_no_patch();
extern "C" void LockGuestAllocationRegistryForFork_nid_no_patch();
extern "C" void LockGuestAllocationChangeLogForFork_nid_no_patch();
extern "C" void UnlockGuestAllocationChangeLogAfterForkParent_nid_no_patch();
extern "C" void UnlockGuestAllocationRegistryAfterForkParent_nid_no_patch();
extern "C" void ResetGuestAllocationRegistryAfterForkChild_nid_no_patch();
extern "C" void QuiesceGuestAllocationsForFork_nid_no_patch();
extern "C" bool GuestAllocationsPinnedForFork_nid_no_patch();
extern "C" void LockGuestArenaForFork_nid_no_patch();
extern "C" void UnlockGuestArenaAfterForkParent_nid_no_patch();
extern "C" void ResetGuestArenaAfterForkChild_nid_no_patch();
extern "C" void LockGuestEnvironmentForFork_nid_no_patch();
extern "C" void UnlockGuestEnvironmentAfterForkParent_nid_no_patch();
extern "C" void ResetGuestEnvironmentAfterForkChild_nid_no_patch();
extern "C" void LockGuestPathsForFork_nid_no_patch();
extern "C" void UnlockGuestPathsAfterForkParent_nid_no_patch();
extern "C" void ResetGuestPathsAfterForkChild_nid_no_patch();

extern "C" void QuiesceGuestLibcForFork_nid_no_patch() {
    QuiesceGuestAllocationsForFork_nid_no_patch();
}

extern "C" bool LockGuestLibcForFork_nid_no_patch() {
    LockGuestAllocationRegistryForFork_nid_no_patch();
    if (GuestAllocationsPinnedForFork_nid_no_patch()) {
        UnlockGuestAllocationRegistryAfterForkParent_nid_no_patch();
        return false;
    }
    LockGuestHeapForFork_nid_no_patch();
    LockGuestAllocationChangeLogForFork_nid_no_patch();
    LockGuestArenaForFork_nid_no_patch();
    LockGuestEnvironmentForFork_nid_no_patch();
    LockGuestPathsForFork_nid_no_patch();
    return true;
}

extern "C" void UnlockGuestLibcAfterForkParent_nid_no_patch() {
    UnlockGuestPathsAfterForkParent_nid_no_patch();
    UnlockGuestEnvironmentAfterForkParent_nid_no_patch();
    UnlockGuestArenaAfterForkParent_nid_no_patch();
    UnlockGuestAllocationChangeLogAfterForkParent_nid_no_patch();
    UnlockGuestHeapAfterForkParent_nid_no_patch();
    UnlockGuestAllocationRegistryAfterForkParent_nid_no_patch();
}

extern "C" void ResetGuestLibcAfterForkChild_nid_no_patch() {
    ResetGuestHeapAfterForkChild_nid_no_patch();
    ResetGuestArenaAfterForkChild_nid_no_patch();
    ResetGuestEnvironmentAfterForkChild_nid_no_patch();
    ResetGuestPathsAfterForkChild_nid_no_patch();
    ResetGuestAllocationRegistryAfterForkChild_nid_no_patch();
}

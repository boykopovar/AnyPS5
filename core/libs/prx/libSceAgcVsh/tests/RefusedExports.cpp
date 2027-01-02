#include "prx/libSceAgc/Acb/include/Control.hpp"
#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/DcbFlow/include/Control.hpp"
#include "prx/libSceAgc/DcbState/include/ContextState.hpp"
#include "prx/libSceAgc/DcbState/include/Display.hpp"
#include "prx/libSceAgc/Misc/include/RegisterDefaults.hpp"
#include "prx/libSceAgc/Misc/include/Suspend.hpp"
#include "prx/libSceAgcVsh/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void requireGuestFault(TAction&& action, const char* name, const char* message) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        check(std::strstr(error.what(), name) != nullptr, message);
        return;
    } catch (const std::runtime_error& error) {
        if (std::strstr(error.what(), " called with an input the console module faults on") != nullptr) {
            check(std::strstr(error.what(), name) != nullptr, message);
            return;
        }
        throw std::runtime_error(std::string(message) + ": " + error.what());
    }
    throw std::runtime_error(message);
}

void testRefusedExports() {
    requireGuestFault([] { sceAgcAcbAcquireMem(nullptr, 0, nullptr, 0, 0); }, "sceAgcAcbAcquireMem", "sceAgcAcbAcquireMem did not fault");
    requireGuestFault([] { sceAgcAcbAtomicGds(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }, "sceAgcAcbAtomicGds", "sceAgcAcbAtomicGds did not fault");
    requireGuestFault([] { sceAgcAcbAtomicMem(nullptr, 0, 0, nullptr, 0, 0, 0, 0); }, "sceAgcAcbAtomicMem", "sceAgcAcbAtomicMem did not fault");
    requireGuestFault([] { sceAgcAcbCopyData(nullptr, 0, 0, 0, 0, 0, 0, 0, 0); }, "sceAgcAcbCopyData", "sceAgcAcbCopyData did not fault");
    requireGuestFault([] { sceAgcAcbDmaData(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0); }, "sceAgcAcbDmaData", "sceAgcAcbDmaData did not fault");
    requireGuestFault([] { sceAgcAcbJump(nullptr, 0, nullptr, 0); }, "sceAgcAcbJump", "sceAgcAcbJump did not fault");
    requireGuestFault([] { sceAgcAcbPrimeUtcl2(nullptr, 0, 0, nullptr, 0); }, "sceAgcAcbPrimeUtcl2", "sceAgcAcbPrimeUtcl2 did not fault");
    requireGuestFault([] { sceAgcAcbResetQueue(nullptr, 0, 0); }, "sceAgcAcbResetQueue", "sceAgcAcbResetQueue did not fault");
    requireGuestFault([] { sceAgcAcbRewind(nullptr, 0); }, "sceAgcAcbRewind", "sceAgcAcbRewind did not fault");
    requireGuestFault([] { sceAgcAcbSetFlip(nullptr, 0, 0, 0, 0); }, "sceAgcAcbSetFlip", "sceAgcAcbSetFlip did not fault");
    requireGuestFault([] { sceAgcAcbSetMarker(nullptr, nullptr, 0); }, "sceAgcAcbSetMarker", "sceAgcAcbSetMarker did not fault");
    requireGuestFault([] { sceAgcAcbWaitRegMem(nullptr, 0, 0, 0, nullptr, 0, 0, 0); }, "sceAgcAcbWaitRegMem", "sceAgcAcbWaitRegMem did not fault");
    requireGuestFault([] { sceAgcAcbWaitUntilSafeForRendering(nullptr, 0, 0); }, "sceAgcAcbWaitUntilSafeForRendering", "sceAgcAcbWaitUntilSafeForRendering did not fault");
    requireGuestFault([] { sceAgcAcbWriteData(nullptr, 0, 0, 0, nullptr, 0, 0, 0); }, "sceAgcAcbWriteData", "sceAgcAcbWriteData did not fault");
    requireGuestFault([] { sceAgcCbMemSemaphore(nullptr, nullptr, 0, 0, 0); }, "sceAgcCbMemSemaphore", "sceAgcCbMemSemaphore did not fault");
    requireGuestFault([] { sceAgcDcbAtomicGds(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }, "sceAgcDcbAtomicGds", "sceAgcDcbAtomicGds did not fault");
    requireGuestFault([] { sceAgcDcbContextStateOp(nullptr, 0); }, "sceAgcDcbContextStateOp", "sceAgcDcbContextStateOp did not fault");
    requireGuestFault([] { sceAgcDcbResetQueue(nullptr, 0, 0); }, "sceAgcDcbResetQueue", "sceAgcDcbResetQueue did not fault");
    requireGuestFault([] { sceAgcDcbSetFlip(nullptr, 0, 0, 0, 0); }, "sceAgcDcbSetFlip", "sceAgcDcbSetFlip did not fault");
    requireGuestFault([] { sceAgcDcbWaitUntilSafeForRendering(nullptr, 0, 0); }, "sceAgcDcbWaitUntilSafeForRendering", "sceAgcDcbWaitUntilSafeForRendering did not fault");
    requireGuestFault([] { sceAgcGetRegisterDefaults(); }, "sceAgcGetRegisterDefaults", "sceAgcGetRegisterDefaults did not fault");
    requireGuestFault([] { sceAgcGetRegisterDefaultsInternal(); }, "sceAgcGetRegisterDefaultsInternal", "sceAgcGetRegisterDefaultsInternal did not fault");
    requireGuestFault([] { sceAgcSuspendPoint(); }, "sceAgcSuspendPoint", "sceAgcSuspendPoint did not fault");
    requireGuestFault([] { sceAgcSuspendPointAndCheckStatus_nid_no_patch(); }, "sceAgcSuspendPointAndCheckStatus", "sceAgcSuspendPointAndCheckStatus did not fault");
}

void testSharedExports() {
    check(sceAgcCbNopGetSize(4) == 16, "sceAgcCbNopGetSize no longer works");
    check(sceAgcGetRegisterDefaults2(0) != nullptr, "sceAgcGetRegisterDefaults2 no longer works");
    bool contextStateRejected = false;
    try {
        sceAgcDcbContextStateOp_0100(nullptr, 0);
    } catch (const GuestFaultError&) {
        throw std::runtime_error("sceAgcDcbContextStateOp_0100 faulted");
    } catch (const std::exception&) {
        contextStateRejected = true;
    }
    check(contextStateRejected, "sceAgcDcbContextStateOp_0100 accepted a null buffer");
    bool releaseMemRejected = false;
    try {
        sceAgcCbReleaseMem(nullptr, 0, 0, 0, 0, nullptr, 0, 0, 0, 0, 0, 0);
    } catch (const GuestFaultError&) {
        throw std::runtime_error("sceAgcCbReleaseMem faulted");
    } catch (const std::exception&) {
        releaseMemRejected = true;
    }
    check(releaseMemRejected, "sceAgcCbReleaseMem accepted a null buffer");
}

}

int main() {
    try {
        testRefusedExports();
        testSharedExports();
        std::puts("AGC Vsh refused export tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}

#include "prx/libSceAgcVsh/include/Api.hpp"

#include "prx/libSceAgc/Acb/include/Control.hpp"
#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/Cb/include/Sync.hpp"
#include "prx/libSceAgc/DcbState/include/ContextState.hpp"
#include "prx/libSceAgc/DcbFlow/include/Control.hpp"
#include "prx/libSceAgc/DcbState/include/Display.hpp"
#include "prx/libSceAgc/Misc/include/RegisterDefaults.hpp"
#include "prx/libSceAgc/Misc/include/Suspend.hpp"

#include <cstdio>
#include <cstring>

namespace {

using Call = void (*)();

struct Refused {
    const char* name;
    Call call;
};

void callAcbAcquireMem() { sceAgcAcbAcquireMem(nullptr, 0, nullptr, 0, 0); }
void callAcbAtomicGds() { sceAgcAcbAtomicGds(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }
void callAcbAtomicMem() { sceAgcAcbAtomicMem(nullptr, 0, 0, nullptr, 0, 0, 0, 0); }
void callAcbCopyData() { sceAgcAcbCopyData(nullptr, 0, 0, 0, 0, 0, 0, 0, 0); }
void callAcbDmaData() { sceAgcAcbDmaData(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0); }
void callAcbJump() { sceAgcAcbJump(nullptr, 0, nullptr, 0); }
void callAcbResetQueue() { sceAgcAcbResetQueue(nullptr, 0, 0); }
void callAcbPrimeUtcl2() { sceAgcAcbPrimeUtcl2(nullptr, 0, 0, nullptr, 0); }
void callAcbRewind() { sceAgcAcbRewind(nullptr, 0); }
void callAcbSetFlip() { sceAgcAcbSetFlip(nullptr, 0, 0, 0, 0); }
void callAcbSetMarker() { sceAgcAcbSetMarker(nullptr, nullptr, 0); }
void callAcbWaitRegMem() { sceAgcAcbWaitRegMem(nullptr, 0, 0, 0, nullptr, 0, 0, 0); }
void callAcbWaitUntilSafeForRendering() { sceAgcAcbWaitUntilSafeForRendering(nullptr, 0, 0); }
void callAcbWriteData() { sceAgcAcbWriteData(nullptr, 0, 0, 0, nullptr, 0, 0, 0); }
void callCbMemSemaphore() { sceAgcCbMemSemaphore(nullptr, nullptr, 0, 0, 0); }
void callDcbAtomicGds() { sceAgcDcbAtomicGds(nullptr, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }
void callDcbContextStateOp() { sceAgcDcbContextStateOp(nullptr, 0); }
void callDcbResetQueue() { sceAgcDcbResetQueue(nullptr, 0, 0); }
void callDcbSetFlip() { sceAgcDcbSetFlip(nullptr, 0, 0, 0, 0); }
void callDcbWaitUntilSafeForRendering() { sceAgcDcbWaitUntilSafeForRendering(nullptr, 0, 0); }
void callGetRegisterDefaults() { sceAgcGetRegisterDefaults(); }
void callGetRegisterDefaultsInternal() { sceAgcGetRegisterDefaultsInternal(); }
void callSuspendPoint() { sceAgcSuspendPoint(); }
void callSuspendPointAndCheckStatus() { sceAgcSuspendPointAndCheckStatus_nid_no_patch(); }

constexpr Refused RefusedExports[]{
    {"sceAgcAcbAcquireMem", callAcbAcquireMem},
    {"sceAgcAcbAtomicGds", callAcbAtomicGds},
    {"sceAgcAcbAtomicMem", callAcbAtomicMem},
    {"sceAgcAcbCopyData", callAcbCopyData},
    {"sceAgcAcbDmaData", callAcbDmaData},
    {"sceAgcAcbJump", callAcbJump},
    {"sceAgcAcbPrimeUtcl2", callAcbPrimeUtcl2},
    {"sceAgcAcbResetQueue", callAcbResetQueue},
    {"sceAgcAcbRewind", callAcbRewind},
    {"sceAgcAcbSetFlip", callAcbSetFlip},
    {"sceAgcAcbSetMarker", callAcbSetMarker},
    {"sceAgcAcbWaitRegMem", callAcbWaitRegMem},
    {"sceAgcAcbWaitUntilSafeForRendering", callAcbWaitUntilSafeForRendering},
    {"sceAgcAcbWriteData", callAcbWriteData},
    {"sceAgcCbMemSemaphore", callCbMemSemaphore},
    {"sceAgcDcbAtomicGds", callDcbAtomicGds},
    {"sceAgcDcbContextStateOp", callDcbContextStateOp},
    {"sceAgcDcbResetQueue", callDcbResetQueue},
    {"sceAgcDcbSetFlip", callDcbSetFlip},
    {"sceAgcDcbWaitUntilSafeForRendering", callDcbWaitUntilSafeForRendering},
    {"sceAgcGetRegisterDefaults", callGetRegisterDefaults},
    {"sceAgcGetRegisterDefaultsInternal", callGetRegisterDefaultsInternal},
    {"sceAgcSuspendPoint", callSuspendPoint},
    {"sceAgcSuspendPointAndCheckStatus", callSuspendPointAndCheckStatus},
};

}

int main(int count, char** values) {
    if (count != 2) {
        std::fprintf(stderr, "usage: %s <export>\n", values[0]);
        return 2;
    }
    for (const Refused& entry : RefusedExports) {
        if (std::strcmp(entry.name, values[1]) == 0) {
            entry.call();
            std::printf("did not refuse %s\n", entry.name);
            return 1;
        }
    }
    std::fprintf(stderr, "unknown export %s\n", values[1]);
    return 2;
}

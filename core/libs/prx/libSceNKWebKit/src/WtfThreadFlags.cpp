#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadAbi.hpp"

#include <atomic>

using namespace NKWebKit::WtfAbi;

extern "C" {

bool APS5_VABI _ZN3WTF6Thread27exchangeIsCompilationThreadEb(bool newValue) {
    std::atomic_ref flags(CurrentThread().flags);
    const std::uint8_t oldFlags = newValue ? flags.fetch_or(ThreadIsCompilationThread) : flags.fetch_and(static_cast<std::uint8_t>(~ThreadIsCompilationThread));
    return oldFlags & ThreadIsCompilationThread;
}

bool APS5_VABI _ZN3WTF19isCompilationThreadEv() {
    return CurrentThread().flags & ThreadIsCompilationThread;
}

void APS5_VABI _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(GCThreadType gcThreadType) {
    std::atomic_ref flags(CurrentThread().flags);
    flags.fetch_and(static_cast<std::uint8_t>(~ThreadGCTypeMask()));
    flags.fetch_or(static_cast<std::uint8_t>(static_cast<unsigned>(gcThreadType) << ThreadGCTypeShift() & ThreadGCTypeMask()));
}

bool APS5_VABI _ZN3WTF6Thread13mayBeGCThreadEv() {
    return CurrentThread().flags & ThreadGCTypeMask();
}

}

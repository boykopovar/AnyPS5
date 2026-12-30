#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>

extern "C" {

const void* APS5_VABI WKContextCreate() {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProcessPool>());
}

const void* APS5_VABI WKContextCreateWithConfiguration(const void* configurationRef) {
    auto config = configurationRef
        ? NKWebKit::Cast<NKWebKit::ProcessPoolConfiguration>(configurationRef, __func__)->Duplicate()
        : NKWebKit::Make<NKWebKit::ProcessPoolConfiguration>();
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProcessPool>(std::move(config)));
}

const void* APS5_VABI WKContextCreateWithInjectedBundlePath(const void* pathRef) {
    auto config = NKWebKit::Make<NKWebKit::ProcessPoolConfiguration>();
    if (pathRef) {
        config->injectedBundlePath = NKWebKit::OptionalString(pathRef, __func__);
    }
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProcessPool>(std::move(config)));
}

void APS5_VABI WKContextGetGlobalStatistics(WKContextStatistics* statistics) {
    const WKContextStatistics alive{0, NKWebKit::InstanceCounter<NKWebKit::Page>::count, NKWebKit::InstanceCounter<NKWebKit::Frame>::count};
    const auto savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(statistics, &alive, sizeof(alive));
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(__func__);
}

bool APS5_VABI WKContextGetUsesSingleWebProcess(const void* contextRef) {
    const auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    return pool->usesSingleWebProcess;
}

void APS5_VABI WKContextSetUsesSingleWebProcess(const void* contextRef, bool usesSingleWebProcess) {
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    pool->usesSingleWebProcess = usesSingleWebProcess;
}

}

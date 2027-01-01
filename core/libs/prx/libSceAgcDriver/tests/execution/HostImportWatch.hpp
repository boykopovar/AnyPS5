#pragma once

#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include <cstdio>
#include <string>

inline bool HostImportsKeepWriteWatch(const AgcDriver::Graphics::Context& context) {
#ifdef _WIN32
    static_cast<void>(context);
    return true;
#else
    const auto probe = AgcDriver::Graphics::ProbeImportWriteProtection(context);
    AgcDriver::Graphics::Require(probe.failure == nullptr, std::string("the host import write watch probe failed at ") + (probe.failure != nullptr ? probe.failure : ""));
    if (probe.writtenAfterSubmit == 0) return true;
    std::printf("skipped, the device does not keep the write watch on host imports: %u of %u pages count as written after a GPU read\n", probe.writtenAfterSubmit, probe.pages);
    return false;
#endif
}

inline bool HostImportStoresKeepWriteWatch(const AgcDriver::Graphics::Context& context) {
    if (!context.hostPointerImport) {
        std::puts("skipped, host imports are unavailable: the device does not import host pointers");
        return false;
    }
#ifdef _WIN32
    if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) {
        std::puts("skipped, the device has no queue to settle host imports on: the write watch probe needs one on Windows");
        return false;
    }
#endif
    const auto probe = AgcDriver::Graphics::ProbeImportWriteProtection(context);
    AgcDriver::Graphics::Require(probe.failure == nullptr, std::string("the host import write watch probe failed at ") + (probe.failure != nullptr ? probe.failure : ""));
    if (probe.writtenAfterSubmit == 0 && probe.writtenAfterFill == 0) return true;
    std::printf("skipped, the device does not keep the write watch on host imports: of %u pages, %u count as written after a GPU read and %u after a GPU store\n", probe.pages, probe.writtenAfterSubmit, probe.writtenAfterFill);
    return false;
}

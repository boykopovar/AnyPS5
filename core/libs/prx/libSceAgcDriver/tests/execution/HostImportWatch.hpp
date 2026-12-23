#pragma once

#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include <algorithm>
#include <cstdio>
#include <string>

inline bool HostImportsKeepWriteWatch(const AgcDriver::Graphics::Context& context) {
#ifdef _WIN32
    static_cast<void>(context);
    return true;
#else
    const auto probe = AgcDriver::Graphics::ProbeImportWriteProtection(context);
    AgcDriver::Graphics::Require(probe.failure == nullptr, std::string("the host import write watch probe failed at ") + (probe.failure != nullptr ? probe.failure : ""));
    const auto written = std::max(probe.writtenAtImport, probe.writtenAfterSubmit);
    if (written == 0) return true;
    std::printf("skipped, the device does not keep the write watch on host imports: %u of %u pages count as written after an import and a GPU read\n", written, probe.pages);
    return false;
#endif
}

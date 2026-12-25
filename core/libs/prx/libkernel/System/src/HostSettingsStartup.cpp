#include "prx/libkernel/System/include/HostSettings.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace {

const bool hostSettingsLoaded = [] {
    try {
        HostSettings::LoadBesideExecutable();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[settings] %s\n", error.what());
        std::fflush(stderr);
        LogFileFlush_nid_no_patch();
        std::_Exit(1);
    }
    return true;
}();

}

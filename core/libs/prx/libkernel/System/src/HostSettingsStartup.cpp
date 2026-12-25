#include "prx/libkernel/System/include/HostSettings.hpp"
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
        std::_Exit(1);
    }
    return true;
}();

}

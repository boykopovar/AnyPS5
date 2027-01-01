#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_HOSTINPUTIGNORED_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_HOSTINPUTIGNORED_HPP

#include <cstdlib>

inline bool HostInputIgnored() {
    static const bool ignored = std::getenv("APS5_NO_PAD_INPUT") != nullptr;
    return ignored;
}

#endif

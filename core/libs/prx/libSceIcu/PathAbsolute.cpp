#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <stdexcept>

extern "C" {

std::int8_t APS5_VABI uprv_pathIsAbsolute_nid_postfix(const char* path) {
    if (!path) return 0;
    char first = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&first, path, sizeof(first));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("uprv_pathIsAbsolute: unreadable path");
    return first == '/';
}

}

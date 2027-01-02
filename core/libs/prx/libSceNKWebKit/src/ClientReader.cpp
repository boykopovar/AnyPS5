#include "prx/libSceNKWebKit/src/ClientReader.hpp"

#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <limits>

namespace NKWebKit {

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

}  // namespace

void CopyInClient(void* destination, const void* source, std::size_t size, const char* function) {
    const ErrnoGuard guard;
    if (size - 1 > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(source)) GuestFault_nid_no_patch(function);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size) || !GuestCopyIn_nid_no_patch(destination, source, size)) GuestFault_nid_no_patch(function);
}

}  // namespace NKWebKit

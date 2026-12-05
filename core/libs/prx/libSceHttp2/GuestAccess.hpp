#ifndef CORE_LIBS_PRX_LIBSCEHTTP2_GUESTACCESS_HPP
#define CORE_LIBS_PRX_LIBSCEHTTP2_GUESTACCESS_HPP

#include <cerrno>
#include <cstddef>

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace Http2Guest {

inline bool Writable(void* destination, std::size_t bytes) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(destination, bytes);
        writable = write.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    errno = savedErrno;
    return writable;
}

inline bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

inline bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

template <typename T>
bool Store(T* destination, const T& value) {
    return CopyOut(destination, &value, sizeof(T));
}

}

#endif

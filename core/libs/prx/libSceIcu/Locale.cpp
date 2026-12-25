#include "prx/libSceIcu/Identified.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#elif !defined(__EMSCRIPTEN__)
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#else
        return std::size_t{4096};
#endif
    }();
    return pageSize;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

}

extern "C" const char* APS5_VABI locale_getKeywordsStart_nid_postfix(const char* localeID) {
    if (!localeID) APS5_INVALID_ARG_EX;
    const auto base = reinterpret_cast<std::uintptr_t>(localeID);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::size_t offset = 0;
    while (true) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base)
            throw std::invalid_argument("locale_getKeywordsStart: unreadable locale");
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t toRead = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), toRead))
            throw std::invalid_argument("locale_getKeywordsStart: unreadable locale");
        const auto* nul = static_cast<const char*>(std::memchr(chunk.data(), '\0', toRead));
        const std::size_t limit = nul ? static_cast<std::size_t>(nul - chunk.data()) : toRead;
        if (const auto* at = static_cast<const char*>(std::memchr(chunk.data(), '@', limit)))
            return localeID + offset + static_cast<std::size_t>(at - chunk.data());
        if (nul) return nullptr;
        if (offset > std::numeric_limits<std::size_t>::max() - toRead)
            throw std::invalid_argument("locale_getKeywordsStart: unreadable locale");
        offset += toRead;
    }
}

#pragma once

#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

namespace NKWebKit {

inline bool CopyGuestCString(const char* source, std::string& destination) {
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    for (std::size_t offset = 0;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t chunk = std::min<std::size_t>(256, 4096 - current % 4096);
        char buffer[256];
        if (!GuestCopyIn_nid_no_patch(buffer, reinterpret_cast<const void*>(current), chunk)) return false;
        if (const auto* end = static_cast<const char*>(std::memchr(buffer, 0, chunk))) {
            destination.append(buffer, static_cast<std::size_t>(end - buffer));
            return true;
        }
        destination.append(buffer, chunk);
        offset += chunk;
    }
}

}  // namespace NKWebKit

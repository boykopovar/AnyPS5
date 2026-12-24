// Derived from Source/WebCore/platform/graphics/egl/GLContext.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba (lines 566-580)
/*
 * Copyright (C) 2012,2023 Igalia, S.L.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Lesser General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#include "prx/libSceNKWebKit/include/GLContextExtensionsExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t ListChunk = 4096;

bool ListMatchesExtension(const char* list, const std::string& extension, const char* function) {
    const std::size_t extensionLength = extension.size();
    char first = '\0';
    std::string carried;
    std::size_t offset = 0;
    std::size_t scanStart = 0;
    bool matched = false;
    for (;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(list) + offset;
        const std::size_t count = ListChunk - address % ListChunk;
        std::string chunk(count, '\0');
        const int savedErrno = errno;
        const bool read = GuestCopyIn_nid_no_patch(chunk.data(), list + offset, count);
        errno = savedErrno;
        if (!read) throw std::invalid_argument(std::string(function) + ": unreadable extension list string");
        if (offset == 0) first = chunk[0];
        bool end = false;
        if (const void* terminator = std::memchr(chunk.data(), '\0', count)) {
            chunk.resize(static_cast<std::size_t>(static_cast<const char*>(terminator) - chunk.data()));
            end = true;
        }
        if (extensionLength == 0) {
            if (end) break;
        } else {
            const std::string window = carried + chunk;
            const std::size_t windowStart = offset - carried.size();
            if (!matched) {
                std::size_t position = window.find(extension, scanStart > windowStart ? scanStart - windowStart : 0);
                while (position != std::string::npos) {
                    const std::size_t trailing = position + extensionLength;
                    if (trailing < window.size()) {
                        if (window[trailing] == ' ') {
                            matched = true;
                            break;
                        }
                        scanStart = windowStart + trailing;
                    } else if (end) {
                        matched = true;
                        break;
                    } else {
                        break;
                    }
                    position = window.find(extension, scanStart - windowStart);
                }
            }
            if (end) break;
            carried = window.size() > extensionLength ? window.substr(window.size() - extensionLength) : window;
        }
        offset += count;
    }
    if (extensionLength == 0) {
        if (first != ' ' && first != '\0') NotImplemented_nid_no_patch(function);
        return true;
    }
    return matched;
}

}

extern "C" {

bool APS5_VABI _ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_(const char* extensionList, const char* extension) {
    if (!extensionList)
        return false;

    if (!extension)
        NotImplemented_nid_no_patch(__func__);
    std::string localExtension;
    if (CopyGuestString_nid_no_patch(extension, 65536, localExtension) != 0)
        throw std::invalid_argument(std::string(__func__) + ": unreadable extension string");
    if (localExtension.size() > static_cast<std::size_t>(INT_MAX))
        NotImplemented_nid_no_patch(__func__);
    return ListMatchesExtension(extensionList, localExtension, __func__);
}

}

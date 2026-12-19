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

#include <climits>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

extern "C" {

bool APS5_VABI _ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_(const char* extensionList, const char* extension) {
    if (!extensionList)
        return false;

    if (!extension)
        NotImplemented_nid_no_patch(__func__);
    std::string localExtension;
    if (CopyGuestString_nid_no_patch(extension, 65536, localExtension) != 0)
        throw std::invalid_argument(std::string(__func__) + ": unreadable extension string");
    std::string localExtensionList;
    for (std::size_t listLimit = 65536;; listLimit *= 2) {
        const int error = CopyGuestString_nid_no_patch(extensionList, listLimit, localExtensionList);
        if (error == 0) break;
        if (error != 63 || listLimit > std::numeric_limits<std::size_t>::max() / 2)
            throw std::invalid_argument(std::string(__func__) + ": unreadable extension list string");
    }
    auto length = localExtension.size();
    if (length > INT_MAX || (!length && !localExtensionList.empty() && localExtensionList[0] != ' '))
        NotImplemented_nid_no_patch(__func__);
    int extensionLen = static_cast<int>(length);
    const char* extensionText = localExtension.c_str();
    if (!extensionText[0]) {
        return true;
    }
    const char* extensionListPtr = localExtensionList.c_str();
    while ((extensionListPtr = std::strstr(extensionListPtr, extensionText))) {
        if (extensionListPtr[extensionLen] == ' ' || extensionListPtr[extensionLen] == '\0')
            return true;
        extensionListPtr += extensionLen;
    }
    return false;
}

}

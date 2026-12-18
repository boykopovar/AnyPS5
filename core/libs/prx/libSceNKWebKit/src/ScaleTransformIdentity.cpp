/*
 * Copyright (C) 2000 Lars Knoll (knoll@kde.org)
 *           (C) 2000 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2005-2008, 2017 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */


/* https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/ScaleTransformOperation.h */

#include "prx/libSceNKWebKit/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstdint>
#include <limits>

namespace {

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

double ReadFactor(const WebCore::ScaleTransformOperation* self, std::size_t offset, const char* function) {
    const ErrnoGuard guard;
    const auto address = reinterpret_cast<std::uintptr_t>(self);
    if (!self || offset > (std::numeric_limits<std::uintptr_t>::max)() - address)
        NotImplemented_nid_no_patch(function);
    double value{};
    if (!GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(address + offset), sizeof(value)))
        NotImplemented_nid_no_patch(function);
    return value;
}

}

extern "C" {

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation10isIdentityEv(const WebCore::ScaleTransformOperation* self) {
    return ReadFactor(self, offsetof(WebCore::ScaleTransformOperation, m_x), __func__) == 1 &&
        ReadFactor(self, offsetof(WebCore::ScaleTransformOperation, m_y), __func__) == 1 &&
        ReadFactor(self, offsetof(WebCore::ScaleTransformOperation, m_z), __func__) == 1;
}

}

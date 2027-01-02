// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Vector.h
/*
 *  Copyright (C) 2005-2022 Apple Inc. All rights reserved.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public License
 *  along with this library; see the file COPYING.LIB.  If not, write to
 *  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA 02110-1301, USA.
 *
 */

#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace NKWebKit::WtfAbi {

template<typename T>
void* AppendSlot(T*& buffer, unsigned& capacity, unsigned& size) {
    constexpr std::size_t MinimumCapacity = 16;
    if (size == capacity) {
        const std::size_t newCapacity = std::max<std::size_t>(MinimumCapacity, std::size_t{capacity} + capacity / 4 + 1);
        if (newCapacity > std::numeric_limits<unsigned>::max() / sizeof(T)) throw std::length_error("WTF::Vector capacity");
        void* storage = _ZN3WTF10fastMallocEm(newCapacity * sizeof(T));
        if (size) std::memcpy(storage, static_cast<const void*>(buffer), std::size_t{size} * sizeof(T));
        if (buffer) _ZN3WTF8fastFreeEPv(buffer);
        buffer = static_cast<T*>(storage);
        capacity = static_cast<unsigned>(newCapacity);
    }
    return buffer + size++;
}

}  // namespace NKWebKit::WtfAbi

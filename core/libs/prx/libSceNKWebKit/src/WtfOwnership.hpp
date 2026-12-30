// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/RefPtr.h
/*
 *  Copyright (C) 2005-2019 Apple Inc. All rights reserved.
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

#include <type_traits>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename T>
struct Held {
    T* ptr{nullptr};

    Held() = default;
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;
    ~Held() { Reset(); }

    void Reset(T* adopted = nullptr) {
        if (T* const previous = std::exchange(ptr, adopted)) Release(previous);
    }
};

template<typename T>
struct OwnedVector {
    T* buffer{nullptr};
    unsigned capacity{0};
    unsigned size{0};

    OwnedVector() = default;
    OwnedVector(const OwnedVector&) = delete;
    OwnedVector& operator=(const OwnedVector&) = delete;
    ~OwnedVector() { Clear(); }

    void Clear() {
        T* const elements = std::exchange(buffer, nullptr);
        const unsigned count = std::exchange(size, 0);
        capacity = 0;
        for (unsigned i = 0; i < count; ++i) elements[i].~T();
        if (elements) _ZN3WTF8fastFreeEPv(elements);
    }
};

static_assert(sizeof(Held<int>) == 8);
static_assert(sizeof(OwnedVector<int>) == 16);
static_assert(std::is_standard_layout_v<OwnedVector<int>>);

}  // namespace NKWebKit::WtfAbi

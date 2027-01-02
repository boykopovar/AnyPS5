// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Deque.h
/*
 * Copyright (C) 2007-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename TValue>
struct Deque {
    static_assert(std::is_trivially_copyable_v<TValue>);

    std::size_t start;
    std::size_t end;
    TValue* buffer;
    unsigned capacity;
    unsigned unusedSize;

    bool IsEmpty() const { return start == end; }

    void Append(TValue value) {
        ExpandIfFull();
        buffer[end] = value;
        end = end == capacity - 1 ? 0 : end + 1;
    }

    void Prepend(TValue value) {
        ExpandIfFull();
        start = start ? start - 1 : capacity - 1;
        buffer[start] = value;
    }

    const TValue& First() const { return buffer[start]; }

    TValue TakeFirst() {
        const TValue value = buffer[start];
        start = start == capacity - 1 ? 0 : start + 1;
        return value;
    }

    TValue TakeLast() {
        end = end ? end - 1 : capacity - 1;
        return buffer[end];
    }

    void Destroy() {
        if (TValue* released = std::exchange(buffer, nullptr)) _ZN3WTF8fastFreeEPv(released);
        capacity = 0;
        start = 0;
        end = 0;
    }

private:
    bool IsFull() const {
        if (start) return end + 1 == start;
        if (end) return end == capacity - 1;
        return !capacity;
    }

    void ExpandIfFull() {
        if (!IsFull()) return;
        const std::size_t newCapacity = std::max<std::size_t>(16, std::size_t{capacity} + capacity / 4 + 1);
        auto* newBuffer = static_cast<TValue*>(_ZN3WTF10fastMallocEm(newCapacity * sizeof(TValue)));
        if (start <= end) {
            std::copy(buffer + start, buffer + end, newBuffer + start);
        } else {
            std::copy(buffer, buffer + end, newBuffer);
            const std::size_t newStart = newCapacity - (capacity - start);
            std::copy(buffer + start, buffer + capacity, newBuffer + newStart);
            start = newStart;
        }
        if (buffer) _ZN3WTF8fastFreeEPv(buffer);
        buffer = newBuffer;
        capacity = static_cast<unsigned>(newCapacity);
    }
};

static_assert(sizeof(Deque<void*>) == 32);

}  // namespace NKWebKit::WtfAbi

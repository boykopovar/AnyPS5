// Derived from Source/JavaScriptCore/inspector/ContentSearchUtilities.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 * 1. Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. AND ITS CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL GOOGLE INC.
 * OR ITS CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from Source/WTF/wtf/Vector.h@c55364d53f971f63a709976f168d932d558b8909
/*
 *  Copyright (C) 2005-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceJsc/include/ContentSearchUtilitiesExports.hpp"
#include "prx/libSceJsc/src/WtfFastMalloc.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

using Jsc::WtfAbi::SizeVector;
using Jsc::WtfAbi::String;
using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringImplFlag8Bit;

constexpr std::size_t VectorMinCapacity = 16;
constexpr std::size_t VectorMaxCapacity = std::numeric_limits<unsigned>::max() / sizeof(std::size_t);
constexpr std::size_t ScanChunkUnits = 2048;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

struct Text {
    const void* characters;
    unsigned length;
    bool is8Bit;
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

void CopyInUnsynced(void* destination, const void* source, std::size_t bytes, const char* message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyInUnsynced_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyOut_nid_no_patch(destination, source, bytes);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (!ValidSpan(target, size)) return false;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(target, size);
        if (!writeGuard->Open() || !GuestWritable_nid_no_patch(target, size)) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    bool Write(const void* source) const {
        if (!destination) return false;
        const ErrnoGuard savedErrno;
        return GuestCopyOut_nid_no_patch(destination, source, bytes);
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

struct BufferGuard {
    const Jsc::WtfAbi::PersistenceAllocator* allocator = nullptr;
    std::size_t* buffer = nullptr;

    ~BufferGuard() {
        if (buffer && allocator && allocator->deallocate) allocator->deallocate(buffer);
    }

    std::size_t* Release() noexcept {
        std::size_t* released = buffer;
        buffer = nullptr;
        return released;
    }
};

void Append(std::vector<std::size_t>& values, std::size_t& capacity, std::size_t value) {
    if (values.size() == capacity) {
        const std::size_t expanded = std::max(values.size() + 1, std::max(VectorMinCapacity, capacity + capacity / 4 + 1));
        if (expanded > VectorMaxCapacity)
            throw std::length_error("Inspector::ContentSearchUtilities::lineEndings: Vector capacity overflow");
        capacity = expanded;
    }
    values.push_back(value);
}

void ScanLineEndings(const Text& text, std::vector<std::size_t>& endings, std::size_t& capacity) {
    if (text.length == 0) {
        Append(endings, capacity, 0);
        return;
    }
    const std::size_t unitSize = text.is8Bit ? 1u : sizeof(char16_t);
    const std::size_t totalBytes = static_cast<std::size_t>(text.length) * unitSize;
    if (!ValidSpan(text.characters, totalBytes))
        throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: string characters are not readable");
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(text.characters, totalBytes);
        if (!GuestReadable_nid_no_patch(text.characters, totalBytes))
            throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: string characters are not readable");
    }
    const auto* cursor = static_cast<const std::byte*>(text.characters);
    std::size_t offset = 0;
    if (text.is8Bit) {
        std::array<unsigned char, ScanChunkUnits> chunk{};
        while (offset < text.length) {
            const std::size_t count = std::min<std::size_t>(ScanChunkUnits, text.length - offset);
            CopyInUnsynced(chunk.data(), cursor + offset, count,
                           "Inspector::ContentSearchUtilities::lineEndings: string characters are not readable");
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t index = offset + i;
                if (chunk[i] == '\n' && index + 1 < text.length) Append(endings, capacity, index + 1);
            }
            offset += count;
        }
    } else {
        std::array<char16_t, ScanChunkUnits> chunk{};
        while (offset < text.length) {
            const std::size_t count = std::min<std::size_t>(ScanChunkUnits, text.length - offset);
            CopyInUnsynced(chunk.data(), cursor + offset * sizeof(char16_t), count * sizeof(char16_t),
                           "Inspector::ContentSearchUtilities::lineEndings: string characters are not readable");
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t index = offset + i;
                if (chunk[i] == u'\n' && index + 1 < text.length) Append(endings, capacity, index + 1);
            }
            offset += count;
        }
    }
    Append(endings, capacity, text.length);
    Append(endings, capacity, text.length);
}

}

extern "C" {

SizeVector* APS5_VABI _ZN9Inspector22ContentSearchUtilities11lineEndingsERKN3WTF6StringE(SizeVector* result, const String* text) {
    if (!result) throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: null return storage");
    if (!ValidSpan(result, sizeof(SizeVector)))
        throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: return storage is not writable");
    if (!text) throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings requires a string");

    String guestString{};
    CopyIn(&guestString, text, sizeof(guestString),
           "Inspector::ContentSearchUtilities::lineEndings: string is not readable");
    StringImpl guestImpl{};
    Text view{nullptr, 0, true};
    if (guestString.impl) {
        CopyIn(&guestImpl, guestString.impl, sizeof(guestImpl),
               "Inspector::ContentSearchUtilities::lineEndings: string impl is not readable");
        view = {guestImpl.data, guestImpl.length, (guestImpl.hashAndFlags & StringImplFlag8Bit) != 0};
    }
    if (view.length && !view.characters)
        throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: string has no characters");

    std::vector<std::size_t> endings;
    std::size_t capacity = 0;
    ScanLineEndings(view, endings, capacity);

    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("Inspector::ContentSearchUtilities::lineEndings: Vector storage requires libSceNKWebKit fastMalloc");
    CheckedWrite resultWrite;
    if (!resultWrite.Open(result, sizeof(SizeVector)))
        throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: return storage is not writable");
    BufferGuard buffer{allocator, static_cast<std::size_t*>(allocator->allocate(capacity * sizeof(std::size_t)))};
    if (!buffer.buffer) throw std::bad_alloc();
    const std::size_t payloadBytes = endings.size() * sizeof(std::size_t);
    const SizeVector output{buffer.buffer, static_cast<unsigned>(capacity), static_cast<unsigned>(endings.size())};
    if (!CopyOut(buffer.buffer, endings.data(), payloadBytes) || !resultWrite.Write(&output))
        throw std::invalid_argument("Inspector::ContentSearchUtilities::lineEndings: return storage is not writable");
    buffer.Release();
    return result;
}

}

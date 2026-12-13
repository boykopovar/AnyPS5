// Derived from Source/WTF/wtf/Assertions.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2003-2019 Apple Inc.  All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
 * Copyright (C) 2011 University of Szeged. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceJsc/include/WtfAssertionsExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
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
#include <string>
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

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool CopyInCString(const char* source, std::string& out) {
    out.clear();
    if (!source) return false;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::size_t offset = 0;
    while (true) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t toRead = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), toRead)) return false;
        if (const void* terminator = std::memchr(chunk.data(), '\0', toRead)) {
            out.append(chunk.data(), static_cast<const char*>(terminator) - chunk.data());
            return true;
        }
        out.append(chunk.data(), toRead);
        if (offset > std::numeric_limits<std::size_t>::max() - toRead) return false;
        offset += toRead;
    }
}

}

extern "C" {

void APS5_VABI WTFLogAlwaysV(const char* format, VaList* args) {
    if (!format) throw std::invalid_argument("WTFLogAlwaysV: null format");
    std::string text;
    if (!CopyInCString(format, text))
        throw std::invalid_argument("WTFLogAlwaysV: unreadable format");
    if (text.empty() || text.back() != '\n') text.push_back('\n');
    if (args) {
        VaList localArgs{};
        if (!CopyIn(args, localArgs) || !Writable(args, sizeof(*args)))
            throw std::invalid_argument("WTFLogAlwaysV: invalid va_list");
        vfprintf_nid_postfix(&_Stderr_nid_postfix, text.c_str(), &localArgs);
        if (!CopyOut(args, localArgs))
            throw std::invalid_argument("WTFLogAlwaysV: unwritable va_list");
        return;
    }
    vfprintf_nid_postfix(&_Stderr_nid_postfix, text.c_str(), nullptr);
}

}

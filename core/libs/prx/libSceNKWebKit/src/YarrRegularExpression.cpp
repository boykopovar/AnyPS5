// Derived from Source/JavaScriptCore/yarr/RegularExpression.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2004, 2008, 2009 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Collabora Ltd.
 * Copyright (C) 2011 Peter Varga (pvarga@webkit.org), University of Szeged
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

#include "prx/libSceNKWebKit/include/YarrRegularExpressionExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

using Jsc::YarrAbi::RegularExpression;
using Jsc::YarrAbi::RegularExpressionPrivate;

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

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
    return GuestReadable_nid_no_patch(source, bytes) && GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool CopyOutBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) && GuestCopyOut_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    return CopyOutBytes(destination, &value, sizeof(T));
}

bool CopyOutAtOffset(void* base, std::size_t offset, const void* source, std::size_t bytes) {
    if (!base) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    return CopyOutBytes(reinterpret_cast<void*>(address + offset), source, bytes);
}

bool IncrementReference(RegularExpressionPrivate* state, std::uint32_t& previous) {
    if (!CopyInBytes(&previous, reinterpret_cast<const std::byte*>(state) + offsetof(RegularExpressionPrivate, refCount), sizeof(previous)))
        return false;
    if (previous == std::numeric_limits<std::uint32_t>::max()) return false;
    const std::uint32_t next = previous + 1;
    return CopyOutAtOffset(state, offsetof(RegularExpressionPrivate, refCount), &next, sizeof(next));
}

bool RestoreReference(RegularExpressionPrivate* state, std::uint32_t previous) {
    return CopyOutAtOffset(state, offsetof(RegularExpressionPrivate, refCount), &previous, sizeof(previous));
}

struct ReferenceGuard {
    RegularExpressionPrivate* state = nullptr;
    std::uint32_t previous = 0;
    ~ReferenceGuard() noexcept {
        if (!state) return;
        try {
            (void)RestoreReference(state, previous);
        } catch (...) {
        }
    }
    void Disarm() noexcept { state = nullptr; }
};

}

extern "C" {

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(RegularExpression* self, const RegularExpression* other) {
    if (!self) throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: null this");
    if (!other) throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: null source");
    RegularExpression source{};
    if (!CopyIn(other, source))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: unreadable source");
    if (source.d && !JscRegularExpressionValidate_nid_no_patch(source.d))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: invalid source state");
    std::uint32_t previousRefCount = 0;
    if (source.d && !IncrementReference(source.d, previousRefCount))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: invalid source state");
    const RegularExpression copied{source.d};
    ReferenceGuard guard{source.d, previousRefCount};
    if (!CopyOut(self, copied))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::RegularExpression: unwritable this");
    guard.Disarm();
}

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC2ERKS1_(RegularExpression* self, const RegularExpression* other) {
    _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(self, other);
}

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionD1Ev(RegularExpression* self) {
    if (!self) throw std::invalid_argument("JSC::Yarr::RegularExpression::~RegularExpression: null this");
    RegularExpression expression{};
    if (!CopyIn(self, expression))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::~RegularExpression: unreadable this");
    JscRegularExpressionRelease_nid_no_patch(expression.d);
}

void APS5_VABI _ZN3JSC4Yarr17RegularExpressionD2Ev(RegularExpression* self) {
    _ZN3JSC4Yarr17RegularExpressionD1Ev(self);
}

RegularExpression* APS5_VABI _ZN3JSC4Yarr17RegularExpressionaSERKS1_(RegularExpression* self, const RegularExpression* other) {
    if (!self) throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: null this");
    if (!other) throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: null source");
    RegularExpression source{};
    if (!CopyIn(other, source))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: unreadable source");
    RegularExpression target{};
    if (!CopyIn(self, target))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: unreadable this");
    if (target.d && !JscRegularExpressionValidate_nid_no_patch(target.d))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: invalid target state");
    std::uint32_t previousRefCount = 0;
    if (source.d && !IncrementReference(source.d, previousRefCount))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: invalid source state");
    const RegularExpression assigned{source.d};
    ReferenceGuard guard{source.d, previousRefCount};
    if (!CopyOut(self, assigned))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::operator=: unwritable this");
    guard.Disarm();
    JscRegularExpressionRelease_nid_no_patch(target.d);
    return self;
}

int APS5_VABI _ZNK3JSC4Yarr17RegularExpression13matchedLengthEv(const RegularExpression* self) {
    if (!self) throw std::invalid_argument("JSC::Yarr::RegularExpression::matchedLength: null this");
    RegularExpression expression{};
    if (!CopyIn(self, expression))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::matchedLength: unreadable this");
    if (!expression.d) throw std::invalid_argument("JSC::Yarr::RegularExpression::matchedLength: null regular expression");
    std::int32_t lastMatchLength = 0;
    if (!CopyInBytes(&lastMatchLength, reinterpret_cast<const std::byte*>(expression.d) + offsetof(RegularExpressionPrivate, lastMatchLength), sizeof(lastMatchLength)))
        throw std::invalid_argument("JSC::Yarr::RegularExpression::matchedLength: unreadable regular expression state");
    return lastMatchLength;
}

}

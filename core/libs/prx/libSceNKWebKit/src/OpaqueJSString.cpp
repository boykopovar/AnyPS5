/*
 * Copyright (C) 2008-2019 Apple Inc. All rights reserved.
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
/*
 * Derived from Source/JavaScriptCore/API/OpaqueJSString.cpp@e12a212a531aeddc11259e8515671cf5188e038d
 */

#include "prx/libSceNKWebKit/include/JscExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

using NKWebKit::OpaqueJSStringPtr;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool Readable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (source == nullptr) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool ReadImpl(const String* string, StringImpl*& impl) {
    if (!string) return false;
    const ErrnoGuard savedErrno;
    if (!Readable(string, sizeof(impl)) || !GuestCopyIn_nid_no_patch(&impl, string, sizeof(impl))) return false;
    return !impl || Readable(impl, sizeof(StringImpl));
}

bool WriteEmpty(String* string) {
    const StringImpl* empty = nullptr;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(string, sizeof(empty));
    return write.Open() && GuestWritable_nid_no_patch(string, sizeof(empty)) && GuestCopyOut_nid_no_patch(string, &empty, sizeof(empty));
}

OpaqueJSStringPtr Create(StringImpl* impl) {
    if (!impl) return OpaqueJSStringPtr(nullptr);
    StringImpl state{};
    {
        const ErrnoGuard savedErrno;
        if (!Readable(impl, sizeof(state)) || !GuestCopyIn_nid_no_patch(&state, impl, sizeof(state)))
            throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String implementation");
    }
    const bool is8Bit = (state.hashAndFlags & 4) != 0;
    if (!(is8Bit ? GuestJSStringValidLength<char8_t>(state.length) : GuestJSStringValidLength<char16_t>(state.length)))
        throw std::length_error("OpaqueJSString::tryCreate: length above the string limit");
    if (state.length && !state.data) throw std::invalid_argument("null WTF::String storage");
    const std::size_t bytes = static_cast<std::size_t>(state.length) * (is8Bit ? sizeof(std::uint8_t) : sizeof(std::uint16_t));
    std::vector<std::uint8_t> characters;
    if (bytes != 0) {
        const ErrnoGuard savedErrno;
        if (!Readable(state.data, bytes))
            throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String characters");
        characters.resize(bytes);
        if (!GuestCopyIn_nid_no_patch(characters.data(), state.data, bytes))
            throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String characters");
    }
    auto result = std::make_unique<GuestJSString>();
    result->is8Bit = is8Bit;
    if (is8Bit) {
        result->characters.assign(characters.begin(), characters.end());
    } else {
        result->characters.resize(state.length);
        if (bytes != 0) std::memcpy(result->characters.data(), characters.data(), bytes);
    }
    result->characters.push_back(0);
    return OpaqueJSStringPtr(result.release());
}

}

extern "C" {

String APS5_VABI _ZNK14OpaqueJSString6stringEv(const GuestJSString* self) {
    const ErrnoGuard savedErrno;
    if (!Readable(self, sizeof(GuestJSString))) GuestFault_nid_no_patch(__func__);
    if (self->nullString) return String();
    if (self->characters.empty()) throw std::invalid_argument("OpaqueJSString::string: missing terminator");
    const std::size_t length = self->characters.size() - 1;
    const bool is8Bit = self->is8Bit;
    if (!(is8Bit ? GuestJSStringValidLength<char8_t>(length) : GuestJSStringValidLength<char16_t>(length)))
        throw std::length_error("OpaqueJSString::string: length above the string limit");
    if (!length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    const auto* source = self->characters.data();
    const std::size_t bytes = length * sizeof(*source);
    if (!Readable(source, bytes)) GuestFault_nid_no_patch(__func__);
    void* data = nullptr;
    String result(NKWebKit::WtfAbi::CreateUninitialized(static_cast<unsigned>(length), is8Bit, data));
    if (is8Bit) {
        auto* characters = static_cast<std::uint8_t*>(data);
        for (std::size_t i = 0; i < length; ++i) characters[i] = static_cast<std::uint8_t>(source[i]);
    } else if (!GuestCopyIn_nid_no_patch(data, source, bytes)) {
        GuestFault_nid_no_patch(__func__);
    }
    return result;
}

OpaqueJSStringPtr APS5_VABI _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(const String* string) {
    if (!string) throw std::invalid_argument("null WTF::String");
    StringImpl* impl = nullptr;
    if (!ReadImpl(string, impl)) throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String");
    return Create(impl);
}

OpaqueJSStringPtr APS5_VABI _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(String* string) {
    if (!string) throw std::invalid_argument("null WTF::String");
    StringImpl* impl = nullptr;
    if (!ReadImpl(string, impl)) throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String");
    auto result = Create(impl);
    if (impl) {
        StringImpl state{};
        {
            const ErrnoGuard savedErrno;
            if (!Readable(impl, sizeof(state)) || !GuestCopyIn_nid_no_patch(&state, impl, sizeof(state)))
                throw std::invalid_argument("OpaqueJSString::tryCreate: unreadable WTF::String implementation");
        }
        if (state.refCount != 2) {
            const int savedErrno = errno;
            const GuestArena::HostWrite write(impl, sizeof(state));
            const bool writable = write.Open() && GuestWritable_nid_no_patch(impl, sizeof(state));
            errno = savedErrno;
            if (!writable) throw std::invalid_argument("OpaqueJSString::tryCreate: unwritable WTF::String implementation");
        }
    }
    if (!WriteEmpty(string)) throw std::invalid_argument("OpaqueJSString::tryCreate: unwritable WTF::String");
    NKWebKit::WtfAbi::Release(impl);
    return result;
}

}

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/ExternalStringImpl.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/StringImpl.cpp
/*
 * Copyright (C) 2018 mce sys Ltd. All rights reserved.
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"

#include <cerrno>
#include <new>
#include <stdexcept>
#include <utility>

namespace {

using namespace NKWebKit::WtfAbi;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

String CreateExternal(const void* characters, unsigned length, unsigned encoding, ExternalStringFreeFunction* free, const char* caller) {
    if (!free) throw std::invalid_argument("WTF::ExternalStringImpl::create: null free function");
    auto* const callable = ReadGuest(&free->callable, caller);
    auto* const string = static_cast<ExternalStringImpl*>(_ZN3WTF10fastMallocEm(sizeof(ExternalStringImpl)));
    if (!string) GuestFault_nid_no_patch(caller);
    ExternalStringImpl value{};
    value.refCount = 2;
    value.length = length;
    value.data = characters;
    value.hashAndFlags = encoding | BufferExternal;
    value.free.callable = callable;
    WriteGuest(string, value, caller);
    decltype(free->callable) nullCallable = nullptr;
    WriteGuest(&free->callable, nullCallable, caller);
    return String(string);
}

String Adopt(StringBuffer* buffer, unsigned encoding, const char* caller) {
    if (!buffer) throw std::invalid_argument("WTF::StringImpl::adopt: null buffer");
    const unsigned length = ReadGuest(&buffer->length, caller);
    if (!length) return String(EmptyStringImpl());
    const void* const data = ReadGuest(&buffer->data, caller);
    auto* const storage = static_cast<StringImpl*>(_ZN3WTF10fastMallocEm(sizeof(StringImpl)));
    if (!storage) GuestFault_nid_no_patch(caller);
    const StringImpl value{2, length, data, encoding | BufferOwned};
    WriteGuest(storage, value, caller);
    void* const nullData = nullptr;
    WriteGuest(&buffer->data, nullData, caller);
    return String(storage);
}

}

extern "C" {

String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIDsEE(StringBuffer* buffer) {
    return Adopt(buffer, 0, __func__);
}

String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE(StringBuffer* buffer) {
    return Adopt(buffer, StringImplIs8Bit, __func__);
}

String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(const char16_t* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternal(characters, length, 0, free, __func__);
}

String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(const unsigned char* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternal(characters, length, StringImplIs8Bit, free, __func__);
}

}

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

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"

#include <new>
#include <stdexcept>
#include <utility>

namespace {

using namespace NKWebKit::WtfAbi;

String CreateExternal(const void* characters, unsigned length, unsigned encoding, ExternalStringFreeFunction* free) {
    if (!free) throw std::invalid_argument("WTF::ExternalStringImpl::create: null free function");
    auto* string = new (_ZN3WTF10fastMallocEm(sizeof(ExternalStringImpl))) ExternalStringImpl{};
    string->refCount = 2;
    string->length = length;
    string->data = characters;
    string->hashAndFlags = encoding | BufferExternal;
    string->free.callable = std::exchange(free->callable, nullptr);
    return String(string);
}

String Adopt(StringBuffer* buffer, unsigned encoding) {
    if (!buffer) throw std::invalid_argument("WTF::StringImpl::adopt: null buffer");
    if (!buffer->length) return String(EmptyStringImpl());
    void* storage = _ZN3WTF10fastMallocEm(sizeof(StringImpl));
    return String(new (storage) StringImpl{2, buffer->length, std::exchange(buffer->data, nullptr), encoding | BufferOwned});
}

}

extern "C" {

String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIDsEE(StringBuffer* buffer) {
    return Adopt(buffer, 0);
}

String APS5_VABI _ZN3WTF10StringImpl5adoptEONS_12StringBufferIhEE(StringBuffer* buffer) {
    return Adopt(buffer, StringImplIs8Bit);
}

String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(const char16_t* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternal(characters, length, 0, free);
}

String APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(const unsigned char* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternal(characters, length, StringImplIs8Bit, free);
}

}

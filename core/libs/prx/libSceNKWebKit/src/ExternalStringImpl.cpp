/*
 * Copyright (C) 2018 mce sys Ltd. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/ExternalStringImpl.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libSceNKWebKit/include/ExternalStringImplExports.hpp"

#include <cstddef>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace NKWebKit {
void* Allocate(std::size_t size, std::size_t alignment = 16);
}  // namespace NKWebKit

namespace {

using NKWebKit::WtfAbi::ExternalStringFreeFunction;
using NKWebKit::WtfAbi::ExternalStringImpl;
using NKWebKit::WtfAbi::ExternalStringImplRef;

constexpr unsigned MaxStringLength = static_cast<unsigned>(std::numeric_limits<int>::max());
constexpr unsigned RefCountIncrement = 2U;
constexpr unsigned Flag8BitBuffer = 1U << 2;
constexpr unsigned BufferExternal = 3U;

ExternalStringImplRef CreateExternalStringImpl(
    const void* characters, unsigned length, bool is8Bit, ExternalStringFreeFunction* free) {
    if (!free) throw std::invalid_argument("null WTF::Function reference");
    if (!free->callableWrapper) throw std::invalid_argument("null WTF::Function");
    if (!characters) throw std::invalid_argument("null WTF::ExternalStringImpl characters");
    const std::size_t unitSize = is8Bit ? 1U : 2U;
    const std::size_t maxByteLength = std::numeric_limits<unsigned>::max() - sizeof(NKWebKit::WtfAbi::StringImpl);
    if (length > MaxStringLength || std::size_t(length) > maxByteLength / unitSize) {
        throw std::length_error("WTF::ExternalStringImpl exceeds maximum length");
    }
    void* storage = NKWebKit::Allocate(sizeof(ExternalStringImpl));
    const unsigned hashAndFlags = (is8Bit ? Flag8BitBuffer : 0U) | BufferExternal;
    auto* impl = new (storage) ExternalStringImpl{
        {RefCountIncrement, length, characters, hashAndFlags},
        {std::exchange(free->callableWrapper, nullptr)}};
    return ExternalStringImplRef(impl);
}

}  // namespace

extern "C" {

ExternalStringImplRef APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE(
    const char16_t* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternalStringImpl(characters, length, false, free);
}

ExternalStringImplRef APS5_VABI _ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE(
    const unsigned char* characters, unsigned length, ExternalStringFreeFunction* free) {
    return CreateExternalStringImpl(characters, length, true, free);
}

}

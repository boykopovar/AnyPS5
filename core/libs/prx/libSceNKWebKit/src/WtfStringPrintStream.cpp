/*
 * Copyright (C) 2012-2017 Apple Inc. All rights reserved.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.cpp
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

#include "prx/libSceNKWebKit/include/WtfStringPrintStreamExports.hpp"
#include "prx/libSceNKWebKit/include/ArgumentReturnExports.hpp"
#include "prx/libSceNKWebKit/include/NoOpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::ExpectedString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfDumpAbi::StringPrintStream;

constexpr std::size_t MaxStringLength = 0x7FFFFFFF;
constexpr std::uint32_t Utf8ConversionOutOfMemory = 1;

void APS5_VABI Flush(StringPrintStream*) {
}

const void* const Vtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<const void*>(&_ZN3WTF17StringPrintStreamD1Ev),
    reinterpret_cast<const void*>(&_ZN3WTF17StringPrintStreamD0Ev),
    reinterpret_cast<const void*>(&_ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag),
    reinterpret_cast<const void*>(&Flush),
    reinterpret_cast<const void*>(&_ZN3WTF11PrintStream5beginEv),
    reinterpret_cast<const void*>(&_ZN3WTF11PrintStream3endEv),
};

StringPrintStream& Checked(StringPrintStream* self) {
    if (!self) throw std::invalid_argument("null WTF::StringPrintStream");
    if (!self->buffer || self->next >= self->size) throw std::invalid_argument("corrupt WTF::StringPrintStream");
    return *self;
}

bool UsesInlineBuffer(const StringPrintStream& stream) {
    return stream.buffer == stream.inlineBuffer;
}

void IncreaseSize(StringPrintStream& stream, std::size_t newSize) {
    if (newSize > (SIZE_MAX >> 1)) NotImplemented_nid_no_patch(__func__);
    const std::size_t size = newSize << 1;
    char* buffer = static_cast<char*>(_ZN3WTF10fastMallocEm(size));
    std::memcpy(buffer, stream.buffer, stream.next + 1);
    if (!UsesInlineBuffer(stream)) _ZN3WTF8fastFreeEPv(stream.buffer);
    stream.buffer = buffer;
    stream.size = size;
}

std::size_t Format(StringPrintStream& stream, const char* format, VaList* arguments) {
    const int written = vsnprintf_nid_postfix(stream.buffer + stream.next, stream.size - stream.next, format, arguments);
    if (written < 0) NotImplemented_nid_no_patch(__func__);
    return static_cast<std::size_t>(written);
}

const unsigned char* Bytes(const StringPrintStream& stream) {
    return reinterpret_cast<const unsigned char*>(stream.buffer);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF17StringPrintStreamC2Ev(StringPrintStream* self) {
    if (!self) throw std::invalid_argument("null WTF::StringPrintStream");
    self->vtable = &Vtable[2];
    self->buffer = self->inlineBuffer;
    self->next = 0;
    self->size = sizeof(self->inlineBuffer);
    self->buffer[0] = 0;
}

void APS5_VABI _ZN3WTF17StringPrintStreamC1Ev(StringPrintStream* self) {
    _ZN3WTF17StringPrintStreamC2Ev(self);
}

void APS5_VABI _ZN3WTF17StringPrintStreamD2Ev(StringPrintStream* self) {
    if (!self) throw std::invalid_argument("null WTF::StringPrintStream");
    if (!UsesInlineBuffer(*self)) _ZN3WTF8fastFreeEPv(self->buffer);
}

void APS5_VABI _ZN3WTF17StringPrintStreamD1Ev(StringPrintStream* self) {
    _ZN3WTF17StringPrintStreamD2Ev(self);
}

void APS5_VABI _ZN3WTF17StringPrintStreamD0Ev(StringPrintStream* self) {
    _ZN3WTF17StringPrintStreamD2Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag(StringPrintStream* self, const char* format, VaList* arguments) {
    StringPrintStream& stream = Checked(self);
    if (!format || !arguments) throw std::invalid_argument("WTF::StringPrintStream::vprintf: null argument");
    VaList firstPass = *arguments;
    const std::size_t wouldWrite = Format(stream, format, &firstPass);
    if (stream.next + wouldWrite + 1 <= stream.size) {
        stream.next += wouldWrite;
        return;
    }
    IncreaseSize(stream, stream.next + wouldWrite + 1);
    stream.next += Format(stream, format, arguments);
}

CString APS5_VABI _ZN3WTF17StringPrintStream9toCStringEv(StringPrintStream* self) {
    StringPrintStream& stream = Checked(self);
    CString result;
    _ZN3WTF7CStringC1EPKcm(&result, stream.buffer, stream.next);
    return result;
}

void APS5_VABI _ZN3WTF17StringPrintStream5resetEv(StringPrintStream* self) {
    StringPrintStream& stream = Checked(self);
    stream.next = 0;
    stream.buffer[0] = 0;
}

ExpectedString APS5_VABI _ZN3WTF17StringPrintStream11tryToStringEv(StringPrintStream* self) {
    StringPrintStream& stream = Checked(self);
    if (stream.next > MaxStringLength) return ExpectedString(Utf8ConversionOutOfMemory);
    return ExpectedString(_ZN3WTF6String8fromUTF8EPKhm(Bytes(stream), stream.next));
}

String APS5_VABI _ZN3WTF17StringPrintStream8toStringEv(StringPrintStream* self) {
    StringPrintStream& stream = Checked(self);
    return _ZN3WTF6String8fromUTF8EPKhm(Bytes(stream), stream.next);
}

String APS5_VABI _ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(StringPrintStream* self) {
    StringPrintStream& stream = Checked(self);
    return _ZN3WTF6String26fromUTF8WithLatin1FallbackEPKhm(Bytes(stream), stream.next);
}

}

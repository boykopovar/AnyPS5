// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.cpp
/*
 * Copyright (C) 2012 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/WtfPrintStreamExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfUtf8Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::UTF8ConversionError;
using NKWebKit::WtfDumpAbi::ExpectedString;
using NKWebKit::WtfDumpAbi::PrintStream;
using NKWebKit::WtfDumpAbi::StringPrintStream;

namespace {

constexpr std::size_t MaxStringLength = std::numeric_limits<std::int32_t>::max();

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

StringPrintStream& RequireWritableStream(StringPrintStream* stream, const char* function) {
    if (!stream) GuestFaultAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireWritable(stream, sizeof(*stream), function);
    return *stream;
}

const StringPrintStream& RequireReadableStream(const StringPrintStream* stream, const char* function) {
    if (!stream) GuestFaultAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireReadable(stream, sizeof(*stream), function);
    RequireReadable(stream->buffer, stream->next, function);
    return *stream;
}

void APS5_VABI StringPrintStreamFlush_nid_no_patch(PrintStream*) {}

PrintStream* APS5_VABI StringPrintStreamBegin_nid_no_patch(PrintStream* self) { return self; }

void APS5_VABI StringPrintStreamEnd_nid_no_patch(PrintStream*) {}

void* const StringPrintStreamVtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&_ZN3WTF17StringPrintStreamD1Ev),
    reinterpret_cast<void*>(&_ZN3WTF17StringPrintStreamD0Ev),
    reinterpret_cast<void*>(&_ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag),
    reinterpret_cast<void*>(&StringPrintStreamFlush_nid_no_patch),
    reinterpret_cast<void*>(&StringPrintStreamBegin_nid_no_patch),
    reinterpret_cast<void*>(&StringPrintStreamEnd_nid_no_patch),
};

}  // namespace

namespace NKWebKit::WtfDumpAbi {

StringPrintStream::StringPrintStream() : PrintStream{StringPrintStreamVtable + 2}, buffer(inlineBuffer), next(0), size(sizeof(inlineBuffer)) {
    buffer[0] = 0;
}

StringPrintStream::~StringPrintStream() {
    if (buffer != inlineBuffer) _ZN3WTF8fastFreeEPv(buffer);
}

void StringPrintStream::increaseSize(std::size_t newSize) {
    size = newSize << 1;
    char* const newBuffer = static_cast<char*>(_ZN3WTF10fastMallocEm(size));
    std::memcpy(newBuffer, buffer, next + 1);
    if (buffer != inlineBuffer) _ZN3WTF8fastFreeEPv(buffer);
    buffer = newBuffer;
}

void StringPrintStream::Vprintf(const char* format, const VaList& arguments) {
    VaList firstPassArguments = arguments;
    const int length = vsnprintf_nid_postfix(buffer + next, size - next, format, &firstPassArguments);
    if (length < 0 && !next) GuestFault_nid_no_patch(__func__);
    const std::size_t required = next + static_cast<std::size_t>(static_cast<std::int64_t>(length)) + 1;
    if (required > size) {
        increaseSize(required);
        VaList secondPassArguments = arguments;
        next += static_cast<std::size_t>(static_cast<std::int64_t>(vsnprintf_nid_postfix(buffer + next, size - next, format, &secondPassArguments)));
        return;
    }
    next = required - 1;
}

CString StringPrintStream::ToCString() const {
    CString result;
    _ZN3WTF7CStringC1EPKcm(&result, buffer, next);
    return result;
}

String StringPrintStream::ToString() const {
    return _ZN3WTF6String8fromUTF8EPKhm(reinterpret_cast<const unsigned char*>(buffer), next);
}

String StringPrintStream::ToStringWithLatin1Fallback() const {
    return _ZN3WTF6String26fromUTF8WithLatin1FallbackEPKhm(reinterpret_cast<const unsigned char*>(buffer), next);
}

void StringPrintStream::Reset() {
    next = 0;
    buffer[0] = 0;
}

}  // namespace NKWebKit::WtfDumpAbi

extern "C" {

void APS5_VABI _ZN3WTF17StringPrintStreamC1Ev(StringPrintStream* self) {
    new (&RequireWritableStream(self, __func__)) StringPrintStream();
}

void APS5_VABI _ZN3WTF17StringPrintStreamC2Ev(StringPrintStream* self) {
    new (&RequireWritableStream(self, __func__)) StringPrintStream();
}

void APS5_VABI _ZN3WTF17StringPrintStreamD1Ev(StringPrintStream* self) {
    RequireWritableStream(self, __func__).~StringPrintStream();
}

void APS5_VABI _ZN3WTF17StringPrintStreamD2Ev(StringPrintStream* self) {
    RequireWritableStream(self, __func__).~StringPrintStream();
}

void APS5_VABI _ZN3WTF17StringPrintStreamD0Ev(StringPrintStream* self) {
    RequireWritableStream(self, __func__).~StringPrintStream();
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag(StringPrintStream* self, const char* format, VaList* arguments) {
    const char* const caller = __func__;
    StringPrintStream& stream = RequireWritableStream(self, caller);
    if (!arguments) GuestFault_nid_no_patch(caller);
    RequireReadable(arguments, sizeof(*arguments), caller);
    stream.Vprintf(format, *arguments);
}

CString APS5_VABI _ZN3WTF17StringPrintStream9toCStringEv(StringPrintStream* self) {
    return RequireReadableStream(self, __func__).ToCString();
}

ExpectedString APS5_VABI _ZN3WTF17StringPrintStream11tryToStringEv(StringPrintStream* self) {
    const StringPrintStream& stream = RequireReadableStream(self, __func__);
    if (stream.next > MaxStringLength) return ExpectedString(ProgramNumber(UTF8ConversionError::OutOfMemory));
    return ExpectedString(stream.ToString());
}

String APS5_VABI _ZN3WTF17StringPrintStream8toStringEv(StringPrintStream* self) {
    return RequireReadableStream(self, __func__).ToString();
}

String APS5_VABI _ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv(StringPrintStream* self) {
    return RequireReadableStream(self, __func__).ToStringWithLatin1Fallback();
}

void APS5_VABI _ZN3WTF17StringPrintStream5resetEv(StringPrintStream* self) {
    const char* const caller = __func__;
    StringPrintStream& stream = RequireWritableStream(self, caller);
    RequireWritable(stream.buffer, 1, caller);
    stream.Reset();
}

}

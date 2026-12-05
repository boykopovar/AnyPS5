/*
 * Copyright (C) 2012-2023 Apple Inc. All rights reserved.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp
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

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfStringDumpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfPrintStreamExports.hpp"

#include <cstdarg>
#include <cstddef>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfDumpAbi::PrintStream;

using VprintfFunction = void (APS5_VABI*)(PrintStream*, const char*, VaList*);
using BeginFunction = PrintStream* (APS5_VABI*)(PrintStream*);
using EndFunction = void (APS5_VABI*)(PrintStream*);

template<typename TFunction>
TFunction Slot(PrintStream& out, std::size_t slot) {
    return reinterpret_cast<TFunction>(const_cast<void*>(out.vtable[slot]));
}

PrintStream& Checked(PrintStream* out) {
    if (!out || !out->vtable) throw std::invalid_argument("null WTF::PrintStream");
    return *out;
}

const char* Data(const CString& string) {
    return string.buffer ? reinterpret_cast<const char*>(string.buffer + 1) : nullptr;
}

}

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(PrintStream* self, const char* format, ...) {
    PrintStream& out = Checked(self);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    Slot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    Slot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(PrintStream* self, const char* format, ...) {
    PrintStream& out = Checked(self);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    Slot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    Slot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEPKc(PrintStream* out, const char* string) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%s", string);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(PrintStream* out, const CString* string) {
    if (!string) throw std::invalid_argument("null WTF::CString");
    _ZN3WTF13printInternalERNS_11PrintStreamEPKc(out, Data(*string));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE(PrintStream* out, const String* string) {
    Checked(out);
    if (!string) throw std::invalid_argument("null WTF::String");
    if (!string->impl) {
        _ZN3WTF13printInternalERNS_11PrintStreamEPKc(out, "");
        return;
    }
    _ZN3WTF13printInternalERNS_11PrintStreamEPKNS_10StringImplE(out, string->impl);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEb(PrintStream* out, bool value) {
    PrintStream& outer = Checked(out);
    PrintStream* stream = Slot<BeginFunction>(outer, NKWebKit::WtfDumpAbi::PrintStreamBegin)(&outer);
    _ZN3WTF13printInternalERNS_11PrintStreamEPKc(stream, value ? "true" : "false");
    Slot<EndFunction>(outer, NKWebKit::WtfDumpAbi::PrintStreamEnd)(&outer);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEi(PrintStream* out, int value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%d", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEj(PrintStream* out, unsigned value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%u", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEa(PrintStream* out, signed char value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%d", static_cast<int>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEh(PrintStream* out, unsigned char value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%u", static_cast<unsigned>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEs(PrintStream* out, short value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%d", static_cast<int>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEt(PrintStream* out, unsigned short value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%u", static_cast<unsigned>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEl(PrintStream* out, std::int64_t value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%ld", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEm(PrintStream* out, std::uint64_t value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%lu", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEx(PrintStream* out, long long value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%lld", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEy(PrintStream* out, unsigned long long value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%llu", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEd(PrintStream* out, double value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%lf", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEf(PrintStream* out, float value) {
    _ZN3WTF13printInternalERNS_11PrintStreamEd(out, static_cast<double>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(PrintStream* out, NKWebKit::WtfDumpAbi::RawPointer value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%p", value.value);
}

void APS5_VABI _ZN3WTF13dumpCharacterERNS_11PrintStreamEc(PrintStream* out, char value) {
    _ZN3WTF11PrintStream6printfEPKcz(out, "%c", value);
}

}

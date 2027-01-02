// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ClockType.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/JSArrayBufferView.cpp
/*
 * Copyright (C) 2012-2023 Apple Inc. All rights reserved.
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
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 * Copyright (C) 2013-2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstddef>

using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfDumpAbi::Print;
using NKWebKit::WtfDumpAbi::Printf_nid_no_patch;
using NKWebKit::WtfDumpAbi::PrintStream;
using NKWebKit::WtfDumpAbi::PrintStreamVprintf;
using NKWebKit::WtfDumpAbi::PrintValue;
using NKWebKit::WtfDumpAbi::Slot;
using NKWebKit::WtfDumpAbi::TypedArrayMode;
using NKWebKit::WtfDumpAbi::VprintfFunction;

namespace {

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

PrintStream& Require(PrintStream* out, const char* function) {
    if (!out) GuestFaultAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireReadable(out, sizeof(*out), function);
    return *out;
}

const char* NameOf(WTF::ClockType type) {
    switch (type) {
    case WTF::ClockType::Wall:
        return "Wall";
    case WTF::ClockType::Monotonic:
        return "Monotonic";
    case WTF::ClockType::Approximate:
        return "Approximate";
    }
    GuestFault_nid_no_patch(__func__);
}

const char* NameOfFlags(TypedArrayMode mode) {
    switch (static_cast<std::uint8_t>(mode)) {
    case 0x10:
        return "FastTypedArray";
    case 0x30:
        return "OversizeTypedArray";
    case 0x58:
        return "WastefulTypedArray";
    case 0x5a:
        return "GrowableSharedWastefulTypedArray";
    case 0x5b:
        return "GrowableSharedAutoLengthWastefulTypedArray";
    case 0x5c:
        return "ResizableNonSharedWastefulTypedArray";
    case 0x5d:
        return "ResizableNonSharedAutoLengthWastefulTypedArray";
    case 0x88:
        return "DataViewMode";
    case 0x8a:
        return "GrowableSharedDataViewMode";
    case 0x8b:
        return "GrowableSharedAutoLengthDataViewMode";
    case 0x8c:
        return "ResizableNonSharedDataViewMode";
    case 0x8d:
        return "ResizableNonSharedAutoLengthDataViewMode";
    default:
        GuestFault_nid_no_patch(__func__);
    }
}

const char* NameOf(TypedArrayMode mode) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) return NameOfFlags(mode);
    switch (mode) {
    case TypedArrayMode::FastTypedArray:
        return "FastTypedArray";
    case TypedArrayMode::OversizeTypedArray:
        return "OversizeTypedArray";
    case TypedArrayMode::WastefulTypedArray:
        return "WastefulTypedArray";
    case TypedArrayMode::DataViewMode:
        return "DataViewMode";
    }
    GuestFault_nid_no_patch(__func__);
}

}  // namespace

namespace NKWebKit::WtfDumpAbi {

void APS5_VABI Printf_nid_no_patch(PrintStream& out, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void PrintValue(PrintStream& out, const char* value) { Printf_nid_no_patch(out, "%s", value); }

void PrintValue(PrintStream& out, bool value) { Print(out, value ? "true" : "false"); }

void PrintValue(PrintStream& out, int value) { Printf_nid_no_patch(out, "%d", value); }

void PrintValue(PrintStream& out, unsigned value) { Printf_nid_no_patch(out, "%u", value); }

void PrintValue(PrintStream& out, std::size_t value) { Printf_nid_no_patch(out, "%lu", value); }

void PrintValue(PrintStream& out, double value) { Printf_nid_no_patch(out, "%lf", value); }

void PrintValue(PrintStream& out, const void* value) { Printf_nid_no_patch(out, "%p", value); }

void PrintValue(PrintStream& out, const CString& value) {
    RequireReadable(&value, sizeof(value), __func__);
    if (value.buffer) RequireReadable(value.buffer, sizeof(*value.buffer), __func__);
    PrintValue(out, value.buffer ? reinterpret_cast<const char*>(value.buffer + 1) : static_cast<const char*>(nullptr));
}

}  // namespace NKWebKit::WtfDumpAbi

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(PrintStream* self, const char* format, ...) {
    PrintStream& out = Require(self, __func__);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(PrintStream* self, const char* format, ...) {
    PrintStream& out = Require(self, __func__);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    Slot<VprintfFunction>(out, PrintStreamVprintf)(&out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void APS5_VABI _ZN3WTF13dumpCharacterERNS_11PrintStreamEc(PrintStream* out, char value) {
    Printf_nid_no_patch(Require(out, __func__), "%c", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEPKc(PrintStream* out, const char* string) {
    PrintValue(Require(out, __func__), string);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE(PrintStream* out, const CString* string) {
    const char* const caller = __func__;
    PrintStream& stream = Require(out, caller);
    if (!string) GuestFault_nid_no_patch(caller);
    RequireReadable(string, sizeof(*string), caller);
    PrintValue(stream, *string);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEb(PrintStream* out, bool value) {
    PrintValue(Require(out, __func__), value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEa(PrintStream* out, signed char value) {
    PrintValue(Require(out, __func__), static_cast<int>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEh(PrintStream* out, unsigned char value) {
    PrintValue(Require(out, __func__), static_cast<unsigned>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEs(PrintStream* out, short value) {
    PrintValue(Require(out, __func__), static_cast<int>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEt(PrintStream* out, unsigned short value) {
    PrintValue(Require(out, __func__), static_cast<unsigned>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEi(PrintStream* out, int value) {
    PrintValue(Require(out, __func__), value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEj(PrintStream* out, unsigned value) {
    PrintValue(Require(out, __func__), value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEl(PrintStream* out, std::int64_t value) {
    Printf_nid_no_patch(Require(out, __func__), "%ld", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEm(PrintStream* out, std::uint64_t value) {
    Printf_nid_no_patch(Require(out, __func__), "%lu", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEx(PrintStream* out, long long value) {
    Printf_nid_no_patch(Require(out, __func__), "%lld", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEy(PrintStream* out, unsigned long long value) {
    Printf_nid_no_patch(Require(out, __func__), "%llu", value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEf(PrintStream* out, float value) {
    PrintValue(Require(out, __func__), static_cast<double>(value));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEd(PrintStream* out, double value) {
    PrintValue(Require(out, __func__), value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE(PrintStream* out, const void* value) {
    PrintValue(Require(out, __func__), value);
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE(PrintStream* out, WTF::ClockType type) {
    Print(Require(out, __func__), NameOf(type));
}

void APS5_VABI _ZN3WTF13printInternalERNS_11PrintStreamEN3JSC14TypedArrayModeE(PrintStream* out, TypedArrayMode mode) {
    Print(Require(out, __func__), NameOf(mode));
}

}

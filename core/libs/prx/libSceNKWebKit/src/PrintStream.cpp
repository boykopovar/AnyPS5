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

#include "prx/libSceNKWebKit/include/PrintStreamExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

using NKWebKit::WtfDumpAbi::PrintStream;

using VprintfFunction = void (APS5_VABI*)(PrintStream*, const char*, VaList*);

static_assert(NKWebKit::WtfDumpAbi::PrintStreamVprintf == 2);

void RequireReadableGuestBytes(const void* pointer, std::size_t size, const char* function) {
    if (!size) return;
    if (!pointer) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, size);
    if (!GuestReadable_nid_no_patch(pointer, size))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

VprintfFunction ReadVprintfSlot(PrintStream* out, const char* function) {
    if (!out) throw std::invalid_argument("null WTF::PrintStream");
    RequireReadableGuestBytes(out, sizeof(PrintStream), function);
    void* const* vtablePtr = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtablePtr, out, sizeof(vtablePtr)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!vtablePtr) throw std::invalid_argument("null WTF::PrintStream");
    const std::size_t byteOffset = NKWebKit::WtfDumpAbi::PrintStreamVprintf * sizeof(void*);
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(vtablePtr);
    if (byteOffset > std::numeric_limits<std::uintptr_t>::max() - baseAddress)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    const void* slotAddress = reinterpret_cast<const void*>(baseAddress + byteOffset);
    RequireReadableGuestBytes(slotAddress, sizeof(void*), function);
    void* slotValue = nullptr;
    if (!GuestCopyIn_nid_no_patch(&slotValue, slotAddress, sizeof(slotValue)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!slotValue || !GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(slotValue)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return reinterpret_cast<VprintfFunction>(slotValue);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF11PrintStream20printfVariableFormatEPKcz(PrintStream* self, const char* format, ...) {
    const auto vprintfFn = ReadVprintfSlot(self, __func__);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    vprintfFn(self, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    vprintfFn(self, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void APS5_VABI _ZN3WTF11PrintStream6printfEPKcz(PrintStream* self, const char* format, ...) {
    const auto vprintfFn = ReadVprintfSlot(self, __func__);
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    vprintfFn(self, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    vprintfFn(self, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

}

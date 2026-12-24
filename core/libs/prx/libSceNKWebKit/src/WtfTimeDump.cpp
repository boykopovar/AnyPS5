/*
 * Copyright (C) 2012-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2012-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2016 Apple Inc. All rights reserved.
 * Copyright (C) 2018 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/Seconds.cpp,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WallTime.cpp,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MonotonicTime.cpp,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/TimeWithDynamicClockType.cpp,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ClockType.cpp,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.h,
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp and
 * https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/ASCIILiteral.cpp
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
 * Copyright (C) 2012-2019 Apple Inc. All rights reserved.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MediaTime.cpp
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WtfTimeDumpExports.hpp"
#include "SceTypes.hpp"

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using NKWebKit::WtfDumpAbi::PrintStream;

using VprintfFunction = void (APS5_VABI*)(PrintStream*, const char*, VaList*);
using BeginFunction = PrintStream* (APS5_VABI*)(PrintStream*);
using EndFunction = void (APS5_VABI*)(PrintStream*);

void RequireReadableGuestBytes(const void* pointer, std::size_t size, const char* function) {
    if (!size) return;
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null guest pointer");
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, size);
    if (!GuestReadable_nid_no_patch(pointer, size))
        throw std::invalid_argument(std::string(function) + ": unreadable guest memory");
}

template<typename TFunction>
TFunction ReadSlot(PrintStream* out, std::size_t slot, const char* function) {
    if (!out) throw std::invalid_argument("null WTF::PrintStream");
    RequireReadableGuestBytes(out, sizeof(void*), function);
    void* const* vtablePtr = nullptr;
    if (!GuestCopyIn_nid_no_patch(&vtablePtr, out, sizeof(vtablePtr)))
        throw std::invalid_argument(std::string(function) + ": unreadable WTF::PrintStream");
    if (!vtablePtr) throw std::invalid_argument("null WTF::PrintStream");
    const std::size_t byteOffset = slot * sizeof(void*);
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(vtablePtr);
    if (byteOffset > std::numeric_limits<std::uintptr_t>::max() - baseAddress)
        throw std::invalid_argument(std::string(function) + ": WTF::PrintStream vtable offset overflows");
    const void* slotAddress = reinterpret_cast<const void*>(baseAddress + byteOffset);
    RequireReadableGuestBytes(slotAddress, sizeof(void*), function);
    void* slotValue = nullptr;
    if (!GuestCopyIn_nid_no_patch(&slotValue, slotAddress, sizeof(slotValue)))
        throw std::invalid_argument(std::string(function) + ": unreadable WTF::PrintStream vtable slot");
    if (!slotValue) throw std::invalid_argument(std::string(function) + ": empty WTF::PrintStream vtable slot");
    if (!GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(slotValue)))
        throw std::invalid_argument(std::string(function) + ": WTF::PrintStream vtable slot is not executable");
    return reinterpret_cast<TFunction>(slotValue);
}

std::string CopyGuestCString(const char* characters, const char* function) {
    if (!characters) throw std::invalid_argument(std::string(function) + ": null WTF::ASCIILiteral string");
    constexpr std::size_t BlockSize = 4096;
    std::string result;
    const auto* cursor = reinterpret_cast<const unsigned char*>(characters);
    for (;;) {
        const std::size_t block = BlockSize - reinterpret_cast<std::uintptr_t>(cursor) % BlockSize;
        unsigned char chunk[BlockSize];
        if (!GuestCopyIn_nid_no_patch(chunk, cursor, block))
            throw std::invalid_argument(std::string(function) + ": unreadable WTF::ASCIILiteral string");
        if (const void* terminator = std::memchr(chunk, '\0', block)) {
            result.append(reinterpret_cast<const char*>(chunk),
                          static_cast<std::size_t>(static_cast<const unsigned char*>(terminator) - chunk));
            return result;
        }
        result.append(reinterpret_cast<const char*>(chunk), block);
        cursor += block;
    }
}

void APS5_VABI Printf_nid_no_patch(PrintStream* out, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
    ReadSlot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf, "WTF::PrintStream::vprintf")(out, format, reinterpret_cast<VaList*>(arguments));
    __builtin_sysv_va_end(arguments);
#else
    std::va_list arguments;
    va_start(arguments, format);
    ReadSlot<VprintfFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamVprintf, "WTF::PrintStream::vprintf")(out, format, reinterpret_cast<VaList*>(arguments));
    va_end(arguments);
#endif
}

void PrintInternal(PrintStream* out, const char* string) {
    Printf_nid_no_patch(out, "%s", string);
}

void PrintInternal(PrintStream* out, double value) {
    Printf_nid_no_patch(out, "%lf", value);
}

void PrintInternal(PrintStream* out, std::int64_t value) {
    Printf_nid_no_patch(out, "%ld", value);
}

void PrintInternal(PrintStream* out, std::uint32_t value) {
    Printf_nid_no_patch(out, "%u", value);
}

void PrintInternal(PrintStream* out, WTF::ClockType type);

struct PrintStreamScope {
    PrintStream* out{nullptr};
    EndFunction endFn{nullptr};
    bool active{true};

    ~PrintStreamScope() {
        if (!active || !endFn) return;
        try {
            endFn(out);
        } catch (...) {
        }
    }
};

template<typename TPrint>
void PrintWithStream(PrintStream* out, TPrint print) {
    const auto beginFn = ReadSlot<BeginFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamBegin, "WTF::PrintStream::begin");
    const auto endFn = ReadSlot<EndFunction>(out, NKWebKit::WtfDumpAbi::PrintStreamEnd, "WTF::PrintStream::end");
    PrintStream* stream = beginFn(out);
    PrintStreamScope scope{out, endFn};
    print(stream);
    scope.active = false;
    endFn(out);
}

template<typename... TValues>
void Print(PrintStream* out, const TValues&... values) {
    PrintWithStream(out, [&](PrintStream* stream) { (PrintInternal(stream, values), ...); });
}

const char* ClockTypeName(WTF::ClockType type) {
    switch (type) {
    case WTF::ClockType::Wall:
        return "Wall";
    case WTF::ClockType::Monotonic:
        return "Monotonic";
    case WTF::ClockType::Approximate:
        return "Approximate";
    }
    return nullptr;
}

void PrintInternal(PrintStream* out, WTF::ClockType type) {
    Print(out, ClockTypeName(type));
}

}  // namespace

extern "C" {

void APS5_VABI _ZNK3WTF7Seconds4dumpERNS_11PrintStreamE(const WTF::Seconds* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    WTF::Seconds value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::Seconds");
    Print(out, value.m_value, " sec");
}

void APS5_VABI _ZNK3WTF8WallTime4dumpERNS_11PrintStreamE(const WTF::WallTime* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    WTF::WallTime value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::WallTime");
    Print(out, "Wall(", value.m_value, " sec)");
}

void APS5_VABI _ZNK3WTF13MonotonicTime4dumpERNS_11PrintStreamE(const WTF::MonotonicTime* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    WTF::MonotonicTime value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::MonotonicTime");
    Print(out, "Monotonic(", value.m_value, " sec)");
}

void APS5_VABI _ZNK3WTF24TimeWithDynamicClockType4dumpERNS_11PrintStreamE(const WTF::TimeWithDynamicClockType* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    WTF::TimeWithDynamicClockType value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::TimeWithDynamicClockType");
    if (!ClockTypeName(value.m_type)) throw std::invalid_argument(__func__);
    Print(out, value.m_type, "(", value.m_value, " sec)");
}

void APS5_VABI _ZNK3WTF9MediaTime4dumpERNS_11PrintStreamE(const WTF::MediaTime* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    WTF::MediaTime value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::MediaTime");
    Print(out, "{");
    if (!(value.m_timeFlags & WTF::MediaTime::DoubleValue)) {
        const std::int64_t timeValue = value.m_timeValue;
        const std::uint32_t timeScale = value.m_timeScale;
        Print(out, timeValue, "/", timeScale, " = ");
    }
    Print(out, _ZNK3WTF9MediaTime8toDoubleEv(&value), "}");
}

void APS5_VABI _ZNK3WTF12ASCIILiteral4dumpERNS_11PrintStreamE(const NKWebKit::HttpAbi::ASCIILiteral* self, PrintStream* out) {
    if (!self || !out) throw std::invalid_argument(__func__);
    const char* characters = nullptr;
    if (!GuestCopyIn_nid_no_patch(&characters, &self->characters, sizeof(characters)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable WTF::ASCIILiteral");
    if (!characters) {
        Print(out, static_cast<const char*>(nullptr));
        return;
    }
    PrintWithStream(out, [&](PrintStream* stream) {
        const std::string text = CopyGuestCString(characters, __func__);
        PrintInternal(stream, text.c_str());
    });
}

}

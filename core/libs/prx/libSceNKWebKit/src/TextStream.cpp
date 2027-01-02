/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Research In Motion Limited. All rights reserved.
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

// Derived from Source/WTF/wtf/text/TextStream.cpp, Source/WTF/wtf/Seconds.cpp and Source/WTF/wtf/URL.cpp (WebKit c55364d53f97)

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/WindowsFormatting.hpp"
#include "prx/libSceJsc/src/WtfStringBuilderProgram.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

#include "WtfStringBuilderScope.hpp"

namespace {

using NKWebKit::WtfAbi::Indent;
using NKWebKit::WtfAbi::IsMultiLine;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilderScope;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::TextStream;
using NKWebKit::WtfAbi::URL;

constexpr unsigned NumberRespectingIntegers = 1 << 1;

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

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

TextStream& Checked(TextStream* stream, const char* caller) {
    if (!stream) throw std::invalid_argument("null WTF::TextStream");
    RequireWritable(stream, sizeof(*stream), caller);
    return *stream;
}

int TruncateToInt(double value) {
    if (!(value > -2147483649.0 && value < 2147483648.0)) return std::numeric_limits<int>::min();
    return static_cast<int>(value);
}

bool HasFractions(double value) {
    constexpr double epsilon = 0.0001;
    return std::fabs(value - static_cast<double>(TruncateToInt(value))) > epsilon;
}

template<typename T> TextStream& AppendNumber(TextStream& stream, T value) {
    char buffer[32];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer) - 1, value);
    if (result.ec != std::errc{}) throw std::runtime_error("WTF integer formatting failed");
    *result.ptr = 0;
    NKWebKit::WtfAbi::AppendCString(StringBuilderScope(stream.text).builder, buffer);
    return stream;
}

TextStream& AppendFixedWidth(TextStream& stream, double value) {
    auto text = NKWebKit::WtfAbi::NumberToFixedWidthString(value, 2);
    NKWebKit::WtfAbi::AppendAdapted(StringBuilderScope(stream.text).builder, text.data(), static_cast<unsigned>(text.size()));
    return stream;
}

TextStream& AppendNumberRespectingIntegers(TextStream& stream, double value) {
    if (HasFractions(value)) return AppendFixedWidth(stream, value);
    return AppendNumber(stream, TruncateToInt(value));
}

TextStream& AppendCString(TextStream& stream, const char* string) {
    NKWebKit::WtfAbi::AppendCString(StringBuilderScope(stream.text).builder, string);
    return stream;
}

TextStream& AppendString(TextStream& stream, const StringImpl* string) {
    NKWebKit::WtfAbi::AppendString(StringBuilderScope(stream.text).builder, string);
    return stream;
}

TextStream& AppendFloatingPoint(TextStream& stream, double value) {
    if (NKWebKit::WtfAbi::FormattingFlags(stream) & NumberRespectingIntegers) return AppendNumberRespectingIntegers(stream, value);
    return AppendFixedWidth(stream, value);
}

void WriteIndent(TextStream& stream) {
    if (!IsMultiLine(stream)) return;
    for (int i = 0; i < Indent(stream); ++i) AppendCString(stream, "  ");
}

}  // namespace

namespace NKWebKit::WtfAbi {

std::size_t StreamSize(const TextStream& stream) {
    if (Jsc::WtfAbi::GetStringBuilderProgram() == Jsc::WtfAbi::StringBuilderProgram::Legacy) return sizeof(LegacyTextStream);
    return IsLegacy(stream.text) ? sizeof(LegacyTextStream) : sizeof(TextStream);
}

int& Indent(TextStream& stream) {
    return IsLegacy(stream.text) ? reinterpret_cast<LegacyTextStream&>(stream).indent : stream.indent;
}

bool IsMultiLine(const TextStream& stream) {
    return IsLegacy(stream.text) ? reinterpret_cast<const LegacyTextStream&>(stream).multiLineMode : stream.multiLineMode;
}

unsigned FormattingFlags(const TextStream& stream) {
    return IsLegacy(stream.text) ? reinterpret_cast<const LegacyTextStream&>(stream).formattingFlags : stream.formattingFlags;
}

void SetFormattingFlags(TextStream& stream, unsigned flags) {
    if (IsLegacy(stream.text)) reinterpret_cast<LegacyTextStream&>(stream).formattingFlags = flags;
    else stream.formattingFlags = static_cast<std::uint8_t>(flags);
}

void AppendRespectingIntegers(TextStream& stream, double value) {
    AppendNumberRespectingIntegers(stream, value);
}

}  // namespace NKWebKit::WtfAbi

extern "C" {

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEb(TextStream* self, bool value) {
    return AppendCString(Checked(self, __func__), value ? "1" : "0");
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEc(TextStream* self, char value) {
    auto& stream = Checked(self, __func__);
    NKWebKit::WtfAbi::AppendCharacter(StringBuilderScope(stream.text).builder, static_cast<unsigned char>(value));
    return stream;
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEi(TextStream* self, int value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEj(TextStream* self, unsigned value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEl(TextStream* self, std::int64_t value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEm(TextStream* self, std::uint64_t value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEx(TextStream* self, long long value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEy(TextStream* self, unsigned long long value) {
    return AppendNumber(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEf(TextStream* self, float value) {
    return AppendFloatingPoint(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEd(TextStream* self, double value) {
    return AppendFloatingPoint(Checked(self, __func__), value);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEPKc(TextStream* self, const char* string) {
    return AppendCString(Checked(self, __func__), string);
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsEPKv(TextStream* self, const void* pointer) {
    auto& stream = Checked(self, __func__);
    auto text = LibcDetail::FormatPointer("%p", pointer);
    return AppendCString(stream, text.c_str());
}

TextStream& APS5_VABI _ZN3WTF10TextStreamlsERKNS_6StringE(TextStream* self, const String& string) {
    const char* const caller = __func__;
    return AppendString(Checked(self, caller), ReadGuest(&string.impl, caller));
}

String APS5_VABI _ZN3WTF10TextStream7releaseEv(TextStream* self) {
    auto& stream = Checked(self, __func__);
    StringBuilderScope scope(stream.text);
    String result = NKWebKit::WtfAbi::ToString(scope.builder);
    NKWebKit::WtfAbi::Clear(scope.builder);
    return result;
}

void APS5_VABI _ZN3WTF10TextStream10startGroupEv(TextStream* self) {
    auto& stream = Checked(self, __func__);
    if (IsMultiLine(stream)) {
        AppendCString(stream, "\n");
        WriteIndent(stream);
        AppendCString(stream, "(");
        ++Indent(stream);
    } else {
        AppendCString(stream, " (");
    }
}

void APS5_VABI _ZN3WTF10TextStream8endGroupEv(TextStream* self) {
    auto& stream = Checked(self, __func__);
    AppendCString(stream, ")");
    if (IsMultiLine(stream)) --Indent(stream);
}

void APS5_VABI _ZN3WTF10TextStream8nextLineEv(TextStream* self) {
    auto& stream = Checked(self, __func__);
    if (IsMultiLine(stream)) {
        AppendCString(stream, "\n");
        WriteIndent(stream);
    } else {
        AppendCString(stream, " ");
    }
}

void APS5_VABI _ZN3WTF10TextStream11writeIndentEv(TextStream* self) {
    WriteIndent(Checked(self, __func__));
}

TextStream& APS5_VABI _ZN3WTFlsERNS_10TextStreamENS_7SecondsE(TextStream& stream, WTF::Seconds seconds) {
    auto& checked = Checked(&stream, __func__);
    AppendFloatingPoint(checked, seconds.m_value);
    return AppendCString(checked, "s");
}

TextStream& APS5_VABI _ZN3WTFlsERNS_10TextStreamERKNS_3URLE(TextStream& stream, const URL& url) {
    const char* const caller = __func__;
    return AppendString(Checked(&stream, caller), ReadGuest(&url.impl, caller));
}

}

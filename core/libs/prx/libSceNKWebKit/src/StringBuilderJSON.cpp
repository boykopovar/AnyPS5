/*
 * Copyright (C) 2010-2018 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>. All rights reserved.
 * Copyright (C) 2017 Mozilla Foundation. All rights reserved.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/StringBuilderJSON.cpp

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "WtfStringBuilderScope.hpp"

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;

constexpr unsigned MaxLength = 0x7FFFFFFF;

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

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

void CopyGuestOutBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

constexpr unsigned char EscapedFormsForJSON[0x100] = {
    'u', 'u', 'u', 'u', 'u', 'u', 'u', 'u',
    'b', 't', 'n', 'u', 'f', 'r', 'u', 'u',
    'u', 'u', 'u', 'u', 'u', 'u', 'u', 'u',
    'u', 'u', 'u', 'u', 'u', 'u', 'u', 'u',
    0,   0,  '\"', 0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,  '\\', 0,   0,   0,
};

char LowerNibbleToLowercaseHex(unsigned value) {
    return "0123456789abcdef"[value & 15];
}

template<typename OutputCharacterType, typename InputCharacterType>
void AppendQuotedJSONStringInternal(std::vector<OutputCharacterType>& output, const InputCharacterType* input, unsigned length) {
    for (auto* end = input + length; input != end; ++input) {
        unsigned character = *input;
        if (character <= 0xFF) {
            auto escaped = EscapedFormsForJSON[character];
            if (!escaped) {
                output.push_back(static_cast<OutputCharacterType>(character));
                continue;
            }
            output.push_back('\\');
            output.push_back(escaped);
            if (escaped == 'u') {
                output.push_back('0');
                output.push_back('0');
                output.push_back(LowerNibbleToLowercaseHex(character >> 4));
                output.push_back(LowerNibbleToLowercaseHex(character));
            }
            continue;
        }
        if (character < 0xD800 || character > 0xDFFF) {
            output.push_back(static_cast<OutputCharacterType>(character));
            continue;
        }
        auto next = input + 1;
        if (character <= 0xDBFF && next != end && *next >= 0xDC00 && *next <= 0xDFFF) {
            output.push_back(static_cast<OutputCharacterType>(character));
            output.push_back(static_cast<OutputCharacterType>(*next));
            ++input;
            continue;
        }
        unsigned upper = character >> 8;
        unsigned lower = character & 0xFF;
        output.push_back('\\');
        output.push_back('u');
        output.push_back(LowerNibbleToLowercaseHex(upper >> 4));
        output.push_back(LowerNibbleToLowercaseHex(upper));
        output.push_back(LowerNibbleToLowercaseHex(lower >> 4));
        output.push_back(LowerNibbleToLowercaseHex(lower));
    }
}

unsigned RoundUpToPowerOfTwo(unsigned value) {
    value--;
    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;
    value++;
    return value;
}

template<typename OutputCharacterType>
void WriteQuotedOutput(StringBuilder& builder, StringImpl* buffer, unsigned builderLength, const StringImpl* impl, const void* implData, unsigned stringLength, bool stringIs8Bit, const char* caller) {
    std::vector<OutputCharacterType> output;
    output.reserve(static_cast<std::size_t>(stringLength) * 6 + 2);
    output.push_back('"');
    if (impl && stringLength) {
        if (!implData) GuestFault_nid_no_patch(caller);
        if (stringIs8Bit) {
            std::vector<unsigned char> input(stringLength);
            CopyGuestInBytes(input.data(), implData, stringLength, caller);
            AppendQuotedJSONStringInternal(output, input.data(), stringLength);
        } else if constexpr (sizeof(OutputCharacterType) == sizeof(char16_t)) {
            std::vector<char16_t> input(stringLength);
            CopyGuestInBytes(input.data(), implData, static_cast<std::size_t>(stringLength) * sizeof(char16_t), caller);
            AppendQuotedJSONStringInternal(output, input.data(), stringLength);
        }
    }
    output.push_back('"');
    auto* const characters = static_cast<OutputCharacterType*>(const_cast<void*>(ReadGuest(&buffer->data, caller)));
    if (!characters) GuestFault_nid_no_patch(caller);
    CopyGuestOutBytes(characters + builderLength, output.data(), output.size() * sizeof(OutputCharacterType), caller);
    WriteGuest(&builder.length, builderLength + static_cast<unsigned>(output.size()), caller);
}

void AppendQuotedJSONStringChecked(StringBuilder& builder, const String& string, const char* caller) {
    if (NKWebKit::WtfAbi::HasOverflowed(builder)) return;
    const StringImpl* impl = ReadGuest(&string.impl, caller);
    unsigned stringLength = impl ? ReadGuest(&impl->length, caller) : 0;
    bool stringIs8Bit = !impl || (ReadGuest(&impl->hashAndFlags, caller) & 4);
    unsigned builderLength = ReadGuest(&builder.length, caller);
    std::uint64_t maximumCapacityRequired = std::uint64_t(builderLength) + 2 + std::uint64_t(stringLength) * 6;
    if (maximumCapacityRequired > 0xFFFFFFFFULL) return NKWebKit::WtfAbi::DidOverflow(builder);
    unsigned allocationSize = static_cast<unsigned>(maximumCapacityRequired);
    allocationSize = std::max(allocationSize, RoundUpToPowerOfTwo(allocationSize));
    if (allocationSize > MaxLength) return NKWebKit::WtfAbi::DidOverflow(builder);
    if (NKWebKit::WtfAbi::Is8Bit(builder) && !stringIs8Bit) NKWebKit::WtfAbi::AllocateBufferUpConvert(builder, allocationSize);
    else NKWebKit::WtfAbi::ReserveCapacity(builder, allocationSize);
    if (NKWebKit::WtfAbi::HasOverflowed(builder)) return;
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) builder.string = String();
    impl = ReadGuest(&string.impl, caller);
    if (!impl) {
        stringLength = 0;
        stringIs8Bit = true;
    }
    const void* implData = impl ? ReadGuest(&impl->data, caller) : nullptr;
    StringImpl* const buffer = ReadGuest(&builder.buffer, caller);
    if (!buffer) GuestFault_nid_no_patch(caller);
    builderLength = ReadGuest(&builder.length, caller);
    if (ReadGuest(&buffer->hashAndFlags, caller) & 4) {
        if (!stringIs8Bit) throw std::logic_error("16-bit string for an 8-bit WTF::StringBuilder buffer");
        WriteQuotedOutput<unsigned char>(builder, buffer, builderLength, impl, implData, stringLength, true, caller);
    } else {
        WriteQuotedOutput<char16_t>(builder, buffer, builderLength, impl, implData, stringLength, stringIs8Bit, caller);
    }
}

}  // namespace

void NKWebKit::WtfAbi::AppendQuotedJSONString(StringBuilder& builder, const String& string) {
    AppendQuotedJSONStringChecked(builder, string, __func__);
}

void APS5_VABI _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(StringBuilder* self, const String& argument) {
    if (!self) throw std::invalid_argument("null WTF::StringBuilder");
    static_cast<void>(ReadGuest(reinterpret_cast<const std::array<std::byte, sizeof(StringBuilder)>*>(self), __func__));
    NKWebKit::WtfAbi::StringBuilderScope scope(*self);
    AppendQuotedJSONStringChecked(scope.builder, &argument == &self->string ? scope.builder.string : argument, __func__);
}

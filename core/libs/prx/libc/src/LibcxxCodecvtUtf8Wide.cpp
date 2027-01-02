//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/locale.cpp

#include "prx/libc/include/LibcxxCodecvtUtf8Wide.hpp"
#include "prx/libc/include/CodecvtUtf.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWindow.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

using GuestLocale::LibcxxFacet;

constexpr int Ok = 0;
constexpr int Partial = 1;
constexpr int Error = 2;
constexpr int NoConv = 3;
constexpr std::uint32_t GenerateHeader = 2;
constexpr std::uint32_t ConsumeHeader = 4;
constexpr std::array<std::uint8_t, 3> Header{0xef, 0xbb, 0xbf};

struct WideCodecvt {
    LibcxxFacet base;
    const void* locale;
};

struct Utf8Codecvt {
    WideCodecvt base;
    std::uint64_t maxcode;
    std::uint32_t mode;
};

static_assert(offsetof(WideCodecvt, locale) == 0x10 && sizeof(WideCodecvt) == 0x18);
static_assert(offsetof(Utf8Codecvt, maxcode) == 0x18 && offsetof(Utf8Codecvt, mode) == 0x20);

Utf8Codecvt ReadFacet(const void* self) {
    Utf8Codecvt facet{};
    GuestCopyInOrThrow(&facet, self, sizeof(facet), "libc++ codecvt_utf8<wchar_t>: unreadable facet");
    return facet;
}

template <typename TElement>
void WriteNext(TElement** next, TElement* value) {
    GuestCopyOutOrThrow(next, &value, sizeof(value), "libc++ codecvt_utf8<wchar_t>: unwritable next pointer");
}

template <typename TElement>
std::size_t Count(const TElement* first, const TElement* last) {
    const auto start = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if ((start == 0) != (end == 0) || end < start || (end - start) % sizeof(TElement) != 0)
        throw std::invalid_argument("libc++ codecvt_utf8<wchar_t>: invalid range");
    return (end - start) / sizeof(TElement);
}

class Decoder {
public:
    Decoder(const Utf8Codecvt& facet, const char* first, std::size_t count)
        : source(first, count, "libc++ codecvt_utf8<wchar_t>: unreadable source range"), count(count), maxcode(facet.maxcode) {
        if ((facet.mode & ConsumeHeader) != 0 && count >= Header.size() && ByteAt(0) == Header[0] && ByteAt(1) == Header[1] && ByteAt(2) == Header[2])
            position = Header.size();
    }

    bool AtEnd() const { return position == count; }
    std::size_t Position() const { return position; }

    int Next(char16_t& character) {
        const auto available = count - position;
        const std::uint32_t first = ByteAt(0);
        std::uint32_t value = first;
        std::size_t length = 1;
        if (first >= 0x80) {
            if (first < 0xc2 || first >= 0xf0) return Error;
            length = first < 0xe0 ? 2 : 3;
            if (available < length) return Partial;
            const std::uint32_t second = ByteAt(1);
            if (first == 0xe0 ? (second & 0xe0) != 0xa0 : first == 0xed ? (second & 0xe0) != 0x80 : (second & 0xc0) != 0x80) return Error;
            value = (first & 0x1f) << 6 | (second & 0x3f);
            if (length == 3) {
                const std::uint32_t third = ByteAt(2);
                if ((third & 0xc0) != 0x80) return Error;
                value = (first & 0x0f) << 12 | (second & 0x3f) << 6 | (third & 0x3f);
            }
        }
        if (value > maxcode) return Error;
        character = static_cast<char16_t>(value);
        position += length;
        return Ok;
    }

private:
    std::uint8_t ByteAt(std::size_t offset) { return static_cast<std::uint8_t>(source[position + offset]); }

    GuestSourceWindow<char> source;
    std::size_t count;
    std::uint64_t maxcode;
    std::size_t position = 0;
};

void APS5_VABI DeleteWideCodecvt(LibcxxFacet* self) {
    _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

template <typename TResult, typename... TArguments>
TResult APS5_VABI UnsupportedConversion(TArguments...) {
    NotImplemented_nid_no_patch("std::__1::codecvt<wchar_t, char, __mbstate_t>");
}

const GuestLocale::LibcxxCodecvtVtable<char16_t> WideCodecvtVtable{
    0, &libcxxWideCodecvtType_nid_no_patch,
    {_ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix, DeleteWideCodecvt, _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix},
    UnsupportedConversion, UnsupportedConversion, UnsupportedConversion, UnsupportedConversion,
    UnsupportedConversion, UnsupportedConversion, UnsupportedConversion,
};

}

extern "C" {

void APS5_VABI _ZNSt3__17codecvtIwc11__mbstate_tEC2Em_nid_postfix(GuestLocale::LibcxxFacet* self, std::size_t refs) {
    const WideCodecvt constructed{{&WideCodecvtVtable.facet, static_cast<std::int64_t>(refs) - 1}, nullptr};
    GuestCopyOutOrThrow(self, &constructed, sizeof(constructed), "libc++ codecvt<wchar_t>: unwritable facet");
}

void APS5_VABI _ZNSt3__17codecvtIwc11__mbstate_tED2Ev_nid_postfix(GuestLocale::LibcxxFacet* self) {
    WideCodecvt facet{};
    GuestCopyInOrThrow(&facet, self, sizeof(facet), "libc++ codecvt<wchar_t>: unreadable facet");
    facet.base.vtable = &WideCodecvtVtable.facet;
    GuestCopyOutOrThrow(self, &facet.base.vtable, sizeof(facet.base.vtable), "libc++ codecvt<wchar_t>: unwritable facet");
    if (facet.locale != nullptr) free_nid_postfix(const_cast<void*>(facet.locale));
    _ZNSt3__16locale5facetD2Ev_nid_postfix(self);
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE6do_outER11__mbstate_tPKwS5_RS5_PcS7_RS7__nid_postfix(
    const void* self, void*, const char16_t* from, const char16_t* fromEnd, const char16_t** fromNext, char* to, char* toEnd, char** toNext
) {
    const auto facet = ReadFacet(self);
    const auto inCount = Count(from, fromEnd);
    const auto outCount = Count(to, toEnd);
    GuestSourceWindow<char16_t> source(from, inCount, "libc++ codecvt_utf8<wchar_t>: unreadable source range");
    GuestDestinationWindow<char> destination(to, "libc++ codecvt_utf8<wchar_t>: unwritable destination range");
    std::size_t read = 0;
    std::size_t written = 0;
    const auto put = [&](const std::array<std::uint8_t, 3>& bytes, std::size_t length) {
        if (outCount - written < length) return false;
        for (std::size_t i = 0; i < length; ++i) destination.Put(static_cast<char>(bytes[i]));
        written += length;
        return true;
    };
    int result = (facet.mode & GenerateHeader) != 0 && !put(Header, Header.size()) ? Partial : Ok;
    for (; result == Ok && read < inCount; ++read) {
        const std::uint32_t value = source[read];
        if ((value & 0xf800) == 0xd800 || value > facet.maxcode) {
            result = Error;
            break;
        }
        std::array<std::uint8_t, 3> bytes{static_cast<std::uint8_t>(value)};
        std::size_t length = 1;
        if (value >= 0x800) {
            bytes = {static_cast<std::uint8_t>(0xe0 | value >> 12), static_cast<std::uint8_t>(0x80 | (value >> 6 & 0x3f)), static_cast<std::uint8_t>(0x80 | (value & 0x3f))};
            length = 3;
        } else if (value >= 0x80) {
            bytes = {static_cast<std::uint8_t>(0xc0 | value >> 6), static_cast<std::uint8_t>(0x80 | (value & 0x3f))};
            length = 2;
        }
        if (!put(bytes, length)) {
            result = Partial;
            break;
        }
    }
    destination.Flush();
    WriteNext(fromNext, from + read);
    WriteNext(toNext, to + written);
    return result;
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE5do_inER11__mbstate_tPKcS5_RS5_PwS7_RS7__nid_postfix(
    const void* self, void*, const char* from, const char* fromEnd, const char** fromNext, char16_t* to, char16_t* toEnd, char16_t** toNext
) {
    const auto inCount = Count(from, fromEnd);
    const auto outCount = Count(to, toEnd);
    Decoder decoder(ReadFacet(self), from, inCount);
    GuestDestinationWindow<char16_t> destination(to, "libc++ codecvt_utf8<wchar_t>: unwritable destination range");
    std::size_t written = 0;
    int result = Ok;
    while (!decoder.AtEnd() && written < outCount) {
        char16_t character = 0;
        result = decoder.Next(character);
        if (result != Ok) break;
        destination.Put(character);
        ++written;
    }
    destination.Flush();
    WriteNext(fromNext, from + decoder.Position());
    WriteNext(toNext, to + written);
    return result == Ok && !decoder.AtEnd() ? Partial : result;
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE10do_unshiftER11__mbstate_tPcS4_RS4__nid_postfix(const void*, void*, char* to, char*, char** toNext) {
    WriteNext(toNext, to);
    return NoConv;
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE11do_encodingEv_nid_postfix(const void*) {
    return 0;
}

bool APS5_VABI _ZNKSt3__114__codecvt_utf8IwE16do_always_noconvEv_nid_postfix(const void*) {
    return false;
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE9do_lengthER11__mbstate_tPKcS5_m_nid_postfix(
    const void* self, void*, const char* from, const char* fromEnd, std::size_t max
) {
    Decoder decoder(ReadFacet(self), from, Count(from, fromEnd));
    char16_t character = 0;
    for (std::size_t count = 0; count < max && !decoder.AtEnd() && decoder.Next(character) == Ok; ++count) {}
    return static_cast<int>(decoder.Position());
}

int APS5_VABI _ZNKSt3__114__codecvt_utf8IwE13do_max_lengthEv_nid_postfix(const void* self) {
    return (ReadFacet(self).mode & ConsumeHeader) != 0 ? 6 : 3;
}

}

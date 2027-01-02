/* Derived from Microsoft STL stl/inc/xlocale (219514876ea86491de191ceaa88632616bbc0f19) */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
/* Also adapted from https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/src/locale.cpp */
//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#include "prx/libc/include/CodecvtUtf.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include "prx/libc/include/LibcxxCodecvtUtf8Wide.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix;
}

namespace {

constexpr int Ok = 0;
constexpr int Partial = 1;
constexpr int Error = 2;
constexpr int NoConv = 3;
constexpr std::uint32_t GenerateHeader = 2;
constexpr std::uint32_t ConsumeHeader = 4;
constexpr std::uintptr_t MaxcodeOffset = 0x10;
constexpr std::uintptr_t ModeOffset = 0x18;

struct UtfCodecvtFacet {
    GuestLocale::Facet base;
    std::uint64_t maxcode;
    std::uint32_t mode;
};

static_assert(offsetof(UtfCodecvtFacet, maxcode) == MaxcodeOffset);
static_assert(offsetof(UtfCodecvtFacet, mode) == ModeOffset);

template<typename TElement>
using InFunction = int (APS5_VABI*)(const void* self, void* state, const char* first1, const char* last1, const char** mid1, TElement* first2, TElement* last2, TElement** mid2);

template<typename TValue>
TValue ReadAt(std::uintptr_t address, std::uintptr_t offset, const char* message) {
    if (address > std::numeric_limits<std::uintptr_t>::max() - offset)
        throw std::invalid_argument("UTF codecvt: invalid facet address");
    TValue value = 0;
    GuestCopyInOrThrow(&value, reinterpret_cast<const void*>(address + offset), sizeof(value), message);
    return value;
}

template<typename TElement>
int VirtualIn(const void* self, void* state, const char* first1, const char* last1, const char** mid1, TElement* first2, TElement* last2, TElement** mid2) {
    const auto vtable = ReadAt<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(self), 0, "UTF codecvt: unreadable facet vtable");
    const auto in = ReadAt<std::uintptr_t>(vtable, offsetof(GuestLocale::CodecvtVtable, in), "UTF codecvt: unreadable facet vtable");
    return reinterpret_cast<InFunction<TElement>>(in)(self, state, first1, last1, mid1, first2, last2, mid2);
}

template<typename TValue>
TValue ReadMode(const void* self) {
    return ReadAt<TValue>(reinterpret_cast<std::uintptr_t>(self), ModeOffset, "UTF codecvt: unreadable facet mode");
}

std::uint64_t ReadMaxcode(const void* self) {
    return ReadAt<std::uint64_t>(reinterpret_cast<std::uintptr_t>(self), MaxcodeOffset, "UTF codecvt: unreadable facet maximum code");
}

template<typename TValue>
TValue ReadState(const void* state) {
    TValue value = 0;
    GuestCopyInOrThrow(&value, state, sizeof(value), "UTF codecvt: unreadable shift state");
    return value;
}

template<typename TValue>
void WriteState(void* state, TValue value) {
    GuestCopyOutOrThrow(state, &value, sizeof(value), "UTF codecvt: unwritable shift state");
}

template<typename TElement>
void WriteNext(TElement** next, TElement* first) {
    GuestCopyOutOrThrow(next, &first, sizeof(first), "UTF codecvt: unwritable next pointer");
}

template<typename TSource, typename TDestination>
void CheckRanges(const TSource* first1, const TSource* last1, const TDestination* first2, const TDestination* last2) {
    if (reinterpret_cast<std::uintptr_t>(last1) < reinterpret_cast<std::uintptr_t>(first1) || reinterpret_cast<std::uintptr_t>(last2) < reinterpret_cast<std::uintptr_t>(first2))
        throw std::invalid_argument("UTF codecvt: range ends before it starts");
}

template<typename T>
void WriteLibcxxNext(T** next, T* first) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(next, &first, sizeof(first));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("libc++ codecvt<char,char>: unwritable next pointer");
}

template<typename TElement, typename TIn>
int CodecvtUtfLength(const void* self, void* state, const char* first, const char* last, std::size_t count, TIn in) {
    if (self == nullptr || state == nullptr || (first == nullptr) != (last == nullptr) || (first != nullptr && last < first))
        throw std::invalid_argument("UTF codecvt: invalid length arguments");
    if (first == nullptr) return 0;
    const char* cursor = first;
    while (count > 0 && cursor != last) {
        const char* mid1 = nullptr;
        TElement element{};
        TElement* mid2 = nullptr;
        const int result = in(self, state, cursor, last, &mid1, &element, &element + 1, &mid2);
        if (result == NoConv) {
            const std::size_t remaining = static_cast<std::size_t>(last - cursor);
            cursor += remaining < count ? remaining : count;
            break;
        }
        if (result != Ok) break;
        if (mid2 == &element + 1) --count;
        if (mid1 == cursor && mid2 == &element) break;
        cursor = mid1;
    }
    const std::ptrdiff_t consumed = cursor - first;
    constexpr auto maxResult = static_cast<std::ptrdiff_t>(std::numeric_limits<int>::max());
    return static_cast<int>(consumed > maxResult ? maxResult : consumed);
}

const void* const* TypeInfoVptr(LibcException::TypeInfoVtable& vtable) {
    return reinterpret_cast<const void* const*>(&vtable) + 2;
}

constexpr std::int64_t PublicBase = 2;

const LibcException::TypeRecord LibcxxCodecvtBaseType {
    TypeInfoVptr(_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix), "NSt3__112codecvt_baseE", nullptr,
};

const LibcException::MultipleTypeRecord<2> LibcxxUtf32CodecvtType {
    TypeInfoVptr(_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix),
    "NSt3__17codecvtIDic11__mbstate_tEE", 0, 2,
    {{&_ZTINSt3__16locale5facetE_nid_postfix, PublicBase}, {&LibcxxCodecvtBaseType, PublicBase}},
};

template<typename TElement>
std::size_t CheckedLibcxxCount(const TElement* first, const TElement* last) {
    const auto start = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if ((start == 0) != (end == 0) || end < start || (end - start) % sizeof(TElement) != 0)
        throw std::invalid_argument("libc++ codecvt<char32_t,char>: invalid range");
    return (end - start) / sizeof(TElement);
}

enum class LibcxxUtf8DecodeStatus {
    Ok,
    Partial,
    Error,
};

LibcxxUtf8DecodeStatus DecodeLibcxxUtf8Scalar(
    GuestSourceWindow<char>& source, std::size_t inCount, std::size_t inIndex,
    char32_t& scalar, std::size_t& consumed
) {
    const auto byteAt = [&](std::size_t offset) -> std::uint8_t {
        return static_cast<std::uint8_t>(source[inIndex + offset]);
    };
    const std::size_t available = inCount - inIndex;
    const std::uint8_t c1 = byteAt(0);
    if (c1 < 0x80u) {
        scalar = static_cast<char32_t>(c1);
        consumed = 1;
        return LibcxxUtf8DecodeStatus::Ok;
    }
    if (c1 < 0xC2u) return LibcxxUtf8DecodeStatus::Error;
    if (c1 < 0xE0u) {
        if (available < 2) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c2 = byteAt(1);
        if ((c2 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
        scalar = static_cast<char32_t>(((c1 & 0x1Fu) << 6) | (c2 & 0x3Fu));
        consumed = 2;
        return LibcxxUtf8DecodeStatus::Ok;
    }
    if (c1 < 0xF0u) {
        if (available < 2) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c2 = byteAt(1);
        switch (c1) {
        case 0xE0u:
            if ((c2 & 0xE0u) != 0xA0u) return LibcxxUtf8DecodeStatus::Error;
            break;
        case 0xEDu:
            if ((c2 & 0xE0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
            break;
        default:
            if ((c2 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
            break;
        }
        if (available < 3) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c3 = byteAt(2);
        if ((c3 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
        scalar = static_cast<char32_t>(((c1 & 0x0Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu));
        consumed = 3;
        return LibcxxUtf8DecodeStatus::Ok;
    }
    if (c1 < 0xF5u) {
        if (available < 2) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c2 = byteAt(1);
        switch (c1) {
        case 0xF0u:
            if (!(0x90u <= c2 && c2 <= 0xBFu)) return LibcxxUtf8DecodeStatus::Error;
            break;
        case 0xF4u:
            if ((c2 & 0xF0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
            break;
        default:
            if ((c2 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
            break;
        }
        if (available < 3) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c3 = byteAt(2);
        if ((c3 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
        if (available < 4) return LibcxxUtf8DecodeStatus::Partial;
        const std::uint8_t c4 = byteAt(3);
        if ((c4 & 0xC0u) != 0x80u) return LibcxxUtf8DecodeStatus::Error;
        const std::uint32_t t =
            (static_cast<std::uint32_t>(c1 & 0x07u) << 18) |
            (static_cast<std::uint32_t>(c2 & 0x3Fu) << 12) |
            (static_cast<std::uint32_t>(c3 & 0x3Fu) << 6) |
            static_cast<std::uint32_t>(c4 & 0x3Fu);
        if (t > 0x10FFFFu) return LibcxxUtf8DecodeStatus::Error;
        scalar = static_cast<char32_t>(t);
        consumed = 4;
        return LibcxxUtf8DecodeStatus::Ok;
    }
    return LibcxxUtf8DecodeStatus::Error;
}

int APS5_VABI LibcxxUtf32DoOut_nid_no_patch(
    const void*, void*, const char32_t* frm, const char32_t* frmEnd, const char32_t** frmNxt,
    char* to, char* toEnd, char** toNxt
) {
    const std::size_t inCount = CheckedLibcxxCount(frm, frmEnd);
    const std::size_t outCount = CheckedLibcxxCount(to, toEnd);
    if (inCount == 0) {
        WriteNext(frmNxt, frm);
        WriteNext(toNxt, to);
        return Ok;
    }
    GuestSourceWindow<char32_t> source(frm, inCount, "libc++ codecvt<char32_t,char>: unreadable source range");
    GuestDestinationWindow<char> destination(to, "libc++ codecvt<char32_t,char>: unwritable destination range");
    std::size_t inIndex = 0;
    std::size_t outIndex = 0;
    int result = Ok;
    for (; inIndex < inCount; ++inIndex) {
        const std::uint32_t wc = static_cast<std::uint32_t>(source[inIndex]);
        if ((wc & 0xFFFFF800u) == 0x00D800u || wc > 0x10FFFFu) {
            result = Error;
            break;
        }
        std::array<std::uint8_t, 4> encoded{};
        std::size_t length = 0;
        if (wc < 0x000080u) {
            encoded[0] = static_cast<std::uint8_t>(wc);
            length = 1;
        } else if (wc < 0x000800u) {
            encoded[0] = static_cast<std::uint8_t>(0xC0u | (wc >> 6));
            encoded[1] = static_cast<std::uint8_t>(0x80u | (wc & 0x3Fu));
            length = 2;
        } else if (wc < 0x010000u) {
            encoded[0] = static_cast<std::uint8_t>(0xE0u | (wc >> 12));
            encoded[1] = static_cast<std::uint8_t>(0x80u | ((wc & 0x0FC0u) >> 6));
            encoded[2] = static_cast<std::uint8_t>(0x80u | (wc & 0x003Fu));
            length = 3;
        } else {
            encoded[0] = static_cast<std::uint8_t>(0xF0u | (wc >> 18));
            encoded[1] = static_cast<std::uint8_t>(0x80u | ((wc & 0x03F000u) >> 12));
            encoded[2] = static_cast<std::uint8_t>(0x80u | ((wc & 0x000FC0u) >> 6));
            encoded[3] = static_cast<std::uint8_t>(0x80u | (wc & 0x00003Fu));
            length = 4;
        }
        if (outCount - outIndex < length) {
            result = Partial;
            break;
        }
        for (std::size_t byteIndex = 0; byteIndex < length; ++byteIndex)
            destination.Put(static_cast<char>(encoded[byteIndex]));
        outIndex += length;
    }
    destination.Flush();
    WriteNext(frmNxt, frm + inIndex);
    WriteNext(toNxt, outIndex == 0 ? to : to + outIndex);
    return result;
}

int APS5_VABI LibcxxUtf32DoIn_nid_no_patch(
    const void*, void*, const char* frm, const char* frmEnd, const char** frmNxt,
    char32_t* to, char32_t* toEnd, char32_t** toNxt
) {
    const std::size_t inCount = CheckedLibcxxCount(frm, frmEnd);
    const std::size_t outCount = CheckedLibcxxCount(to, toEnd);
    if (inCount == 0 || outCount == 0) {
        WriteNext(frmNxt, frm);
        WriteNext(toNxt, to);
        return inCount == 0 ? Ok : Partial;
    }
    GuestSourceWindow<char> source(frm, inCount, "libc++ codecvt<char32_t,char>: unreadable source range");
    GuestDestinationWindow<char32_t> destination(to, "libc++ codecvt<char32_t,char>: unwritable destination range");
    std::size_t inIndex = 0;
    std::size_t outIndex = 0;
    int result = Ok;
    while (inIndex < inCount && outIndex < outCount) {
        char32_t scalar = 0;
        std::size_t consumed = 0;
        const LibcxxUtf8DecodeStatus status = DecodeLibcxxUtf8Scalar(source, inCount, inIndex, scalar, consumed);
        if (status == LibcxxUtf8DecodeStatus::Error) {
            result = Error;
            break;
        }
        if (status == LibcxxUtf8DecodeStatus::Partial) {
            result = Partial;
            break;
        }
        destination.Put(scalar);
        inIndex += consumed;
        ++outIndex;
    }
    if (result == Ok && inIndex < inCount) result = Partial;
    destination.Flush();
    WriteNext(frmNxt, frm + inIndex);
    WriteNext(toNxt, to + outIndex);
    return result;
}

int APS5_VABI LibcxxUtf32DoUnshift_nid_no_patch(const void*, void*, char* to, char*, char** toNxt) {
    WriteNext(toNxt, to);
    return NoConv;
}

int APS5_VABI LibcxxUtf32DoEncoding_nid_no_patch(const void*) {
    return 0;
}

bool APS5_VABI LibcxxUtf32DoAlwaysNoconv_nid_no_patch(const void*) {
    return false;
}

int APS5_VABI LibcxxUtf32DoLength_nid_no_patch(const void*, void*, const char* frm, const char* frmEnd, std::size_t mx) {
    const std::size_t inCount = CheckedLibcxxCount(frm, frmEnd);
    if (inCount == 0 || mx == 0) return 0;
    GuestSourceWindow<char> source(frm, inCount, "libc++ codecvt<char32_t,char>: unreadable source range");
    std::size_t inIndex = 0;
    for (std::size_t count = 0; inIndex < inCount && count < mx; ++count) {
        const auto firstByte = static_cast<std::uint8_t>(source[inIndex]);
        const std::size_t remaining = inCount - inIndex;
        if ((firstByte >= 0xF0u && remaining < 4) || (firstByte >= 0xE0u && remaining < 3)) break;
        char32_t scalar = 0;
        std::size_t consumed = 0;
        if (DecodeLibcxxUtf8Scalar(source, inCount, inIndex, scalar, consumed) != LibcxxUtf8DecodeStatus::Ok) break;
        inIndex += consumed;
    }
    return static_cast<int>(inIndex);
}

int APS5_VABI LibcxxUtf32DoMaxLength_nid_no_patch(const void*) {
    return 4;
}

void APS5_VABI LibcxxUtf32Delete_nid_no_patch(GuestLocale::LibcxxFacet*) {
    throw std::invalid_argument("libc++ codecvt<char32_t,char>: cannot delete the static facet");
}

}

extern "C" {

void APS5_VABI CodecvtUtf16Destroy_nid_no_patch(void* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
}
APS5_EXPORT("Oeo9tUbzW7s", CodecvtUtf16Destroy_nid_no_patch);

void APS5_VABI CodecvtUtf16Delete_nid_no_patch(void* self) {
    CodecvtUtf16Destroy_nid_no_patch(self);
    _ZdlPv_nid_postfix(self);
}

bool APS5_VABI CodecvtUtf16AlwaysNoconv_nid_no_patch(const void*) {
    return false;
}

int APS5_VABI CodecvtUtf16MaxLength_nid_no_patch(const void* self) {
    const auto mode = ReadMode<std::uint32_t>(self);
    return (mode & ConsumeHeader) != 0 ? 9 : (mode & GenerateHeader) != 0 ? 7 : 6;
}
APS5_EXPORT("BvRS0cGTd6I", CodecvtUtf16MaxLength_nid_no_patch);

int APS5_VABI CodecvtUtf16Encoding_nid_no_patch(const void*) {
    return 0;
}

int APS5_VABI CodecvtUtf16In_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char16_t* first2, char16_t* last2, char16_t** mid2) {
    WriteNext(mid1, first1);
    WriteNext(mid2, first2);
    if (first1 == last1 || first2 == last2) return Partial;
    CheckRanges(first1, last1, first2, last2);
    const std::uint64_t maxcode = ReadMaxcode(self);
    const auto mode = ReadMode<std::uint32_t>(self);
    const auto initial = ReadState<std::uint16_t>(state);
    std::uint16_t pending = initial;
    const char* const begin = first1;
    GuestSourceWindow<char> source(begin, static_cast<std::size_t>(last1 - begin), "UTF codecvt: unreadable source range");
    GuestDestinationWindow<char16_t> destination(first2, "UTF codecvt: unwritable destination range");
    const char* next1 = first1;
    char16_t* next2 = first2;
    const auto read = [&](const char* position) { return static_cast<unsigned char>(source[static_cast<std::size_t>(position - begin)]); };
    const auto put = [&](char16_t value) {
        destination.Put(value);
        ++next2;
    };
    const auto finish = [&](int result) {
        destination.Flush();
        if (pending != initial) WriteState(state, pending);
        WriteNext(mid1, next1);
        WriteNext(mid2, next2);
        return result;
    };
    while (next1 != last1 && next2 != last2) {
        unsigned char byte = read(next1);
        std::uint64_t value;
        int extra;
        int skip;
        if (pending > 1) {
            if (byte < 0x80 || 0xc0 <= byte) return finish(Error);
            ++next1;
            put(static_cast<char16_t>(pending | (byte & 0x3f)));
            pending = 1;
            continue;
        }
        if (byte < 0x80) {
            value = byte;
            extra = 0;
        } else if (byte < 0xc0) {
            ++next1;
            return finish(Error);
        } else if (byte < 0xe0) {
            value = byte & 0x1f;
            extra = 1;
        } else if (byte < 0xf0) {
            value = byte & 0x0f;
            extra = 2;
        } else if (byte < 0xf8) {
            value = byte & 0x07;
            extra = 3;
        } else {
            value = byte & 0x03;
            extra = byte < 0xfc ? 4 : 5;
        }
        skip = extra < 3 ? 0 : 1;
        first1 = next1;
        if (extra == 0) {
            ++next1;
        } else if (last1 - next1 < extra + 1 - skip) {
            break;
        } else {
            for (++next1; skip < extra; --extra, ++next1) {
                if ((byte = read(next1)) < 0x80 || 0xc0 <= byte) return finish(Error);
                value = value << 6 | (byte & 0x3f);
            }
        }
        if (0 < skip) value <<= 6;
        if ((maxcode < 0x10ffff ? maxcode : 0x10ffff) < value) return finish(Error);
        if (0xffff < value) {
            put(static_cast<char16_t>(0xd800 | ((value >> 10) - 0x0040)));
            pending = static_cast<std::uint16_t>(0xdc00 | (value & 0x03ff));
            continue;
        }
        if (skip != 0) {
            if (next1 == last1) {
                next1 = first1;
                break;
            }
            if ((byte = read(next1++)) < 0x80 || 0xc0 <= byte) return finish(Error);
            value |= byte & 0x3f;
        }
        if (pending == 0) {
            pending = 1;
            if ((mode & ConsumeHeader) != 0 && value == 0xfeff) {
                finish(Ok);
                const int result = VirtualIn<char16_t>(self, state, next1, last1, mid1, first2, last2, mid2);
                if (result == Partial) {
                    WriteState<std::uint16_t>(state, 0);
                    WriteNext(mid1, first1);
                }
                return result;
            }
        }
        put(static_cast<char16_t>(value));
    }
    return finish(first1 == next1 ? Partial : Ok);
}

int APS5_VABI CodecvtUtf16Out_nid_no_patch(const void* self, void* state, const char16_t* first1, const char16_t* last1, const char16_t** mid1, char* first2, char* last2, char** mid2) {
    WriteNext(mid1, first1);
    WriteNext(mid2, first2);
    if (first1 == last1 || first2 == last2) return Partial;
    CheckRanges(first1, last1, first2, last2);
    const auto mode = ReadMode<std::uint32_t>(self);
    const auto initial = ReadState<std::uint16_t>(state);
    std::uint16_t pending = initial;
    GuestSourceWindow<char16_t> source(first1, static_cast<std::size_t>(last1 - first1), "UTF codecvt: unreadable source range");
    GuestDestinationWindow<char> destination(first2, "UTF codecvt: unwritable destination range");
    const char16_t* next1 = first1;
    char* next2 = first2;
    const auto put = [&](char value) {
        destination.Put(value);
        ++next2;
    };
    const auto finish = [&](int result) {
        destination.Flush();
        if (pending != initial) WriteState(state, pending);
        WriteNext(mid1, next1);
        WriteNext(mid2, next2);
        return result;
    };
    while (next1 != last1 && next2 != last2) {
        std::uint64_t value;
        const auto word = static_cast<std::uint16_t>(source[static_cast<std::size_t>(next1 - first1)]);
        bool save = false;
        if (1 < pending) {
            if (word < 0xdc00 || 0xe000 <= word) return finish(Error);
            value = static_cast<std::uint64_t>((pending << 10) | (word - 0xdc00));
        } else if (0xd800 <= word && word < 0xdc00) {
            value = static_cast<std::uint64_t>((word - 0xd800 + 0x0040) << 10);
            save = true;
        } else {
            value = word;
        }
        char lead;
        int extra;
        if (value < 0x0080) {
            lead = static_cast<char>(value);
            extra = 0;
        } else if (value < 0x0800) {
            lead = static_cast<char>(0xc0 | value >> 6);
            extra = 1;
        } else if (value < 0x10000) {
            lead = static_cast<char>(0xe0 | value >> 12);
            extra = 2;
        } else {
            lead = static_cast<char>(0xf0 | value >> 18);
            extra = 3;
        }
        int count = extra < 3 ? extra + 1 : save ? 1 : 3;
        if (last2 - next2 < count) break;
        if (pending == 0 && (mode & GenerateHeader) != 0) {
            if (last2 - next2 < 3 + count) break;
            put('\xef');
            put('\xbb');
            put('\xbf');
        }
        ++next1;
        if (save || extra < 3) {
            put(lead);
            --count;
        }
        for (; 0 < count; --count) put(static_cast<char>((value >> 6 * --extra & 0x3f) | 0x80));
        pending = static_cast<std::uint16_t>(save ? value >> 10 : 1);
    }
    return finish(first1 == next1 ? Partial : Ok);
}

int APS5_VABI CodecvtUtf16Unshift_nid_no_patch(const void*, void* state, char* first, char*, char** next) {
    WriteNext(next, first);
    return ReadState<std::uint16_t>(state) > 1 ? Error : Ok;
}
APS5_EXPORT("RYTHR81Y-Mc", CodecvtUtf16Unshift_nid_no_patch);

int APS5_VABI CodecvtUtf16Length_nid_no_patch(const void* self, void* state, const char* first, const char* last, std::size_t count) {
    return CodecvtUtfLength<char16_t>(self, state, first, last, count, CodecvtUtf16In_nid_no_patch);
}
APS5_EXPORT("lynApfiP6Lw", CodecvtUtf16Length_nid_no_patch);

void APS5_VABI CodecvtUtf32Destroy_nid_no_patch(void* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
}

void APS5_VABI CodecvtUtf32Delete_nid_no_patch(void* self) {
    CodecvtUtf32Destroy_nid_no_patch(self);
    _ZdlPv_nid_postfix(self);
}

bool APS5_VABI CodecvtUtf32AlwaysNoconv_nid_no_patch(const void*) {
    return false;
}

int APS5_VABI CodecvtUtf32MaxLength_nid_no_patch(const void* self) {
    return (ReadMode<std::uint8_t>(self) & (GenerateHeader | ConsumeHeader)) != 0 ? 9 : 6;
}
APS5_EXPORT("E5NdzqEmWuY", CodecvtUtf32MaxLength_nid_no_patch);

int APS5_VABI CodecvtUtf32Encoding_nid_no_patch(const void* self) {
    return (ReadMode<std::uint8_t>(self) & (GenerateHeader | ConsumeHeader)) != 0 ? -1 : 0;
}
APS5_EXPORT("DDnr3lDwW8I", CodecvtUtf32Encoding_nid_no_patch);

int APS5_VABI CodecvtUtf32In_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char32_t* first2, char32_t* last2, char32_t** mid2) {
    WriteNext(mid1, first1);
    WriteNext(mid2, first2);
    if (first1 == last1 || first2 == last2) return Partial;
    CheckRanges(first1, last1, first2, last2);
    const std::uint64_t maxcode = ReadMaxcode(self);
    const auto mode = ReadMode<std::uint32_t>(self);
    const auto initial = ReadState<char>(state);
    char started = initial;
    GuestSourceWindow<char> source(first1, static_cast<std::size_t>(last1 - first1), "UTF codecvt: unreadable source range");
    GuestDestinationWindow<char32_t> destination(first2, "UTF codecvt: unwritable destination range");
    const char* next1 = first1;
    char32_t* next2 = first2;
    const auto read = [&](const char* position) { return static_cast<unsigned char>(source[static_cast<std::size_t>(position - first1)]); };
    const auto finish = [&](int result) {
        destination.Flush();
        if (started != initial) WriteState(state, started);
        WriteNext(mid1, next1);
        WriteNext(mid2, next2);
        return result;
    };
    while (next1 != last1 && next2 != last2) {
        unsigned char byte = read(next1);
        std::uint64_t value;
        int extra;
        if (byte < 0x80) {
            value = byte;
            extra = 0;
        } else if (byte < 0xc0) {
            ++next1;
            return finish(Error);
        } else if (byte < 0xe0) {
            value = byte & 0x1f;
            extra = 1;
        } else if (byte < 0xf0) {
            value = byte & 0x0f;
            extra = 2;
        } else if (byte < 0xf8) {
            value = byte & 0x07;
            extra = 3;
        } else {
            value = byte & 0x03;
            extra = byte < 0xfc ? 4 : 5;
        }
        if (extra == 0) {
            ++next1;
        } else if (last1 - next1 < extra + 1) {
            break;
        } else {
            for (++next1; 0 < extra; --extra, ++next1) {
                if ((byte = read(next1)) < 0x80 || 0xc0 <= byte) return finish(Error);
                value = value << 6 | (byte & 0x3f);
            }
        }
        if (started == 0) {
            started = 1;
            if ((mode & ConsumeHeader) != 0 && value == 0xfeff) {
                finish(Ok);
                const int result = VirtualIn<char32_t>(self, state, next1, last1, mid1, first2, last2, mid2);
                if (result == Partial) {
                    WriteState<char>(state, 0);
                    WriteNext(mid1, first1);
                }
                return result;
            }
        }
        if (maxcode < value) return finish(Error);
        destination.Put(static_cast<char32_t>(value));
        ++next2;
    }
    return finish(first1 == next1 ? Partial : Ok);
}

int APS5_VABI CodecvtUtf32Out_nid_no_patch(const void* self, void* state, const char32_t* first1, const char32_t* last1, const char32_t** mid1, char* first2, char* last2, char** mid2) {
    WriteNext(mid1, first1);
    WriteNext(mid2, first2);
    if (first1 == last1 || first2 == last2) return Partial;
    CheckRanges(first1, last1, first2, last2);
    const std::uint64_t maxcode = ReadMaxcode(self);
    const auto mode = ReadMode<std::uint32_t>(self);
    const auto initial = ReadState<char>(state);
    char started = initial;
    GuestSourceWindow<char32_t> source(first1, static_cast<std::size_t>(last1 - first1), "UTF codecvt: unreadable source range");
    GuestDestinationWindow<char> destination(first2, "UTF codecvt: unwritable destination range");
    const char32_t* next1 = first1;
    char* next2 = first2;
    const auto put = [&](char value) {
        destination.Put(value);
        ++next2;
    };
    const auto finish = [&](int result) {
        destination.Flush();
        if (started != initial) WriteState(state, started);
        WriteNext(mid1, next1);
        WriteNext(mid2, next2);
        return result;
    };
    while (next1 != last1 && next2 != last2) {
        char lead;
        int extra;
        const auto value = static_cast<std::uint64_t>(source[static_cast<std::size_t>(next1 - first1)]);
        if (maxcode < value) return finish(Error);
        if (value < 0x0080) {
            lead = static_cast<char>(value);
            extra = 0;
        } else if (value < 0x0800) {
            lead = static_cast<char>(0xc0 | value >> 6);
            extra = 1;
        } else if (value < 0x00010000) {
            lead = static_cast<char>(0xe0 | value >> 12);
            extra = 2;
        } else if (value < 0x00200000) {
            lead = static_cast<char>(0xf0 | value >> 18);
            extra = 3;
        } else if (value < 0x04000000) {
            lead = static_cast<char>(0xf8 | value >> 24);
            extra = 4;
        } else {
            lead = static_cast<char>(0xfc | (value >> 30 & 0x03));
            extra = 5;
        }
        if (started == 0) {
            started = 1;
            if ((mode & GenerateHeader) != 0) {
                if (last2 - next2 < 3 + 1 + extra) return finish(Partial);
                put('\xef');
                put('\xbb');
                put('\xbf');
            }
        }
        if (last2 - next2 < 1 + extra) break;
        ++next1;
        for (put(lead); 0 < extra;) put(static_cast<char>((value >> 6 * --extra & 0x3f) | 0x80));
    }
    return finish(first1 == next1 ? Partial : Ok);
}

int APS5_VABI CodecvtUtf32Unshift_nid_no_patch(const void*, void*, char* first, char*, char** next) {
    WriteNext(next, first);
    return Ok;
}
APS5_EXPORT("c6Lyc6xOp4o", CodecvtUtf32Unshift_nid_no_patch);

int APS5_VABI CodecvtUtf32Length_nid_no_patch(const void* self, void* state, const char* first, const char* last, std::size_t count) {
    return CodecvtUtfLength<char32_t>(self, state, first, last, count, CodecvtUtf32In_nid_no_patch);
}

void APS5_VABI _ZNSt7codecvtIDsc9_MbstatetED0Ev_nid_postfix(void* self) {
    CodecvtUtf16Delete_nid_no_patch(self);
}

bool APS5_VABI _ZNKSt7codecvtIDsc9_MbstatetE16do_always_noconvEv_nid_postfix(const void* self) {
    return CodecvtUtf16AlwaysNoconv_nid_no_patch(self);
}

int APS5_VABI _ZNKSt7codecvtIDsc9_MbstatetE11do_encodingEv_nid_postfix(const void* self) {
    return CodecvtUtf16Encoding_nid_no_patch(self);
}

int APS5_VABI _ZNKSt7codecvtIDsc9_MbstatetE5do_inERS0_PKcS4_RS4_PDsS6_RS6__nid_postfix(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char16_t* first2, char16_t* last2, char16_t** mid2) {
    return CodecvtUtf16In_nid_no_patch(self, state, first1, last1, mid1, first2, last2, mid2);
}

int APS5_VABI _ZNKSt7codecvtIDsc9_MbstatetE6do_outERS0_PKDsS4_RS4_PcS6_RS6__nid_postfix(const void* self, void* state, const char16_t* first1, const char16_t* last1, const char16_t** mid1, char* first2, char* last2, char** mid2) {
    return CodecvtUtf16Out_nid_no_patch(self, state, first1, last1, mid1, first2, last2, mid2);
}

void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED1Ev_nid_postfix(void* self) {
    CodecvtUtf32Destroy_nid_no_patch(self);
}

void APS5_VABI _ZNSt7codecvtIDic9_MbstatetED0Ev_nid_postfix(void* self) {
    CodecvtUtf32Delete_nid_no_patch(self);
}

bool APS5_VABI _ZNKSt7codecvtIDic9_MbstatetE16do_always_noconvEv_nid_postfix(const void* self) {
    return CodecvtUtf32AlwaysNoconv_nid_no_patch(self);
}

int APS5_VABI _ZNKSt7codecvtIDic9_MbstatetE5do_inERS0_PKcS4_RS4_PDiS6_RS6__nid_postfix(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char32_t* first2, char32_t* last2, char32_t** mid2) {
    return CodecvtUtf32In_nid_no_patch(self, state, first1, last1, mid1, first2, last2, mid2);
}

int APS5_VABI _ZNKSt7codecvtIDic9_MbstatetE6do_outERS0_PKDiS4_RS4_PcS6_RS6__nid_postfix(const void* self, void* state, const char32_t* first1, const char32_t* last1, const char32_t** mid1, char* first2, char* last2, char** mid2) {
    return CodecvtUtf32Out_nid_no_patch(self, state, first1, last1, mid1, first2, last2, mid2);
}

int APS5_VABI _ZNKSt7codecvtIDic9_MbstatetE9do_lengthERS0_PKcS4_m_nid_postfix(const void* self, void* state, const char* first, const char* last, std::size_t count) {
    return CodecvtUtf32Length_nid_no_patch(self, state, first, last, count);
}

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE10do_unshiftERS1_PcS4_RS4__nid_postfix(
    const void*, void*, char* to, char*, char** toNext
) {
    WriteLibcxxNext(toNext, to);
    return NoConv;
}

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE11do_encodingEv_nid_postfix(const void*) { return 1; }

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE13do_max_lengthEv_nid_postfix(const void*) { return 1; }

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE5do_inERS1_PKcS5_RS5_PcS7_RS7__nid_postfix(
    const void*, void*, const char* from, const char*, const char** fromNext,
    char* to, char*, char** toNext
) {
    WriteLibcxxNext(fromNext, from);
    WriteLibcxxNext(toNext, to);
    return NoConv;
}

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE6do_outERS1_PKcS5_RS5_PcS7_RS7__nid_postfix(
    const void*, void*, const char* from, const char*, const char** fromNext,
    char* to, char*, char** toNext
) {
    WriteLibcxxNext(fromNext, from);
    WriteLibcxxNext(toNext, to);
    return NoConv;
}

int APS5_VABI _ZNKSt3__17codecvtIcc11__mbstate_tE9do_lengthERS1_PKcS5_m_nid_postfix(
    const void*, void*, const char* from, const char* fromEnd, std::size_t max
) {
    if (from == fromEnd) return 0;
    const auto start = reinterpret_cast<std::uintptr_t>(from);
    const auto end = reinterpret_cast<std::uintptr_t>(fromEnd);
    if (start == 0 || end < start) throw std::invalid_argument("libc++ codecvt<char,char>: invalid input range");
    const std::size_t size = end - start;
    return static_cast<int>(size < max ? size : max);
}

void APS5_VABI _ZNSt3__17codecvtIcc11__mbstate_tED2Ev_nid_postfix(GuestLocale::LibcxxFacet* self) {
    _ZNSt3__16locale5facetD2Ev_nid_postfix(self);
}

extern const LibcException::MultipleTypeRecord<2> _ZTINSt3__17codecvtIcc11__mbstate_tEE_nid_postfix {
    TypeInfoVptr(_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix), "NSt3__17codecvtIcc11__mbstate_tEE", 0, 2,
    {{&_ZTINSt3__16locale5facetE_nid_postfix, PublicBase}, {&LibcxxCodecvtBaseType, PublicBase}},
};

extern const LibcException::TypeRecord _ZTINSt3__114__codecvt_utf8IwEE_nid_postfix {
    TypeInfoVptr(_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix), "NSt3__114__codecvt_utf8IwEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&libcxxWideCodecvtType_nid_no_patch),
};

}

const LibcException::MultipleTypeRecord<2> libcxxWideCodecvtType_nid_no_patch {
    TypeInfoVptr(_ZTVN10__cxxabiv121__vmi_class_type_infoE_nid_postfix), "NSt3__17codecvtIwc11__mbstate_tEE", 0, 2,
    {{&_ZTINSt3__16locale5facetE_nid_postfix, PublicBase}, {&LibcxxCodecvtBaseType, PublicBase}},
};

namespace GuestLocale {

LibcxxFacet* LibcxxClassicUtf32Codecvt_nid_no_patch() {
    static const LibcxxUtf32CodecvtVtable vtable {
        0, &LibcxxUtf32CodecvtType,
        {_ZNSt3__16locale5facetD2Ev_nid_postfix, LibcxxUtf32Delete_nid_no_patch,
         _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix},
        LibcxxUtf32DoOut_nid_no_patch,
        LibcxxUtf32DoIn_nid_no_patch,
        LibcxxUtf32DoUnshift_nid_no_patch,
        LibcxxUtf32DoEncoding_nid_no_patch,
        LibcxxUtf32DoAlwaysNoconv_nid_no_patch,
        LibcxxUtf32DoLength_nid_no_patch,
        LibcxxUtf32DoMaxLength_nid_no_patch,
    };
    static LibcxxFacet facet {&vtable.facet, 1};
    return &facet;
}

}

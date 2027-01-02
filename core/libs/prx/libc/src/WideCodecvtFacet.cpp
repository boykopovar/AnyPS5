/* Derived from Microsoft STL stl/inc/xlocale (7581ffdf333eb8d85f5daf254687a0cc332f9336)
 * https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/xlocale */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
#include "prx/libc/include/WideCharacterFacets.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

constexpr int CodecvtOk = 0;
constexpr int CodecvtPartial = 1;
constexpr int CodecvtError = 2;
constexpr int Incomplete = -2;
constexpr std::size_t MultibyteLength = 3;
constexpr std::size_t MultibyteRoom = 6;
constexpr std::uintptr_t PageSize = 0x1000;

using ConversionState = std::array<std::uint64_t, 2>;

template <typename T>
void Load(T* destination, const void* source, std::size_t count = 1) {
    if (!GuestCopyIn_nid_no_patch(destination, source, count * sizeof(T))) GuestFault_nid_no_patch("codecvt<wchar_t, char>");
}

template <typename T>
void Store(void* destination, const T* source, std::size_t count = 1) {
    if (count != 0 && !GuestCopyOut_nid_no_patch(destination, source, count * sizeof(T))) GuestFault_nid_no_patch("codecvt<wchar_t, char>");
}

template <typename T>
class Reader {
public:
    Reader(const T* first, const T* last) : start(first), last(last) {}

    T At(const T* address) {
        if (address < start || static_cast<std::size_t>(address - start) >= size) Refill(address);
        return block[static_cast<std::size_t>(address - start)];
    }

private:
    void Refill(const T* address) {
        const auto room = (PageSize - reinterpret_cast<std::uintptr_t>(address) % PageSize) / sizeof(T);
        const auto count = std::min(static_cast<std::size_t>(last - address), std::max<std::size_t>(room, 1));
        Load(block.data(), address, count);
        start = address;
        size = count;
    }

    const T* start;
    const T* last;
    std::size_t size = 0;
    std::array<T, PageSize / sizeof(T)> block;
};

template <typename T>
class Writer {
public:
    explicit Writer(T* first) : next(first) {}

    T* Next() const { return next + size; }

    void Put(T value) {
        if (size == block.size()) Flush();
        block[size++] = value;
    }

    T* Flush() {
        Store(next, block.data(), size);
        next += size;
        size = 0;
        return next;
    }

private:
    T* next;
    std::size_t size = 0;
    std::array<T, 512> block;
};

int Decode(Reader<char>& source, const char* next, const char* last, std::uint16_t& wide, ConversionState& state) {
    std::array<char, MultibyteLength> bytes{};
    const auto available = std::min(static_cast<std::size_t>(last - next), bytes.size());
    for (std::size_t count = 1;; ++count) {
        bytes[count - 1] = source.At(next + count - 1);
        auto attempt = state;
        const auto result = static_cast<int>(_Mbrtowc_nid_postfix(&wide, bytes.data(), count, attempt.data()));
        if (result == Incomplete && count != available) continue;
        state = attempt;
        return result;
    }
}

struct WideCodecvtFacet {
    const GuestLocale::FacetVtable* vtable;
    std::uint32_t references;
    GuestCLocale::Cvtvec conversion;
};

static_assert(offsetof(WideCodecvtFacet, conversion) == 0xc);
static_assert(sizeof(WideCodecvtFacet) == 0x38);

std::uint32_t LongestCharacter(const GuestLocale::Facet* self) {
    WideCodecvtFacet facet;
    Load(&facet, self);
    return facet.conversion.page;
}

void APS5_VABI DestroyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("codecvt<wchar_t, char> delete");
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("codecvt<wchar_t, char> retain");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("codecvt<wchar_t, char> release");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

bool APS5_VABI AlwaysNoconv(const GuestLocale::Facet*) {
    return false;
}

int APS5_VABI MaxLength(const GuestLocale::Facet* self) {
    return static_cast<int>(LongestCharacter(self));
}

int APS5_VABI Encoding(const GuestLocale::Facet* self) {
    return LongestCharacter(self) == 1 ? 1 : 0;
}

}

extern "C" {

int APS5_VABI LibcWideCodecvtIn_nid_no_patch(const void*, void*, const char* first1, const char* last1, const char** next1, char16_t* first2, char16_t* last2, char16_t** next2) {
    ConversionState state{};
    Reader source(first1, last1);
    Writer destination(first2);
    const char* next = first1;
    int result = CodecvtOk;
    while (next != last1) {
        std::uint16_t wide = 0;
        const auto bytes = destination.Next() == last2 ? Incomplete : Decode(source, next, last1, wide, state);
        if (bytes < 0) {
            result = bytes == Incomplete ? CodecvtPartial : CodecvtError;
            break;
        }
        destination.Put(static_cast<char16_t>(wide));
        next += bytes == 0 ? 1 : bytes;
    }
    char16_t* const end = destination.Flush();
    Store(next1, &next);
    Store(next2, &end);
    return result;
}

int APS5_VABI LibcWideCodecvtOut_nid_no_patch(const void*, void* state, const char16_t* first1, const char16_t* last1, const char16_t** next1, char* first2, char* last2, char** next2) {
    Reader source(first1, last1);
    Writer destination(first2);
    const char16_t* next = first1;
    for (; next != last1 && destination.Next() != last2; ++next) {
        std::array<char, MultibyteRoom> buffer{};
        const auto bytes = static_cast<std::ptrdiff_t>(_Wcrtomb_nid_postfix(buffer.data(), source.At(next), state));
        if (last2 - destination.Next() < bytes) break;
        for (std::ptrdiff_t index = 0; index < bytes; ++index) destination.Put(buffer[static_cast<std::size_t>(index)]);
    }
    char* const end = destination.Flush();
    Store(next1, &next);
    Store(next2, &end);
    return next == last1 ? CodecvtOk : CodecvtPartial;
}

int APS5_VABI LibcWideCodecvtUnshift_nid_no_patch(const void*, void* state, char* first2, char* last2, char** next2) {
    std::array<char, MultibyteRoom> buffer{};
    const auto shift = static_cast<std::ptrdiff_t>(_Wcrtomb_nid_postfix(buffer.data(), 0, state)) - 1;
    const bool fits = last2 - first2 >= shift;
    if (fits) Store(first2, buffer.data(), static_cast<std::size_t>(shift));
    char* const end = fits ? first2 + shift : first2;
    Store(next2, &end);
    return fits ? CodecvtOk : CodecvtPartial;
}

int APS5_VABI LibcWideCodecvtLength_nid_no_patch(const void*, void* state, const char* first1, const char* last1, std::size_t count) {
    if (count == 0 || first1 == last1) return 0;
    ConversionState conversion;
    Load(&conversion, state);
    Reader source(first1, last1);
    const char* next = first1;
    for (; count != 0 && next != last1; --count) {
        std::uint16_t wide = 0;
        const auto bytes = Decode(source, next, last1, wide, conversion);
        if (bytes < 0) break;
        next += bytes == 0 ? 1 : bytes;
    }
    Store(state, &conversion);
    return static_cast<int>(std::min<std::ptrdiff_t>(next - first1, std::numeric_limits<std::int32_t>::max()));
}

std::uintptr_t _ZTVSt7codecvtIwc9_MbstatetE_nid_postfix[kWideCodecvtVtableSlots] {
    0,
    0,
    reinterpret_cast<std::uintptr_t>(&DestroyFacet),
    reinterpret_cast<std::uintptr_t>(&DeleteFacet),
    reinterpret_cast<std::uintptr_t>(&RetainFacet),
    reinterpret_cast<std::uintptr_t>(&ReleaseFacet),
    reinterpret_cast<std::uintptr_t>(&AlwaysNoconv),
    reinterpret_cast<std::uintptr_t>(&MaxLength),
    reinterpret_cast<std::uintptr_t>(&Encoding),
    reinterpret_cast<std::uintptr_t>(&LibcWideCodecvtIn_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCodecvtOut_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCodecvtUnshift_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCodecvtLength_nid_no_patch),
};

}

#include "prx/libc/include/WideCharacterFacets.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

struct WideCtypeFacetPrefix {
    const std::uintptr_t* vtable;
    std::uint32_t references;
    std::uint32_t reserved;
    const short* classification;
    const void* lowerMap;
    const void* upperMap;
};

static_assert(sizeof(void*) == sizeof(std::uintptr_t));
static_assert(offsetof(WideCtypeFacetPrefix, classification) == 0x10);
static_assert(offsetof(WideCtypeFacetPrefix, lowerMap) == 0x18);
static_assert(offsetof(WideCtypeFacetPrefix, upperMap) == 0x20);
static_assert(sizeof(WideCtypeFacetPrefix) == 0x28);

constexpr std::size_t DoIsSlot = 4;
constexpr std::size_t WidenSlot = 12;
constexpr std::size_t NarrowSlot = 14;

using NarrowFunction = char (APS5_VABI*)(const GuestLocale::Facet*, char16_t, char);
using WidenFunction = char16_t (APS5_VABI*)(const GuestLocale::Facet*, char);
using DoIsFunction = bool (APS5_VABI*)(const GuestLocale::Facet*, short, char16_t);

const std::byte* Bytes(const void* object) {
    return static_cast<const std::byte*>(object);
}

template<typename T>
T Load(const void* object, std::size_t offset) {
    T value;
    std::memcpy(&value, Bytes(object) + offset, sizeof(value));
    return value;
}

template<typename T>
T LoadVtableFunction(const void* self, std::size_t slot) {
    const auto* vtable = Load<const std::uintptr_t*>(self, offsetof(WideCtypeFacetPrefix, vtable));
    static_assert(sizeof(T) == sizeof(std::uintptr_t));
    return Load<T>(vtable, slot * sizeof(std::uintptr_t));
}

unsigned char Narrow(const GuestLocale::Facet* self, char16_t character) {
    const auto narrow = LoadVtableFunction<NarrowFunction>(self, NarrowSlot);
    return static_cast<unsigned char>(narrow(self, character, 0));
}

short Classification(const short* table, unsigned char character) {
    return table[character];
}

char16_t Upper(const GuestLocale::Facet* self, unsigned char character) {
    const auto* table = Load<const std::byte*>(self, offsetof(WideCtypeFacetPrefix, upperMap));
    const auto mapped = Load<std::int8_t>(table, static_cast<std::size_t>(character) * 2);
    const auto widen = LoadVtableFunction<WidenFunction>(self, WidenSlot);
    return widen(self, static_cast<char>(mapped));
}

constexpr std::size_t ChunkUnits = 0x800;
constexpr std::uintptr_t PageBytes = 0x1000;

template<typename TVisit>
void VisitRange(const char* function, const char16_t* first, const char16_t* last, TVisit visit) {
    const auto start = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (end < start || (end - start) % sizeof(char16_t) != 0) throw std::invalid_argument(std::string(function) + ": invalid range");
    char16_t chunk[ChunkUnits];
    const std::size_t total = (end - start) / sizeof(char16_t);
    for (std::size_t done = 0; done < total;) {
        const auto address = start + done * sizeof(char16_t);
        const std::size_t pageUnits = (std::max)(std::size_t{1}, static_cast<std::size_t>((PageBytes - address % PageBytes) / sizeof(char16_t)));
        const auto count = (std::min)({total - done, ChunkUnits, pageUnits});
        if (!GuestCopyIn_nid_no_patch(chunk, first + done, count * sizeof(char16_t))) throw std::invalid_argument(std::string(function) + ": unreadable range");
        if (!visit(chunk, count, done)) return;
        done += count;
    }
}

template<typename T>
void CopyRangeOut(const char* function, T* destination, const T* values, std::size_t count) {
    if (!GuestCopyOut_nid_no_patch(destination, values, count * sizeof(T)))
        throw std::invalid_argument(std::string(function) + ": unwritable destination");
}

const char16_t* Scan(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last,
                     bool match, const char* function) {
    const char16_t* result = last;
    VisitRange(function, first, last, [&](const char16_t* characters, std::size_t count, std::size_t done) {
        for (std::size_t index = 0; index < count; ++index) {
            const auto doIs = LoadVtableFunction<DoIsFunction>(self, DoIsSlot);
            if (doIs(self, mask, characters[index]) == match) {
                result = first + done + index;
                return false;
            }
        }
        return true;
    });
    return result;
}

std::uint16_t LowerWide(std::uint16_t character) {
    return static_cast<std::uint16_t>(_Towlower_nid_postfix(character, nullptr));
}

std::uint16_t WidenCharacter(char character) {
    return static_cast<std::uint16_t>(_Btowc_nid_postfix(static_cast<unsigned char>(character)));
}

char NarrowWide(std::uint16_t character, char fallback) {
    const int narrowed = _Wctob_nid_postfix(character);
    return narrowed == -1 ? fallback : static_cast<char>(narrowed);
}

template <typename TSource, typename TTarget, typename TConvert>
void ConvertRangeOut(const char* function, const TSource* first, const TSource* last, TTarget* destination, TConvert convert) {
    const auto start = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (end < start || (end - start) % sizeof(TSource) != 0) throw std::invalid_argument(std::string(function) + ": invalid range");
    constexpr std::size_t chunkCount = 0x1000 / sizeof(TSource);
    TSource source[chunkCount];
    TTarget target[chunkCount];
    const std::size_t total = (end - start) / sizeof(TSource);
    for (std::size_t done = 0; done < total;) {
        const auto count = (std::min)(total - done, chunkCount);
        if (!GuestCopyIn_nid_no_patch(source, first + done, count * sizeof(TSource))) throw std::invalid_argument(std::string(function) + ": unreadable range");
        for (std::size_t index = 0; index < count; ++index) target[index] = convert(source[index]);
        if (!GuestCopyOut_nid_no_patch(destination + done, target, count * sizeof(TTarget)))
            throw std::invalid_argument(std::string(function) + ": unwritable destination");
        done += count;
    }
}

void APS5_VABI DestroyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("ctype<wchar_t> delete");
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("ctype<wchar_t> retain");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch("ctype<wchar_t> release");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

}

extern "C" {

bool APS5_VABI LibcWideCtypeIs_nid_no_patch(const GuestLocale::Facet* self, short mask, char16_t character) {
    const auto* table = Load<const short*>(self, offsetof(WideCtypeFacetPrefix, classification));
    return (Classification(table, Narrow(self, character)) & mask) != 0;
}

const char16_t* APS5_VABI LibcWideCtypeIsRange_nid_no_patch(const GuestLocale::Facet* self, const char16_t* first, const char16_t* last, short* destination) {
    const char* function = __func__;
    VisitRange(function, first, last, [&](const char16_t* characters, std::size_t count, std::size_t done) {
        short classes[ChunkUnits];
        for (std::size_t index = 0; index < count; ++index) {
            const auto* table = Load<const short*>(self, offsetof(WideCtypeFacetPrefix, classification));
            classes[index] = Classification(table, Narrow(self, characters[index]));
        }
        CopyRangeOut(function, destination + done, classes, count);
        return true;
    });
    return last;
}

const char16_t* APS5_VABI LibcWideCtypeScanIs_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last) {
    return Scan(self, mask, first, last, true, __func__);
}

const char16_t* APS5_VABI LibcWideCtypeScanNot_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last) {
    return Scan(self, mask, first, last, false, __func__);
}

char16_t APS5_VABI LibcWideCtypeToupper_nid_no_patch(const GuestLocale::Facet* self, char16_t character) {
    const auto narrowed = Narrow(self, character);
    return narrowed ? Upper(self, narrowed) : character;
}

const char16_t* APS5_VABI LibcWideCtypeToupperRange_nid_no_patch(const GuestLocale::Facet* self, char16_t* first, const char16_t* last) {
    const char* function = __func__;
    VisitRange(function, first, last, [&](const char16_t* characters, std::size_t count, std::size_t done) {
        char16_t converted[ChunkUnits];
        bool changed = false;
        for (std::size_t index = 0; index < count; ++index) {
            const auto narrowed = Narrow(self, characters[index]);
            converted[index] = narrowed ? Upper(self, narrowed) : characters[index];
            changed = changed || converted[index] != characters[index];
        }
        if (changed) CopyRangeOut(function, first + done, converted, count);
        return true;
    });
    return last;
}

std::uint16_t APS5_VABI LibcWideCtypeTolower_nid_no_patch(const GuestLocale::Facet*, std::uint16_t character) {
    return LowerWide(character);
}

const std::uint16_t* APS5_VABI LibcWideCtypeTolowerRange_nid_no_patch(const GuestLocale::Facet*, std::uint16_t* first, const std::uint16_t* last) {
    ConvertRangeOut(__func__, first, last, first, LowerWide);
    return last;
}

std::uint16_t APS5_VABI LibcWideCtypeWiden_nid_no_patch(const GuestLocale::Facet*, char character) {
    return WidenCharacter(character);
}

const char* APS5_VABI LibcWideCtypeWidenRange_nid_no_patch(const GuestLocale::Facet*, const char* first, const char* last, std::uint16_t* destination) {
    ConvertRangeOut(__func__, first, last, destination, WidenCharacter);
    return last;
}

char APS5_VABI LibcWideCtypeNarrow_nid_no_patch(const GuestLocale::Facet*, std::uint16_t character, char fallback) {
    return NarrowWide(character, fallback);
}

const std::uint16_t* APS5_VABI LibcWideCtypeNarrowRange_nid_no_patch(const GuestLocale::Facet*, const std::uint16_t* first, const std::uint16_t* last, char fallback, char* destination) {
    ConvertRangeOut(__func__, first, last, destination, [fallback](std::uint16_t character) { return NarrowWide(character, fallback); });
    return last;
}

std::uintptr_t _ZTVSt5ctypeIwE_nid_postfix[kWideCtypeVtableSlots] {
    0,
    0,
    reinterpret_cast<std::uintptr_t>(&DestroyFacet),
    reinterpret_cast<std::uintptr_t>(&DeleteFacet),
    reinterpret_cast<std::uintptr_t>(&RetainFacet),
    reinterpret_cast<std::uintptr_t>(&ReleaseFacet),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeIs_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeIsRange_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeScanIs_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeScanNot_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeTolower_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeTolowerRange_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeToupper_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeToupperRange_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeWiden_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeWidenRange_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeNarrow_nid_no_patch),
    reinterpret_cast<std::uintptr_t>(&LibcWideCtypeNarrowRange_nid_no_patch),
};

}

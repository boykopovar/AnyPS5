#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
extern std::uint64_t _ZNSt8numpunctIwE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0x0e;
constexpr std::int32_t IosHexFloat = 0x1800;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template <typename TFunction>
bool CallableAddress(TFunction function) {
    return function != nullptr && GuestExecutableAddress_nid_no_patch(reinterpret_cast<std::uintptr_t>(function));
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(T& out, const T* source) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool CopyGuestBytes(std::string& out, const char* source, std::size_t bytes) {
    out.clear();
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes)) return false;
    out.resize(bytes);
    if (!GuestCopyInUnsynced_nid_no_patch(out.data(), source, bytes)) {
        out.clear();
        return false;
    }
    return true;
}

bool CheckWritable(void* address, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(address, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite guard(address, bytes);
    return guard.Open() && GuestWritable_nid_no_patch(address, bytes);
}

template <typename TField>
bool CheckFieldWritable(void* base, std::size_t offset) {
    if (!base) return false;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return false;
    const auto fieldAddress = baseAddress + offset;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite guard(reinterpret_cast<void*>(fieldAddress), sizeof(TField));
    return guard.Open() && GuestWritable_nid_no_patch(reinterpret_cast<void*>(fieldAddress), sizeof(TField));
}

template <typename TField>
bool WriteFieldChecked(void* base, std::size_t offset, const TField& value) {
    if (!base) return false;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return false;
    const auto fieldAddress = baseAddress + offset;
    if (!ValidSpan(reinterpret_cast<const void*>(fieldAddress), sizeof(TField))) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(fieldAddress), &value, sizeof(TField));
}

const GuestLocale::Facet* ReadFacetSlot(const GuestLocale::Implementation& implementation, std::uint64_t index) {
    if (index >= implementation.facetCount) return nullptr;
    if (implementation.facets == nullptr) throw std::invalid_argument("num_put<wchar_t>::_Fput: null facet table");
    if (index > std::numeric_limits<std::size_t>::max() / sizeof(GuestLocale::Facet*))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: facet index overflow");
    const std::size_t byteOffset = static_cast<std::size_t>(index) * sizeof(GuestLocale::Facet*);
    const auto tableAddress = reinterpret_cast<std::uintptr_t>(implementation.facets);
    if (byteOffset > std::numeric_limits<std::uintptr_t>::max() - tableAddress)
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable facet table");
    const GuestLocale::Facet* facet = nullptr;
    if (!CopyIn(facet, reinterpret_cast<const GuestLocale::Facet* const*>(tableAddress + byteOffset)))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable facet table");
    return facet;
}

const GuestLocale::Facet* FindFacet(const GuestLocale::Implementation& locale, std::uint64_t id) {
    if (id == 0) return nullptr;
    if (const GuestLocale::Facet* facet = ReadFacetSlot(locale, id)) return facet;
    const GuestLocale::Implementation* globalPtr = _ZNSt6locale16_GetgloballocaleEv_nid_no_patch();
    if (globalPtr == nullptr) return nullptr;
    GuestLocale::Implementation global{};
    if (!CopyIn(global, globalPtr)) throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable global locale");
    return ReadFacetSlot(global, id);
}

const GuestLocale::Facet* StreamWideNumpunct(const GuestLocale::Implementation& locale) {
    if (const GuestLocale::Facet* facet = FindFacet(locale, _ZNSt8numpunctIwE2idE_nid_postfix)) return facet;
    static GuestLocale::Facet* const fallback = [] {
        GuestLocale::Facet* created = nullptr;
        _ZNSt8numpunctIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&created, nullptr);
        return created;
    }();
    return fallback;
}

std::string TakeGrouping(const GuestLocale::WideNumpunctFacet* punct, const GuestLocale::WideNumpunctVtable& vtable) {
    GuestLocale::String value{};
    vtable.grouping(&value, punct);
    const bool onHeap = value.capacity > GuestLocale::StringInlineCapacity;
    if (value.size > value.capacity) throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
    if (!onHeap) {
        if (value.size > GuestLocale::StringInlineCapacity)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
        return std::string(value.buffer, value.size);
    }
    if (value.capacity == std::numeric_limits<std::size_t>::max() || !value.pointer)
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable grouping string");
    const std::size_t allocBytes = value.capacity + 1;
    void* releaseTarget = value.pointer;
    std::size_t requiredAllocBytes = allocBytes;
    if (allocBytes >= GuestStringStorage::LargeAllocation) {
        if (allocBytes > std::numeric_limits<std::size_t>::max() - GuestStringStorage::AllocationPadding)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
        const auto pointerAddress = reinterpret_cast<std::uintptr_t>(value.pointer);
        if (pointerAddress < sizeof(void*) || pointerAddress % GuestStringStorage::AllocationAlignment != 0)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
        void* raw = nullptr;
        if (!CopyInBytes(&raw, reinterpret_cast<const void*>(pointerAddress - sizeof(void*)), sizeof(raw)) || raw == nullptr)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable grouping string");
        const auto rawAddress = reinterpret_cast<std::uintptr_t>(raw);
        if (rawAddress > std::numeric_limits<std::uintptr_t>::max() - GuestStringStorage::AllocationPadding ||
            ((rawAddress + GuestStringStorage::AllocationPadding) & ~(GuestStringStorage::AllocationAlignment - 1)) != pointerAddress)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
        releaseTarget = raw;
        requiredAllocBytes = allocBytes + GuestStringStorage::AllocationPadding;
    }
    if (!ValidSpan(releaseTarget, requiredAllocBytes) || !ValidSpan(value.pointer, value.size + 1))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable grouping string");
    if (ApplicationHeapDefault_nid_no_patch()) {
        std::size_t usable = 0;
        try {
            usable = GuestHeap::GuestHeapUsableSize_nid_postfix(releaseTarget);
        } catch (const std::runtime_error&) {
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
        }
        if (usable < requiredAllocBytes)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
    } else if (!CheckWritable(releaseTarget, requiredAllocBytes)) {
        throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid grouping string");
    }
    std::string text;
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(value.pointer, value.size + 1);
        if (!GuestReadable_nid_no_patch(value.pointer, value.size + 1))
            throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable grouping string");
    }
    try {
        text.resize(value.size + 1);
        if (!GuestCopyInUnsynced_nid_no_patch(text.data(), value.pointer, value.size + 1)) {
            text.clear();
            throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable grouping string");
        }
    } catch (const std::invalid_argument&) {
        throw;
    } catch (...) {
        _ZdlPv_nid_no_patch(releaseTarget);
        throw;
    }
    _ZdlPv_nid_no_patch(releaseTarget);
    text.resize(value.size);
    return text;
}

std::vector<std::uint16_t> WidenDigits(const GuestLocale::Implementation& locale, const char* digits, std::size_t count) {
    std::vector<std::uint16_t> result(count);
    if (count == 0) return result;
    if (const GuestLocale::Facet* ctype = FindFacet(locale, _ZNSt5ctypeIwE2idE_nid_postfix)) {
        GuestLocale::Facet facet{};
        if (!CopyIn(facet, ctype) || facet.vtable == nullptr)
            throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable ctype facet");
        GuestLocale::WideCtypeVtable vtable{};
        if (!CopyIn(vtable, reinterpret_cast<const GuestLocale::WideCtypeVtable*>(facet.vtable)))
            throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable ctype vtable");
        using WideWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
        WideWidenRange widenRange{};
        std::memcpy(&widenRange, &vtable.widenMethods[1], sizeof(widenRange));
        if (!CallableAddress(widenRange))
            throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid ctype widen callback");
        widenRange(ctype, digits, digits + count, result.data());
        return result;
    }
    for (std::size_t index = 0; index < count; ++index) {
        result[index] = static_cast<unsigned char>(digits[index]);
    }
    return result;
}

void PutWideRepeat(GuestLocale::OutputIterator& out, std::uint16_t fill, std::size_t count) {
    if (!out.failed && count != 0) {
        out = LibcRepeatWideElement_nid_no_patch(out, fill, count);
    }
}

void PutWideRange(GuestLocale::OutputIterator& out, const std::uint16_t* data, std::size_t count) {
    if (!out.failed && count != 0) {
        out = LibcPutWideElements_nid_no_patch(out, data, count);
    }
}

void InsertWideSeparators(std::vector<std::uint16_t>& text, const std::string& grouping, std::uint16_t separator, std::size_t offset, std::size_t prefix) {
    if (grouping.empty() || offset <= prefix) return;
    const char* group = grouping.c_str();
    while (*group != '\0' && static_cast<signed char>(*group) != CHAR_MAX && static_cast<signed char>(*group) > 0 && static_cast<std::size_t>(*group) < offset - prefix) {
        offset -= static_cast<std::size_t>(*group);
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(offset), separator);
        if (static_cast<signed char>(group[1]) > 0) ++group;
    }
}

}

extern "C" {

GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcm_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const char* digits, std::size_t count) {
    GuestLocale::IosBase ios{};
    if (stream == nullptr || !CopyIn(ios, stream) || ios.locale == nullptr)
        throw std::invalid_argument("num_put<wchar_t>::_Fput: a stream without a locale");
    if (!CheckFieldWritable<std::int32_t>(stream, offsetof(GuestLocale::IosBase, width)))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unwritable stream width");
    GuestLocale::Implementation* localePtr = nullptr;
    GuestLocale::Implementation localeImpl{};
    if (!CopyIn(localePtr, ios.locale) || localePtr == nullptr || !CopyIn(localeImpl, localePtr))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: a stream without a locale");
    std::string raw;
    if (count != 0 && (digits == nullptr || !CopyGuestBytes(raw, digits, count)))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: an unreadable digit buffer");
    const std::size_t sign = count > 0 && (raw[0] == '+' || raw[0] == '-') ? 1 : 0;
    const bool hasHexPrefix = sign + 2 <= count && raw[sign] == '0' && (raw[sign + 1] == 'x' || raw[sign + 1] == 'X');
    const std::size_t prefix = sign + (hasHexPrefix ? 2 : 0);
    const bool hex = (ios.flags & IosHexFloat) == IosHexFloat;
    const std::size_t foundExp = raw.find_first_of(hex ? "pP" : "eE");
    const std::size_t exponent = foundExp == std::string::npos ? count : foundExp;
    const char hostPoint = localeconv_nid_no_patch()->decimal_point[0];
    const std::size_t pointOffset = raw.find(hostPoint);
    std::vector<std::uint16_t> text = WidenDigits(localeImpl, raw.data(), count);
    const GuestLocale::Facet* punct = StreamWideNumpunct(localeImpl);
    const auto* widePunct = reinterpret_cast<const GuestLocale::WideNumpunctFacet*>(punct);
    GuestLocale::WideNumpunctFacet punctFacet{};
    if (!CopyIn(punctFacet, widePunct) || punctFacet.base.vtable == nullptr)
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable numpunct facet");
    GuestLocale::WideNumpunctVtable vtable{};
    if (!CopyIn(vtable, reinterpret_cast<const GuestLocale::WideNumpunctVtable*>(punctFacet.base.vtable)))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unreadable numpunct vtable");
    if (!CallableAddress(vtable.decimalPoint) || !CallableAddress(vtable.thousandsSep) || !CallableAddress(vtable.grouping))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: invalid numpunct callback");
    std::size_t groupEnd = exponent;
    if (pointOffset != std::string::npos) {
        groupEnd = pointOffset;
        text[pointOffset] = vtable.decimalPoint(widePunct);
    }
    if (prefix < count) {
        const char lead = raw[prefix];
        if (lead != 'I' && lead != 'N' && lead != 'i' && lead != 'n') {
            const std::string grouping = TakeGrouping(widePunct, vtable);
            if (!grouping.empty() && static_cast<signed char>(grouping[0]) != CHAR_MAX && static_cast<signed char>(grouping[0]) > 0) {
                InsertWideSeparators(text, grouping, vtable.thousandsSep(widePunct), groupEnd, prefix);
            }
        }
    }
    const std::int32_t width = ios.width;
    std::size_t fillCount = width <= 0 || static_cast<std::size_t>(width) <= text.size() ? 0 : static_cast<std::size_t>(width) - text.size();
    const std::int32_t adjust = ios.flags & IosAdjustField;
    if (adjust != IosLeft && adjust != IosInternal && fillCount != 0) {
        PutWideRepeat(out, fill, fillCount);
        fillCount = 0;
    }
    PutWideRange(out, text.data(), prefix);
    if (adjust == IosInternal && fillCount != 0) {
        PutWideRepeat(out, fill, fillCount);
        fillCount = 0;
    }
    if (prefix < text.size()) {
        PutWideRange(out, text.data() + prefix, text.size() - prefix);
    }
    if (!WriteFieldChecked<std::int32_t>(stream, offsetof(GuestLocale::IosBase, width), std::int32_t{0}))
        throw std::invalid_argument("num_put<wchar_t>::_Fput: unwritable stream width");
    if (fillCount != 0) {
        PutWideRepeat(out, fill, fillCount);
    }
    return out;
}

}

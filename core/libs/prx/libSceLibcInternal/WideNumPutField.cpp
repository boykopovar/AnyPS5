#include "prx/libSceLibcInternal/include/ErrExports.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

extern "C" {
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
}

namespace {

constexpr std::int32_t IosLeft = 0x2;
constexpr std::int32_t IosInternal = 0x8;
constexpr std::int32_t IosAdjustField = 0x0e;
constexpr std::int32_t IosHex = 0x40;
constexpr std::int32_t IosBaseField = 0x70;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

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

template <typename T>
bool CopyIn(T& out, const T* source) {
    return CopyInBytes(&out, source, sizeof(T));
}

template <typename TField>
bool CheckFieldWritable(void* base, std::size_t offset) {
    if (!base) return false;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return false;
    return CheckWritable(reinterpret_cast<void*>(baseAddress + offset), sizeof(TField));
}

template <typename TField>
bool WriteFieldChecked(void* base, std::size_t offset, const TField& value) {
    if (!base) return false;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return false;
    auto* field = reinterpret_cast<void*>(baseAddress + offset);
    if (!ValidSpan(field, sizeof(TField))) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyOut_nid_no_patch(field, &value, sizeof(TField));
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto mapping = HostMapping::Find(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)),
        "num_put<wchar_t>::_Iput::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("num_put<wchar_t>::_Iput::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

const GuestLocale::Facet* ReadFacetSlot(const GuestLocale::Implementation& impl, std::uint64_t index) {
    if (index >= impl.facetCount) return nullptr;
    if (impl.facets == nullptr) throw std::invalid_argument("num_put<wchar_t>::_Iput: null facet table");
    if (index > std::numeric_limits<std::size_t>::max() / sizeof(GuestLocale::Facet*)) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: facet index overflow");
    }
    const std::size_t byteOffset = static_cast<std::size_t>(index) * sizeof(GuestLocale::Facet*);
    const auto tableAddress = reinterpret_cast<std::uintptr_t>(impl.facets);
    if (byteOffset > std::numeric_limits<std::uintptr_t>::max() - tableAddress) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable facet table");
    }
    const GuestLocale::Facet* facet = nullptr;
    if (!CopyIn(facet, reinterpret_cast<const GuestLocale::Facet* const*>(tableAddress + byteOffset))) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable facet table");
    }
    return facet;
}

const GuestLocale::Facet* FindFacet(const GuestLocale::Implementation& locale, std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold) {
    std::atomic_ref<std::uint64_t> slot(id);
    if (slot.load() == 0) {
        _Locksyslock_nid_no_patch();
        if (slot.load() == 0) slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
        _Unlocksyslock_nid_no_patch();
    }
    const std::uint64_t index = slot.load();
    const GuestLocale::Facet* facet = ReadFacetSlot(locale, index);
    if (facet != nullptr || !locale.transparent) return facet;
    if (hold.locale == nullptr) hold.locale = LibcAcquireGlobalLocale_nid_no_patch();
    const GuestLocale::Implementation* globalPtr = hold.locale;
    if (globalPtr == nullptr) return nullptr;
    GuestLocale::Implementation global{};
    if (!CopyIn(global, globalPtr)) throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable global locale");
    return ReadFacetSlot(global, index);
}

const GuestLocale::Facet* StreamWideNumpunct(const GuestLocale::Implementation& locale, GuestLocale::GlobalLocaleHold& hold) {
    if (const GuestLocale::Facet* facet = FindFacet(locale, _ZNSt8numpunctIwE2idE_nid_postfix, hold)) return facet;
    static GuestLocale::Facet* const fallback = [] {
        GuestLocale::Facet* created = nullptr;
        _ZNSt8numpunctIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(&created, nullptr);
        return created;
    }();
    return fallback;
}

std::string TakeGrouping(const GuestLocale::WideNumpunctFacet* punct, const GuestLocale::WideNumpunctVtable& vtable) {
    if (!vtable.grouping || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.grouping))) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid numpunct grouping callback");
    }
    GuestLocale::String value{};
    vtable.grouping(&value, punct);
    const bool onHeap = value.capacity > GuestLocale::StringInlineCapacity;
    if (value.size > value.capacity) throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
    if (!onHeap) {
        if (value.size > GuestLocale::StringInlineCapacity) throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        return std::string(value.buffer, value.size);
    }
    if (value.capacity == std::numeric_limits<std::size_t>::max() || !value.pointer) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable grouping string");
    }
    const std::size_t allocBytes = value.capacity + 1;
    void* releaseTarget = value.pointer;
    std::size_t requiredAllocBytes = allocBytes;
    if (allocBytes >= GuestStringStorage::LargeAllocation) {
        if (allocBytes > std::numeric_limits<std::size_t>::max() - GuestStringStorage::AllocationPadding) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        }
        const auto pointerAddress = reinterpret_cast<std::uintptr_t>(value.pointer);
        if (pointerAddress < sizeof(void*) || pointerAddress % GuestStringStorage::AllocationAlignment != 0) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        }
        void* raw = nullptr;
        if (!CopyInBytes(&raw, reinterpret_cast<const void*>(pointerAddress - sizeof(void*)), sizeof(raw)) || raw == nullptr) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable grouping string");
        }
        const auto rawAddress = reinterpret_cast<std::uintptr_t>(raw);
        if (rawAddress > std::numeric_limits<std::uintptr_t>::max() - GuestStringStorage::AllocationPadding ||
            ((rawAddress + GuestStringStorage::AllocationPadding) & ~(GuestStringStorage::AllocationAlignment - 1)) != pointerAddress) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        }
        releaseTarget = raw;
        requiredAllocBytes = allocBytes + GuestStringStorage::AllocationPadding;
    }
    if (!ValidSpan(releaseTarget, requiredAllocBytes) || !ValidSpan(value.pointer, value.size + 1)) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable grouping string");
    }
    if (ApplicationHeapDefault_nid_no_patch()) {
        std::size_t usable = 0;
        try {
            usable = GuestHeap::GuestHeapUsableSize_nid_postfix(releaseTarget);
        } catch (const std::runtime_error&) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        }
        if (usable < requiredAllocBytes) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
        }
    } else if (!CheckWritable(releaseTarget, requiredAllocBytes)) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid grouping string");
    }
    std::string text;
    if (!CopyGuestBytes(text, value.pointer, value.size + 1)) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable grouping string");
    }
    _ZdlPv_nid_no_patch(releaseTarget);
    text.resize(value.size);
    return text;
}

std::vector<std::uint16_t> WidenDigits(const GuestLocale::Implementation& locale, const char* digits, std::size_t count) {
    std::vector<std::uint16_t> result(count);
    if (count == 0) return result;
    GuestLocale::GlobalLocaleHold hold;
    if (const GuestLocale::Facet* ctype = FindFacet(locale, _ZNSt5ctypeIwE2idE_nid_postfix, hold)) {
        GuestLocale::Facet facet{};
        if (!CopyIn(facet, ctype) || facet.vtable == nullptr) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable ctype facet");
        }
        GuestLocale::WideCtypeVtable vtable{};
        if (!CopyIn(vtable, reinterpret_cast<const GuestLocale::WideCtypeVtable*>(facet.vtable))) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable ctype vtable");
        }
        using WideWidenRange = const char* (APS5_VABI*)(const GuestLocale::Facet*, const char*, const char*, std::uint16_t*);
        WideWidenRange widenRange{};
        std::memcpy(&widenRange, &vtable.widenMethods[1], sizeof(widenRange));
        if (!widenRange || !IsExecutableAddress(reinterpret_cast<const void*>(widenRange))) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid ctype widen callback");
        }
        widenRange(ctype, digits, digits + count, result.data());
        return result;
    }
    for (std::size_t index = 0; index < count; ++index) {
        result[index] = static_cast<unsigned char>(digits[index]);
    }
    return result;
}

void InsertWideSeparators(std::vector<std::uint16_t>& text, const std::string& grouping, std::uint16_t separator, std::size_t offset, std::size_t prefix) {
    if (grouping.empty() || offset <= prefix) return;
    const char* group = grouping.c_str();
    while (*group != '\0' && static_cast<signed char>(*group) != CHAR_MAX && static_cast<signed char>(*group) > 0 && static_cast<std::size_t>(*group) < offset - prefix) {
        offset -= static_cast<std::size_t>(*group);
        text.insert(text.begin() + static_cast<std::ptrdiff_t>(offset), separator);
        if (static_cast<signed char>(group[1]) == CHAR_MAX) break;
        if (static_cast<signed char>(group[1]) > 0) ++group;
    }
}

GuestLocale::OutputIterator PutWideField(GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, const GuestLocale::IosBase& ios, std::uint16_t fill, const std::vector<std::uint16_t>& text, std::size_t prefix) {
    const std::int32_t width = ios.width;
    std::size_t fillCount = width <= 0 || static_cast<std::size_t>(width) <= text.size() ? 0 : static_cast<std::size_t>(width) - text.size();
    const std::int32_t adjust = ios.flags & IosAdjustField;
    if (adjust != IosLeft && adjust != IosInternal && fillCount != 0) {
        out = LibcRepeatWideElement_nid_no_patch(out, fill, fillCount);
        fillCount = 0;
    }
    if (prefix != 0) {
        out = LibcPutWideElements_nid_no_patch(out, text.data(), prefix);
    }
    if (adjust == IosInternal && fillCount != 0) {
        out = LibcRepeatWideElement_nid_no_patch(out, fill, fillCount);
        fillCount = 0;
    }
    if (prefix < text.size()) {
        out = LibcPutWideElements_nid_no_patch(out, text.data() + prefix, text.size() - prefix);
    }
    if (!WriteFieldChecked(stream, offsetof(GuestLocale::IosBase, width), std::int32_t{0})) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unwritable stream width");
    }
    if (fillCount != 0) {
        out = LibcRepeatWideElement_nid_no_patch(out, fill, fillCount);
    }
    return out;
}

}

extern "C" {

GuestLocale::OutputIterator APS5_VABI _ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_IputES3_RSt8ios_basewPcm_nid_postfix(
    const GuestLocale::Facet*, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, char* digits, std::size_t count) {
    GuestLocale::IosBase ios{};
    if (stream == nullptr || !CopyIn(ios, stream) || ios.locale == nullptr) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: a stream without a locale");
    }
    if (!CheckFieldWritable<std::int32_t>(stream, offsetof(GuestLocale::IosBase, width))) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: unwritable stream width");
    }
    GuestLocale::Implementation* localePtr = nullptr;
    GuestLocale::Implementation localeImpl{};
    if (!CopyIn(localePtr, ios.locale) || localePtr == nullptr || !CopyIn(localeImpl, localePtr)) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: a stream without a locale");
    }
    std::string raw;
    if (count != 0 && (digits == nullptr || !CopyGuestBytes(raw, digits, count))) {
        throw std::invalid_argument("num_put<wchar_t>::_Iput: an unreadable digit buffer");
    }
    std::size_t prefix = count > 0 && (raw[0] == '+' || raw[0] == '-') ? 1 : 0;
    if ((ios.flags & IosBaseField) == IosHex && prefix + 2 <= count && raw[prefix] == '0' && (raw[prefix + 1] == 'x' || raw[prefix + 1] == 'X')) {
        prefix += 2;
    }
    std::vector<std::uint16_t> text = WidenDigits(localeImpl, raw.data(), count);
    GuestLocale::GlobalLocaleHold punctHold;
    const GuestLocale::Facet* punct = StreamWideNumpunct(localeImpl, punctHold);
    if (punct != nullptr) {
        const auto* widePunct = reinterpret_cast<const GuestLocale::WideNumpunctFacet*>(punct);
        GuestLocale::WideNumpunctFacet punctFacet{};
        if (!CopyIn(punctFacet, widePunct) || punctFacet.base.vtable == nullptr) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable numpunct facet");
        }
        GuestLocale::WideNumpunctVtable vtable{};
        if (!CopyIn(vtable, reinterpret_cast<const GuestLocale::WideNumpunctVtable*>(punctFacet.base.vtable))) {
            throw std::invalid_argument("num_put<wchar_t>::_Iput: unreadable numpunct vtable");
        }
        const std::string grouping = TakeGrouping(widePunct, vtable);
        if (!grouping.empty() && static_cast<signed char>(grouping[0]) != CHAR_MAX && static_cast<signed char>(grouping[0]) > 0) {
            if (!vtable.thousandsSep || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.thousandsSep))) {
                throw std::invalid_argument("num_put<wchar_t>::_Iput: invalid numpunct thousandsSep callback");
            }
            InsertWideSeparators(text, grouping, vtable.thousandsSep(widePunct), count, prefix);
        }
    }
    return PutWideField(out, stream, ios, fill, text, prefix);
}

}

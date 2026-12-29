#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports2.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <unistd.h>
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <unistd.h>
#else
#include <unistd.h>
#endif

namespace {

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

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template<typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    if (!ValidSpan(destination, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, sizeof(T));
    return write.Open() && GuestWritable_nid_no_patch(destination, sizeof(T)) &&
        GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#else
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#endif
    }();
    return pageSize;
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
        "collate::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    return false;
#endif
}

bool CopyGuestCString(const char* source, std::string& destination) {
    if (!source) return false;
    destination.clear();
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    constexpr std::size_t ChunkSize = 4096;
    char chunk[ChunkSize];
    std::size_t offset = 0;
    for (;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const std::uintptr_t current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t count = std::min(pageRemaining, ChunkSize);
        if (!CopyInBytes(chunk, reinterpret_cast<const void*>(current), count)) return false;
        if (const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count))) {
            destination.append(chunk, static_cast<std::size_t>(end - chunk));
            return true;
        }
        destination.append(chunk, count);
        offset += count;
    }
}

void CopyGuestRange(const char* first, const char* last, std::string& destination, const char* function) {
    if ((first == nullptr) != (last == nullptr))
        throw std::invalid_argument(std::string(function) + ": invalid character range");
    const auto beginAddr = reinterpret_cast<std::uintptr_t>(first);
    const auto endAddr = reinterpret_cast<std::uintptr_t>(last);
    if (endAddr < beginAddr)
        throw std::invalid_argument(std::string(function) + ": invalid character range");
    const std::size_t length = endAddr - beginAddr;
    if (length != 0 && !CheckReadable(first, length))
        throw std::invalid_argument(std::string(function) + ": unreadable character range");
    destination.resize(length);
    if (length != 0 && !CopyInBytes(destination.data(), first, length))
        throw std::invalid_argument(std::string(function) + ": unreadable character range");
}

const GuestLocale::CollateVtable& BaseCollate() {
    return *reinterpret_cast<const GuestLocale::CollateVtable*>(&_ZTVSt7collateIcE_nid_postfix[2]);
}

GuestLocale::CollateVtable ReadFacetCollate(const GuestLocale::CollateFacet* self, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null facet");
    GuestLocale::CollateFacet facet{};
    if (!CopyIn(self, facet) || facet.base.vtable == nullptr)
        throw std::invalid_argument(std::string(function) + ": invalid facet");
    GuestLocale::CollateVtable vtable{};
    if (!CopyIn(facet.base.vtable, vtable))
        throw std::invalid_argument(std::string(function) + ": unreadable facet vtable");
    return vtable;
}

struct ScopedLocinfo {
    GuestLocale::LocinfoStorage storage{};
    bool active = false;

    explicit ScopedLocinfo(const char* localeName) {
        _ZNSt8_LocinfoC1EPKc_nid_postfix(&storage, localeName);
        active = true;
    }

    ~ScopedLocinfo() {
        if (active) _ZNSt8_LocinfoD1Ev_nid_postfix(&storage);
    }

    ScopedLocinfo(const ScopedLocinfo&) = delete;
    ScopedLocinfo& operator=(const ScopedLocinfo&) = delete;
};

void InitCollateFacet(GuestLocale::CollateFacet* self, const GuestLocale::CollateVtable& vtable, std::size_t references, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    GuestLocale::CollateFacet value{};
    value.base.vtable = &vtable.facet;
    value.base.references = static_cast<std::uint32_t>(references);
    value.base.reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(references) >> 32);
    value.collation = nullptr;
    value.wideCollation = nullptr;
    if (!CopyOut(self, value)) throw std::invalid_argument(std::string(function) + ": unwritable object");
}

void ConstructNamedCollate(GuestLocale::CollateFacet* self, const GuestLocale::CollateVtable& vtable, const char* localeName, std::size_t references, const char* function) {
    if (self == nullptr || !Writable(self, sizeof(*self)))
        throw std::invalid_argument(std::string(function) + ": unwritable object");
    std::string safeName;
    if (localeName == nullptr || !CopyGuestCString(localeName, safeName))
        throw std::invalid_argument(std::string(function) + ": invalid locale name");
    ScopedLocinfo locinfo(safeName.c_str());
    InitCollateFacet(self, vtable, references, function);
}

void ConstructCollateFromLocinfo(GuestLocale::CollateFacet* self, const GuestLocale::CollateVtable& vtable, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, const char* function) {
    if (self == nullptr || !Writable(self, sizeof(*self)))
        throw std::invalid_argument(std::string(function) + ": unwritable object");
    if (locinfo == nullptr || !CheckReadable(locinfo, sizeof(*locinfo)))
        throw std::invalid_argument(std::string(function) + ": unreadable _Locinfo");
    InitCollateFacet(self, vtable, references, function);
}

void InitCollateData(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, const char* function) {
    if (locinfo == nullptr || !CheckReadable(locinfo, sizeof(*locinfo)))
        throw std::invalid_argument(std::string(function) + ": unreadable _Locinfo");
    GuestLocale::CollateFacet value{};
    if (self == nullptr || !CopyIn(self, value))
        throw std::invalid_argument(std::string(function) + ": unreadable object");
    value.collation = nullptr;
    value.wideCollation = nullptr;
    if (!CopyOut(self, value)) throw std::invalid_argument(std::string(function) + ": unwritable object");
}

}

extern "C" {

void APS5_VABI _ZNSt7collateIcEC1Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references) {
    ConstructNamedCollate(self, BaseCollate(), "C", references, __func__);
}

void APS5_VABI _ZNSt7collateIcEC1EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references) {
    ConstructNamedCollate(self, BaseCollate(), localeName, references, __func__);
}

void APS5_VABI _ZNSt7collateIcEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructCollateFromLocinfo(self, BaseCollate(), locinfo, references, __func__);
}

void APS5_VABI _ZNSt7collateIcEC2Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references) {
    ConstructNamedCollate(self, BaseCollate(), "C", references, __func__);
}

void APS5_VABI _ZNSt7collateIcEC2EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references) {
    ConstructNamedCollate(self, BaseCollate(), localeName, references, __func__);
}

void APS5_VABI _ZNSt7collateIcEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructCollateFromLocinfo(self, BaseCollate(), locinfo, references, __func__);
}

void APS5_VABI _ZNSt7collateIcE5_InitERKSt8_Locinfo_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo) {
    InitCollateData(self, locinfo, __func__);
}

void APS5_VABI _ZNSt7collateIwEC1Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references) {
    ConstructNamedCollate(self, *GuestWideCollateVtable_nid_no_patch(), "C", references, __func__);
}

void APS5_VABI _ZNSt7collateIwEC1EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references) {
    ConstructNamedCollate(self, *GuestWideCollateVtable_nid_no_patch(), localeName, references, __func__);
}

void APS5_VABI _ZNSt7collateIwEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructCollateFromLocinfo(self, *GuestWideCollateVtable_nid_no_patch(), locinfo, references, __func__);
}

void APS5_VABI _ZNSt7collateIwEC2Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references) {
    ConstructNamedCollate(self, *GuestWideCollateVtable_nid_no_patch(), "C", references, __func__);
}

void APS5_VABI _ZNSt7collateIwEC2EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references) {
    ConstructNamedCollate(self, *GuestWideCollateVtable_nid_no_patch(), localeName, references, __func__);
}

void APS5_VABI _ZNSt7collateIwEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructCollateFromLocinfo(self, *GuestWideCollateVtable_nid_no_patch(), locinfo, references, __func__);
}

void APS5_VABI _ZNSt7collateIwE5_InitERKSt8_Locinfo_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo) {
    InitCollateData(self, locinfo, __func__);
}

void APS5_VABI _ZNSt7collateIcED0Ev_nid_postfix(GuestLocale::CollateFacet* self) {
    if (self == nullptr || !Writable(self, sizeof(*self)))
        throw std::invalid_argument("collate<char>::~collate: invalid object");
    _ZdlPv_nid_no_patch(self);
}

int APS5_VABI sceLibcInternalCollateDoCompare_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first1, const char* last1, const char* first2, const char* last2) {
    std::string left;
    std::string right;
    CopyGuestRange(first1, last1, left, "collate::do_compare");
    CopyGuestRange(first2, last2, right, "collate::do_compare");
    return BaseCollate().compare(self, left.data(), left.data() + left.size(), right.data(), right.data() + right.size());
}
APS5_EXPORT("1eEXfeW6wrI", sceLibcInternalCollateDoCompare_nid_no_patch);

GuestLocale::String* APS5_VABI sceLibcInternalCollateDoTransform_nid_no_patch(GuestLocale::String* result, const GuestLocale::CollateFacet* self, const char* first, const char* last) {
    if (result == nullptr || !Writable(result, sizeof(*result)))
        throw std::invalid_argument("collate::do_transform: unwritable result");
    std::string input;
    CopyGuestRange(first, last, input, "collate::do_transform");
    GuestLocale::String localResult{};
    BaseCollate().transform(&localResult, self, input.data(), input.data() + input.size());
    bool published = false;
    try {
        published = CopyOut(result, localResult);
    } catch (...) {
        LibcReleaseStringStorage_nid_no_patch(&localResult);
        throw;
    }
    if (!published) {
        LibcReleaseStringStorage_nid_no_patch(&localResult);
        throw std::invalid_argument("collate::do_transform: unwritable result");
    }
    return result;
}
APS5_EXPORT("gYlF567r3-A", sceLibcInternalCollateDoTransform_nid_no_patch);

std::int64_t APS5_VABI sceLibcInternalCollateDoHash_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first, const char* last) {
    std::string input;
    CopyGuestRange(first, last, input, "collate::do_hash");
    return BaseCollate().hash(self, input.data(), input.data() + input.size());
}
APS5_EXPORT("GSAXi4F1SlM", sceLibcInternalCollateDoHash_nid_no_patch);

int APS5_VABI sceLibcInternalCollateCompare_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first1, const char* last1, const char* first2, const char* last2) {
    const GuestLocale::CollateVtable vtable = ReadFacetCollate(self, "collate::compare");
    if (!vtable.compare || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.compare)))
        throw std::invalid_argument("collate::compare: invalid vtable entry");
    if (vtable.compare == BaseCollate().compare)
        return sceLibcInternalCollateDoCompare_nid_no_patch(self, first1, last1, first2, last2);
    return vtable.compare(self, first1, last1, first2, last2);
}
APS5_EXPORT("Q-8lQCGMj4g", sceLibcInternalCollateCompare_nid_no_patch);

std::int64_t APS5_VABI sceLibcInternalCollateHash_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first, const char* last) {
    const GuestLocale::CollateVtable vtable = ReadFacetCollate(self, "collate::hash");
    if (!vtable.hash || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.hash)))
        throw std::invalid_argument("collate::hash: invalid vtable entry");
    if (vtable.hash == BaseCollate().hash)
        return sceLibcInternalCollateDoHash_nid_no_patch(self, first, last);
    return vtable.hash(self, first, last);
}
APS5_EXPORT("6vYXzFD-mrk", sceLibcInternalCollateHash_nid_no_patch);

int APS5_VABI _ZSt9_LStrcollIcEiPKT_S2_S2_S2_PKSt8_Collvec_nid_postfix(const char* first1, const char* last1, const char* first2, const char* last2, const void* collvec) {
    (void)collvec;
    return sceLibcInternalCollateDoCompare_nid_no_patch(nullptr, first1, last1, first2, last2);
}

int APS5_VABI _Strcollx_nid_postfix(const char* s1, const char* s2, LibcCollationState* state) {
    (void)state;
    std::string left;
    std::string right;
    if (!CopyGuestCString(s1, left) || !CopyGuestCString(s2, right))
        throw std::invalid_argument("_Strcollx: unreadable string");
    return BaseCollate().compare(nullptr, left.data(), left.data() + left.size(), right.data(), right.data() + right.size());
}

}

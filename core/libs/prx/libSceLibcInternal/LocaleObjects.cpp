#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports2.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#else
#include <fstream>
#include <string>
#endif

namespace {

std::atomic<GuestLocale::Implementation*> g_globalLocale{nullptr};

static_assert(offsetof(GuestLocale::Implementation, base) == 0);

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite write;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t size) : write(address, size) {
        ok = address != nullptr && write.Open() && GuestWritable_nid_no_patch(address, size);
    }
};

template <typename T>
bool CopyIn(const void* source, T& out) {
    if (source == nullptr) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template <typename T>
bool CopyOut(void* destination, const T& value) {
    const GuestWriteScope scope(destination, sizeof(T));
    return scope.ok && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

bool IsExecutableAddress(const void* address) {
    if (address == nullptr) return false;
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
    const mach_vm_address_t query = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = query;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS) {
        return false;
    }
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return query >= region && (query - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#else
    const std::uintptr_t target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const std::size_t dash = line.find('-');
        const std::size_t space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space <= dash + 1) continue;
        char* endFirst = nullptr;
        char* endSecond = nullptr;
        const unsigned long long start = std::strtoull(line.c_str(), &endFirst, 16);
        const unsigned long long end = std::strtoull(line.c_str() + dash + 1, &endSecond, 16);
        if (endFirst != line.c_str() + dash || endSecond != line.c_str() + space) continue;
        if (target < start || target >= end) continue;
        return space + 3 < line.size() && line[space + 3] == 'x';
    }
    return false;
#endif
}

void* ReferenceCountAddress(GuestLocale::Implementation* locale) {
    if (locale == nullptr) return nullptr;
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(locale);
    constexpr std::size_t offset = offsetof(GuestLocale::Facet, references);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return nullptr;
    const std::uintptr_t address = base + offset;
    if (sizeof(std::uint32_t) - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return nullptr;
    return reinterpret_cast<void*>(address);
}

void ConstructLocimp(GuestLocale::Implementation* self, bool transparent) {
    const GuestLocale::Implementation value{{LibcLocimpVtable_nid_no_patch(), 1, 0}, nullptr, 0, 0, transparent, "*"};
    if (!CopyOut(self, value)) {
        throw std::invalid_argument("_Locimp: null object");
    }
}

struct LocimpWriteScope {
    GuestWriteScope write;

    explicit LocimpWriteScope(GuestLocale::Implementation* self) : write(self, sizeof(*self)) {
        if (!write.ok || !GuestReadable_nid_no_patch(self, sizeof(*self)) ||
            reinterpret_cast<std::uintptr_t>(self) % alignof(GuestLocale::Implementation) != 0) {
            throw std::invalid_argument("_Locimp destroy: invalid object");
        }
    }
};

void DestroyLocimp(GuestLocale::Implementation* self) {
    const LocimpWriteScope write(self);
    LibcLocimpVtable_nid_no_patch()->destroy(&self->base);
}

void DeleteLocimp(GuestLocale::Implementation* self) {
    DestroyLocimp(self);
    _ZdlPv_nid_no_patch(self);
}

} // namespace

extern "C" {

void APS5_VABI sceLibcInternalLocinfoBaseConstructor_nid_no_patch(void* self, const char* localeName) {
    _ZNSt8_LocinfoC1EPKc_nid_postfix(static_cast<GuestLocale::LocinfoStorage*>(self), localeName);
}
APS5_EXPORT("pN02FS5SPgg", sceLibcInternalLocinfoBaseConstructor_nid_no_patch);

void APS5_VABI sceLibcInternalLocinfoBaseDestructor_nid_no_patch(void* self) {
    _ZNSt8_LocinfoD1Ev_nid_postfix(static_cast<GuestLocale::LocinfoStorage*>(self));
}
APS5_EXPORT("YXVCU6PdgZk", sceLibcInternalLocinfoBaseDestructor_nid_no_patch);

void APS5_VABI sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(void* self, const void* source) {
    _ZNSt6locale7_LocimpC1ERKS0__nid_postfix(static_cast<GuestLocale::Implementation*>(self), static_cast<const GuestLocale::Implementation*>(source));
}
APS5_EXPORT("dsJKehuajH4", sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch);

GuestLocaleFacade* APS5_VABI _ZNSt6locale6globalERKS__nid_postfix(GuestLocaleFacade* result, const GuestLocaleFacade* locale) {
    GuestLocaleFacade localeCopy{};
    if (!CopyIn(locale, localeCopy) || localeCopy.implementation == nullptr) {
        throw std::invalid_argument("locale::global: null locale");
    }
    GuestLocale::Implementation implCopy{};
    if (!CopyIn(localeCopy.implementation, implCopy) || implCopy.base.vtable == nullptr) {
        throw std::invalid_argument("locale::global: unreadable locale implementation");
    }
    GuestLocale::FacetVtable vtableCopy{};
    if (!CopyIn(implCopy.base.vtable, vtableCopy) ||
        vtableCopy.retain == nullptr || vtableCopy.release == nullptr || vtableCopy.deleteObject == nullptr ||
        !IsExecutableAddress(reinterpret_cast<const void*>(vtableCopy.retain)) ||
        !IsExecutableAddress(reinterpret_cast<const void*>(vtableCopy.release)) ||
        !IsExecutableAddress(reinterpret_cast<const void*>(vtableCopy.deleteObject))) {
        throw std::invalid_argument("locale::global: invalid locale vtable");
    }
    const GuestWriteScope implRefWrite(ReferenceCountAddress(localeCopy.implementation), sizeof(std::uint32_t));
    if (!implRefWrite.ok) {
        throw std::invalid_argument("locale::global: unwritable locale implementation");
    }
    const GuestWriteScope resultWrite(result, sizeof(*result));
    if (!resultWrite.ok) {
        throw std::invalid_argument("locale::global: unwritable result");
    }
    const GuestLocaleFacade swapped{LibcSwapGlobalLocale_nid_no_patch(localeCopy.implementation)};
    if (!GuestCopyOut_nid_no_patch(result, &swapped, sizeof(swapped))) {
        throw std::invalid_argument("locale::global: unwritable result");
    }
    return result;
}

GuestLocaleFacade* APS5_VABI _ZNSt6locale5emptyEv_nid_no_patch(GuestLocaleFacade* result) {
    const GuestWriteScope resultWrite(result, sizeof(*result));
    if (!resultWrite.ok) throw std::invalid_argument("locale::empty: unwritable result");
    std::unique_ptr<GuestLocale::Implementation, decltype(&_ZdlPv_nid_no_patch)> locale{
        static_cast<GuestLocale::Implementation*>(_Znwm_nid_no_patch(sizeof(GuestLocale::Implementation))), &_ZdlPv_nid_no_patch};
    ConstructLocimp(locale.get(), true);
    const GuestLocaleFacade value{locale.get()};
    if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) throw std::invalid_argument("locale::empty: unwritable result");
    locale.release();
    return result;
}
APS5_EXPORT("K-5mtupQZ4g", _ZNSt6locale5emptyEv_nid_no_patch);

void APS5_VABI _ZNSt6locale7_LocimpC1Eb_nid_postfix(GuestLocale::Implementation* self, bool transparent) {
    ConstructLocimp(self, transparent);
}

void APS5_VABI _ZNSt6locale7_LocimpD0Ev_nid_postfix(GuestLocale::Implementation* self) {
    DeleteLocimp(self);
}

void APS5_VABI _ZNSt6locale7_LocimpD1Ev_nid_no_patch(GuestLocale::Implementation* self) {
    DestroyLocimp(self);
}
APS5_EXPORT("aD-iqbVlHmQ", _ZNSt6locale7_LocimpD1Ev_nid_no_patch);

void APS5_VABI _ZNSt6locale7_LocimpD2Ev_nid_no_patch(GuestLocale::Implementation* self) {
    DestroyLocimp(self);
}
APS5_EXPORT("So6gSmJMYDs", _ZNSt6locale7_LocimpD2Ev_nid_no_patch);

void APS5_VABI _ZNSt6locale7_LocimpC2Eb_nid_postfix(GuestLocale::Implementation* self, bool transparent) {
    ConstructLocimp(self, transparent);
}

void APS5_VABI _ZNSt8_LocinfoC1EiPKc_nid_postfix(GuestLocale::LocinfoStorage* self, int category, const char* localeName) {
    if (self == nullptr) {
        throw std::invalid_argument("_Locinfo: null object");
    }
    if (category < 0 || (static_cast<unsigned int>(category) & ~0x3fU) != 0) {
        throw std::invalid_argument("_Locinfo: invalid locale category");
    }
    _ZNSt8_LocinfoC1EPKc_nid_postfix(self, localeName);
}

void APS5_VABI _ZNSt8_LocinfoC2EiPKc_nid_postfix(GuestLocale::LocinfoStorage* self, int category, const char* localeName) {
    _ZNSt8_LocinfoC1EiPKc_nid_postfix(self, category, localeName);
}

void APS5_VABI _ZNSt8_LocinfoC1ERKSs_nid_postfix(GuestLocale::LocinfoStorage* self, const GuestLocale::String* localeName) {
    GuestLocale::String name{};
    if (localeName == nullptr || !GuestCopyIn_nid_no_patch(&name, localeName, sizeof(name)))
        throw std::invalid_argument("_Locinfo: unreadable locale name string");
    const char* text = name.capacity > GuestLocale::StringInlineCapacity ? name.pointer : localeName->buffer;
    _ZNSt8_LocinfoC1EPKc_nid_postfix(self, text);
}

void APS5_VABI _ZNSt8_LocinfoC2ERKSs_nid_postfix(GuestLocale::LocinfoStorage* self, const GuestLocale::String* localeName) {
    _ZNSt8_LocinfoC1ERKSs_nid_postfix(self, localeName);
}

GuestLocale::LocinfoStorage* APS5_VABI _ZNSt8_Locinfo8_AddcatsEiPKc_nid_postfix(GuestLocale::LocinfoStorage* self, int category, const char* localeName) {
    GuestLocale::LocinfoStorage checked{};
    _ZNSt8_LocinfoC1EiPKc_nid_postfix(&checked, category, localeName);
    if (self == nullptr) throw std::invalid_argument("_Locinfo::_Addcats: null object");
    return self;
}

void* APS5_VABI _Getgloballocale_nid_postfix() {
    return g_globalLocale.load(std::memory_order_acquire);
}

void APS5_VABI _Setgloballocale_nid_postfix(void* pointer) {
    g_globalLocale.store(static_cast<GuestLocale::Implementation*>(pointer), std::memory_order_release);
}

}

namespace {

void ReleaseLocaleReference(const void* pointer) {
    GuestLocale::Implementation* locale = nullptr;
    if (!CopyIn(pointer, locale)) {
        throw std::invalid_argument("_Deletegloballocale: null locale reference");
    }
    if (locale == nullptr) return;
    GuestLocale::Facet baseCopy{};
    if (reinterpret_cast<std::uintptr_t>(locale) % alignof(GuestLocale::Implementation) != 0 ||
        !CopyIn(locale, baseCopy) || baseCopy.vtable == nullptr) {
        throw std::invalid_argument("_Deletegloballocale: unreadable locale object");
    }
    GuestLocale::FacetVtable vtableCopy{};
    if (LibcOwnsLocaleVtable_nid_no_patch(baseCopy.vtable)) {
        vtableCopy = *baseCopy.vtable;
    } else if (!CopyIn(baseCopy.vtable, vtableCopy) ||
               !IsExecutableAddress(reinterpret_cast<const void*>(vtableCopy.release))) {
        throw std::invalid_argument("_Deletegloballocale: invalid locale vtable");
    }
    const auto* native = LibcLocimpVtable_nid_no_patch();
    if (vtableCopy.release == native->release && vtableCopy.deleteObject == native->deleteObject) {
        {
            const LocimpWriteScope write(locale);
            if (!native->release(&locale->base)) return;
            native->destroy(&locale->base);
        }
        _ZdlPv_nid_no_patch(locale);
        return;
    }
    GuestLocale::Facet* released = nullptr;
    {
        const GuestWriteScope refWrite(ReferenceCountAddress(locale), sizeof(std::uint32_t));
        if (!refWrite.ok) {
            throw std::invalid_argument("_Deletegloballocale: unwritable locale object");
        }
        released = vtableCopy.release(reinterpret_cast<GuestLocale::Facet*>(locale));
    }
    if (released == nullptr) return;
    GuestLocale::Facet releasedCopy{};
    if (!CopyIn(released, releasedCopy) || releasedCopy.vtable == nullptr) {
        throw std::invalid_argument("_Deletegloballocale: unreadable released locale");
    }
    GuestLocale::FacetVtable releasedVtable{};
    if (LibcOwnsLocaleVtable_nid_no_patch(releasedCopy.vtable)) {
        releasedVtable = *releasedCopy.vtable;
    } else if (!CopyIn(releasedCopy.vtable, releasedVtable) ||
               !IsExecutableAddress(reinterpret_cast<const void*>(releasedVtable.deleteObject))) {
        throw std::invalid_argument("_Deletegloballocale: invalid released locale vtable");
    }
    if (releasedVtable.deleteObject == native->deleteObject) {
        DeleteLocimp(reinterpret_cast<GuestLocale::Implementation*>(released));
    } else {
        releasedVtable.deleteObject(released);
    }
}

} // namespace

extern "C" {

void APS5_VABI _ZNSt6localeD1Ev_nid_no_patch(GuestLocaleFacade* self) {
    ReleaseLocaleReference(self);
}
APS5_EXPORT("pMWnITHysPc", _ZNSt6localeD1Ev_nid_no_patch);

void APS5_VABI _Deletegloballocale_nid_postfix(void* pointer) {
    ReleaseLocaleReference(pointer);
}

}

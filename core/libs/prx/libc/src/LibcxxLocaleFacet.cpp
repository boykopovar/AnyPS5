#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv117__class_type_infoE_nid_postfix;
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
}

namespace {

constexpr std::uint64_t OnceUnset = 0;
constexpr std::uint64_t OnceRunning = 1;
constexpr std::uint64_t OnceComplete = ~std::uint64_t{0};

std::atomic<std::uint32_t> nextLocaleId{0};

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

void RequireReadable(const void* source, std::size_t bytes) {
    if (!bytes) return;
    ErrnoGuard guard;
    if (source == nullptr) APS5_INVALID_ARG_EX;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    if (!GuestReadable_nid_no_patch(source, bytes)) APS5_INVALID_ARG_EX;
}

void CopyIn(void* destination, const void* source, std::size_t bytes) {
    if (!bytes) return;
    RequireReadable(source, bytes);
    ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) APS5_INVALID_ARG_EX;
}

class GuestWriteScope {
public:
    GuestWriteScope(void* pointer, std::size_t bytes)
        : savedErrno(), guard(pointer ? pointer : nullptr, pointer ? bytes : 0) {
        if (!bytes) return;
        if (!pointer || !guard.Open() || !GuestWritable_nid_no_patch(pointer, bytes))
            APS5_INVALID_ARG_EX;
    }
    GuestWriteScope(const GuestWriteScope&) = delete;
    GuestWriteScope& operator=(const GuestWriteScope&) = delete;

private:
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
};

bool IsExecutableAddress(const void* address) {
    if (address == nullptr) return false;
    ErrnoGuard guard;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    return (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
#elif defined(__APPLE__)
    mach_vm_address_t region = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t objectName = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &objectName) != KERN_SUCCESS)
        return false;
    if (objectName != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), objectName);
    const auto target = reinterpret_cast<mach_vm_address_t>(address);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#else
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ', dash == std::string::npos ? 0 : dash + 1);
        if (dash == std::string::npos || space == std::string::npos || space + 3 >= line.size()) continue;
        const auto start = std::strtoull(line.c_str(), nullptr, 16);
        const auto end = std::strtoull(line.c_str() + dash + 1, nullptr, 16);
        if (target >= start && target < end)
            return line[space + 3] == 'x';
    }
    return false;
#endif
}

std::atomic_ref<std::uint64_t> FlagRef(std::uintptr_t base) {
    return std::atomic_ref<std::uint64_t>(*reinterpret_cast<std::uint64_t*>(base + offsetof(GuestLocale::LibcxxLocaleId, flag)));
}

const void* const* TypeInfoVptr(LibcException::TypeInfoVtable& vtable) {
    return reinterpret_cast<const void* const*>(&vtable) + 2;
}

const LibcException::TypeRecord SharedCountType {
    TypeInfoVptr(_ZTVN10__cxxabiv117__class_type_infoE_nid_postfix), "NSt3__114__shared_countE", nullptr,
};

}

namespace GuestLocale {

std::size_t LibcxxClassicFacetIndex_nid_no_patch(LibcxxLocaleId& facet) {
    auto flag = FlagRef(reinterpret_cast<std::uintptr_t>(&facet));
    auto state = flag.load(std::memory_order_acquire);
    while (state != OnceComplete) {
        if (state == OnceUnset) {
            if (!flag.compare_exchange_weak(state, OnceRunning, std::memory_order_acquire)) continue;
            facet.id = static_cast<std::int32_t>(nextLocaleId.fetch_add(1) + 1u);
            flag.store(OnceComplete, std::memory_order_release);
            break;
        }
        if (state != OnceRunning) APS5_INVALID_ARG_EX;
        std::this_thread::yield();
        state = flag.load(std::memory_order_acquire);
    }
    return static_cast<std::size_t>(facet.id) - 1;
}

}

extern "C" {

void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix(void*, const void*) {}

void APS5_VABI _ZNSt3__16locale5facetD2Ev_nid_postfix(GuestLocale::LibcxxFacet* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    RequireReadable(self, sizeof(*self));
}

void APS5_VABI _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix(GuestLocale::LibcxxFacet* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    GuestLocale::LibcxxFacet snapshot{};
    CopyIn(&snapshot, self, sizeof(snapshot));
    {
        GuestWriteScope writeScope(self, sizeof(*self));
    }
    if (snapshot.vtable == nullptr) APS5_INVALID_ARG_EX;
    GuestLocale::LibcxxFacetVtable vtable{};
    CopyIn(&vtable, snapshot.vtable, sizeof(vtable));
    if (vtable.deleteObject == nullptr || !IsExecutableAddress(reinterpret_cast<const void*>(vtable.deleteObject)))
        APS5_INVALID_ARG_EX;
    vtable.deleteObject(self);
}

extern const LibcException::TypeRecord _ZTINSt3__16locale5facetE_nid_postfix {
    TypeInfoVptr(_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix), "NSt3__16locale5facetE", &SharedCountType,
};

std::int64_t APS5_VABI _ZNSt3__16locale2id5__getEv_nid_postfix(GuestLocale::LibcxxLocaleId* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    const auto base = reinterpret_cast<std::uintptr_t>(self);
    if (base % alignof(GuestLocale::LibcxxLocaleId) != 0 ||
        sizeof(GuestLocale::LibcxxLocaleId) - 1 > std::numeric_limits<std::uintptr_t>::max() - base)
        APS5_INVALID_ARG_EX;
    RequireReadable(self, sizeof(GuestLocale::LibcxxLocaleId));
    std::uint64_t state = FlagRef(base).load(std::memory_order_acquire);
    std::optional<GuestWriteScope> writeScope;
    while (state != OnceComplete) {
        if (state == OnceUnset) {
            if (!writeScope.has_value())
                writeScope.emplace(self, sizeof(GuestLocale::LibcxxLocaleId));
            if (!FlagRef(base).compare_exchange_weak(state, OnceRunning, std::memory_order_acquire)) continue;
            struct OnceGuard {
                std::uintptr_t address;
                bool active = true;
                ~OnceGuard() noexcept {
                    if (active)
                        FlagRef(address).store(OnceUnset, std::memory_order_release);
                }
            } onceGuard{base};
            const auto assigned = static_cast<std::int32_t>(nextLocaleId.fetch_add(1) + 1u);
            bool wroteId = false;
            {
                ErrnoGuard guard;
                wroteId = GuestCopyOut_nid_no_patch(
                    reinterpret_cast<void*>(base + offsetof(GuestLocale::LibcxxLocaleId, id)),
                    &assigned, sizeof(assigned));
            }
            if (!wroteId)
                APS5_INVALID_ARG_EX;
            FlagRef(base).store(OnceComplete, std::memory_order_release);
            onceGuard.active = false;
            return static_cast<std::int64_t>(assigned) - 1;
        }
        if (state != OnceRunning)
            throw std::invalid_argument(std::string(__func__) + ": invalid once_flag state");
        std::this_thread::yield();
        RequireReadable(self, sizeof(GuestLocale::LibcxxLocaleId));
        state = FlagRef(base).load(std::memory_order_acquire);
    }
    return static_cast<std::int64_t>(*reinterpret_cast<const std::int32_t*>(base + offsetof(GuestLocale::LibcxxLocaleId, id))) - 1;
}

GuestLocale::LibcxxLocaleId _ZNSt3__15ctypeIcE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17codecvtIDic11__mbstate_tE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17collateIcE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__18messagesIcE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__18numpunctIcE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__18numpunctIwE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__15ctypeIwE2idE_nid_postfix {};
GuestLocale::LibcxxLocaleId _ZNSt3__17collateIwE2idE_nid_postfix {};

}

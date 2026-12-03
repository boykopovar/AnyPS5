//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/3b5b5c1ec4a3095ab096dd780e84d7ab81f3d7ff/libcxx/src/memory.cpp

#include "prx/libc/include/LibcxxWeakCount.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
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
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

struct LibcxxWeakCountVtable {
    std::uintptr_t precedingSlots[4];
    void (APS5_VABI* onZeroSharedWeak)(LibcxxWeakCount*);
};

static_assert(offsetof(LibcxxWeakCount, sharedOwners) == 8);
static_assert(offsetof(LibcxxWeakCount, weakOwners) == 16);
static_assert(offsetof(LibcxxWeakCountVtable, onZeroSharedWeak) == 32);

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

template <typename T>
bool CopyIn(const void* source, T& out) {
    if (!ValidSpan(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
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
        "LibcxxWeakCount::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("LibcxxWeakCount::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

}

extern "C" {

LibcxxWeakCount* APS5_VABI _ZNSt3__119__shared_weak_count4lockEv_nid_postfix(LibcxxWeakCount* self) {
    const ErrnoGuard savedErrno;
    if (!self || reinterpret_cast<std::uintptr_t>(self) % alignof(LibcxxWeakCount) != 0 ||
        !ValidSpan(self, sizeof(*self)))
        throw std::invalid_argument("libc++ weak reference: invalid control block");
    const GuestArena::HostWrite write(self, sizeof(*self));
    if (!write.Open() || !GuestWritable_nid_no_patch(self, sizeof(*self)))
        throw std::invalid_argument("libc++ weak reference: invalid control block");
    const auto base = reinterpret_cast<std::uintptr_t>(self);
    std::atomic_ref owners(*reinterpret_cast<std::uint64_t*>(base + offsetof(LibcxxWeakCount, sharedOwners)));
    auto count = owners.load();
    while (count != UINT64_MAX) {
        if (owners.compare_exchange_weak(count, count + 1)) return self;
    }
    return nullptr;
}

void APS5_VABI _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(LibcxxWeakCount* self) {
    void (APS5_VABI* cleanup)(LibcxxWeakCount*) = nullptr;
    {
        const ErrnoGuard savedErrno;
        if (!self || reinterpret_cast<std::uintptr_t>(self) % alignof(LibcxxWeakCount) != 0 ||
            !ValidSpan(self, sizeof(*self)))
            throw std::invalid_argument("libc++ weak reference: invalid control block");
        const GuestArena::HostWrite write(self, sizeof(*self));
        if (!write.Open() || !GuestWritable_nid_no_patch(self, sizeof(*self)))
            throw std::invalid_argument("libc++ weak reference: invalid control block");
        const auto base = reinterpret_cast<std::uintptr_t>(self);
        std::atomic_ref owners(*reinterpret_cast<std::int64_t*>(base + offsetof(LibcxxWeakCount, weakOwners)));
        if (owners.fetch_sub(1, std::memory_order_acq_rel) != 0) return;
        struct WeakCountRollback {
            std::atomic_ref<std::int64_t> counter;
            bool active = true;
            ~WeakCountRollback() noexcept {
                if (active) counter.fetch_add(1, std::memory_order_release);
            }
        } rollback{owners};
        const void* vtablePointer = nullptr;
        LibcxxWeakCountVtable vtable{};
        if (!CopyIn(reinterpret_cast<const void*>(base + offsetof(LibcxxWeakCount, vtable)), vtablePointer) ||
            !vtablePointer || !CopyIn(vtablePointer, vtable) || !vtable.onZeroSharedWeak ||
            !IsExecutableAddress(reinterpret_cast<const void*>(vtable.onZeroSharedWeak)))
            throw std::invalid_argument("libc++ weak reference: invalid cleanup callback");
        cleanup = vtable.onZeroSharedWeak;
        rollback.active = false;
    }
    cleanup(self);
}

}

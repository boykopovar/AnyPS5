/***************************************************************************/
/*                                                                         */
/*  ftobjs.c                                                               */
/*                                                                         */
/*    The FreeType private base classes (body).                            */
/*                                                                         */
/*  Copyright 1996-2013 by                                                 */
/*  David Turner, Robert Wilhelm, and Werner Lemberg.                      */
/*                                                                         */
/*  This file is part of the FreeType project, and may only be used,       */
/*  modified, and distributed under the terms of the FreeType project      */
/*  license, LICENSE.TXT.  By continuing to use, modify, or distribute     */
/*  this file you indicate that you have read the license and              */
/*  understand and accept it fully.                                        */
/*                                                                         */
/***************************************************************************/
// https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftobjs.c

#include "prx/libSceFreeTypeOt/include/ModuleService.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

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

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template <typename TValue>
bool Misaligned(const TValue* value) {
    return reinterpret_cast<std::uintptr_t>(value) % alignof(TValue) != 0;
}

bool ValidSpan(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 0) return true;
    if (address == 0) return false;
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename TValue>
TValue ReadField(const void* base, std::size_t offset, const char* function) {
    if (!base) NotImplemented_nid_no_patch(function);
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) NotImplemented_nid_no_patch(function);
    const auto address = baseAddress + offset;
    if (!ValidSpan(address, sizeof(TValue))) NotImplemented_nid_no_patch(function);
    const void* source = reinterpret_cast<const void*>(address);
    TValue value{};
    bool copied = false;
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(value));
        copied = GuestReadable_nid_no_patch(source, sizeof(value)) &&
            GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    }
    if (!copied) NotImplemented_nid_no_patch(function);
    return value;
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
        "ft_module_get_service::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("ft_module_get_service::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

void* Request(FreeType::GuestServiceModuleRec* module, const char* serviceId, const char* function) {
    if (!module || Misaligned(module)) NotImplemented_nid_no_patch(function);
    const auto* clazz = ReadField<FreeType::GuestModuleClass*>(module, offsetof(FreeType::GuestServiceModuleRec, clazz), function);
    if (!clazz || Misaligned(clazz)) NotImplemented_nid_no_patch(function);
    void* const requesterAddress = ReadField<void*>(clazz, offsetof(FreeType::GuestModuleClass, get_interface), function);
    if (!requesterAddress) return nullptr;
    if (!IsExecutableAddress(requesterAddress)) NotImplemented_nid_no_patch(function);
    const auto requester = reinterpret_cast<FreeType::GuestServiceRequester>(requesterAddress);
    return requester(module, serviceId);
}

constexpr std::size_t MaxModules = sizeof(FreeType::GuestServiceLibraryRec::modules) / sizeof(FreeType::GuestServiceModuleRec*);

}

extern "C" void* APS5_VABI ft_module_get_service_nid_postfix(FreeType::GuestServiceModuleRec* module, const char* serviceId) {
    if (!module) return nullptr;
    if (void* service = Request(module, serviceId, __func__)) return service;
    const auto* library = ReadField<FreeType::GuestServiceLibraryRec*>(module, offsetof(FreeType::GuestServiceModuleRec, library), __func__);
    if (!library || Misaligned(library)) NotImplemented_nid_no_patch(__func__);
    const auto count = ReadField<std::uint32_t>(library, offsetof(FreeType::GuestServiceLibraryRec, numModules), __func__);
    if (count > MaxModules) NotImplemented_nid_no_patch(__func__);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto* candidate = ReadField<FreeType::GuestServiceModuleRec*>(
            library,
            offsetof(FreeType::GuestServiceLibraryRec, modules) + static_cast<std::size_t>(i) * sizeof(FreeType::GuestServiceModuleRec*),
            __func__);
        if (candidate == module) continue;
        if (void* service = Request(candidate, serviceId, __func__)) return service;
    }
    return nullptr;
}

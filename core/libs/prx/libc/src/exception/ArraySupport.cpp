#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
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

struct CheckedArrayWrite {
    std::optional<GuestArena::HostWrite> write;

    CheckedArrayWrite(void* array, std::size_t count, std::size_t size) {
        if (count == 0 || size == 0) return;
        if (size > std::numeric_limits<std::size_t>::max() / count)
            throw std::invalid_argument("guest array range is not writable");
        const std::size_t bytes = count * size;
        if (!ValidSpan(array, bytes))
            throw std::invalid_argument("guest array range is not writable");
        const ErrnoGuard savedErrno;
        write.emplace(array, bytes);
        if (!write->Open() || !GuestWritable_nid_no_patch(array, bytes)) {
            write.reset();
            throw std::invalid_argument("guest array range is not writable");
        }
    }

    ~CheckedArrayWrite() {
        const ErrnoGuard savedErrno;
        write.reset();
    }

    CheckedArrayWrite(const CheckedArrayWrite&) = delete;
    CheckedArrayWrite& operator=(const CheckedArrayWrite&) = delete;
};

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (!ValidSpan(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    if (!ValidSpan(destination, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, sizeof(T));
    return write.Open() && GuestWritable_nid_no_patch(destination, sizeof(T)) &&
        GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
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
        "__cxa_vec::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    throw std::runtime_error("__cxa_vec::IsExecutableAddress: no checked executable probe is available on this host");
#endif
}

template<typename TFunction>
void RequireExecutable(TFunction callback, const char* message) {
    if (callback && !IsExecutableAddress(reinterpret_cast<const void*>(callback)))
        throw std::invalid_argument(message);
}

void RequireReadableArrayRange(const void* source, std::size_t count, std::size_t size) {
    if (count == 0 || size == 0) return;
    if (size > std::numeric_limits<std::size_t>::max() / count || !CheckReadable(source, count * size))
        throw std::invalid_argument("guest array range is not accessible");
}

}

extern "C" {
void APS5_VABI __cxa_vec_cleanup_nid_postfix(void* array, std::size_t count, std::size_t size, void (APS5_VABI *destroy)(void*)) {
    if (!destroy) return;
    RequireExecutable(destroy, "__cxa_vec_cleanup: invalid destructor callback");
    const CheckedArrayWrite writeGuard(array, count, size);
    try {
        while (count) destroy(static_cast<unsigned char*>(array) + --count * size);
    } catch (...) { LibcException::Terminate(); }
}
void APS5_VABI __cxa_vec_ctor_nid_postfix(void* array, std::size_t count, std::size_t size, void (APS5_VABI *construct)(void*), void (APS5_VABI *destroy)(void*)) {
    if (!construct) return;
    RequireExecutable(construct, "__cxa_vec_ctor: invalid constructor callback");
    RequireExecutable(destroy, "__cxa_vec_ctor: invalid destructor callback");
    const CheckedArrayWrite writeGuard(array, count, size);
    std::size_t complete = 0;
    try {
        for (; complete < count; ++complete) construct(static_cast<unsigned char*>(array) + complete * size);
    } catch (...) {
        __cxa_vec_cleanup_nid_postfix(array, complete, size, destroy);

        throw;
    }
}
void APS5_VABI __cxa_vec_cctor_nid_postfix(void* destination, void* source, std::size_t count, std::size_t size, void (APS5_VABI *copyConstruct)(void*, void*), void (APS5_VABI *destroy)(void*)) {
    if (!copyConstruct) return;
    RequireExecutable(copyConstruct, "__cxa_vec_cctor: invalid copy callback");
    RequireExecutable(destroy, "__cxa_vec_cctor: invalid destructor callback");
    RequireReadableArrayRange(source, count, size);
    const CheckedArrayWrite writeGuard(destination, count, size);
    std::size_t complete = 0;
    try {
        for (; complete < count; ++complete)
            copyConstruct(static_cast<unsigned char*>(destination) + complete * size, static_cast<unsigned char*>(source) + complete * size);
    } catch (...) {
        __cxa_vec_cleanup_nid_postfix(destination, complete, size, destroy);

        throw;
    }
}
void APS5_VABI __cxa_vec_dtor_nid_postfix(void* array, std::size_t count, std::size_t size, void (APS5_VABI *destroy)(void*)) {
    if (!destroy) return;
    RequireExecutable(destroy, "__cxa_vec_dtor: invalid destructor callback");
    const CheckedArrayWrite writeGuard(array, count, size);
    bool unwinding = LibcException::globals.uncaught != 0;
    try {
        while (count) destroy(static_cast<unsigned char*>(array) + --count * size);
    } catch (...) {
        if (unwinding) LibcException::Terminate();
        __cxa_vec_cleanup_nid_postfix(array, count, size, destroy);

        throw;
    }
}
}

namespace LibcException {
std::size_t ArraySize(std::size_t count, std::size_t size, std::size_t padding) {
    if ((padding && padding < sizeof(std::size_t)) || (size && count > (std::numeric_limits<std::size_t>::max() - padding) / size))
        __cxa_throw_bad_array_new_length_nid_postfix();
    return count * size + padding;
}
template<class TAllocate, class TDeallocate>
void* NewArray(std::size_t count, std::size_t size, std::size_t padding, void (APS5_VABI *construct)(void*), void (APS5_VABI *destroy)(void*), TAllocate allocate, TDeallocate deallocate) {
    RequireExecutable(construct, "__cxa_vec_new: invalid constructor callback");
    RequireExecutable(destroy, "__cxa_vec_new: invalid destructor callback");
    std::size_t total = ArraySize(count, size, padding);
    auto* storage = static_cast<unsigned char*>(allocate(total));
    if (!storage) return nullptr;
    struct StorageGuard {
        unsigned char* ptr;
        std::size_t bytes;
        TDeallocate& release;
        bool active = true;
        ~StorageGuard() { if (active) release(ptr, bytes); }
    } guard{storage, total, deallocate};
    if (padding && !ValidSpan(storage, padding))
        throw std::invalid_argument("__cxa_vec_new: unwritable array cookie");
    auto* array = storage + padding;
    if (padding && !CopyOut(array - sizeof(count), count))
        throw std::invalid_argument("__cxa_vec_new: unwritable array cookie");
    guard.active = false;
    try { __cxa_vec_ctor_nid_postfix(array, count, size, construct, destroy); }
    catch (...) { deallocate(storage, total); throw; }
    return array;
}
template<class TDeallocate>
void DeleteArray(void* array, std::size_t size, std::size_t padding, void (APS5_VABI *destroy)(void*), TDeallocate deallocate) {
    if (!array) return;
    if (padding) {
        if (padding < sizeof(std::size_t)) Terminate();
        const auto arrayAddr = reinterpret_cast<std::uintptr_t>(array);
        if (arrayAddr < padding)
            throw std::invalid_argument("__cxa_vec_delete: invalid array cookie address");
        auto* storage = reinterpret_cast<unsigned char*>(arrayAddr - padding);
        std::size_t count = 0;
        if (!CopyIn(reinterpret_cast<const void*>(arrayAddr - sizeof(count)), count))
            throw std::invalid_argument("__cxa_vec_delete: unreadable array cookie");
        std::size_t total = ArraySize(count, size, padding);
        if (destroy) {
            RequireExecutable(destroy, "__cxa_vec_delete: invalid destructor callback");
            std::optional<CheckedArrayWrite> writeGuard;
            writeGuard.emplace(array, count, size);
            try {
                __cxa_vec_dtor_nid_postfix(array, count, size, destroy);
            } catch (...) {
                writeGuard.reset();
                deallocate(storage, total);
                throw;
            }
            writeGuard.reset();
            deallocate(storage, total);
            return;
        }
        deallocate(storage, total);
        return;
    }
    std::size_t total = ArraySize(0, size, 0);
    deallocate(array, total);
}
}

extern "C" {
void* APS5_VABI __cxa_vec_new_nid_postfix(std::size_t n, std::size_t s, std::size_t p, void (APS5_VABI *ctor)(void*), void (APS5_VABI *dtor)(void*)) {
    return LibcException::NewArray(n, s, p, ctor, dtor, _Znam_nid_postfix, [](void* ptr, std::size_t) { _ZdaPv_nid_postfix(ptr); });
}
void* APS5_VABI __cxa_vec_new2_nid_postfix(std::size_t n, std::size_t s, std::size_t p, void (APS5_VABI *ctor)(void*), void (APS5_VABI *dtor)(void*), void* (APS5_VABI *alloc)(std::size_t), void (APS5_VABI *dealloc)(void*)) {
    if (!alloc || !IsExecutableAddress(reinterpret_cast<const void*>(alloc)))
        throw std::invalid_argument("__cxa_vec_new2: invalid allocator callback");
    RequireExecutable(dealloc, "__cxa_vec_new2: invalid deallocator callback");
    return LibcException::NewArray(n, s, p, ctor, dtor, alloc, [dealloc](void* ptr, std::size_t) { if (dealloc) dealloc(ptr); });
}
void* APS5_VABI __cxa_vec_new3_nid_postfix(std::size_t n, std::size_t s, std::size_t p, void (APS5_VABI *ctor)(void*), void (APS5_VABI *dtor)(void*), void* (APS5_VABI *alloc)(std::size_t), void (APS5_VABI *dealloc)(void*, std::size_t)) {
    if (!alloc || !IsExecutableAddress(reinterpret_cast<const void*>(alloc)))
        throw std::invalid_argument("__cxa_vec_new3: invalid allocator callback");
    RequireExecutable(dealloc, "__cxa_vec_new3: invalid deallocator callback");
    return LibcException::NewArray(n, s, p, ctor, dtor, alloc, [dealloc](void* ptr, std::size_t size) { if (dealloc) dealloc(ptr, size); });
}
void APS5_VABI __cxa_vec_delete_nid_postfix(void* array, std::size_t s, std::size_t p, void (APS5_VABI *dtor)(void*)) {
    LibcException::DeleteArray(array, s, p, dtor, [](void* ptr, std::size_t) { _ZdaPv_nid_postfix(ptr); });
}
void APS5_VABI __cxa_vec_delete2_nid_postfix(void* array, std::size_t s, std::size_t p, void (APS5_VABI *dtor)(void*), void (APS5_VABI *dealloc)(void*)) {
    if (array) RequireExecutable(dealloc, "__cxa_vec_delete2: invalid deallocator callback");
    LibcException::DeleteArray(array, s, p, dtor, [dealloc](void* ptr, std::size_t) { if (dealloc) dealloc(ptr); });
}
void APS5_VABI __cxa_vec_delete3_nid_postfix(void* array, std::size_t s, std::size_t p, void (APS5_VABI *dtor)(void*), void (APS5_VABI *dealloc)(void*, std::size_t)) {
    if (array) RequireExecutable(dealloc, "__cxa_vec_delete3: invalid deallocator callback");
    LibcException::DeleteArray(array, s, p, dtor, [dealloc](void* ptr, std::size_t size) { if (dealloc) dealloc(ptr, size); });
}
}

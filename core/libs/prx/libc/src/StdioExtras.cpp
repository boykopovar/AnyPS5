#include "prx/libc/include/Api.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"

#ifdef _WIN32
#include "prx/libc/include/WindowsFormatting.hpp"
#endif

namespace {

std::atomic<GuestNewHandler> g_newHandler{nullptr};

void* Allocate(std::size_t size) {
    for (;;) {
        GuestNewHandler handler = nullptr;
        try {
            return ApplicationHeapAllocate_nid_no_patch(size == 0 ? 1 : size);
        } catch (const std::bad_alloc&) {
            handler = g_newHandler.load();
            if (handler == nullptr) throw;
        } catch (const std::length_error&) {
            handler = g_newHandler.load();
            if (handler == nullptr) throw std::bad_alloc();
        }
        handler();
    }
}

void* AllocateAligned(std::size_t size, std::size_t alignment) {
    for (;;) {
        GuestNewHandler handler = nullptr;
        try {
            return ApplicationHeapAlign_nid_no_patch(alignment, size == 0 ? 1 : size);
        } catch (const std::bad_alloc&) {
            handler = g_newHandler.load();
            if (handler == nullptr) throw;
        } catch (const std::length_error&) {
            handler = g_newHandler.load();
            if (handler == nullptr) throw std::bad_alloc();
        } catch (const std::invalid_argument&) {
            throw std::bad_alloc();
        }
        handler();
    }
}

std::string AssertionText(const char* text) {
    std::string copied;
    if (CopyGuestString_nid_no_patch(text, 65536, copied) != 0) return "?";
    return copied;
}

}

extern "C" {

#ifdef _WIN32



#endif

[[noreturn]] void APS5_VABI _Assert_nid_no_patch(const char* message, const char* location) {
    std::fprintf(stderr, "[libc] guest assertion failed: %s (%s)\n", AssertionText(message).c_str(), AssertionText(location).c_str());
    std::fflush(stderr);
    std::abort();
}

[[noreturn]] void APS5_VABI _Assert_nid_postfix(const char* message, const char* location) {
    _Assert_nid_no_patch(message, location);
}

extern "C" FileStream* __stderrp_nid_postfix;

[[noreturn]] void APS5_VABI _ZSt14_Atomic_assertPKcS0__nid_postfix(const char* expression, const char* function) {
    fputs_nid_postfix(expression, __stderrp_nid_postfix);
    if (function) {
        fputs_nid_postfix(" in function ", __stderrp_nid_postfix);
        fputs_nid_postfix(function, __stderrp_nid_postfix);
    }
    fputs_nid_postfix("\n", __stderrp_nid_postfix);
    fflush_nid_postfix(__stderrp_nid_postfix);
    std::abort();
}

[[noreturn]] void APS5_VABI __assert_nid_postfix(const char* function, const char* file, int line, const char* expression) {
    if (function == nullptr)
        fprintf_nid_postfix(__stderrp_nid_postfix, "Assertion failed: (%s), file %s, line %d.\n", expression, file, line);
    else
        fprintf_nid_postfix(__stderrp_nid_postfix, "Assertion failed: (%s), function %s, file %s, line %d.\n", expression, function, file, line);
    abort_nid_postfix(0, 0, 0, 0, 0, 0);
}

// Only the "C" locale exists.
const char* APS5_VABI setlocale_nid_no_patch(int, const char* locale) {
    if (locale == nullptr) return "C";
    std::string name;
    if (CopyGuestString_nid_no_patch(locale, 2, name) == 0 && (name.empty() || name == "C")) return "C";
    return nullptr;
}

const char* APS5_VABI setlocale_nid_postfix(int a0, const char* locale) {
    return setlocale_nid_no_patch(a0, locale);
}

GuestNewHandler APS5_VABI _ZSt15set_new_handlerPFvvE_nid_postfix(GuestNewHandler handler) {
    return g_newHandler.exchange(handler);
}

GuestNewHandler APS5_VABI _ZSt15get_new_handlerv_nid_no_patch() {
    return g_newHandler.load();
}

GuestNewHandler APS5_VABI _ZSt15get_new_handlerv_nid_postfix() {
    return _ZSt15get_new_handlerv_nid_no_patch();
}

unsigned char _ZSt7nothrow_nid_postfix = 0;

void* APS5_VABI _Znwm_nid_no_patch(std::size_t size) {
    return Allocate(size);
}

void* APS5_VABI _Znwm_nid_postfix(std::size_t size) {
    return _Znwm_nid_no_patch(size);
}

void* APS5_VABI _Znam_nid_no_patch(std::size_t size) {
    return Allocate(size);
}

void* APS5_VABI _Znam_nid_postfix(std::size_t size) {
    return _Znam_nid_no_patch(size);
}

void* APS5_VABI _ZnwmSt11align_val_t_nid_postfix(std::size_t size, std::size_t alignment) {
    return AllocateAligned(size, alignment);
}

void* APS5_VABI _ZnwmRKSt9nothrow_t_nid_postfix(std::size_t size, const void*) noexcept {
    try {
        return Allocate(size);
    } catch (...) {
        return nullptr;
    }
}

void* APS5_VABI _ZnamRKSt9nothrow_t_nid_postfix(std::size_t size, const void*) noexcept {
    try {
        return Allocate(size);
    } catch (...) {
        return nullptr;
    }
}

void APS5_VABI _ZdlPv_nid_no_patch(void* pointer) {
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void APS5_VABI _ZdlPv_nid_postfix(void* pointer) {
    _ZdlPv_nid_no_patch(pointer);
}

void APS5_VABI _ZdlPvRKSt9nothrow_t_nid_postfix(void* pointer, const void*) noexcept {
    _ZdlPv_nid_postfix(pointer);

}

void APS5_VABI _ZdaPv_nid_no_patch(void* pointer) {
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void APS5_VABI _ZdaPv_nid_postfix(void* pointer) {
    _ZdaPv_nid_no_patch(pointer);
}

void APS5_VABI _ZdlPvm_nid_postfix(void* pointer, std::size_t) {
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void APS5_VABI _ZdaPvm_nid_postfix(void* pointer, std::size_t) {
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void APS5_VABI _ZdlPvSt11align_val_t_nid_no_patch(void* pointer, std::size_t alignment) {
    (void)alignment;
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void APS5_VABI _ZdlPvSt11align_val_t_nid_postfix(void* pointer, std::size_t alignment) {
    _ZdlPvSt11align_val_t_nid_no_patch(pointer, alignment);
}

void APS5_VABI _ZdlPvmSt11align_val_t_nid_postfix(void* pointer, std::size_t, std::size_t alignment) {
    (void)alignment;
    if (pointer != nullptr) ApplicationHeapFree_nid_no_patch(pointer);
}

void* APS5_VABI _ZnwmSt11align_val_tRKSt9nothrow_t_nid_postfix(std::size_t size, std::size_t alignment, const void*) noexcept {
    try {
        return _ZnwmSt11align_val_t_nid_postfix(size, alignment);
    } catch (...) {
        return nullptr;
    }
}

void* APS5_VABI _ZnamSt11align_val_t_nid_postfix(std::size_t size, std::size_t alignment) {
    return _ZnwmSt11align_val_t_nid_postfix(size, alignment);
}

void* AlignedArrayNewNothrow_nid_no_patch(std::size_t size, std::size_t alignment, const void*) noexcept {
    try {
        return _ZnamSt11align_val_t_nid_postfix(size, alignment);
    } catch (...) {
        return nullptr;
    }
}

void* APS5_VABI _ZnamSt11align_val_tRKSt9nothrow_t_nid_postfix(std::size_t size, std::size_t alignment, const void* tag) noexcept {
    return AlignedArrayNewNothrow_nid_no_patch(size, alignment, tag);
}

void APS5_VABI _ZdaPvRKSt9nothrow_t_nid_postfix(void* pointer, const void*) noexcept {
    _ZdaPv_nid_postfix(pointer);
}

void APS5_VABI _ZdlPvSt11align_val_tRKSt9nothrow_t_nid_postfix(void* pointer, std::size_t alignment, const void*) noexcept {
    _ZdlPvSt11align_val_t_nid_postfix(pointer, alignment);
}

void AlignedArrayDelete_nid_no_patch(void* pointer, std::size_t alignment) {
    _ZdlPvSt11align_val_t_nid_postfix(pointer, alignment);
}

void APS5_VABI _ZdaPvSt11align_val_t_nid_postfix(void* pointer, std::size_t alignment) {
    AlignedArrayDelete_nid_no_patch(pointer, alignment);
}

void APS5_VABI _ZdaPvmSt11align_val_t_nid_postfix(void* pointer, std::size_t, std::size_t alignment) {
    _ZdaPvSt11align_val_t_nid_postfix(pointer, alignment);
}

void APS5_VABI _ZdaPvSt11align_val_tRKSt9nothrow_t_nid_postfix(void* pointer, std::size_t alignment, const void*) noexcept {
    _ZdaPvSt11align_val_t_nid_postfix(pointer, alignment);
}

}

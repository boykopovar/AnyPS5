#include "prx/libc/include/HostAddressWait.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace HostAddressWait {

namespace {

struct Functions {
    BOOL(WINAPI* wait)(volatile VOID*, PVOID, SIZE_T, DWORD) = nullptr;
    VOID(WINAPI* wakeOne)(PVOID) = nullptr;
    VOID(WINAPI* wakeAll)(PVOID) = nullptr;
};

const Functions& Resolved() noexcept {
    static const Functions functions = [] {
        Functions found;
        HMODULE module = GetModuleHandleW(L"api-ms-win-core-synch-l1-2-0.dll");
        if (module == nullptr) module = LoadLibraryW(L"api-ms-win-core-synch-l1-2-0.dll");
        if (module == nullptr) return found;
        found.wait = reinterpret_cast<decltype(found.wait)>(reinterpret_cast<void*>(GetProcAddress(module, "WaitOnAddress")));
        found.wakeOne = reinterpret_cast<decltype(found.wakeOne)>(reinterpret_cast<void*>(GetProcAddress(module, "WakeByAddressSingle")));
        found.wakeAll = reinterpret_cast<decltype(found.wakeAll)>(reinterpret_cast<void*>(GetProcAddress(module, "WakeByAddressAll")));
        if (found.wait == nullptr || found.wakeOne == nullptr || found.wakeAll == nullptr) found = {};
        return found;
    }();
    return functions;
}

}

bool HostAddressWaitAvailable_nid_no_patch() noexcept {
    return Resolved().wait != nullptr;
}

bool HostAddressWait_nid_no_patch(const volatile std::uint32_t* word, std::uint32_t value) noexcept {
    return Resolved().wait(const_cast<volatile std::uint32_t*>(word), &value, sizeof(value), INFINITE) != FALSE;
}

void HostAddressWakeOne_nid_no_patch(volatile std::uint32_t* word) noexcept {
    Resolved().wakeOne(const_cast<std::uint32_t*>(word));
}

void HostAddressWakeAll_nid_no_patch(volatile std::uint32_t* word) noexcept {
    Resolved().wakeAll(const_cast<std::uint32_t*>(word));
}

}

#endif

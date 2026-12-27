#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREADLOCAL_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREADLOCAL_HPP

#include <atomic>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

class HostThreadLocalUnloadGuard {
public:
    explicit HostThreadLocalUnloadGuard(std::atomic<DWORD>& target) : slot(target), shutdownInProgress(ShutdownQuery()) {}
    HostThreadLocalUnloadGuard(const HostThreadLocalUnloadGuard&) = delete;
    HostThreadLocalUnloadGuard& operator=(const HostThreadLocalUnloadGuard&) = delete;
    ~HostThreadLocalUnloadGuard() {
        if (shutdownInProgress != nullptr && !shutdownInProgress()) FlsFree(slot.exchange(FLS_OUT_OF_INDEXES, std::memory_order_acq_rel));
    }

private:
    using Query = BOOLEAN(NTAPI*)();

    static Query ShutdownQuery() {
        if (reinterpret_cast<HMODULE>(&__ImageBase) == GetModuleHandleW(nullptr)) return nullptr;
        return reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDllShutdownInProgress")));
    }

    std::atomic<DWORD>& slot;
    const Query shutdownInProgress;
};
#endif

template<typename TValue, typename TTag>
TValue& HostThreadLocal() {
#ifdef _WIN32
    static std::atomic<DWORD> slot{FLS_OUT_OF_INDEXES};
    DWORD current = slot.load(std::memory_order_acquire);
    if (current == FLS_OUT_OF_INDEXES) [[unlikely]] {
        const DWORD allocated = FlsAlloc(+[](void* value) { delete static_cast<TValue*>(value); });
        if (allocated == FLS_OUT_OF_INDEXES) throw std::runtime_error("host thread-local slot allocation failed");
        if (slot.compare_exchange_strong(current, allocated, std::memory_order_acq_rel, std::memory_order_acquire)) current = allocated;
        else FlsFree(allocated);
        static const HostThreadLocalUnloadGuard guard(slot);
    }
    auto* value = static_cast<TValue*>(FlsGetValue(current));
    if (value == nullptr) {
        auto created = std::make_unique<TValue>();
        if (!FlsSetValue(current, created.get())) throw std::runtime_error("host thread-local value registration failed");
        value = created.release();
    }
    return *value;
#else
    static thread_local TValue value;
    return value;
#endif
}

#endif

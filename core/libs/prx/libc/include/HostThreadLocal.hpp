#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREADLOCAL_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREADLOCAL_HPP

#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

#ifdef _WIN32
template<typename TValue, typename TTag>
DWORD HostThreadLocalSlot() {
    static const DWORD slot = FlsAlloc(+[](void* value) { delete static_cast<TValue*>(value); });
    return slot;
}
#else
template<typename TValue, typename TTag>
TValue*& HostThreadLocalPresent() noexcept {
    thread_local TValue* present = nullptr;
    return present;
}
#endif

template<typename TValue, typename TTag>
TValue& HostThreadLocal() {
#ifdef _WIN32
    const DWORD slot = HostThreadLocalSlot<TValue, TTag>();
    if (slot == FLS_OUT_OF_INDEXES) throw std::runtime_error("host thread-local slot allocation failed");
    auto* value = static_cast<TValue*>(FlsGetValue(slot));
    if (value == nullptr) {
        auto created = std::make_unique<TValue>();
        if (!FlsSetValue(slot, created.get())) throw std::runtime_error("host thread-local value registration failed");
        value = created.release();
    }
    return *value;
#else
    struct Holder {
        TValue value;
        Holder() { HostThreadLocalPresent<TValue, TTag>() = &value; }
        ~Holder() { HostThreadLocalPresent<TValue, TTag>() = nullptr; }
    };
    static thread_local Holder holder;
    return holder.value;
#endif
}

template<typename TValue, typename TTag>
TValue* HostThreadLocalIfPresent() noexcept {
#ifdef _WIN32
    const DWORD slot = HostThreadLocalSlot<TValue, TTag>();
    return slot == FLS_OUT_OF_INDEXES ? nullptr : static_cast<TValue*>(FlsGetValue(slot));
#else
    return HostThreadLocalPresent<TValue, TTag>();
#endif
}

#endif

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace {

constexpr std::uint64_t OnceIdle = 0;
constexpr std::uint64_t OnceRunning = 1;
constexpr std::uint64_t OnceDone = 2;
constexpr std::uint64_t InitFailed = 4;
constexpr std::uint64_t WaitForever = 0xffffffff;

int Report(int* pending, int value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(pending, &value, sizeof(value))) GuestFault_nid_no_patch(function);
    return 1;
}

}

extern "C" {

int APS5_VABI __std_init_once_begin_initialize_clr_nid_postfix(void** once, std::uint64_t flags, int* pending, void** context) {
    static_cast<void>(flags);
    static_cast<void>(context);
    std::atomic_ref<std::uint64_t> state(*reinterpret_cast<std::uint64_t*>(once));
    for (;;) {
        std::uint64_t current = state.load(std::memory_order_acquire);
        if (current == OnceIdle && state.compare_exchange_strong(current, OnceRunning, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return Report(pending, 1, __func__);
        }
        if (current == OnceDone) return Report(pending, 0, __func__);
        __std_atomic_wait_direct_64_nid_postfix(once, OnceRunning, WaitForever);
    }
}

int APS5_VABI __std_init_once_complete_clr_nid_postfix(void** once, std::uint64_t flags, void* context) {
    static_cast<void>(context);
    std::atomic_ref<std::uint64_t>(*reinterpret_cast<std::uint64_t*>(once)).store(flags == InitFailed ? OnceIdle : OnceDone, std::memory_order_release);
    __std_atomic_notify_all_direct_nid_postfix(once);
    return 1;
}

[[noreturn]] void APS5_VABI __std_init_once_link_alternate_names_and_abort_nid_postfix() {
    std::abort();
}

}

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/LibcxxThreadForwards.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <system_error>

static void Require(bool value) { if (!value) std::abort(); }

static int zeroKeyCalls = 0;
static int retryKeyCalls = 0;

static int APS5_VABI CreateZeroKey(PthreadKey* key, pthread_key_destructor_func_t) {
    ++zeroKeyCalls;
    *key = 0;
    return 0;
}

static int APS5_VABI CreateKeyAfterEagain(PthreadKey* key, pthread_key_destructor_func_t) {
    ++retryKeyCalls;
    if (retryKeyCalls == 1) return EAGAIN;
    *key = 0;
    return 0;
}

static void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

int main() {
    {
        volatile std::uint16_t value = 3;
        std::uint16_t expected = 3;
        Require(__atomic_compare_exchange_2_nid_postfix(&value, &expected, 4, 0, 0) != 0);
        Require(value == 4);
    }
    {
        volatile std::uint16_t value = 4;
        std::uint16_t expected = 3;
        Require(__atomic_compare_exchange_2_nid_postfix(&value, &expected, 5, 0, 0) == 0);
        Require(value == 4);
        Require(expected == 4);
    }
    {
        zeroKeyCalls = 0;
        LibcxxThreadForwards_nid_no_patch forwards{CreateZeroKey};
        RegisterLibcxxThreadForwards_nid_no_patch(&forwards);
        std::memset(&forwards, 0, sizeof(forwards));
        PthreadKey* const first = _ZNSt3__119__thread_local_dataEv_nid_postfix();
        PthreadKey* const second = _ZNSt3__119__thread_local_dataEv_nid_postfix();
        Require(first != nullptr);
        Require(second == first);
        Require(*first == 0);
        Require(zeroKeyCalls == 1);
    }
    {
        const LibcxxThreadForwards_nid_no_patch emptyForwards{nullptr};
        RegisterLibcxxThreadForwards_nid_no_patch(&emptyForwards);
        bool threw = false;
        try {
            (void)_ZNSt3__119__thread_local_dataEv_nid_postfix();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
    }
    {
        retryKeyCalls = 0;
        const LibcxxThreadForwards_nid_no_patch retryForwards{CreateKeyAfterEagain};
        RegisterLibcxxThreadForwards_nid_no_patch(&retryForwards);
        bool threw = false;
        try {
            (void)_ZNSt3__119__thread_local_dataEv_nid_postfix();
        } catch (const std::system_error& error) {
            threw = error.code().value() == EAGAIN;
        }
        Require(threw);
        PthreadKey* const key = _ZNSt3__119__thread_local_dataEv_nid_postfix();
        PthreadKey* const cached = _ZNSt3__119__thread_local_dataEv_nid_postfix();
        Require(key != nullptr);
        Require(cached == key);
        Require(*key == 0);
        Require(retryKeyCalls == 2);
    }
    {
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);

        void* storage = nullptr;
        errno = 37;
        _ZNSt3__115__thread_structC1Ev_nid_postfix(&storage);
        Require(errno == 37);
        Require(storage != nullptr);

        errno = 37;
        _ZNSt3__115__thread_structD1Ev_nid_postfix(&storage);
        Require(errno == 37);
        Require(storage == nullptr);

        void* const invalidAddress = reinterpret_cast<void*>(0x10);
        bool constructThrew = false;
        errno = 37;
        try {
            _ZNSt3__115__thread_structC1Ev_nid_postfix(invalidAddress);
        } catch (const std::invalid_argument&) {
            constructThrew = true;
        }
        Require(constructThrew);
        Require(errno == 37);

        bool destructThrew = false;
        errno = 37;
        try {
            _ZNSt3__115__thread_structD1Ev_nid_postfix(invalidAddress);
        } catch (const std::invalid_argument&) {
            destructThrew = true;
        }
        Require(destructThrew);
        Require(errno == 37);

        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        RegisterLibcxxThreadForwards_nid_no_patch(nullptr);
    }
    return 0;
}

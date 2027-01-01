#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <cstdlib>
#include <stdexcept>
#include <thread>

static void Require(bool value) { if (!value) std::abort(); }

template<typename TException, typename TCall>
static void RequireThrows(TCall call) {
    try {
        call();
    } catch (const TException&) {
        return;
    }
    std::abort();
}

constexpr int success = 0;
constexpr int busy = 3;
constexpr int plain = 0x01;
constexpr int recursive = 0x100;

int main() {
    void* mutex = nullptr;
    Require(_Mtx_init_with_name_nid_postfix(&mutex, plain, "GameMutex") == success);
    Require(mutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&mutex) == success);
    Require(_Mtx_lock_nid_postfix(&mutex) == busy);
    Require(_Mtx_trylock_nid_postfix(&mutex) == busy);
    void* const locked = mutex;
    _Mtx_destroy_nid_postfix(&mutex);
    Require(mutex == locked);
    Require(_Mtx_unlock_nid_postfix(&mutex) == success);
    _Mtx_destroy_nid_postfix(&mutex);
    Require(_Mtx_trylock_nid_postfix(&mutex) == 4);

    _Mtx_destroy_nid_postfix(&mutex);
    Require(_Mtx_trylock_nid_postfix(&mutex) == 4);

    void* unnamed = nullptr;
    Require(_Mtx_init_with_name_nid_postfix(&unnamed, plain, nullptr) == success);
    Require(unnamed != nullptr);
    Require(_Mtx_trylock_nid_postfix(&unnamed) == success);
    Require(_Mtx_unlock_nid_postfix(&unnamed) == success);
    _Mtx_destroy_nid_postfix(&unnamed);
    Require(_Mtx_trylock_nid_postfix(&unnamed) == 4);

    void* overridden = nullptr;
    Require(_Mtx_init_with_default_name_override_nid_postfix(&overridden, plain, "OverrideMutex") == success);
    Require(overridden != nullptr);
    _Mtx_destroy_nid_postfix(&overridden);
    Require(_Mtx_trylock_nid_postfix(&overridden) == 4);

    void* recMutex = nullptr;
    Require(_Mtx_init_with_name_nid_postfix(&recMutex, plain | recursive, "RecursiveMutex") == success);
    Require(recMutex != nullptr);
    Require(_Mtx_lock_nid_postfix(&recMutex) == success);
    Require(_Mtx_lock_nid_postfix(&recMutex) == success);
    Require(_Mtx_trylock_nid_postfix(&recMutex) == success);

    std::atomic<int> contenderFirstTry{-1};
    std::thread contender([&] {
        contenderFirstTry = _Mtx_trylock_nid_postfix(&recMutex);
        Require(_Mtx_lock_nid_postfix(&recMutex) == success);
        Require(_Mtx_unlock_nid_postfix(&recMutex) == success);
    });
    while (contenderFirstTry == -1) std::this_thread::yield();
    Require(contenderFirstTry == busy);

    Require(_Mtx_unlock_nid_postfix(&recMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&recMutex) == success);
    Require(_Mtx_unlock_nid_postfix(&recMutex) == success);
    contender.join();
    _Mtx_destroy_nid_postfix(&recMutex);
    Require(_Mtx_trylock_nid_postfix(&recMutex) == 4);

    RequireThrows<GuestFaultError>([] {
        _Mtx_init_with_name_nid_postfix(nullptr, plain, "NullHandle");
    });
    RequireThrows<std::runtime_error>([] {
        _Mtx_destroy_nid_postfix(nullptr);
    });
    return 0;
}

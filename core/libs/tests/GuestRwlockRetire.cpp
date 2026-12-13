#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <cstdlib>
#include <thread>

static void Require(bool result) {
    if (!result) std::abort();
}

struct TsdDestructorState {
    PthreadKey noDtor = -1;
    PthreadKey withDtor = -1;
    PthreadKey deletedKey = -1;
    int noDtorValue = 1;
    int withDtorValue1 = 2;
    int withDtorValue2 = 3;
    int deletedValue = 4;
    int dtorCalls = 0;
};

static TsdDestructorState g_tsdState;

static void APS5_VABI TsdKeyDestructor(void* value) {
    ++g_tsdState.dtorCalls;
    Require(scePthreadGetspecific(g_tsdState.noDtor) == &g_tsdState.noDtorValue);
    Require(scePthreadGetspecific(g_tsdState.deletedKey) == nullptr);
    if (g_tsdState.dtorCalls == 1) {
        Require(value == &g_tsdState.withDtorValue1);
        Require(scePthreadSetspecific(g_tsdState.withDtor, &g_tsdState.withDtorValue2) == 0);
        return;
    }
    Require(g_tsdState.dtorCalls == 2);
    Require(value == &g_tsdState.withDtorValue2);
}

static void* APS5_VABI TsdWorker(void*) {
    Require(scePthreadSetspecific(g_tsdState.noDtor, &g_tsdState.noDtorValue) == 0);
    Require(scePthreadSetspecific(g_tsdState.deletedKey, &g_tsdState.deletedValue) == 0);
    Require(scePthreadSetspecific(g_tsdState.withDtor, &g_tsdState.withDtorValue1) == 0);
    Require(scePthreadKeyDelete(g_tsdState.deletedKey) == 0);
    Require(scePthreadGetspecific(g_tsdState.deletedKey) == nullptr);
    return nullptr;
}

static void CheckDestructorlessTsdPreserved() {
    g_tsdState = {};
    Require(scePthreadKeyCreate(&g_tsdState.noDtor, nullptr) == 0);
    Require(scePthreadKeyCreate(&g_tsdState.deletedKey, nullptr) == 0);
    Require(scePthreadKeyCreate(&g_tsdState.withDtor, reinterpret_cast<pthread_key_destructor_func_t>(&TsdKeyDestructor)) == 0);
    Require(g_tsdState.noDtor < g_tsdState.withDtor);
    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, nullptr, TsdWorker, nullptr, "tsd_preserves_nodtor") == 0);
    Require(scePthreadJoin(worker, nullptr) == 0);
    Require(g_tsdState.dtorCalls == 2);
    Require(scePthreadGetspecific(g_tsdState.noDtor) == nullptr);
    Require(scePthreadGetspecific(g_tsdState.deletedKey) == nullptr);
    Require(scePthreadKeyDelete(g_tsdState.noDtor) == 0);
    Require(scePthreadKeyDelete(g_tsdState.withDtor) == 0);
}

static void CheckHandoff(bool write) {
    constexpr int rounds = 2000;
    std::atomic<int> phase{0};
    std::atomic<PthreadRwlock> published{nullptr};
    std::thread successor([&] {
        for (int round = 0; round < rounds; ++round) {
            phase.wait(0);
            auto slot = published.load(std::memory_order_acquire);
            phase.store(2);
            phase.notify_one();
            for (;;) {
                const int result = scePthreadRwlockTrywrlock(&slot);
                if (result == 0) break;
                Require(result == static_cast<int>(0x80020010u));
                std::this_thread::yield();
            }
            Require(scePthreadRwlockUnlock(&slot) == 0);
            Require(scePthreadRwlockDestroy(&slot) == 0);
            phase.store(3);
            phase.notify_one();
            phase.wait(3);
        }
    });
    for (int round = 0; round < rounds; ++round) {
        PthreadRwlock slot = nullptr;
        Require(scePthreadRwlockInit(&slot, nullptr, "retire") == 0);
        Require((write ? scePthreadRwlockWrlock(&slot) : scePthreadRwlockRdlock(&slot)) == 0);
        published.store(slot, std::memory_order_release);
        phase.store(1);
        phase.notify_one();
        phase.wait(1);
        Require(scePthreadRwlockUnlock(&slot) == 0);
        while (phase.load() != 3) phase.wait(2);
        phase.store(0);
        phase.notify_one();
    }
    successor.join();
}

int main() {
    CheckHandoff(false);
    CheckHandoff(true);
    CheckDestructorlessTsdPreserved();
}

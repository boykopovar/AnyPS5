#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <typename Fn>
bool ExpectRuntimeError(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

std::atomic<int> g_threadDtorCalls{0};
std::atomic<int> g_keyDtorCalls{0};
std::atomic<int> g_seq{0};
std::atomic<int> g_threadDtorSeq{0};
std::atomic<int> g_keyDtorSeq{0};
std::atomic<bool> g_sawKeyValueInThreadDtor{false};
std::atomic<Pthread> g_lastDtorThread{nullptr};
std::atomic<void*> g_keyDtorValue{nullptr};
PthreadKey g_dtorOrderKey = 0;

void APS5_VABI OnThreadDtor() {
    g_threadDtorCalls.fetch_add(1, std::memory_order_relaxed);
    g_lastDtorThread.store(scePthreadSelf(), std::memory_order_relaxed);
    if (g_dtorOrderKey != 0 && scePthreadGetspecific(g_dtorOrderKey) != nullptr) {
        g_sawKeyValueInThreadDtor.store(true, std::memory_order_relaxed);
        g_threadDtorSeq.store(g_seq.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }
}

void APS5_VABI AlternateThreadDtor() {
}

void APS5_VABI OnKeyDtor(void* value) {
    g_keyDtorCalls.fetch_add(1, std::memory_order_relaxed);
    g_keyDtorValue.store(value, std::memory_order_relaxed);
    g_keyDtorSeq.store(g_seq.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}

void* APS5_VABI ReturnWorker(void* arg) {
    Require(scePthreadSetspecific(g_dtorOrderKey, arg) == 0);
    return reinterpret_cast<void*>(0x5678);
}

void* APS5_VABI ExplicitExitWorker(void* arg) {
    Require(scePthreadSetspecific(g_dtorOrderKey, arg) == 0);
    pthread_exit_nid_postfix(reinterpret_cast<void*>(0x1234));
    return nullptr;
}

void TestSetThreadDtors() {
    Require(ExpectRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(nullptr); }));
    Require(ExpectRuntimeError([] { sceKernelSetThreadDtors(nullptr); }));

    _sceKernelSetThreadDtors_nid_postfix(&OnThreadDtor);

    Require(ExpectRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(nullptr); }));
    Require(ExpectRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(&OnThreadDtor); }));
    Require(ExpectRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(&AlternateThreadDtor); }));
    Require(ExpectRuntimeError([] { sceKernelSetThreadDtors(&AlternateThreadDtor); }));

    Require(scePthreadKeyCreate(&g_dtorOrderKey, reinterpret_cast<pthread_key_destructor_func_t>(&OnKeyDtor)) == 0);

    int keyValue1 = 11;
    Pthread thread1 = nullptr;
    Require(scePthreadCreate(&thread1, nullptr, &ReturnWorker, &keyValue1, "ThreadDtorReturn") == 0);
    void* ret1 = nullptr;
    Require(scePthreadJoin(thread1, &ret1) == 0);
    Require(ret1 == reinterpret_cast<void*>(0x5678));
    Require(g_threadDtorCalls.load(std::memory_order_relaxed) == 1);
    Require(g_lastDtorThread.load(std::memory_order_relaxed) == thread1);
    Require(g_sawKeyValueInThreadDtor.load(std::memory_order_relaxed));
    Require(g_keyDtorCalls.load(std::memory_order_relaxed) == 1);
    Require(g_keyDtorValue.load(std::memory_order_relaxed) == &keyValue1);
    Require(g_threadDtorSeq.load(std::memory_order_relaxed) == 1);
    Require(g_keyDtorSeq.load(std::memory_order_relaxed) == 2);

    g_sawKeyValueInThreadDtor.store(false, std::memory_order_relaxed);
    int keyValue2 = 22;
    Pthread thread2 = nullptr;
    Require(scePthreadCreate(&thread2, nullptr, &ExplicitExitWorker, &keyValue2, "ThreadDtorExit") == 0);
    void* ret2 = nullptr;
    Require(scePthreadJoin(thread2, &ret2) == 0);
    Require(ret2 == reinterpret_cast<void*>(0x1234));
    Require(g_threadDtorCalls.load(std::memory_order_relaxed) == 2);
    Require(g_lastDtorThread.load(std::memory_order_relaxed) == thread2);
    Require(g_sawKeyValueInThreadDtor.load(std::memory_order_relaxed));
    Require(g_keyDtorCalls.load(std::memory_order_relaxed) == 2);
    Require(g_keyDtorValue.load(std::memory_order_relaxed) == &keyValue2);
    Require(g_threadDtorSeq.load(std::memory_order_relaxed) == 3);
    Require(g_keyDtorSeq.load(std::memory_order_relaxed) == 4);

    Require(scePthreadKeyDelete(g_dtorOrderKey) == 0);
    g_dtorOrderKey = 0;
}

}

int main() {
    int stackValue = 1;
    std::vector<std::uint8_t> heap(16);
    Require(sceKernelRtldThreadAtexitIncrement(nullptr) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(&stackValue) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(heap.data()) == -1);
    Require(_sceKernelRtldThreadAtexitIncrement_nid_postfix(nullptr) == -1);
    Require(_sceKernelRtldThreadAtexitIncrement_nid_postfix(&stackValue) == -1);

    Require(sceKernelRtldThreadAtexitDecrement(nullptr) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(&stackValue) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(heap.data()) == 0);
    Require(_sceKernelRtldThreadAtexitDecrement_nid_postfix(nullptr) == 0);

    const void* moduleAddress = reinterpret_cast<const void*>(&sceKernelRtldThreadAtexitIncrement);
    Require(sceKernelRtldThreadAtexitIncrement(moduleAddress) == 0);
    Require(_sceKernelRtldThreadAtexitDecrement_nid_postfix(moduleAddress) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(moduleAddress) == 0);

    TestSetThreadDtors();
    return 0;
}

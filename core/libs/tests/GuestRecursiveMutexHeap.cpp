#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"

#include <cstdio>
#include <cstdlib>
#include <windows.h>

namespace {

constexpr int Warmup = 200;
constexpr int Cycles = 2000;
constexpr long Allowed = Cycles / 10;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

long HeapBlocks() {
    const HANDLE heap = GetProcessHeap();
    Require(HeapLock(heap), "HeapLock failed");
    long blocks = 0;
    PROCESS_HEAP_ENTRY entry{};
    while (HeapWalk(heap, &entry)) blocks += (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0;
    HeapUnlock(heap);
    return blocks;
}

template <typename TCycle>
void RequireNoGrowth(const char* name, TCycle cycle) {
    for (int i = 0; i < Warmup; ++i) cycle();
    const long before = HeapBlocks();
    for (int i = 0; i < Cycles; ++i) cycle();
    const long grown = HeapBlocks() - before;
    std::printf("%s: %ld heap blocks more after %d cycles\n", name, grown, Cycles);
    std::fflush(stdout);
    Require(grown < Allowed, "the heap grew with every cycle");
}

void UseMutex(int type, bool lock) {
    PthreadMutexattr attr = nullptr;
    PthreadMutex mutex = nullptr;
    Require(scePthreadMutexattrInit(&attr) == 0, "scePthreadMutexattrInit failed");
    Require(scePthreadMutexattrSettype(&attr, type) == 0, "scePthreadMutexattrSettype failed");
    Require(scePthreadMutexInit(&mutex, &attr, "heap") == 0, "scePthreadMutexInit failed");
    Require(scePthreadMutexattrDestroy(&attr) == 0, "scePthreadMutexattrDestroy failed");
    if (lock) {
        Require(scePthreadMutexLock(&mutex) == 0 && scePthreadMutexLock(&mutex) == (type == 2 ? 0 : static_cast<int>(0x8002000b)), "scePthreadMutexLock failed");
        Require(scePthreadMutexUnlock(&mutex) == 0, "scePthreadMutexUnlock failed");
        if (type == 2) Require(scePthreadMutexUnlock(&mutex) == 0, "the second scePthreadMutexUnlock failed");
    }
    Require(scePthreadMutexDestroy(&mutex) == 0, "scePthreadMutexDestroy failed");
}

}

int main(int argc, char** argv) {
    Require(argc == 2, "expected the path of a file to open");
    RequireNoGrowth("error-checking mutex", [] { UseMutex(1, true); });
    RequireNoGrowth("recursive mutex never locked", [] { UseMutex(2, false); });
    RequireNoGrowth("recursive mutex", [] { UseMutex(2, true); });
    RequireNoGrowth("fopen and fclose", [argv] {
        auto* const file = fopen_nid_postfix(argv[1], "rb");
        Require(file != nullptr, "fopen failed");
        Require(fclose_nid_postfix(file) == 0, "fclose failed");
    });
    return 0;
}

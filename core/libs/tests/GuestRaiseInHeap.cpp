#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <windows.h>

static constexpr int SigUsr1 = 30;
static constexpr int Raisers = 2000;
static constexpr auto Budget = std::chrono::seconds(10);
static constexpr auto StuckAfter = std::chrono::seconds(10);
static constexpr std::size_t LargeBytes = 0x8000;

static std::atomic<bool> started{false};
static std::atomic<bool> stop{false};

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI Handler(int, void*) {}

static void* APS5_VABI InHeap(void*) {
    const HANDLE heap = GetProcessHeap();
    started.store(true);
    while (!stop.load()) {
        void* const block = HeapAlloc(heap, 0, LargeBytes);
        Require(block != nullptr);
        Require(HeapFree(heap, 0, block) != 0);
    }
    return nullptr;
}

int main() {
    std::atomic<bool> done{false};
    std::atomic<int> raised{0};
    std::thread watchdog([&] {
        int seen = 0;
        auto progress = std::chrono::steady_clock::now();
        while (!done.load()) {
            const auto now = std::chrono::steady_clock::now();
            if (raised.load() != seen) {
                seen = raised.load();
                progress = now;
            }
            if (now - progress >= StuckAfter) {
                char text[64];
                const int length = std::snprintf(text, sizeof(text), "stuck after %d raises\n", raised.load());
                DWORD written = 0;
                WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(length), &written, nullptr);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            Sleep(10);
        }
    });
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0);
    Pthread target = nullptr;
    Require(scePthreadCreate(&target, nullptr, InHeap, nullptr, "in heap") == 0);
    while (!started.load()) std::this_thread::yield();
    const auto start = std::chrono::steady_clock::now();
    for (int raiser = 0; raiser < Raisers && std::chrono::steady_clock::now() - start < Budget; ++raiser) {
        std::thread([&] { Require(sceKernelRaiseException(target, SigUsr1) == 0); }).join();
        raised.fetch_add(1);
    }
    stop.store(true);
    Require(scePthreadJoin(target, nullptr) == 0);
    done.store(true);
    watchdog.join();
    std::printf("%d raises, each from a new thread, at a thread inside the heap\n", raised.load());
}

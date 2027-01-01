#include "prx/libSceFiber/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

constexpr int Rounds = 2000000;
constexpr int Looks = 16;
constexpr int Stop = -1;
constexpr std::chrono::seconds Longest{5};
constexpr std::size_t StackSize = 64 * 1024;

struct alignas(8) FiberStorage {
    unsigned char bytes[0x100];
};

alignas(16) unsigned char g_migratingStack[StackSize];
alignas(16) unsigned char g_partnerStack[StackSize];
FiberStorage g_migratingStorage;
FiberStorage g_partnerStorage;
auto* const g_migrating = reinterpret_cast<FiberObject*>(&g_migratingStorage);
auto* const g_partner = reinterpret_cast<FiberObject*>(&g_partnerStorage);

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "fiber errno requirement failed: %s\n", what);
    std::_Exit(1);
}

void APS5_VABI Migrate(std::uint64_t, std::uint64_t) {
    for (;;) {
        std::uint64_t received = 0;
        Require(sceFiberSwitch(g_partner, 1, &received) == 0, "the migrating fiber switches to its partner");
        Require(received == 2, "the migrating fiber receives the argument of the second thread");
        Require(sceFiberReturnToThread(3, &received) == 0, "the migrating fiber returns to the second thread");
    }
}

void APS5_VABI ReturnAtOnce(std::uint64_t, std::uint64_t) {
    for (;;) {
        std::uint64_t received = 0;
        Require(sceFiberReturnToThread(4, &received) == 0, "the partner fiber returns to the first thread");
    }
}

}

int main() {
    Require(_sceFiberInitializeImpl_nid_postfix(g_migrating, "migrating", Migrate, 0, g_migratingStack, StackSize, nullptr, 0) == 0, "the migrating fiber initializes");
    Require(_sceFiberInitializeImpl_nid_postfix(g_partner, "partner", ReturnAtOnce, 0, g_partnerStack, StackSize, nullptr, 0) == 0, "the partner fiber initializes");

    std::atomic<int> suspended{0};
    std::atomic<int> resumed{0};
    std::thread second([&] {
        for (int round = 1;; ++round) {
            int seen = 0;
            while ((seen = suspended.load(std::memory_order_acquire)) != round) {
                if (seen == Stop) return;
                std::this_thread::yield();
            }
            std::uint64_t returned = 0;
            Require(sceFiberRun_nid_postfix(g_migrating, 2, &returned) == 0 && returned == 3, "the second thread resumes the migrating fiber");
            resumed.store(round, std::memory_order_release);
        }
    });

    volatile int* const slot = &errno;
    const auto deadline = std::chrono::steady_clock::now() + Longest;
    int value = 0;
    int overwritten = 0;
    int round = 0;
    while (overwritten == 0 && round < Rounds && std::chrono::steady_clock::now() < deadline) {
        ++round;
        std::uint64_t returned = 0;
        Require(sceFiberRun_nid_postfix(g_migrating, 0, &returned) == 0 && returned == 4, "the first thread suspends the migrating fiber");
        suspended.store(round, std::memory_order_release);
        while (resumed.load(std::memory_order_acquire) != round) {
            *slot = ++value;
            for (int look = 0; look < Looks; ++look) {
                if (*slot == value) continue;
                ++overwritten;
                break;
            }
        }
    }
    suspended.store(Stop, std::memory_order_release);
    second.join();
    std::printf("the errno of the thread that suspended the fiber %s in %d rounds\n", overwritten == 0 ? "stayed its own" : "was overwritten", round);
    return overwritten == 0 ? 0 : 1;
}

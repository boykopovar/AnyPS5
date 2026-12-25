#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceNet/src/ResolverTestHooks.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>
#include <vector>
#include <windows.h>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 5;
static constexpr int SkipReturnCode = 77;
static constexpr auto DeliveryLimit = std::chrono::seconds(2);
static constexpr auto EnterTime = std::chrono::milliseconds(200);
static constexpr std::array<std::uint8_t, 4> Resolved{10, 1, 2, 3};

static std::atomic<int> deliveries{0};
static std::atomic<bool> entered{false};
static std::atomic<bool> returned{false};
static HANDLE answer = nullptr;
static std::atomic<int> result{0};
static std::array<std::uint8_t, 4> address{};
static int blocked = -1;

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

static void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

static bool SlowLookup(const char*, int, std::vector<std::array<std::uint8_t, 16>>& addresses) {
    Require(WaitForSingleObject(answer, INFINITE) == WAIT_OBJECT_0, "waiting for the answer failed");
    std::array<std::uint8_t, 16> found{};
    std::copy(Resolved.begin(), Resolved.end(), found.begin());
    addresses.push_back(found);
    return true;
}

static void* APS5_VABI Lookup(void*) {
    entered.store(true);
    result.store(sceNetResolverStartNtoa(blocked, "raise.test", address.data(), 0, 0, 0));
    returned.store(true);
    return nullptr;
}

static void* APS5_VABI Connect(void*) {
    const std::array<std::uint8_t, 16> unanswered{16, 2, 0, 80, 192, 0, 2, 1};
    entered.store(true);
    result.store(sceNetConnect(blocked, unanswered.data(), unanswered.size()));
    returned.store(true);
    return nullptr;
}

static Pthread Enter(void* (APS5_VABI* entry)(void*)) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, entry, nullptr, "blocked in a network call") == 0, "scePthreadCreate failed");
    while (!entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(EnterTime);
    return thread;
}

static bool RaiseWhileBlocked(Pthread thread) {
    for (int raise = 1; raise <= Raises; ++raise) {
        const int raised = sceKernelRaiseException(thread, SigUsr1);
        const auto deadline = std::chrono::steady_clock::now() + DeliveryLimit;
        while (deliveries.load() < raise && !returned.load()) {
            Require(raised == 0, "sceKernelRaiseException failed");
            Require(std::chrono::steady_clock::now() < deadline, "a raise did not reach the blocked thread");
            std::this_thread::yield();
        }
        if (returned.load()) return false;
    }
    Require(deliveries.load() == Raises, "a raise ran the handler twice");
    return true;
}

static void RaiseInLookup() {
    answer = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Require(answer != nullptr, "CreateEventW failed");
    GuestSceNetTest::SetResolverLookupForTests_nid_no_patch(SlowLookup);
    const int pool = sceNetPoolCreate("raise", 0x1000, 0);
    Require(pool >= 0, "sceNetPoolCreate failed");
    blocked = sceNetResolverCreate("raise", pool, 0);
    Require(blocked >= 0, "sceNetResolverCreate failed");
    const Pthread thread = Enter(Lookup);
    Require(RaiseWhileBlocked(thread), "the lookup returned without an answer");
    Require(SetEvent(answer) != 0, "SetEvent failed");
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    Require(result.load() == 0 && address == Resolved, "the lookup lost its answer");
}

static int RaiseInConnect() {
    blocked = sceNetSocket("raise", 2, 1, 0);
    Require(blocked >= 0, "sceNetSocket failed");
    const Pthread thread = Enter(Connect);
    if (!RaiseWhileBlocked(thread)) {
        std::puts("skipped, this network answers a connect to 192.0.2.1");
        return SkipReturnCode;
    }
    return 0;
}

int main(int argc, char** argv) {
    Require(argc == 2, "usage: lookup | connect");
    const std::string_view mode = argv[1];
    Require(mode == "lookup" || mode == "connect", "unknown mode");
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "sceKernelInstallExceptionHandler failed");
    int code = 0;
    if (mode == "lookup") RaiseInLookup();
    else code = RaiseInConnect();
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
    if (code == 0) std::printf("%d raises reached the thread blocked in %s\n", Raises, argv[1]);
    return code;
}

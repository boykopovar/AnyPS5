#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceNet/src/ResolverTestHooks.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <thread>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "check failed at line %u\n", location.line());
        std::abort();
    }
}

static void Failed(int result, int error) {
    Require(result == static_cast<int>(0x80410100u | static_cast<unsigned>(error)));
    Require(*sceNetErrnoLoc() == error);
}

struct GuardedPages {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = static_cast<std::size_t>(info.dwPageSize);
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long queried = sysconf(_SC_PAGESIZE);
        Require(queried > 0);
        pageSize = static_cast<std::size_t>(queried);
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    void SetFirstPageWritable(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, pageSize, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
    }
};

static void VerifyCreatePreservesWritableBytesOnFault() {
    GuardedPages pages;
    constexpr std::size_t connSize = 0x1E0;
    constexpr std::array<std::size_t, 2> headBytesList{0x1D9, 8};
    for (std::size_t headBytes : headBytesList) {
        std::uint8_t* raw = pages.base + pages.pageSize - headBytes;
        std::memset(raw, 0xA5, headBytes);
        auto* conn = reinterpret_cast<NetResolverConnection*>(raw);
        Failed(sceNetResolverConnectCreate("test", 1, conn, 0), 14);
        for (std::size_t i = 0; i < headBytes; ++i) {
            Require(raw[i] == 0xA5);
        }
    }

    auto* guardConn = reinterpret_cast<NetResolverConnection*>(pages.base + pages.pageSize);
    Failed(sceNetResolverConnectCreate("test", 1, guardConn, 0), 14);

    std::uint8_t* liveRaw = pages.base;
    std::memset(liveRaw, 0x5A, connSize);
    auto* liveConn = reinterpret_cast<NetResolverConnection*>(liveRaw);
    Require(sceNetResolverConnectCreate("live", 1, liveConn, 0) == 0);
    pages.SetFirstPageWritable(false);
    Failed(sceNetResolverConnectCreate("live", 1, liveConn, 0), 14);
    Failed(sceNetResolverConnectDestroy(liveConn), 14);
    pages.SetFirstPageWritable(true);
    Require(sceNetResolverConnectAbort(liveConn, 0) == 0);
    Require(sceNetResolverConnectDestroy(liveConn) == 0);
}

static void VerifyConcurrentDestroySerializes() {
    alignas(16) std::array<std::uint8_t, 0x1E0> connStorage{};
    auto* conn = reinterpret_cast<NetResolverConnection*>(connStorage.data());
    constexpr int iterations = 500;
    for (int i = 0; i < iterations; ++i) {
        Require(sceNetResolverConnectCreate("race", 1, conn, 0) == 0);
        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        std::array<int, 2> results{};
        auto worker = [&](int index) {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (!go.load(std::memory_order_acquire)) {
            }
            results[index] = sceNetResolverConnectDestroy(conn);
        };
        std::thread first(worker, 0);
        std::thread second(worker, 1);
        while (ready.load(std::memory_order_acquire) != 2) {
        }
        go.store(true, std::memory_order_release);
        first.join();
        second.join();
        const int okCount = (results[0] == 0 ? 1 : 0) + (results[1] == 0 ? 1 : 0);
        const int badfCode = static_cast<int>(0x80410100u | 9u);
        const int badfCount = (results[0] == badfCode ? 1 : 0) + (results[1] == badfCode ? 1 : 0);
        Require(okCount == 1 && badfCount == 1);
    }
}

static void VerifyConcurrentCreateDestroyAndAbort() {
    alignas(16) std::array<std::uint8_t, 0x1E0> connStorage{};
    auto* conn = reinterpret_cast<NetResolverConnection*>(connStorage.data());
    std::atomic<bool> done{false};
    std::atomic<int> abortCalls{0};
    std::atomic<int> connectCalls{0};
    constexpr int iterations = 300;
    constexpr int minWorkerCalls = 32;
    const int badfCode = static_cast<int>(0x80410100u | 9u);
    const int invalCode = static_cast<int>(0x80410100u | 22u);
    std::thread lifecycle([&]() {
        for (int i = 0; i < iterations || abortCalls.load(std::memory_order_acquire) < minWorkerCalls ||
                        connectCalls.load(std::memory_order_acquire) < minWorkerCalls;
             ++i) {
            Require(sceNetResolverConnectCreate("churn", 1, conn, 0) == 0);
            Require(sceNetResolverConnectDestroy(conn) == 0);
            if (i >= iterations) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release);
    });
    std::thread aborter([&]() {
        while (!done.load(std::memory_order_acquire)) {
            const int rc = sceNetResolverConnectAbort(conn, 0);
            Require(rc == 0 || rc == badfCode);
            abortCalls.fetch_add(1, std::memory_order_release);
        }
    });
    std::thread connector([&]() {
        while (!done.load(std::memory_order_acquire)) {
            const int rc = sceNetResolverConnect(conn, "", 0, nullptr);
            Require(rc == badfCode || rc == invalCode);
            connectCalls.fetch_add(1, std::memory_order_release);
        }
    });
    lifecycle.join();
    aborter.join();
    connector.join();
    Require(abortCalls.load(std::memory_order_relaxed) >= minWorkerCalls);
    Require(connectCalls.load(std::memory_order_relaxed) >= minWorkerCalls);
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);

    alignas(16) std::array<std::uint8_t, 0x1E0> connStorage{};
    auto* conn = reinterpret_cast<NetResolverConnection*>(connStorage.data());

    Failed(sceNetResolverConnectDestroy(conn), 9);
    Failed(sceNetResolverConnectAbort(conn, 0), 9);
    Failed(sceNetResolverConnect(conn, "127.0.0.1", 80, nullptr), 9);

    Require(sceNetResolverConnectCreate("test", 1, conn, 0) == 0);

    int listener = sceNetSocket("listener", 2, 1, 0);
    Require(listener >= 0);
    std::array<std::uint8_t, 16> bindAddr{};
    bindAddr[0] = 16;
    bindAddr[1] = 2;
    bindAddr[4] = 127;
    bindAddr[7] = 1;
    Require(sceNetBind_nid_postfix(listener, bindAddr.data(), 16) == 0);
    Require(sceNetListen(listener, 1) == 0);

    std::array<std::uint8_t, 16> boundAddr{};
    std::uint32_t boundLen = 16;
    Require(sceNetGetsockname(listener, boundAddr.data(), &boundLen) == 0);
    std::uint16_t port = static_cast<std::uint16_t>((boundAddr[2] << 8) | boundAddr[3]);

    NetResolverConnectOption opt{1000000, 0, 0, 0};
    int client = sceNetResolverConnect(conn, "127.0.0.1", port, &opt);
    Require(client >= 0);
    Require(sceNetSocketClose(client) == 0);
    int accepted = sceNetAccept(listener, nullptr, nullptr);
    Require(accepted >= 0);
    Require(sceNetSocketClose(accepted) == 0);

    static NetResolverConnection* abortConnection = conn;
    static bool aborted = false;
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch([](int) {
        Require(sceNetResolverConnectAbort(abortConnection, 0) == 0);
        aborted = true;
    });
    int abortedRc = sceNetResolverConnect(conn, "127.0.0.1", port, &opt);
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch(nullptr);
    Failed(abortedRc, 4);
    Require(aborted);

    static bool recreated = false;
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch([](int) {
        Require(sceNetResolverConnectCreate("recreated", 1, abortConnection, 0) == 0);
        recreated = true;
    });
    int recreatedRc = sceNetResolverConnect(conn, "127.0.0.1", port, &opt);
    GuestSceNetTest::SetConnectStartForTests_nid_no_patch(nullptr);
    Failed(recreatedRc, 4);
    Require(recreated);
    Require(sceNetSocketClose(listener) == 0);

    Require(sceNetResolverConnectDestroy(conn) == 0);
    Failed(sceNetResolverConnectDestroy(conn), 9);

    VerifyCreatePreservesWritableBytesOnFault();
    VerifyConcurrentDestroySerializes();
    VerifyConcurrentCreateDestroyAndAbort();
    return 0;
}

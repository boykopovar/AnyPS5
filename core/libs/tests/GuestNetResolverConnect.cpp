#include "prx/libSceNet/include/Net.hpp"
#include <array>
#include <chrono>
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
    Require(sceNetSocketClose(listener) == 0);

    std::thread aborter([conn]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        sceNetResolverConnectAbort(conn, 0);
    });
    int abortedRc = sceNetResolverConnect(conn, "192.0.2.1", 80, &opt);
    aborter.join();
    Require(abortedRc < 0);

    Require(sceNetResolverConnectDestroy(conn) == 0);
    Failed(sceNetResolverConnectDestroy(conn), 9);
    return 0;
}

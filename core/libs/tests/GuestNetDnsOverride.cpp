#include "prx/libSceNet/include/Net.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "guest net dns override: %s\n", message);
    std::abort();
}

void ConnectByName() {
    Require(sceNetInit_nid_postfix() == 0, "net init failed");
    const int listener = sceNetSocket("listener", 2, 1, 0);
    Require(listener >= 0, "listener failed");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(listener, address.data(), 16) == 0 && sceNetListen(listener, 1) == 0, "listen failed");
    std::uint32_t length = 16;
    Require(sceNetGetsockname(listener, address.data(), &length) == 0, "listener port failed");
    alignas(16) std::array<std::uint8_t, 0x1E0> storage{};
    auto* connection = reinterpret_cast<NetResolverConnection*>(storage.data());
    Require(sceNetResolverConnectCreate("dns-override", 1, connection, 0) == 0, "connection create failed");
    const NetResolverConnectOption option{1000000, 0, 0, 0};
    const int client = sceNetResolverConnect(connection, "connect.override.invalid", static_cast<std::uint16_t>((address[2] << 8) | address[3]), &option);
    Require(client >= 0, "a connection to an overridden name failed");
    Require(sceNetSocketClose(client) == 0 && sceNetSocketClose(listener) == 0, "socket close failed");
    Require(sceNetResolverConnectDestroy(connection) == 0, "connection destroy failed");
}
}

int main() {
#ifdef _WIN32
    Require(_putenv_s("ANYPS5_DNS_OVERRIDE", "guest-sce-net.dns-override=192.0.2.44,connect.override.invalid=127.0.0.1") == 0, "putenv failed");
#else
    Require(setenv("ANYPS5_DNS_OVERRIDE", "guest-sce-net.dns-override=192.0.2.44,connect.override.invalid=127.0.0.1", 1) == 0, "setenv failed");
#endif
    const int resolver = sceNetResolverCreate("dns-override", 0, 0);
    Require(resolver >= 1024 && resolver < 0x4000, "resolver id out of range");
    std::uint32_t address = 0;
    Require(sceNetResolverStartNtoa(resolver, "GUEST-SCE-NET.dns-override", &address, 0, 0, 0) == 0, "override lookup failed");
    Require(address == 0x2c0200c0u, "override address changed");
    Require(sceNetResolverDestroy(resolver) == 0, "resolver destroy failed");
    ConnectByName();
    return 0;
}

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include "prx/libSceNet/libSceNet.hpp"

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

static void CheckRefused(int family) {
    int* error = sceNetErrnoLoc();
    const int client = sceNetSocket("refused", family, 2, 17);
    if (client < 0 && *error == 47) return;
    const int gone = sceNetSocket("gone", family, 2, 17);
    Require(client >= 0 && gone >= 0, "create UDP sockets for a closed port");
    std::array<unsigned char, 28> loopback{};
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    loopback[0] = static_cast<unsigned char>(addressSize);
    loopback[1] = static_cast<unsigned char>(family);
    if (family == 2) { loopback[4] = 127; loopback[7] = 1; }
    else loopback[23] = 1;
    const int bound = sceNetBind_nid_postfix(client, loopback.data(), addressSize);
    if (bound < 0 && family == 28 && *error == 49) {
        Require(sceNetSocketClose(client) == 0 && sceNetSocketClose(gone) == 0, "close sockets without IPv6 loopback");
        return;
    }
    Require(bound == 0 && sceNetBind_nid_postfix(gone, loopback.data(), addressSize) == 0, "bind loopback sockets");
    auto closed = loopback;
    std::uint32_t size = addressSize;
    Require(sceNetGetsockname(gone, closed.data(), &size) == 0 && sceNetSocketClose(gone) == 0, "free a loopback port");
    const int enabled = 1;
    Require(sceNetSetsockopt(client, 0xffff, 0x1200, &enabled, sizeof(enabled)) == 0, "make the client nonblocking");
    char byte = 0;
    const auto ignored = [&](const char* message) {
        Require(sceNetSendto(client, "x", 1, 0, closed.data(), addressSize) == 1, "send to the closed port with an address");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        Require(sceNetRecv(client, &byte, 1, 0) < 0 && *error == 35, message);
    };
    ignored("an unconnected socket ignores the port-unreachable reply");
    Require(sceNetConnect(client, closed.data(), addressSize) == 0, "connect to the closed port");
    const auto refused = [&](const char* name, auto&& receive) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        Require(sceNetSend(client, "x", 1, 0) == 1, "send to the closed port");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        std::int64_t result;
        do {
            result = receive();
            if (result >= 0 || *error != 35) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        if (result >= 0 || *error != 61) {
            std::fprintf(stderr, "%s IPv%d on a connected socket: expected ECONNREFUSED, got %lld errno=%d\n",
                name, family == 2 ? 4 : 6, static_cast<long long>(result), *error);
            std::exit(1);
        }
        Require(sceNetRecv(client, &byte, 1, 0) < 0 && *error == 35, "the refusal is reported once");
    };
    refused("sceNetRecv", [&] { return sceNetRecv(client, &byte, 1, 0); });
    refused("sceNetRecvfrom", [&] {
        std::array<unsigned char, 28> source{};
        std::uint32_t length = source.size();
        return sceNetRecvfrom(client, &byte, 1, 0, source.data(), &length);
    });
    refused("sceNetRecvmsg", [&] {
        NetIovec vector{&byte, 1};
        NetMsghdr message{};
        message.iov = &vector;
        message.iov_length = 1;
        return sceNetRecvmsg(client, &message, 0);
    });
    Require(sceNetConnect(client, loopback.data(), addressSize) < 0 && *error == 49, "disconnect through port 0");
    size = static_cast<std::uint32_t>(closed.size());
    Require(sceNetGetpeername(client, closed.data(), &size) < 0 && *error == 57, "the client is disconnected");
    ignored("a disconnected socket ignores the port-unreachable reply again");
    Require(sceNetSocketClose(client) == 0, "close the client");
}

int main() {
    Require(sceNetInit_nid_postfix() == 0, "initialize libSceNet");
    CheckRefused(2);
    CheckRefused(28);
}

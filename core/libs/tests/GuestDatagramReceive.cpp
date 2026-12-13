#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

static void Check(bool net, bool from, int family) {
    int* error = net ? sceNetErrnoLoc() : __error_nid_postfix();
    const auto create = [&] { return net ? sceNetSocket(nullptr, family, 2, 17) : socket_nid_postfix(family, 2, 17); };
    const auto closeSocket = [&](int descriptor) { return net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor); };
    const int receiver = create();
    if (receiver < 0 && family == 28 && *error == 47) return;
    const int sender = create();
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<unsigned char, 28> destination{};
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    destination[0] = static_cast<unsigned char>(addressSize);
    destination[1] = static_cast<unsigned char>(family);
    if (family == 2) { destination[4] = 127; destination[7] = 1; }
    else destination[23] = 1;
    const auto bind = [&](int descriptor) {
        return net ? sceNetBind_nid_postfix(descriptor, destination.data(), addressSize) :
            bind_nid_postfix(descriptor, destination.data(), addressSize);

    };
    const int bound = bind(receiver);
    if (bound < 0 && family == 28 && *error == 49) {
        Require(closeSocket(sender) == 0 && closeSocket(receiver) == 0, "close sockets without IPv6 loopback");
        return;
    }
    Require(bound == 0 && bind(sender) == 0, "bind loopback sockets");
    auto senderAddress = destination;
    std::uint32_t size = addressSize;
    Require((net ? sceNetGetsockname(sender, senderAddress.data(), &size) :
        getsockname_nid_postfix(sender, senderAddress.data(), &size)) == 0, "get sender address");
    size = addressSize;
    Require((net ? sceNetGetsockname(receiver, destination.data(), &size) :
        getsockname_nid_postfix(receiver, destination.data(), &size)) == 0, "get receiver address");
    Require((net ? sceNetConnect(receiver, senderAddress.data(), addressSize) :
        connect_nid_postfix(receiver, senderAddress.data(), addressSize)) == 0, "connect receiver");
    const int enabled = 1;
    Require((net ? sceNetSetsockopt(receiver, 0xffff, 0x1200, &enabled, sizeof(enabled)) :
        fcntl_nid_postfix(receiver, 4, 6)) == 0, "make receiver nonblocking");
    const auto receive = [&](void* buffer, std::size_t length, int flags, void* address, std::uint32_t* addressLength) {
        if (net) return from ? sceNetRecvfrom(receiver, buffer, length, flags, address, addressLength) :
            sceNetRecv(receiver, buffer, length, flags);
        return from ? recvfrom_nid_postfix(receiver, buffer, length, flags, address, addressLength) :
            recv_nid_postfix(receiver, buffer, length, flags);

    };
    const auto send = [&](const char* data, std::size_t length) {
        Require((net ? sceNetSendto(sender, data, length, 0, destination.data(), addressSize) :
            sendto_nid_postfix(sender, data, length, 0, destination.data(), addressSize)) ==
            static_cast<std::int64_t>(length), "send datagram");
    };
    const char message[] = "UDP header/body";
    for (const std::size_t capacity : {std::size_t{4}, sizeof(message), sizeof(message) + 4, std::size_t{0}}) {
        send(message, sizeof(message));
        std::array<char, 32> buffer{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        std::int64_t result;
        do {
            result = receive(buffer.data(), buffer.size(), 2, nullptr, nullptr);
            if (result >= 0 || *error != 35) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        Require(result == sizeof(message), "wait for complete datagram");
        for (const int flags : {2, 0}) {
            buffer.fill('!');
            std::array<unsigned char, 32> address{};
            address.fill(0xa5);
            size = address.size();
            *error = 123;
            result = receive(buffer.data() + 1, capacity, flags, address.data(), &size);
            const auto expected = std::min(capacity, sizeof(message));
            if (result != static_cast<std::int64_t>(expected)) {
                std::fprintf(stderr, "%s%s IPv%d capacity=%zu flags=%d: expected %zu, got %lld errno=%d\n",
                    net ? "sceNetRecv" : "recv", from ? "from" : "", family == 2 ? 4 : 6,
                    capacity, flags, expected, static_cast<long long>(result), *error);
                std::exit(1);
            }
            Require(*error == 123, "successful receive preserves errno");
            Require(buffer[0] == '!' && std::memcmp(buffer.data() + 1, message, expected) == 0 &&
                std::all_of(buffer.begin() + 1 + expected, buffer.end(), [](char value) { return value == '!'; }),
                "copied prefix and buffer guards");
            if (from) {
                Require(size == addressSize && std::memcmp(address.data(), senderAddress.data(), addressSize) == 0,
                    "source address on truncated receive");
                Require(std::all_of(address.begin() + addressSize, address.end(), [](unsigned char value) { return value == 0xa5; }),
                    "source address guards");
            }
            if (flags == 2) {
                Require(receive(buffer.data(), buffer.size(), 2, nullptr, nullptr) == sizeof(message) &&
                    std::memcmp(buffer.data(), message, sizeof(message)) == 0, "short peek preserves complete packet");
            }
        }
        Require(receive(buffer.data(), buffer.size(), 0, nullptr, nullptr) < 0 && *error == 35,
            "consuming receive discards remainder");
    }
    send("", 0);
    char byte = '!';
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    std::int64_t result;
    do {
        result = receive(&byte, 1, 0, nullptr, nullptr);
        if (result >= 0 || *error != 35) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    Require(result == 0 && byte == '!', "empty datagram");
    if (!net) {
        send("hello", 5);
        const auto ready = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        do {
            result = receive(&byte, 1, 2, nullptr, nullptr);
            if (result >= 0 || *error != 35) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < ready);
        Require(result == 1, "wait for the datagram");
        Require(receive(&byte, 0, 2, nullptr, nullptr) == 0 && receive(&byte, 1, 2, nullptr, nullptr) == 1, "a zero-length peek keeps the datagram");
        Require(receive(&byte, 0, 0, nullptr, nullptr) == 0, "a zero-length receive returns 0");
        Require(receive(&byte, 1, 0, nullptr, nullptr) < 0 && *error == 35, "a zero-length receive discards the datagram");
        Require(fcntl_nid_postfix(receiver, 4, 2) == 0, "make receiver blocking");
        Require(receive(&byte, 0, 0, nullptr, nullptr) == 0, "a zero-length receive on an empty queue returns 0 without waiting");
    }
    Require(closeSocket(receiver) == 0, "close receiver");
    Require(closeSocket(sender) == 0, "close sender");
}

static char* WritableByteBeforeUnwritablePage() {
#ifdef _WIN32
    constexpr std::size_t page = 4096;
    auto* pages = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(pages != nullptr && VirtualProtect(pages + page, page, PAGE_NOACCESS, &previous) != 0, "map a page before an unwritable page");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* mapped = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED && mprotect(static_cast<char*>(mapped) + page, page, PROT_NONE) == 0, "map a page before an unwritable page");
    auto* pages = static_cast<char*>(mapped);
#endif
    return pages + page - 1;
}

static void CheckRefused(int family) {
    int* error = __error_nid_postfix();
    const int client = socket_nid_postfix(family, 2, 17);
    if (client < 0 && family == 28 && *error == 47) return;
    const int gone = socket_nid_postfix(family, 2, 17);
    Require(client >= 0 && gone >= 0, "create UDP sockets for a closed port");
    std::array<unsigned char, 28> loopback{};
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    loopback[0] = static_cast<unsigned char>(addressSize);
    loopback[1] = static_cast<unsigned char>(family);
    if (family == 2) { loopback[4] = 127; loopback[7] = 1; }
    else loopback[23] = 1;
    const int bound = bind_nid_postfix(client, loopback.data(), addressSize);
    if (bound < 0 && family == 28 && *error == 49) {
        Require(close_nid_postfix(client) == 0 && close_nid_postfix(gone) == 0, "close sockets without IPv6 loopback");
        return;
    }
    Require(bound == 0 && bind_nid_postfix(gone, loopback.data(), addressSize) == 0, "bind loopback sockets");
    auto closed = loopback;
    std::uint32_t size = addressSize;
    Require(getsockname_nid_postfix(gone, closed.data(), &size) == 0 && close_nid_postfix(gone) == 0, "free a loopback port");
    Require(fcntl_nid_postfix(client, 4, 6) == 0, "make the client nonblocking");
    char byte = 0;
    const auto ignored = [&](const char* message) {
        Require(sendto_nid_postfix(client, "x", 1, 0, closed.data(), addressSize) == 1, "send to the closed port with an address");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        Require(recv_nid_postfix(client, &byte, 1, 0) < 0 && *error == 35, message);
    };
    ignored("an unconnected socket ignores the port-unreachable reply");
    Require(connect_nid_postfix(client, closed.data(), addressSize) == 0, "connect to the closed port");
    const auto refused = [&](const char* name, auto&& receive) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        Require(send_nid_postfix(client, "x", 1, 0) == 1, "send to the closed port");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        std::int64_t result;
        do {
            result = receive();
            if (result >= 0 || *error != 35) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        if (result != -1 || *error != 61) {
            std::fprintf(stderr, "%s IPv%d on a connected socket: expected ECONNREFUSED, got %lld errno=%d\n",
                name, family == 2 ? 4 : 6, static_cast<long long>(result), *error);
            std::exit(1);
        }
        Require(recv_nid_postfix(client, &byte, 1, 0) < 0 && *error == 35, "the refusal is reported once");
    };
    refused("recv", [&] { return recv_nid_postfix(client, &byte, 1, 0); });
    refused("recvfrom", [&] {
        std::array<unsigned char, 28> source{};
        std::uint32_t length = source.size();
        return recvfrom_nid_postfix(client, &byte, 1, 0, source.data(), &length);
    });
    refused("recvmsg", [&] {
        KernelIovec vector{&byte, 1};
        GuestMsghdr message{};
        message.iov = &vector;
        message.iovLength = 1;
        return recvmsg_nid_postfix(client, &message, 0);
    });
    char* const edge = WritableByteBeforeUnwritablePage();
    refused("recv into a buffer ending at an unwritable page", [&] { return recv_nid_postfix(client, edge, 2, 0); });
    refused("recvfrom into a buffer ending at an unwritable page", [&] {
        std::array<unsigned char, 28> source{};
        std::uint32_t length = source.size();
        return recvfrom_nid_postfix(client, edge, 2, 0, source.data(), &length);
    });
    Require(connect_nid_postfix(client, loopback.data(), addressSize) == -1 && *error == 49, "disconnect through port 0");
    size = closed.size();
    Require(getpeername_nid_postfix(client, closed.data(), &size) == -1 && *error == 57, "the client is disconnected");
    ignored("a disconnected socket ignores the port-unreachable reply again");
    Require(close_nid_postfix(client) == 0, "close the client");
}

int main(int argc, char** argv) {
    Require(argc == 2, "expected receive API argument");
    const bool net = std::strncmp(argv[1], "sce", 3) == 0;
    const bool from = std::strstr(argv[1], "from") != nullptr;
    if (net) {
        Require(sceNetInit_nid_postfix() == 0, "initialize libSceNet");
        Require(sceNetSocketClose(-1) < 0, "reject invalid descriptor in sceNetSocketClose");
        Require(*sceNetErrnoLoc() == 9, "bad file descriptor error");
    } else {
        Require(close_nid_postfix(-1) < 0, "reject invalid descriptor in close");
        Require(*__error_nid_postfix() == 9, "bad file descriptor error");
    }
    Check(net, from, 2);
    Check(net, from, 28);
    if (!net && !from) {
        CheckRefused(2);
        CheckRefused(28);
    }
}

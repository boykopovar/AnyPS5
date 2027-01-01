#include "SceTypes.hpp"
#include "prx/libSceNetCtl/include/NetCtl.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>

extern "C" void NetCtlSetStunServers_nid_no_patch(const sockaddr_in*, std::size_t, int);

static constexpr int SigUsr1 = 30;
static constexpr int InfoIpAddress = 14;
static constexpr int NotConnected = static_cast<int>(0x80412108);
static constexpr int StunFailed = 1;
static constexpr int StunOk = 2;
static constexpr std::size_t StunHeaderSize = 20;

static std::atomic<int> deliveries{0};
static std::atomic<bool> returned{false};
static std::atomic<bool> finish{false};
static NetCtlNatInfo natInfo{};
static int natInfoResult = -1;

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

static void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

static void* APS5_VABI GetNatInfo(void*) {
    natInfo.size = sizeof(natInfo);
    natInfoResult = sceNetCtlGetNatInfo(&natInfo);
    returned.store(true);
    while (!finish.load()) std::this_thread::yield();
    return nullptr;
}

static void RaiseAndWait(Pthread thread) {
    const int before = deliveries.load();
    Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (deliveries.load() == before) {
        Require(std::chrono::steady_clock::now() < deadline, "the raise did not reach the thread");
        std::this_thread::yield();
    }
}

static std::array<std::uint8_t, StunHeaderSize> ReceiveRequest(int server, sockaddr_in& client) {
    pollfd entry{server, POLLIN, 0};
    Require(::poll(&entry, 1, 5000) == 1, "no binding request arrived");
    std::array<std::uint8_t, StunHeaderSize> request{};
    socklen_t length = sizeof(client);
    Require(::recvfrom(server, request.data(), request.size(), 0, reinterpret_cast<sockaddr*>(&client), &length) == StunHeaderSize, "binding request size");
    return request;
}

static void Answer(int server, const sockaddr_in& client, const in_addr& host, const std::array<std::uint8_t, StunHeaderSize>& request) {
    std::array<std::uint8_t, StunHeaderSize + 12> response{1, 1, 0, 12};
    std::memcpy(response.data() + 4, request.data() + 4, request.size() - 4);
    const std::array<std::uint8_t, 6> mappedAddress{0, 1, 0, 8, 0, 1};
    std::memcpy(response.data() + StunHeaderSize, mappedAddress.data(), mappedAddress.size());
    std::memcpy(response.data() + StunHeaderSize + 6, &client.sin_port, sizeof(client.sin_port));
    std::memcpy(response.data() + StunHeaderSize + 8, &host, sizeof(host));
    Require(::sendto(server, response.data(), response.size(), 0, reinterpret_cast<const sockaddr*>(&client), sizeof(client)) == static_cast<ssize_t>(response.size()), "send the binding response");
}

int main(int argc, char** argv) {
    const bool answers = argc == 2 && std::string_view(argv[1]) == "answer";
    Require(answers || (argc == 2 && std::string_view(argv[1]) == "timeout"), "usage: answer | timeout");
    Require(sceNetCtlInit() == 0, "sceNetCtlInit failed");
    NetCtlInfo info{};
    if (sceNetCtlGetInfo(InfoIpAddress, &info) == NotConnected) {
        std::puts("skipped, the host has no IPv4 address");
        return 77;
    }
    in_addr host{};
    Require(::inet_pton(AF_INET, reinterpret_cast<const char*>(&info), &host) == 1, "read the host address");

    const int server = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    Require(server >= 0 && ::bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
        ::getsockname(server, reinterpret_cast<sockaddr*>(&address), &length) == 0, "open the server");
    NetCtlSetStunServers_nid_no_patch(&address, 1, 900);

    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "sceKernelInstallExceptionHandler failed");
    const auto start = std::chrono::steady_clock::now();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, GetNatInfo, nullptr, "nat info") == 0, "scePthreadCreate failed");
    sockaddr_in client{};
    const auto request = ReceiveRequest(server, client);
    if (answers) {
        for (int raise = 0; raise < 3; ++raise) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            RaiseAndWait(thread);
        }
        Answer(server, client, host, request);
    } else {
        while (std::chrono::steady_clock::now() < start + std::chrono::milliseconds(300)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            RaiseAndWait(thread);
        }
        Require(!returned.load(), "a raise ended the wait before its time-out");
        while (!returned.load()) {
            Require(std::chrono::steady_clock::now() < start + std::chrono::seconds(5), "every raise started the time-out again");
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
        }
    }
    finish.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    Require(natInfoResult == 0, "sceNetCtlGetNatInfo failed");
    Require(natInfo.stun_status == (answers ? StunOk : StunFailed), answers ? "a raise ended the wait for the server's answer" : "a silent server gave an answer");
    std::printf("%s: %d raises, status %d\n", argv[1], deliveries.load(), natInfo.stun_status);
    return 0;
}

#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#include "UrgentByteWitness.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <thread>

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket NativeInvalid = INVALID_SOCKET;
static void CloseNative(NativeSocket socket) { closesocket(socket); }
#else
using NativeSocket = int;
constexpr NativeSocket NativeInvalid = -1;
static void CloseNative(NativeSocket socket) { close(socket); }
#endif

static void Require(bool value, const std::source_location where = std::source_location::current()) {
    if (value) return;
    const int host = errno;
    std::fprintf(stderr, "guest_select_urgent_data: the check at line %u failed (guest errno %d, host errno %d)\n", static_cast<unsigned>(where.line()), *__error_nid_postfix(), host);
    std::abort();
}

constexpr short Priority = 0x2;
constexpr short In = 0x1;

struct GuestTimeval {
    std::int64_t seconds;
    std::int64_t microseconds;
};

struct GuestDescriptorSet {
    std::array<std::uint64_t, 1024 / 64> words{};
    void Add(int descriptor) { words[descriptor / 64] |= std::uint64_t{1} << (descriptor % 64); }
    bool Has(int descriptor) const { return ((words[descriptor / 64] >> (descriptor % 64)) & 1u) != 0; }
};

static int SelectUrgent(int descriptor, const GuestTimeval* timeout) {
    GuestDescriptorSet urgent;
    urgent.Add(descriptor);
    const int result = select_nid_postfix(descriptor + 1, nullptr, nullptr, urgent.words.data(), timeout);
    Require(result < 0 || urgent.Has(descriptor) == (result == 1));
    return result;
}

static void SendUrgentLater(NativeSocket peer, const char* normal) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (normal != nullptr) Require(::send(peer, normal, static_cast<int>(std::strlen(normal)), 0) == static_cast<int>(std::strlen(normal)));
    Require(::send(peer, "u", 1, MSG_OOB) == 1);
}

static NativeSocket ConnectNative(const std::array<unsigned char, 16>& address) {
    const NativeSocket peer = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(peer != NativeInvalid);
    sockaddr_in native{};
    native.sin_family = AF_INET;
    std::memcpy(&native.sin_port, address.data() + 2, 2);
    std::memcpy(&native.sin_addr, address.data() + 4, 4);
    Require(::connect(peer, reinterpret_cast<const sockaddr*>(&native), sizeof(native)) == 0);
    return peer;
}

static void SelectsKernelSocketUrgentData() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    Require(listen_nid_postfix(listener, 4) == 0);

    const NativeSocket peer = ConnectNative(address);
    const int urgent = accept_nid_postfix(listener, nullptr, nullptr);
    Require(urgent >= 0);
    const GuestTimeval now{0, 0};
    const GuestTimeval brief{0, 50000};
    const GuestTimeval longWait{5, 0};
    Require(SelectUrgent(urgent, &now) == 0);
    Require(SelectUrgent(urgent, &brief) == 0);

    std::thread sender(SendUrgentLater, peer, nullptr);
    const auto start = std::chrono::steady_clock::now();
    Require(SelectUrgent(urgent, &longWait) == 1);
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(4));
    sender.join();
    Require(SelectUrgent(urgent, &now) == 1);
    Require(SelectUrgent(urgent, nullptr) == 1);

    GuestDescriptorSet readable;
    GuestDescriptorSet exceptional;
    readable.Add(urgent);
    exceptional.Add(urgent);
    const UrgentByteWitness witness;
    const int ready = select_nid_postfix(urgent + 1, readable.words.data(), nullptr, exceptional.words.data(), &now);
    Require(!readable.Has(urgent) || witness.HostMaySayReadable());
    Require(exceptional.Has(urgent) && ready == (readable.Has(urgent) ? 2 : 1));

    int pipes[2];
    Require(pipe_nid_postfix(pipes) == 0);
    GuestDescriptorSet mixedReadable;
    GuestDescriptorSet mixedExceptional;
    mixedReadable.Add(pipes[0]);
    mixedExceptional.Add(urgent);
    const int highest = (pipes[0] > urgent ? pipes[0] : urgent) + 1;
    Require(select_nid_postfix(highest, mixedReadable.words.data(), nullptr, mixedExceptional.words.data(), &longWait) == 1);
    Require(!mixedReadable.Has(pipes[0]) && mixedExceptional.Has(urgent));

    const GuestTimespec timespec{0, 0};
    std::array<std::uint32_t, 4> nothingBlocked{};
    for (const void* mask : {static_cast<const void*>(nullptr), static_cast<const void*>(nothingBlocked.data())}) {
        GuestDescriptorSet set;
        set.Add(urgent);
        Require(pselect_nid_postfix(urgent + 1, nullptr, nullptr, set.words.data(), &timespec, mask) == 1 && set.Has(urgent));
    }

    const NativeSocket second = ConnectNative(address);
    const int ahead = accept_nid_postfix(listener, nullptr, nullptr);
    Require(ahead >= 0);
    std::thread late(SendUrgentLater, second, "ab");
    Require(SelectUrgent(ahead, &longWait) == 1);
    late.join();
    GuestDescriptorSet both;
    GuestDescriptorSet aheadExceptional;
    both.Add(ahead);
    aheadExceptional.Add(ahead);
    Require(select_nid_postfix(ahead + 1, both.words.data(), nullptr, aheadExceptional.words.data(), &now) == 2);
    Require(both.Has(ahead) && aheadExceptional.Has(ahead));
    GuestPollDescriptor polled{ahead, static_cast<short>(In | Priority), -1};
    Require(poll_nid_postfix(&polled, 1, 0) == 1 && polled.revents == (In | Priority));
    char normal[2];
    Require(recv_nid_postfix(ahead, normal, sizeof(normal), 0) == 2 && normal[0] == 'a' && normal[1] == 'b');
    Require(SelectUrgent(ahead, &now) == 1);

    CloseNative(second);
    CloseNative(peer);
    Require(close_nid_postfix(pipes[0]) == 0);
    Require(close_nid_postfix(pipes[1]) == 0);
    Require(close_nid_postfix(ahead) == 0);
    Require(close_nid_postfix(urgent) == 0);
    Require(close_nid_postfix(listener) == 0);
}

static void SelectsNetSocketUrgentData() {
    const NativeSocket listener = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(listener != NativeInvalid);
    sockaddr_in native{};
    native.sin_family = AF_INET;
    native.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    Require(::bind(listener, reinterpret_cast<const sockaddr*>(&native), sizeof(native)) == 0);
    socklen_t length = sizeof(native);
    Require(::getsockname(listener, reinterpret_cast<sockaddr*>(&native), &length) == 0);
    Require(::listen(listener, 1) == 0);
    std::array<std::uint8_t, 16> destination{16, 2};
    std::memcpy(destination.data() + 2, &native.sin_port, 2);
    std::memcpy(destination.data() + 4, &native.sin_addr, 4);
    const int client = sceNetSocket("urgent", 2, 1, 6);
    Require(client >= 0 && client < 1024);
    Require(sceNetConnect(client, destination.data(), destination.size()) == 0);
    const NativeSocket peer = ::accept(listener, nullptr, nullptr);
    Require(peer != NativeInvalid);

    const GuestTimeval now{0, 0};
    const GuestTimeval longWait{5, 0};
    Require(SelectUrgent(client, &now) == 0);
    std::thread sender(SendUrgentLater, peer, nullptr);
    const auto start = std::chrono::steady_clock::now();
    Require(SelectUrgent(client, &longWait) == 1);
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(4));
    sender.join();
    Require(SelectUrgent(client, &now) == 1);
    GuestDescriptorSet readable;
    GuestDescriptorSet exceptional;
    readable.Add(client);
    exceptional.Add(client);
    const UrgentByteWitness witness;
    const int ready = select_nid_postfix(client + 1, readable.words.data(), nullptr, exceptional.words.data(), &now);
    Require(!readable.Has(client) || witness.HostMaySayReadable());
    Require(exceptional.Has(client) && ready == (readable.Has(client) ? 2 : 1));

    CloseNative(peer);
    CloseNative(listener);
    Require(sceNetSocketClose(client) == 0);
}

int main() {
    const char* skip = std::getenv("APS5_SKIP_TIMING_TESTS");
    if (skip != nullptr && skip[0] != '\0' && skip[0] != '0') {
        std::puts("guest select urgent data tests skipped (APS5_SKIP_TIMING_TESTS)");
        return 77;
    }
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    Require(sceNetInit_nid_postfix() == 0);
    SelectsKernelSocketUrgentData();
    SelectsNetSocketUrgentData();
    return 0;
}

#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

#define Require(condition) RequireAt((condition), __LINE__)

namespace {

constexpr int Rounds = 60;
constexpr int Bytes = 400000;
constexpr int LargestSend = 9000;
constexpr int LargestReceive = 5000;
constexpr int WaitAll = 0x40;

struct Received {
    std::uint64_t bytes = 0;
    std::uint64_t sum = 0;
};

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d, libSceNet errno %d\n", line, *__error_nid_postfix(), *sceNetErrnoLoc());
    std::fflush(stderr);
    std::_Exit(1);
}

std::int64_t Receive(int call, int descriptor, char* buffer, std::size_t size) {
    if (call == 0) return sceNetRecv(descriptor, buffer, size, 0);
    if (call == 1) return sceNetRecvfrom(descriptor, buffer, size, WaitAll, nullptr, nullptr);
    NetIovec part{buffer, static_cast<int>(size)};
    NetMsghdr message{nullptr, 0, &part, 1, nullptr, 0, 0};
    return sceNetRecvmsg(descriptor, &message, 0);
}

Received ReadAll(int call, int descriptor, unsigned seed) {
    std::mt19937 random(seed);
    std::array<char, LargestReceive> buffer;
    Received received;
    for (;;) {
        const auto size = Receive(call, descriptor, buffer.data(), 1 + random() % LargestReceive);
        Require(size >= 0);
        if (size == 0) return received;
        received.bytes += static_cast<std::uint64_t>(size);
        for (std::int64_t index = 0; index < size; ++index) received.sum += static_cast<unsigned char>(buffer[static_cast<std::size_t>(index)]);
    }
}

void CheckRound(unsigned seed) {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(listen_nid_postfix(listener, 1) == 0 && getsockname_nid_postfix(listener, address.data(), &size) == 0);
    const int reader = sceNetSocket("receives", 2, 1, 0);
    Require(reader >= 0 && sceNetConnect(reader, address.data(), address.size()) == 0);
    const int writer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(writer >= 0 && close_nid_postfix(listener) == 0);

    std::array<Received, 3> received;
    std::vector<std::thread> threads;
    for (int call = 0; call < 3; ++call)
        threads.emplace_back([&, call] { received[static_cast<std::size_t>(call)] = ReadAll(call, reader, seed + static_cast<unsigned>(call)); });

    std::mt19937 random(seed);
    std::vector<unsigned char> sent(Bytes);
    std::generate(sent.begin(), sent.end(), [&] { return static_cast<unsigned char>(random()); });
    for (int offset = 0; offset < Bytes;) {
        const int part = std::min<int>(1 + static_cast<int>(random() % LargestSend), Bytes - offset);
        Require(send_nid_postfix(writer, sent.data() + offset, static_cast<std::size_t>(part), 0) == part);
        offset += part;
    }
    Require(close_nid_postfix(writer) == 0);
    for (auto& thread : threads) thread.join();
    Require(sceNetSocketClose(reader) == 0);

    Received total;
    for (const auto& part : received) {
        total.bytes += part.bytes;
        total.sum += part.sum;
    }
    Require(total.bytes == Bytes);
    Require(total.sum == std::accumulate(sent.begin(), sent.end(), std::uint64_t{0}));
}

}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (unsigned round = 0; round < Rounds; ++round) CheckRound(round * 10);
    return 0;
}

#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#define Require(condition) RequireAt((condition), __LINE__)

namespace {

constexpr int Readers = 8;
constexpr int Rounds = 200;
constexpr int Peek = 0x2;
constexpr int DontWait = 0x80;
constexpr int WouldBlock = 35;
constexpr short Readable = 1;
constexpr int LongestReceiveSeconds = 5;

const char* g_case = "";

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "%s: failed at line %d, errno %d\n", g_case, line, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

struct Link {
    int reader;
    int writer;
};

Link Datagrams() {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int reader = socket_nid_postfix(2, 2, 0);
    Require(reader >= 0 && bind_nid_postfix(reader, address.data(), address.size()) == 0);
    Require(getsockname_nid_postfix(reader, address.data(), &size) == 0);
    const int writer = socket_nid_postfix(2, 2, 0);
    Require(writer >= 0 && connect_nid_postfix(writer, address.data(), address.size()) == 0);
    return {reader, writer};
}

Link Stream() {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 1) == 0);
    const int reader = socket_nid_postfix(2, 1, 0);
    Require(reader >= 0 && connect_nid_postfix(reader, address.data(), address.size()) == 0);
    const int writer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(writer >= 0 && close_nid_postfix(listener) == 0);
    return {reader, writer};
}

void Compete(const char* name, const Link& link, int peekers) {
    g_case = name;
    std::atomic<int> waiting{0};
    std::atomic<int> taken{0};
    std::barrier start(Readers + 1);
    std::barrier end(Readers + 1);
    std::vector<std::thread> threads;
    for (int reader = 0; reader < Readers; ++reader) {
        threads.emplace_back([&, peeks = reader < peekers] {
            for (int round = 0; round < Rounds; ++round) {
                start.arrive_and_wait();
                char byte = 0;
                const auto received = recv_nid_postfix(link.reader, &byte, 1, peeks ? Peek | DontWait : DontWait);
                Require(received == 1 ? byte == 'x' : received == -1 && *__error_nid_postfix() == WouldBlock);
                if (!peeks && received == 1) ++taken;
                --waiting;
                end.arrive_and_wait();
            }
        });
    }
    for (int round = 0; round < Rounds; ++round) {
        Require(send_nid_postfix(link.writer, "x", 1, 0) == 1);
        GuestPollDescriptor entry{link.reader, Readable, 0};
        Require(poll_nid_postfix(&entry, 1, 5000) == 1);
        taken = 0;
        waiting = Readers;
        start.arrive_and_wait();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(LongestReceiveSeconds);
        while (waiting != 0) {
            Require(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        }
        Require(taken == 1);
        end.arrive_and_wait();
    }
    for (auto& thread : threads) thread.join();
    Require(close_nid_postfix(link.reader) == 0 && close_nid_postfix(link.writer) == 0);
}

}

int main() {
    Compete("UDP receives", Datagrams(), 0);
    Compete("UDP peeks", Datagrams(), Readers / 2);
    Compete("TCP receives", Stream(), 0);
    Compete("TCP peeks", Stream(), Readers / 2);
    return 0;
}

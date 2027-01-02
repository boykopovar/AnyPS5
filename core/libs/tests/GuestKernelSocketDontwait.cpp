#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>

static void Require(bool value) { if (!value) std::abort(); }

constexpr int DontWait = 0x80;
constexpr int WouldBlock = 35;

static void CompeteForByte(int receiver, int sender, int flags) {
    const char* mode = flags == DontWait ? "MSG_DONTWAIT" : "O_NONBLOCK";
    constexpr int Readers = 8;
    for (int round = 0; round < 8; ++round) {
        Require(send_nid_postfix(sender, "x", 1, 0) == 1);
        GuestPollDescriptor pending{receiver, 1, 0};
        Require(poll_nid_postfix(&pending, 1, 2000) == 1 && (pending.revents & 1));

        std::barrier start(Readers + 1);
        std::array<std::future<bool>, Readers> readers;
        for (auto& reader : readers) {
            reader = std::async(std::launch::async, [&] {
                char byte = 0;
                *__error_nid_postfix() = 0;
                start.arrive_and_wait();
                const auto result = recv_nid_postfix(receiver, &byte, 1, flags);
                if (result == 1 && byte == 'x') return true;
                const int error = *__error_nid_postfix();
                if (result != -1 || error != WouldBlock) {
                    std::fprintf(stderr, "%s returned %lld with errno %d in round %d\n", mode,
                                 static_cast<long long>(result), error, round);
                    std::abort();
                }
                return false;
            });
        }
        start.arrive_and_wait();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        int received = 0;
        for (auto& reader : readers) {
            if (reader.wait_until(deadline) != std::future_status::ready) {
                std::fprintf(stderr, "%s reader still waiting for a consumed byte in round %d\n", mode, round);
                std::abort();
            }
            if (reader.get()) ++received;
        }
        Require(received == 1);
    }
}

static void CompetingReaders(int receiver, int sender) {
    CompeteForByte(receiver, sender, DontWait);
    Require(fcntl_nid_postfix(receiver, 4, 4) == 0);
    CompeteForByte(receiver, sender, 0);
}

static void TcpLoopback() {
    const int listener = socket_nid_postfix(2, 1, 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), address.size()) == 0);
    Require(listen_nid_postfix(listener, 1) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    const int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), size) == 0);
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    close_nid_postfix(listener);
    CompetingReaders(server, client);
    close_nid_postfix(server);
    close_nid_postfix(client);
}

int main() {
    int pair[2] = {-1, -1};
    int res = socketpair_nid_postfix(1, 1, 0, pair);
    Require(res == 0);
    Require(pair[0] >= 0);
    Require(pair[1] >= 0);

    char buffer[16];
    *__error_nid_postfix() = 0;
    std::int64_t recvd = recv_nid_postfix(pair[0], buffer, sizeof(buffer), DontWait);
    Require(recvd == -1);
    Require(*__error_nid_postfix() == WouldBlock);

    *__error_nid_postfix() = 0;
    std::int64_t sent = send_nid_postfix(pair[1], "test", 4, DontWait);
    Require(sent == 4);

    *__error_nid_postfix() = 0;
    recvd = recv_nid_postfix(pair[0], buffer, sizeof(buffer), DontWait);
    Require(recvd == 4);
    Require(std::memcmp(buffer, "test", 4) == 0);

    *__error_nid_postfix() = 0;
    recvd = recv_nid_postfix(pair[0], buffer, sizeof(buffer), DontWait);
    Require(recvd == -1);
    Require(*__error_nid_postfix() == WouldBlock);

    *__error_nid_postfix() = 0;
    sent = send_nid_postfix(pair[0], "ping", 4, DontWait);
    Require(sent == 4);

    *__error_nid_postfix() = 0;
    recvd = recv_nid_postfix(pair[1], buffer, sizeof(buffer), DontWait);
    Require(recvd == 4);
    Require(std::memcmp(buffer, "ping", 4) == 0);

    *__error_nid_postfix() = 0;
    recvd = recv_nid_postfix(pair[1], buffer, sizeof(buffer), DontWait);
    Require(recvd == -1);
    Require(*__error_nid_postfix() == WouldBlock);

    CompetingReaders(pair[0], pair[1]);
    close_nid_postfix(pair[0]);
    close_nid_postfix(pair[1]);
    TcpLoopback();
    return 0;
}

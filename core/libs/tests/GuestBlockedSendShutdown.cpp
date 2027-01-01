#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static const char* g_call = "";

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d in %s, errno %d\n", line, g_call, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int SocketLevel = 0xffff;
static constexpr int NoSigpipeOption = 0x800;
static constexpr int DontWait = 0x80;
static constexpr int WouldBlock = 35;
static constexpr int BrokenPipe = 32;
static constexpr int InvalidArgument = 22;

using Address = std::array<unsigned char, 16>;
using Clock = std::chrono::steady_clock;

struct Connection {
    int socket;
    int peer;
    std::int64_t queued;
};

static const std::vector<char>& Block() {
    static const std::vector<char> block(65536, 'b');
    return block;
}

static Connection ConnectFull() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    Require(listen_nid_postfix(listener, 1) == 0);
    Connection connection{};
    connection.socket = socket_nid_postfix(2, 1, 0);
    Require(connection.socket >= 0);
    Require(connect_nid_postfix(connection.socket, address.data(), address.size()) == 0);
    connection.peer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(connection.peer >= 0);
    Require(close_nid_postfix(listener) == 0);
    const int enabled = 1;
    Require(setsockopt_nid_postfix(connection.socket, SocketLevel, NoSigpipeOption, &enabled, sizeof(enabled)) == 0);
    for (int refused = 0; refused < 3;) {
        const auto sent = send_nid_postfix(connection.socket, Block().data(), Block().size(), DontWait);
        if (sent > 0) {
            connection.queued += sent;
            refused = 0;
            continue;
        }
        Require(*__error_nid_postfix() == WouldBlock);
        ++refused;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return connection;
}

static std::int64_t SendCall(int socket) {
    return send_nid_postfix(socket, Block().data(), Block().size(), 0);
}

static std::int64_t SendToCall(int socket) {
    return sendto_nid_postfix(socket, Block().data(), Block().size(), 0, nullptr, 0);
}

static std::int64_t WriteCall(int socket) {
    return write_nid_postfix(socket, Block().data(), Block().size());
}

using Call = std::int64_t (*)(int socket);

static void CheckShutdown(Call call, int how) {
    const auto connection = ConnectFull();
    std::atomic<bool> returned{false};
    std::thread shutting([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Require(shutdown_nid_postfix(connection.socket, how) == 0);
        for (int slice = 0; slice < 300 && !returned.load(); ++slice) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Require(close_nid_postfix(connection.peer) == 0);
    });
    const auto started = Clock::now();
    const auto sent = call(connection.socket);
    const int error = *__error_nid_postfix();
    const auto waited = Clock::now() - started;
    returned.store(true);
    shutting.join();
    Require(waited < std::chrono::seconds(2));
    Require(sent == -1 && error == BrokenPipe);
    Require(close_nid_postfix(connection.socket) == 0);
}

static void CheckNoWait() {
    const auto connection = ConnectFull();
    std::atomic<bool> returned{false};
    std::thread closing([&] {
        for (int slice = 0; slice < 300 && !returned.load(); ++slice) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Require(close_nid_postfix(connection.peer) == 0);
    });
    const auto started = Clock::now();
    const auto sent = send_nid_postfix(connection.socket, Block().data(), 0, 0);
    const auto sentTo = sendto_nid_postfix(connection.socket, Block().data(), 0, 0, nullptr, 0);
    const bool refused = sendto_nid_postfix(connection.socket, Block().data(), Block().size(), 0, nullptr, 16) == -1 && *__error_nid_postfix() == InvalidArgument;
    const auto waited = Clock::now() - started;
    returned.store(true);
    closing.join();
    Require(sent == 0 && sentTo == 0 && refused);
    Require(waited < std::chrono::seconds(2));
    Require(close_nid_postfix(connection.socket) == 0);
}

static void CheckDrained(Call call) {
    const auto connection = ConnectFull();
    const auto expected = connection.queued + static_cast<std::int64_t>(Block().size());
    std::int64_t received = 0;
    std::thread reading([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::vector<char> buffer(65536);
        while (received < expected) {
            const auto count = recv_nid_postfix(connection.peer, buffer.data(), buffer.size(), 0);
            Require(count > 0);
            received += count;
        }
    });
    Require(call(connection.socket) == static_cast<std::int64_t>(Block().size()));
    reading.join();
    Require(received == expected);
    Require(close_nid_postfix(connection.socket) == 0);
    Require(close_nid_postfix(connection.peer) == 0);
}

int main() {
    const std::array<std::pair<const char*, Call>, 3> calls{{{"send", SendCall}, {"sendto", SendToCall}, {"write", WriteCall}}};
    for (const auto& [name, call] : calls) {
        g_call = name;
        CheckShutdown(call, 1);
        CheckShutdown(call, 2);
        CheckDrained(call);
    }
    g_call = "an empty or refused send";
    CheckNoWait();
    return 0;
}

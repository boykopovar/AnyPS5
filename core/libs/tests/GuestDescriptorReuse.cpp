#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

static constexpr int BadDescriptor = 9;
static constexpr int Waiters = 3;
static constexpr auto Duration = std::chrono::milliseconds(750);

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s, errno %d\n", message, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static int OpenSocket() {
    return socket_nid_postfix(2, 2, 0);
}

static int OpenNetSocket() {
    return sceNetSocket("reuse", 2, 2, 0);
}

static int OpenPipe() {
    int ends[2]{-1, -1};
    Require(pipe_nid_postfix(ends) == 0, "pipe");
    Require(close_nid_postfix(ends[1]) == 0, "close of the write end");
    return ends[0];
}

static int OpenKqueue() {
    return kqueue_nid_postfix();
}

static int OpenPipeOrNull() {
    static bool pipe = false;
    pipe = !pipe;
    return pipe ? OpenPipe() : open_nid_postfix("/dev/null", 0, 0);
}

static void Select(int descriptor) {
    std::array<std::uint64_t, 16> readers{};
    readers[static_cast<std::size_t>(descriptor / 64)] = std::uint64_t{1} << (descriptor % 64);
    const std::array<std::int64_t, 2> immediate{};
    const int result = select_nid_postfix(descriptor + 1, readers.data(), nullptr, nullptr, immediate.data());
    Require(result >= 0 || *__error_nid_postfix() == BadDescriptor, "select on a number that is closed and reused");
}

static void Poll(int descriptor) {
    GuestPollDescriptor entry{descriptor, 1, 0};
    Require(poll_nid_postfix(&entry, 1, 0) >= 0, "poll on a number that is closed and reused");
}

static void Reuse(int (*open)(), void (*watch)(int)) {
    std::atomic<int> current{open()};
    Require(current.load() > 2, "open");
    std::atomic<bool> stop{false};
    std::vector<std::thread> waiters;
    for (int index = 0; index < Waiters; ++index) {
        waiters.emplace_back([&] {
            while (!stop.load()) watch(current.load());
        });
    }
    const auto end = std::chrono::steady_clock::now() + Duration;
    while (std::chrono::steady_clock::now() < end) {
        Require(close_nid_postfix(current.load()) == 0, "close");
        const int next = open();
        Require(next > 2, "open again");
        current.store(next);
    }
    stop.store(true);
    for (auto& waiter : waiters) waiter.join();
    Require(close_nid_postfix(current.load()) == 0, "last close");
}

static void PollDisconnectedPipe() {
    const std::string name = "\\\\.\\pipe\\anyps5-descriptor-reuse-" + std::to_string(GetCurrentProcessId());
    const HANDLE server = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, nullptr);
    Require(server != INVALID_HANDLE_VALUE, "named pipe");
    const HANDLE client = CreateFileA(name.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Require(client != INVALID_HANDLE_VALUE, "named pipe client");
    const int descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(client), _O_BINARY);
    Require(descriptor > 2, "descriptor of the client");
    Poll(descriptor);
    Require(DisconnectNamedPipe(server) != 0, "disconnect");
    bool refused = false;
    try {
        Poll(descriptor);
    } catch (const std::runtime_error& error) {
        refused = std::strstr(error.what(), "querying pipe descriptor") != nullptr;
    }
    Require(refused, "poll on a pipe that its server disconnected");
    Require(close_nid_postfix(descriptor) == 0, "close of the client");
    CloseHandle(server);
}

int main(int argc, char** argv) {
    Require(argc == 2, "a descriptor kind");
    const char* const kind = argv[1];
    if (std::strcmp(kind, "disconnected") == 0) {
        PollDisconnectedPipe();
        std::_Exit(0);
    }
    int (*const open)() = std::strcmp(kind, "socket") == 0 ? OpenSocket : std::strcmp(kind, "net") == 0 ? OpenNetSocket
        : std::strcmp(kind, "pipe") == 0 ? OpenPipe
        : std::strcmp(kind, "mixed") == 0 ? OpenPipeOrNull : OpenKqueue;
    Reuse(open, Select);
    Reuse(open, Poll);
    std::_Exit(0);
}

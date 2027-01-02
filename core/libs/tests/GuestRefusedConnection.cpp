#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets, errno %d\n", line, g_net ? "libSceNet" : "libkernel", *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr short PollIn = 1;
static constexpr short PollHangUp = 0x10;
static constexpr int LongMilliseconds = 5000;

using Address = std::array<unsigned char, 16>;

static int Open() {
    const int descriptor = g_net ? sceNetSocket("refused", 2, 1, 0) : socket_nid_postfix(2, 1, 0);
    Require(descriptor >= 0);
    return descriptor;
}

static int Close(int descriptor) {
    return g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor);
}

static Address Bind(int descriptor) {
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(descriptor, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(descriptor, address.data(), &size) == 0);
    return address;
}

static int StartConnect(const Address& address) {
    const int descriptor = Open();
    const int enabled = 1;
    Require(setsockopt_nid_postfix(descriptor, 0xffff, 0x1200, &enabled, sizeof(enabled)) == 0);
    connect_nid_postfix(descriptor, address.data(), address.size());
    return descriptor;
}

static int StartRefused() {
    const int unused = Open();
    const auto address = Bind(unused);
    Require(Close(unused) == 0);
    return StartConnect(address);
}

static int PollRead(int descriptor, int milliseconds, short& events) {
    GuestPollDescriptor entry{descriptor, PollIn, 0};
    const int ready = poll_nid_postfix(&entry, 1, milliseconds);
    events = entry.revents;
    return ready;
}

static int SelectRead(int descriptor, int milliseconds) {
    std::array<std::uint64_t, 16> readers{};
    readers[static_cast<std::size_t>(descriptor / 64)] = std::uint64_t{1} << (descriptor % 64);
    std::int64_t limit[2]{milliseconds / 1000, (milliseconds % 1000) * 1000};
    return select_nid_postfix(descriptor + 1, readers.data(), nullptr, nullptr, limit);
}

static int EpollRead(int descriptor, int milliseconds, std::uint32_t& events) {
    const int epoll = sceNetEpollCreate("refused", 0);
    Require(epoll >= 0);
    NetEpollEvent interest{};
    interest.events = 1;
    Require(sceNetEpollControl(epoll, 1, descriptor, &interest) == 0);
    NetEpollEvent event{};
    const int ready = sceNetEpollWait(epoll, &event, 1, milliseconds * 1000);
    events = event.events;
    Require(sceNetEpollDestroy(epoll) == 0);
    return ready;
}

static int KeventRead(int descriptor, int milliseconds, KernelEvent& event) {
    const int queue = kqueue_nid_postfix();
    KernelEvent change{};
    change.ident = static_cast<std::uintptr_t>(descriptor);
    change.filter = EVFILT_READ;
    change.flags = EV_ADD;
    const KernelTimespec limit{milliseconds / 1000, (milliseconds % 1000) * 1000000};
    const int ready = kevent_nid_postfix(queue, &change, 1, &event, 1, &limit);
    Require(close_nid_postfix(queue) == 0);
    return ready;
}

static void CheckRefused() {
    short polled = 0;
    std::uint32_t reported = 0;
    int socket = StartRefused();
    Require(PollRead(socket, LongMilliseconds, polled) == 1 && (polled & PollIn) != 0 && (polled & PollHangUp) != 0);
    Require(PollRead(socket, 0, polled) == 1);
    Require(Close(socket) == 0);

    socket = StartRefused();
    Require(SelectRead(socket, LongMilliseconds) == 1);
    Require(Close(socket) == 0);

    socket = StartRefused();
    Require(EpollRead(socket, LongMilliseconds, reported) == 1 && (reported & 1) != 0);
    Require(Close(socket) == 0);

    if (g_net) return;
    KernelEvent event{};
    socket = StartRefused();
    Require(KeventRead(socket, LongMilliseconds, event) == 1 && (event.flags & EV_EOF) != 0);
    Require(Close(socket) == 0);
}

static void CheckAccepted() {
    const int listener = Open();
    const auto address = Bind(listener);
    Require(listen_nid_postfix(listener, 4) == 0);
    const int socket = StartConnect(address);
    short polled = 0;
    std::uint32_t reported = 0;
    Require(PollRead(socket, 50, polled) == 0 && polled == 0);
    Require(SelectRead(socket, 50) == 0);
    Require(EpollRead(socket, 50, reported) == 0);
    const int accepted = g_net ? sceNetAccept(listener, nullptr, nullptr) : accept_nid_postfix(listener, nullptr, nullptr);
    Require(accepted >= 0);
    Require((g_net ? sceNetSend(accepted, "x", 1, 0) : send_nid_postfix(accepted, "x", 1, 0)) == 1);
    Require(PollRead(socket, LongMilliseconds, polled) == 1 && polled == PollIn);
    Require(Close(socket) == 0 && Close(accepted) == 0 && Close(listener) == 0);
}

static void CheckUnused() {
    const int socket = Open();
    short polled = 0;
    std::uint32_t reported = 0;
#ifdef __linux__
    const bool hostHangUpFiltered = !g_net;
#else
    constexpr bool hostHangUpFiltered = true;
#endif
    if (hostHangUpFiltered) {
        Require(PollRead(socket, 20, polled) == 0);
        Require(SelectRead(socket, 20) == 0);
    }
    Require(EpollRead(socket, 20, reported) == 0);
    Require(Close(socket) == 0);
}

int main() {
    for (const bool net : {false, true}) {
        g_net = net;
        CheckUnused();
        CheckAccepted();
        CheckRefused();
    }
    return 0;
}

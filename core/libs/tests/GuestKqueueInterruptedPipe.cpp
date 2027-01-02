#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <poll.h>
#include <source_location>

static constexpr std::int16_t EvfiltRead = -1;
static constexpr std::int16_t EvfiltWrite = -2;
static constexpr std::uint16_t EvAdd = 0x0001;
static constexpr std::uint16_t EvEof = 0x8000;
static constexpr int Interruptions = 3;

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "interrupted pipe check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

static std::atomic<int> interrupted{-1};
static std::atomic<int> interruptionsLeft{0};

extern "C" int poll(pollfd* entries, nfds_t count, int timeout) {
    static const auto actual = reinterpret_cast<decltype(&poll)>(dlsym(RTLD_NEXT, "poll"));
    Require(actual != nullptr);
    if (count == 1 && timeout == 0 && entries[0].fd == interrupted.load() && interruptionsLeft.load() > 0) {
        --interruptionsLeft;
        errno = EINTR;
        return -1;
    }
    return actual(entries, count, timeout);
}

static KernelEvent Query(int kq, int descriptor, int events) {
    KernelEvent event{};
    const KernelTimespec now{};
    interrupted = descriptor;
    interruptionsLeft = Interruptions;
    Require(kevent_nid_postfix(kq, nullptr, 0, &event, 1, &now) == events);
    Require(interruptionsLeft.load() == 0);
    interrupted = -1;
    return event;
}

static int Watch(int descriptor, std::int16_t filter) {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    KernelEvent change{};
    change.ident = static_cast<std::uintptr_t>(descriptor);
    change.filter = filter;
    change.flags = EvAdd;
    Require(kevent_nid_postfix(kq, &change, 1, nullptr, 0, nullptr) == 0);
    return kq;
}

int main() {
    int pipe[2] = {-1, -1};
    Require(pipe_nid_postfix(pipe) == 0);
    const int reads = Watch(pipe[0], EvfiltRead);
    const int writes = Watch(pipe[1], EvfiltWrite);

    Query(reads, pipe[0], 0);
    const auto writable = Query(writes, pipe[1], 1);
    Require(writable.ident == static_cast<std::uintptr_t>(pipe[1]) && writable.filter == EvfiltWrite && writable.data > 0);

    Require(write_nid_postfix(pipe[1], "abc", 3) == 3);
    const auto readable = Query(reads, pipe[0], 1);
    Require(readable.ident == static_cast<std::uintptr_t>(pipe[0]) && readable.filter == EvfiltRead && readable.data == 3 && (readable.flags & EvEof) == 0);

    Require(close_nid_postfix(writes) == 0 && close_nid_postfix(pipe[1]) == 0);
    const auto ended = Query(reads, pipe[0], 1);
    Require(ended.data == 3 && (ended.flags & EvEof) != 0);
    Require(close_nid_postfix(reads) == 0 && close_nid_postfix(pipe[0]) == 0);
    std::puts("interrupted pipe queries passed");
    return 0;
}

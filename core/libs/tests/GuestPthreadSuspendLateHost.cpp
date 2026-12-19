#include <atomic>
#include <cerrno>
#include <cstdint>
#include <poll.h>
#include <unistd.h>

using LateSpin = void (*)(std::atomic<std::uint64_t>*, const std::atomic<bool>*);

extern "C" int LateHostRunEntry(int descriptor, std::atomic<bool>* waiting, std::atomic<std::uint64_t>* interrupted, std::atomic<std::uint64_t>* progress, const std::atomic<bool>* stop) {
    waiting->store(true);
    pollfd ready{descriptor, POLLIN, 0};
    int polled = 0;
    for (;;) {
        polled = poll(&ready, 1, -1);
        if (polled >= 0 || errno != EINTR) break;
        interrupted->fetch_add(1);
    }
    LateSpin spin = nullptr;
    ssize_t got = -1;
    if (polled > 0) {
        do got = read(descriptor, &spin, sizeof(spin));
        while (got < 0 && errno == EINTR);
    }
    waiting->store(false);
    if (got != static_cast<ssize_t>(sizeof(spin))) return -1;
    if (spin == nullptr) return 0;
    spin(progress, stop);
    return 1;
}

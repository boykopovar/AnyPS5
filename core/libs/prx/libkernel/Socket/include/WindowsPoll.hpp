#pragma once
#ifdef _WIN32
#include <winsock2.h>
#include <mswsock.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <vector>

namespace GuestSockets {
inline bool UnconnectedStream(SOCKET socket) {
    constexpr DWORD neverConnected = ~DWORD{0};
    DWORD seconds = 0;
    int length = sizeof(seconds);
    int type = 0;
    int size = sizeof(type);
    return ::getsockopt(socket, SOL_SOCKET, SO_CONNECT_TIME, reinterpret_cast<char*>(&seconds), &length) == 0 && seconds == neverConnected &&
        ::getsockopt(socket, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &size) == 0 && type == SOCK_STREAM;
}

inline int PollWithRefusals(WSAPOLLFD* entries, std::size_t count, int timeoutMilliseconds) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(timeoutMilliseconds, 0));
    std::vector<std::size_t> unconnected;
    for (;;) {
        unconnected.clear();
        for (std::size_t index = 0; index < count; ++index) {
            if ((entries[index].events & (POLLRDNORM | POLLWRNORM)) == POLLRDNORM && UnconnectedStream(entries[index].fd)) unconnected.push_back(index);
        }
        for (const auto index : unconnected) entries[index].events = static_cast<SHORT>(entries[index].events | POLLWRNORM);
        int wait = timeoutMilliseconds;
        if (wait > 0) wait = static_cast<int>(std::clamp<long long>(std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count(), 0, INT_MAX));
        int ready = ::WSAPoll(entries, static_cast<ULONG>(count), wait);
        for (const auto index : unconnected) {
            auto& entry = entries[index];
            entry.events = static_cast<SHORT>(entry.events & ~POLLWRNORM);
            if (ready <= 0 || entry.revents == 0) continue;
            entry.revents = static_cast<SHORT>(entry.revents & ~POLLWRNORM);
            if ((entry.revents & (POLLERR | POLLHUP)) != 0) entry.revents = static_cast<SHORT>(entry.revents | POLLRDNORM);
            if (entry.revents == 0) --ready;
        }
        if (ready != 0 || unconnected.empty() || (timeoutMilliseconds >= 0 && std::chrono::steady_clock::now() >= deadline)) return ready;
    }
}
}
#endif

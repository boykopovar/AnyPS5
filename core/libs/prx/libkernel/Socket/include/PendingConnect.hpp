#pragma once
#ifdef _WIN32
#include <winsock2.h>
#include <mswsock.h>

namespace GuestSockets {
inline constexpr DWORD NeverConnected = ~DWORD{0};
enum class ConnectProgress { Waiting, Connected, Failed };

inline ConnectProgress CheckPendingConnect(SOCKET socket, int waitMilliseconds, int& failure) {
    DWORD seconds = 0;
    int length = sizeof(seconds);
    if (::getsockopt(socket, SOL_SOCKET, SO_CONNECT_TIME, reinterpret_cast<char*>(&seconds), &length) != 0 || seconds != NeverConnected) return ConnectProgress::Connected;
    WSAPOLLFD entry{};
    entry.fd = socket;
    entry.events = POLLWRNORM;
    const int ready = ::WSAPoll(&entry, 1, waitMilliseconds);
    if (ready == 0) return ConnectProgress::Waiting;
    int pending = 0;
    int size = sizeof(pending);
    if (ready < 0 || ::getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&pending), &size) != 0) return ConnectProgress::Connected;
    if (pending == 0) return ConnectProgress::Connected;
    failure = pending;
    return ConnectProgress::Failed;
}
}
#endif

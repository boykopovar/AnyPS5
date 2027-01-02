#pragma once

#ifdef _WIN32
#include <algorithm>
#include <array>
#include <winsock2.h>

namespace GuestSockets {

inline void DiscardUnreadStream(SOCKET socket) {
    std::array<char, 16384> discarded;
    u_long unread = 0;
    if (ioctlsocket(socket, FIONREAD, &unread) != 0) return;
    while (unread > 0) {
        const int received = ::recv(socket, discarded.data(), static_cast<int>(std::min<u_long>(unread, discarded.size())), 0);
        if (received <= 0) return;
        unread -= static_cast<u_long>(received);
    }
}

}
#endif

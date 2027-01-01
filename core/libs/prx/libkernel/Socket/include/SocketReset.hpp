#pragma once

#ifdef _WIN32
#include <winsock2.h>

namespace GuestSockets {

inline int StreamResetError(SOCKET socket) {
    WSAPOLLFD entry{};
    entry.fd = socket;
    entry.events = POLLRDNORM;
    if (WSAPoll(&entry, 1, 0) <= 0 || (entry.revents & POLLERR) == 0) return 0;
    char byte = 0;
    if (::recv(socket, &byte, sizeof(byte), MSG_PEEK) >= 0) return 0;
    const int error = WSAGetLastError();
    return error == WSAECONNRESET || error == WSAETIMEDOUT ? error : 0;
}

}
#endif

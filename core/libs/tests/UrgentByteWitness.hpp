#pragma once

#ifdef __linux__
#include <arpa/inet.h>
#include <chrono>
#include <netinet/in.h>
#include <poll.h>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>

class UrgentByteWitness {
public:
    UrgentByteWitness() {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        auto* const name = reinterpret_cast<sockaddr*>(&address);
        listener = ::socket(AF_INET, SOCK_STREAM, 0);
        sender = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listener < 0 || sender < 0 || ::bind(listener, name, length) != 0 || ::getsockname(listener, name, &length) != 0 || ::listen(listener, 1) != 0 ||
            ::connect(sender, name, length) != 0 || (receiver = ::accept(listener, nullptr, nullptr)) < 0 || ::send(sender, "u", 1, MSG_OOB) != 1)
            throw std::runtime_error("UrgentByteWitness: no connection");
        pollfd entry{receiver, POLLPRI, 0};
        if (::poll(&entry, 1, 5000) != 1) throw std::runtime_error("UrgentByteWitness: no urgent byte");
        start = std::chrono::steady_clock::now();
        wasReadable = IsReadable();
    }
    ~UrgentByteWitness() {
        for (const int socket : {receiver, sender, listener}) ::close(socket);
    }
    UrgentByteWitness(const UrgentByteWitness&) = delete;
    UrgentByteWitness& operator=(const UrgentByteWitness&) = delete;

    bool HostMaySayReadable() const { return wasReadable || IsReadable() || std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(900); }

private:
    bool IsReadable() const {
        pollfd entry{receiver, POLLIN, 0};
        return ::poll(&entry, 1, 0) != 0;
    }

    int listener = -1;
    int sender = -1;
    int receiver = -1;
    bool wasReadable = false;
    std::chrono::steady_clock::time_point start;
};
#else
struct UrgentByteWitness {
    bool HostMaySayReadable() const { return false; }
};
#endif

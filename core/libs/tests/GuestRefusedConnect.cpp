#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>

namespace {

constexpr int GuestInet = 2;
constexpr int GuestStream = 1;
constexpr int GuestConnectionRefused = 61;
constexpr auto RefusalLimit = std::chrono::milliseconds(1000);

void Require(bool value) { if (!value) std::abort(); }

struct BoundLoopback {
    std::array<std::uint8_t, 16> address;
    int descriptor;
};

BoundLoopback BindLoopback() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int descriptor = socket_nid_postfix(GuestInet, GuestStream, 0);
    Require(descriptor >= 0);
    Require(bind_nid_postfix(descriptor, address.data(), address.size()) == 0);
    std::uint32_t length = address.size();
    Require(getsockname_nid_postfix(descriptor, address.data(), &length) == 0);
    Require(address[2] != 0 || address[3] != 0);
    return {address, descriptor};
}

template<typename TConnect>
bool ConnectsOnceBacklogDrains(TConnect connect) {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int listener = socket_nid_postfix(GuestInet, GuestStream, 0);
    Require(listener >= 0);
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t length = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &length) == 0);
    Require(listen_nid_postfix(listener, 1) == 0);
    const int queued = socket_nid_postfix(GuestInet, GuestStream, 0);
    Require(queued >= 0 && connect_nid_postfix(queued, address.data(), address.size()) == 0);
    std::thread acceptor([listener] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const int accepted = accept_nid_postfix(listener, nullptr, nullptr);
        Require(accepted >= 0 && close_nid_postfix(accepted) == 0);
    });
    const bool connected = connect(address);
    acceptor.join();
    Require(close_nid_postfix(queued) == 0 && close_nid_postfix(listener) == 0);
    return connected;
}

template<typename TConnect>
bool RefusedAtOnce(TConnect connect) {
    const auto start = std::chrono::steady_clock::now();
    const bool refused = connect();
    return refused && std::chrono::steady_clock::now() - start < RefusalLimit;
}

}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    const auto [address, reservation] = BindLoopback();
    const auto [listenerAddress, listener] = BindLoopback();
    Require(listen_nid_postfix(listener, 1) == 0);
    Require(connect_nid_postfix(reservation, listenerAddress.data(), listenerAddress.size()) == 0);
    const int reservationPeer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(reservationPeer >= 0);
    Require(close_nid_postfix(listener) == 0);
    Require(RefusedAtOnce([&] {
        const int descriptor = socket_nid_postfix(GuestInet, GuestStream, 0);
        Require(descriptor >= 0);
        const bool refused = connect_nid_postfix(descriptor, address.data(), address.size()) == -1 && *__error_nid_postfix() == GuestConnectionRefused;
        Require(close_nid_postfix(descriptor) == 0);
        return refused;
    }));
    Require(RefusedAtOnce([&] {
        const int descriptor = sceNetSocket("refused", GuestInet, GuestStream, 0);
        Require(descriptor >= 0);
        const bool refused = sceNetConnect(descriptor, address.data(), address.size()) == static_cast<int>(0x80410100u | GuestConnectionRefused)
            && *sceNetErrnoLoc() == GuestConnectionRefused;
        Require(sceNetSocketClose(descriptor) == 0);
        return refused;
    }));
    Require(ConnectsOnceBacklogDrains([](const std::array<std::uint8_t, 16>& listening) {
        const int descriptor = socket_nid_postfix(GuestInet, GuestStream, 0);
        Require(descriptor >= 0);
        const bool connected = connect_nid_postfix(descriptor, listening.data(), listening.size()) == 0;
        Require(close_nid_postfix(descriptor) == 0);
        return connected;
    }));
    Require(ConnectsOnceBacklogDrains([](const std::array<std::uint8_t, 16>& listening) {
        const int descriptor = sceNetSocket("backlog", GuestInet, GuestStream, 0);
        Require(descriptor >= 0);
        const bool connected = sceNetConnect(descriptor, listening.data(), listening.size()) == 0;
        Require(sceNetSocketClose(descriptor) == 0);
        return connected;
    }));
    const int nonblocking = sceNetSocket("retry", GuestInet, GuestStream, 0);
    Require(nonblocking >= 0);
    const int enabled = 1;
    Require(sceNetSetsockopt(nonblocking, 0xffff, 0x1200, &enabled, sizeof(enabled)) == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    int result = sceNetConnect(nonblocking, address.data(), address.size());
    while ((*sceNetErrnoLoc() == 36 || *sceNetErrnoLoc() == 37) && result != 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        result = sceNetConnect(nonblocking, address.data(), address.size());
    }
    Require(result == static_cast<int>(0x80410100u | GuestConnectionRefused) && *sceNetErrnoLoc() == GuestConnectionRefused);
    Require(sceNetSocketClose(nonblocking) == 0);
    Require(close_nid_postfix(reservation) == 0 && close_nid_postfix(reservationPeer) == 0);
}

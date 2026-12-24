#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 5;
static constexpr int AddressFamilyInet = 2;
static constexpr int SocketStream = 1;
static constexpr int SkipReturnCode = 77;
static constexpr auto DeliveryLimit = std::chrono::seconds(2);
static constexpr auto EnterTime = std::chrono::milliseconds(200);
static constexpr auto SendDelay = std::chrono::milliseconds(100);

struct GuestInetAddress {
    std::uint8_t length = 16;
    std::uint8_t family = AddressFamilyInet;
    std::array<std::uint8_t, 2> port{};
    std::array<std::uint8_t, 4> address{};
    std::array<std::uint8_t, 8> zero{};
};
static_assert(sizeof(GuestInetAddress) == 16);

static constexpr std::array<std::uint8_t, 4> Loopback{127, 0, 0, 1};
static constexpr std::array<std::uint8_t, 4> Unanswered{192, 0, 2, 1};

static std::atomic<int> deliveries{0};
static std::atomic<bool> entered{false};
static std::atomic<bool> returned{false};
static std::atomic<int> result{0};
static int blocked = -1;
static GuestInetAddress target;

static void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

static void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

static int Stream() {
    const int descriptor = socket_nid_postfix(AddressFamilyInet, SocketStream, 0);
    Require(descriptor >= 0, "socket failed");
    return descriptor;
}

static int Listener(GuestInetAddress& name) {
    const int descriptor = Stream();
    name.address = Loopback;
    Require(bind_nid_postfix(descriptor, &name, sizeof(name)) == 0, "bind failed");
    Require(listen_nid_postfix(descriptor, 1) == 0, "listen failed");
    std::uint32_t length = sizeof(name);
    Require(getsockname_nid_postfix(descriptor, &name, &length) == 0, "getsockname failed");
    return descriptor;
}

static void* APS5_VABI Accept(void*) {
    entered.store(true);
    result.store(accept_nid_postfix(blocked, nullptr, nullptr));
    returned.store(true);
    return nullptr;
}

static void* APS5_VABI Connect(void*) {
    entered.store(true);
    result.store(connect_nid_postfix(blocked, &target, sizeof(target)));
    returned.store(true);
    return nullptr;
}

static Pthread Enter(void* (APS5_VABI* entry)(void*)) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, entry, nullptr, "blocked in a socket call") == 0, "scePthreadCreate failed");
    while (!entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(EnterTime);
    return thread;
}

static void RaiseWhileBlocked(Pthread thread) {
    for (int raise = 1; raise <= Raises; ++raise) {
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
        const auto deadline = std::chrono::steady_clock::now() + DeliveryLimit;
        while (deliveries.load() < raise) {
            Require(std::chrono::steady_clock::now() < deadline, "a raise did not reach the blocked thread");
            std::this_thread::yield();
        }
        Require(!returned.load(), "the call returned after a raise");
    }
    Require(deliveries.load() == Raises, "a raise ran the handler twice");
}

static void CheckBlockingTransfer(int sender, int receiver) {
    std::thread writer([sender] {
        std::this_thread::sleep_for(SendDelay);
        const char byte = 'a';
        Require(send_nid_postfix(sender, &byte, 1, 0) == 1, "send failed");
    });
    char byte = 0;
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'a', "a blocking recv did not wait for its byte");
    writer.join();
}

static void RaiseInAccept() {
    GuestInetAddress name;
    blocked = Listener(name);
    const Pthread thread = Enter(Accept);
    RaiseWhileBlocked(thread);
    const int client = Stream();
    Require(connect_nid_postfix(client, &name, sizeof(name)) == 0, "connect failed");
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    const int accepted = result.load();
    Require(accepted >= 0, "accept failed after the raises");
    CheckBlockingTransfer(client, accepted);
    CheckBlockingTransfer(accepted, client);
    for (const int descriptor : {client, accepted, blocked}) Require(close_nid_postfix(descriptor) == 0, "close failed");
}

static int RaiseInConnect() {
    target.address = Unanswered;
    target.port = {0, 80};
    blocked = Stream();
    const Pthread thread = Enter(Connect);
    if (returned.load()) {
        std::puts("skipped, this network answers a connect to 192.0.2.1 at once");
        return SkipReturnCode;
    }
    RaiseWhileBlocked(thread);
    return 0;
}

int main(int argc, char** argv) {
    Require(argc == 2, "usage: accept | connect");
    const std::string_view mode = argv[1];
    Require(mode == "accept" || mode == "connect", "unknown mode");
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "sceKernelInstallExceptionHandler failed");
    int code = 0;
    if (mode == "accept") RaiseInAccept();
    else code = RaiseInConnect();
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
    if (code == 0) std::printf("%d raises reached the thread blocked in %s\n", Raises, argv[1]);
    return code;
}

#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>
#include "prx/libSceNet/libSceNet.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#define Require(condition) RequireAt((condition), __LINE__)

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::abort();
}

static bool Failed(std::int64_t result, int error) {
    const bool matched = result == -1 && *__error_nid_postfix() == error;
    *__error_nid_postfix() = 0;
    return matched;
}

static int Open(bool net, int type, int family = 2) {
    const int protocol = type == 1 ? 6 : 17;
    return net ? sceNetSocket("forward", family, type, protocol) : socket_nid_postfix(family, type, protocol);
}

static int Close(bool net, int descriptor) {
    return net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor);
}

static char* UnreadablePage() {
#ifdef _WIN32
    return static_cast<char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
#else
    return static_cast<char*>(mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
#endif
}

static void CheckDatagram(bool net) {
    const int receiver = Open(net, 2);
    const int sender = Open(net, 2);
    Require(receiver >= 0 && sender >= 0);
    std::array<unsigned char, 16> local{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(receiver, local.data(), local.size()) == 0);
    Require(bind_nid_postfix(sender, local.data(), local.size()) == 0);
    std::array<unsigned char, 16> receiverAddress{};
    std::array<unsigned char, 16> senderAddress{};
    std::uint32_t size = receiverAddress.size();
    Require(getsockname_nid_postfix(receiver, receiverAddress.data(), &size) == 0 && size == receiverAddress.size());
    Require((receiverAddress[2] | receiverAddress[3]) != 0);
    size = senderAddress.size();
    Require(getsockname_nid_postfix(sender, senderAddress.data(), &size) == 0 && size == senderAddress.size());
    char received[8]{};
    Require(recvfrom_nid_postfix(receiver, received, 0, 0, nullptr, nullptr) == 0);
    const char payload[] = "ping";
    for (const std::uint32_t capacity : {16u, 4u, 0u}) {
        Require(sendto_nid_postfix(sender, payload, sizeof(payload), 0, receiverAddress.data(), receiverAddress.size()) == sizeof(payload));
        std::array<unsigned char, 16> from{};
        size = capacity;
        Require(recvfrom_nid_postfix(receiver, received, sizeof(received), 0, from.data(), &size) == sizeof(payload));
        Require(std::strcmp(received, payload) == 0 && size == capacity);
        if (capacity == from.size()) Require(from[2] == senderAddress[2] && from[3] == senderAddress[3]);
    }
    Require(sendto_nid_postfix(sender, payload, sizeof(payload), 0, receiverAddress.data(), receiverAddress.size()) == sizeof(payload));
    size = 123;
    Require(recvfrom_nid_postfix(receiver, received, sizeof(received), 0, nullptr, &size) == sizeof(payload));
    Require(size == 123 && std::strcmp(received, payload) == 0);
    Require(sendto_nid_postfix(sender, payload, sizeof(payload), 0, receiverAddress.data(), receiverAddress.size()) == sizeof(payload));
    std::array<unsigned char, 16> untouched;
    untouched.fill(0xaa);
    std::array<unsigned char, 16> from = untouched;
    std::memset(received, 0, sizeof(received));
    Require(recvfrom_nid_postfix(receiver, received, sizeof(received), 0, from.data(), nullptr) == sizeof(payload));
    Require(std::strcmp(received, payload) == 0 && from == untouched);
    Require(Failed(connect_nid_postfix(sender, nullptr, receiverAddress.size()), 14));
    Require(connect_nid_postfix(sender, receiverAddress.data(), receiverAddress.size()) == 0);
    const auto sent = net ? sceNetSend(sender, payload, sizeof(payload), 0)
                          : sendto_nid_postfix(sender, payload, sizeof(payload), 0, nullptr, 0);
    Require(sent == sizeof(payload));
    std::memset(received, 0, sizeof(received));
    Require(recvfrom_nid_postfix(receiver, received, sizeof(received), 0, nullptr, nullptr) == sizeof(payload));
    Require(std::strcmp(received, payload) == 0);
    Require(Close(net, receiver) == 0 && Close(net, sender) == 0);
}

static void CheckArguments(bool net) {
    const int socket = Open(net, 2);
    Require(socket >= 0);
    char* const unreadable = UnreadablePage();
    Require(unreadable != nullptr);
    std::array<unsigned char, 32> local{16, 2, 0, 0, 127, 0, 0, 1};
    std::array<unsigned char, 16> otherFamily{16, 28};
    std::array<unsigned char, 256> longAddress{};
    Require(Failed(bind_nid_postfix(socket, nullptr, 16), 14));
    Require(Failed(bind_nid_postfix(socket, local.data(), 1), 22));
    Require(Failed(bind_nid_postfix(socket, local.data(), 17), 22));
    Require(Failed(bind_nid_postfix(socket, longAddress.data(), 256), 63));
    Require(Failed(bind_nid_postfix(socket, otherFamily.data(), 16), 47));
    Require(bind_nid_postfix(socket, local.data(), 16) == 0);
    std::uint32_t size = 16;
    Require(Failed(getsockname_nid_postfix(socket, nullptr, &size), 14));
    Require(Failed(getsockname_nid_postfix(socket, local.data(), nullptr), 14));
    if (net) {
        constexpr int SocketLevel = 0xffff;
        constexpr int SocketType = 0x1008;
        int type = 0;
        size = sizeof(type);
        Require(Failed(getsockopt_nid_postfix(socket, SocketLevel, SocketType, unreadable, &size), 14));
        Require(size == sizeof(type));
        Require(getsockopt_nid_postfix(socket, SocketLevel, SocketType, &type, &size) == 0);
        Require(size == sizeof(type) && type == 2);
        size = 16;
    }
    Require(Failed(sendto_nid_postfix(socket, nullptr, 1, 0, local.data(), 16), 14));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, local.data(), 1), 22));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, local.data(), 17), 22));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, longAddress.data(), 256), 63));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, otherFamily.data(), 16), 47));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, unreadable, 16), 14));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0, nullptr, 16), 22));
    Require(Failed(sendto_nid_postfix(socket, "x", 1, 0x2, local.data(), 16), 45));
    Require(Failed(sendto_nid_postfix(socket, "x", std::uint64_t{INT_MAX} + 1, 0, local.data(), 16), 40));
    char received[8]{};
    Require(Failed(recvfrom_nid_postfix(socket, nullptr, 1, 0, nullptr, nullptr), 14));
    const auto bound = local;
    Require(Failed(recvfrom_nid_postfix(socket, received, sizeof(received), 0x80, local.data(), nullptr), 35) && local == bound);
    Require(Failed(recvfrom_nid_postfix(socket, received, sizeof(received), 0, nullptr, reinterpret_cast<std::uint32_t*>(unreadable)), 14));
    Require(Failed(recvfrom_nid_postfix(socket, received, sizeof(received), 0, local.data(), reinterpret_cast<std::uint32_t*>(unreadable)), 14));
    Require(Failed(recvfrom_nid_postfix(socket, received, sizeof(received), 0x1, nullptr, nullptr), 45));
    Require(Failed(recvfrom_nid_postfix(socket, received, std::uint64_t{INT_MAX} + 1, 0, nullptr, nullptr), 40));
    Require(Failed(recvfrom_nid_postfix(socket, received, sizeof(received), 0x80, nullptr, nullptr), 35));
    Require(Close(net, socket) == 0);
}

struct Stream {
    int listener;
    int client;
    int accepted;
};

static Stream OpenStream(bool net, std::uint32_t peerCapacity = 16, int family = 2) {
    Stream stream{Open(net, 1, family), Open(net, 1, family), -1};
    Require(stream.listener >= 0 && stream.client >= 0);
    const std::uint32_t addressSize = family == 2 ? 16 : 28;
    std::array<unsigned char, 28> local{};
    local[0] = static_cast<unsigned char>(addressSize);
    local[1] = static_cast<unsigned char>(family);
    if (family == 2) {
        local[4] = 127;
        local[7] = 1;
    } else {
        local[23] = 1;
    }
    Require(bind_nid_postfix(stream.listener, local.data(), addressSize) == 0);
    std::uint32_t size = addressSize;
    Require(getsockname_nid_postfix(stream.listener, local.data(), &size) == 0);
    Require(listen_nid_postfix(stream.listener, 1) == 0);
    Require((net ? sceNetConnect(stream.client, local.data(), addressSize) : connect_nid_postfix(stream.client, local.data(), addressSize)) == 0);
    std::array<unsigned char, 28> clientAddress{};
    size = addressSize;
    Require(getsockname_nid_postfix(stream.client, clientAddress.data(), &size) == 0 && size == addressSize);
    std::array<unsigned char, 32> acceptedPeer;
    acceptedPeer.fill(0xa5);
    size = peerCapacity;
    if (net) {
        Require(Failed(accept_nid_postfix(stream.listener, acceptedPeer.data(), nullptr), 14));
        Require(Failed(accept_nid_postfix(stream.listener, acceptedPeer.data(), reinterpret_cast<std::uint32_t*>(1)), 14));
    }
    stream.accepted = accept_nid_postfix(stream.listener, acceptedPeer.data(), &size);
    Require(stream.accepted >= 0);
    const auto copied = peerCapacity < addressSize ? peerCapacity : addressSize;
    Require(size == copied && std::memcmp(acceptedPeer.data(), clientAddress.data(), copied) == 0);
    for (auto i = copied; i < acceptedPeer.size(); ++i) Require(acceptedPeer[i] == 0xa5);
    std::array<unsigned char, 28> peer{};
    size = addressSize;
    Require(getpeername_nid_postfix(stream.client, peer.data(), &size) == 0);
    Require(size == addressSize && peer == local);
    Require(Failed(getpeername_nid_postfix(stream.client, nullptr, &size), 14));
    return stream;
}

static void CheckLingerClose(bool net) {
    for (const bool reset : {true, false}) {
        for (const bool kernelClose : {true, false}) {
            const auto stream = OpenStream(net);
            const std::array<int, 2> linger{reset ? 1 : 0, 0};
            Require(setsockopt_nid_postfix(stream.client, 0xffff, 0x80, linger.data(), sizeof(linger)) == 0);
            Require((kernelClose ? close_nid_postfix(stream.client) : Close(net, stream.client)) == 0);
            GuestPollDescriptor entry{stream.accepted, 0x0001, 0};
            Require(poll_nid_postfix(&entry, 1, 2000) == 1);
            char byte = 0;
            if (reset) Require(Failed(recv_nid_postfix(stream.accepted, &byte, 1, 0), 54));
            else Require(recv_nid_postfix(stream.accepted, &byte, 1, 0) == 0);
            Require(Close(net, stream.accepted) == 0 && Close(net, stream.listener) == 0);
        }
    }
}

static void CheckStreamWaitAll(bool net) {
    const int unconnected = Open(net, 1);
    char unused = 0;
    Require(unconnected >= 0 && Failed(recvfrom_nid_postfix(unconnected, &unused, 0, 0, nullptr, nullptr), 57));
    Require(Close(net, unconnected) == 0);
    const auto stream = OpenStream(net);
    constexpr int WaitAll = 0x40;
    std::thread writer([&] {
        Require(sendto_nid_postfix(stream.client, "ab", 2, 0, nullptr, 0) == 2);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(sendto_nid_postfix(stream.client, "cd", 2, 0, nullptr, 0) == 2);
    });
    char received[4]{};
    std::array<unsigned char, 16> from;
    from.fill(0xa5);
    std::uint32_t size = from.size();
    Require(recvfrom_nid_postfix(stream.accepted, received, sizeof(received), WaitAll, from.data(), &size) == 4);
    writer.join();
    Require(std::memcmp(received, "abcd", 4) == 0 && size == 0 && from[0] == 0xa5);
    Require(sendto_nid_postfix(stream.client, "ef", 2, 0, nullptr, 0) == 2);
    char peeked[2]{};
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(recvfrom_nid_postfix(stream.accepted, peeked, 0, 0, nullptr, nullptr) == 0);
    const int peek = net ? WaitAll | 0x2 : 0x2;
    Require(recvfrom_nid_postfix(stream.accepted, peeked, sizeof(peeked), peek, nullptr, nullptr) == 2);
    Require(std::memcmp(peeked, "ef", 2) == 0);
    Require(sendto_nid_postfix(stream.client, "g", 1, 0, nullptr, 0) == 1);
    Require(Failed(shutdown_nid_postfix(stream.client, 3), 22));
    Require(shutdown_nid_postfix(stream.client, 1) == 0);
    char rest[8]{};
    Require(recvfrom_nid_postfix(stream.accepted, rest, sizeof(rest), WaitAll, nullptr, nullptr) == 3);
    Require(std::memcmp(rest, "efg", 3) == 0);
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
}

static void CheckFailedShutdown() {
    const int socket = Open(true, 1);
    Require(socket >= 0);
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    Require(KernelFindSocketNative_nid_no_patch(socket, &owner, &native));
    const auto state = std::static_pointer_cast<KernelSocketPoll::NativeOwner>(owner);
    for (const int how : {0, 1, 2}) {
        Require(Failed(shutdown_nid_postfix(socket, how), 57));
        Require(state->shutdownFlags.load() == 0);
    }
    Require(Close(true, socket) == 0);
}

static void CheckShutdownPoll(bool net, int how) {
    using namespace std::chrono_literals;
    const auto stream = OpenStream(net);
    constexpr short Readable = 0x0001;
    constexpr short HangUp = 0x0010;
    std::promise<void> enteringPoll;
    auto entered = enteringPoll.get_future();
    std::packaged_task<short()> poll([&] {
        GuestPollDescriptor entry{stream.accepted, Readable, 0};
        enteringPoll.set_value();
        Require(poll_nid_postfix(&entry, 1, 2000) == 1);
        return entry.revents;
    });
    auto ready = poll.get_future();
    std::thread reader(std::move(poll));
    entered.wait();
    Require(ready.wait_for(50ms) == std::future_status::timeout);
    Require(shutdown_nid_postfix(how == 1 ? stream.client : stream.accepted, how) == 0);
    reader.join();
    Require((ready.get() & (Readable | HangUp)) != 0);
    if (how == 1) {
        char byte = 0;
        Require(recvfrom_nid_postfix(stream.accepted, &byte, 1, 0, nullptr, nullptr) == 0);
    }
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
}

static void CheckPollIgnoringEof(bool net) {
    constexpr short In = 0x0001, Out = 0x0004, HangUp = 0x0010, ReadNormal = 0x0040, IgnoreEof = 0x2000;
    auto stream = OpenStream(net);
    Require(send_nid_postfix(stream.client, "a", 1, 0) == 1);
    Require(shutdown_nid_postfix(stream.client, 1) == 0);
    GuestPollDescriptor entry{stream.accepted, static_cast<short>(In | ReadNormal | IgnoreEof), -1};
    Require(poll_nid_postfix(&entry, 1, 2000) == 1 && entry.revents == (In | ReadNormal));
    char byte = 0;
    Require(recv_nid_postfix(stream.accepted, &byte, 1, 0) == 1 && byte == 'a');
    entry = {stream.accepted, In, -1};
    Require(poll_nid_postfix(&entry, 1, 2000) == 1 && (entry.revents & (In | HangUp)) != 0);
    entry = {stream.accepted, static_cast<short>(In | IgnoreEof), -1};
    Require(poll_nid_postfix(&entry, 1, 0) == 0 && entry.revents == 0);
    Require(poll_nid_postfix(&entry, 1, 50) == 0 && entry.revents == 0);
    entry.events = static_cast<short>(In | Out | IgnoreEof);
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == Out);
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
    stream = OpenStream(net);
    Require(shutdown_nid_postfix(stream.accepted, 0) == 0);
    entry = {stream.accepted, static_cast<short>(In | IgnoreEof), -1};
    Require(poll_nid_postfix(&entry, 1, 0) == 0 && entry.revents == 0);
    entry.events = In;
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && (entry.revents & In) != 0);
    Require(shutdown_nid_postfix(stream.accepted, 1) == 0);
    entry.events = static_cast<short>(In | Out | IgnoreEof);
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == Out);
    entry.events = static_cast<short>(In | Out);
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == (In | HangUp));
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
}

static void CheckUnknownDescriptor() {
    constexpr int unknown = 0x7ffffff0;
    std::array<unsigned char, 16> local{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = local.size();
    char byte = 0;
    Require(Failed(bind_nid_postfix(unknown, local.data(), local.size()), 9));
    Require(Failed(getsockname_nid_postfix(unknown, local.data(), &size), 9));
    Require(Failed(sendto_nid_postfix(unknown, &byte, 1, 0, local.data(), local.size()), 9));
    Require(Failed(recvfrom_nid_postfix(unknown, &byte, 1, 0, nullptr, nullptr), 9));
}

static void CheckReadiness(int descriptor, short expectedPoll, bool expectedReadable, bool expectedWritable) {
    constexpr short Requested = 0x0045;
    GuestPollDescriptor entry{descriptor, Requested, 0};
    for (int attempt = 0; attempt < 200; ++attempt) {
        Require(poll_nid_postfix(&entry, 1, 0) >= 0);
        if (entry.revents == expectedPoll) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Require(entry.revents == expectedPoll);
    std::array<std::uint64_t, 16> readable{};
    std::array<std::uint64_t, 16> writable{};
    const auto word = static_cast<std::size_t>(descriptor / 64);
    const std::uint64_t bit = std::uint64_t{1} << (descriptor % 64);
    readable[word] = bit;
    writable[word] = bit;
    const std::int64_t immediate[2]{};
    Require(select_nid_postfix(descriptor + 1, readable.data(), writable.data(), nullptr, immediate) == static_cast<int>(expectedReadable) + static_cast<int>(expectedWritable));
    Require(((readable[word] & bit) != 0) == expectedReadable && ((writable[word] & bit) != 0) == expectedWritable);
}

static void CheckClosedStreamReadiness(bool net) {
    constexpr short Out = 0x0004;
    constexpr short HangUp = 0x0010;
    constexpr short In = 0x0041;
    const auto check = [net](auto change, short expectedPoll, bool readable) {
        const auto stream = OpenStream(net);
        change(stream);
        CheckReadiness(stream.accepted, expectedPoll, readable, true);
        Close(net, stream.accepted);
        Close(net, stream.client);
        Close(net, stream.listener);
    };
    check([](const auto&) {}, Out, false);
    check([](const auto& stream) { Require(shutdown_nid_postfix(stream.client, 1) == 0); }, In | Out, true);
    check([net](const auto& stream) { Require(Close(net, stream.client) == 0); }, In | Out, true);
    check([](const auto& stream) { Require(send_nid_postfix(stream.client, "x", 1, 0) == 1 && shutdown_nid_postfix(stream.client, 1) == 0); }, In | Out, true);
    check([](const auto& stream) { Require(shutdown_nid_postfix(stream.accepted, 1) == 0); }, Out, false);
    check([](const auto& stream) { Require(shutdown_nid_postfix(stream.accepted, 0) == 0); }, In | Out, true);
    check([](const auto& stream) { Require(shutdown_nid_postfix(stream.accepted, 2) == 0); }, In | HangUp, true);
    check([](const auto& stream) { Require(shutdown_nid_postfix(stream.client, 1) == 0 && shutdown_nid_postfix(stream.accepted, 1) == 0); }, In | HangUp, true);
#ifdef _WIN32
    const int listener = Open(net, 1);
    const int refused = Open(net, 1);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(bind_nid_postfix(listener, address.data(), size) == 0 && getsockname_nid_postfix(listener, address.data(), &size) == 0 && Close(net, listener) == 0);
    Require(Failed(connect_nid_postfix(refused, address.data(), size), 61));
    CheckReadiness(refused, In | HangUp, true, true);
    Require(Close(net, refused) == 0);
#endif
}

static void CheckConnectedDatagramTransfer(bool net) {
    const int receiver = Open(net, 2);
    const int sender = Open(net, 2);
    Require(receiver >= 0 && sender >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0 && size == address.size());
    Require((net ? sceNetConnect(sender, address.data(), size) : connect_nid_postfix(sender, address.data(), size)) == 0);
    char received[4]{};
    Require(send_nid_postfix(sender, "ping", sizeof(received), 0) == sizeof(received));
    Require(recv_nid_postfix(receiver, received, sizeof(received), 0) == sizeof(received));
    Require(std::memcmp(received, "ping", sizeof(received)) == 0);
    Require(Close(net, receiver) == 0 && Close(net, sender) == 0);
}

static void CheckStreamTransfer(bool net) {
    const auto stream = OpenStream(net);
    char received[4]{};
    Require(Failed(send_nid_postfix(stream.client, nullptr, 1, 0), 14));
    Require(Failed(recv_nid_postfix(stream.accepted, nullptr, 1, 0), 14));
    Require(Failed(recv_nid_postfix(stream.accepted, received, sizeof(received), 0x80), 35));
    Require(send_nid_postfix(stream.client, "ping", sizeof(received), 0) == sizeof(received));
    Require(recv_nid_postfix(stream.accepted, received, sizeof(received), 0x40) == sizeof(received));
    Require(std::memcmp(received, "ping", sizeof(received)) == 0);
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
}

static void CheckFileAndMessageCalls(bool net) {
    const auto stream = OpenStream(net, 16, 2);
    char received[8]{};
    Require(write_nid_postfix(stream.client, "ab", 2) == 2 && read_nid_postfix(stream.accepted, received, 2) == 2);
    Require(std::memcmp(received, "ab", 2) == 0);
    Require(sceKernelWrite(stream.client, "cd", 2) == 2 && sceKernelRead(stream.accepted, received, 2) == 2);
    Require(std::memcmp(received, "cd", 2) == 0);
    char head[] = "ef";
    char tail[] = "g";
    const KernelIovec output[] = {{head, 2}, {tail, 1}};
    const KernelIovec input[] = {{received, 1}, {received + 4, 4}};
    Require(writev_nid_postfix(stream.client, output, 2) == 3 && readv_nid_postfix(stream.accepted, input, 2) == 3);
    Require(received[0] == 'e' && std::memcmp(received + 4, "fg", 2) == 0);
    Require(sceKernelWritev(stream.client, output, 2) == 3 && sceKernelReadv(stream.accepted, input, 2) == 3);
    GuestMsghdr sent{nullptr, 0, const_cast<KernelIovec*>(output), 2, nullptr, 0, 0};
    GuestMsghdr message{nullptr, 0, const_cast<KernelIovec*>(input), 2, nullptr, 0, 0};
    std::memset(received, 0, sizeof(received));
    Require(sendmsg_nid_postfix(stream.client, &sent, 0) == 3 && recvmsg_nid_postfix(stream.accepted, &message, 0) == 3);
    Require(received[0] == 'e' && std::memcmp(received + 4, "fg", 2) == 0 && message.flags == 0);
    Require(read_nid_postfix(stream.accepted, received, 0) == 0);
    const KernelIovec unwritable{UnreadablePage(), 3};
    GuestMsghdr refused{nullptr, 0, const_cast<KernelIovec*>(&unwritable), 1, nullptr, 0, 0};
    Require(write_nid_postfix(stream.client, "hij", 3) == 3 && Failed(recvmsg_nid_postfix(stream.accepted, &refused, 0), 14));
    Require(read_nid_postfix(stream.accepted, received, 3) == 3 && std::memcmp(received, "hij", 3) == 0);
    FileStat status{};
    Require(_fstat_nid_postfix(stream.accepted, &status) == 0 && status.st_mode == 0140666 && status.st_size == 0 && status.st_blksize != 0);
    Require(Failed(lseek_nid_postfix(stream.accepted, 0, 1), 29) && Failed(ftruncate_nid_postfix(stream.accepted, 0), 22));
    Require(Failed(fsync_nid_postfix(stream.accepted), 22) && Failed(fdatasync_nid_postfix(stream.accepted), 22));
    Require(Failed(fchmod_nid_postfix(stream.accepted, 0600), 22) && Failed(futimes_nid_postfix(stream.accepted, nullptr), 22));
    Require(Failed(flock_nid_postfix(stream.accepted, 1), 45));
    Require(Failed(recvmsg_nid_postfix(stream.accepted, &message, 0x80), 35));
    Require(shutdown_nid_postfix(stream.client, 1) == 0 && read_nid_postfix(stream.accepted, received, 1) == 0);
    Require(_fstat_nid_postfix(stream.accepted, &status) == 0 && status.st_mode == 0140222);
    Require(_fstat_nid_postfix(stream.client, &status) == 0 && status.st_mode == 0140444);
    Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
    Require(Failed(read_nid_postfix(stream.client, received, 1), 9) && Failed(write_nid_postfix(stream.client, "x", 1), 9));

    const int receiver = Open(net, 2);
    const int sender = Open(net, 2);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::array<unsigned char, 16> source{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0 && bind_nid_postfix(sender, source.data(), source.size()) == 0);
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0 && getsockname_nid_postfix(sender, source.data(), &size) == 0);
    sent.name = address.data();
    sent.nameLength = address.size();
    std::array<unsigned char, 28> from{};
    message = {from.data(), from.size(), nullptr, 0, nullptr, 0, 0};
    Require(recvmsg_nid_postfix(receiver, &message, 0x80) == 0 && message.nameLength == 0);
    for (const bool truncated : {false, true}) {
        const KernelIovec target{received, truncated ? 2u : 4u};
        message = {from.data(), from.size(), const_cast<KernelIovec*>(&target), 1, nullptr, 0, 0};
        Require(sendmsg_nid_postfix(sender, &sent, 0) == 3);
        Require(recvmsg_nid_postfix(receiver, &message, 0) == (truncated ? 2 : 3) && std::memcmp(received, "ef", 2) == 0);
        Require(message.flags == (truncated ? 0x10 : 0) && message.nameLength == source.size());
        Require(std::memcmp(from.data(), source.data(), source.size()) == 0);
    }
    Require(Close(net, sender) == 0 && Close(net, receiver) == 0);
}

int main() {
    for (const bool net : {false, true}) {
        CheckDatagram(net);
        CheckArguments(net);
        CheckStreamWaitAll(net);
        CheckLingerClose(net);
        CheckShutdownPoll(net, 1);
        CheckShutdownPoll(net, 0);
        CheckPollIgnoringEof(net);
        CheckClosedStreamReadiness(net);
        CheckConnectedDatagramTransfer(net);
        CheckStreamTransfer(net);
        CheckFileAndMessageCalls(net);
    }
    CheckFailedShutdown();
    for (const bool net : {false, true}) {
        for (const int family : {2, 28}) {
            for (const std::uint32_t capacity : {0u, 1u, 4u, 15u, 16u, 17u, 27u, 28u, 32u, UINT_MAX}) {
                const auto stream = OpenStream(net, capacity, family);
                Require(Close(net, stream.accepted) == 0 && Close(net, stream.client) == 0 && Close(net, stream.listener) == 0);
            }
        }
    }
    CheckUnknownDescriptor();
    return 0;
}

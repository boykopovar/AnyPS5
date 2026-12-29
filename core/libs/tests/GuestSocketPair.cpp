#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#ifdef _WIN32
#include <winsock2.h>
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <new>
#include <set>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>

static void Require(bool value) { if (!value) std::abort(); }

#ifndef _WIN32
static std::atomic<std::size_t> lastAllocationSize{0};
static std::atomic<std::size_t> failAllocationOfSize{0};
static std::atomic<int> failAllocationAfter{0};
void* operator new(std::size_t bytes) {
    lastAllocationSize = bytes;
    if (bytes != 0 && failAllocationOfSize.load() == bytes && --failAllocationAfter == 0) {
        failAllocationOfSize = 0;
        throw std::bad_alloc();
    }
    if (void* pointer = std::malloc(bytes != 0 ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
#endif

constexpr int Unix = 1;
constexpr int Stream = 1;
constexpr int Datagram = 2;
constexpr int SequencedPacket = 5;
constexpr int CloseOnExec = 0x10000000;
constexpr int NonBlocking = 0x20000000;
constexpr int NoSignal = 0x20000;
constexpr int Peek = 2;
constexpr int DescriptorSetSize = 1024;
constexpr short In = 0x1;
constexpr short Out = 0x4;
constexpr short Hup = 0x10;

static bool Fails(int domain, int type, int protocol, int error) {
    int pair[2] = {-7, -7};
    *__error_nid_postfix() = 0;
    const int result = socketpair_nid_postfix(domain, type, protocol, pair);
    return result == -1 && *__error_nid_postfix() == error && pair[0] == -7 && pair[1] == -7;
}

static bool Readable(int descriptor, short accepted = In) {
    GuestPollDescriptor waited{descriptor, In, 0};
    return poll_nid_postfix(&waited, 1, 2000) == 1 && (waited.revents & accepted) != 0;
}

static bool Exchange(int from, int to, const char* text) {
    char received[32]{};
    const auto length = static_cast<std::uint64_t>(std::strlen(text) + 1);
    if (send_nid_postfix(from, text, length, NoSignal) != static_cast<std::int64_t>(length)) return false;
    if (!Readable(to)) return false;
    if (recv_nid_postfix(to, received, sizeof(received), 0) != static_cast<std::int64_t>(length)) return false;
    return std::strcmp(received, text) == 0;
}

static bool Unnamed(int descriptor, int (APS5_VABI *query)(int, void*, std::uint32_t*)) {
    std::uint8_t name[28];
    std::memset(name, 0xaa, sizeof(name));
    std::uint32_t length = sizeof(name);
    if (query(descriptor, name, &length) != 0 || length != 16 || name[0] != 16 || name[1] != 1 || name[16] != 0xaa) return false;
    length = 4;
    std::memset(name, 0xaa, sizeof(name));
    return query(descriptor, name, &length) == 0 && length == 4 && name[0] == 16 && name[1] == 1 && name[4] == 0xaa;
}

static bool NotConnected(int descriptor) {
    std::uint8_t name[16];
    std::memset(name, 0xaa, sizeof(name));
    std::uint32_t length = sizeof(name);
    *__error_nid_postfix() = 0;
    return getpeername_nid_postfix(descriptor, name, &length) == -1 && *__error_nid_postfix() == 57 && length == sizeof(name) && name[0] == 0xaa;
}

static bool ReceiveFaults(int descriptor, GuestMsghdr* message) {
    *__error_nid_postfix() = 0;
    return recvmsg_nid_postfix(descriptor, message, 0) == -1 && *__error_nid_postfix() == 14;
}

static bool Queue(int descriptor, int receiver, const char* text) {
    const auto length = static_cast<std::int64_t>(std::strlen(text));
    return send_nid_postfix(descriptor, text, static_cast<std::uint64_t>(length), 0) == length && Readable(receiver);
}

static void CheckSendControlFaults() {
    constexpr std::size_t page = 0x4000;
    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, page * 2, 3, 0) == 0 && memory != nullptr);
    auto* readable = static_cast<char*>(memory);
    auto* inaccessible = readable + page;
    Require(sceKernelMprotect(inaccessible, page, 0) == 0);
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    char data[4] = {'a', 'b', 'c', 'd'};
    KernelIovec good{data, sizeof(data)};
    const auto fails = [&](void* control, std::uint32_t length, int error) {
        GuestMsghdr message{nullptr, 0, &good, 1, control, length, 0};
        *__error_nid_postfix() = 0;
        return sendmsg_nid_postfix(pair[0], &message, 0) == -1 && *__error_nid_postfix() == error;
    };
    Require(fails(reinterpret_cast<void*>(0x1000), 24, 14));
    Require(fails(inaccessible, 24, 14));
    Require(fails(inaccessible + page - 8, 24, 14));
    Require(fails(reinterpret_cast<void*>(0x1000), 8, 22));
    Require(fails(readable, 2049, 22));
    Require(fails(readable, 11, 22));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(sceKernelMprotect(memory, page * 2, 3) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), page * 2) == 0);
}

static void CheckReceiveMessageFaults() {
    constexpr std::size_t page = 0x4000;
    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, page * 3, 3, 0) == 0 && memory != nullptr);
    auto* writable = static_cast<char*>(memory);
    auto* readOnly = writable + page;
    auto* inaccessible = writable + 2 * page;
    char data[16]{};
    KernelIovec good{data, sizeof(data)};
    auto* readOnlyMessage = reinterpret_cast<GuestMsghdr*>(readOnly);
    *readOnlyMessage = {nullptr, 0, &good, 1, nullptr, 0, -1};
    auto* readOnlyVector = reinterpret_cast<KernelIovec*>(readOnly + 64);
    *readOnlyVector = {data, sizeof(data)};
    Require(sceKernelMprotect(readOnly, page, 1) == 0 && sceKernelMprotect(inaccessible, page, 0) == 0);
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);

    Require(Queue(pair[0], pair[1], "x"));
    Require(ReceiveFaults(pair[1], reinterpret_cast<GuestMsghdr*>(0x1000)));
    Require(ReceiveFaults(pair[1], reinterpret_cast<GuestMsghdr*>(inaccessible)));
    GuestMsghdr message{nullptr, 0, reinterpret_cast<KernelIovec*>(0x1000), 1, nullptr, 0, -1};
    Require(ReceiveFaults(pair[1], &message));
    message.iov = reinterpret_cast<KernelIovec*>(inaccessible);
    Require(ReceiveFaults(pair[1], &message));
    char peeked[4]{};
    Require(recv_nid_postfix(pair[1], peeked, sizeof(peeked), Peek) == 1 && peeked[0] == 'x');

    KernelIovec vector{reinterpret_cast<void*>(0x1000), sizeof(data)};
    message = {nullptr, 0, &vector, 1, nullptr, 0, -1};
    Require(ReceiveFaults(pair[1], &message));
    vector.base = inaccessible;
    Require(Queue(pair[0], pair[1], "x") && ReceiveFaults(pair[1], &message));
    vector.base = readOnly + 128;
    Require(Queue(pair[0], pair[1], "x") && ReceiveFaults(pair[1], &message));
    message = {reinterpret_cast<void*>(0x1000), 16, &good, 1, nullptr, 0, -1};
    Require(Queue(pair[0], pair[1], "x") && ReceiveFaults(pair[1], &message));
    message.name = readOnly + 128;
    Require(Queue(pair[0], pair[1], "x") && ReceiveFaults(pair[1], &message));
    Require(Queue(pair[0], pair[1], "x") && ReceiveFaults(pair[1], readOnlyMessage));
    Require(fcntl_nid_postfix(pair[1], 4, 4) == 0);
    Require(recv_nid_postfix(pair[1], peeked, sizeof(peeked), 0) == -1 && *__error_nid_postfix() == 35);
    Require(fcntl_nid_postfix(pair[1], 4, 0) == 0);

    std::uint8_t name[32];
    std::memset(name, 0xa5, sizeof(name));
    vector = {writable, 1u << 20};
    message = {name, UINT32_MAX, &vector, 1, nullptr, 7, -1};
    Require(Queue(pair[0], pair[1], "abcd") && recvmsg_nid_postfix(pair[1], &message, 0) == 4);
    Require(std::memcmp(writable, "abcd", 4) == 0 && message.flags == 0 && message.controlLength == 0);
    Require(message.nameLength == 16 && name[0] == 16 && name[1] == Unix && name[16] == 0xa5);
    KernelIovec vectors[2]{{writable, 2}, {inaccessible, 16}};
    message = {nullptr, 0, vectors, 2, nullptr, 0, -1};
    Require(Queue(pair[0], pair[1], "ef") && recvmsg_nid_postfix(pair[1], &message, 0) == 2 && std::memcmp(writable, "ef", 2) == 0);
    message = {readOnly + 128, 0, readOnlyVector, 1, nullptr, 0, -1};
    Require(Queue(pair[0], pair[1], "gh") && recvmsg_nid_postfix(pair[1], &message, 0) == 2);
    Require(std::memcmp(data, "gh", 2) == 0 && message.nameLength == 0);
    message = {nullptr, 0, &good, 1, nullptr, 0, -1};
    for (const int flag : {1, 4, 0x100, 0x40000, -1, Peek | 1, 0x80 | 4}) {
        *__error_nid_postfix() = 0;
        Require(recvmsg_nid_postfix(pair[1], &message, flag) == -1 && *__error_nid_postfix() == 45);
    }
    message = {nullptr, 0, &good, 1, nullptr, 0, 0};
    for (const int flag : {1, -1, Peek | 1, NoSignal | 1}) {
        *__error_nid_postfix() = 0;
        Require(sendmsg_nid_postfix(pair[0], &message, flag) == -1 && *__error_nid_postfix() == 45);
    }

    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(Queue(pair[0], pair[1], "abc"));
    vector = {inaccessible, sizeof(data)};
    message = {nullptr, 0, &vector, 1, nullptr, 0, -1};
    Require(ReceiveFaults(pair[1], &message));
    char kept[8]{};
    Require(recv_nid_postfix(pair[1], kept, sizeof(kept), Peek | 0x80) == 3);
    vector.base = readOnly + 128;
    Require(ReceiveFaults(pair[1], &message));
    *__error_nid_postfix() = 0;
    Require(recvmsg_nid_postfix(pair[1], &message, 0x40) == -1 && *__error_nid_postfix() == 14);
    KernelIovec split[2]{{inaccessible, 0}, {kept, sizeof(kept)}};
    GuestMsghdr skipped{nullptr, 0, split, 2, nullptr, 0, -1};
    Require(recvmsg_nid_postfix(pair[1], &skipped, 0x80) == 3 && std::memcmp(kept, "abc", 3) == 0);
    Require(close_nid_postfix(pair[0]) == 0);
    Require(recvmsg_nid_postfix(pair[1], &message, 0) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(sceKernelMprotect(memory, page * 3, 3) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), page * 3) == 0);
}

static bool SendFaults(int descriptor, const GuestMsghdr* message) {
    *__error_nid_postfix() = 0;
    return sendmsg_nid_postfix(descriptor, message, 0) == -1 && *__error_nid_postfix() == 14;
}

static void CheckSendMessageFaults() {
    constexpr std::size_t page = 0x4000;
    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, page * 3, 3, 0) == 0 && memory != nullptr);
    auto* writable = static_cast<char*>(memory);
    auto* readOnly = writable + page;
    auto* inaccessible = writable + 2 * page;
    std::memcpy(readOnly, "ro", 2);
    auto* readOnlyVector = reinterpret_cast<KernelIovec*>(readOnly + 64);
    *readOnlyVector = {readOnly, 2};
    auto* readOnlyMessage = reinterpret_cast<GuestMsghdr*>(readOnly + 128);
    *readOnlyMessage = {nullptr, 0, readOnlyVector, 1, nullptr, 0, 0};
    char data[4] = {'a', 'b', 'c', 'd'};
    KernelIovec good{data, sizeof(data)};
    Require(sceKernelMprotect(readOnly, page, 1) == 0 && sceKernelMprotect(inaccessible, page, 0) == 0);
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);

    Require(SendFaults(pair[0], reinterpret_cast<GuestMsghdr*>(0x1000)));
    Require(SendFaults(pair[0], reinterpret_cast<GuestMsghdr*>(inaccessible)));
    GuestMsghdr message{nullptr, 0, reinterpret_cast<KernelIovec*>(0x1000), 1, nullptr, 0, 0};
    Require(SendFaults(pair[0], &message));
    message.iov = reinterpret_cast<KernelIovec*>(inaccessible);
    Require(SendFaults(pair[0], &message));
    KernelIovec vector{reinterpret_cast<void*>(0x1000), sizeof(data)};
    message.iov = &vector;
    Require(SendFaults(pair[0], &message));
    vector.base = inaccessible;
    Require(SendFaults(pair[0], &message));
    KernelIovec second[2] = {good, {inaccessible, 2}};
    message.iov = second;
    message.iovLength = 2;
    Require(SendFaults(pair[0], &message));
    message = {reinterpret_cast<void*>(0x1000), 16, &good, 1, nullptr, 0, 0};
    Require(SendFaults(pair[0], &message));
    message = {inaccessible, 16, &good, 1, nullptr, 0, 0};
    Require(SendFaults(pair[0], &message));
    message = {nullptr, 0, &vector, 1, nullptr, 0, 0};
    *__error_nid_postfix() = 0;
    Require(sendmsg_nid_postfix(-1, &message, 0) == -1 && *__error_nid_postfix() == 9);
    char peeked[4]{};
    Require(fcntl_nid_postfix(pair[1], 4, 4) == 0);
    *__error_nid_postfix() = 0;
    Require(recv_nid_postfix(pair[1], peeked, sizeof(peeked), 0) == -1 && *__error_nid_postfix() == 35);
    Require(fcntl_nid_postfix(pair[1], 4, 0) == 0);

    Require(sendmsg_nid_postfix(pair[0], readOnlyMessage, 0) == 2);
    Require(recv_nid_postfix(pair[1], peeked, sizeof(peeked), 0) == 2 && std::memcmp(peeked, "ro", 2) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(sceKernelMprotect(memory, page * 3, 3) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), page * 3) == 0);
}

static bool FailsWith(std::int64_t result, int error) {
    return result == -1 && *__error_nid_postfix() == error;
}

static void CheckAddressOnPairEnd() {
    const std::uint8_t inet[16] = {16, 2, 0x1f, 0x90, 127, 0, 0, 1};
    int pair[2] = {-1, -1};
    char received[16]{};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(FailsWith(connect_nid_postfix(pair[0], inet, sizeof(inet)), 56));
    Require(FailsWith(connect_nid_postfix(pair[0], inet, 1), 22));
    Require(FailsWith(bind_nid_postfix(pair[0], inet, sizeof(inet)), 47));
    Require(sendto_nid_postfix(pair[0], "to", 2, NoSignal, inet, sizeof(inet)) == 2 && Readable(pair[1]));
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 2 && std::memcmp(received, "to", 2) == 0);
    Require(shutdown_nid_postfix(pair[0], 2) == 0);
    Require(FailsWith(connect_nid_postfix(pair[0], inet, sizeof(inet)), 56));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(FailsWith(connect_nid_postfix(pair[0], inet, sizeof(inet)), 47));
    std::int64_t sent = 0;
    for (int i = 0; i < 100 && sent >= 0; ++i) sent = sendto_nid_postfix(pair[0], "x", 1, NoSignal, inet, sizeof(inet));
    Require(FailsWith(sent, 32));
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(FailsWith(sendto_nid_postfix(pair[0], "to", 2, 0, inet, sizeof(inet)), 56));
    GuestMsghdr message{const_cast<std::uint8_t*>(inet), static_cast<std::uint32_t>(sizeof(inet)), nullptr, 0, nullptr, 0, 0};
    Require(FailsWith(sendmsg_nid_postfix(pair[0], &message, 0), 56));
    Require(Exchange(pair[0], pair[1], "still paired"));
    Require(FailsWith(bind_nid_postfix(pair[0], inet, sizeof(inet)), 47));
    Require(shutdown_nid_postfix(pair[0], 1) == 0);
    Require(FailsWith(send_nid_postfix(pair[0], "x", 1, NoSignal), 32));
    Require(FailsWith(sendto_nid_postfix(pair[0], "x", 1, NoSignal, inet, sizeof(inet)), 32));
    Require(close_nid_postfix(pair[1]) == 0);
    Require(FailsWith(sendto_nid_postfix(pair[0], "x", 1, NoSignal, inet, sizeof(inet)), 32));
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(FailsWith(connect_nid_postfix(pair[0], inet, sizeof(inet)), 56));
    Require(sendto_nid_postfix(pair[0], "to", 2, NoSignal, inet, sizeof(inet)) == 2 && Readable(pair[1]));
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 2 && std::memcmp(received, "to", 2) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(FailsWith(sendto_nid_postfix(pair[0], "x", 1, NoSignal, inet, sizeof(inet)), 32));
    Require(close_nid_postfix(pair[0]) == 0);
}

#ifndef _WIN32
static void CheckFullDatagramReceiver(int type) {
    constexpr int SolSocket = 0xffff;
    constexpr int SendTimeout = 0x1005;
    constexpr int NoBuffers = 55;
    struct {
        std::int64_t seconds;
        std::int64_t microseconds;
    } timeout{0, 300000};
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, type, 0, pair) == 0);
    Require(setsockopt_nid_postfix(pair[0], SolSocket, SendTimeout, &timeout, sizeof(timeout)) == 0);
    int queued = 0;
    std::int64_t sent = 0;
    while (queued < 100000 && (sent = send_nid_postfix(pair[0], "d", 1, 0)) == 1) ++queued;
    Require(queued > 0 && sent == -1 && *__error_nid_postfix() == NoBuffers);
    Require(sendto_nid_postfix(pair[0], "d", 1, 0, nullptr, 0) == -1 && *__error_nid_postfix() == NoBuffers);
    Require(write_nid_postfix(pair[0], "d", 1) == -1 && *__error_nid_postfix() == NoBuffers);
    Require(send_nid_postfix(pair[0], "d", 1, 0x80) == -1 && *__error_nid_postfix() == NoBuffers);
    char datagram[4]{};
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 1 && datagram[0] == 'd');
    Require(send_nid_postfix(pair[0], "d", 1, 0) == 1);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}
#endif

static void CheckRecordOverSendBuffer(int type, int sendBuffer) {
    constexpr int SolSocket = 0xffff;
    constexpr int SendBuffer = 0x1001;
    constexpr int MessageTooLong = 40;
    static char record[0x8000];
    static char received[0x8000];
    std::memset(record, 'r', sizeof(record));
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, type, 0, pair) == 0);
    int size = 0;
    std::uint32_t sizeLength = sizeof(size);
    Require(getsockopt_nid_postfix(pair[0], SolSocket, SendBuffer, &size, &sizeLength) == 0 && size == sendBuffer);
    const auto over = static_cast<std::uint64_t>(sendBuffer) + 1;
    Require(FailsWith(send_nid_postfix(pair[0], record, over, NoSignal), MessageTooLong));
    Require(FailsWith(sendto_nid_postfix(pair[0], record, over, NoSignal, nullptr, 0), MessageTooLong));
    KernelIovec pieces[2]{{record, 1}, {record + 1, static_cast<std::size_t>(sendBuffer)}};
    GuestMsghdr message{nullptr, 0, pieces, 2, nullptr, 0, 0};
    Require(FailsWith(sendmsg_nid_postfix(pair[0], &message, NoSignal), MessageTooLong));
    Require(FailsWith(write_nid_postfix(pair[0], record, over), MessageTooLong));
    Require(FailsWith(send_nid_postfix(pair[0], nullptr, over, NoSignal), MessageTooLong));
    GuestPollDescriptor waited{pair[1], In, 0};
    Require(poll_nid_postfix(&waited, 1, 0) == 0);
    Require(send_nid_postfix(pair[0], record, static_cast<std::uint64_t>(sendBuffer), NoSignal) == sendBuffer && Readable(pair[1]));
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == sendBuffer);
    const int larger = sendBuffer * 2;
    Require(setsockopt_nid_postfix(pair[0], SolSocket, SendBuffer, &larger, sizeof(larger)) == 0);
    Require(send_nid_postfix(pair[0], record, over, NoSignal) == static_cast<std::int64_t>(over) && Readable(pair[1]));
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == static_cast<std::int64_t>(over));
    Require(std::memcmp(received, record, static_cast<std::size_t>(over)) == 0);
    Require(FailsWith(send_nid_postfix(pair[0], record, static_cast<std::uint64_t>(larger) + 1, NoSignal), MessageTooLong));
    Require(FailsWith(send_nid_postfix(pair[1], record, over, NoSignal), MessageTooLong));
    Require(shutdown_nid_postfix(pair[0], 1) == 0);
    Require(FailsWith(send_nid_postfix(pair[0], record, static_cast<std::uint64_t>(larger) + 1, NoSignal), 32));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}

static bool BlockSize(int descriptor, std::uint32_t expected) {
    FileStat status{};
    return fstat_nid_disambig1_nid_postfix(descriptor, &status) == 0 && status.st_blksize == expected;
}

static void CheckStatBlockSize() {
    constexpr int SolSocket = 0xffff;
    constexpr int SendBuffer = 0x1001;
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(BlockSize(pair[0], 8192) && BlockSize(pair[1], 8192));
    const int resized = 5000;
    Require(setsockopt_nid_postfix(pair[0], SolSocket, SendBuffer, &resized, sizeof(resized)) == 0);
    Require(BlockSize(pair[0], 5000) && BlockSize(pair[1], 8192));
    FileStat status{};
    Require(sceKernelFstat(pair[0], &status) == 0 && status.st_blksize == 5000);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(BlockSize(pair[0], 2048) && BlockSize(pair[1], 2048));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    const int tcp = socket_nid_postfix(2, Stream, 0);
    Require(tcp >= 0 && BlockSize(tcp, 32768) && close_nid_postfix(tcp) == 0);
    const int udp = socket_nid_postfix(2, Datagram, 0);
    Require(udp >= 0 && BlockSize(udp, 9216) && close_nid_postfix(udp) == 0);
}

static std::int64_t ReceiveWhileBlocked(int descriptor, std::atomic<bool>& done, const std::function<void()>& release, bool control = false) {
    std::int64_t result = -2;
    std::thread reader([&] {
        char record[16]{};
        if (control) {
            alignas(8) unsigned char rights[64]{};
            KernelIovec vector{record, sizeof(record)};
            GuestMsghdr message{nullptr, 0, &vector, 1, rights, sizeof(rights), 0};
            result = recvmsg_nid_postfix(descriptor, &message, 0);
        } else {
            result = recv_nid_postfix(descriptor, record, sizeof(record), 0);
        }
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool blocked = !done;
    release();
    reader.join();
    return blocked ? result : -3;
}

#ifdef _WIN32
static bool EndsAfter(int descriptor, const char* text) {
    char received[32]{};
    const auto length = static_cast<std::int64_t>(std::strlen(text));
    return Readable(descriptor) && recv_nid_postfix(descriptor, received, sizeof(received), 0) == length &&
        std::memcmp(received, text, static_cast<std::size_t>(length)) == 0 &&
        Readable(descriptor, In | Hup) && recv_nid_postfix(descriptor, received, sizeof(received), 0) == 0;
}

static void CheckStreamClosedWithUnreadData() {
    constexpr int DontWait = 0x80;
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "request", 7, NoSignal) == 7 && Readable(pair[1]));
    Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(EndsAfter(pair[0], "reply"));
    Require(FailsWith(send_nid_postfix(pair[0], "x", 1, NoSignal), 32));
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    {
        std::shared_ptr<void> owner;
        std::uintptr_t native = 0;
        Require(KernelLookupSocketNative_nid_no_patch(pair[0], &owner, &native));
        Require(::send(static_cast<SOCKET>(native), "request", 7, 0) == 7 && Readable(pair[1]));
    }
    Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(EndsAfter(pair[0], "reply"));
    Require(close_nid_postfix(pair[0]) == 0);

    const std::vector<char> block(65536, 'q');
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    std::int64_t queued = 0;
    std::int64_t sent = 0;
    while ((sent = send_nid_postfix(pair[0], block.data(), block.size(), NoSignal | DontWait)) > 0) queued += sent;
    Require(FailsWith(sent, 35) && queued > 0);
    Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(EndsAfter(pair[0], "reply"));
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    std::atomic<bool> done{false};
    bool refused = false;
    std::thread writer([&] {
        std::int64_t written = 0;
        do written = send_nid_postfix(pair[0], block.data(), block.size(), NoSignal);
        while (written > 0);
        refused = FailsWith(written, 32);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!done);
    Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
    Require(close_nid_postfix(pair[1]) == 0);
    writer.join();
    Require(refused);
    Require(EndsAfter(pair[0], "reply"));
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    done = false;
    refused = false;
    std::thread filler([&] {
        std::int64_t written = 0;
        do written = send_nid_postfix(pair[0], block.data(), block.size(), NoSignal);
        while (written > 0);
        refused = FailsWith(written, 32);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::atomic<bool> passed{false};
    bool passRefused = false;
    std::thread passer([&] {
        std::uint32_t control[6]{20, 0xffff, 1, 0, static_cast<std::uint32_t>(pair[0]), 0};
        char byte = 'p';
        KernelIovec part{&byte, 1};
        const GuestMsghdr message{nullptr, 0, &part, 1, control, sizeof(control), 0};
        passRefused = FailsWith(sendmsg_nid_postfix(pair[0], &message, NoSignal), 32);
        passed = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!done && !passed);
    Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
    Require(close_nid_postfix(pair[1]) == 0);
    filler.join();
    passer.join();
    Require(refused && passRefused);
    Require(EndsAfter(pair[0], "reply"));
    Require(close_nid_postfix(pair[0]) == 0);

    const std::vector<char> large(1 << 20, 'q');
    for (int round = 0; round < 10; ++round) {
        constexpr int Writers = 8;
        Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
        while (send_nid_postfix(pair[0], block.data(), block.size(), NoSignal | DontWait) > 0) {}
        std::atomic<int> entered{0};
        std::atomic<int> finished{0};
        std::atomic<int> refusals{0};
        std::vector<std::thread> writers;
        for (int index = 0; index < Writers; ++index) writers.emplace_back([&] {
            ++entered;
            std::int64_t written = 0;
            while ((written = send_nid_postfix(pair[0], large.data(), large.size(), NoSignal)) > 0) ++finished;
            if (FailsWith(written, 32)) ++refusals;
        });
        while (entered != Writers) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Require(send_nid_postfix(pair[1], "reply", 5, NoSignal) == 5);
        const int finishedBefore = finished;
        Require(close_nid_postfix(pair[1]) == 0);
        for (auto& writer : writers) writer.join();
        Require(refusals == Writers && finished <= finishedBefore + 1);
        Require(EndsAfter(pair[0], "reply"));
        Require(close_nid_postfix(pair[0]) == 0);
    }

    for (int round = 0; round < 50; ++round) {
        Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
        std::atomic<bool> writing{false};
        refused = false;
        std::thread racer([&] {
            std::int64_t written = 0;
            do {
                written = send_nid_postfix(pair[0], block.data(), 100, NoSignal);
                writing = true;
            } while (written > 0);
            refused = FailsWith(written, 32);
        });
        while (!writing) std::this_thread::yield();
        const std::int64_t replied = send_nid_postfix(pair[1], "reply", 5, NoSignal);
        const int closed = close_nid_postfix(pair[1]);
        racer.join();
        Require(replied == 5 && closed == 0 && refused);
        Require(EndsAfter(pair[0], "reply"));
        Require(close_nid_postfix(pair[0]) == 0);
    }
}
#endif

static void CheckSequencedPacketEnds() {
    constexpr int DontWait = 0x80;
    int pair[2] = {-1, -1};
    char received[16]{};
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "last", 4, NoSignal) == 4 && Readable(pair[1]));
    Require(close_nid_postfix(pair[0]) == 0);
    GuestPollDescriptor ended{pair[1], In, 0};
    Require(poll_nid_postfix(&ended, 1, 0) == 1 && (ended.revents & In) != 0 && (ended.revents & Hup) != 0);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 4 && std::memcmp(received, "last", 4) == 0);
    ended.revents = 0;
    Require(poll_nid_postfix(&ended, 1, 0) == 1 && (ended.revents & In) != 0 && (ended.revents & Hup) != 0);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), DontWait) == 0);
    Require(FailsWith(send_nid_postfix(pair[1], "x", 1, NoSignal), 32));
    Require(close_nid_postfix(pair[1]) == 0);

    std::atomic<bool> done{false};
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(ReceiveWhileBlocked(pair[1], done, [&] { Require(close_nid_postfix(pair[0]) == 0); }) == 0);
    Require(close_nid_postfix(pair[1]) == 0);

    done = false;
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(ReceiveWhileBlocked(pair[1], done, [&] { Require(shutdown_nid_postfix(pair[0], 1) == 0); }) == 0);
    Require(Readable(pair[1]) && recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    Require(FailsWith(send_nid_postfix(pair[0], "x", 1, NoSignal), 32));
    Require(Exchange(pair[1], pair[0], "reply"));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    done = false;
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(ReceiveWhileBlocked(pair[1], done, [&] { Require(shutdown_nid_postfix(pair[0], 1) == 0); }, true) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}

#if defined(_WIN32) || defined(__APPLE__)
static bool WaitFor(const std::atomic<int>& count, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (count < expected && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return count >= expected;
}

static bool TryHeldSequencedEndClose(bool replace) {
    constexpr std::uint32_t RecordSize = 1000;
    constexpr int Again = 35;
    constexpr int BadDescriptor = 9;
    constexpr int BrokenPipe = 32;
    static char record[RecordSize];
    std::memset(record, 'h', sizeof(record));
    int pair[2] = {-1, -1};
    int spare[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, SequencedPacket | NonBlocking, 0, pair) == 0);
    if (replace) Require(socketpair_nid_postfix(Unix, SequencedPacket | NonBlocking, 0, spare) == 0);
    for (const int end : pair) {
        while (send_nid_postfix(end, record, RecordSize, NoSignal) == RecordSize) {}
        Require(*__error_nid_postfix() == Again && fcntl_nid_postfix(end, 4, 0) == 0);
    }
    std::atomic<int> started{0};
    std::atomic<int> finished{0};
    std::atomic<int> holderFinished{0};
    std::atomic<bool> firstClosed{false};
    std::atomic<bool> holderAfterFirstClose{false};
    std::array<std::int64_t, 3> results{-2, -2, -2};
    std::array<int, 3> errors{0, 0, 0};
    std::array<std::thread, 3> senders;
    for (std::size_t index = 0; index < senders.size(); ++index) {
        senders[index] = std::thread([&, index] {
            const int end = index == 2 ? pair[1] : pair[0];
            ++started;
            results[index] = send_nid_postfix(end, record, RecordSize, NoSignal);
            errors[index] = *__error_nid_postfix();
            if (index == 2) holderAfterFirstClose = firstClosed.load();
            ++(index == 2 ? holderFinished : finished);
        });
    }
    Require(WaitFor(started, 3));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(finished == 0 && holderFinished == 0);
    if (replace) Require(dup2_nid_postfix(spare[0], pair[1]) == pair[1]);
    else Require(close_nid_postfix(pair[1]) == 0);
    Require(WaitFor(finished, 2));
    for (std::size_t index = 0; index < 2; ++index) {
        senders[index].join();
        Require(results[index] == -1 && errors[index] == BrokenPipe);
    }
    if (replace) Require(close_nid_postfix(pair[1]) == 0 && close_nid_postfix(spare[1]) == 0);
    firstClosed = true;
    Require(close_nid_postfix(pair[0]) == 0);
    Require(WaitFor(holderFinished, 1));
    senders[2].join();
    if (replace) Require(close_nid_postfix(spare[0]) == 0);
    if (results[2] == -1 && errors[2] == BrokenPipe) {
        Require(holderAfterFirstClose);
        return true;
    }
    Require(replace ? results[2] == RecordSize || (results[2] == -1 && errors[2] == BadDescriptor) : results[2] == -1 && errors[2] == BadDescriptor);
    return false;
}

static void CheckHeldSequencedEndClose(bool replace) {
    for (int attempt = 0; attempt < 20; ++attempt)
        if (TryHeldSequencedEndClose(replace)) return;
    Require(false);
}

static bool TryEndAfterBlockedSend() {
    constexpr std::uint32_t RecordSize = 1000;
    constexpr int Again = 35;
    constexpr int BadDescriptor = 9;
    constexpr int SocketLevel = 0xffff;
    constexpr int Rights = 1;
    static char record[RecordSize];
    static char received[RecordSize + 1];
    std::memset(record, 'f', sizeof(record));
    int pair[2] = {-1, -1};
    int spare[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, SequencedPacket | NonBlocking, 0, pair) == 0);
    Require(socketpair_nid_postfix(Unix, Stream, 0, spare) == 0);
    std::uint32_t filled = 0;
    while (send_nid_postfix(pair[0], record, RecordSize, NoSignal) == RecordSize) ++filled;
    Require(filled > 0 && *__error_nid_postfix() == Again);
    alignas(8) unsigned char control[24]{};
    const std::uint32_t controlLength = 20;
    std::memcpy(control, &controlLength, sizeof(controlLength));
    std::memcpy(control + 4, &SocketLevel, sizeof(SocketLevel));
    std::memcpy(control + 8, &Rights, sizeof(Rights));
    std::memcpy(control + 16, &spare[0], sizeof(spare[0]));
    KernelIovec vector{record, RecordSize};
    GuestMsghdr message{nullptr, 0, &vector, 1, control, sizeof(control), 0};
    Require(FailsWith(sendmsg_nid_postfix(pair[0], &message, NoSignal), Again));
    Require(close_nid_postfix(spare[0]) == 0 && close_nid_postfix(spare[1]) == 0);
    Require(fcntl_nid_postfix(pair[0], 4, 0) == 0 && fcntl_nid_postfix(pair[1], 4, 0) == 0);
    std::memset(record, 'z', sizeof(record));
    std::atomic<bool> done{false};
    std::int64_t blockedResult = -2;
    int blockedError = 0;
    std::thread sender([&] {
        blockedResult = send_nid_postfix(pair[0], record, RecordSize, NoSignal);
        blockedError = *__error_nid_postfix();
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!done);
    Require(close_nid_postfix(pair[0]) == 0);
    GuestPollDescriptor waited{pair[1], In, 0};
    Require(poll_nid_postfix(&waited, 1, 0) == 1 && (waited.revents & In) != 0);
    const bool hungUp = (waited.revents & Hup) != 0;
    for (std::uint32_t index = 0; index < filled; ++index) Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == RecordSize && received[0] == 'f');
    const auto last = recv_nid_postfix(pair[1], received, sizeof(received), 0);
    sender.join();
    const bool held = blockedResult == RecordSize;
    if (held) {
        Require(!hungUp && last == RecordSize && received[0] == 'z' && received[RecordSize - 1] == 'z');
        Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    } else {
        Require(blockedResult == -1 && blockedError == BadDescriptor && last == 0);
    }
    waited.revents = 0;
    Require(poll_nid_postfix(&waited, 1, 0) == 1 && (waited.revents & Hup) != 0);
    Require(close_nid_postfix(pair[1]) == 0);
    return held;
}

static void CheckEndAfterBlockedSend() {
    for (int attempt = 0; attempt < 20; ++attempt)
        if (TryEndAfterBlockedSend()) return;
    Require(false);
}
#endif

static void CheckSequencedPacketFlow() {
    constexpr std::uint32_t RecordSize = 1000;
    constexpr std::array<std::uint32_t, 6> Sizes{5, 700, 2000, 37, 5000, 9};
    constexpr int SolSocket = 0xffff;
    constexpr int SendBuffer = 0x1001;
    constexpr int ReceiveBuffer = 0x1002;
    constexpr int Capacity = 65536;
    constexpr int SmallReceiveBuffer = 2048;
    constexpr int Again = 35;
    static char record[5000];
    static char received[5001];
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, SequencedPacket | NonBlocking, 0, pair) == 0);
    Require(setsockopt_nid_postfix(pair[0], SolSocket, SendBuffer, &Capacity, sizeof(Capacity)) == 0);
    Require(setsockopt_nid_postfix(pair[1], SolSocket, ReceiveBuffer, &SmallReceiveBuffer, sizeof(SmallReceiveBuffer)) == 0);
    std::uint32_t sent = 0;
    std::uint64_t queued = 0;
    std::int64_t result = 0;
    while (sent < 100000) {
        const std::uint32_t size = Sizes[sent % Sizes.size()];
        std::memset(record, static_cast<int>('a' + sent % 26), size);
        std::memcpy(record, &sent, sizeof(sent));
        if ((result = send_nid_postfix(pair[0], record, size, NoSignal)) != size) break;
        queued += size;
        ++sent;
    }
    Require(sent > Sizes.size() && result == -1 && *__error_nid_postfix() == Again);
#ifdef _WIN32
    Require(queued >= Capacity && queued - Sizes[(sent - 1) % Sizes.size()] < Capacity);
#endif
    for (std::uint32_t index = 0; index < sent; ++index) {
        const std::uint32_t size = Sizes[index % Sizes.size()];
        Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == size);
        std::uint32_t stamp = 0;
        std::memcpy(&stamp, received, sizeof(stamp));
        Require(stamp == index && received[size - 1] == static_cast<char>('a' + index % 26));
    }
    Require(FailsWith(recv_nid_postfix(pair[1], received, sizeof(received), 0), Again));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, SequencedPacket | NonBlocking, 0, pair) == 0);
    std::memset(record, 'y', RecordSize);
    std::uint32_t filled = 0;
    while (send_nid_postfix(pair[0], record, RecordSize, NoSignal) == RecordSize) ++filled;
    Require(filled > 0 && *__error_nid_postfix() == Again);
    Require(fcntl_nid_postfix(pair[0], 4, 0) == 0 && fcntl_nid_postfix(pair[1], 4, 0) == 0);
    std::atomic<bool> done{false};
    std::int64_t blockedResult = -2;
    std::memset(record, 'z', sizeof(record));
    std::thread sender([&] {
        blockedResult = send_nid_postfix(pair[0], record, RecordSize, NoSignal);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool blocked = !done;
    for (std::uint32_t index = 0; index < filled; ++index) Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == RecordSize);
    sender.join();
    Require(blocked && blockedResult == RecordSize);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == RecordSize && received[0] == 'z' && received[RecordSize - 1] == 'z');
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

#if defined(_WIN32) || defined(__APPLE__)
    CheckHeldSequencedEndClose(false);
    CheckHeldSequencedEndClose(true);
    CheckEndAfterBlockedSend();
#endif
}

#ifdef _WIN32
static void BlockSenders() {
    static const std::vector<char> block(1 << 16, 'q');
    static std::array<std::atomic<int>, 2> sent{};
    static std::atomic<int> failed{0};
    for (int blocked : {0, 1}) {
        int pair[2] = {-1, -1};
        Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
        std::thread([descriptor = pair[blocked], blocked] {
            while (send_nid_postfix(descriptor, block.data(), block.size(), NoSignal) > 0) ++sent[blocked];
            ++failed;
        }).detach();
    }
    int before[2] = {0, 0};
    while (failed == 0 && (before[0] == 0 || before[1] == 0 || before[0] != sent[0] || before[1] != sent[1])) {
        before[0] = sent[0];
        before[1] = sent[1];
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    Require(failed == 0);
}
#endif

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "sendmsg-memory") == 0) {
        CheckSendMessageFaults();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "sendmsg-control") == 0) {
        CheckSendControlFaults();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "recvmsg-memory") == 0) {
        CheckReceiveMessageFaults();
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "close-unread") == 0) {
        CheckStreamClosedWithUnreadData();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "exit-blocked-send") == 0) {
        BlockSenders();
        exit_nid_postfix(0);
    }
    if (argc == 2 && std::strcmp(argv[1], "host-exit-blocked-send") == 0) {
        BlockSenders();
        std::exit(0);
    }
#endif
    Require(argc == 1);
    *__error_nid_postfix() = 0;
    Require(sockatmark_nid_postfix(-1) == -1 && *__error_nid_postfix() == 9);
    *__error_nid_postfix() = 0;
    Require(sockatmark_nid_postfix(1) == -1 && *__error_nid_postfix() == 25);
    int atmarkPipe[2] = {-1, -1};
    Require(pipe_nid_postfix(atmarkPipe) == 0);
    *__error_nid_postfix() = 0;
    Require(sockatmark_nid_postfix(atmarkPipe[0]) == -1 && *__error_nid_postfix() == 25);
    Require(close_nid_postfix(atmarkPipe[0]) == 0 && close_nid_postfix(atmarkPipe[1]) == 0);
    *__error_nid_postfix() = 0;
    Require(sockatmark_nid_postfix(atmarkPipe[0]) == -1 && *__error_nid_postfix() == 9);
    const int atmarkQueue = kqueue_nid_postfix();
    Require(atmarkQueue >= 0);
    *__error_nid_postfix() = 0;
    Require(sockatmark_nid_postfix(atmarkQueue) == -1 && *__error_nid_postfix() == 25);
    Require(close_nid_postfix(atmarkQueue) == 0);
    const int atmarkDatagram = socket_nid_postfix(2, Datagram, 0);
    Require(atmarkDatagram >= 0 && sockatmark_nid_postfix(atmarkDatagram) == 0);
    Require(close_nid_postfix(atmarkDatagram) == 0);
    int pair[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(pair[0] >= 0 && pair[0] < DescriptorSetSize && pair[1] >= 0 && pair[1] < DescriptorSetSize && pair[0] != pair[1]);
    Require(Exchange(pair[0], pair[1], "one way"));
    Require(Exchange(pair[1], pair[0], "other way"));
    Require(Unnamed(pair[0], getsockname_nid_postfix) && Unnamed(pair[1], getpeername_nid_postfix));

    GuestPollDescriptor polled[2] = {{pair[1], In, 0}, {pair[0], Out, 0}};
    Require(poll_nid_postfix(polled, 2, 0) == 1 && polled[0].revents == 0 && (polled[1].revents & Out) != 0);
    const char ping[] = "ping";
    Require(send_nid_postfix(pair[0], ping, sizeof(ping), 0) == sizeof(ping));
    polled[0].revents = 0;
    Require(poll_nid_postfix(polled, 1, 1000) == 1 && (polled[0].revents & In) != 0);
    char peeked[8]{};
    Require(recv_nid_postfix(pair[1], peeked, sizeof(peeked), Peek) == sizeof(ping) && std::strcmp(peeked, ping) == 0);
    char received[8]{};
    std::uint8_t from[28];
    std::uint32_t fromLength = sizeof(from);
    Require(recvfrom_nid_postfix(pair[1], received, sizeof(received), 0, from, &fromLength) == sizeof(ping) && fromLength == 0);
    Require(std::strcmp(received, ping) == 0);

    Require(fcntl_nid_postfix(pair[1], 3) == 2);
    Require(fcntl_nid_postfix(pair[0], 1) == 0 && fcntl_nid_postfix(pair[1], 1) == 0);
    Require(fcntl_nid_postfix(pair[1], 4, 4) == 0);
    Require(fcntl_nid_postfix(pair[1], 3) == 6);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == -1 && *__error_nid_postfix() == 35);

    Require(shutdown_nid_postfix(pair[0], 1) == 0);
    Require(Readable(pair[1], In | Hup) && recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    Require(Exchange(pair[1], pair[0], "still open"));
    Require(Unnamed(pair[0], getpeername_nid_postfix) && Unnamed(pair[1], getpeername_nid_postfix));
    Require(close_nid_postfix(pair[0]) == 0);
    Require(NotConnected(pair[1]) && Unnamed(pair[1], getsockname_nid_postfix));
    Require(Readable(pair[1], In | Hup) && recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    std::int64_t sent = 0;
    for (int i = 0; i < 100 && sent >= 0; ++i) sent = send_nid_postfix(pair[1], ping, sizeof(ping), NoSignal);
    Require(sent == -1 && *__error_nid_postfix() == 32);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(pair[1]) == -1 && *__error_nid_postfix() == 9);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    *__error_nid_postfix() = 0;
    Require(send_nid_postfix(pair[0], "late", 4, NoSignal) == -1 && *__error_nid_postfix() == 32);
    Require(close_nid_postfix(pair[0]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream | NonBlocking | CloseOnExec, 0, pair) == 0);
    Require(fcntl_nid_postfix(pair[0], 3) == 6 && fcntl_nid_postfix(pair[1], 3) == 6);
    Require(fcntl_nid_postfix(pair[0], 1) == 1 && fcntl_nid_postfix(pair[1], 1) == 1);
    Require(recv_nid_postfix(pair[0], received, sizeof(received), 0) == -1 && *__error_nid_postfix() == 35);
    Require(Exchange(pair[1], pair[0], "wake up"));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    FileStat status{};
    Require(fstat_nid_disambig1_nid_postfix(pair[0], &status) == 0);
    Require(status.st_mode == 0140666 && status.st_size == 0 && status.st_blksize != 0 && status.st_nlink == 0);
    Require(status.st_dev == 0xFFFFFFFFu && status.st_ino != 0);
    const auto firstInode = status.st_ino;
    Require(sceKernelFstat(pair[0], &status) == 0 && status.st_dev == 0xFFFFFFFFu && status.st_ino == firstInode);
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && status.st_dev == 0xFFFFFFFFu);
    Require(status.st_ino != 0 && status.st_ino != firstInode);
    const auto secondInode = status.st_ino;
    const int duplicate = dup_nid_postfix(pair[1]);
    Require(duplicate >= 0 && fstat_nid_disambig1_nid_postfix(duplicate, &status) == 0 && status.st_ino == secondInode);
    Require(close_nid_postfix(duplicate) == 0);
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && status.st_ino == secondInode);
    const int inet = socket_nid_postfix(2, Stream, 0);
    Require(inet >= 0 && fstat_nid_disambig1_nid_postfix(inet, &status) == 0 && status.st_dev == 0 && status.st_ino == 0);
    Require(close_nid_postfix(inet) == 0);
    Require(send_nid_postfix(pair[0], "hello", 5, 0) == 5 && Readable(pair[1]));
    Require(sceKernelFstat(pair[1], &status) == 0 && status.st_mode == 0140666 && status.st_size == 5);
    Require(shutdown_nid_postfix(pair[0], 1) == 0);
    Require(fstat_nid_disambig1_nid_postfix(pair[0], &status) == 0 && status.st_mode == 0140444);
    Require(shutdown_nid_postfix(pair[1], 0) == 0);
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && status.st_mode == 0140222 && status.st_size == 0);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    *__error_nid_postfix() = 0;
    Require(fstat_nid_disambig1_nid_postfix(pair[0], &status) == -1 && *__error_nid_postfix() == 9);
    Require(sceKernelFstat(pair[1], &status) == static_cast<int>(0x80020009u));

    const int idle = socket_nid_postfix(2, Stream, 0);
    Require(idle >= 0 && fstat_nid_disambig1_nid_postfix(idle, &status) == 0 && status.st_mode == 0140666);
    Require(close_nid_postfix(idle) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "hi", 2, 0) == 2 && Readable(pair[1]));
    Require(shutdown_nid_postfix(pair[0], 1) == 0 && Readable(pair[1], In | Hup));
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && status.st_mode == 0140666 && status.st_size == 2);
    Require(recv_nid_postfix(pair[1], received, sizeof(received), 0) == 2);
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && status.st_mode == 0140222 && status.st_size == 0);
    Require(fstat_nid_disambig1_nid_postfix(pair[0], &status) == 0 && status.st_mode == 0140444);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && Readable(pair[1], In | Hup));
    Require(fstat_nid_disambig1_nid_postfix(pair[1], &status) == 0 && (status.st_mode & 0444) == 0 && status.st_size == 0);
    Require(close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(fcntl_nid_postfix(pair[0], 3) == 2);
    Require(send_nid_postfix(pair[0], "a", 1, 0) == 1);
    Require(send_nid_postfix(pair[0], "bb", 2, 0) == 2);
    char datagram[16]{};
    std::uint8_t sender[28];
    std::uint32_t senderLength = sizeof(sender);
    Require(Readable(pair[1]));
    Require(recvfrom_nid_postfix(pair[1], datagram, sizeof(datagram), 0, sender, &senderLength) == 1 && datagram[0] == 'a');
    Require(senderLength == 16 && sender[0] == 16 && sender[1] == 1);
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 2 && datagram[0] == 'b' && datagram[1] == 'b');
    Require(Exchange(pair[1], pair[0], "back"));
    const int copy = dup_nid_postfix(pair[0]);
    Require(copy >= 0 && close_nid_postfix(pair[0]) == 0);
    Require(Unnamed(pair[1], getpeername_nid_postfix) && Exchange(pair[1], copy, "copy"));
    Require(close_nid_postfix(copy) == 0 && NotConnected(pair[1]));
    Require(close_nid_postfix(pair[1]) == 0);

#ifdef _WIN32
    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "q", 1, 0) == 1);
    Require(close_nid_postfix(pair[0]) == 0);
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 1 && datagram[0] == 'q');
    *__error_nid_postfix() = 0;
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == -1 && *__error_nid_postfix() == 54);
    Require(close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "", 0, 0) == 0);
    Require(close_nid_postfix(pair[0]) == 0);
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 0);
    *__error_nid_postfix() = 0;
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == -1 && *__error_nid_postfix() == 54);
    Require(close_nid_postfix(pair[1]) == 0);
#endif

    Require(socketpair_nid_postfix(Unix, Datagram, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "c", 1, 0) == 1 && Readable(pair[1]));
    Require(shutdown_nid_postfix(pair[1], 0) == 0);
    KernelIovec slot{datagram, sizeof(datagram)};
    GuestMsghdr shut{sender, static_cast<std::uint32_t>(sizeof(sender)), &slot, 1, nullptr, 0, -1};
    Require(recvmsg_nid_postfix(pair[1], &shut, 0) == 0 && shut.nameLength == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    Require(send_nid_postfix(pair[0], "a", 1, 0) == 1);
    Require(send_nid_postfix(pair[0], "bb", 2, 0) == 2);
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 1);
    Require(recv_nid_postfix(pair[1], datagram, sizeof(datagram), 0) == 2);
    Require(send_nid_postfix(pair[0], "record", 6, 0) == 6);
    Require(send_nid_postfix(pair[0], "next", 4, 0) == 4);
    char part[2]{};
    KernelIovec piece{part, sizeof(part)};
    GuestMsghdr message{nullptr, 0, &piece, 1, nullptr, 0, -1};
    const auto truncated = recvmsg_nid_postfix(pair[1], &message, 0);
    if (truncated != 2 || message.flags != 0x10) {
        std::fprintf(stderr, "recvmsg of a 6-byte SOCK_SEQPACKET record into 2 bytes returned %lld with msg_flags 0x%x, expected 2 with MSG_TRUNC (0x10)\n",
            static_cast<long long>(truncated), static_cast<unsigned>(message.flags));
        std::abort();
    }
    Require(std::memcmp(part, "re", 2) == 0);
    char whole[8]{};
    piece = {whole, sizeof(whole)};
    message.flags = -1;
    Require(recvmsg_nid_postfix(pair[1], &message, 0) == 4 && message.flags == 0 && std::memcmp(whole, "next", 4) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    CheckReceiveMessageFaults();
    CheckAddressOnPairEnd();
    CheckStatBlockSize();
    CheckRecordOverSendBuffer(Datagram, 2048);
    CheckRecordOverSendBuffer(SequencedPacket, 8192);
    CheckSequencedPacketEnds();
    CheckSequencedPacketFlow();
#ifndef _WIN32
    CheckFullDatagramReceiver(Datagram);
    CheckFullDatagramReceiver(Datagram | NonBlocking);
#endif

    Require(Fails(2, Stream, 0, 45));
    Require(Fails(28, Datagram, 0, 45));
    Require(Fails(3, Stream, 0, 47));
    Require(Fails(Unix, 0, 0, 43));
    Require(Fails(Unix, 3, 0, 41));
    Require(Fails(Unix, 3, 6, 43));
    Require(Fails(Unix, Stream | 0x01000000, 0, 41));
    Require(Fails(Unix, Stream, 6, 43));
    *__error_nid_postfix() = 0;
    Require(socketpair_nid_postfix(Unix, Stream, 0, nullptr) == -1 && *__error_nid_postfix() == 14);
    for (int type : {Stream, Datagram}) {
        *__error_nid_postfix() = 0;
        Require(socketpair_nid_postfix(Unix, type, 0, reinterpret_cast<int*>(0x10)) == -1 && *__error_nid_postfix() == 14);
    }
    constexpr std::size_t page = 0x4000;
    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, page * 2, 3, 0) == 0 && memory != nullptr);
    auto* base = static_cast<char*>(memory);
    Require(sceKernelMprotect(base + page, page, 0) == 0);
    for (auto* target : {base + page, base + page - 4}) {
        *__error_nid_postfix() = 0;
        Require(socketpair_nid_postfix(Unix, Stream, 0, reinterpret_cast<int*>(target)) == -1 && *__error_nid_postfix() == 14);
    }
    Require(sceKernelMprotect(memory, page * 2, 3) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), page * 2) == 0);
    int first[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, first) == 0);
    Require(close_nid_postfix(first[0]) == 0 && close_nid_postfix(first[1]) == 0);
    Require(socketpair_nid_postfix(Unix, Stream | CloseOnExec, 0, reinterpret_cast<int*>(0x10)) == -1);
    int second[2] = {-1, -1};
    Require(socketpair_nid_postfix(Unix, Stream, 0, second) == 0 && second[0] == first[0] && second[1] == first[1]);
    Require(close_nid_postfix(second[0]) == 0 && close_nid_postfix(second[1]) == 0);
#ifndef _WIN32
    {
        std::set<int> probe;
        probe.insert(1);
    }
    const std::size_t registryNodeSize = lastAllocationSize;
    for (const int occurrence : {1, 2}) {
        int expected[2] = {-1, -1};
        Require(socketpair_nid_postfix(Unix, Stream | CloseOnExec, 0, expected) == 0);
        Require(close_nid_postfix(expected[0]) == 0 && close_nid_postfix(expected[1]) == 0);
        failAllocationAfter = occurrence;
        failAllocationOfSize = registryNodeSize;
        int refused[2] = {-1, -1};
        *__error_nid_postfix() = 0;
        const int result = socketpair_nid_postfix(Unix, Stream | CloseOnExec, 0, refused);
        failAllocationOfSize = 0;
        Require(result == -1 && *__error_nid_postfix() == 12);
        int plain[2] = {-1, -1};
        Require(socketpair_nid_postfix(Unix, Stream, 0, plain) == 0 && plain[0] == expected[0] && plain[1] == expected[1]);
        Require(fcntl_nid_postfix(plain[0], 1, 0) == 0 && fcntl_nid_postfix(plain[1], 1, 0) == 0);
        Require(close_nid_postfix(plain[0]) == 0 && close_nid_postfix(plain[1]) == 0);
        int again[2] = {-1, -1};
        Require(socketpair_nid_postfix(Unix, Stream | CloseOnExec, 0, again) == 0 && again[0] == expected[0] && again[1] == expected[1]);
        Require(fcntl_nid_postfix(again[0], 1, 0) == 1 && fcntl_nid_postfix(again[1], 1, 0) == 1);
        Require(close_nid_postfix(again[0]) == 0 && close_nid_postfix(again[1]) == 0);
        *__error_nid_postfix() = 0;
        Require(close_nid_postfix(again[0]) == -1 && *__error_nid_postfix() == 9);
    }
#endif
    return 0;
}

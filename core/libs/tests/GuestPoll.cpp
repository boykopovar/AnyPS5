#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <fcntl.h>
#include <io.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "HighPriorityProcess.hpp"
#include "SceTypes.hpp"
#include "UrgentByteWitness.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#ifdef __linux__
#include <cstdarg>
#include <dlfcn.h>
#include <fcntl.h>
#endif

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket NativeInvalid = INVALID_SOCKET;
static void CloseNative(NativeSocket socket) { closesocket(socket); }
#else
using NativeSocket = int;
constexpr NativeSocket NativeInvalid = -1;
static void CloseNative(NativeSocket socket) { close(socket); }
#endif
static void Require(bool value, const std::source_location where = std::source_location::current()) {
    if (value) return;
    const int host = errno;
    std::fprintf(stderr, "guest_poll: the check at line %u failed (guest errno %d, host errno %d)\n", static_cast<unsigned>(where.line()), *__error_nid_postfix(), host);
    std::abort();
}
#ifndef _WIN32
static std::atomic<std::size_t> failAllocationOfSize{0};
void* operator new(std::size_t bytes) {
    if (bytes != 0 && failAllocationOfSize.load() == bytes) {
        failAllocationOfSize = 0;
        throw std::bad_alloc();
    }
    if (void* pointer = std::malloc(bytes != 0 ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
#endif
#ifdef __linux__
static std::atomic<int> closeBeforeStatusQuery{-1};
extern "C" int fcntl(int descriptor, int command, ...) {
    va_list arguments;
    va_start(arguments, command);
    void* argument = va_arg(arguments, void*);
    va_end(arguments);
    static const auto actual = reinterpret_cast<int (*)(int, int, ...)>(dlsym(RTLD_NEXT, "fcntl"));
    Require(actual != nullptr);
    int expected = descriptor;
    if (command == F_GETFL && closeBeforeStatusQuery.compare_exchange_strong(expected, -1)) Require(close_nid_postfix(descriptor) == 0);
    return actual(descriptor, command, argument);
}
#endif
constexpr short In = 0x1;
constexpr short Priority = 0x2;
constexpr short ReadBand = 0x80;
constexpr short Out = 0x4;
constexpr short Hup = 0x10;
constexpr short Invalid = 0x20;
constexpr short ReadNormal = 0x40;
constexpr short WriteBand = 0x100;
constexpr short UnknownEvent = 0x200;
constexpr std::int16_t EvfiltUser = -11;
constexpr std::uint16_t EvAdd = 0x0001;
constexpr std::uint16_t EvClear = 0x0020;
constexpr std::uint32_t NoteTrigger = 0x01000000;
static KernelEvent UserEvent(std::uint16_t flags, std::uint32_t fflags) {
    KernelEvent change{};
    change.ident = 7;
    change.filter = EvfiltUser;
    change.flags = flags;
    change.fflags = fflags;
    return change;
}
static void PollsSocketsShutForReading() {
    constexpr int UnixDomain = 1, Stream = 1;
    for (const bool queued : {true, false}) {
        int pair[2];
        Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
        if (queued) Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
        Require(shutdown_nid_postfix(pair[0], 0) == 0);
        GuestPollDescriptor entry{pair[0], static_cast<short>(In | ReadNormal), -1};
        Require(poll_nid_postfix(&entry, 1, 0) == 1 && (entry.revents & (In | ReadNormal)) == (In | ReadNormal));
        if (!queued) Require(entry.revents == (In | ReadNormal));
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    }
    for (const bool duplicated : {false, true}) {
        int pair[2];
        Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
        const int watched = duplicated ? dup_nid_postfix(pair[0]) : pair[0];
        Require(watched >= 0);
        GuestPollDescriptor entry{watched, In, -1};
        const auto start = std::chrono::steady_clock::now();
        std::thread shutter([&pair] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            Require(shutdown_nid_postfix(pair[0], 0) == 0);
        });
        const int ready = poll_nid_postfix(&entry, 1, 5000);
        const auto waited = std::chrono::steady_clock::now() - start;
        shutter.join();
        Require(ready == 1 && entry.revents == In);
        Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
        if (duplicated) Require(close_nid_postfix(watched) == 0);
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    }
    int pair[2];
    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    Require(shutdown_nid_postfix(pair[0], 2) == 0);
    GuestPollDescriptor both{pair[0], static_cast<short>(In | Out), -1};
    Require(poll_nid_postfix(&both, 1, 0) == 1 && both.revents == (In | Hup));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}

static void PollsKqueues(int socket) {
    const int queue = kqueue_nid_postfix();
    Require(queue >= 0);
    GuestPollDescriptor kq{queue, static_cast<short>(In | ReadNormal | Out | Priority | ReadBand | WriteBand), -1};
    Require(poll_nid_postfix(&kq, 1, 0) == 0 && kq.revents == 0);
    const auto added = UserEvent(EvAdd | EvClear, 0);
    Require(kevent_nid_postfix(queue, &added, 1, nullptr, 0, nullptr) == 0);
    Require(poll_nid_postfix(&kq, 1, 0) == 0 && kq.revents == 0);
    const auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&kq, 1, 30) == 0 && kq.revents == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(25));
    std::thread trigger([queue] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const auto triggered = UserEvent(0, NoteTrigger);
        Require(kevent_nid_postfix(queue, &triggered, 1, nullptr, 0, nullptr) == 0);
    });
    GuestPollDescriptor mixed[2]{{socket, In, -1}, {queue, static_cast<short>(In | Out), -1}};
    Require(poll_nid_postfix(mixed, 2, -1) == 1);
    trigger.join();
    Require(mixed[0].revents == 0 && mixed[1].revents == In);
    Require(poll_nid_postfix(&kq, 1, 0) == 1 && kq.revents == (In | ReadNormal));
    KernelEvent events[1]{};
    const KernelTimespec zero{0, 0};
    Require(kevent_nid_postfix(queue, nullptr, 0, events, 1, &zero) == 1);
    Require(poll_nid_postfix(&kq, 1, 0) == 0 && kq.revents == 0);
    Require(close_nid_postfix(queue) == 0);
    Require(poll_nid_postfix(&kq, 1, 0) == 1 && kq.revents == Invalid);
}
static void PollsKsemIds() {
    std::intptr_t semaphore = -1;
    Require(ksem_init_nid_postfix(&semaphore, 0) == 0 && semaphore >= 0);
    const int ksem = static_cast<int>(semaphore);
    GuestPollDescriptor standard{ksem, static_cast<short>(In | ReadNormal | Out | Priority | ReadBand | WriteBand), -1};
    Require(poll_nid_postfix(&standard, 1, 0) == 1 && standard.revents == (In | ReadNormal | Out));
    GuestPollDescriptor band{ksem, static_cast<short>(Priority | ReadBand | WriteBand), -1};
    Require(poll_nid_postfix(&band, 1, 0) == 0 && band.revents == 0);
    GuestPollDescriptor extended{ksem, static_cast<short>(In | 0x2000), -1};
    Require(poll_nid_postfix(&extended, 1, 0) == 1 && extended.revents == Invalid);
    Require(ksem_destroy_nid_postfix(semaphore) == 0);
    const int null = open_nid_postfix("/dev/null", 2, 0);
    Require(null >= 0);
    GuestPollDescriptor nullStandard{null, static_cast<short>(In | ReadNormal | Out | Priority | ReadBand | WriteBand), -1};
    Require(poll_nid_postfix(&nullStandard, 1, 0) == 1 && nullStandard.revents == (In | ReadNormal | Out));
    GuestPollDescriptor nullBand{null, static_cast<short>(Priority | ReadBand), -1};
    Require(poll_nid_postfix(&nullBand, 1, 0) == 0 && nullBand.revents == 0);
    GuestPollDescriptor nullExtended{null, static_cast<short>(In | 0x2000), -1};
    Require(poll_nid_postfix(&nullExtended, 1, 0) == 1 && nullExtended.revents == Invalid);
    Require(close_nid_postfix(null) == 0);
    Require(poll_nid_postfix(&standard, 1, 0) == 1 && standard.revents == Invalid);
}

static void NeverReportsWriteBandOnSocketsAndPipes() {
    constexpr int UnixDomain = 1, Stream = 1;
    int pair[2];
    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    GuestPollDescriptor entries[4]{
        {pair[0], static_cast<short>(Out | WriteBand), -1},
        {pipe[1], static_cast<short>(Out | WriteBand), -1},
        {pair[1], WriteBand, -1},
        {pipe[1], WriteBand, -1}};
    Require(poll_nid_postfix(entries, 4, 0) == 2);
    Require(entries[0].revents == Out && entries[1].revents == Out && entries[2].revents == 0 && entries[3].revents == 0);
    for (const int descriptor : {pair[0], pair[1], pipe[0], pipe[1]}) Require(close_nid_postfix(descriptor) == 0);
}

static void PollsFilesAndDirectories(int socket) {
    constexpr int ReadWrite = 0x0002, Create = 0x0200, DirectoryFlag = 0x00020000;
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string filePath = "anyps5-poll-file-" + stamp;
    const std::string directoryPath = "anyps5-poll-directory-" + stamp;
    const int file = open_nid_postfix(filePath.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    Require(mkdir_nid_postfix(directoryPath.c_str(), 0755) == 0);
    const int directory = open_nid_postfix(directoryPath.c_str(), DirectoryFlag, 0);
    Require(directory >= 0);
    GuestPollDescriptor vnode{file, static_cast<short>(In | Out | ReadNormal | Priority | ReadBand | WriteBand), -1};
    Require(poll_nid_postfix(&vnode, 1, 0) == 1 && vnode.revents == (In | Out | ReadNormal));
    vnode.events = static_cast<short>(Priority | ReadBand | WriteBand);
    Require(poll_nid_postfix(&vnode, 1, 0) == 0 && vnode.revents == 0);
    const auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&vnode, 1, 30) == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(25));
    GuestPollDescriptor folder{directory, static_cast<short>(In | Out), -1};
    Require(poll_nid_postfix(&folder, 1, -1) == 1 && folder.revents == (In | Out));
    GuestPollDescriptor mixed[3]{{socket, In, -1}, {file, Out, -1}, {directory, ReadNormal, -1}};
    Require(poll_nid_postfix(mixed, 3, -1) == 2);
    Require(mixed[0].revents == 0 && mixed[1].revents == Out && mixed[2].revents == ReadNormal);
    Require(close_nid_postfix(directory) == 0 && close_nid_postfix(file) == 0);
    Require(rmdir_nid_postfix(directoryPath.c_str()) == 0 && unlink_nid_postfix(filePath.c_str()) == 0);
}

static void StandardDescriptorFile(int descriptor) {
    const int saved = dup_nid_postfix(descriptor);
    const std::string path = "anyps5-poll-input-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int file = open_nid_postfix(path.c_str(), 0x0002 | 0x0200, 0644);
    Require(file >= 0);
    Require(dup2_nid_postfix(file, descriptor) == descriptor);
    if (file != descriptor) Require(close_nid_postfix(file) == 0);
    GuestPollDescriptor input{descriptor, static_cast<short>(In | Out | ReadNormal | Priority), -1};
    const int ready = poll_nid_postfix(&input, 1, 0);
    if (ready != 1) std::fprintf(stderr, "poll on a regular file at descriptor %d returned %d instead of 1\n", descriptor, ready);
    Require(ready == 1 && input.revents == (In | Out | ReadNormal));
    input.events = Priority;
    Require(poll_nid_postfix(&input, 1, 0) == 0 && input.revents == 0);
    if (saved >= 0) {
        Require(dup2_nid_postfix(saved, descriptor) == descriptor);
        Require(close_nid_postfix(saved) == 0);
    } else Require(close_nid_postfix(descriptor) == 0);
    Require(unlink_nid_postfix(path.c_str()) == 0);
}

static void TestPipes(int socket) {
    int ends[2];
    Require(pipe_nid_postfix(ends) == 0);
    GuestPollDescriptor empty[2]{{ends[0], In, -1}, {ends[1], Out, -1}};
    Require(poll_nid_postfix(empty, 2, 0) == 1 && empty[0].revents == 0 && empty[1].revents == Out);
    GuestPollDescriptor reader{ends[0], In | ReadNormal, -1};
    const auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&reader, 1, 50) == 0 && reader.revents == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    const auto shortWaitStart = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) Require(poll_nid_postfix(&reader, 1, 2) == 0 && reader.revents == 0);
    const auto shortWait = std::chrono::steady_clock::now() - shortWaitStart;
    Require(shortWait >= std::chrono::milliseconds(40) && shortWait < std::chrono::milliseconds(200));
    Require(write_nid_postfix(ends[1], "wake", 4) == 4);
    Require(poll_nid_postfix(&reader, 1, 1000) == 1 && reader.revents == (In | ReadNormal));
    GuestPollDescriptor writer{ends[1], In, -1};
    Require(poll_nid_postfix(&writer, 1, 0) == 0 && writer.revents == 0);
    GuestPollDescriptor readerOut{ends[0], Out, -1};
    bool threw = false;
    try { poll_nid_postfix(&readerOut, 1, 0); } catch (const std::runtime_error&) { threw = true; }
    Require(threw);
    GuestPollDescriptor mixed[2]{{socket, In, -1}, {ends[0], In, -1}};
    Require(poll_nid_postfix(mixed, 2, 1000) == 1 && mixed[0].revents == 0 && mixed[1].revents == In);
    char buffer[8]{};
    Require(read_nid_postfix(ends[0], buffer, sizeof(buffer)) == 4);
    Require(poll_nid_postfix(mixed, 2, 0) == 0 && mixed[1].revents == 0);
    std::thread late([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Require(write_nid_postfix(ends[1], "x", 1) == 1);
    });
    Require(poll_nid_postfix(mixed, 2, 2000) == 1 && mixed[1].revents == In);
    late.join();
    std::thread lateInfinite([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Require(write_nid_postfix(ends[1], "y", 1) == 1);
    });
    Require(read_nid_postfix(ends[0], buffer, sizeof(buffer)) == 1);
    const auto waitStart = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&reader, 1, -1) == 1 && reader.revents == (In | ReadNormal));
    Require(std::chrono::steady_clock::now() - waitStart >= std::chrono::milliseconds(20));
    lateInfinite.join();
    Require(read_nid_postfix(ends[0], buffer, sizeof(buffer)) == 1);
    Require(write_nid_postfix(ends[1], "z", 1) == 1);
    Require(close_nid_postfix(ends[1]) == 0);
    Require(poll_nid_postfix(&reader, 1, 0) == 1 && reader.revents == (In | ReadNormal | Hup));
    Require(read_nid_postfix(ends[0], buffer, sizeof(buffer)) == 1);
    Require(poll_nid_postfix(&reader, 1, 0) == 1 && reader.revents == (In | ReadNormal | Hup));
    Require(read_nid_postfix(ends[0], buffer, sizeof(buffer)) == 0);
    GuestPollDescriptor closedPipe{ends[1], In, -1};
    Require(poll_nid_postfix(&closedPipe, 1, 0) == 1 && closedPipe.revents == Invalid);
    Require(close_nid_postfix(ends[0]) == 0);
    int full[2];
    Require(pipe_nid_postfix(full) == 0);
    static char block[4096];
    std::int64_t queued = 0;
    GuestPollDescriptor fill{full[1], Out, -1};
    while (poll_nid_postfix(&fill, 1, 0) == 1) {
        Require(fill.revents == Out && queued < (1 << 20));
        Require(write_nid_postfix(full[1], block, 256) == 256);
        queued += 256;
    }
    Require(queued > 0 && fill.revents == 0);
    while (queued > 0) {
        const std::int64_t taken = read_nid_postfix(full[0], block, static_cast<std::uint64_t>(std::min<std::int64_t>(queued, sizeof(block))));
        Require(taken > 0);
        queued -= taken;
    }
    Require(poll_nid_postfix(&fill, 1, 0) == 1 && fill.revents == Out);
    Require(close_nid_postfix(full[0]) == 0);
    Require(close_nid_postfix(full[1]) == 0);
    int other[2];
    Require(pipe_nid_postfix(other) == 0);
    Require(close_nid_postfix(other[0]) == 0);
    GuestPollDescriptor orphan{other[1], Out, -1};
    Require(poll_nid_postfix(&orphan, 1, 0) == 1 && orphan.revents == Hup);
    orphan.events = In | Out;
    Require(poll_nid_postfix(&orphan, 1, 0) == 1 && orphan.revents == (In | Hup));
    Require(close_nid_postfix(other[1]) == 0);
}
static void PollsUrgentData() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    Require(listen_nid_postfix(listener, 4) == 0);
    const int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && fcntl_nid_postfix(client, 4, 4) == 0);
    if (connect_nid_postfix(client, address.data(), address.size()) != 0)
        Require(*__error_nid_postfix() == 36);
    GuestPollDescriptor connecting{client, Priority | Out, -1};
    Require(poll_nid_postfix(&connecting, 1, 1000) == 1 && connecting.revents == Out);
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    GuestPollDescriptor pair[2]{{server, Priority | Out, -1}, {client, In | Priority | Out | ReadBand, -1}};
    Require(poll_nid_postfix(pair, 2, 0) == 2 && pair[0].revents == Out && pair[1].revents == Out);
    char byte = 'u';
    Require(send_nid_postfix(client, &byte, 1, 1) == -1 && *__error_nid_postfix() == 45);
    Require(recv_nid_postfix(server, &byte, 1, 1) == -1 && *__error_nid_postfix() == 45);
    const NativeSocket peer = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(peer != NativeInvalid);
    sockaddr_in native{};
    native.sin_family = AF_INET;
    std::memcpy(&native.sin_port, address.data() + 2, 2);
    std::memcpy(&native.sin_addr, address.data() + 4, 4);
    Require(::connect(peer, reinterpret_cast<const sockaddr*>(&native), sizeof(native)) == 0);
    const int urgent = accept_nid_postfix(listener, nullptr, nullptr);
    Require(urgent >= 0);
    GuestPollDescriptor waiting{urgent, Priority, -1};
    Require(poll_nid_postfix(&waiting, 1, 0) == 0 && waiting.revents == 0);
    Require(::send(peer, "u", 1, MSG_OOB) == 1);
    Require(poll_nid_postfix(&waiting, 1, 1000) == 1 && waiting.revents == Priority);
    GuestPollDescriptor bands{urgent, In | Priority | Out, -1};
    const UrgentByteWitness witness;
    Require(poll_nid_postfix(&bands, 1, 0) == 1 && (bands.revents & ~In) == (Priority | Out));
    Require((bands.revents & In) == 0 || witness.HostMaySayReadable());
#if defined(_WIN32) || defined(__linux__)
    GuestPollDescriptor band{urgent, ReadBand, -1};
    Require(poll_nid_postfix(&band, 1, 0) == 1 && band.revents == ReadBand);
    band.events = Priority | ReadBand;
    Require(poll_nid_postfix(&band, 1, 0) == 1 && band.revents == (Priority | ReadBand));
#endif
    CloseNative(peer);
    Require(close_nid_postfix(urgent) == 0);
    Require(close_nid_postfix(server) == 0);
    Require(close_nid_postfix(client) == 0);
    Require(close_nid_postfix(listener) == 0);
}
static void PollsAStreamWhosePeerClosed() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 4) == 0);
    const int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);

    Require(shutdown_nid_postfix(client, 1) == 0);
    GuestPollDescriptor wait{client, static_cast<short>(In | Out), 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == Out);
    wait = {server, In, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == In);
    wait = {server, static_cast<short>(In | Out), 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == (In | Out));
    wait = {server, ReadNormal, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == ReadNormal);
#ifndef _WIN32
    wait = {server, static_cast<short>(In | Priority | ReadBand), 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == In);
#endif
    wait = {server, Out, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == Out);
    char byte;
    Require(recv_nid_postfix(server, &byte, 1, 0) == 0);

    Require(shutdown_nid_postfix(server, 1) == 0);
    wait = {server, In, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == (In | Hup));
    wait = {client, In, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == (In | Hup));
    for (const int descriptor : {client, server, listener}) Require(close_nid_postfix(descriptor) == 0);
}

static void PollsAResetStream() {
    constexpr short IgnoreEof = 0x2000;
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 2) == 0);

    int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0 && close_nid_postfix(client) == 0);
    GuestPollDescriptor wait{server, In, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == In);
    wait = {server, static_cast<short>(In | Out), 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == (In | Out));
    wait = {server, static_cast<short>(In | Out | IgnoreEof), 0};
    Require(poll_nid_postfix(&wait, 1, 0) == 1 && wait.revents == Out);
    Require(close_nid_postfix(server) == 0);

    client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    const std::int32_t abortive[2] = {1, 0};
    Require(setsockopt_nid_postfix(client, 0xffff, 0x80, abortive, sizeof(abortive)) == 0 && close_nid_postfix(client) == 0);
    wait = {server, In, 0};
    Require(poll_nid_postfix(&wait, 1, 1000) == 1 && wait.revents == (In | Hup));
    wait = {server, 0, 0};
    Require(poll_nid_postfix(&wait, 1, 0) == 1 && wait.revents == Hup);
    wait = {server, static_cast<short>(In | Out), 0};
    Require(poll_nid_postfix(&wait, 1, 0) == 1 && wait.revents == (In | Hup));
    wait = {server, static_cast<short>(In | Out | IgnoreEof), 0};
    Require(poll_nid_postfix(&wait, 1, 0) == 1 && wait.revents == (In | Out));
    char byte = 0;
    Require(recv_nid_postfix(server, &byte, 1, 0) == -1 && *__error_nid_postfix() == 54);
    for (const int descriptor : {server, listener}) Require(close_nid_postfix(descriptor) == 0);
}

#if defined(__linux__) || defined(__APPLE__)
static void PollsANeverConnectedStream() {
    constexpr short IgnoreEof = 0x2000;
    for (const int family : {2, 28}) {
        const int stream = socket_nid_postfix(family, 1, 0);
        Require(stream >= 0);
        for (const short events : {In, Out, static_cast<short>(In | Out), static_cast<short>(In | Out | IgnoreEof), short{0}}) {
            GuestPollDescriptor wait{stream, events, 0};
            Require(poll_nid_postfix(&wait, 1, 0) == 0 && wait.revents == 0);
        }
        GuestPollDescriptor waited{stream, static_cast<short>(In | Out), 0};
        const auto start = std::chrono::steady_clock::now();
        Require(poll_nid_postfix(&waited, 1, 100) == 0 && waited.revents == 0);
        Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(90));
        int pipe[2];
        Require(pipe_nid_postfix(pipe) == 0);
        std::thread writer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const char byte = 'p';
            Require(write_nid_postfix(pipe[1], &byte, 1) == 1);
        });
        GuestPollDescriptor mixed[2]{{stream, static_cast<short>(In | Out), 0}, {pipe[0], In, 0}};
        const auto mixedStart = std::chrono::steady_clock::now();
        Require(poll_nid_postfix(mixed, 2, 5000) == 1 && mixed[0].revents == 0 && mixed[1].revents == In);
        Require(std::chrono::steady_clock::now() - mixedStart >= std::chrono::milliseconds(40));
        writer.join();
        Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
        Require(close_nid_postfix(stream) == 0);
    }
}
#endif

static void PollsAHungUpSocketWithoutPollout() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 1) == 0);
    const int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    Require(close_nid_postfix(client) == 0);
    char byte = 0;
    GuestPollDescriptor ended{server, In, 0};
    Require(poll_nid_postfix(&ended, 1, 1000) == 1);
    Require(recv_nid_postfix(server, &byte, 1, 0) == 0);
    Require(shutdown_nid_postfix(server, 1) == 0);
    GuestPollDescriptor hungUp{server, static_cast<short>(In | Out), 0};
    Require(poll_nid_postfix(&hungUp, 1, 1000) == 1 && hungUp.revents == (In | Hup));
    Require(close_nid_postfix(server) == 0 && close_nid_postfix(listener) == 0);
}

static void PollsAPipeClosedDuringTheWait() {
#ifdef _WIN32
    constexpr int Timeout = 10000;
#else
    constexpr int Timeout = 20;
#endif
    for (int attempt = 0; attempt < 200; ++attempt) {
        int pair[2]{-1, -1};
        Require(pipe_nid_postfix(pair) == 0);
        int result = 0;
        int error = 0;
        short revents = 0;
        std::atomic<bool> started{false};
        std::thread waiter([&] {
            GuestPollDescriptor entry{pair[0], In, 0};
            started = true;
            result = poll_nid_postfix(&entry, 1, Timeout);
            if (result < 0) error = *__error_nid_postfix();
            revents = entry.revents;
        });
        while (!started) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::microseconds(1000 + (attempt % 20) * 100));
        Require(close_nid_postfix(pair[0]) == 0);
        waiter.join();
        Require(close_nid_postfix(pair[1]) == 0);
#ifdef _WIN32
        const bool accepted = result == 1 && revents == Invalid;
#else
        const bool accepted = result == 0 || (result == 1 && (revents & Invalid) != 0);
#endif
        if (!accepted) std::fprintf(stderr, "poll on a pipe closed during the wait returned %d (errno %d) with revents 0x%x in round %d\n", result, error, static_cast<unsigned>(static_cast<unsigned short>(revents)), attempt);
        Require(accepted);
    }
}

#ifdef _WIN32
static void PollsAPipeReplacedDuringTheWait() {
    const int null = open_nid_postfix("/dev/null", 2, 0);
    Require(null >= 0);
    int polledAgain = 0;
    for (int attempt = 0; attempt < 20; ++attempt) {
        int pair[2]{-1, -1};
        Require(pipe_nid_postfix(pair) == 0);
        GuestPollDescriptor entries[2]{{pair[0], In, 0}, {pair[0], In, 0}};
        const std::uint32_t count = attempt % 2 == 0 ? 1 : 2;
        int result = 0;
        std::atomic<bool> started{false};
        std::thread waiter([&] {
            started = true;
            result = poll_nid_postfix(entries, count, 10000);
        });
        while (!started) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        Require(dup2_nid_postfix(null, pair[0]) == pair[0]);
        waiter.join();
        int reported = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const short revents = entries[i].revents;
            Require(revents == 0 || revents == In || revents == Invalid);
            if (revents != 0) ++reported;
        }
        Require(result == reported && reported > 0);
        if (reported == static_cast<int>(count) && entries[0].revents == In && entries[count - 1].revents == In) ++polledAgain;
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    }
    Require(polledAgain > 0);
    Require(close_nid_postfix(null) == 0);
}

static void WaitsForAReplacementToBeRecorded() {
    const int unrecorded = ::_open("NUL", _O_RDONLY | _O_BINARY);
    Require(unrecorded > 2);
    GuestPollDescriptor alone{unrecorded, In, -1};
    Require(poll_nid_postfix(&alone, 1, 0) == 0 && alone.revents == 0);
    auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&alone, 1, 30) == 0 && alone.revents == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(25));

    int written[2]{-1, -1};
    Require(pipe_nid_postfix(written) == 0);
    const char byte = 1;
    Require(write_nid_postfix(written[1], &byte, 1) == 1);
    GuestPollDescriptor mixed[2]{{unrecorded, In, -1}, {written[0], In, 0}};
    start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(mixed, 2, 10000) == 1 && mixed[0].revents == 0 && mixed[1].revents == In);
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    Require(close_nid_postfix(written[0]) == 0 && close_nid_postfix(written[1]) == 0);

    for (const int first : {0, 1}) {
        int beside[2]{-1, -1};
        Require(pipe_nid_postfix(beside) == 0);
        GuestPollDescriptor both[2]{};
        both[first] = {unrecorded, In, 0};
        both[1 - first] = {beside[0], In, 0};
        int count = 0;
        std::atomic<bool> polling{false};
        std::thread poller([&] {
            polling = true;
            count = poll_nid_postfix(both, 2, 5000);
        });
        while (!polling) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        Require(close_nid_postfix(beside[0]) == 0);
        poller.join();
        Require(count == 1 && both[first].revents == 0 && both[1 - first].revents == Invalid);
        Require(close_nid_postfix(beside[1]) == 0);
    }

    const int null = open_nid_postfix("/dev/null", 2, 0);
    int pair[2]{-1, -1};
    Require(null >= 0 && pipe_nid_postfix(pair) == 0);
    GuestPollDescriptor entry{pair[0], In, 0};
    int result = 0;
    std::atomic<int> calls{0};
    std::atomic<bool> returned{false};
    std::thread waiter([&] {
        do {
            ++calls;
            result = poll_nid_postfix(&entry, 1, -1);
        } while (entry.revents == Invalid);
        returned = true;
    });
    while (calls == 0) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    Require(::_dup2(unrecorded, pair[0]) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const int settled = calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Require(calls == settled && !returned);
    Require(dup2_nid_postfix(null, pair[0]) == pair[0]);
    waiter.join();
    Require(result == 1 && entry.revents == In);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(null) == 0);
    Require(::_close(unrecorded) == 0);
}

static bool RefusesDescriptor(int descriptor, int timeout) {
    GuestPollDescriptor entry{descriptor, In, 0};
    try {
        do {
            poll_nid_postfix(&entry, 1, timeout);
        } while (entry.revents == Invalid);
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).find("is neither a socket, a pipe") != std::string::npos;
    }
    return false;
}

static void RefusesAMessageQueue() {
    constexpr int CreateReadWrite = 0x202;
    const int queue = kmq_open_nid_postfix("/anyps5-poll", CreateReadWrite, 0600, nullptr);
    Require(queue > 2 && kmq_unlink_nid_postfix("/anyps5-poll") == 0);
    const int copy = dup_nid_postfix(queue);
    const int above = fcntl_nid_postfix(queue, 0, 40);
    Require(copy > 2 && above >= 40);
    for (const int descriptor : {queue, copy, above}) {
        for (const int timeout : {0, 20, -1}) Require(RefusesDescriptor(descriptor, timeout));
    }
    for (const int timeout : {5000, -1}) {
        int pair[2]{-1, -1};
        Require(pipe_nid_postfix(pair) == 0);
        std::atomic<bool> started{false};
        bool refused = false;
        std::thread waiter([&] {
            started = true;
            refused = RefusesDescriptor(pair[0], timeout);
        });
        while (!started) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        Require(dup2_nid_postfix(queue, pair[0]) == pair[0]);
        waiter.join();
        Require(refused && RefusesDescriptor(pair[0], 0));
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    }
    const int null = open_nid_postfix("/dev/null", 2, 0);
    Require(null >= 0 && dup2_nid_postfix(null, copy) == copy);
    GuestPollDescriptor entry{copy, In, 0};
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == In);
    for (const int descriptor : {queue, copy, above, null}) Require(close_nid_postfix(descriptor) == 0);
}

static void PollsAPipeWhileItIsReplaced() {
    constexpr int PollerCount = 3;
    const int null = open_nid_postfix("/dev/null", 2, 0);
    int pair[2]{-1, -1};
    Require(null >= 0 && pipe_nid_postfix(pair) == 0);
    const int target = dup_nid_postfix(pair[0]);
    Require(target > 2);
    std::atomic<int> round{0};
    std::atomic<int> finished{0};
    std::atomic<bool> done{false};
    std::vector<std::thread> pollers;
    for (int i = 0; i < PollerCount; ++i) {
        pollers.emplace_back([&] {
            for (int mine = 1;; ++mine) {
                while (round < mine) {
                    if (done) return;
                    std::this_thread::yield();
                }
                GuestPollDescriptor entry{target, In, -1};
                while (poll_nid_postfix(&entry, 1, 0) != 1 || entry.revents != In) {
                    Require(entry.revents == 0 || entry.revents == Invalid);
                }
                ++finished;
            }
        });
    }
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (std::chrono::steady_clock::now() < end) {
        Require(dup2_nid_postfix(pair[0], target) == target);
        finished = 0;
        ++round;
        const auto replace = std::chrono::steady_clock::now() + std::chrono::microseconds(round % 8);
        while (std::chrono::steady_clock::now() < replace) {}
        Require(dup2_nid_postfix(null, target) == target);
        while (finished < PollerCount) std::this_thread::yield();
    }
    done = true;
    for (auto& poller : pollers) poller.join();
    for (const int descriptor : {target, pair[0], pair[1], null}) Require(close_nid_postfix(descriptor) == 0);
}
#endif

#ifdef __linux__
static void PollsAPipeClosedBeforeItsStatusQuery() {
    int pair[2]{-1, -1};
    Require(pipe_nid_postfix(pair) == 0);
    GuestPollDescriptor entry{pair[0], In, 0};
    closeBeforeStatusQuery = pair[0];
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == Invalid);
    Require(closeBeforeStatusQuery == -1);
    Require(close_nid_postfix(pair[1]) == 0);
}
#endif

static void PollsASocketClosedDuringTheWait() {
    for (int attempt = 0; attempt < 20; ++attempt) {
        const int socket = socket_nid_postfix(2, 2, 0);
        Require(socket >= 0);
        int result = 0;
        short revents = 0;
        std::atomic<bool> started{false};
        std::thread waiter([&] {
            GuestPollDescriptor entry{socket, In, 0};
            started = true;
            result = poll_nid_postfix(&entry, 1, 200);
            revents = entry.revents;
        });
        while (!started) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::microseconds(1000 + attempt * 100));
        Require(close_nid_postfix(socket) == 0);
        waiter.join();
        Require(result == 1 && revents == Invalid);
    }
}

static void ReusedDescriptorNumberIsPolledFresh() {
    const int held = socket_nid_postfix(2, 2, 0);
    Require(held >= 0);
    const int closed = socket_nid_postfix(2, 2, 0);
    Require(closed > held);
    Require(close_nid_postfix(closed) == 0);
    const int reused = socket_nid_postfix(2, 2, 0);
    Require(reused == closed);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(reused, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(reused, address.data(), &size) == 0);
    Require(connect_nid_postfix(reused, address.data(), address.size()) == 0);
    Require(send_nid_postfix(reused, "r", 1, 0) == 1);
    GuestPollDescriptor entry{reused, In, 0};
    Require(poll_nid_postfix(&entry, 1, 1000) == 1 && (entry.revents & In) != 0);
    char byte{};
    Require(recv_nid_postfix(reused, &byte, sizeof(byte), 0) == 1 && byte == 'r');
    Require(close_nid_postfix(reused) == 0 && close_nid_postfix(held) == 0);
}

static void RejectsReadinessAfterSocketClose() {
    for (int attempt = 0; attempt < 20; ++attempt) {
        const int receiver = socket_nid_postfix(2, 2, 0);
        Require(receiver >= 0);
        std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
        Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
        std::uint32_t size = address.size();
        Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0);
        const int alias = dup_nid_postfix(receiver);
        Require(alias >= 0);
        const NativeSocket sender = ::socket(AF_INET, SOCK_DGRAM, 0);
        Require(sender != NativeInvalid);
        sockaddr_in destination{};
        destination.sin_family = AF_INET;
        std::memcpy(&destination.sin_port, address.data() + 2, 2);
        std::memcpy(&destination.sin_addr, address.data() + 4, 4);
        GuestPollDescriptor entry{receiver, In, 0};
        std::atomic<bool> started{false};
        int result = -1;
        std::thread waiter([&] {
            started = true;
            result = poll_nid_postfix(&entry, 1, 200);
        });
        while (!started) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        Require(close_nid_postfix(receiver) == 0);
        Require(::sendto(sender, "x", 1, 0, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) == 1);
        waiter.join();
        CloseNative(sender);
        Require(close_nid_postfix(alias) == 0);
        Require(result == 1 && entry.revents == Invalid);
    }
}
static void IgnoresEventBitsSocketsPipesAndKqueuesDoNotKnow() {
    constexpr int UnixDomain = 1, Stream = 1;
    constexpr short Extend = 0x200, Attribute = 0x400, IgnoreEof = 0x2000;
    int pair[2];
    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(write_nid_postfix(pipe[1], "x", 1) == 1);
    const int queue = kqueue_nid_postfix();
    Require(queue >= 0);
    GuestPollDescriptor entries[5]{
        {pair[0], static_cast<short>(In | Extend), -1},
        {pair[1], static_cast<short>(Out | Attribute), -1},
        {pipe[0], static_cast<short>(In | Extend), -1},
        {pipe[1], static_cast<short>(Out | Attribute), -1},
        {queue, static_cast<short>(In | Extend), -1}};
    Require(poll_nid_postfix(entries, 5, 0) == 4);
    Require(entries[0].revents == In && entries[1].revents == Out && entries[2].revents == In && entries[3].revents == Out && entries[4].revents == 0);
    GuestPollDescriptor unknownOnly[2]{{pipe[0], Extend, -1}, {queue, Extend, -1}};
    Require(poll_nid_postfix(unknownOnly, 2, 0) == 0 && unknownOnly[0].revents == 0 && unknownOnly[1].revents == 0);
    const auto added = UserEvent(EvAdd | EvClear, 0);
    Require(kevent_nid_postfix(queue, &added, 1, nullptr, 0, nullptr) == 0);
    const auto triggered = UserEvent(0, NoteTrigger);
    Require(kevent_nid_postfix(queue, &triggered, 1, nullptr, 0, nullptr) == 0);
    GuestPollDescriptor triggeredQueue{queue, static_cast<short>(In | Extend | IgnoreEof), -1};
    Require(poll_nid_postfix(&triggeredQueue, 1, 0) == 1 && triggeredQueue.revents == In);
    Require(close_nid_postfix(pipe[0]) == 0);
    GuestPollDescriptor closed{pipe[0], static_cast<short>(In | Extend | IgnoreEof), -1};
    Require(poll_nid_postfix(&closed, 1, 0) == 1 && closed.revents == Invalid);
    for (const int descriptor : {pair[0], pair[1], pipe[1], queue}) Require(close_nid_postfix(descriptor) == 0);
}

static void PollsIgnoringEof() {
    constexpr int UnixDomain = 1, Stream = 1;
    constexpr short IgnoreEof = 0x2000;
    int ended[2];
    Require(pipe_nid_postfix(ended) == 0);
    Require(close_nid_postfix(ended[1]) == 0);
    GuestPollDescriptor reader{ended[0], static_cast<short>(In | ReadNormal | IgnoreEof), -1};
    Require(poll_nid_postfix(&reader, 1, 0) == 0 && reader.revents == 0);
    reader.events = In;
    Require(poll_nid_postfix(&reader, 1, 0) == 1 && reader.revents == (In | Hup));
    reader.events = static_cast<short>(In | IgnoreEof);
    auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&reader, 1, 50) == 0 && reader.revents == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    int queued[2];
    Require(pipe_nid_postfix(queued) == 0);
    Require(write_nid_postfix(queued[1], "x", 1) == 1 && close_nid_postfix(queued[1]) == 0);
    GuestPollDescriptor buffered{queued[0], static_cast<short>(In | ReadNormal | IgnoreEof), -1};
    Require(poll_nid_postfix(&buffered, 1, 0) == 1 && buffered.revents == (In | ReadNormal));
    int unread[2];
    Require(pipe_nid_postfix(unread) == 0);
    Require(close_nid_postfix(unread[0]) == 0);
    GuestPollDescriptor writer{unread[1], static_cast<short>(Out | IgnoreEof), -1};
    Require(poll_nid_postfix(&writer, 1, 0) == 1 && writer.revents == Out);
    writer.events = Out;
    Require(poll_nid_postfix(&writer, 1, 0) == 1 && writer.revents == Hup);
    writer.events = static_cast<short>(In | ReadNormal | IgnoreEof);
    Require(poll_nid_postfix(&writer, 1, 0) == 0 && writer.revents == 0);
    for (const int descriptor : {ended[0], queued[0], unread[1]}) Require(close_nid_postfix(descriptor) == 0);

    int pair[2];
    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[1], "ab", 2, 0) == 2 && shutdown_nid_postfix(pair[1], 1) == 0);
    GuestPollDescriptor socket{pair[0], static_cast<short>(In | ReadNormal | IgnoreEof), -1};
    Require(poll_nid_postfix(&socket, 1, 0) == 1 && socket.revents == (In | ReadNormal));
    char bytes[2]{};
    Require(recv_nid_postfix(pair[0], bytes, sizeof(bytes), 0) == 2);
    Require(poll_nid_postfix(&socket, 1, 0) == 0 && socket.revents == 0);
    socket.events = In;
    Require(poll_nid_postfix(&socket, 1, 0) == 1 && socket.revents == In);
    socket.events = static_cast<short>(In | Out | IgnoreEof);
    Require(poll_nid_postfix(&socket, 1, 0) == 1 && socket.revents == Out);
    int other[2];
    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, other) == 0);
    GuestPollDescriptor waits[2]{{pair[0], static_cast<short>(In | IgnoreEof), -1}, {other[0], In, -1}};
    start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(waits, 2, 50) == 0 && waits[0].revents == 0 && waits[1].revents == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    std::thread sender([&other] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Require(send_nid_postfix(other[1], "c", 1, 0) == 1);
    });
    start = std::chrono::steady_clock::now();
    const int woken = poll_nid_postfix(waits, 2, -1);
    const auto waited = std::chrono::steady_clock::now() - start;
    sender.join();
    Require(woken == 1 && waits[0].revents == 0 && waits[1].revents == In);
    Require(waited >= std::chrono::milliseconds(20));
    Require(shutdown_nid_postfix(pair[0], 1) == 0);
    socket.events = In;
    Require(poll_nid_postfix(&socket, 1, 0) == 1 && socket.revents == (In | Hup));
    socket.events = static_cast<short>(In | Out | IgnoreEof);
    Require(poll_nid_postfix(&socket, 1, 0) == 1 && socket.revents == Out);
    socket.events = static_cast<short>(In | IgnoreEof);
    Require(poll_nid_postfix(&socket, 1, 0) == 0 && socket.revents == 0);
    for (const int descriptor : {pair[0], pair[1], other[0], other[1]}) Require(close_nid_postfix(descriptor) == 0);

    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3 && shutdown_nid_postfix(pair[0], 0) == 0);
    GuestPollDescriptor flushed{pair[0], static_cast<short>(In | IgnoreEof), -1};
    Require(poll_nid_postfix(&flushed, 1, 0) == 0 && flushed.revents == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}

static void PollsIgnoringEofByWhatIsQueued() {
    constexpr int UnixDomain = 1, Stream = 1, Datagram = 2, SocketLevel = 0xffff, ReceiveLowWater = 0x1004;
    constexpr short IgnoreEof = 0x2000;
    const short readable = static_cast<short>(In | ReadNormal | IgnoreEof);
    int pair[2];
    char byte = 0;
#ifndef __APPLE__
    constexpr int SequencedPacket = 5;
    Require(socketpair_nid_postfix(UnixDomain, SequencedPacket, 0, pair) == 0);
    Require(send_nid_postfix(pair[1], "x", 1, 0) == 1 && shutdown_nid_postfix(pair[1], 1) == 0);
    GuestPollDescriptor record{pair[0], readable, -1};
    Require(poll_nid_postfix(&record, 1, 1000) == 1 && record.revents == (In | ReadNormal));
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 'x');
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    record.events = In;
    Require(poll_nid_postfix(&record, 1, 0) == 1 && record.revents == In);
    for (const int descriptor : {pair[0], pair[1]}) Require(close_nid_postfix(descriptor) == 0);
#endif

    Require(socketpair_nid_postfix(UnixDomain, Stream, 0, pair) == 0);
    const int lowWater = 3;
    Require(setsockopt_nid_postfix(pair[0], SocketLevel, ReceiveLowWater, &lowWater, sizeof(lowWater)) == 0);
    Require(send_nid_postfix(pair[1], "ab", 2, 0) == 2);
    GuestPollDescriptor marked{pair[0], readable, -1};
    Require(poll_nid_postfix(&marked, 1, 0) == 0 && marked.revents == 0);
    Require(poll_nid_postfix(&marked, 1, 30) == 0 && marked.revents == 0);
    Require(send_nid_postfix(pair[1], "c", 1, 0) == 1);
    Require(poll_nid_postfix(&marked, 1, 1000) == 1 && marked.revents == (In | ReadNormal));
    for (const int descriptor : {pair[0], pair[1]}) Require(close_nid_postfix(descriptor) == 0);

    const int receiver = socket_nid_postfix(2, Datagram, 0);
    const int sender = socket_nid_postfix(2, Datagram, 0);
    Require(receiver >= 0 && sender >= 0);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0);
    GuestPollDescriptor datagram{receiver, readable, -1};
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    Require(sendto_nid_postfix(sender, "", 0, 0, address.data(), size) == 0);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 0);
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    const int datagramLowWater = 2;
    Require(setsockopt_nid_postfix(receiver, SocketLevel, ReceiveLowWater, &datagramLowWater, sizeof(datagramLowWater)) == 0);
    Require(sendto_nid_postfix(sender, "y", 1, 0, address.data(), size) == 1);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'y');
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    for (const int descriptor : {receiver, sender}) Require(close_nid_postfix(descriptor) == 0);

    const int listener = socket_nid_postfix(2, Stream, 0);
    Require(listener >= 0);
    address = {16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0 && listen_nid_postfix(listener, 1) == 0);
    GuestPollDescriptor pending{listener, readable, -1};
    Require(poll_nid_postfix(&pending, 1, 0) == 0 && pending.revents == 0);
    const int client = socket_nid_postfix(2, Stream, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    Require(poll_nid_postfix(&pending, 1, 1000) == 1 && pending.revents == (In | ReadNormal));
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    Require(poll_nid_postfix(&pending, 1, 0) == 0 && pending.revents == 0);

    Require(shutdown_nid_postfix(server, 0) == 0);
    GuestPollDescriptor failed{server, static_cast<short>(In | IgnoreEof), -1};
    Require(poll_nid_postfix(&failed, 1, 0) == 0 && failed.revents == 0);
    const std::int32_t abortive[2] = {1, 0};
    Require(setsockopt_nid_postfix(client, SocketLevel, 0x80, abortive, sizeof(abortive)) == 0 && close_nid_postfix(client) == 0);
#ifndef _WIN32
    Require(poll_nid_postfix(&failed, 1, 1000) == 1 && failed.revents == In);
#endif
    for (const int descriptor : {server, listener}) Require(close_nid_postfix(descriptor) == 0);
}

static void PollsLowWaterOnRecordSockets() {
    constexpr int Inet = 2, Datagram = 2;
    constexpr int SocketLevel = 0xffff, ReceiveLowWater = 0x1004;
    constexpr short IgnoreEof = 0x2000;
    const short readable = static_cast<short>(In | ReadNormal | IgnoreEof);
    auto setLowWater = [](int descriptor, int mark) {
        Require(setsockopt_nid_postfix(descriptor, SocketLevel, ReceiveLowWater, &mark, sizeof(mark)) == 0);
    };
    const int receiver = socket_nid_postfix(Inet, Datagram, 0);
    const int sender = socket_nid_postfix(Inet, Datagram, 0);
    Require(receiver >= 0 && sender >= 0);
    std::array<unsigned char, 16> address{16, Inet, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0);
    GuestPollDescriptor datagram{receiver, readable, -1};
    char byte = 0;
    setLowWater(receiver, 2);
    Require(sendto_nid_postfix(sender, "a", 1, 0, address.data(), size) == 1);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'a');
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    setLowWater(receiver, 16);
    Require(sendto_nid_postfix(sender, "", 0, 0, address.data(), size) == 0);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 0);
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
#ifdef __linux__
    setLowWater(receiver, 20);
    Require(sendto_nid_postfix(sender, "a", 1, 0, address.data(), size) == 1);
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    const auto unreadyStart = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&datagram, 1, 30) == 0 && datagram.revents == 0);
    Require(std::chrono::steady_clock::now() - unreadyStart >= std::chrono::milliseconds(25));
    Require(sendto_nid_postfix(sender, "b", 1, 0, address.data(), size) == 1);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'a');
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'b');
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    setLowWater(receiver, 17);
    Require(sendto_nid_postfix(sender, "", 0, 0, address.data(), size) == 0);
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    Require(sendto_nid_postfix(sender, "z", 1, 0, address.data(), size) == 1);
    Require(poll_nid_postfix(&datagram, 1, 1000) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 0);
    Require(poll_nid_postfix(&datagram, 1, 0) == 1 && datagram.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'z');
    Require(poll_nid_postfix(&datagram, 1, 0) == 0 && datagram.revents == 0);
    Require(sendto_nid_postfix(sender, "p", 1, 0, address.data(), size) == 1);
    void* page = nullptr;
    Require(sceKernelMapFlexibleMemory(&page, 0x4000, 3, 0) == 0 && page != nullptr);
    auto* readOnly = static_cast<GuestPollDescriptor*>(page);
    *readOnly = {receiver, readable, 7};
    Require(sceKernelMprotect(page, 0x4000, 1) == 0);
    *__error_nid_postfix() = 0;
    Require(poll_nid_postfix(readOnly, 1, 0) == -1 && *__error_nid_postfix() == 14);
    Require(readOnly->descriptor == receiver && readOnly->events == readable && readOnly->revents == 7);
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'p');
#else
    setLowWater(receiver, 17);
    Require(sendto_nid_postfix(sender, "q", 1, 0, address.data(), size) == 1);
    bool datagramThrew = false;
    try {
        poll_nid_postfix(&datagram, 1, 1000);
    } catch (const std::runtime_error&) {
        datagramThrew = true;
    }
    Require(datagramThrew);
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'q');
#endif
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0);
#ifndef __APPLE__
    constexpr int SequencedPacket = 5;
    int pair[2];
    Require(socketpair_nid_postfix(1, SequencedPacket, 0, pair) == 0);
    setLowWater(pair[0], 2);
    GuestPollDescriptor record{pair[0], readable, -1};
    Require(send_nid_postfix(pair[1], "s", 1, 0) == 1);
    Require(poll_nid_postfix(&record, 1, 1000) == 1 && record.revents == (In | ReadNormal));
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 's');
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
#ifdef __linux__
    setLowWater(pair[0], 20);
    Require(send_nid_postfix(pair[1], "n", 1, 0) == 1);
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    Require(send_nid_postfix(pair[1], "o", 1, 0) == 1);
    Require(poll_nid_postfix(&record, 1, 1000) == 1 && record.revents == (In | ReadNormal));
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 'n');
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 'o');
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    setLowWater(pair[0], 17);
    const char none = 0;
    Require(send_nid_postfix(pair[1], &none, 0, 0) == 0);
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    Require(send_nid_postfix(pair[1], "t", 1, 0) == 1);
    Require(poll_nid_postfix(&record, 1, 1000) == 1 && record.revents == (In | ReadNormal));
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 0);
    Require(poll_nid_postfix(&record, 1, 0) == 1 && record.revents == (In | ReadNormal));
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 't');
    Require(poll_nid_postfix(&record, 1, 0) == 0 && record.revents == 0);
    int ending[2];
    Require(socketpair_nid_postfix(1, SequencedPacket, 0, ending) == 0);
    setLowWater(ending[0], 20);
    GuestPollDescriptor finalRecord{ending[0], readable, -1};
    Require(send_nid_postfix(ending[1], "e", 1, 0) == 1);
    Require(shutdown_nid_postfix(ending[1], 1) == 0);
    Require(poll_nid_postfix(&finalRecord, 1, 0) == 0 && finalRecord.revents == 0);
    Require(poll_nid_postfix(&finalRecord, 1, 30) == 0 && finalRecord.revents == 0);
    Require(recv_nid_postfix(ending[0], &byte, 1, 0) == 1 && byte == 'e');
    Require(poll_nid_postfix(&finalRecord, 1, 0) == 0 && finalRecord.revents == 0);
    Require(close_nid_postfix(ending[0]) == 0 && close_nid_postfix(ending[1]) == 0);
#elif defined(_WIN32)
    setLowWater(pair[0], 17);
    Require(send_nid_postfix(pair[1], "w", 1, 0) == 1);
    bool recordThrew = false;
    try {
        poll_nid_postfix(&record, 1, 0);
    } catch (const std::runtime_error&) {
        recordThrew = true;
    }
    Require(recordThrew);
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1 && byte == 'w');
#endif
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
#endif
}

#ifdef __linux__
extern "C" void GuestSocketPollRecordScanForTests_nid_no_patch(void (*hook)());
extern "C" void GuestSocketReceiveHeldForTests_nid_no_patch(void (*hook)());
extern "C" void GuestSocketPollScanBlockedForTests_nid_no_patch(void (*hook)());

static void PeeksOnRecordSocketsDoNotBlockEachOther() {
    constexpr int Peek = 0x2, DontWait = 0x80;
    for (const int type : {2, 5}) {
        int pair[2];
        Require(socketpair_nid_postfix(1, type, 0, pair) == 0);
        auto blocking = std::async(std::launch::async, [&pair] {
            char byte = 0;
            const std::int64_t result = recv_nid_postfix(pair[0], &byte, 1, Peek);
            return std::pair<std::int64_t, char>{result, byte};
        });
        Require(blocking.wait_for(std::chrono::milliseconds(50)) == std::future_status::timeout);
        auto nonblocking = std::async(std::launch::async, [&pair] {
            char byte = 0;
            const std::int64_t result = recv_nid_postfix(pair[0], &byte, 1, Peek | DontWait);
            return std::pair<std::int64_t, int>{result, *__error_nid_postfix()};
        });
        Require(nonblocking.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready);
        const auto [nonblockingResult, error] = nonblocking.get();
        Require(nonblockingResult == -1 && error == 35);
        Require(send_nid_postfix(pair[1], "k", 1, 0) == 1);
        Require(blocking.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
        const auto [peeked, byte] = blocking.get();
        Require(peeked == 1 && byte == 'k');
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    }
}

static int recordScanReceiver = -1;
static int recordScanSender = -1;
static std::atomic<int> recordScanConsumed{-2};
static std::thread recordScanThread;

static void StartRecordScanReceive() {
    recordScanThread = std::thread([] {
        std::array<char, 200> buffer{};
        const std::int64_t received = recv_nid_postfix(recordScanReceiver, buffer.data(), buffer.size(), 0x80);
        Require(received == 100 && buffer[0] == 'a');
        recordScanConsumed.store(static_cast<int>(received));
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    while (recordScanConsumed.load() == -2 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (recordScanConsumed.load() != -2) {
        std::array<char, 101> second{};
        second.fill('b');
        Require(send_nid_postfix(recordScanSender, second.data(), second.size(), 0) == 101);
    }
}

static void PollsRecordScanConsistently() {
    constexpr short IgnoreEof = 0x2000;
    const short readable = static_cast<short>(In | ReadNormal | IgnoreEof);
    constexpr int SocketLevel = 0xffff, ReceiveLowWater = 0x1004;
    int pair[2];
    Require(socketpair_nid_postfix(1, 2, 0, pair) == 0);
    const int lowWater = 130;
    Require(setsockopt_nid_postfix(pair[0], SocketLevel, ReceiveLowWater, &lowWater, sizeof(lowWater)) == 0);
    std::array<char, 100> first{};
    first.fill('a');
    Require(send_nid_postfix(pair[1], first.data(), first.size(), 0) == 100);
    recordScanReceiver = pair[0];
    recordScanSender = pair[1];
    recordScanConsumed.store(-2);
    GuestPollDescriptor entry{pair[0], readable, -1};
    GuestSocketPollRecordScanForTests_nid_no_patch(&StartRecordScanReceive);
    const int ready = poll_nid_postfix(&entry, 1, 0);
    GuestSocketPollRecordScanForTests_nid_no_patch(nullptr);
    recordScanThread.join();
    Require(ready == 0 && entry.revents == 0);
    Require(recordScanConsumed.load() == 100);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
}

static std::atomic<bool> receiveHeldEntered{false};
static std::atomic<bool> receiveHeldRelease{false};
static std::atomic<bool> scanBlockedEntered{false};

static void PauseRecordReceive() {
    if (receiveHeldEntered.exchange(true)) return;
    while (!receiveHeldRelease.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

static void RecordScanBlocked() {
    scanBlockedEntered.store(true);
}

static void PollsRecordLowWaterDuringReceive() {
    constexpr short IgnoreEof = 0x2000;
    const short readable = static_cast<short>(In | ReadNormal | IgnoreEof);
    constexpr int Inet = 2, Datagram = 2;
    constexpr int SocketLevel = 0xffff, ReceiveLowWater = 0x1004;
    const int receiver = socket_nid_postfix(Inet, Datagram, 0);
    const int sender = socket_nid_postfix(Inet, Datagram, 0);
    Require(receiver >= 0 && sender >= 0);
    std::array<unsigned char, 16> address{16, Inet, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(receiver, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0);
    const int lowWater = 20;
    Require(setsockopt_nid_postfix(receiver, SocketLevel, ReceiveLowWater, &lowWater, sizeof(lowWater)) == 0);
    for (const char value : {'a', 'b', 'c'})
        Require(sendto_nid_postfix(sender, &value, 1, 0, address.data(), size) == 1);
    GuestPollDescriptor entry{receiver, readable, -1};
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == (In | ReadNormal));
    receiveHeldEntered.store(false);
    receiveHeldRelease.store(false);
    scanBlockedEntered.store(false);
    GuestSocketReceiveHeldForTests_nid_no_patch(&PauseRecordReceive);
    GuestSocketPollScanBlockedForTests_nid_no_patch(&RecordScanBlocked);
    std::int64_t received = -1;
    char byte = 0;
    std::thread receiving([&] {
        received = recv_nid_postfix(receiver, &byte, 1, 0);
    });
    const auto entered = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!receiveHeldEntered.load() && std::chrono::steady_clock::now() < entered)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(receiveHeldEntered.load());
    auto scanning = std::async(std::launch::async, [&entry] {
        return poll_nid_postfix(&entry, 1, 0);
    });
    const auto contended = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!scanBlockedEntered.load() && std::chrono::steady_clock::now() < contended)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(scanBlockedEntered.load());
    receiveHeldRelease.store(true);
    receiving.join();
    GuestSocketReceiveHeldForTests_nid_no_patch(nullptr);
    GuestSocketPollScanBlockedForTests_nid_no_patch(nullptr);
    const int ready = scanning.get();
    Require(received == 1 && byte == 'a');
    Require(ready == 1 && entry.revents == (In | ReadNormal));
    Require(poll_nid_postfix(&entry, 1, 0) == 1 && entry.revents == (In | ReadNormal));
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'b');
    Require(recv_nid_postfix(receiver, &byte, 1, 0) == 1 && byte == 'c');
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0);
}
#endif

int main() {
    Require(RaiseProcessPriority());
    for (const int descriptor : {0, 1, 2}) StandardDescriptorFile(descriptor);
    PollsUrgentData();
    PollsAStreamWhosePeerClosed();
    PollsAResetStream();
    PollsAPipeClosedDuringTheWait();
#ifdef _WIN32
    PollsAPipeReplacedDuringTheWait();
    WaitsForAReplacementToBeRecorded();
    PollsAPipeWhileItIsReplaced();
    RefusesAMessageQueue();
#endif
#ifdef __linux__
    PollsAPipeClosedBeforeItsStatusQuery();
#endif
#if defined(__linux__) || defined(__APPLE__)
    PollsANeverConnectedStream();
#endif
    PollsAHungUpSocketWithoutPollout();
    IgnoresEventBitsSocketsPipesAndKqueuesDoNotKnow();
    PollsIgnoringEof();
    PollsIgnoringEofByWhatIsQueued();
    PollsLowWaterOnRecordSockets();
#ifdef __linux__
    PeeksOnRecordSocketsDoNotBlockEachOther();
    PollsRecordScanConsistently();
    PollsRecordLowWaterDuringReceive();
#endif
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0 && listener < 1024);
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    Require(listen_nid_postfix(listener, 4) == 0);
    GuestPollDescriptor single{listener, In, -1};
    Require(poll_nid_postfix(&single, 1, 0) == 0 && single.revents == 0);
    const auto start = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&single, 1, 50) == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40));
    const int client = socket_nid_postfix(2, 1, 0);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    Require(poll_nid_postfix(&single, 1, 1000) == 1 && single.revents == In);
    const int server = accept_nid_postfix(listener, nullptr, nullptr);
    Require(server >= 0);
    GuestPollDescriptor pair[3]{{server, In, 0}, {-1, In, 7}, {client, Out, 0}};
    Require(poll_nid_postfix(pair, 3, 1000) == 1);
    Require(pair[0].revents == 0 && pair[1].revents == 0 && pair[2].revents == Out);
    const char message[] = "poll";
    Require(send_nid_postfix(client, message, sizeof(message), 0) == sizeof(message));
    pair[2].events = In;
    Require(poll_nid_postfix(pair, 3, 1000) == 1 && pair[0].revents == In && pair[2].revents == 0);
    char buffer[8]{};
    Require(recv_nid_postfix(server, buffer, sizeof(buffer), 0) == sizeof(message));
    Require(close_nid_postfix(client) == 0);
    Require(poll_nid_postfix(pair, 1, 1000) == 1 && (pair[0].revents & (In | Hup)) != 0);
    Require(recv_nid_postfix(server, buffer, sizeof(buffer), 0) == 0);
    GuestPollDescriptor closed[2]{{client, In, 0}, {listener, In, 0}};
    Require(poll_nid_postfix(closed, 2, -1) == 1 && closed[0].revents == Invalid && closed[1].revents == 0);
    Require(poll_nid_postfix(nullptr, 0, 10) == 0);
    const auto shortWaitStart = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) Require(poll_nid_postfix(nullptr, 0, 1) == 0);
    const auto shortWait = std::chrono::steady_clock::now() - shortWaitStart;
    Require(shortWait >= std::chrono::milliseconds(20) && shortWait < std::chrono::milliseconds(200));
    Require(poll_nid_postfix(nullptr, 1, 0) == -1 && *__error_nid_postfix() == 14);
    Require(poll_nid_postfix(&single, 1, -2) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(poll_nid_postfix(reinterpret_cast<GuestPollDescriptor*>(std::uintptr_t{0x10}), 1, 0) == -1 && *__error_nid_postfix() == 14);
    GuestResourceLimit fileLimit{};
    Require(getrlimit_nid_postfix(8, &fileLimit) == 0);
    if (fileLimit.rlim_max < 0xffffffff) {
        *__error_nid_postfix() = 0;
        Require(poll_nid_postfix(&single, 0xffffffffu, 0) == -1 && *__error_nid_postfix() == 22);
        *__error_nid_postfix() = 0;
        Require(poll_nid_postfix(nullptr, 0xffffffffu, 0) == -1 && *__error_nid_postfix() == 22);
    }
    if (fileLimit.rlim_max >= 1024 && fileLimit.rlim_max < 100000) {
        const auto atLimit = static_cast<std::uint32_t>(fileLimit.rlim_max);
        *__error_nid_postfix() = 0;
        Require(poll_nid_postfix(nullptr, atLimit, 0) == -1 && *__error_nid_postfix() == 14);
        *__error_nid_postfix() = 0;
        Require(poll_nid_postfix(nullptr, atLimit + 1, 0) == -1 && *__error_nid_postfix() == 22);
        *__error_nid_postfix() = 0;
        Require(poll_nid_postfix(reinterpret_cast<GuestPollDescriptor*>(std::uintptr_t{0x10}), atLimit + 1, 0) == -1 && *__error_nid_postfix() == 22);
    }
#ifndef _WIN32
    GuestPollDescriptor allocated[3]{{-1, In, 5}, {-1, In, 6}, {-1, In, 7}};
    failAllocationOfSize = sizeof(allocated);
    *__error_nid_postfix() = 0;
    Require(poll_nid_postfix(allocated, 3, 0) == -1 && *__error_nid_postfix() == 12);
    Require(failAllocationOfSize == 0);
    Require(allocated[0].revents == 5 && allocated[1].revents == 6 && allocated[2].revents == 7);
    Require(poll_nid_postfix(allocated, 3, 0) == 0 && allocated[0].revents == 0);
#endif
    void* page = nullptr;
    Require(sceKernelMapFlexibleMemory(&page, 0x4000, 3, 0) == 0 && page != nullptr);
    auto* readOnly = static_cast<GuestPollDescriptor*>(page);
    *readOnly = {-1, In, 7};
    Require(sceKernelMprotect(page, 0x4000, 1) == 0);
    *__error_nid_postfix() = 0;
    Require(poll_nid_postfix(readOnly, 1, 0) == -1 && *__error_nid_postfix() == 14);
    Require(readOnly->descriptor == -1 && readOnly->revents == 7);
    TestPipes(listener);
    PollsFilesAndDirectories(listener);
    Require(close_nid_postfix(server) == 0);
    for (const char* path : {"/dev/urandom", "/dev/random"}) {
        const int random = open_nid_postfix(path, 0, 0);
        Require(random >= 0);
        GuestPollDescriptor device{random, static_cast<short>(In | Out | Priority), -1};
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == In);
        device.events = static_cast<short>(ReadNormal | Out);
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == ReadNormal);
        device.events = static_cast<short>(Out | Priority | ReadBand | WriteBand);
        Require(poll_nid_postfix(&device, 1, -1) == 1 && device.revents == (Out | Priority | ReadBand | WriteBand));
        device.events = static_cast<short>(Out | UnknownEvent);
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == (Out | UnknownEvent));
        device.events = UnknownEvent;
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == UnknownEvent);
        device.events = static_cast<short>(In | UnknownEvent);
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == In);
        device.events = static_cast<short>(Out | Hup | UnknownEvent);
        Require(poll_nid_postfix(&device, 1, 0) == 1 && device.revents == (Hup | UnknownEvent));
        GuestPollDescriptor mixed[2]{{listener, In, 0}, {random, Out, 0}};
        Require(poll_nid_postfix(mixed, 2, -1) == 1 && mixed[0].revents == 0 && mixed[1].revents == Out);
        Require(close_nid_postfix(random) == 0);
    }
    GuestPollDescriptor console[3]{{0, static_cast<short>(In | ReadNormal | Out), -1}, {1, static_cast<short>(In | Out | WriteBand), -1}, {2, Out, -1}};
    Require(poll_nid_postfix(console, 3, 0) == 2);
    Require(console[0].revents == 0 && console[1].revents == Out && console[2].revents == Out);
    GuestPollDescriptor input{0, In, -1};
    const auto inputStart = std::chrono::steady_clock::now();
    Require(poll_nid_postfix(&input, 1, 30) == 0 && input.revents == 0);
    Require(std::chrono::steady_clock::now() - inputStart >= std::chrono::milliseconds(25));
    PollsKqueues(listener);
    PollsKsemIds();
    NeverReportsWriteBandOnSocketsAndPipes();
    Require(close_nid_postfix(listener) == 0);
    PollsASocketClosedDuringTheWait();
    RejectsReadinessAfterSocketClose();
    ReusedDescriptorNumberIsPolledFresh();
    PollsSocketsShutForReading();
}

#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#ifndef _WIN32
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

constexpr int Inet = 2;
constexpr int Unix = 1;
constexpr int Stream = 1;
constexpr int SocketLevel = 0xffff;
constexpr int Rights = 1;
constexpr int ReceiveTimeout = 0x1006;
constexpr int Linger = 0x80;
constexpr int WaitAll = 0x40;
constexpr int Peek = 0x2;
constexpr int DontWait = 0x80;
constexpr int SetStatusFlags = 4;
constexpr int NonBlocking = 4;
constexpr std::uint64_t QueuedRequest = 0x4004667f;
constexpr int WouldBlock = 35;
constexpr int ConnectionReset = 54;
constexpr int RaisedSignal = 30;
constexpr int ShutRead = 0;
constexpr int ShutWrite = 1;
constexpr std::size_t RequestSize = 8;
constexpr std::chrono::milliseconds Timeout{200};
constexpr std::chrono::milliseconds LeastWait{150};
constexpr std::chrono::milliseconds SplitDelay{60};
constexpr std::chrono::milliseconds Prompt{1000};
constexpr std::chrono::milliseconds RescueDelay{2000};
constexpr std::chrono::milliseconds AmpleTimeout{15000};
constexpr std::chrono::milliseconds SharedTimeout{500};
constexpr std::size_t Readers = 8;
constexpr std::size_t LargeRequest = 4096;
constexpr std::size_t SharedStreams = 6;
constexpr int SharedRounds = 3;
constexpr std::chrono::milliseconds RaceTimeout{100};
constexpr std::chrono::milliseconds RaceStart{20};
constexpr int RaceRounds = 10;
constexpr int ResetRounds = 400;
constexpr std::chrono::seconds ResetTime{5};
constexpr std::size_t ResetReaders = 3;
constexpr std::chrono::seconds StepLimit{20};

using Clock = std::chrono::steady_clock;

static std::atomic<int> failures{0};
static std::atomic<int> steps{0};

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "wait-all setup failed at line %d, errno %d\n", line, *__error_nid_postfix());
    std::abort();
}
#define Require(value) Check((value), __LINE__)

struct Pair {
    int receiver = -1;
    int sender = -1;
    ~Pair() {
        if (receiver >= 0) close_nid_postfix(receiver);
        if (sender >= 0) close_nid_postfix(sender);
    }
};

static void Connect(Pair& pair, int family) {
    ++steps;
    if (family == Unix) {
        int descriptors[2];
        Require(socketpair_nid_postfix(Unix, Stream, 0, descriptors) == 0);
        pair.receiver = descriptors[0];
        pair.sender = descriptors[1];
        return;
    }
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    std::array<std::uint8_t, 16> address{16, Inet, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), size) == 0 && listen_nid_postfix(listener, 1) == 0);
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    pair.sender = socket_nid_postfix(Inet, Stream, 0);
    Require(connect_nid_postfix(pair.sender, address.data(), address.size()) == 0);
    pair.receiver = accept_nid_postfix(listener, nullptr, nullptr);
    Require(pair.receiver >= 0 && close_nid_postfix(listener) == 0);
}

static void SetTimeout(int descriptor, std::chrono::milliseconds timeout) {
    const std::int64_t time[2]{timeout.count() / 1000, timeout.count() % 1000 * 1000};
    Require(setsockopt_nid_postfix(descriptor, SocketLevel, ReceiveTimeout, time, sizeof(time)) == 0);
}

static void Send(int descriptor, const char* data, std::size_t size) {
    Require(send_nid_postfix(descriptor, data, size, 0) == static_cast<std::int64_t>(size));
}

static void AwaitQueued(int descriptor) {
    char byte = 0;
    for (const auto deadline = Clock::now() + RescueDelay; recv_nid_postfix(descriptor, &byte, 1, Peek | DontWait) != 1;) {
        Require(*__error_nid_postfix() == WouldBlock && Clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void AwaitTaken(int descriptor) {
    int queued = 1;
    for (const auto deadline = Clock::now() + RescueDelay; queued != 0;) {
        Require(ioctl_nid_postfix(descriptor, QueuedRequest, &queued) == 0 && Clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(SplitDelay);
}

enum class Call { Recv, Recvfrom, Recvmsg, RecvmsgControl };

static std::int64_t Receive(Call call, int descriptor, char* buffer, int flags) {
    if (call == Call::Recv) return recv_nid_postfix(descriptor, buffer, RequestSize, flags);
    if (call == Call::Recvfrom) return recvfrom_nid_postfix(descriptor, buffer, RequestSize, flags, nullptr, nullptr);
    KernelIovec vectors[2]{{buffer, 5}, {buffer + 5, RequestSize - 5}};
    GuestMsghdr message{};
    message.iov = vectors;
    message.iovLength = 2;
    alignas(16) std::array<char, 64> control{};
    if (call == Call::RecvmsgControl) {
        message.control = control.data();
        message.controlLength = control.size();
    }
    return recvmsg_nid_postfix(descriptor, &message, flags);
}

class Rescue {
public:
    explicit Rescue(int descriptor) : m_thread([this, descriptor] {
        std::unique_lock lock(m_mutex);
        if (!m_done.wait_for(lock, RescueDelay, [this] { return m_finished; })) Send(descriptor, "--------", RequestSize);
    }) {}
    ~Rescue() {
        {
            std::lock_guard lock(m_mutex);
            m_finished = true;
        }
        m_done.notify_all();
        m_thread.join();
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_done;
    bool m_finished = false;
    std::thread m_thread;
};

static void Expect(std::int64_t result, const std::string& expected, const char* buffer, const std::string& step) {
    if (result == static_cast<std::int64_t>(expected.size()) && std::string(buffer, expected.size()) == expected) return;
    ++failures;
    std::fprintf(stderr, "wait-all: result %lld errno %d instead of %zu bytes for %s\n", static_cast<long long>(result),
        result < 0 ? *__error_nid_postfix() : 0, expected.size(), step.c_str());
}

static void ExpectError(std::int64_t result, int error, const std::string& step) {
    if (result == -1 && *__error_nid_postfix() == error) return;
    ++failures;
    std::fprintf(stderr, "wait-all: result %lld errno %d instead of errno %d for %s\n", static_cast<long long>(result),
        *__error_nid_postfix(), error, step.c_str());
}

static void ExpectWait(Clock::time_point start, bool waited, const std::string& step) {
    const auto elapsed = Clock::now() - start;
    if (waited ? elapsed >= LeastWait : elapsed < LeastWait) return;
    ++failures;
    std::fprintf(stderr, "wait-all: returned after %lld ms for %s\n",
        static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()), step.c_str());
}

static void ReceivesInMode(int family, Call call, bool nonblocking, int flags, const std::string& step) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, Timeout);
    if (nonblocking) Require(fcntl_nid_postfix(pair.receiver, SetStatusFlags, NonBlocking) == 0);
    char buffer[RequestSize]{};
    auto start = Clock::now();
    ExpectError(Receive(call, pair.receiver, buffer, flags), WouldBlock, "nothing queued, " + step);
    ExpectWait(start, !nonblocking && (flags & DontWait) == 0, "nothing queued, " + step);

    SetTimeout(pair.receiver, AmpleTimeout);
    Send(pair.sender, "123", 3);
    AwaitQueued(pair.receiver);
    {
        std::thread sender([&] {
            std::this_thread::sleep_for(SplitDelay);
            Send(pair.sender, "45", 2);
            std::this_thread::sleep_for(SplitDelay);
            Send(pair.sender, "678", 3);
        });
        const auto result = Receive(call, pair.receiver, buffer, flags);
        sender.join();
        Expect(result, "12345678", buffer, "three sends, " + step);
        if (result != static_cast<std::int64_t>(RequestSize)) return;
    }

    SetTimeout(pair.receiver, Timeout);
    Send(pair.sender, "abc", 3);
    AwaitQueued(pair.receiver);
    {
        const Rescue rescue(pair.sender);
        start = Clock::now();
        Expect(Receive(call, pair.receiver, buffer, flags), "abc", buffer, "a timeout after 3 bytes, " + step);
        ExpectWait(start, true, "a timeout after 3 bytes, " + step);
    }
}

static void PeerCloses(int family) {
    Pair pair;
    Connect(pair, family);
    char buffer[RequestSize]{};
    Send(pair.sender, "xy", 2);
    Require(shutdown_nid_postfix(pair.sender, ShutWrite) == 0);
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a peer that stopped sending");
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "", buffer, "the end of the stream");
}

static void PeerResets() {
    Pair pair;
    Connect(pair, Inet);
    char buffer[RequestSize]{};
    Send(pair.sender, "xy", 2);
    std::thread closer([&] {
        AwaitTaken(pair.receiver);
        const std::int32_t resetOnClose[2]{1, 0};
        Require(setsockopt_nid_postfix(pair.sender, SocketLevel, Linger, resetOnClose, sizeof(resetOnClose)) == 0);
        Require(close_nid_postfix(pair.sender) == 0);
        pair.sender = -1;
    });
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a reset after 2 bytes");
    closer.join();
    ExpectError(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), ConnectionReset, "the receive after the reset");
}

#ifndef _WIN32
static void UrgentDataArrives(Call call, const std::string& step) {
    ++steps;
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    std::array<std::uint8_t, 16> address{16, Inet, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(listener >= 0 && bind_nid_postfix(listener, address.data(), size) == 0 && listen_nid_postfix(listener, 1) == 0);
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    sockaddr_in native{};
    native.sin_family = AF_INET;
    native.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::memcpy(&native.sin_port, address.data() + 2, sizeof(native.sin_port));
    const int sender = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(sender >= 0 && ::connect(sender, reinterpret_cast<const sockaddr*>(&native), sizeof(native)) == 0);
    Pair pair;
    pair.receiver = accept_nid_postfix(listener, nullptr, nullptr);
    Require(pair.receiver >= 0 && close_nid_postfix(listener) == 0);
    SetTimeout(pair.receiver, AmpleTimeout);
    Require(::send(sender, "ab", 2, 0) == 2 && ::send(sender, "!", 1, MSG_OOB) == 1 && ::send(sender, "cdefgh", 6, 0) == 6);
    std::this_thread::sleep_for(SplitDelay);
    char buffer[RequestSize]{};
    Expect(Receive(call, pair.receiver, buffer, WaitAll), "ab", buffer, "urgent data after 2 bytes, " + step);
    if (sockatmark_nid_postfix(pair.receiver) != 1) {
        ++failures;
        std::fprintf(stderr, "wait-all: the receive passed the urgent mark, %s\n", step.c_str());
    }
    Expect(Receive(call, pair.receiver, buffer, 0), "cdefgh", buffer, "the data after the urgent byte, " + step);
    Require(::close(sender) == 0);
}
#endif

static void ReceiverShuts(int family) {
    Pair pair;
    Connect(pair, family);
    char buffer[RequestSize]{};
    Send(pair.sender, "xy", 2);
    const Rescue rescue(pair.sender);
    std::thread closer([&] {
        AwaitTaken(pair.receiver);
        Require(shutdown_nid_postfix(pair.receiver, ShutRead) == 0);
    });
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a receiver shut after 2 bytes");
    closer.join();
}

static void ReceiverCloses(int family) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, AmpleTimeout);
    Send(pair.sender, "xy", 2);
    Pair reusing;
    std::thread closer([&] {
        AwaitTaken(pair.receiver);
        const auto start = Clock::now();
        const int closed = std::exchange(pair.receiver, -1);
        Require(close_nid_postfix(closed) == 0 && Clock::now() - start < Prompt);
        Connect(reusing, Unix);
        Require(reusing.receiver == closed || reusing.sender == closed);
        Send(reusing.receiver, "??????", 6);
        Send(reusing.sender, "??????", 6);
        std::this_thread::sleep_for(SplitDelay);
        Send(pair.sender, "345678", 6);
    });
    char buffer[RequestSize]{};
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy345678", buffer, "a receiver closed after 2 bytes");
    closer.join();
    SetTimeout(pair.sender, AmpleTimeout);
    Expect(recv_nid_postfix(pair.sender, buffer, RequestSize, 0), "", buffer, "the peer of the closed receiver");
}

static void ReceiverClosesBeforeTheTimeout(int family) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, Timeout);
    Send(pair.sender, "xy", 2);
    const Rescue rescue(pair.sender);
    std::thread closer([&] {
        AwaitTaken(pair.receiver);
        Require(close_nid_postfix(std::exchange(pair.receiver, -1)) == 0);
    });
    char buffer[RequestSize]{};
    const auto start = Clock::now();
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a timeout after the receiver closed");
    ExpectWait(start, true, "a timeout after the receiver closed");
    closer.join();
}

static void DuplicateShutsAfterTheClose(int family) {
    Pair pair;
    Connect(pair, family);
    const int copy = dup_nid_postfix(pair.receiver);
    Require(copy >= 0);
    Send(pair.sender, "xy", 2);
    const Rescue rescue(pair.sender);
    std::thread closer([&] {
        AwaitTaken(pair.receiver);
        Require(close_nid_postfix(std::exchange(pair.receiver, -1)) == 0 && shutdown_nid_postfix(copy, ShutRead) == 0);
    });
    char buffer[RequestSize]{};
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a duplicate shut after the close");
    closer.join();
    Require(close_nid_postfix(copy) == 0);
}

struct Reader {
    std::array<char, LargeRequest> buffer{};
    std::int64_t result = 0;
    int error = 0;
    std::atomic<bool> done{false};
    std::thread thread;

    void Start(int descriptor, std::size_t size) {
        thread = std::thread([this, descriptor, size] {
            result = recv_nid_postfix(descriptor, buffer.data(), size, WaitAll);
            error = *__error_nid_postfix();
            done.store(true);
        });
    }
};

static bool Await(const auto& reached) {
    for (const auto deadline = Clock::now() + RescueDelay; !reached();) {
        if (Clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

static int Queued(int descriptor) {
    int queued = 0;
    Require(ioctl_nid_postfix(descriptor, QueuedRequest, &queued) == 0);
    return queued;
}

static bool AllDone(const std::array<Reader, Readers>& readers) {
    return Await([&] { return std::ranges::all_of(readers, [](const Reader& reader) { return reader.done.load(); }); });
}

static void ResetWhileOthersReceive() {
    int lost = 0;
    int rounds = 0;
    for (const auto end = Clock::now() + ResetTime; rounds == 0 || (rounds < ResetRounds && Clock::now() < end); ++rounds) {
        Pair pair;
        Connect(pair, Inet);
        std::array<Reader, ResetReaders> readers;
        for (auto& reader : readers) {
            reader.Start(pair.receiver, LargeRequest);
            Send(pair.sender, "x", 1);
        }
        Require(Await([&] { return Queued(pair.receiver) == 0; }));
        Send(pair.sender, "x", 1);
        const std::int32_t resetOnClose[2]{1, 0};
        Require(setsockopt_nid_postfix(pair.sender, SocketLevel, Linger, resetOnClose, sizeof(resetOnClose)) == 0);
        Require(close_nid_postfix(std::exchange(pair.sender, -1)) == 0);
        int resets = 0;
        for (auto& reader : readers) {
            reader.thread.join();
            if (reader.result == -1 && reader.error == ConnectionReset) ++resets;
        }
        char buffer[RequestSize]{};
        for (std::int64_t result = 1; result > 0;) {
            result = recv_nid_postfix(pair.receiver, buffer, RequestSize, 0);
            if (result == -1 && *__error_nid_postfix() == ConnectionReset) ++resets;
        }
        if (resets == 0) ++lost;
    }
    if (lost == 0) return;
    ++failures;
    std::fprintf(stderr, "wait-all: no receive reported the reset in %d of %d rounds\n", lost, rounds);
}

static void ReadersShareTheData(int family) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, AmpleTimeout);
    std::array<Reader, Readers> readers;
    for (auto& reader : readers) reader.Start(pair.receiver, RequestSize);
    for (std::size_t sent = 0; sent < Readers * RequestSize && Await([&] { return Queued(pair.receiver) == 0; }); ++sent) Send(pair.sender, "x", 1);
    if (!AllDone(readers)) Require(shutdown_nid_postfix(pair.sender, ShutWrite) == 0);
    for (auto& reader : readers) {
        reader.thread.join();
        *__error_nid_postfix() = reader.error;
        Expect(reader.result, std::string(RequestSize, 'x'), reader.buffer.data(), "readers that take each other's bytes");
    }
}

static void AReaderTakesTheLastByte(int family) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, SharedTimeout);
    std::array<Reader, Readers> readers;
    for (auto& reader : readers) reader.Start(pair.receiver, LargeRequest);
    std::int64_t sent = 0;
    const auto send = [&] {
        Send(pair.sender, "x", 1);
        ++sent;
    };
    while (sent < static_cast<std::int64_t>(Readers * RequestSize) && Await([&] { return Queued(pair.receiver) == 0; })) send();
    std::this_thread::sleep_for(SplitDelay);
    send();
    if (!AllDone(readers)) {
        ++failures;
        std::fprintf(stderr, "wait-all: a receive outlasted its timeout after another one took the byte it waited for\n");
        Require(shutdown_nid_postfix(pair.sender, ShutWrite) == 0);
    }
    std::int64_t received = 0;
    for (auto& reader : readers) {
        reader.thread.join();
        received += std::max<std::int64_t>(reader.result, 0);
    }
    const int left = Queued(pair.receiver);
    if (received + left == sent) return;
    ++failures;
    std::fprintf(stderr, "wait-all: the readers got %lld of %lld bytes and left %d\n", static_cast<long long>(received), static_cast<long long>(sent), left);
}

static void OthersTakeTheOnlyByte(int family, Call call, const std::string& step) {
    for (int round = 0; round < RaceRounds; ++round) {
        Pair pair;
        Connect(pair, family);
        SetTimeout(pair.receiver, RaceTimeout);
        std::array<Reader, Readers> readers;
        for (auto& reader : readers) {
            reader.thread = std::thread([&] {
                reader.result = Receive(call, pair.receiver, reader.buffer.data(), 0);
                reader.error = *__error_nid_postfix();
                reader.done.store(true);
            });
        }
        std::this_thread::sleep_for(RaceStart);
        Send(pair.sender, "x", 1);
        const bool prompt = AllDone(readers);
        if (!prompt) Require(shutdown_nid_postfix(pair.sender, ShutWrite) == 0);
        std::int64_t received = 0;
        bool others = true;
        for (auto& reader : readers) {
            reader.thread.join();
            if (reader.result > 0) received += reader.result;
            else if (reader.result != -1 || reader.error != WouldBlock) others = false;
        }
        if (prompt && received + Queued(pair.receiver) == 1 && others) continue;
        ++failures;
        std::fprintf(stderr, "wait-all: %s in round %d of %s\n",
            prompt ? "wrong results of the readers of one byte" : "a receive outlasted its timeout after another one took the only byte", round, step.c_str());
        return;
    }
}

static int Passed(int descriptor) {
    int carrier[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, carrier) == 0);
    alignas(16) std::array<unsigned char, 24> control{};
    const std::uint32_t length = 20;
    std::memcpy(control.data(), &length, sizeof(length));
    std::memcpy(control.data() + 4, &SocketLevel, sizeof(SocketLevel));
    std::memcpy(control.data() + 8, &Rights, sizeof(Rights));
    std::memcpy(control.data() + 16, &descriptor, sizeof(descriptor));
    char byte = 'x';
    KernelIovec vector{&byte, 1};
    GuestMsghdr message{};
    message.iov = &vector;
    message.iovLength = 1;
    message.control = control.data();
    message.controlLength = control.size();
    Require(sendmsg_nid_postfix(carrier[0], &message, 0) == 1);
    control.fill(0);
    message.controlLength = control.size();
    Require(recvmsg_nid_postfix(carrier[1], &message, 0) == 1 && message.controlLength == control.size());
    int received = -1;
    std::memcpy(&received, control.data() + 16, sizeof(received));
    Require(received >= 0 && close_nid_postfix(carrier[0]) == 0 && close_nid_postfix(carrier[1]) == 0);
    return received;
}

static void NonblockingSocketIsPassed(Call call, const std::string& step) {
    Pair pair;
    Connect(pair, Inet);
    Require(fcntl_nid_postfix(pair.receiver, SetStatusFlags, NonBlocking) == 0);
    const int passed = Passed(pair.receiver);
    char buffer[RequestSize]{};
    {
        const Rescue rescue(pair.sender);
        ExpectError(Receive(call, passed, buffer, 0), WouldBlock, "nothing queued, " + step);
    }
    Require(close_nid_postfix(passed) == 0);
}

static std::atomic<int> handled{0};

static void APS5_VABI Handle(int, void*) {
    handled.fetch_add(1);
}

static void SignalArrives(int family, std::chrono::milliseconds timeout) {
    Pair pair;
    Connect(pair, family);
    SetTimeout(pair.receiver, timeout);
    Send(pair.sender, "xy", 2);
    const Rescue rescue(pair.sender);
    const Pthread waiting = scePthreadSelf();
    const int before = handled.load();
    bool prompt = false;
    std::thread raiser([&] {
        AwaitTaken(pair.receiver);
        Require(sceKernelRaiseException(waiting, RaisedSignal) == 0);
        const auto deadline = Clock::now() + Prompt;
        while (handled.load() == before && Clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        prompt = handled.load() == before + 1;
    });
    char buffer[RequestSize]{};
    Expect(recv_nid_postfix(pair.receiver, buffer, RequestSize, WaitAll), "xy", buffer, "a signal after 2 bytes");
    raiser.join();
    if (prompt) return;
    ++failures;
    std::fprintf(stderr, "wait-all: the handler of a signal after 2 bytes did not run within %lld ms\n", static_cast<long long>(Prompt.count()));
}

static void WatchTime() {
    std::thread([] {
        for (int seen = -1; seen != steps.load();) {
            seen = steps.load();
            std::this_thread::sleep_for(StepLimit);
        }
        std::fprintf(stderr, "wait-all: a receive did not return within %lld s\n", static_cast<long long>(StepLimit.count()));
        std::_Exit(1);
    }).detach();
}

int main() {
    WatchTime();
#ifdef _WIN32
    const int families[]{Inet, Unix};
#else
    const int families[]{Inet};
#endif
    Require(sceKernelInstallExceptionHandler(RaisedSignal, reinterpret_cast<void*>(&Handle)) == 0);
    for (const int family : families) {
        const std::string name = family == Inet ? "TCP " : "socketpair ";
        for (const auto& [call, function] : {std::pair{Call::Recv, "recv"}, std::pair{Call::Recvfrom, "recvfrom"}, std::pair{Call::Recvmsg, "recvmsg"}}) {
            ReceivesInMode(family, call, false, WaitAll, name + function);
            ReceivesInMode(family, call, false, WaitAll | DontWait, name + function + " with MSG_DONTWAIT");
            ReceivesInMode(family, call, true, WaitAll, name + function + " on a nonblocking socket");
        }
        PeerCloses(family);
        ReceiverShuts(family);
        ReceiverCloses(family);
        ReceiverClosesBeforeTheTimeout(family);
        DuplicateShutsAfterTheClose(family);
        SignalArrives(family, std::chrono::milliseconds(0));
        SignalArrives(family, AmpleTimeout);
        ReadersShareTheData(family);
        for (int round = 0; round < SharedRounds; ++round) {
            std::array<std::thread, SharedStreams> streams;
            for (auto& stream : streams) stream = std::thread(AReaderTakesTheLastByte, family);
            for (auto& stream : streams) stream.join();
        }
    }
    for (const int family : {Inet, Unix}) {
        const std::string name = family == Inet ? "TCP " : "socketpair ";
        for (const auto& [call, function] : {std::pair{Call::Recv, "recv"}, std::pair{Call::Recvfrom, "recvfrom"}, std::pair{Call::Recvmsg, "recvmsg"}})
            OthersTakeTheOnlyByte(family, call, name + function);
    }
    OthersTakeTheOnlyByte(Unix, Call::RecvmsgControl, "socketpair recvmsg with a control buffer");
    for (const auto& [call, function] : {std::pair{Call::Recv, "recv"}, std::pair{Call::Recvfrom, "recvfrom"}, std::pair{Call::Recvmsg, "recvmsg"}, std::pair{Call::RecvmsgControl, "recvmsg with a control buffer"}})
        NonblockingSocketIsPassed(call, std::string(function) + " on a nonblocking socket passed with SCM_RIGHTS");
    PeerResets();
    ResetWhileOthersReceive();
#ifndef _WIN32
    for (const auto& [call, function] : {std::pair{Call::Recv, "recv"}, std::pair{Call::Recvfrom, "recvfrom"}, std::pair{Call::Recvmsg, "recvmsg"}})
        UrgentDataArrives(call, function);
#endif
    return failures == 0 ? 0 : 1;
}

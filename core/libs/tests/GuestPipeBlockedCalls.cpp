#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

extern "C" std::uint64_t FileSynchronousWritesForTest_nid_no_patch();

namespace {

using Clock = std::chrono::steady_clock;

constexpr int Unix = 1;
constexpr int Stream = 1;
constexpr int BrokenPipe = 13;
constexpr int PipeError = 32;
constexpr int BadDescriptor = 9;
constexpr int RaisedSignal = 30;
constexpr int CloseRounds = 300;
constexpr auto CloseRoundsTime = std::chrono::seconds(8);
constexpr int ReplaceRounds = 1000;
constexpr int ReplaceDelays = 200;
constexpr auto ReplaceRoundsTime = std::chrono::seconds(4);
constexpr int SetStatusFlags = 4;
constexpr int NonBlocking = 4;
constexpr int ReadWrite = 2;
constexpr int Create = 0x200;
constexpr int Synchronous = 0x80;
constexpr int FromEnd = 2;
constexpr int WouldBlock = 35;
constexpr std::int64_t PipeCapacity = 65536;
constexpr int FullyBuffered = 0;
constexpr std::int16_t ReadFilter = -1;
constexpr std::int16_t WriteFilter = -2;
constexpr std::uint16_t Add = 1;
constexpr std::uint16_t Clear = 0x20;
constexpr short Readable = 1;
constexpr std::uint64_t UnreadRequest = 0x4004667f;
constexpr auto Settle = std::chrono::milliseconds(100);
constexpr auto Prompt = std::chrono::seconds(2);
constexpr auto Limit = std::chrono::seconds(30);

std::atomic<int> step{0};

[[noreturn]] void Leave(const char* reason, int line) {
    std::printf("%s at line %d\n", reason, line);
    std::fflush(stdout);
    std::_Exit(1);
}

void Check(bool value, int line) {
    if (!value) Leave("check failed", line);
}
#define Require(value) (step.store(__LINE__), Check((value), __LINE__))

struct Pipe {
    int reader = -1;
    int writer = -1;
    Pipe() {
        int ends[2];
        Require(pipe_nid_postfix(ends) == 0);
        reader = ends[0];
        writer = ends[1];
    }
};

std::string ReadAll(int reader, std::size_t size) {
    std::string received(size, '?');
    for (std::size_t done = 0; done < size;) {
        const auto part = read_nid_postfix(reader, received.data() + done, size - done);
        Require(part > 0);
        done += static_cast<std::size_t>(part);
    }
    return received;
}

class Blocked {
public:
    template <typename TCall>
    explicit Blocked(TCall call) : _thread([this, call] {
#ifdef _WIN32
        _handle = OwnHandle();
        latest.store(_handle);
#endif
        _entered.store(true);
        _result = call();
        _error = *__error_nid_postfix();
        _done.store(true);
    }) {
        while (!_entered.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(Settle);
        Require(!_done.load());
    }

    std::int64_t Result() {
        _thread.join();
#ifdef _WIN32
        latest.store(nullptr);
        CloseHandle(_handle);
#endif
        return _result;
    }

    int Error() const { return _error; }

#ifdef _WIN32
    static inline std::atomic<HANDLE> latest{nullptr};

    static HANDLE OwnHandle() {
        HANDLE handle = nullptr;
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &handle, 0, FALSE, DUPLICATE_SAME_ACCESS);
        return handle;
    }
#endif

private:
#ifdef _WIN32
    HANDLE _handle = nullptr;
#endif
    std::int64_t _result = 0;
    int _error = 0;
    std::atomic<bool> _entered{false};
    std::atomic<bool> _done{false};
    std::thread _thread;
};

void WatchTime() {
    std::thread([] {
        std::this_thread::sleep_for(Limit);
#ifdef _WIN32
        if (const HANDLE blocked = Blocked::latest.load()) CancelSynchronousIo(blocked);
        std::this_thread::sleep_for(Settle);
#endif
        Leave("no progress", step.load());
    }).detach();
}

int Watch(int descriptor, std::int16_t filter, std::uint16_t flags = Add) {
    const int kq = kqueue_nid_postfix();
    KernelEvent change{};
    change.ident = static_cast<std::uintptr_t>(descriptor);
    change.filter = filter;
    change.flags = flags;
    Require(kq >= 0 && kevent_nid_postfix(kq, &change, 1, nullptr, 0, nullptr) == 0);
    return kq;
}

int Events(int kq) {
    const KernelTimespec timeout{0, 50000000};
    KernelEvent event{};
    return kevent_nid_postfix(kq, nullptr, 0, &event, 1, &timeout);
}

void QueriesReturnWhileAReadWaits() {
    const Pipe pipe;
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const int kq = Watch(pipe.reader, ReadFilter);
    char received[8]{};
    Blocked read([&] { return read_nid_postfix(pipe.reader, received, sizeof(received)); });
    const auto start = Clock::now();
    Require(Events(kq) == 0 && Events(Watch(pipe.reader, ReadFilter)) == 0);
    GuestPollDescriptor poll{pipe.reader, Readable, 0};
    Require(poll_nid_postfix(&poll, 1, 50) == 0);
    int unread = -1;
    Require(ioctl_nid_postfix(pipe.reader, UnreadRequest, &unread) == 0 && unread == 0);
    char byte = 'a';
    Require(write_nid_postfix(pair[0], &byte, 1) == 1 && read_nid_postfix(pair[1], &byte, 1) == 1);
    Require(Clock::now() - start < Prompt);
    Require(write_nid_postfix(pipe.writer, "pipe", 4) == 4);
    Require(read.Result() == 4 && std::string(received) == "pipe");
}

#ifdef _WIN32
void ReadsCountForClearedWatches() {
    const Pipe pipe;
    const int readable = Watch(pipe.reader, ReadFilter, Add | Clear);
    const int writable = Watch(pipe.writer, WriteFilter, Add | Clear);
    Require(Events(readable) == 0 && Events(writable) == 1 && Events(writable) == 0);
    const int copy = dup_nid_postfix(pipe.reader);
    Require(copy >= 0);
    char received[8]{};
    Blocked read([&] { return read_nid_postfix(copy, received, 2); });
    Require(close_nid_postfix(copy) == 0 && Events(writable) == 0);
    Require(write_nid_postfix(pipe.writer, "abcd", 4) == 4 && read.Result() == 2);
    Require(Events(writable) == 1 && Events(writable) == 0);
    Require(Events(readable) == 1 && Events(readable) == 0);
    Require(read_nid_postfix(pipe.reader, received, 1) == 1 && write_nid_postfix(pipe.writer, "e", 1) == 1);
    Require(Events(readable) == 1 && Events(readable) == 0);
}
#endif

void QueriesReturnWhileAWriteWaits() {
    const Pipe pipe;
    std::string sent(300001, '?');
    for (std::size_t i = 0; i < sent.size(); ++i) sent[i] = static_cast<char>(i * 31 + i / 251);
    const int kq = Watch(pipe.writer, WriteFilter);
    Blocked write([&] { return write_nid_postfix(pipe.writer, sent.data(), sent.size()); });
    const auto start = Clock::now();
    Require(Events(kq) == 0);
    Require(Clock::now() - start < Prompt);
    Require(ReadAll(pipe.reader, sent.size()) == sent && write.Result() == static_cast<std::int64_t>(sent.size()));
}

void SocketsRunWhileAStreamWaits() {
    const Pipe pipe;
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    auto* stream = fdopen_nid_postfix(pipe.reader, "r");
    Require(stream != nullptr);
    const int kq = Watch(pipe.reader, ReadFilter);
    char received = 0;
    std::atomic<int> events{-1};
    Blocked read([&] { return static_cast<std::int64_t>(fread_nid_postfix(&received, 1, 1, stream)); });
    std::thread watcher([&] { events.store(Events(kq)); });
    std::this_thread::sleep_for(Settle);
    const auto start = Clock::now();
    char byte = 'a';
    Require(write_nid_postfix(pair[0], &byte, 1) == 1 && read_nid_postfix(pair[1], &byte, 1) == 1);
    Require(Clock::now() - start < Prompt);
    Require(write_nid_postfix(pipe.writer, "s", 1) == 1);
    Require(read.Result() == 1 && received == 's');
    watcher.join();
    Require(events.load() >= 0);
}

void WritesPassAWaitingStream() {
    const std::string sent(PipeCapacity, 'x');
    for (const bool buffered : {false, true}) {
        const Pipe pipe;
        auto* const stream = fdopen_nid_postfix(pipe.reader, "r");
        Require(stream != nullptr);
        if (buffered) Require(setvbuf_nid_postfix(stream, nullptr, FullyBuffered, sent.size()) == 0);
        std::string received(sent.size(), '?');
        Blocked read([&] {
            const auto taken = fread_nid_postfix(received.data(), 1, buffered ? 1 : received.size(), stream);
            return static_cast<std::int64_t>(taken + fread_nid_postfix(received.data() + taken, 1, received.size() - taken, stream));
        });
        const auto start = Clock::now();
        Require(write_nid_postfix(pipe.writer, sent.data(), sent.size()) == PipeCapacity);
        Require(read.Result() == PipeCapacity && received == sent);
        Require(Clock::now() - start < Prompt);
        Require(fclose_nid_postfix(stream) == 0 && close_nid_postfix(pipe.writer) == 0);
    }
}

void ClosingTheOtherEndEndsTheWait() {
    const Pipe ended;
    char byte = 0;
    Blocked read([&] { return read_nid_postfix(ended.reader, &byte, 1); });
    Require(close_nid_postfix(ended.writer) == 0 && read.Result() == 0);
    const Pipe broken;
    const std::vector<char> large(300000, 'x');
    Blocked write([&] { return write_nid_postfix(broken.writer, large.data(), large.size()); });
    Require(close_nid_postfix(broken.reader) == 0);
    const auto written = write.Result();
#ifdef __APPLE__
    Require(written == -1 && write.Error() == PipeError);
#else
    Require(written > 0 && written < static_cast<std::int64_t>(large.size()));
    Require(write_nid_postfix(broken.writer, large.data(), 1) == -1 && *__error_nid_postfix() == PipeError);
#endif
}

void DuplicatedReadersShareThePipe() {
    const Pipe pipe;
    const int copy = dup_nid_postfix(pipe.reader);
    Require(copy >= 0);
    char first[2]{};
    char second[2]{};
    KernelIovec vector{second, sizeof(second)};
    Blocked scalar([&] { return read_nid_postfix(pipe.reader, first, sizeof(first)); });
    Blocked vectored([&] { return readv_nid_postfix(copy, &vector, 1); });
    Require(write_nid_postfix(pipe.writer, "ab", 2) == 2);
    std::this_thread::sleep_for(Settle);
    Require(write_nid_postfix(pipe.writer, "cd", 2) == 2);
    Require(scalar.Result() == 2 && vectored.Result() == 2);
    Require(std::string(first, 2) != std::string(second, 2));
}

#ifndef __APPLE__
void AwaitNumber(const Pipe& pipe, int closed) {
    Require(pipe.reader == closed || pipe.writer == closed);
}

void AClosedReaderFinishesItsRead() {
    const Pipe pipe;
    char received[8]{};
    Blocked read([&] { return read_nid_postfix(pipe.reader, received, sizeof(received)); });
    const auto start = Clock::now();
    Require(close_nid_postfix(pipe.reader) == 0);
    const Pipe reusing;
    AwaitNumber(reusing, pipe.reader);
    Require(write_nid_postfix(reusing.writer, "other", 5) == 5);
    std::this_thread::sleep_for(Settle);
    Require(write_nid_postfix(pipe.writer, "pipe", 4) == 4);
    Require(Clock::now() - start < Prompt);
    Require(read.Result() == 4 && std::string(received) == "pipe");
    Require(write_nid_postfix(pipe.writer, "p", 1) == -1 && *__error_nid_postfix() == PipeError);
    Require(read_nid_postfix(reusing.reader, received, sizeof(received)) == 5 && std::string(received) == "other");
}

void AClosedWriterFinishesItsWrite() {
    const Pipe pipe;
    const std::string first(100000, 'a');
    const std::string second(150000, 'b');
    KernelIovec vectors[2]{{const_cast<char*>(first.data()), first.size()}, {const_cast<char*>(second.data()), second.size()}};
    Blocked write([&] { return writev_nid_postfix(pipe.writer, vectors, 2); });
    const auto start = Clock::now();
    Require(close_nid_postfix(pipe.writer) == 0);
    const Pipe reusing;
    AwaitNumber(reusing, pipe.writer);
    Require(Clock::now() - start < Prompt);
    const auto all = first + second;
    Require(ReadAll(pipe.reader, all.size()) == all && write.Result() == static_cast<std::int64_t>(all.size()));
    char byte = 0;
    Require(read_nid_postfix(pipe.reader, &byte, 1) == 0);
    int unread = -1;
    Require(ioctl_nid_postfix(reusing.reader, UnreadRequest, &unread) == 0 && unread == 0);
}

void ClosingBothEndsEndsTheWait() {
    const Pipe ended;
    char byte = 0;
    Blocked read([&] { return read_nid_postfix(ended.reader, &byte, 1); });
    Require(close_nid_postfix(ended.reader) == 0 && close_nid_postfix(ended.writer) == 0 && read.Result() == 0);
    const Pipe broken;
    const std::vector<char> large(300000, 'x');
    Blocked write([&] { return write_nid_postfix(broken.writer, large.data(), large.size()); });
    Require(close_nid_postfix(broken.writer) == 0 && close_nid_postfix(broken.reader) == 0);
    const auto written = write.Result();
    Require(written > 0 && written < static_cast<std::int64_t>(large.size()));
}

void AReplacedReaderFinishesItsRead() {
    const Pipe pipe;
    const Pipe other;
    char received[8]{};
    Blocked read([&] { return read_nid_postfix(pipe.reader, received, sizeof(received)); });
    const auto start = Clock::now();
    Require(dup2_nid_postfix(other.reader, pipe.reader) == pipe.reader);
    Require(write_nid_postfix(other.writer, "other", 5) == 5);
    std::this_thread::sleep_for(Settle);
    Require(write_nid_postfix(pipe.writer, "pipe", 4) == 4);
    Require(Clock::now() - start < Prompt);
    Require(read.Result() == 4 && std::string(received) == "pipe");
}

struct NewFile {
    std::string path = "anyps5-pipe-" + std::to_string(Clock::now().time_since_epoch().count()) + ".bin";
    int descriptor;
    explicit NewFile(int flags) : descriptor(open_nid_postfix(path.c_str(), flags | ReadWrite | Create, 0600)) { Require(descriptor >= 0); }
    ~NewFile() {
        Require(close_nid_postfix(descriptor) == 0);
        std::error_code heldByTheHost;
        std::filesystem::remove(path, heldByTheHost);
    }
};

void AReplacedWriterSyncsNoOtherFile() {
    const Pipe pipe;
    const NewFile file(Synchronous);
    const std::string sent(300000, 'x');
    const auto synced = FileSynchronousWritesForTest_nid_no_patch();
    Blocked write([&] { return write_nid_postfix(pipe.writer, sent.data(), sent.size()); });
    Require(dup2_nid_postfix(file.descriptor, pipe.writer) == pipe.writer);
    Require(ReadAll(pipe.reader, sent.size()) == sent && write.Result() == static_cast<std::int64_t>(sent.size()));
    Require(FileSynchronousWritesForTest_nid_no_patch() == synced);
    Require(close_nid_postfix(pipe.writer) == 0);
}

void Fill(int writer) {
    const std::vector<char> data(PipeCapacity);
    Require(fcntl_nid_postfix(writer, SetStatusFlags, NonBlocking) == 0);
    while (write_nid_postfix(writer, data.data(), data.size()) >= 0) {}
    Require(*__error_nid_postfix() == WouldBlock && fcntl_nid_postfix(writer, SetStatusFlags, 0) == 0);
}

void ClosesRaceAWait() {
    const auto end = Clock::now() + CloseRoundsTime;
    for (int round = 0; round < CloseRounds && Clock::now() < end; ++round) {
        const Pipe pipe;
        std::atomic<int> ready{0};
        const auto delay = std::chrono::microseconds(round * 37 % 1500);
        const auto closing = [&](int descriptor, std::chrono::microseconds after) {
            ready.fetch_add(1);
            while (ready.load() != 3) std::this_thread::yield();
            std::this_thread::sleep_for(after);
            Require(close_nid_postfix(descriptor) == 0);
        };
        const bool writes = round % 2 != 0;
        const int waiting = writes ? pipe.writer : pipe.reader;
        const int other = writes ? pipe.reader : pipe.writer;
        std::vector<char> data(writes ? 200000 : 16);
        if (writes) Fill(pipe.writer);
        std::atomic<bool> entered{false};
        std::thread waiter([&] {
            ready.fetch_add(1);
            entered.store(true);
            const auto moved = writes ? write_nid_postfix(waiting, data.data(), data.size()) : read_nid_postfix(waiting, data.data(), data.size());
            const int error = *__error_nid_postfix();
            Require(moved == 0 || (writes && moved > 0 && moved < static_cast<std::int64_t>(data.size())) ||
                (moved == -1 && (error == BadDescriptor || (writes && error == PipeError))));
        });
        while (!entered.load()) std::this_thread::yield();
        std::thread first([&] { closing(waiting, delay); });
        closing(other, std::chrono::microseconds(round * 53 % 1500));
        first.join();
        waiter.join();
    }
}
#endif

#ifdef _WIN32
void ReplacementsRaceARead() {
    const NewFile file(0);
    Clock::duration replacing{0};
    const auto end = Clock::now() + ReplaceRoundsTime;
    for (int round = 0; round < ReplaceRounds && Clock::now() < end; ++round) {
        const Pipe pipe;
        const int replaced = dup_nid_postfix(file.descriptor);
        Require(replaced >= 0);
        const auto delay = replacing * (round % ReplaceDelays) * 2 / ReplaceDelays;
        std::atomic<bool> start{false};
        std::atomic<bool> entered{false};
        std::thread reader([&] {
            const HANDLE handle = Blocked::OwnHandle();
            Blocked::latest.store(handle);
            entered.store(true);
            while (!start.load()) {}
            for (const auto until = Clock::now() + delay; Clock::now() < until;) {}
            char byte = 0;
            read_nid_postfix(replaced, &byte, 1);
            Blocked::latest.store(nullptr);
            CloseHandle(handle);
        });
        while (!entered.load()) std::this_thread::yield();
        const auto began = Clock::now();
        start.store(true);
        Require(dup2_nid_postfix(pipe.reader, replaced) == replaced);
        replacing = Clock::now() - began;
        Require(close_nid_postfix(replaced) == 0);
        Require(write_nid_postfix(pipe.writer, "x", 1) == 1);
        reader.join();
        Require(Clock::now() - began < Prompt);
        Require(close_nid_postfix(pipe.reader) == 0 && close_nid_postfix(pipe.writer) == 0);
    }
}

void ReplacementsRaceAWrite() {
    const NewFile plain(0);
    const NewFile synchronous(Synchronous);
    std::int64_t size = 0;
    Clock::duration replacing{0};
    const auto end = Clock::now() + ReplaceRoundsTime;
    for (int round = 0; round < ReplaceRounds && Clock::now() < end; ++round) {
        const int replaced = dup_nid_postfix(plain.descriptor);
        Require(replaced >= 0);
        const auto synced = FileSynchronousWritesForTest_nid_no_patch();
        const auto delay = replacing * (round % ReplaceDelays) * 2 / ReplaceDelays;
        std::atomic<bool> start{false};
        std::atomic<bool> entered{false};
        std::thread writer([&] {
            entered.store(true);
            while (!start.load()) {}
            for (const auto until = Clock::now() + delay; Clock::now() < until;) {}
            Require(write_nid_postfix(replaced, "x", 1) == 1);
        });
        while (!entered.load()) std::this_thread::yield();
        const auto began = Clock::now();
        start.store(true);
        Require(dup2_nid_postfix(synchronous.descriptor, replaced) == replaced);
        replacing = Clock::now() - began;
        writer.join();
        const auto grown = lseek_nid_postfix(synchronous.descriptor, 0, FromEnd);
        Require(FileSynchronousWritesForTest_nid_no_patch() == synced + static_cast<std::uint64_t>(grown - size));
        size = grown;
        Require(close_nid_postfix(replaced) == 0);
    }
}

void AWaitingRecordStaysWhole() {
    const Pipe pipe;
    Fill(pipe.writer);
    char taken[8]{};
    Require(read_nid_postfix(pipe.reader, taken, sizeof(taken)) == sizeof(taken));
    std::string header(4, 'a');
    std::string body(12, 'a');
    const KernelIovec record[2]{{header.data(), header.size()}, {body.data(), body.size()}};
    Blocked write([&] { return writev_nid_postfix(pipe.writer, record, 2); });
    Require(write_nid_postfix(pipe.writer, "bbbb", 4) == 4);
    const std::size_t before = PipeCapacity - sizeof(taken);
    Require(ReadAll(pipe.reader, before + 20).substr(before) == "bbbb" + header + body);
    Require(write.Result() == 16);
}

void ANonblockingWriteTakesTheFreeSpace() {
    int ends[2];
    Require(pipe2_nid_postfix(ends, NonBlocking) == 0);
    std::vector<char> data(3000);
    const auto fill = [&] {
        std::int64_t sum = 0;
        for (;;) {
            const auto part = write_nid_postfix(ends[1], data.data(), data.size());
            if (part < 0) break;
            sum += part;
        }
        Require(*__error_nid_postfix() == WouldBlock);
        return sum;
    };
    Require(fill() == PipeCapacity);
    const int kq = Watch(ends[1], WriteFilter);
    Require(Events(kq) == 0);
    Require(read_nid_postfix(ends[0], data.data(), 100) == 100 && Events(kq) == 0 && fill() == 0);
    Require(read_nid_postfix(ends[0], data.data(), 600) == 600 && Events(kq) == 1 && fill() == 700 && Events(kq) == 0);
}
#endif

std::atomic<int> handled{0};

void APS5_VABI Handle(int, void*) {
    handled.fetch_add(1);
}

void ASignalIsHandledDuringTheWait() {
    Require(sceKernelInstallExceptionHandler(RaisedSignal, reinterpret_cast<void*>(&Handle)) == 0);
    const Pipe pipe;
    const Pthread waiting = scePthreadSelf();
    std::thread raiser([&] {
        std::this_thread::sleep_for(Settle);
        Require(sceKernelRaiseException(waiting, RaisedSignal) == 0);
        const auto deadline = Clock::now() + Prompt;
        while (handled.load() == 0 && Clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const bool prompt = handled.load() == 1;
        Require(write_nid_postfix(pipe.writer, "s", 1) == 1);
        Require(prompt);
    });
    char byte = 0;
    Require(read_nid_postfix(pipe.reader, &byte, 1) == 1 && byte == 's');
    raiser.join();
    Require(sceKernelRemoveExceptionHandler(RaisedSignal) == 0);
}

}

int main() {
    WatchTime();
    Require(signal_nid_postfix(BrokenPipe, reinterpret_cast<GuestHandler>(1)) != reinterpret_cast<GuestHandler>(-1));
    QueriesReturnWhileAReadWaits();
    QueriesReturnWhileAWriteWaits();
    SocketsRunWhileAStreamWaits();
    WritesPassAWaitingStream();
    ClosingTheOtherEndEndsTheWait();
    DuplicatedReadersShareThePipe();
#ifndef __APPLE__
    AClosedReaderFinishesItsRead();
    AClosedWriterFinishesItsWrite();
    ClosingBothEndsEndsTheWait();
    AReplacedReaderFinishesItsRead();
    AReplacedWriterSyncsNoOtherFile();
    ClosesRaceAWait();
#endif
#ifdef _WIN32
    ReadsCountForClearedWatches();
    ReplacementsRaceARead();
    ReplacementsRaceAWrite();
    AWaitingRecordStaysWhole();
    ANonblockingWriteTakesTheFreeSpace();
#endif
    ASignalIsHandledDuringTheWait();
    return 0;
}

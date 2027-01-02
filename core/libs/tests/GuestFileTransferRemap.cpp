#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <winternl.h>
#endif

namespace {

constexpr std::size_t RunBytes = 0x200000;
constexpr std::size_t TailBytes = 0x10000;
constexpr std::size_t TransferBytes = RunBytes - TailBytes;
#ifdef _WIN32
constexpr std::size_t TrappedBytes = 0x400;
constexpr int LockExclusive = 2;
constexpr int LockUnlock = 8;
#endif
constexpr auto FileStep = static_cast<std::int64_t>(TransferBytes);
constexpr int ReadWrite = 3;
constexpr int Rounds = 25;
constexpr std::chrono::milliseconds RoundsTime{100};
constexpr const char* FileName = "guest-file-transfer-remap.bin";

enum class Change { None, UnmapTail, MapTailAgain, UnmapTailOfSharedView };

struct Transfer {
    const char* name;
    bool stores;
    std::function<std::int64_t(std::uint8_t*, std::int64_t)> run;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

class Deadline {
public:
    explicit Deadline(const char* name) : watch([this, name] {
        std::unique_lock lock(mutex);
        if (changed.wait_for(lock, std::chrono::seconds(20), [this] { return finished; })) return;
        std::fprintf(stderr, "%s did not finish in 20 seconds\n", name);
        std::fflush(stderr);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 1);
#else
        std::_Exit(1);
#endif
    }) {}
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;
    ~Deadline() {
        {
            std::lock_guard lock(mutex);
            finished = true;
        }
        changed.notify_one();
        watch.join();
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool finished = false;
    std::thread watch;
};

std::uint8_t* Map(std::int64_t physical, std::size_t bytes) {
    void* address = nullptr;
    Require(sceKernelMapDirectMemory(&address, bytes, ReadWrite, 0, physical, TailBytes) == 0, "sceKernelMapDirectMemory failed");
    return static_cast<std::uint8_t*>(address);
}

void Unmap(std::uint8_t* address, std::size_t bytes) {
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), bytes) == 0, "sceKernelMunmap failed");
}

bool FileHolds(int descriptor, int copies, const std::vector<std::uint8_t>& pattern) {
    std::vector<std::uint8_t> contents(TransferBytes);
    for (int copy = 0; copy < copies; ++copy) {
        std::fill(contents.begin(), contents.end(), std::uint8_t{0});
        if (sceKernelPread(descriptor, contents.data(), contents.size(), copy * FileStep) != FileStep || contents != pattern) return false;
    }
    return true;
}

int CheckTransfer(const Transfer& transfer, Change change, int descriptor, const std::vector<std::uint8_t>& pattern) {
    int failures = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int round = 0; round < Rounds && (round == 0 || std::chrono::steady_clock::now() - start < RoundsTime); ++round) {
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x300000000, RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
        auto* const other = change == Change::UnmapTailOfSharedView ? Map(physical, RunBytes) : nullptr;
        auto* const run = Map(physical, RunBytes);
        if (!transfer.stores) {
            std::memcpy(run, pattern.data(), TransferBytes);
            Require(sceKernelFtruncate(descriptor, 0) == 0, "cannot empty the file");
        }
        std::atomic<bool> started{false};
        std::atomic<bool> changed{false};
        bool failed = false;
        int written = 0;
        std::thread worker([&] {
            bool last = false;
            do {
                last = changed.load();
                if (transfer.stores) std::memset(run, 0, TransferBytes);
                started.store(true);
                if (transfer.run(run, transfer.stores ? 0 : written * FileStep) != FileStep) failed = true;
                if (!transfer.stores) ++written;
                else if (std::memcmp(run, pattern.data(), TransferBytes) != 0) failed = true;
            } while (!last);
        });
        while (!started.load()) std::this_thread::yield();
        std::uint8_t* alias = nullptr;
        if (change == Change::MapTailAgain) alias = Map(physical + static_cast<std::int64_t>(RunBytes - TailBytes), TailBytes);
        else if (change != Change::None) Unmap(run + RunBytes - TailBytes, TailBytes);
        changed.store(true);
        worker.join();
        if (failed || !FileHolds(descriptor, written, pattern) || (!transfer.stores && sceKernelLseek(descriptor, 0, 2) != written * FileStep)) ++failures;
        const bool tailUnmapped = change == Change::UnmapTail || change == Change::UnmapTailOfSharedView;
        Unmap(run, tailUnmapped ? RunBytes - TailBytes : RunBytes);
        if (alias != nullptr) Unmap(alias, TailBytes);
        if (other != nullptr) Unmap(other, RunBytes);
        Require(sceKernelReleaseDirectMemory(physical, RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    }
    return failures;
}

#ifdef _WIN32
struct TrappedSource {
    std::uint8_t* source = nullptr;
    std::uint8_t* tail = nullptr;
    std::atomic<bool> resolving{false};
    std::atomic<bool> unmapped{false};
    std::thread unmapping;
} trappedSource;

void TrapSource(std::uintptr_t address, std::size_t) {
    if (address != reinterpret_cast<std::uintptr_t>(trappedSource.source)) return;
    static_cast<void>(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, TrappedBytes));
}

void ResolveTrap(std::uintptr_t begin, std::uintptr_t end) {
    if (!trappedSource.resolving.exchange(true)) {
        trappedSource.unmapping = std::thread([] {
            Unmap(trappedSource.tail, TailBytes);
            trappedSource.unmapped.store(true);
        });
        while (!trappedSource.unmapped.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    static_cast<void>(DirectMemoryAliased_nid_postfix(begin, static_cast<std::size_t>(end - begin)));
}

bool WritesTrappedSource(FileStream* stream, int descriptor, const std::vector<std::uint8_t>& pattern) {
    const Deadline deadline("fwrite of a source that a read trap covers");
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x300000000, 2 * RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
    auto* const first = Map(physical, 2 * RunBytes);
    trappedSource.source = first + RunBytes - TrappedBytes;
    trappedSource.tail = first + 2 * RunBytes - TailBytes;
    std::memcpy(trappedSource.source, pattern.data(), 2 * TrappedBytes);
    Require(sceKernelFtruncate(descriptor, 0) == 0, "cannot empty the file");
    fseek_nid_postfix(stream, 0, 0);
    static_cast<void>(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveTrap));
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&TrapSource);
    const auto count = fwrite_nid_postfix(trappedSource.source, 1, 2 * TrappedBytes, stream);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    const bool unmapped = trappedSource.unmapping.joinable();
    if (unmapped) trappedSource.unmapping.join();
    const bool flushed = fflush_nid_postfix(stream) == 0;
    std::vector<std::uint8_t> contents(2 * TrappedBytes);
    const bool whole = sceKernelPread(descriptor, contents.data(), contents.size(), 0) == static_cast<std::int64_t>(contents.size()) && std::equal(contents.begin(), contents.end(), pattern.begin());
    Unmap(first, unmapped ? 2 * RunBytes - TailBytes : 2 * RunBytes);
    Require(sceKernelReleaseDirectMemory(physical, 2 * RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    Require(unmapped, "the source of fwrite was not trapped");
    return count == 2 * TrappedBytes && flushed && whole;
}

bool WritesTrappedConsoleSource() {
    constexpr char Line[] = "a line from a source that a read trap covers\n";
    constexpr std::size_t Length = sizeof(Line) - 1;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x300000000, RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
    auto* const run = Map(physical, RunBytes);
    std::memcpy(run, Line, Length);
    static_cast<void>(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t begin, std::uintptr_t end) {
        static_cast<void>(DirectMemoryAliased_nid_postfix(begin, static_cast<std::size_t>(end - begin)));
    }));
    const bool trapped = GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(run), TrappedBytes) && !GuestReadable_nid_no_patch(run, Length);
    const auto written = sceKernelWrite(2, run, Length);
    Unmap(run, RunBytes);
    Require(sceKernelReleaseDirectMemory(physical, RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    Require(trapped, "the source of the console write was not trapped");
    return written == static_cast<std::int64_t>(Length);
}

bool ThreadWaits(DWORD thread) {
    using QuerySystem = NTSTATUS(NTAPI*)(SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);
    static const auto query = reinterpret_cast<QuerySystem>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    constexpr ULONG Waiting = 5;
    constexpr auto TooSmall = static_cast<NTSTATUS>(0xC0000004);
    static std::vector<std::uint64_t> buffer(0x20000);
    ULONG needed = 0;
    NTSTATUS status = 0;
    while ((status = query(SystemProcessInformation, buffer.data(), static_cast<ULONG>(buffer.size() * sizeof(buffer[0])), &needed)) == TooSmall) buffer.resize(buffer.size() * 2);
    Require(status == 0, "NtQuerySystemInformation failed");
    const auto* process = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(buffer.data());
    while (reinterpret_cast<std::uintptr_t>(process->UniqueProcessId) != GetCurrentProcessId()) {
        Require(process->NextEntryOffset != 0, "the test process is not in the process list");
        process = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(reinterpret_cast<const char*>(process) + process->NextEntryOffset);
    }
    const auto* threads = reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(process + 1);
    for (ULONG i = 0; i < process->NumberOfThreads; ++i) {
        if (reinterpret_cast<std::uintptr_t>(threads[i].ClientId.UniqueThread) == thread) return threads[i].ThreadState == Waiting;
    }
    return false;
}

bool WaitsInside(std::thread& thread, const char* systemCall) {
    constexpr DWORD64 StubBytes = 0x20;
    const auto native = reinterpret_cast<HANDLE>(pthread_gethandle(thread.native_handle()));
    const auto stub = reinterpret_cast<DWORD64>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), systemCall)));
    Require(stub != 0, "the system call is missing");
    if (!ThreadWaits(GetThreadId(native))) return false;
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    Require(SuspendThread(native) != static_cast<DWORD>(-1), "cannot suspend a thread");
    const bool known = GetThreadContext(native, &context) != 0;
    ResumeThread(native);
    Require(known, "cannot read the state of a thread");
    return context.Rip - stub < StubBytes;
}

bool ReachesWait(std::thread& thread, const char* systemCall, const std::atomic<bool>& finished) {
    while (!finished.load()) {
        if (WaitsInside(thread, systemCall)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

bool ReadsWhileLockWaits(int holder, const std::vector<std::uint8_t>& pattern) {
    const Deadline deadline("fread while a lock call waits on its descriptor");
    auto* const waiter = fopen_nid_postfix(FileName, "r+b");
    Require(waiter != nullptr, "cannot open the file a second time");
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x300000000, RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
    auto* const run = Map(physical, RunBytes);
    Require(fread_nid_postfix(run, 1, 1, waiter) == 1, "cannot read the first byte");
    Require(flock_nid_postfix(holder, LockExclusive) == 0, "cannot lock the file");
    int locked = -1;
    std::size_t read = 0;
    std::atomic<bool> lockFinished{false};
    std::atomic<bool> readFinished{false};
    std::thread locking([&] {
        locked = flock_nid_postfix(fileno_nid_postfix(waiter), LockExclusive);
        lockFinished.store(true);
    });
    const bool lockWaited = ReachesWait(locking, "NtLockFile", lockFinished);
    std::thread reading([&] {
        read = fread_nid_postfix(run + 1, 1, TransferBytes - 1, waiter);
        readFinished.store(true);
    });
    const bool readWaited = ReachesWait(reading, "NtReadFile", readFinished);
    Unmap(run + RunBytes - TailBytes, TailBytes);
    const bool stalled = lockWaited && readWaited && WaitsInside(locking, "NtLockFile") && WaitsInside(reading, "NtReadFile") && !lockFinished.load() && !readFinished.load();
    Require(flock_nid_postfix(holder, LockUnlock) == 0, "cannot unlock the file");
    locking.join();
    reading.join();
    const bool whole = read == TransferBytes - 1 && std::memcmp(run, pattern.data(), TransferBytes) == 0;
    Unmap(run, RunBytes - TailBytes);
    Require(sceKernelReleaseDirectMemory(physical, RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    fclose_nid_postfix(waiter);
    if (!stalled) std::fprintf(stderr, "the lock call and the read did not both wait during the unmap\n");
    return stalled && locked == 0 && whole;
}
#endif

bool RefusesUnmappedSource(int descriptor) {
    const Deadline deadline("sceKernelPwrite of unmapped memory");
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x300000000, RunBytes, RunBytes, 0, &physical) == 0, "sceKernelAllocateDirectMemory failed");
    auto* const run = Map(physical, RunBytes);
    Unmap(run + RunBytes - TailBytes, TailBytes);
    const bool refused = sceKernelPwrite(descriptor, run + RunBytes - TailBytes, TailBytes, 0) < 0;
    Unmap(run, RunBytes - TailBytes);
    Require(sceKernelReleaseDirectMemory(physical, RunBytes) == 0, "sceKernelReleaseDirectMemory failed");
    return refused;
}

int Run(const std::string& part) {
    std::vector<std::uint8_t> pattern(TransferBytes);
    for (std::size_t i = 0; i < pattern.size(); ++i) pattern[i] = static_cast<std::uint8_t>(1 + (i * 7 + (i >> 12)) % 250);
    const int descriptor = sceKernelOpen(FileName, SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0666);
    Require(descriptor >= 0, "cannot create the file");
    Require(sceKernelPwrite(descriptor, pattern.data(), pattern.size(), 0) == FileStep, "cannot fill the file");
    auto* const stream = fopen_nid_postfix(FileName, "r+b");
    Require(stream != nullptr, "cannot open the file as a stream");
    const int appending = sceKernelOpen(FileName, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_APPEND, 0666);
    Require(appending >= 0, "cannot open the file for appending");

    const Transfer transfers[] = {
        {"sceKernelPread", true, [&](std::uint8_t* at, std::int64_t offset) { return sceKernelPread(descriptor, at, TransferBytes, offset); }},
        {"sceKernelRead", true, [&](std::uint8_t* at, std::int64_t offset) { sceKernelLseek(descriptor, offset, 0); return sceKernelRead(descriptor, at, TransferBytes); }},
        {"sceKernelReadv", true, [&](std::uint8_t* at, std::int64_t offset) {
            const KernelIovec vectors[] = {{at, TransferBytes / 2}, {at + TransferBytes / 2, TransferBytes / 2}};
            sceKernelLseek(descriptor, offset, 0);
            return sceKernelReadv(descriptor, vectors, 2);
        }},
        {"fread", true, [&](std::uint8_t* at, std::int64_t offset) {
            fseek_nid_postfix(stream, offset, 0);
            const auto count = static_cast<std::int64_t>(fread_nid_postfix(at, 8, TransferBytes / 8, stream)) * 8;
            return ferror_nid_postfix(stream) == 0 ? count : -1;
        }},
        {"sceKernelPwrite", false, [&](std::uint8_t* at, std::int64_t offset) { return sceKernelPwrite(descriptor, at, TransferBytes, offset); }},
        {"sceKernelWrite", false, [&](std::uint8_t* at, std::int64_t offset) { sceKernelLseek(descriptor, offset, 0); return sceKernelWrite(descriptor, at, TransferBytes); }},
        {"sceKernelWrite at the end", false, [&](std::uint8_t* at, std::int64_t) { return sceKernelWrite(appending, at, TransferBytes); }},
        {"fwrite", false, [&](std::uint8_t* at, std::int64_t offset) {
            fseek_nid_postfix(stream, offset, 0);
            const auto count = fwrite_nid_postfix(at, 8, TransferBytes / 8, stream) * 8;
            return fflush_nid_postfix(stream) == 0 && ferror_nid_postfix(stream) == 0 ? static_cast<std::int64_t>(count) : -1;
        }},
    };
    const std::pair<Change, const char*> changes[] = {
        {Change::None, "no mapping change"},
        {Change::UnmapTail, "the end of the block unmapped"},
        {Change::MapTailAgain, "the end of the block mapped a second time"},
        {Change::UnmapTailOfSharedView, "the end of a block mapped twice unmapped"},
    };
    int failed = 0;
    for (const auto& [change, text] : changes) {
        if (part != "transfers") break;
        for (const auto& transfer : transfers) {
            const int failures = CheckTransfer(transfer, change, descriptor, pattern);
            Require(sceKernelFtruncate(descriptor, 0) == 0, "cannot empty the file");
            Require(sceKernelPwrite(descriptor, pattern.data(), pattern.size(), 0) == FileStep, "cannot restore the file");
            if (failures == 0) continue;
            std::fprintf(stderr, "%s with %s: %d rounds failed\n", transfer.name, text, failures);
            ++failed;
        }
    }
    if (part == "transfers" && !RefusesUnmappedSource(descriptor)) {
        std::fprintf(stderr, "sceKernelPwrite accepted unmapped memory\n");
        ++failed;
    }
#ifdef _WIN32
    if (part == "lock" && !ReadsWhileLockWaits(descriptor, pattern)) {
        std::fprintf(stderr, "fread failed while a lock call waited on its descriptor\n");
        ++failed;
    }
    if (part == "trap" && !WritesTrappedSource(stream, descriptor, pattern)) {
        std::fprintf(stderr, "fwrite lost bytes of a source that a read trap covers\n");
        ++failed;
    }
    if (part == "trap" && !WritesTrappedConsoleSource()) {
        std::fprintf(stderr, "sceKernelWrite refused a console source that a read trap covers\n");
        ++failed;
    }
#endif
    fclose_nid_postfix(stream);
    sceKernelClose(appending);
    sceKernelClose(descriptor);
    std::remove(FileName);
    return failed == 0 ? 0 : 1;
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected transfers, lock or trap");
        return Run(argv[1]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "GuestFileTransferRemap: %s\n", error.what());
        return 1;
    }
}

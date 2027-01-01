#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <climits>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <aclapi.h>
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static constexpr int GuestEperm = 1;
static constexpr int GuestEnoent = 2;
static constexpr int GuestEnodev = 19;
static constexpr int GuestEinval = 22;
static constexpr int GuestEspipe = 29;
static constexpr int GuestEopnotsupp = 45;
static constexpr int GuestEbadf = 9;
static constexpr int GuestEpipe = 32;
static constexpr int GuestEagain = 35;
static constexpr int GuestEnobufs = 55;
static constexpr int SetStatusFlags = 4;
static constexpr int NonBlocking = 0x0004;
static constexpr std::int64_t PipeAtomic = 512;
static constexpr int FillRefusals = 5;
static constexpr int FillPauseMilliseconds = 60;
static constexpr int Unix = 1;
static constexpr int Inet = 2;
static constexpr int Stream = 1;
static constexpr int Datagram = 2;
static constexpr int SequencedPacket = 5;
static constexpr int GuestPeek = 0x2;
static constexpr int FirstSocket = 0x10000000;
static constexpr std::int16_t EvfiltRead = -1;
static constexpr std::int16_t EvfiltWrite = -2;
static constexpr std::int16_t EvfiltVnode = -4;
static constexpr std::int16_t EvfiltAio = -3;
static constexpr std::int16_t EvfiltProc = -5;
static constexpr std::int16_t EvfiltSignal = -6;
static constexpr std::int16_t EvfiltTimer = -7;
static constexpr std::int16_t EvfiltProcdesc = -8;
static constexpr std::int16_t EvfiltFs = -9;
static constexpr std::int16_t EvfiltLio = -10;
static constexpr std::int16_t EvfiltUser = -11;
static constexpr std::int16_t EvfiltSendfile = -12;
static constexpr std::uint16_t EvAdd = 0x0001;
static constexpr std::uint16_t EvDelete = 0x0002;
static constexpr std::uint16_t EvEnable = 0x0004;
static constexpr std::uint16_t EvDisable = 0x0008;
static constexpr std::uint16_t EvOneshot = 0x0010;
static constexpr std::uint16_t EvClear = 0x0020;
static constexpr std::uint16_t EvReceipt = 0x0040;
static constexpr std::uint16_t EvDispatch = 0x0080;
static constexpr std::uint16_t EvForceoneshot = 0x0100;
static constexpr std::uint16_t EvError = 0x4000;
static constexpr std::uint16_t EvEof = 0x8000;
static constexpr std::uint32_t NoteTrigger = 0x01000000;
static constexpr std::uint32_t NoteLowat = 0x0001;
static constexpr std::uint32_t NoteFilePoll = 0x0002;
static constexpr std::uint32_t NoteFfcopy = 0xc0000000;
static constexpr std::uint32_t NoteFfor = 0x80000000;
static constexpr std::uint32_t NoteSeconds = 0x0001;
static constexpr std::uint32_t NoteMseconds = 0x0002;
static constexpr std::uint32_t NoteUseconds = 0x0004;
static constexpr std::uint32_t NoteNseconds = 0x0008;
static constexpr std::uint32_t NoteDelete = 0x0001;
static constexpr std::uint32_t NoteWrite = 0x0002;
static constexpr std::uint32_t NoteExtend = 0x0004;
static constexpr std::uint32_t NoteAttrib = 0x0008;
static constexpr std::uint32_t NoteLink = 0x0010;
static constexpr std::uint32_t NoteRename = 0x0020;
static constexpr std::uint32_t NoteRevoke = 0x0040;
static constexpr std::uint32_t NoteExit = 0x80000000;
static constexpr int ReadWrite = 0x0002;
static constexpr int Create = 0x0200;
static constexpr int Directory = 0x00020000;
static constexpr int SceOk = 0;
static constexpr int SceEnoent = static_cast<int>(0x80020002);
static constexpr int SceEbadf = static_cast<int>(0x80020009);
static constexpr int SceEinval = static_cast<int>(0x80020016);
static constexpr int SceEnodev = static_cast<int>(0x80020013);

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "kqueue check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

static bool SkipTimingTests() {
    const char* skip = std::getenv("APS5_SKIP_TIMING_TESTS");
    return skip != nullptr && skip[0] != '\0' && skip[0] != '0';
}

static double ProcessCpuSeconds() {
#ifdef _WIN32
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    if (GetThreadTimes(GetCurrentThread(), &creation, &exitTime, &kernelTime, &userTime) == 0) return 0.0;
    ULARGE_INTEGER kernel{};
    ULARGE_INTEGER user{};
    kernel.LowPart = kernelTime.dwLowDateTime;
    kernel.HighPart = kernelTime.dwHighDateTime;
    user.LowPart = userTime.dwLowDateTime;
    user.HighPart = userTime.dwHighDateTime;
    return static_cast<double>(kernel.QuadPart + user.QuadPart) / 10000000.0;
#else
    return static_cast<double>(std::clock()) / static_cast<double>(CLOCKS_PER_SEC);
#endif
}

static KernelEvent Change(std::uintptr_t ident, std::int16_t filter, std::uint16_t flags, std::uint32_t fflags = 0, std::intptr_t data = 0, void* udata = nullptr) {
    KernelEvent change{};
    change.ident = ident;
    change.filter = filter;
    change.flags = flags;
    change.fflags = fflags;
    change.data = data;
    change.udata = udata;
    return change;
}

static int Apply(int kq, const KernelEvent& change) {
    return kevent_nid_postfix(kq, &change, 1, nullptr, 0, nullptr);
}

static void RequireFailure(int result, int error) {
    Require(result == -1);
    Require(*__error_nid_postfix() == error);
}

static int Poll(int kq, KernelEvent* events, int count) {
    const KernelTimespec zero{0, 0};
    return kevent_nid_postfix(kq, nullptr, 0, events, count, &zero);
}

static int Wait(int kq, KernelEvent* events, int count) {
    const KernelTimespec second{1, 0};
    return kevent_nid_postfix(kq, nullptr, 0, events, count, &second);
}

template <typename TCall> static bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template <typename TCall> static std::string ThrownMessage(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

static void BadPointersFaultAndBatchesFill() {
    constexpr int fault = 14;
    const int kq = kqueue_nid_postfix();
    for (std::uintptr_t ident = 100; ident < 112; ++ident) {
        Require(Apply(kq, Change(ident, EvfiltUser, EvAdd)) == 0);
        Require(Apply(kq, Change(ident, EvfiltUser, 0, NoteTrigger)) == 0);
    }
    KernelEvent events[16]{};
    Require(Poll(kq, events, 16) == 12);
    std::uint32_t seen = 0;
    for (int i = 0; i < 12; ++i) seen |= 1u << (events[i].ident - 100);
    Require(seen == 0xfff);
    std::vector<KernelEvent> many(100);
    Require(Poll(kq, many.data(), 100) == 12);
    Require(Poll(kq, events, 9) == 9);
    Require(Poll(kq, events, 5) == 5);
    auto* unmapped = reinterpret_cast<KernelEvent*>(std::uintptr_t{0x10});
    const KernelTimespec zero{0, 0};
    RequireFailure(kevent_nid_postfix(kq, unmapped, 1, nullptr, 0, nullptr), fault);
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, events, 16, reinterpret_cast<const KernelTimespec*>(unmapped)), fault);
    RequireFailure(kevent_nid_postfix(-1, nullptr, 0, nullptr, 0, reinterpret_cast<const KernelTimespec*>(unmapped)), fault);
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, events, -1, reinterpret_cast<const KernelTimespec*>(unmapped)), fault);
    int ends[2];
    Require(pipe_nid_postfix(ends) == 0);
    RequireFailure(kevent_nid_postfix(ends[0], nullptr, 0, nullptr, 0, reinterpret_cast<const KernelTimespec*>(unmapped)), fault);
    Require(close_nid_postfix(ends[0]) == 0 && close_nid_postfix(ends[1]) == 0);
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, unmapped, 16, &zero), fault);
    void* page = nullptr;
    Require(sceKernelMapFlexibleMemory(&page, 0x4000, 3, 0) == 0 && page != nullptr);
    auto* readOnly = static_cast<KernelEvent*>(page);
    Require(sceKernelMprotect(page, 0x4000, 1) == 0);
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, readOnly, 16, &zero), fault);
    Require(readOnly[0].ident == 0 && readOnly[0].filter == 0);
    const KernelEvent bad = Change(200, EvfiltUser, 0, NoteTrigger);
    Require(kevent_nid_postfix(kq, &bad, 1, readOnly, 1, &zero) == 1);
    Require(readOnly[0].ident == 0 && readOnly[0].filter == 0);
    Require(Poll(kq, events, INT_MAX) == 12);
    for (std::uintptr_t ident = 1000; ident < 2030; ++ident) {
        Require(Apply(kq, Change(ident, EvfiltUser, EvAdd)) == 0);
        Require(Apply(kq, Change(ident, EvfiltUser, 0, NoteTrigger)) == 0);
    }
    std::vector<KernelEvent> plenty(2000);
    Require(Poll(kq, plenty.data(), 2000) == 1024);
    for (std::uintptr_t ident = 1000; ident < 2030; ++ident) Require(Apply(kq, Change(ident, EvfiltUser, EvDelete)) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void KsemReadWrite() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    std::intptr_t id = -1;
    Require(ksem_init_nid_postfix(&id, 0) == 0 && id >= 0);
    const auto ident = static_cast<std::uintptr_t>(id);
    for (const std::int16_t filter : {EvfiltRead, EvfiltWrite}) {
        RequireFailure(Apply(kq, Change(ident, filter, EvAdd)), GuestEinval);
        const KernelEvent attach = Change(ident, filter, EvAdd, 7, 9);
        KernelEvent failed[1]{};
        Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
        Require(failed[0].ident == ident && failed[0].filter == filter && failed[0].flags == EvError);
        Require(failed[0].data == GuestEinval && failed[0].fflags == 0);
        RequireFailure(Apply(kq, Change(ident, filter, EvDelete)), GuestEnoent);
    }
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteWrite)), GuestEinval);
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteRevoke)), GuestEinval);
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvDelete)), GuestEnoent);
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "ksem") == SceOk);
    Require(sceKernelAddReadEvent(eq, static_cast<int>(id), 1, nullptr) == SceEinval);
    Require(sceKernelAddWriteEvent(eq, static_cast<int>(id), 1, nullptr) == SceEinval);
    Require(sceKernelAddFileEvent(eq, static_cast<int>(id), static_cast<int>(NoteWrite), nullptr) == SceEinval);
    Require(sceKernelAddFileEvent(eq, static_cast<int>(id), static_cast<int>(NoteRevoke), nullptr) == SceEinval);
    Require(sceKernelAddReadEvent(0, static_cast<int>(id), 1, nullptr) == SceEbadf);
    Require(sceKernelAddWriteEvent(0, static_cast<int>(id), 1, nullptr) == SceEbadf);
    Require(sceKernelAddFileEvent(0, static_cast<int>(id), static_cast<int>(NoteWrite), nullptr) == SceEbadf);
    Require(sceKernelDeleteReadEvent(eq, static_cast<int>(id)) == SceEnoent);
    Require(sceKernelDeleteWriteEvent(eq, static_cast<int>(id)) == SceEnoent);
    Require(sceKernelDeleteEqueue(eq) == SceOk);
    Require(ksem_destroy_nid_postfix(id) == 0);
#ifdef _WIN32
    Require(_close(0) == 0);
#else
    Require(::close(0) == 0);
#endif
    std::intptr_t first = -1;
    Require(ksem_init_nid_postfix(&first, 0) == 0 && first == 0);
    RequireFailure(Apply(kq, Change(0, EvfiltRead, EvAdd)), GuestEinval);
    const KernelEvent attach = Change(0, EvfiltRead, EvAdd, 7, 9);
    KernelEvent failed[1]{};
    Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
    Require(failed[0].ident == 0 && failed[0].flags == EvError && failed[0].data == GuestEinval && failed[0].fflags == 0);
#ifdef _WIN32
    const int null = _open("NUL", _O_RDONLY);
#else
    const int null = ::open("/dev/null", O_RDONLY);
#endif
    Require(null > 0 && dup2_nid_postfix(null, 0) == 0 && close_nid_postfix(null) == 0);
    int value = -1;
    Require(ksem_getvalue_nid_postfix(0, &value) == -1 && *__error_nid_postfix() == GuestEinval);
    Require(close_nid_postfix(kq) == 0);
}

static void RegularFiles() {
    const std::string path = "anyps5-kqueue-regular-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    const int appender = open_nid_postfix(path.c_str(), ReadWrite, 0);
    const int kq = kqueue_nid_postfix();
    Require(file >= 0 && appender >= 0 && kq >= 0);
    const auto ident = static_cast<std::uintptr_t>(file);
    const auto append = [appender](const char* bytes, std::size_t count) {
        Require(lseek_nid_postfix(appender, 0, 2) >= 0);
        Require(write_nid_postfix(appender, bytes, count) == static_cast<std::int64_t>(count));
    };
    int marker = 0;
    KernelEvent events[4]{};
    const KernelEvent receipt = Change(ident, EvfiltRead, EvAdd | EvReceipt, NoteLowat, 100);
    Require(kevent_nid_postfix(kq, &receipt, 1, events, 4, nullptr) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltRead && events[0].data == 0 && events[0].fflags == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd)) == 0);
    Require(Poll(kq, events, 4) == 0);
    append("0123456789", 10);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltRead && events[0].flags == 0 && events[0].fflags == 0);
    Require(events[0].data == 10 && events[0].udata == nullptr);
    Require(lseek_nid_postfix(file, 2, 0) == 2);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd, NoteLowat, 100, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 8 && events[0].fflags == 0 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 8);
    char buffer[16]{};
    Require(read_nid_postfix(file, buffer, sizeof(buffer)) == 8);
    Require(Poll(kq, events, 4) == 0);
    Require(lseek_nid_postfix(file, 12, 0) == 12);
    Require(Poll(kq, events, 4) == 1 && events[0].data == -2);
    Require(lseek_nid_postfix(file, 10, 0) == 10);
    Require(Poll(kq, events, 4) == 0);

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd, NoteFilePoll)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 0 && events[0].fflags == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd, NoteFilePoll)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd)) == 0);
    Require(Poll(kq, events, 4) == 0);

    std::thread writer([&append] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        append("abc", 3);
    });
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, nullptr) == 1);
    writer.join();
    Require(events[0].ident == ident && events[0].data == 3);

    Require(Apply(kq, Change(ident, EvfiltRead, EvDisable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvOneshot)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3 && events[0].flags == EvOneshot);
    RequireFailure(Apply(kq, Change(ident, EvfiltRead, EvDelete)), GuestEnoent);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvDispatch)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);

    Require(lseek_nid_postfix(file, 0, 2) == 13);
    Require(Apply(kq, Change(ident, EvfiltWrite, EvAdd, NoteLowat, 100, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltWrite && events[0].data == 0 && events[0].fflags == 0 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltWrite);
    Require(Apply(kq, Change(ident, EvfiltWrite, EvDelete)) == 0);

    std::atomic<bool> stop = false;
    std::atomic<int> polls = 0;
    std::atomic<int> early = 0;
    std::thread poller([kq, &stop, &polls, &early] {
        KernelEvent seen[1]{};
        while (!stop) {
            if (Poll(kq, seen, 1) != 0) ++early;
            ++polls;
        }
    });
    while (polls == 0) std::this_thread::yield();
    int added = 0;
    int removed = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (added < 2000 && (added < 100 || std::chrono::steady_clock::now() < deadline)) {
        ++added;
        if (Apply(kq, Change(ident, EvfiltWrite, EvAdd | EvDisable | EvOneshot)) == 0 && Apply(kq, Change(ident, EvfiltWrite, EvDelete)) == 0) ++removed;
    }
    stop = true;
    poller.join();
    Require(early == 0 && removed == added);
    Require(Apply(kq, Change(ident, EvfiltWrite, EvAdd | EvDisable | EvOneshot)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltWrite, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltWrite);
    RequireFailure(Apply(kq, Change(ident, EvfiltWrite, EvDelete)), GuestEnoent);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "re-added file") == SceOk);
    const int shared = static_cast<int>(eq);
    Require(Apply(shared, Change(ident, EvfiltRead, EvAdd, NoteFilePoll)) == 0);
    Require(Poll(shared, events, 4) == 1 && events[0].data == 0);
    Require(sceKernelAddReadEvent(eq, file, 0, &marker) == SceOk);
    Require(Poll(shared, events, 4) == 0);
    Require(sceKernelDeleteEqueue(eq) == SceOk);

    const int outer = kqueue_nid_postfix();
    const int cleared = kqueue_nid_postfix();
    const auto watched = static_cast<std::uintptr_t>(kq);
    Require(outer >= 0 && cleared >= 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd)) == 0);
    Require(Apply(cleared, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(cleared, events, 4) == 0);
    append("d", 1);
    Require(Poll(cleared, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(cleared, events, 4) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 1);
    Require(lseek_nid_postfix(file, 0, 2) == 14);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(kq, events, 4) == 0);
    Require(Poll(outer, events, 4) == 0);
    std::thread late([&append] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        append("e", 1);
    });
    Require(kevent_nid_postfix(cleared, nullptr, 0, events, 4, nullptr) == 1 && events[0].data == 1);
    late.join();
    Require(close_nid_postfix(cleared) == 0 && close_nid_postfix(outer) == 0);

    Require(close_nid_postfix(file) == 0);
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(ident, EvfiltRead, EvAdd)), GuestEbadf);
    Require(close_nid_postfix(kq) == 0 && close_nid_postfix(appender) == 0);
    Require(std::filesystem::remove(path));
}

static void AddedDisabledWhileAnotherThreadChangesIt() {
    constexpr int Rounds = 3000;
    constexpr int MinimumRounds = 9;
    const std::string path = "anyps5-kqueue-disabled-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    int pair[2];
    Require(file >= 0 && kq >= 0 && pipe_nid_postfix(pipe) == 0 && socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const KernelEvent added[] = {
        Change(static_cast<std::uintptr_t>(file), EvfiltWrite, EvAdd),
        Change(static_cast<std::uintptr_t>(pipe[1]), EvfiltWrite, EvAdd),
        Change(static_cast<std::uintptr_t>(pair[0]), EvfiltWrite, EvAdd),
        Change(7, EvfiltUser, EvAdd),
    };
    for (const KernelEvent& add : added) {
        std::atomic<int> started = 0;
        std::atomic<int> finished = 0;
        std::atomic<bool> stop = false;
        std::thread other([kq, &add, &started, &finished, &stop] {
            for (int round = 1;; ++round) {
                while (started < round && !stop) std::this_thread::yield();
                if (stop) return;
                if (round % 3 == 0) {
                    Apply(kq, add);
                } else if (round % 3 == 1) {
                    Apply(kq, Change(add.ident, add.filter, EvAdd | EvEnable));
                } else {
                    while (Apply(kq, Change(add.ident, add.filter, EvEnable)) != 0) std::this_thread::yield();
                }
                finished = round;
            }
        });
        int lostEnables = 0;
        int lostDisables = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        for (int round = 1; round <= Rounds && (round <= MinimumRounds || std::chrono::steady_clock::now() < deadline); ++round) {
            started = round;
            Apply(kq, Change(add.ident, add.filter, EvAdd | EvDisable | EvOneshot));
            while (finished < round) std::this_thread::yield();
            if (add.filter == EvfiltUser) Apply(kq, Change(add.ident, add.filter, 0, NoteTrigger));
            KernelEvent events[4]{};
            const int ready = Poll(kq, events, 4);
            if (round % 3 == 1) {
                if (ready == 0) {
                    Apply(kq, Change(add.ident, add.filter, EvEnable));
                    Poll(kq, events, 4);
                }
                const bool disabledFirst = (events[0].flags & EvOneshot) != 0;
                if (disabledFirst && ready == 0) ++lostEnables;
                if (!disabledFirst && ready != 0) ++lostDisables;
            } else if (round % 3 == 0) {
                if (ready != 0) ++lostDisables;
            } else if (ready != 1) {
                ++lostEnables;
            }
            Apply(kq, Change(add.ident, add.filter, EvDelete));
        }
        stop = true;
        other.join();
        if (lostEnables != 0 || lostDisables != 0) std::fprintf(stderr, "filter %d: lost %d enables and %d disables\n", add.filter, lostEnables, lostDisables);
        Require(lostEnables == 0 && lostDisables == 0);
    }
    const int inner = kqueue_nid_postfix();
    const auto watched = static_cast<std::uintptr_t>(inner);
    KernelEvent events[4]{};
    Require(inner >= 0 && Apply(inner, Change(1, EvfiltUser, EvAdd)) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(watched, EvfiltRead, EvAdd | EvDisable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(watched, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(close_nid_postfix(inner) == 0 && close_nid_postfix(kq) == 0);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(file) == 0 && std::filesystem::remove(path));
}

static void SharedMemoryReadWrite() {
    const int kq = kqueue_nid_postfix();
    const int shared = shm_open_nid_postfix(reinterpret_cast<const char*>(1), ReadWrite, 0600);
    Require(kq >= 0 && shared >= 0 && ftruncate_nid_postfix(shared, 16384) == 0);
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "shared") == SceOk);
    const auto ident = static_cast<std::uintptr_t>(shared);
    for (const std::int16_t filter : {EvfiltRead, EvfiltWrite}) {
        const KernelEvent attach = Change(ident, filter, EvAdd, 7, 9);
        KernelEvent failed[1]{};
        Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
        Require(failed[0].ident == ident && failed[0].filter == filter && failed[0].flags == EvError);
        Require(failed[0].data == GuestEinval && failed[0].fflags == 0);
        RequireFailure(Apply(kq, Change(ident, filter, EvDelete)), GuestEnoent);
    }
    Require(sceKernelAddReadEvent(eq, shared, 1, nullptr) == SceEinval);
    Require(sceKernelAddWriteEvent(eq, shared, 1, nullptr) == SceEinval);
    Require(sceKernelAddReadEvent(0, shared, 1, nullptr) == SceEbadf);
    Require(close_nid_postfix(shared) == 0);
    Require(sceKernelDeleteEqueue(eq) == SceOk);
    Require(close_nid_postfix(kq) == 0);
}

static void KqueueDescriptorMetadata() {
    constexpr int GuestEnotty = 25;
    constexpr std::uint64_t Fionread = 0x4004667f;
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    FileStat status;
    std::memset(&status, 0xff, sizeof(status));
    Require(fstat_nid_disambig1_nid_postfix(kq, &status) == 0);
    Require(status.st_mode == 0010000 && status.st_size == 0 && status.st_nlink == 0 && status.st_ino == 0);
    int available = 0;
    RequireFailure(ioctl_nid_postfix(kq, Fionread, &available), GuestEnotty);
    RequireFailure(fchmod_nid_postfix(kq, 0644), GuestEinval);
    Require(close_nid_postfix(kq) == 0);
}

static void CreateAndClose() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0 && kq < FirstSocket);
    const int other = kqueue_nid_postfix();
    Require(other >= 0 && other != kq);
    KernelEvent event{};
    Require(Poll(kq, &event, 1) == 0);
    Require(Throws([kq] { dup_nid_postfix(kq); }));
    Require(close_nid_postfix(kq) == 0);
    RequireFailure(Poll(kq, &event, 1), GuestEbadf);
    Require(close_nid_postfix(other) == 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    RequireFailure(Poll(pipe[0], &event, 1), GuestEbadf);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
}

static void SocketReplacesDescriptor() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd | EvOneshot, 0, 1, &marker)) == 0);
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(dup2_nid_postfix(pair[0], kq) == kq);
    KernelEvent event{};
    RequireFailure(Wait(kq, &event, 1), GuestEbadf);
    Require(close_nid_postfix(kq) == 0);
    const int watcher = kqueue_nid_postfix();
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(write_nid_postfix(pipe[1], "x", 1) == 1);
    Require(Apply(watcher, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd)) == 0);
    Require(Poll(watcher, &event, 1) == 1);
    Require(dup2_nid_postfix(pair[1], pipe[0]) == pipe[0]);
    Require(Poll(watcher, &event, 1) == 0);
    RequireFailure(Apply(watcher, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvDelete)), GuestEnoent);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(watcher) == 0);
}

static void Timers() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd, 0, 10, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == 1 && events[0].filter == EvfiltTimer && events[0].data >= 1 && events[0].udata == &marker);
    Require((events[0].flags & EvClear) != 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 1);
    Require(Apply(kq, Change(1, EvfiltTimer, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(1, EvfiltTimer, EvDelete)), GuestEnoent);

    Require(Apply(kq, Change(2, EvfiltTimer, EvAdd | EvOneshot, NoteUseconds, 0)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 2 && events[0].data == 1);
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(2, EvfiltTimer, EvDelete)), GuestEnoent);

    Require(Apply(kq, Change(5, EvfiltTimer, EvAdd | EvOneshot, NoteNseconds, 1500000001)) == 0);
    const KernelTimespec twoSeconds{2, 0};
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &twoSeconds) == 1);
    Require(events[0].ident == 5 && events[0].data == 1);
    Require(Poll(kq, events, 4) == 0);

    RequireFailure(Apply(kq, Change(3, EvfiltTimer, EvAdd, 0, -1)), GuestEinval);
    RequireFailure(Apply(kq, Change(3, EvfiltTimer, EvAdd, 0x10, 5)), GuestEinval);
    RequireFailure(Apply(kq, Change(3, EvfiltTimer, EvAdd, NoteUseconds | 0x1, 5)), GuestEinval);
    Require(Apply(kq, Change(4, EvfiltTimer, EvAdd, 0, 100000)) == 0);
    Require(Apply(kq, Change(4, EvfiltTimer, EvAdd, 0, 5)) == 0);
    const KernelTimespec fiftyMillis{0, 50000000};
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &fiftyMillis) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void TimerReaddReceipt() {
    const int kq = kqueue_nid_postfix();
    int first = 0;
    int second = 0;
    KernelEvent events[2]{};
    const KernelTimespec zero{0, 0};
    const auto receipt = [&](const KernelEvent& change, std::uint32_t unit) {
        Require(kevent_nid_postfix(kq, &change, 1, events, 2, &zero) == 1);
        Require(events[0].ident == change.ident && events[0].filter == EvfiltTimer && events[0].udata == change.udata);
        Require(events[0].flags == EvError && events[0].data == 0 && events[0].fflags == unit);
    };
    receipt(Change(1, EvfiltTimer, EvAdd | EvReceipt, NoteMseconds, 30, &first), 0);
    receipt(Change(1, EvfiltTimer, EvAdd | EvReceipt, NoteMseconds, 60000, &second), NoteMseconds);
    Require(Wait(kq, events, 2) == 1 && events[0].ident == 1 && events[0].udata == &second);
    const KernelTimespec brief{0, 80000000};
    const int pending = kevent_nid_postfix(kq, nullptr, 0, events, 2, &brief);
    if (pending != 0) {
        Require(pending == 1 && events[0].ident == 1 && events[0].data == 1 && events[0].udata == &second);
        Require(kevent_nid_postfix(kq, nullptr, 0, events, 2, &brief) == 0);
    }
    Require(Apply(kq, Change(1, EvfiltTimer, EvDelete)) == 0);

    Require(Apply(kq, Change(2, EvfiltTimer, EvAdd, 0, 2, &first)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    receipt(Change(2, EvfiltTimer, EvAdd | EvReceipt, NoteSeconds, 60, &second), NoteSeconds);
    Require(Poll(kq, events, 2) == 1);
    Require(events[0].ident == 2 && events[0].filter == EvfiltTimer && events[0].udata == &second);
    Require(events[0].flags == EvClear && events[0].fflags == 0 && events[0].data > 1);

    Require(Throws([kq] { Apply(kq, Change(2, EvfiltTimer, EvAdd | EvReceipt, 0, 0)); }));
    Require(Throws([kq] { Apply(kq, Change(2, EvfiltTimer, EvAdd | EvReceipt | EvEnable, 0, 1)); }));
    Require(Throws([kq] { Apply(kq, Change(2, EvfiltTimer, EvAdd | EvReceipt, NoteMseconds | NoteUseconds, 1)); }));
    Require(Apply(kq, Change(3, EvfiltTimer, EvAdd | EvOneshot, 0, 60000)) == 0);
    Require(Throws([kq] { Apply(kq, Change(3, EvfiltTimer, EvAdd | EvReceipt, 0, 1)); }));
    Require(Apply(kq, Change(4, EvfiltTimer, EvAdd | EvDisable, 0, 60000)) == 0);
    Require(Throws([kq] { Apply(kq, Change(4, EvfiltTimer, EvAdd | EvReceipt, NoteSeconds, INTPTR_MAX)); }));
    receipt(Change(4, EvfiltTimer, EvAdd | EvReceipt, 0, 10, &second), 0);
    Require(close_nid_postfix(kq) == 0);
}

static void TimerReadd() {
    const int kq = kqueue_nid_postfix();
    int first = 0;
    int second = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(6, EvfiltTimer, EvAdd, 0, 10, &first)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(Apply(kq, Change(6, EvfiltTimer, EvAdd, 0, 1000, &second)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == 6 && events[0].data >= 6 && events[0].udata == &second);
    Require(Apply(kq, Change(6, EvfiltTimer, EvDelete)) == 0);

    const auto armed = std::chrono::steady_clock::now();
    Require(Apply(kq, Change(7, EvfiltTimer, EvAdd, 0, 50)) == 0);
    Require(Apply(kq, Change(7, EvfiltTimer, EvAdd, 0, 10)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 7);
    Require(std::chrono::steady_clock::now() - armed >= std::chrono::milliseconds(49));
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == 7 && events[0].data >= 6);
    Require(Apply(kq, Change(7, EvfiltTimer, EvDelete)) == 0);

    Require(Apply(kq, Change(8, EvfiltTimer, EvAdd, 0, 10)) == 0);
    Require(Apply(kq, Change(8, EvfiltTimer, EvAdd, 0, 100)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 8);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == 8 && events[0].data >= 1 && events[0].data <= 4);
    Require(Apply(kq, Change(8, EvfiltTimer, EvDelete)) == 0);

    Require(Apply(kq, Change(9, EvfiltTimer, EvAdd, 0, 20)) == 0);
    Require(Apply(kq, Change(9, EvfiltTimer, EvAdd | EvOneshot, 0, 20)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 9);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 9);
    Require(Apply(kq, Change(9, EvfiltTimer, EvDelete)) == 0);

    Require(Apply(kq, Change(10, EvfiltTimer, EvAdd | EvOneshot, 0, 100000)) == 0);
    Require(Throws([kq] { Apply(kq, Change(10, EvfiltTimer, EvAdd, 0, 5)); }));
    Require(Apply(kq, Change(11, EvfiltTimer, EvAdd, 0, 100000)) == 0);
    Require(Apply(kq, Change(11, EvfiltTimer, EvAdd, NoteMseconds, 100000)) == 0);
    Require(Throws([kq] { Apply(kq, Change(11, EvfiltTimer, EvAdd, NoteMseconds | NoteUseconds, 5)); }));
    Require(Throws([kq] { Apply(kq, Change(11, EvfiltTimer, EvAdd, 0x10, 5)); }));
    Require(Apply(kq, Change(11, EvfiltTimer, EvAdd, 0, 0)) == 0);
    Require(Throws([kq] { Apply(kq, Change(11, EvfiltTimer, EvAdd, 0, INTPTR_MAX)); }));
    Require(Throws([kq] { Apply(kq, Change(11, EvfiltTimer, EvAdd | EvClear, 0, 5)); }));
    Require(Apply(kq, Change(11, EvfiltTimer, EvEnable, 0, 5)) == 0);
    Require(Apply(kq, Change(12, EvfiltTimer, EvAdd | EvDisable, 0, 100000)) == 0);
    Require(Apply(kq, Change(12, EvfiltTimer, EvAdd, 0, 5)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Require(Poll(kq, events, 4) == 0);

    Require(Apply(kq, Change(14, EvfiltTimer, EvAdd | EvOneshot, 0, 100)) == 0);
    const auto oneShotArmed = std::chrono::steady_clock::now();
    Require(Apply(kq, Change(14, EvfiltTimer, EvAdd | EvOneshot, 0, 10)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    Require(Poll(kq, events, 4) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 14 && events[0].data == 1);
    Require(std::chrono::steady_clock::now() - oneShotArmed >= std::chrono::milliseconds(90));
    Require(Poll(kq, events, 4) == 0);

    const KernelTimespec halfSecond{0, 500000000};
    Require(Apply(kq, Change(15, EvfiltTimer, EvAdd | EvOneshot, 0, INTPTR_MAX)) == 0);
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &halfSecond) == 1 && events[0].ident == 15 && events[0].data == 1);
    Require(Apply(kq, Change(16, EvfiltTimer, EvAdd | EvOneshot, NoteSeconds, INTPTR_MAX)) == 0);
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &halfSecond) == 1 && events[0].ident == 16 && events[0].data == 1);

    Require(Apply(kq, Change(13, EvfiltTimer, EvAdd, 0, 30)) == 0);
    const auto unitArmed = std::chrono::steady_clock::now();
    Require(Apply(kq, Change(13, EvfiltTimer, EvAdd, NoteMseconds, 30)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == 13);
    Require(std::chrono::steady_clock::now() - unitArmed >= std::chrono::milliseconds(20));
    Require(Apply(kq, Change(13, EvfiltTimer, EvDelete)) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void UnsupportedFilters() {
    const int kq = kqueue_nid_postfix();
    for (const std::int16_t filter : {EvfiltAio, EvfiltLio, EvfiltSendfile}) {
        RequireFailure(Apply(kq, Change(0, filter, EvAdd)), GuestEperm);
        RequireFailure(Apply(kq, Change(5, filter, EvAdd)), GuestEperm);
        RequireFailure(Apply(kq, Change(5, filter, EvAdd | EvClear)), GuestEperm);
        RequireFailure(Apply(kq, Change(5, filter, EvDelete)), GuestEnoent);
        RequireFailure(Apply(kq, Change(5, filter, EvEnable)), GuestEnoent);
        const KernelEvent add = Change(5, filter, EvAdd, 7, 9);
        KernelEvent failed[1]{};
        Require(kevent_nid_postfix(kq, &add, 1, failed, 1, nullptr) == 1);
        Require(failed[0].flags == EvError && failed[0].data == GuestEperm && failed[0].fflags == 0);
    }
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltProcdesc, EvAdd)), GuestEinval);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[1]), EvfiltProcdesc, EvAdd)), GuestEinval);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltProcdesc, EvAdd)), GuestEinval);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltProcdesc, EvDelete)), GuestEnoent);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(kq), EvfiltProcdesc, EvAdd)), GuestEinval);
    RequireFailure(Apply(kq, Change(std::uintptr_t{1} << 40, EvfiltProcdesc, EvAdd)), GuestEbadf);
    const KernelEvent attach = Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltProcdesc, EvAdd, 7, 9);
    KernelEvent failed[1]{};
    Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
    Require(failed[0].flags == EvError && failed[0].data == GuestEinval && failed[0].fflags == 0);
    const int random = open_nid_postfix("/dev/urandom", 0, 0);
    Require(random >= 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(random), EvfiltProcdesc, EvAdd)), GuestEnodev);
    Require(Throws([kq] { Apply(kq, Change(2, EvfiltProcdesc, EvAdd)); }));
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(random), EvfiltProcdesc, EvDelete)), GuestEnoent);
    Require(close_nid_postfix(random) == 0);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltProcdesc, EvAdd)), GuestEbadf);
    Require(close_nid_postfix(kq) == 0);
}

static void EqueueIsKqueueDescriptor() {
    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "kqueue descriptor") == SceOk);
    const int kq = static_cast<int>(static_cast<std::uint32_t>(eq));
    Require((eq >> 32) != 0 && kq > 0 && kq < FirstSocket);
    Require(Apply(kq, Change(9, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(kq, Change(9, EvfiltUser, 0, NoteTrigger)) == 0);
    KernelEvent events[2]{};
    int out = 0;
    const KernelUseconds none = 0;
    Require(sceKernelWaitEqueue(eq, events, 2, &out, &none) == SceOk && out == 1 && events[0].ident == 9 && events[0].filter == EvfiltUser);
    Require(sceKernelDeleteEqueue(eq ^ (KernelEqueue{1} << 32)) == SceEbadf);
    Require(sceKernelDeleteEqueue(eq) == SceOk);
    RequireFailure(Poll(kq, events, 2), GuestEbadf);
    Require(sceKernelDeleteEqueue(eq) == SceEbadf);

    Require(sceKernelCreateEqueue(&eq, "closed descriptor") == SceOk);
    Require(close_nid_postfix(static_cast<int>(static_cast<std::uint32_t>(eq))) == 0);
    Require(sceKernelWaitEqueue(eq, events, 2, &out, &none) == SceEbadf);
    Require(sceKernelDeleteEqueue(eq) == SceEbadf);
}

static void FilesystemEvents() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    RequireFailure(Apply(kq, Change(0, EvfiltFs, EvDelete)), GuestEnoent);
    RequireFailure(Apply(kq, Change(0, EvfiltFs, EvEnable)), GuestEnoent);
    const KernelEvent add = Change(0, EvfiltFs, EvAdd | EvReceipt, 7, 9, &marker);
    Require(kevent_nid_postfix(kq, &add, 1, events, 4, nullptr) == 1);
    Require(events[0].ident == 0 && events[0].filter == EvfiltFs && events[0].flags == EvError && events[0].data == 0 && events[0].fflags == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(0, EvfiltFs, EvAdd)) == 0);
    Require(Apply(kq, Change(0, EvfiltFs, EvDisable)) == 0);
    Require(Apply(kq, Change(0, EvfiltFs, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(0, EvfiltFs, EvForceoneshot, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == 0 && events[0].filter == EvfiltFs && events[0].flags == (EvReceipt | EvClear | EvOneshot));
    Require(events[0].fflags == 0 && events[0].data == 0 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(0, EvfiltFs, EvDelete)), GuestEnoent);
    Require(Apply(kq, Change(0, EvfiltFs, EvAdd)) == 0);
    Require(Apply(kq, Change(0, EvfiltFs, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(0, EvfiltFs, EvDelete)), GuestEnoent);
    Require(close_nid_postfix(kq) == 0);
}

static void ProcessExitOnSelf() {
    const int kq = kqueue_nid_postfix();
    const auto self = static_cast<std::uintptr_t>(getpid_nid_postfix());
    int marker = 0;
    KernelEvent events[4]{};
    RequireFailure(Apply(kq, Change(self, EvfiltProc, EvDelete)), GuestEnoent);
    const KernelEvent add = Change(self, EvfiltProc, EvAdd | EvReceipt, NoteExit, 9, &marker);
    Require(kevent_nid_postfix(kq, &add, 1, events, 4, nullptr) == 1);
    Require(events[0].ident == self && events[0].filter == EvfiltProc && events[0].flags == EvError && events[0].data == 0 && events[0].fflags == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvAdd, NoteExit)) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvAdd)) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvDisable)) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvForceoneshot, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == self && events[0].filter == EvfiltProc && events[0].flags == (EvReceipt | EvClear | EvOneshot));
    Require(events[0].fflags == 0 && events[0].data == 0 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(self, EvfiltProc, EvDelete)), GuestEnoent);
    Require(Apply(kq, Change(self, EvfiltProc, EvAdd | EvOneshot, NoteExit)) == 0);
    Require(Apply(kq, Change(self, EvfiltProc, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(self, EvfiltProc, EvEnable)), GuestEnoent);
    Require(close_nid_postfix(kq) == 0);
}

static void UserEvents() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(5, EvfiltUser, EvAdd | EvClear, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    std::thread trigger([kq, &marker] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Require(Apply(kq, Change(5, EvfiltUser, 0, NoteTrigger | NoteFfcopy | 0x123, 77, &marker)) == 0);
    });
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, nullptr) == 1);
    trigger.join();
    Require(events[0].ident == 5 && events[0].filter == EvfiltUser && events[0].fflags == 0x123 && events[0].data == 77);
    Require(events[0].udata == &marker && events[0].flags == EvClear);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(5, EvfiltUser, 0, NoteTrigger | NoteFfor | 0x400, 78)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].fflags == 0x523 && events[0].data == 78);

    Require(Apply(kq, Change(6, EvfiltUser, EvAdd)) == 0);
    Require(Apply(kq, Change(6, EvfiltUser, 0, NoteTrigger)) == 0);
    for (int i = 0; i < 2; ++i) {
        Require(Poll(kq, events, 4) == 1 && events[0].ident == 6);
    }
    Require(Apply(kq, Change(6, EvfiltUser, EvClear)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(6, EvfiltUser, EvDelete)) == 0);

    KernelEvent receipt[2]{};
    const KernelEvent change = Change(7, EvfiltUser, EvAdd | EvReceipt, 0x55, 9, &marker);
    Require(kevent_nid_postfix(kq, &change, 1, receipt, 2, nullptr) == 1);
    Require(receipt[0].ident == 7 && receipt[0].flags == EvError && receipt[0].data == 0 && receipt[0].fflags == 0);
    Require(Apply(kq, Change(7, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].fflags == 0x55 && events[0].data == 0 && events[0].flags == EvReceipt);
    Require(close_nid_postfix(kq) == 0);
}

static void UserEventsFollowTriggerOrder() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    for (const std::uintptr_t ident : {1, 2, 3}) {
        Require(Apply(kq, Change(ident, EvfiltUser, EvAdd)) == 0);
    }
    const KernelEvent triggers[] = {
        Change(2, EvfiltUser, 0, NoteTrigger),
        Change(1, EvfiltUser, 0, NoteTrigger),
        Change(3, EvfiltUser, 0, NoteTrigger)
    };
    Require(kevent_nid_postfix(kq, triggers, 3, nullptr, 0, nullptr) == 0);
    KernelEvent events[4]{};
    for (int round = 0; round < 2; ++round) {
        Require(Poll(kq, events, 4) == 3);
        Require(events[0].ident == 2 && events[1].ident == 1 && events[2].ident == 3);
    }

    Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger, 41)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger, 42)) == 0);
    Require(Apply(kq, Change(3, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(kq, events, 1) == 1 && events[0].ident == 2);
    Require(Poll(kq, events, 1) == 1 && events[0].ident == 1 && events[0].data == 42);
    Require(Poll(kq, events, 4) == 3);
    Require(events[0].ident == 3 && events[1].ident == 2 && events[2].ident == 1);
    Require(close_nid_postfix(kq) == 0);
}

static void UserEventsKeepTheirPlaceUntilScanned() {
    KernelEvent events[2]{};
    for (const bool watched : {false, true}) {
        const int kq = kqueue_nid_postfix();
        Require(kq >= 0);
        for (const std::uintptr_t ident : {1, 2}) {
            Require(Apply(kq, Change(ident, EvfiltUser, EvAdd)) == 0);
            Require(Apply(kq, Change(ident, EvfiltUser, 0, NoteTrigger)) == 0);
        }
        Require(Apply(kq, Change(1, EvfiltUser, EvClear)) == 0);
        int outer = -1;
        if (watched) {
            outer = kqueue_nid_postfix();
            Require(outer >= 0 && Apply(outer, Change(static_cast<std::uintptr_t>(kq), EvfiltRead, EvAdd | EvClear)) == 0);
            Require(Poll(outer, events, 2) == 1 && events[0].data == 2);
        }
        Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger, 42)) == 0);
        if (watched) {
            Require(Poll(outer, events, 2) == 0);
            Require(close_nid_postfix(outer) == 0);
        }
        Require(Poll(kq, events, 2) == 2 && events[0].ident == 1 && events[0].data == 42 && events[1].ident == 2);
        Require(Apply(kq, Change(1, EvfiltUser, EvDisable)) == 0);
        Require(Apply(kq, Change(1, EvfiltUser, EvEnable)) == 0);
        Require(Poll(kq, events, 2) == 2 && events[0].ident == 1 && events[1].ident == 2);
        Require(Apply(kq, Change(1, EvfiltUser, EvClear)) == 0);
        Require(Poll(kq, events, 2) == 1 && events[0].ident == 2);
        Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
        Require(Poll(kq, events, 2) == 2 && events[0].ident == 2 && events[1].ident == 1);
        Require(close_nid_postfix(kq) == 0);
    }

    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvAdd | EvOneshot)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvClear)) == 0);
    constexpr short readable = 0x01 | 0x40;
    GuestPollDescriptor descriptorPoll{kq, readable, -1};
    Require(poll_nid_postfix(&descriptorPoll, 1, 0) == 1 && descriptorPoll.revents == readable);
    Require(Poll(kq, events, 2) == 1 && events[0].ident == 1 && events[0].flags == EvOneshot);
    Require(poll_nid_postfix(&descriptorPoll, 1, 0) == 0 && descriptorPoll.revents == 0);
    RequireFailure(Apply(kq, Change(1, EvfiltUser, EvDelete)), GuestEnoent);
    Require(Apply(kq, Change(1, EvfiltUser, EvAdd)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, EvAdd)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvForceoneshot)) == 0);
    Require(Poll(kq, events, 2) == 2 && events[0].ident == 2 && events[1].ident == 1);
    Require(Poll(kq, events, 2) == 1 && events[0].ident == 2);
    RequireFailure(Apply(kq, Change(1, EvfiltUser, EvEnable)), GuestEnoent);
    Require(close_nid_postfix(kq) == 0);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "user queue order") == SceOk);
    const int descriptor = static_cast<int>(static_cast<std::uint32_t>(eq));
    for (const int id : {1, 2}) {
        Require(sceKernelAddUserEvent(eq, id) == SceOk);
        Require(sceKernelTriggerUserEvent(eq, id, nullptr) == SceOk);
    }
    Require(Apply(descriptor, Change(1, EvfiltUser, EvClear)) == 0);
    Require(sceKernelTriggerUserEvent(eq, 1, nullptr) == SceOk);
    Require(Poll(descriptor, events, 2) == 2 && events[0].ident == 1 && events[1].ident == 2);
    Require(sceKernelDeleteEqueue(eq) == SceOk);
}

static void DisabledScanKeepsUserActivation() {
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    Require(inner >= 0 && outer >= 0);
    Require(Apply(outer, Change(static_cast<std::uintptr_t>(inner), EvfiltRead, EvAdd)) == 0);
    KernelEvent events[2]{};
    Require(Apply(inner, Change(1, EvfiltUser, EvAdd)) == 0);
    Require(Apply(inner, Change(2, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, EvDisable)) == 0);
    Require(Poll(inner, events, 2) == 0);
    Require(Poll(outer, events, 2) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, EvEnable | EvClear)) == 0);
    Require(Poll(outer, events, 2) == 1 && events[0].data == 1);
    Require(Apply(inner, Change(2, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(inner, events, 2) == 2 && events[0].ident == 1 && events[1].ident == 2);
    Require(Apply(inner, Change(1, EvfiltUser, EvClear)) == 0);
    Require(Poll(inner, events, 2) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, EvDisable)) == 0);
    Require(Apply(inner, Change(1, EvfiltUser, EvEnable)) == 0);
    Require(Poll(outer, events, 2) == 0);
    Require(close_nid_postfix(outer) == 0 && close_nid_postfix(inner) == 0);
}

static void ReenabledUserEventFollowsQueuedEvents() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvDisable)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvEnable)) == 0);
    Require(Apply(kq, Change(2, EvfiltUser, 0, NoteTrigger)) == 0);
    KernelEvent event{};
    Require(Poll(kq, &event, 1) == 1 && event.ident == 2);
    Require(Poll(kq, &event, 1) == 1 && event.ident == 1);
    Require(Poll(kq, &event, 1) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void UserEventWakesEveryWaiter() {
    const int kq = kqueue_nid_postfix();
    Require(Apply(kq, Change(8, EvfiltUser, EvAdd)) == 0);
    std::chrono::steady_clock::duration waited[2]{};
    auto wait = [kq, &waited](int index) {
        const KernelTimespec limit{5, 0};
        KernelEvent event{};
        const auto start = std::chrono::steady_clock::now();
        Require(kevent_nid_postfix(kq, nullptr, 0, &event, 1, &limit) == 1 && event.ident == 8);
        waited[index] = std::chrono::steady_clock::now() - start;
    };
    std::thread first(wait, 0);
    std::thread second(wait, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(Apply(kq, Change(8, EvfiltUser, 0, NoteTrigger)) == 0);
    first.join();
    second.join();
    Require(waited[0] < std::chrono::seconds(2) && waited[1] < std::chrono::seconds(2));
    Require(close_nid_postfix(kq) == 0);
}

static void SignalEvents() {
    constexpr int Sigalrm = 14;
    constexpr int Sigusr1 = 30;
    constexpr int Sigusr2 = 31;
    const auto alrm = static_cast<std::uintptr_t>(Sigalrm);
    const auto usr1 = static_cast<std::uintptr_t>(Sigusr1);
    const auto usr2 = static_cast<std::uintptr_t>(Sigusr2);
    const auto ignore = reinterpret_cast<GuestHandler>(std::uintptr_t{1});
    const GuestHandler previousUsr1 = signal_nid_postfix(Sigusr1, ignore);
    const GuestHandler previousAlrm = signal_nid_postfix(Sigalrm, ignore);
    const int kq = kqueue_nid_postfix();
    const int self = getpid_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    RequireFailure(Apply(kq, Change(usr1, EvfiltSignal, EvDelete)), GuestEnoent);
    RequireFailure(Apply(kq, Change(usr1, EvfiltSignal, EvEnable)), GuestEnoent);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvAdd, 7, 9, &marker)) == 0);
    Require(Apply(kq, Change(usr2, EvfiltSignal, EvAdd)) == 0);
    Require(Apply(kq, Change(alrm, EvfiltSignal, EvAdd)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(kill_nid_postfix(self, 0) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(raise_nid_postfix(Sigusr1) == 0);
    Require(kill_nid_postfix(self, Sigusr1) == 0);
    Require(pthread_kill_nid_postfix(scePthreadSelf(), Sigusr1) == 0);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == usr1 && events[0].filter == EvfiltSignal && events[0].flags == EvClear);
    Require(events[0].fflags == 0 && events[0].data == 3 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvDisable)) == 0);
    Require(raise_nid_postfix(Sigusr1) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == usr1 && events[0].data == 1);
    const GuestItimerval once{{0, 0}, {0, 20000}};
    Require(setitimer_nid_postfix(0, &once, nullptr) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == alrm && events[0].filter == EvfiltSignal && events[0].data == 1);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(usr1, EvfiltSignal, EvDelete)), GuestEnoent);
    Require(raise_nid_postfix(Sigusr1) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvAdd | EvDisable)) == 0);
    Require(raise_nid_postfix(Sigusr1) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == usr1 && events[0].data == 1);
    Require(Apply(kq, Change(usr1, EvfiltSignal, EvDelete)) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(raise_nid_postfix(Sigusr1) == 0);
    Require(signal_nid_postfix(Sigusr1, previousUsr1) == ignore);
    Require(signal_nid_postfix(Sigalrm, previousAlrm) == ignore);
}

static void PipeRead() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    const auto readEnd = static_cast<std::uintptr_t>(pipe[0]);
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(readEnd, EvfiltRead, EvAdd, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "abc", 3) == 3);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == readEnd && events[0].filter == EvfiltRead && events[0].data == 3 && events[0].udata == &marker && (events[0].flags & EvEof) == 0);
    char buffer[4]{};
    Require(read_nid_postfix(pipe[0], buffer, sizeof(buffer)) == 3);
    Require(Poll(kq, events, 4) == 0);
    const KernelTimespec limit{5, 0};
    const auto start = std::chrono::steady_clock::now();
    std::thread writer([&pipe] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(write_nid_postfix(pipe[1], "d", 1) == 1);
    });
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &limit) == 1);
    const auto waited = std::chrono::steady_clock::now() - start;
    writer.join();
    Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
    Require(events[0].ident == readEnd && events[0].data == 1);
    Require(close_nid_postfix(pipe[1]) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 1 && (events[0].flags & EvEof) != 0);
    Require(read_nid_postfix(pipe[0], buffer, sizeof(buffer)) == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 0 && (events[0].flags & EvEof) != 0);
    Require(close_nid_postfix(pipe[0]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

#ifndef __APPLE__
static void PipeWrite() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    const auto writeEnd = static_cast<std::uintptr_t>(pipe[1]);
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(writeEnd, EvfiltWrite, EvAdd, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == writeEnd && events[0].filter == EvfiltWrite && events[0].udata == &marker && (events[0].flags & EvEof) == 0);
    const std::int64_t empty = events[0].data;
    Require(empty >= PipeAtomic);
    Require(write_nid_postfix(pipe[1], "abc", 3) == 3);
    Require(Poll(kq, events, 4) == 1 && events[0].data == empty - 3);
    std::int64_t queued = 3;
#ifdef _WIN32
    const std::string fill(static_cast<std::size_t>(empty - queued), 'x');
    Require(write_nid_postfix(pipe[1], fill.data(), static_cast<std::int64_t>(fill.size())) == static_cast<std::int64_t>(fill.size()));
    queued += static_cast<std::int64_t>(fill.size());
#else
    Require(fcntl_nid_postfix(pipe[1], SetStatusFlags, NonBlocking) == 0);
    const std::string chunk(4096, 'x');
    for (;;) {
        const std::int64_t written = write_nid_postfix(pipe[1], chunk.data(), static_cast<std::int64_t>(chunk.size()));
        if (written < 0) {
            Require(*__error_nid_postfix() == GuestEagain);
            break;
        }
        queued += written;
    }
#endif
    Require(queued > PipeAtomic);
    Require(Poll(kq, events, 4) == 0);
    const KernelTimespec limit{5, 0};
    const auto start = std::chrono::steady_clock::now();
    std::thread reader([&pipe, queued] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::string drained(static_cast<std::size_t>(queued), '\0');
        std::int64_t done = 0;
        while (done < queued) {
            const std::int64_t got = read_nid_postfix(pipe[0], drained.data() + done, static_cast<std::uint64_t>(queued - done));
            Require(got > 0);
            done += got;
        }
    });
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &limit) == 1);
    const auto waited = std::chrono::steady_clock::now() - start;
    reader.join();
    Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
    Require(events[0].ident == writeEnd && events[0].data >= PipeAtomic && (events[0].flags & EvEof) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == empty);
    Require(close_nid_postfix(pipe[0]) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 0 && (events[0].flags & EvEof) != 0);
    const int late = kqueue_nid_postfix();
    RequireFailure(Apply(late, Change(writeEnd, EvfiltWrite, EvAdd)), GuestEpipe);
    Require(close_nid_postfix(late) == 0);
    Require(close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}
#endif

static void SocketPair() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvAdd, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == static_cast<std::uintptr_t>(pair[0]) && events[0].filter == EvfiltRead && events[0].data == 3 && events[0].udata == &marker);
    Require(Poll(kq, events, 4) == 1);
    char buffer[4]{};
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 3);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvAdd | EvOneshot)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].filter == EvfiltWrite);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvDelete)), GuestEnoent);
    const int space = kqueue_nid_postfix();
    Require(Apply(space, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvAdd)) == 0);
    Require(Poll(space, events, 4) == 1 && events[0].filter == EvfiltWrite);
    const std::intptr_t idle = events[0].data;
    Require(idle > 0);
    const std::string payload(1000, 'p');
    Require(send_nid_postfix(pair[1], payload.data(), payload.size(), 0) == static_cast<std::int64_t>(payload.size()));
    Require(Poll(space, events, 4) == 1 && events[0].filter == EvfiltWrite);
#if defined(__linux__) || defined(__APPLE__)
    Require(events[0].data <= idle - static_cast<std::intptr_t>(payload.size()));
#else
    Require(events[0].data > 0 && events[0].data <= idle);
#endif
    std::string drained(payload.size(), '\0');
    Require(recv_nid_postfix(pair[0], drained.data(), drained.size(), 0) == static_cast<std::int64_t>(drained.size()));
    Require(Poll(space, events, 4) == 1 && events[0].filter == EvfiltWrite && events[0].data == idle);
    Require(Apply(space, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvDelete)) == 0);
    Require(close_nid_postfix(space) == 0);
    Require(close_nid_postfix(pair[0]) == 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvDelete)), GuestEbadf);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void WatchKqueue() {
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    const auto watched = static_cast<std::uintptr_t>(inner);
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(inner, Change(5, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(inner, Change(6, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd, 0, 0, &marker)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(inner, events, 4) == 0);

    Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1);
    Require(events[0].ident == watched && events[0].filter == EvfiltRead && events[0].flags == 0 && events[0].fflags == 0);
    Require(events[0].data == 1 && events[0].udata == &marker);
    Require(Apply(inner, Change(6, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 2);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 2);
    Require(Poll(inner, events, 1) == 1);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 1);
    Require(Poll(inner, events, 4) == 1);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(outer, Change(watched, EvfiltRead, EvDisable, 0, 0, &marker)) == 0);
    Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvEnable, 0, 0, &marker)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 1);
    Require(Poll(inner, events, 4) == 1);

    const KernelTimespec limit{5, 0};
    auto start = std::chrono::steady_clock::now();
    std::thread trigger([inner] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    });
    Require(kevent_nid_postfix(outer, nullptr, 0, events, 4, &limit) == 1);
    auto waited = std::chrono::steady_clock::now() - start;
    trigger.join();
    Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
    Require(events[0].ident == watched && events[0].data == 1 && events[0].udata == &marker);
    Require(Poll(inner, events, 4) == 1);

    start = std::chrono::steady_clock::now();
    std::thread blocked([outer] {
        KernelEvent event{};
        Require(kevent_nid_postfix(outer, nullptr, 0, &event, 1, nullptr) == 1 && event.data == 1);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(Apply(inner, Change(6, EvfiltUser, 0, NoteTrigger)) == 0);
    blocked.join();
    waited = std::chrono::steady_clock::now() - start;
    Require(waited < std::chrono::seconds(4));
    Require(Poll(inner, events, 4) == 1);

    Require(Apply(inner, Change(7, EvfiltTimer, EvAdd, 0, 60)) == 0);
    start = std::chrono::steady_clock::now();
    Require(kevent_nid_postfix(outer, nullptr, 0, events, 4, &limit) == 1);
    waited = std::chrono::steady_clock::now() - start;
    Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
    Require(events[0].ident == watched && events[0].data == 1);
    Require(Poll(inner, events, 4) == 1 && events[0].ident == 7);
    Require(Apply(inner, Change(7, EvfiltTimer, EvDelete)) == 0);
    Require(Poll(outer, events, 4) == 0);

    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(Apply(inner, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvAdd)) == 0);
    Require(Poll(outer, events, 4) == 0);
    std::thread sender([&pair] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
    });
    Require(kevent_nid_postfix(outer, nullptr, 0, events, 4, &limit) == 1);
    sender.join();
    Require(events[0].ident == watched && events[0].data == 1);
    char buffer[4]{};
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 3);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(inner, events, 4) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);

    const int top = kqueue_nid_postfix();
    const auto middle = static_cast<std::uintptr_t>(outer);
    Require(Apply(top, Change(middle, EvfiltRead, EvAdd)) == 0);
    Require(Poll(top, events, 4) == 0);
    std::thread deep([inner] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    });
    Require(kevent_nid_postfix(top, nullptr, 0, events, 4, &limit) == 1);
    deep.join();
    Require(events[0].ident == middle && events[0].data == 1);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched);
    Require(Poll(inner, events, 4) == 1);
    Require(Poll(top, events, 4) == 1 && events[0].ident == middle && events[0].data == 1);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(top, events, 4) == 0);
    Require(Apply(top, Change(middle, EvfiltRead, EvDelete)) == 0);
    Require(close_nid_postfix(top) == 0);

    Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvDelete)) == 0);
    RequireFailure(Apply(outer, Change(watched, EvfiltRead, EvDelete)), GuestEnoent);
    Require(Poll(outer, events, 4) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvDispatch, 0, 0, &marker)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 1 && events[0].flags == EvDispatch);
    Require(Poll(outer, events, 4) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvEnable, 0, 0, &marker)) == 0);
    Require(Poll(outer, events, 4) == 1);
    Require(Apply(outer, Change(watched, EvfiltRead, EvDelete)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvOneshot)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 1 && events[0].flags == EvOneshot);
    Require(Poll(outer, events, 4) == 0);
    RequireFailure(Apply(outer, Change(watched, EvfiltRead, EvDelete)), GuestEnoent);
    Require(Poll(inner, events, 4) == 1);

    RequireFailure(Apply(outer, Change(watched, EvfiltWrite, EvAdd)), GuestEinval);
    RequireFailure(Apply(outer, Change(watched, EvfiltVnode, EvAdd, NoteWrite)), GuestEinval);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvDelete)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd)) == 0);
    Require(ThrownMessage([inner, outer] { Apply(inner, Change(static_cast<std::uintptr_t>(outer), EvfiltRead, EvAdd)); }).find("watches the kqueue") != std::string::npos);
    Require(Apply(inner, Change(5, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 1);

    Require(close_nid_postfix(inner) == 0);
    Require(Poll(outer, events, 4) == 0);
    RequireFailure(Apply(outer, Change(watched, EvfiltRead, EvDelete)), GuestEbadf);
    Require(close_nid_postfix(outer) == 0);
}

static void ClearedKqueue() {
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    Require(inner >= 0 && outer >= 0);
    const auto watched = static_cast<std::uintptr_t>(inner);
    KernelEvent events[4]{};
    Require(Apply(inner, Change(7, EvfiltUser, EvAdd)) == 0);
    Require(Apply(inner, Change(8, EvfiltUser, EvAdd)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(inner, Change(7, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1 && (events[0].flags & EvClear) != 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(inner, events, 4) == 1);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(inner, Change(8, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 2);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(outer, Change(watched, EvfiltRead, EvDelete)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].data == 2);
    Require(Poll(outer, events, 4) == 0);
    Require(close_nid_postfix(outer) == 0 && close_nid_postfix(inner) == 0);
}

static void ClearedKqueueRechecksTheWatchedCount() {
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    Require(inner >= 0 && outer >= 0);
    const auto watched = static_cast<std::uintptr_t>(inner);
    KernelEvent events[4]{};
    Require(Apply(inner, Change(7, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(inner, Change(8, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(outer, Change(1, EvfiltUser, EvAdd | EvClear)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);

    Require(Apply(inner, Change(7, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(outer, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(inner, events, 4) == 1 && events[0].ident == 7);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == 1 && events[0].filter == EvfiltUser);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(inner, Change(7, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(inner, Change(8, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(outer, Change(1, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(inner, events, 1) == 1);
    Require(Poll(outer, events, 4) == 2);
    const bool watchedFirst = events[0].ident == watched;
    const KernelEvent& userEvent = events[watchedFirst ? 1 : 0];
    const KernelEvent& watchedEvent = events[watchedFirst ? 0 : 1];
    Require(userEvent.ident == 1 && userEvent.filter == EvfiltUser);
    Require(watchedEvent.ident == watched && watchedEvent.filter == EvfiltRead && watchedEvent.data == 1);
    Require(Poll(outer, events, 4) == 0);

    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(outer, events, 4) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvDisable)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvEnable)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watched && events[0].data == 1);
    Require(Poll(inner, events, 4) == 1);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(close_nid_postfix(outer) == 0 && close_nid_postfix(inner) == 0);
}

static void WatchedKqueueReevaluation() {
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    const int top = kqueue_nid_postfix();
    Require(inner >= 0 && outer >= 0 && top >= 0);
    const auto watchedInner = static_cast<std::uintptr_t>(inner);
    const auto watchedOuter = static_cast<std::uintptr_t>(outer);
    KernelEvent events[4]{};

    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(Apply(inner, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd)) == 0);
    Require(Apply(inner, Change(41, EvfiltUser, EvAdd)) == 0);
    Require(Apply(outer, Change(watchedInner, EvfiltRead, EvAdd)) == 0);
    Require(Apply(top, Change(watchedOuter, EvfiltRead, EvAdd)) == 0);
    Require(Poll(top, events, 4) == 0);

    Require(write_nid_postfix(pipe[1], "x", 1) == 1);
    Require(Apply(inner, Change(41, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 2);
    Require(Poll(top, events, 4) == 1 && events[0].ident == watchedOuter && events[0].data == 1);

    Require(Apply(inner, Change(41, EvfiltUser, EvDisable)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 2);
    Require(Poll(inner, events, 4) == 1 && events[0].filter == EvfiltRead);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 1);
    Require(Apply(inner, Change(41, EvfiltUser, EvEnable)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 2);

    char byte = 0;
    Require(read_nid_postfix(pipe[0], &byte, 1) == 1);
    Require(Apply(inner, Change(41, EvfiltUser, EvClear)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 2);
    Require(Poll(inner, events, 4) == 0);
    Require(Poll(top, events, 4) == 1 && events[0].ident == watchedOuter && events[0].data == 1);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(top, events, 4) == 0);

    Require(Apply(inner, Change(41, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(inner, Change(41, EvfiltUser, EvClear)) == 0);
    Require(Poll(top, events, 4) == 1 && events[0].ident == watchedOuter && events[0].data == 1);
    Require(Poll(inner, events, 4) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(top, events, 4) == 0);

    Require(Apply(outer, Change(watchedInner, EvfiltRead, EvDelete)) == 0);
    Require(write_nid_postfix(pipe[1], "y", 1) == 1);
    Require(Apply(outer, Change(watchedInner, EvfiltRead, EvAdd | EvOneshot)) == 0);
    Require(read_nid_postfix(pipe[0], &byte, 1) == 1);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 1 && events[0].flags == EvOneshot);
    Require(Poll(outer, events, 4) == 0);
    RequireFailure(Apply(outer, Change(watchedInner, EvfiltRead, EvDelete)), GuestEnoent);
    Require(Poll(inner, events, 4) == 0);

    Require(Apply(outer, Change(watchedInner, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "w", 1) == 1);
    Require(read_nid_postfix(pipe[0], &byte, 1) == 1);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 1 && (events[0].flags & EvClear) != 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Apply(inner, Change(41, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Apply(inner, Change(41, EvfiltUser, EvClear)) == 0);
    Require(Poll(outer, events, 4) == 1 && events[0].ident == watchedInner && events[0].data == 2);
    Require(Apply(inner, Change(41, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(outer, events, 4) == 0);
    Require(Poll(inner, events, 4) == 1 && events[0].ident == 41);
    Require(Apply(inner, Change(41, EvfiltUser, EvClear)) == 0);

    Require(ThrownMessage([inner, top] { Apply(inner, Change(static_cast<std::uintptr_t>(top), EvfiltRead, EvAdd)); }).find("watches the kqueue") != std::string::npos);

    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(top) == 0 && close_nid_postfix(outer) == 0 && close_nid_postfix(inner) == 0);
}

static void WatchedKqueueCountsQueuedPipeNotes() {
    const int watched = kqueue_nid_postfix();
    const int watching = kqueue_nid_postfix();
    Require(watched >= 0 && watching >= 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    const auto queue = static_cast<std::uintptr_t>(watched);
    const auto reader = static_cast<std::uintptr_t>(pipe[0]);
    KernelEvent events[4]{};
    char bytes[4]{};
    Require(Apply(watched, Change(reader, EvfiltRead, EvAdd)) == 0);
    Require(Apply(watching, Change(queue, EvfiltRead, EvAdd)) == 0);
    Require(Poll(watching, events, 4) == 0);

    Require(write_nid_postfix(pipe[1], "a", 1) == 1);
    Require(read_nid_postfix(pipe[0], bytes, 1) == 1);
    Require(Poll(watching, events, 4) == 1 && events[0].ident == queue && events[0].flags == 0 && events[0].fflags == 0 && events[0].data == 1);
    Require(Poll(watched, events, 4) == 0);
    Require(Poll(watching, events, 4) == 0);

    Require(write_nid_postfix(pipe[1], "b", 1) == 1);
    Require(Poll(watching, events, 4) == 1 && events[0].data == 1);
    KernelIovec vector{bytes, 1};
    Require(readv_nid_postfix(pipe[0], &vector, 1) == 1);
    Require(Poll(watching, events, 4) == 1 && events[0].data == 1);
    Require(write_nid_postfix(pipe[1], "cd", 2) == 2);
    Require(Poll(watching, events, 4) == 1 && events[0].data == 1);
    Require(Poll(watched, events, 4) == 1 && events[0].ident == reader && events[0].data == 2);
    Require(Poll(watching, events, 4) == 1 && events[0].data == 1);
    Require(read_nid_postfix(pipe[0], bytes, 2) == 2);
    Require(Poll(watched, events, 4) == 0);
    Require(Apply(watched, Change(reader, EvfiltRead, EvDelete)) == 0);

    Require(Apply(watched, Change(reader, EvfiltRead, EvAdd | EvOneshot)) == 0);
    Require(write_nid_postfix(pipe[1], "e", 1) == 1);
    Require(read_nid_postfix(pipe[0], bytes, 1) == 1);
    Require(Poll(watching, events, 4) == 1 && events[0].ident == queue && events[0].data == 1);
    Require(Poll(watched, events, 4) == 1 && events[0].ident == reader && events[0].flags == EvOneshot && events[0].data == 0);
    Require(Poll(watched, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "f", 1) == 1);
    Require(Poll(watched, events, 4) == 0);
    Require(Poll(watching, events, 4) == 0);

    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(watching) == 0 && close_nid_postfix(watched) == 0);
}

static void WatchedKqueueReportsFileNoteAsLastEvaluated() {
    const std::string path = "anyps5-kqueue-oneshot-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    const int watched = kqueue_nid_postfix();
    const int watching = kqueue_nid_postfix();
    Require(file >= 0 && watched >= 0 && watching >= 0);
    Require(write_nid_postfix(file, "a", 1) == 1 && lseek_nid_postfix(file, 0, 0) == 0);
    const auto ident = static_cast<std::uintptr_t>(file);
    const auto queue = static_cast<std::uintptr_t>(watched);
    KernelEvent events[4]{};
    char byte = 0;
    Require(Apply(watching, Change(queue, EvfiltRead, EvAdd)) == 0);
    Require(Apply(watched, Change(ident, EvfiltRead, EvAdd | EvOneshot)) == 0);
    Require(read_nid_postfix(file, &byte, 1) == 1 && byte == 'a');
    Require(Poll(watching, events, 4) == 1 && events[0].ident == queue && events[0].data == 1);
    Require(Poll(watched, events, 4) == 1 && events[0].ident == ident && events[0].flags == EvOneshot && events[0].data == 1);
    Require(Poll(watched, events, 4) == 0);
    Require(Poll(watching, events, 4) == 0);
    Require(close_nid_postfix(watching) == 0 && close_nid_postfix(watched) == 0 && close_nid_postfix(file) == 0);
    Require(unlink_nid_postfix(path.c_str()) == 0);
}

static void ReadsBesideBlockedPipeOfWatchedKqueue() {
    const int watched = kqueue_nid_postfix();
    const int watching = kqueue_nid_postfix();
    Require(watched >= 0 && watching >= 0);
    int blocked[2];
    int other[2];
    Require(pipe_nid_postfix(blocked) == 0 && pipe_nid_postfix(other) == 0);
    Require(Apply(watched, Change(static_cast<std::uintptr_t>(blocked[0]), EvfiltRead, EvAdd)) == 0);
    Require(Apply(watching, Change(static_cast<std::uintptr_t>(watched), EvfiltRead, EvAdd)) == 0);
    const int unrelated = kqueue_nid_postfix();
    Require(unrelated >= 0);
    std::atomic<bool> entering{false};
    std::atomic<bool> returned{false};
    std::thread reader([&] {
        char byte = 0;
        entering = true;
        Require(read_nid_postfix(blocked[0], &byte, 1) == 1 && byte == 'x');
        returned = true;
    });
    while (!entering) {
        std::this_thread::yield();
    }
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    do {
        char byte = 0;
        KernelEvent events[4]{};
        Require(write_nid_postfix(other[1], "y", 1) == 1);
        Require(read_nid_postfix(other[0], &byte, 1) == 1 && byte == 'y');
        Require(Poll(unrelated, events, 4) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < until);
    Require(!returned);
    Require(write_nid_postfix(blocked[1], "x", 1) == 1);
    reader.join();
    Require(close_nid_postfix(unrelated) == 0);
    for (const int descriptor : {blocked[0], blocked[1], other[0], other[1], watching, watched}) {
        Require(close_nid_postfix(descriptor) == 0);
    }
}

static void RunOnOneCpuOnLinux() {
#ifdef __linux__
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    Require(sched_getaffinity(0, sizeof(allowed), &allowed) == 0);
    int first = 0;
    while (first < CPU_SETSIZE && !CPU_ISSET(first, &allowed)) ++first;
    Require(first < CPU_SETSIZE);
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(first, &one);
    Require(sched_setaffinity(0, sizeof(one), &one) == 0);
#endif
}

static void ClearedKqueueKeepsConcurrentActivations() {
    RunOnOneCpuOnLinux();
    const int inner = kqueue_nid_postfix();
    const int outer = kqueue_nid_postfix();
    Require(inner >= 0 && outer >= 0);
    const auto watched = static_cast<std::uintptr_t>(inner);
    KernelEvent events[4]{};
    Require(Apply(inner, Change(7, EvfiltUser, EvAdd | EvClear)) == 0);
    for (std::uintptr_t filler = 100; filler < 12100; ++filler) Require(Apply(inner, Change(filler, EvfiltUser, EvAdd)) == 0);
    Require(Apply(outer, Change(watched, EvfiltRead, EvAdd | EvClear)) == 0);
    for (int round = 0; round < 1250; ++round) {
        std::thread trigger([inner] { Require(Apply(inner, Change(7, EvfiltUser, 0, NoteTrigger)) == 0); });
        const int reported = Wait(outer, events, 4);
        trigger.join();
        Require(reported == 1 && events[0].ident == watched);
        Require(Poll(inner, events, 4) == 1);
    }
    Require(close_nid_postfix(outer) == 0 && close_nid_postfix(inner) == 0);
}

static void LowWaterMarks() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto reader = static_cast<std::uintptr_t>(pair[0]);
    KernelEvent events[4]{};
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd, NoteLowat, 4)) == 0);
    Require(send_nid_postfix(pair[1], "ab", 2, 0) == 2);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(pair[1], "cd", 2, 0) == 2);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == reader && events[0].filter == EvfiltRead && events[0].data == 4);
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd, NoteLowat, 8)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 4);
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd, NoteLowat, 8)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvAdd | EvOneshot, NoteLowat, 1)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].filter == EvfiltWrite);
    const auto writer = static_cast<std::uintptr_t>(pair[1]);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 2)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == writer && events[0].filter == EvfiltWrite && events[0].data >= 2);
    const auto freeSpace = events[0].data;
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, freeSpace)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == writer && events[0].data == freeSpace);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, freeSpace + 1)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == reader && events[0].data == 4);
    Require(Apply(kq, Change(reader, EvfiltRead, EvAdd, NoteLowat, 8)) == 0);
    Require(Poll(kq, events, 4) == 0);
    int idle[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, idle) == 0);
    const auto idleReader = static_cast<std::uintptr_t>(idle[0]);
    Require(Apply(kq, Change(idleReader, EvfiltRead, EvAdd, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == idleReader && events[0].data == 0 && (events[0].flags & EvEof) == 0);
    Require(send_nid_postfix(idle[1], "abc", 3, 0) == 3);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == idleReader && events[0].data == 3);
    char drained[3];
    Require(recv_nid_postfix(idle[0], drained, sizeof(drained), 0) == 3);
    Require(Apply(kq, Change(idleReader, EvfiltRead, EvAdd, NoteLowat, -1)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == idleReader && events[0].data == 0);
    Require(Apply(kq, Change(idleReader, EvfiltRead, EvAdd, NoteLowat, 1)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(idle[0]) == 0 && close_nid_postfix(idle[1]) == 0);
    int datagrams[2];
    Require(socketpair_nid_postfix(Unix, 2, 0, datagrams) == 0);
    const auto datagram = static_cast<std::uintptr_t>(datagrams[0]);
    Require(Throws([kq, datagram] { Apply(kq, Change(datagram, EvfiltRead, EvAdd, NoteLowat, 2)); }));
    Require(Apply(kq, Change(datagram, EvfiltRead, EvAdd, NoteLowat, 1)) == 0);
    Require(send_nid_postfix(datagrams[1], "f", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == datagram && events[0].data == 1);
    Require(close_nid_postfix(datagrams[0]) == 0 && close_nid_postfix(datagrams[1]) == 0);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == reader && (events[0].flags & EvEof) != 0);
    Require(close_nid_postfix(pair[0]) == 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd, NoteLowat, 64)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "e", 1) == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 1);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static int FillUntilRefused(int descriptor, const std::string& chunk, int error) {
    int filled = 0;
    for (int refused = 0; refused < FillRefusals;) {
        if (send_nid_postfix(descriptor, chunk.data(), chunk.size(), 0) > 0) {
            ++filled;
            refused = 0;
            continue;
        }
        Require(*__error_nid_postfix() == error);
        ++refused;
        std::this_thread::sleep_for(std::chrono::milliseconds(FillPauseMilliseconds));
    }
    return filled;
}

static void SocketWriteLowWaterBelowOne() {
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto writer = static_cast<std::uintptr_t>(pair[1]);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == writer && events[0].filter == EvfiltWrite && events[0].data > 0);
    Require(fcntl_nid_postfix(pair[1], SetStatusFlags, NonBlocking) == 0);
    const std::string chunk(4096, 'x');
    Require(FillUntilRefused(pair[1], chunk, GuestEagain) > 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == writer && events[0].data == 0 && (events[0].flags & EvEof) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, -5)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == writer && events[0].data == 0 && (events[0].flags & EvEof) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 1)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvDelete)) == 0);
#if defined(__linux__) || defined(_WIN32)
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd | EvClear, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == writer && events[0].data == 0 && (events[0].flags & EvClear) != 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvDelete)) == 0);
#endif
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
#ifdef __linux__
    int datagrams[2];
    Require(socketpair_nid_postfix(Unix, 2, 0, datagrams) == 0);
    const auto sender = static_cast<std::uintptr_t>(datagrams[1]);
    const std::string record(1024, 'x');
    Require(FillUntilRefused(datagrams[1], record, GuestEnobufs) > 0);
    Require(Apply(kq, Change(sender, EvfiltWrite, EvAdd, NoteLowat, 1)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(sender, EvfiltWrite, EvAdd, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == sender && events[0].data == 0 && (events[0].flags & EvEof) == 0);
    Require(close_nid_postfix(datagrams[0]) == 0 && close_nid_postfix(datagrams[1]) == 0);
#endif
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    Require(listener >= 0);
    unsigned char address[16]{16, Inet, 0, 0, 127, 0, 0, 1};
    std::uint32_t addressSize = sizeof(address);
    Require(bind_nid_postfix(listener, address, sizeof(address)) == 0 && listen_nid_postfix(listener, 4) == 0);
    Require(getsockname_nid_postfix(listener, address, &addressSize) == 0);
    const int tcp = socket_nid_postfix(Inet, Stream, 0);
    Require(tcp >= 0);
    const auto client = static_cast<std::uintptr_t>(tcp);
    Require(Apply(kq, Change(client, EvfiltWrite, EvAdd, NoteLowat, 0)) == 0);
#ifdef __linux__
    Require(Poll(kq, events, 4) == 1 && events[0].ident == client && (events[0].flags & EvEof) != 0);
#else
    Require(Poll(kq, events, 4) == 0);
#endif
    Require(connect_nid_postfix(tcp, address, sizeof(address)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == client && events[0].filter == EvfiltWrite && events[0].data >= 0 && (events[0].flags & EvEof) == 0);
    const auto listening = static_cast<std::uintptr_t>(listener);
    Require(Apply(kq, Change(listening, EvfiltWrite, EvAdd, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == client);
    Require(close_nid_postfix(tcp) == 0 && close_nid_postfix(listener) == 0);
    const int udp = socket_nid_postfix(Inet, 2, 0);
    Require(udp >= 0);
    const auto datagram = static_cast<std::uintptr_t>(udp);
    Require(Apply(kq, Change(datagram, EvfiltWrite, EvAdd, NoteLowat, -5)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == datagram && events[0].filter == EvfiltWrite && events[0].data >= 0);
    Require(close_nid_postfix(udp) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void SocketWriteEofFollowsSendSide() {
    unsigned char address[16]{16, Inet, 0, 0, 127, 0, 0, 1};
    std::uint32_t addressSize = sizeof(address);
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    Require(bind_nid_postfix(listener, address, sizeof(address)) == 0 && listen_nid_postfix(listener, 4) == 0);
    Require(getsockname_nid_postfix(listener, address, &addressSize) == 0);
    for (const bool peerCloses : {false, true}) {
        const int client = socket_nid_postfix(Inet, Stream, 0);
        Require(connect_nid_postfix(client, address, sizeof(address)) == 0);
        const int accepted = accept_nid_postfix(listener, nullptr, nullptr);
        const int kq = kqueue_nid_postfix();
        Require(accepted >= 0 && kq >= 0);
        const auto reader = static_cast<std::uintptr_t>(accepted);
        KernelEvent events[4]{};
        Require((peerCloses ? close_nid_postfix(client) : shutdown_nid_postfix(client, 1)) == 0);
        Require(Apply(kq, Change(reader, EvfiltRead, EvAdd)) == 0);
        Require(Wait(kq, events, 4) == 1 && events[0].data == 0 && (events[0].flags & EvEof) != 0);
        Require(Apply(kq, Change(reader, EvfiltRead, EvDelete)) == 0);
        Require(Apply(kq, Change(reader, EvfiltWrite, EvAdd)) == 0);
        Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltWrite && (events[0].flags & EvEof) == 0);
        Require(shutdown_nid_postfix(accepted, 1) == 0);
        Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltWrite && (events[0].flags & EvEof) != 0);
        if (!peerCloses) Require(close_nid_postfix(client) == 0);
        Require(close_nid_postfix(accepted) == 0 && close_nid_postfix(kq) == 0);
    }
    Require(close_nid_postfix(listener) == 0);
    for (const int type : {1, 2}) {
        int pair[2];
        const int kq = kqueue_nid_postfix();
        Require(kq >= 0 && socketpair_nid_postfix(Unix, type, 0, pair) == 0);
        KernelEvent events[4]{};
        Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltWrite, EvAdd)) == 0);
        Require(Poll(kq, events, 4) == 1 && (events[0].flags & EvEof) == 0);
        Require(shutdown_nid_postfix(pair[0], 1) == 0);
        Require(Poll(kq, events, 4) == 1 && (events[0].flags & EvEof) != 0);
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
    }
}

static void SocketShutReadReportsEof() {
    for (const bool queued : {true, false}) {
        const int kq = kqueue_nid_postfix();
        int pair[2];
        Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
        KernelEvent events[4]{};
        Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvAdd)) == 0);
        if (queued) {
            Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
            Require(Wait(kq, events, 4) == 1 && events[0].data == 3 && (events[0].flags & EvEof) == 0);
        } else {
            Require(Poll(kq, events, 4) == 0);
        }
        Require(shutdown_nid_postfix(pair[0], 0) == 0);
        Require(Poll(kq, events, 4) == 1 && events[0].data == 0 && (events[0].flags & EvEof) != 0);
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
    }
    for (const bool duplicated : {false, true}) {
        const int kq = kqueue_nid_postfix();
        int pair[2];
        Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
        const int watched = duplicated ? dup_nid_postfix(pair[0]) : pair[0];
        Require(watched >= 0);
        KernelEvent events[4]{};
        Require(Apply(kq, Change(static_cast<std::uintptr_t>(watched), EvfiltRead, EvAdd)) == 0);
        const KernelTimespec limit{5, 0};
        const auto start = std::chrono::steady_clock::now();
        std::thread shutter([&pair] {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            Require(shutdown_nid_postfix(pair[0], 0) == 0);
        });
        Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &limit) == 1);
        const auto waited = std::chrono::steady_clock::now() - start;
        shutter.join();
        Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
        Require(events[0].ident == static_cast<std::uintptr_t>(watched) && events[0].data == 0 && (events[0].flags & EvEof) != 0);
        if (duplicated) Require(close_nid_postfix(watched) == 0);
        Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
    }
}

static void EdgeTriggeredSocketRead() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto ident = static_cast<std::uintptr_t>(pair[0]);
    int marker = 0;
    KernelEvent events[4]{};
    char buffer[8]{};

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvClear, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(pair[1], "abc", 3, 0) == 3);
    Require(Poll(kq, events, 4) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltRead && events[0].data == 3 && events[0].udata == &marker);
    Require((events[0].flags & EvClear) != 0 && (events[0].flags & EvEof) == 0);
    Require(Poll(kq, events, 4) == 0);

    const KernelTimespec quiet{0, 150000000};
    const auto idleStart = std::chrono::steady_clock::now();
    const double idleCpu = ProcessCpuSeconds();
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &quiet) == 0);
    Require(ProcessCpuSeconds() - idleCpu < 0.05);
    Require(std::chrono::steady_clock::now() - idleStart >= std::chrono::milliseconds(140));

    Require(send_nid_postfix(pair[1], "d", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 4);
    Require(Poll(kq, events, 4) == 0);

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvClear, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 4);
    Require(Poll(kq, events, 4) == 0);

    Require(recv_nid_postfix(pair[0], buffer, 2, 0) == 2);
    Require(Poll(kq, events, 4) == 0);
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 2);
    Require(send_nid_postfix(pair[1], "e", 1, 0) == 1);
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 1);
    Require(Poll(kq, events, 4) == 0);

    const KernelTimespec limit{5, 0};
    const auto start = std::chrono::steady_clock::now();
    std::thread sender([&pair] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(send_nid_postfix(pair[1], "fg", 2, 0) == 2);
    });
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &limit) == 1);
    const auto waited = std::chrono::steady_clock::now() - start;
    sender.join();
    Require(waited >= std::chrono::milliseconds(40) && waited < std::chrono::seconds(4));
    Require(events[0].ident == ident && events[0].data == 2);

    Require(close_nid_postfix(pair[1]) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 2 && (events[0].flags & EvEof) != 0);
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(pair[0]) == 0);

    int marked[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, marked) == 0);
    const auto markedReader = static_cast<std::uintptr_t>(marked[0]);
    Require(Apply(kq, Change(markedReader, EvfiltRead, EvAdd | EvClear, NoteLowat, 4)) == 0);
    Require(send_nid_postfix(marked[1], "ab", 2, 0) == 2);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(marked[1], "cd", 2, 0) == 2);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == markedReader && events[0].data == 4);
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(marked[0]) == 0 && close_nid_postfix(marked[1]) == 0);
    int always[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, always) == 0);
    const auto alwaysReader = static_cast<std::uintptr_t>(always[0]);
    Require(Apply(kq, Change(alwaysReader, EvfiltRead, EvAdd | EvClear, NoteLowat, 0)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == alwaysReader && events[0].data == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(always[1], "ab", 2, 0) == 2);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == alwaysReader && events[0].data == 2);
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(always[0]) == 0 && close_nid_postfix(always[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

#if defined(__linux__) || defined(__APPLE__)
static void EdgeTriggeredSocketWrite() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto ident = static_cast<std::uintptr_t>(pair[1]);
    KernelEvent events[4]{};
    Require(Apply(kq, Change(ident, EvfiltWrite, EvAdd | EvClear)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].filter == EvfiltWrite && events[0].data > 0);
    Require(Poll(kq, events, 4) == 0);
    const std::string payload(1000, 'w');
    Require(send_nid_postfix(pair[1], payload.data(), payload.size(), 0) == static_cast<std::int64_t>(payload.size()));
    Require(Poll(kq, events, 4) == 0);
    std::string drained(payload.size(), '\0');
    Require(recv_nid_postfix(pair[0], drained.data(), drained.size(), 0) == static_cast<std::int64_t>(drained.size()));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].filter == EvfiltWrite && events[0].data > 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltWrite, EvAdd | EvClear)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltWrite);
    Require(close_nid_postfix(pair[0]) == 0);
    Require(Poll(kq, events, 4) == 1 && (events[0].flags & EvEof) != 0);
    Require(close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}
#endif

#ifdef __linux__
static void SocketWriteLowWaterWhileFilling() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto writer = static_cast<std::uintptr_t>(pair[1]);
    KernelEvent events[4]{};
    Require(fcntl_nid_postfix(pair[1], SetStatusFlags, NonBlocking) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 2)) == 0);
    Require(Poll(kq, events, 4) == 1);
    const auto empty = events[0].data;
    const std::string chunk(4096, 'x');
    std::int64_t queued = 0;
    Require(send_nid_postfix(pair[1], chunk.data(), chunk.size(), 0) == static_cast<std::int64_t>(chunk.size()));
    queued += static_cast<std::int64_t>(chunk.size());
    Require(Poll(kq, events, 4) == 1 && events[0].data > 0 && events[0].data < empty);
    const auto partial = events[0].data;
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, partial)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == partial);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, partial + 1)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, empty)) == 0);
    Require(Poll(kq, events, 4) == 0);
    for (;;) {
        const std::int64_t written = send_nid_postfix(pair[1], chunk.data(), chunk.size(), 0);
        if (written < 0) {
            Require(*__error_nid_postfix() == GuestEagain);
            break;
        }
        queued += written;
    }
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 2)) == 0);
    Require(Poll(kq, events, 4) == 0);
    std::string drained(chunk.size(), '\0');
    while (queued > 0) {
        const std::int64_t received = recv_nid_postfix(pair[0], drained.data(), drained.size(), 0);
        Require(received > 0);
        queued -= received;
    }
    Require(Poll(kq, events, 4) == 1 && events[0].data == empty);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}
#endif

static void EdgeTriggeredTcpWriteLowWater() {
    const int kq = kqueue_nid_postfix();
    const int tcp = socket_nid_postfix(Inet, Stream, 0);
    Require(tcp >= 0);
    const auto writer = static_cast<std::uintptr_t>(tcp);
    RequireFailure(Apply(kq, Change(writer, EvfiltWrite, EvDelete)), GuestEnoent);
#if defined(__linux__) || defined(__APPLE__)
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd | EvClear, NoteLowat, 1)) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvDelete)) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 2)) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvAdd, NoteLowat, 3)) == 0);
    Require(Apply(kq, Change(writer, EvfiltWrite, EvDelete)) == 0);
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto local = static_cast<std::uintptr_t>(pair[1]);
    Require(Apply(kq, Change(local, EvfiltWrite, EvAdd | EvClear, NoteLowat, 2)) == 0);
    Require(Apply(kq, Change(local, EvfiltWrite, EvDelete)) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
#endif
    Require(close_nid_postfix(tcp) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void EdgeTriggeredPipeRead() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    const auto ident = static_cast<std::uintptr_t>(pipe[0]);
    KernelEvent events[4]{};
    char buffer[8]{};
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvClear)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "ab", 2) == 2);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].data == 2 && (events[0].flags & EvEof) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(write_nid_postfix(pipe[1], "c", 1) == 1);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 0);
    Require(read_nid_postfix(pipe[0], buffer, sizeof(buffer)) == 3);
    Require(close_nid_postfix(pipe[1]) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 0 && (events[0].flags & EvEof) != 0);
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(pipe[0]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

#if defined(__linux__) || defined(__APPLE__)
static void EdgeTriggeredDispatch() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const auto ident = static_cast<std::uintptr_t>(pair[0]);
    KernelEvent events[4]{};
    char buffer[8]{};
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvClear | EvDispatch)) == 0);
    Require(send_nid_postfix(pair[1], "ab", 2, 0) == 2);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 2);
    Require(send_nid_postfix(pair[1], "c", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 0);
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 3);
    Require(Apply(kq, Change(ident, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDisable)) == 0);
    Require(send_nid_postfix(pair[1], "d", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 1);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}
#endif

static void DisableAndDispatch() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    int marker = 0;
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(pair[0]);

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvDisable)) == 0);
    Require(send_nid_postfix(pair[1], "a", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].data == 1);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvDisable)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    char buffer[4]{};
    Require(recv_nid_postfix(pair[0], buffer, 1, 0) == 1);

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvDispatch, 0, 0, &marker)) == 0);
    Require(send_nid_postfix(pair[1], "bc", 2, 0) == 2);
    Require(Wait(kq, events, 4) == 1 && events[0].udata == &marker && events[0].data == 2);
    Require(Poll(kq, events, 4) == 0);
    Require(send_nid_postfix(pair[1], "d", 1, 0) == 1);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvEnable)) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);

    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvForceoneshot)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Apply(kq, Change(ident, EvfiltRead, EvAdd | EvForceoneshot)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].data == 3);
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(ident, EvfiltRead, EvDelete)), GuestEnoent);
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 3);

    Require(Apply(kq, Change(9, EvfiltUser, EvAdd | EvDisable)) == 0);
    Require(Apply(kq, Change(9, EvfiltUser, 0, NoteTrigger)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(9, EvfiltUser, EvAdd | EvEnable)) == 0);
    Require(Poll(kq, events, 4) == 1 && events[0].filter == EvfiltUser);
    Require(Apply(kq, Change(9, EvfiltUser, EvDelete)) == 0);

    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void RequireNext(int kq, std::uintptr_t ident) {
    KernelEvent event{};
    Require(Poll(kq, &event, 1) == 1 && event.ident == ident);
}

static void ReportedKnotesMoveToTail() {
    const int kq = kqueue_nid_postfix();
    int first[2];
    int second[2];
    int pair[2];
    Require(pipe_nid_postfix(first) == 0 && pipe_nid_postfix(second) == 0);
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    const std::uintptr_t level[3] = {static_cast<std::uintptr_t>(first[0]), static_cast<std::uintptr_t>(second[0]), static_cast<std::uintptr_t>(pair[0])};
    for (const auto ident : level) {
        Require(Apply(kq, Change(ident, EvfiltRead, EvAdd)) == 0);
    }
    Require(write_nid_postfix(first[1], "a", 1) == 1 && write_nid_postfix(second[1], "b", 1) == 1);
    Require(send_nid_postfix(pair[1], "c", 1, 0) == 1);
    for (int round = 0; round < 2; ++round) {
        for (const auto ident : level) {
            RequireNext(kq, ident);
        }
    }
    for (const auto ident : level) {
        Require(Apply(kq, Change(ident, EvfiltRead, EvDelete)) == 0);
    }

    KernelEvent event{};
    for (const std::uintptr_t ident : {11, 12}) {
        Require(Apply(kq, Change(ident, EvfiltUser, EvAdd | EvClear)) == 0);
        Require(Apply(kq, Change(ident, EvfiltUser, 0, NoteTrigger)) == 0);
    }
    RequireNext(kq, 11);
    Require(Apply(kq, Change(11, EvfiltUser, 0, NoteTrigger)) == 0);
    RequireNext(kq, 12);
    RequireNext(kq, 11);
    Require(Poll(kq, &event, 1) == 0);

    for (const std::uintptr_t ident : {21, 22}) {
        Require(Apply(kq, Change(ident, EvfiltUser, EvAdd | EvDispatch)) == 0);
        Require(Apply(kq, Change(ident, EvfiltUser, 0, NoteTrigger)) == 0);
    }
    RequireNext(kq, 21);
    Require(Apply(kq, Change(21, EvfiltUser, EvEnable, NoteTrigger)) == 0);
    RequireNext(kq, 22);
    RequireNext(kq, 21);
    Require(Poll(kq, &event, 1) == 0);

    for (const int descriptor : {first[0], first[1], second[0], second[1], pair[0], pair[1], kq}) {
        Require(close_nid_postfix(descriptor) == 0);
    }
}

static void Errors() {
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const KernelEvent changes[3] = {
        Change(FirstSocket + 4000, EvfiltRead, EvAdd),
        Change(8, EvfiltUser, EvDelete),
        Change(9, EvfiltUser, EvAdd | EvEnable | EvDisable),
    };
    Require(kevent_nid_postfix(kq, changes, 3, events, 4, nullptr) == 3);
    Require(events[0].flags == EvError && events[0].data == GuestEbadf && events[0].ident == FirstSocket + 4000);
    Require(events[1].flags == EvError && events[1].data == GuestEnoent);
    Require(events[2].flags == EvError && events[2].data == GuestEinval);
    RequireFailure(kevent_nid_postfix(kq, changes, 3, events, 1, nullptr), GuestEnoent);
    Require(events[0].flags == EvError && events[0].data == GuestEbadf);
    RequireFailure(kevent_nid_postfix(kq, changes, 3, nullptr, 0, nullptr), GuestEbadf);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(kq), EvfiltRead, EvAdd)), GuestEinval);
    RequireFailure(Apply(kq, Change(1, 1, EvAdd)), GuestEinval);
    Require(Throws([kq] { Apply(kq, Change(1, EvfiltProc, EvAdd)); }));
    Require(Apply(kq, Change(1, EvfiltUser, EvAdd | EvDisable)) == 0);
    Require(Apply(kq, Change(1, EvfiltUser, EvDelete)) == 0);
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, events, -1, nullptr), GuestEinval);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    Require(Throws([kq, &pipe] { Apply(kq, Change(static_cast<std::uintptr_t>(pipe[1]), EvfiltRead, EvAdd)); }));
    Require(Throws([kq, &pipe] { Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltWrite, EvAdd)); }));
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
    const KernelEvent skipped = Change(1, 0, EvAdd);
    const KernelTimespec zero{0, 0};
    Require(kevent_nid_postfix(kq, &skipped, 1, events, 4, &zero) == 0);
    const KernelTimespec invalid{0, 1000000000};
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, events, 4, &invalid), GuestEinval);
    const KernelTimespec negative{-1, 0};
    RequireFailure(kevent_nid_postfix(kq, nullptr, 0, events, 4, &negative), GuestEinval);
    Require(close_nid_postfix(kq) == 0);
}

static std::string TemporaryName(const char* stem) {
    return std::string("anyps5-kqueue-") + stem + "-" + std::to_string(getpid_nid_postfix()) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}

static void RandomDeviceReadWrite() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    for (const char* path : {"/dev/random", "/dev/urandom", "/dev/null"}) {
        const int random = open_nid_postfix(path, 0, 0);
        Require(random >= 0);
        const auto ident = static_cast<std::uintptr_t>(random);
        for (const std::int16_t filter : {EvfiltRead, EvfiltWrite}) {
            RequireFailure(Apply(kq, Change(ident, filter, EvAdd)), GuestEnodev);
            const KernelEvent attach = Change(ident, filter, EvAdd, 7, 9);
            KernelEvent failed[1]{};
            Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
            Require(failed[0].ident == ident && failed[0].filter == filter && failed[0].flags == EvError);
            Require(failed[0].data == GuestEnodev && failed[0].fflags == 0);
            RequireFailure(Apply(kq, Change(ident, filter, EvDelete)), GuestEnoent);
        }
        RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteWrite)), GuestEnodev);
        RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteRevoke)), GuestEnodev);
        RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvDelete)), GuestEnoent);
        RequireFailure(Apply(kq, Change(ident, EvfiltProcdesc, EvAdd)), GuestEnodev);
        {
            const KernelEvent procdesc = Change(ident, EvfiltProcdesc, EvAdd, 7, 9);
            KernelEvent failed[1]{};
            Require(kevent_nid_postfix(kq, &procdesc, 1, failed, 1, nullptr) == 1);
            Require(failed[0].ident == ident && failed[0].filter == EvfiltProcdesc && failed[0].flags == EvError);
            Require(failed[0].data == GuestEnodev && failed[0].fflags == 0);
        }
        RequireFailure(Apply(kq, Change(ident, EvfiltProcdesc, EvDelete)), GuestEnoent);
        KernelEqueue eq = 0;
        Require(sceKernelCreateEqueue(&eq, "random device") == SceOk);
        Require(sceKernelAddReadEvent(eq, random, 1, nullptr) == SceEnodev);
        Require(sceKernelAddWriteEvent(eq, random, 1, nullptr) == SceEnodev);
        Require(sceKernelAddReadEvent(0, random, 1, nullptr) == SceEbadf);
        Require(sceKernelAddFileEvent(eq, random, static_cast<int>(NoteWrite), nullptr) == SceEnodev);
        Require(sceKernelAddFileEvent(eq, random, static_cast<int>(NoteRevoke), nullptr) == SceEnodev);
        Require(sceKernelAddFileEvent(0, random, static_cast<int>(NoteWrite), nullptr) == SceEbadf);
        Require(sceKernelDeleteFileEvent(eq, random) == SceEnoent);
        Require(sceKernelDeleteEqueue(eq) == SceOk);
        Require(close_nid_postfix(random) == 0);
    }
    const int random = open_nid_postfix("/dev/urandom", 0, 0);
    Require(random > 0 && dup2_nid_postfix(random, 0) == 0);
    RequireFailure(Apply(kq, Change(0, EvfiltRead, EvAdd)), GuestEnodev);
    RequireFailure(Apply(kq, Change(0, EvfiltProcdesc, EvAdd)), GuestEnodev);
    const KernelEvent attach = Change(0, EvfiltRead, EvAdd, 7, 9);
    KernelEvent failed[1]{};
    Require(kevent_nid_postfix(kq, &attach, 1, failed, 1, nullptr) == 1);
    Require(failed[0].ident == 0 && failed[0].flags == EvError && failed[0].data == GuestEnodev && failed[0].fflags == 0);
#ifdef _WIN32
    const int null = _open("NUL", _O_RDONLY);
#else
    const int null = ::open("/dev/null", O_RDONLY);
#endif
    Require(null > 0 && dup2_nid_postfix(null, 0) == 0 && close_nid_postfix(null) == 0);
    Require(close_nid_postfix(random) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void ErrorEventsAndChangeBatches() {
    constexpr int fault = 14;
    const int kq = kqueue_nid_postfix();
    void* page = nullptr;
    Require(sceKernelMapFlexibleMemory(&page, 0x8000, 3, 0) == 0 && page != nullptr);
    auto* base = static_cast<std::uint8_t*>(page);
    auto* boundary = reinterpret_cast<KernelEvent*>(base + 0x4000);
    const KernelEvent missing = Change(201, EvfiltUser, 0, NoteTrigger);
    const KernelEvent mixed[3] = {missing, Change(210, EvfiltUser, EvAdd), Change(202, EvfiltUser, EvDelete)};
    Require(sceKernelMprotect(base + 0x4000, 0x4000, 1) == 0);
    Require(kevent_nid_postfix(kq, mixed, 3, boundary - 1, 2, nullptr) == 2);
    Require(boundary[-1].ident == 201 && boundary[-1].flags == EvError && boundary[-1].data == GuestEnoent);
    Require(boundary[0].ident == 0 && boundary[0].filter == 0);
    Require(Apply(kq, Change(210, EvfiltUser, EvDelete)) == 0);
    RequireFailure(kevent_nid_postfix(kq, mixed, 3, boundary, 1, nullptr), GuestEnoent);
    Require(Apply(kq, Change(210, EvfiltUser, EvDelete)) == 0);
    const KernelEvent receipt = Change(211, EvfiltUser, EvAdd | EvReceipt);
    Require(kevent_nid_postfix(kq, &receipt, 1, boundary, 1, nullptr) == 1);
    Require(Apply(kq, Change(211, EvfiltUser, EvDelete)) == 0);
    Require(sceKernelMprotect(base + 0x4000, 0x4000, 0) == 0);
    auto* full = boundary - 8;
    for (int i = 0; i < 8; ++i) full[i] = Change(300 + static_cast<std::uintptr_t>(i), EvfiltUser, EvAdd);
    RequireFailure(kevent_nid_postfix(kq, full, 9, nullptr, 0, nullptr), fault);
    for (std::uintptr_t ident = 300; ident < 308; ++ident) Require(Apply(kq, Change(ident, EvfiltUser, EvDelete)) == 0);
    auto* split = boundary - 2;
    split[0] = Change(400, EvfiltUser, EvAdd);
    split[1] = Change(401, EvfiltUser, EvAdd);
    RequireFailure(kevent_nid_postfix(kq, split, 3, nullptr, 0, nullptr), fault);
    RequireFailure(Apply(kq, Change(400, EvfiltUser, EvDelete)), GuestEnoent);
    RequireFailure(Apply(kq, Change(401, EvfiltUser, EvDelete)), GuestEnoent);
    Require(sceKernelMprotect(base + 0x4000, 0x4000, 3) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void ProcdescOnFiles() {
    const int kq = kqueue_nid_postfix();
    const int other = kqueue_nid_postfix();
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(other), EvfiltProcdesc, EvAdd)), GuestEinval);
    const auto path = TemporaryName("procdesc-file");
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(file), EvfiltProcdesc, EvAdd)), GuestEinval);
    Require(close_nid_postfix(file) == 0);
    Require(std::filesystem::remove(path));
    const auto folder = TemporaryName("procdesc-directory");
    Require(std::filesystem::create_directory(folder));
    const int directory = open_nid_postfix(folder.c_str(), Directory, 0);
    Require(directory >= 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(directory), EvfiltProcdesc, EvAdd)), GuestEinval);
    Require(close_nid_postfix(directory) == 0);
    Require(std::filesystem::remove(folder));
    Require(close_nid_postfix(other) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void FileWatch() {
    const auto path = TemporaryName("file");
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
    Require(Apply(kq, Change(ident, EvfiltVnode, 0x25, NoteDelete | NoteWrite | NoteExtend | NoteLink | NoteRename, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(write_nid_postfix(file, "abc", 3) == 3);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltVnode && events[0].flags == EvClear && events[0].udata == &marker);
    Require(events[0].fflags == (NoteWrite | NoteExtend) && events[0].data == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(ftruncate_nid_postfix(file, 0) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 0);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteAttrib)) == 0);
    Require(write_nid_postfix(file, "abc", 3) == 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(ftruncate_nid_postfix(file, 0) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].fflags == NoteAttrib && events[0].udata == nullptr);
    Require(Throws([kq, ident] { Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteRevoke)); }));
    Require(Apply(kq, Change(ident, EvfiltVnode, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvDelete)), GuestEnoent);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "file") == SceOk);
    Require(sceKernelAddFileEvent(eq, file, static_cast<int>(NoteWrite), &marker) == SceOk);
    Require(write_nid_postfix(file, "defg", 4) == 4);
    int count = 0;
    const KernelUseconds second = 1000000;
    Require(sceKernelWaitEqueue(eq, events, 4, &count, &second) == SceOk && count == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltVnode && events[0].fflags == (NoteWrite | NoteExtend) && events[0].udata == &marker);
    Require(sceKernelDeleteFileEvent(eq, file) == SceOk);
    Require(sceKernelDeleteFileEvent(eq, file) == SceEnoent);
    Require(sceKernelAddFileEvent(eq, FirstSocket + 4000, static_cast<int>(NoteWrite), nullptr) == SceEbadf);
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(sceKernelAddFileEvent(eq, pair[0], static_cast<int>(NoteWrite), nullptr) == SceEinval);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltVnode, EvAdd, NoteWrite)), GuestEinval);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(kq), EvfiltVnode, EvAdd, NoteWrite)), GuestEinval);
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    RequireFailure(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltVnode, EvAdd, NoteWrite)), GuestEinval);
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);

    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteWrite)) == 0);
    Require(sceKernelAddFileEvent(eq, file, static_cast<int>(NoteWrite), nullptr) == SceOk);
    Require(close_nid_postfix(file) == 0);
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvDelete)), GuestEbadf);
    Require(sceKernelDeleteFileEvent(eq, file) == SceEbadf);
    Require(sceKernelDeleteEqueue(eq) == SceOk);
    Require(close_nid_postfix(kq) == 0);
    Require(std::filesystem::remove(path));
}

static void VnodeNotesWhileDisabledAreReportedAfterEnable() {
    for (const std::uint16_t mode : {EvDispatch, EvDisable, EvAdd}) {
        const auto path = TemporaryName("disabled");
        const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
        Require(file >= 0);
        const int kq = kqueue_nid_postfix();
        KernelEvent events[4]{};
        const auto ident = static_cast<std::uintptr_t>(file);
        if (mode == EvDispatch) {
            Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear | EvDispatch, NoteWrite)) == 0);
            Require(write_nid_postfix(file, "abc", 3) == 3);
            Require(Wait(kq, events, 4) == 1 && (events[0].fflags & NoteWrite) != 0);
        } else if (mode == EvAdd) {
            Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear | EvDisable, NoteWrite)) == 0);
        } else {
            Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteWrite)) == 0);
            Require(Apply(kq, Change(ident, EvfiltVnode, EvDisable, NoteWrite)) == 0);
        }
        Require(write_nid_postfix(file, "def", 3) == 3);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        Require(Poll(kq, events, 4) == 0);
        Require(Apply(kq, Change(ident, EvfiltVnode, EvEnable, NoteWrite)) == 0);
        Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && (events[0].fflags & NoteWrite) != 0);
        Require(Poll(kq, events, 4) == 0);
        Require(close_nid_postfix(file) == 0);
        Require(close_nid_postfix(kq) == 0);
        Require(std::filesystem::remove(path));
    }
}

#ifndef _WIN32
static void RenameAndDeleteWatchedFile() {
    const auto path = TemporaryName("moved");
    const auto renamed = path + "-renamed";
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteDelete | NoteRename)) == 0);
    Require(sceKernelRename(path.c_str(), renamed.c_str()) == SceOk);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == NoteRename);
    Require(unlink_nid_postfix(renamed.c_str()) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == NoteDelete);
    Require(close_nid_postfix(file) == 0);
    Require(close_nid_postfix(kq) == 0);
}
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
static std::uint32_t NotesThrough(int kq, std::uintptr_t ident, std::uint32_t last) {
    std::uint32_t notes = 0;
    KernelEvent events[4]{};
    while ((notes & last) == 0) {
        Require(Wait(kq, events, 4) == 1 && events[0].ident == ident);
        notes |= events[0].fflags;
    }
    return notes;
}

static void MoveDirectoryEntries() {
    const auto path = TemporaryName("moves");
    const auto outside = path + "-outside";
    Require(mkdir_nid_postfix(path.c_str(), 0755) == 0 && mkdir_nid_postfix(outside.c_str(), 0755) == 0);
    const int child = open_nid_postfix((path + "/first.bin").c_str(), ReadWrite | Create, 0644);
    Require(child >= 0 && close_nid_postfix(child) == 0);
    const int directory = open_nid_postfix(path.c_str(), Directory, 0);
    Require(directory >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(directory);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteWrite | NoteExtend | NoteLink)) == 0);
    for (int i = 0; i < 64; ++i) {
        Require(sceKernelRename((path + "/first.bin").c_str(), (path + "/second.bin").c_str()) == SceOk);
        Require(sceKernelRename((path + "/second.bin").c_str(), (path + "/first.bin").c_str()) == SceOk);
    }
    Require(mkdir_nid_postfix((path + "/sub").c_str(), 0755) == 0);
    Require(NotesThrough(kq, ident, NoteLink) == (NoteWrite | NoteLink));
    Require(sceKernelRename((path + "/first.bin").c_str(), (outside + "/first.bin").c_str()) == SceOk);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == (NoteWrite | NoteExtend));
    Require(sceKernelRename((outside + "/first.bin").c_str(), (path + "/first.bin").c_str()) == SceOk);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == (NoteWrite | NoteExtend));
    Require(sceKernelRename((path + "/sub").c_str(), (outside + "/sub").c_str()) == SceOk);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == (NoteWrite | NoteExtend | NoteLink));
    Require(close_nid_postfix(directory) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(std::filesystem::remove_all(path) == 2 && std::filesystem::remove_all(outside) == 2);
}
#endif

static void DirectoryWatch() {
    const auto path = TemporaryName("directory");
    Require(mkdir_nid_postfix(path.c_str(), 0755) == 0);
    const int directory = open_nid_postfix(path.c_str(), Directory, 0);
    Require(directory >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(directory);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteWrite | NoteLink | NoteDelete | NoteRename)) == 0);
    Require(Poll(kq, events, 4) == 0);
    const int child = open_nid_postfix((path + "/child.bin").c_str(), ReadWrite | Create, 0644);
    Require(child >= 0 && close_nid_postfix(child) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == NoteWrite);
    Require(mkdir_nid_postfix((path + "/sub").c_str(), 0755) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].fflags == (NoteWrite | NoteLink));
    Require(sceKernelRename((path + "/child.bin").c_str(), (path + "/renamed.bin").c_str()) == SceOk);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == NoteWrite);
    Require(unlink_nid_postfix((path + "/renamed.bin").c_str()) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 1 && events[0].fflags == NoteWrite);
    Require(rmdir_nid_postfix((path + "/sub").c_str()) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 1 && events[0].fflags == (NoteWrite | NoteLink));
    Require(close_nid_postfix(directory) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(std::filesystem::remove_all(path) == 1);
}

#ifdef _WIN32
static void LongDirectoryWatch() {
    const auto root = TemporaryName("long");
    std::vector<std::string> levels{root};
    for (int level = 0; level < 5; ++level) levels.push_back(levels.back() + "/" + std::string(60, 'd'));
    for (const auto& level : levels) Require(mkdir_nid_postfix(level.c_str(), 0755) == 0);
    const auto& path = levels.back();
    Require(std::filesystem::absolute(path).native().size() > MAX_PATH);
    const int directory = open_nid_postfix(path.c_str(), Directory, 0);
    Require(directory >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(directory);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteWrite)) == 0);
    Require(Poll(kq, events, 4) == 0);
    const int child = open_nid_postfix((path + "/child.bin").c_str(), ReadWrite | Create, 0644);
    Require(child >= 0 && close_nid_postfix(child) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && (events[0].fflags & NoteWrite) != 0);
    Require(close_nid_postfix(directory) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(unlink_nid_postfix((path + "/child.bin").c_str()) == 0);
    for (auto level = levels.rbegin(); level != levels.rend(); ++level) Require(rmdir_nid_postfix(level->c_str()) == 0);
}
#endif

static void DeleteWatchedFile() {
    const auto path = TemporaryName("deleted");
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteDelete | NoteWrite | NoteRename)) == 0);
    Require(Poll(kq, events, 4) == 0);
    Require(unlink_nid_postfix(path.c_str()) == 0);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident && events[0].fflags == NoteDelete);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(Poll(kq, events, 4) == 0);
    Require(close_nid_postfix(file) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(!std::filesystem::exists(path));
}

#ifdef _WIN32
static std::string Utf8(const std::wstring& text) {
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    Require(size > 0);
    std::string narrow(static_cast<std::size_t>(size), '\0');
    Require(::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, narrow.data(), size, nullptr, nullptr) == size);
    narrow.pop_back();
    return narrow;
}

static PACL DenyListing(const std::wstring& directory, PSECURITY_DESCRIPTOR& owner) {
    HANDLE token = nullptr;
    Require(::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE);
    DWORD size = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> user(size);
    const BOOL queried = ::GetTokenInformation(token, TokenUser, user.data(), size, &size);
    ::CloseHandle(token);
    Require(queried != FALSE);
    PACL original = nullptr;
    Require(::GetNamedSecurityInfoW(directory.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
        nullptr, nullptr, &original, nullptr, &owner) == ERROR_SUCCESS);
    _EXPLICIT_ACCESS_W denied{};
    denied.grfAccessPermissions = FILE_LIST_DIRECTORY;
    denied.grfAccessMode = DENY_ACCESS;
    denied.grfInheritance = NO_INHERITANCE;
    denied.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    denied.Trustee.TrusteeType = TRUSTEE_IS_USER;
    denied.Trustee.ptstrName = static_cast<LPWSTR>(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid);
    PACL blocked = nullptr;
    Require(::SetEntriesInAclW(1, &denied, original, &blocked) == ERROR_SUCCESS);
    const DWORD applied = ::SetNamedSecurityInfoW(const_cast<LPWSTR>(directory.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION, nullptr, nullptr, blocked, nullptr);
    ::LocalFree(blocked);
    Require(applied == ERROR_SUCCESS);
    return original;
}

static void RequireContext(const std::string& message, const std::string& context) {
    if (message.find(context) == std::string::npos) {
        std::fprintf(stderr, "the vnode watch error lacks \"%s\": %s\n", context.c_str(), message.c_str());
        std::abort();
    }
}

static void RequireContextInsensitive(std::string message, std::string context) {
    const auto lower = [](char character) { return static_cast<char>(std::tolower(static_cast<unsigned char>(character))); };
    std::transform(message.begin(), message.end(), message.begin(), lower);
    std::transform(context.begin(), context.end(), context.begin(), lower);
    if (message.find(context) == std::string::npos) {
        std::fprintf(stderr, "the vnode watch error lacks \"%s\"\n", context.c_str());
        std::abort();
    }
}

static void DropPrivilege(HANDLE token, const wchar_t* name) {
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_REMOVED;
    Require(::LookupPrivilegeValueW(nullptr, name, &privileges.Privileges[0].Luid) != FALSE);
    Require(::AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr) != FALSE);
}

static void DropBackupPrivileges() {
    HANDLE token = nullptr;
    Require(::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token) != FALSE);
    DropPrivilege(token, L"SeBackupPrivilege");
    DropPrivilege(token, L"SeRestorePrivilege");
    Require(::CloseHandle(token) != FALSE);
}

static std::wstring ResolvedDirectory(const std::wstring& directory) {
    const HANDLE handle = ::CreateFileW(directory.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(handle != INVALID_HANDLE_VALUE);
    std::wstring resolved(MAX_PATH, L'\0');
    DWORD length = ::GetFinalPathNameByHandleW(handle, resolved.data(), static_cast<DWORD>(resolved.size()), FILE_NAME_NORMALIZED);
    if (length >= resolved.size()) {
        resolved.resize(length);
        length = ::GetFinalPathNameByHandleW(handle, resolved.data(), length, FILE_NAME_NORMALIZED);
    }
    Require(::CloseHandle(handle) != FALSE);
    Require(length != 0 && length < resolved.size());
    resolved.resize(length);
    if (resolved.starts_with(LR"(\\?\UNC\)")) resolved.replace(0, 8, LR"(\\)");
    else if (resolved.starts_with(LR"(\\?\)")) resolved.erase(0, 4);
    return resolved;
}

static void DeniedParentWatch() {
    DropBackupPrivileges();
    const auto path = TemporaryName("denied");
    Require(mkdir_nid_postfix(path.c_str(), 0755) == 0);
    const int file = open_nid_postfix((path + "/watched.bin").c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    PSECURITY_DESCRIPTOR owner = nullptr;
    const auto directory = std::filesystem::absolute(path).wstring();
    const auto resolved = ResolvedDirectory(directory);
    const PACL original = DenyListing(directory, owner);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
    const std::string message = ThrownMessage([kq, ident] {
        Apply(kq, Change(ident, EvfiltVnode, EvAdd, NoteWrite));
    });
    const DWORD restored = ::SetNamedSecurityInfoW(const_cast<LPWSTR>(directory.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION, nullptr, nullptr, original, nullptr);
    Require(restored == ERROR_SUCCESS);
    ::LocalFree(owner);
    RequireContext(message, "parent");
    RequireContext(message, "error=5");
    RequireContextInsensitive(message, Utf8(resolved));
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteWrite)) == 0);
    Require(write_nid_postfix(file, "abc", 3) == 3);
    Require(Wait(kq, events, 4) == 1 && events[0].ident == ident);
    Require((events[0].fflags & NoteWrite) != 0);
    Require(close_nid_postfix(file) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(std::filesystem::remove_all(path) == 2);
}
#endif

#ifdef __linux__
static std::size_t InotifyWatchCount() {
    std::size_t count = 0;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/fd", error)) {
        std::error_code linkError;
        const auto target = std::filesystem::read_symlink(entry.path(), linkError);
        if (!linkError && target.string().find("inotify") != std::string::npos) ++count;
    }
    return count;
}
#endif

static void VnodeOneshotWatchStops() {
    const auto path = TemporaryName("oneshot");
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
#ifdef __linux__
    auto watchesBefore = InotifyWatchCount();
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const auto settled = InotifyWatchCount();
        if (settled == watchesBefore) break;
        watchesBefore = settled;
    }
#endif
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvOneshot, NoteDelete | NoteWrite, 0, &marker)) == 0);
    Require(write_nid_postfix(file, "abc", 3) == 3);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == ident && events[0].filter == EvfiltVnode && (events[0].flags & EvOneshot) != 0 && events[0].udata == &marker);
    Require(write_nid_postfix(file, "def", 3) == 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Require(Poll(kq, events, 4) == 0);
    RequireFailure(Apply(kq, Change(ident, EvfiltVnode, EvDelete)), GuestEnoent);
#ifdef __linux__
    for (int attempt = 0; attempt < 100 && InotifyWatchCount() > watchesBefore; ++attempt) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(InotifyWatchCount() <= watchesBefore);
#endif
    Require(close_nid_postfix(file) == 0);
    Require(close_nid_postfix(kq) == 0);
    Require(std::filesystem::remove(path));
}

static void TimerDisableEnableRearm() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd, NoteUseconds, 50000, &marker)) == 0);
    Require(Apply(kq, Change(1, EvfiltTimer, EvDisable, 0, 0, &marker)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    Require(Apply(kq, Change(1, EvfiltTimer, EvEnable, NoteUseconds, 50000, &marker)) == 0);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == 1 && events[0].filter == EvfiltTimer && events[0].udata == &marker);
    Require(events[0].data >= 200);
    Require(Apply(kq, Change(1, EvfiltTimer, EvEnable, 0, 0, &marker)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].data >= 200);
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd, 0, 50, &marker)) == 0);
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd | EvEnable, 0, 0, &marker)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    Require(Wait(kq, events, 4) == 1 && events[0].data >= 200);
    Require(Apply(kq, Change(1, EvfiltTimer, EvDelete)) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void TimerToggleTakesNewPeriod() {
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    int other = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd, NoteUseconds, 30000, &marker)) == 0);
    Require(Apply(kq, Change(1, EvfiltTimer, EvDisable, NoteUseconds, 250000, &other)) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Require(Apply(kq, Change(1, EvfiltTimer, EvEnable, NoteUseconds, 250000, &other)) == 0);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == 1 && events[0].udata == &other && events[0].data == 1);
    const auto first = std::chrono::steady_clock::now();
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].data == 1);
    Require(std::chrono::steady_clock::now() - first >= std::chrono::milliseconds(150));
    Require(Apply(kq, Change(1, EvfiltTimer, EvDelete)) == 0);
    Require(Apply(kq, Change(2, EvfiltTimer, EvAdd, NoteUseconds, 400000)) == 0);
    Require(Apply(kq, Change(2, EvfiltTimer, EvDisable)) == 0);
    Require(Apply(kq, Change(2, EvfiltTimer, EvAdd | EvEnable, NoteUseconds, 20000, &marker)) == 0);
    const auto readded = std::chrono::steady_clock::now();
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == 2 && events[0].udata == &marker && events[0].data >= 1);
    Require(Wait(kq, events, 4) == 1);
    Require(events[0].ident == 2 && events[0].data >= 1);
    if (!SkipTimingTests()) Require(std::chrono::steady_clock::now() - readded < std::chrono::milliseconds(780));
    Require(Throws([kq] { Apply(kq, Change(2, EvfiltTimer, EvDisable, NoteUseconds, -5)); }));
    Require(Apply(kq, Change(2, EvfiltTimer, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(3, EvfiltTimer, EvEnable, NoteUseconds, 1000)), GuestEnoent);
    Require(close_nid_postfix(kq) == 0);
}

static void PeriodicTimerFiresTwice() {
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    Require(Apply(kq, Change(1, EvfiltTimer, EvAdd, NoteUseconds, 50000)) == 0);
    Require(Wait(kq, events, 4) == 1);
    Require(Wait(kq, events, 4) == 1);
    Require(Apply(kq, Change(1, EvfiltTimer, EvDelete)) == 0);
    Require(close_nid_postfix(kq) == 0);
}

#ifdef _WIN32
static void RecycleBinDeleteWatchedFile() {
    const auto directory = TemporaryName("deleted");
    std::filesystem::create_directories(directory + "\\$Extend\\$Deleted");
    const auto path = directory + "\\watched";
    const int file = open_nid_postfix(path.c_str(), ReadWrite | Create, 0644);
    Require(file >= 0);
    const int kq = kqueue_nid_postfix();
    KernelEvent events[4]{};
    const auto ident = static_cast<std::uintptr_t>(file);
    Require(Apply(kq, Change(ident, EvfiltVnode, EvAdd | EvClear, NoteDelete | NoteRename)) == 0);
    Require(sceKernelRename(path.c_str(), (directory + "\\$Extend\\$Deleted\\moved").c_str()) == SceOk);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Require(Poll(kq, events, 4) == 1 && events[0].ident == ident && (events[0].fflags & NoteDelete) != 0);
    Require(close_nid_postfix(file) == 0);
    Require(close_nid_postfix(kq) == 0);
    std::filesystem::remove_all(directory);
}
#endif

static void Timeout() {
    const int kq = kqueue_nid_postfix();
    KernelEvent event{};
    const KernelTimespec timeout{0, 30000000};
    const auto start = std::chrono::steady_clock::now();
    Require(kevent_nid_postfix(kq, nullptr, 0, &event, 1, &timeout) == 0);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(29));
    Require(kevent_nid_postfix(kq, nullptr, 0, &event, 0, nullptr) == 0);
    Require(close_nid_postfix(kq) == 0);
}

static void ReplaceStandardInputWithNull() {
#ifdef _WIN32
    const int null = _open("NUL", _O_RDONLY);
    Require(null >= 0);
    if (null != 0) {
        Require(_dup2(null, 0) == 0);
        Require(_close(null) == 0);
    }
#else
    const int null = ::open("/dev/null", O_RDONLY);
    Require(null >= 0);
    if (null != 0) {
        Require(::dup2(null, 0) == 0);
        Require(::close(null) == 0);
    }
#endif
}

static bool StandardInputAtEnd() {
    char byte = 0;
#ifdef _WIN32
    return _read(0, &byte, 1) == 0;
#else
    return ::read(0, &byte, 1) == 0;
#endif
}

static void StandardInputReplacement() {
    ReplaceStandardInputWithNull();
    Require(StandardInputAtEnd());
#ifdef _WIN32
    Require(_close(0) == 0);
#else
    Require(::close(0) == 0);
#endif
    ReplaceStandardInputWithNull();
    Require(StandardInputAtEnd());
}

static void StandardInput() {
    ReplaceStandardInputWithNull();
    const int copy = dup_nid_postfix(0);
    if (copy < 0) {
        Require(*__error_nid_postfix() == GuestEbadf);
        return;
    }
    Require(close_nid_postfix(copy) == 0);
    const int kq = kqueue_nid_postfix();
    int marker = 0;
    KernelEvent events[4]{};
    Require(Apply(kq, Change(0, EvfiltRead, EvAdd, 0, 0, &marker)) == 0);
    Require(Poll(kq, events, 4) == 0);
    const KernelTimespec brief{0, 20000000};
    Require(kevent_nid_postfix(kq, nullptr, 0, events, 4, &brief) == 0);
    Require(Apply(kq, Change(0, EvfiltRead, EvAdd, 0, 0, &marker)) == 0);
    Require(Apply(kq, Change(0, EvfiltRead, EvDelete)) == 0);
    RequireFailure(Apply(kq, Change(0, EvfiltRead, EvDelete)), GuestEnoent);
    Require(ThrownMessage([kq] { Apply(kq, Change(0, EvfiltWrite, EvAdd)); }).find("EVFILT_WRITE on a descriptor that is neither a socket") != std::string::npos);
    Require(close_nid_postfix(kq) == 0);
}

static void KqueueDescriptorOperations() {
    const int kq = kqueue_nid_postfix();
    Require(kq >= 0);
    char byte = 0;
    RequireFailure(static_cast<int>(read_nid_postfix(kq, &byte, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(write_nid_postfix(kq, "x", 1)), GuestEopnotsupp);
    Require(read_nid_postfix(kq, &byte, 0) == 0);
    RequireFailure(static_cast<int>(write_nid_postfix(kq, "x", 0)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(read_nid_postfix(kq, nullptr, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(_read_nid_postfix(kq, nullptr, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(write_nid_postfix(kq, nullptr, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(_write_nid_postfix(kq, nullptr, 1)), GuestEopnotsupp);
    Require(read_nid_postfix(kq, nullptr, 0) == 0);
    KernelIovec one{&byte, 1};
    KernelIovec none{&byte, 0};
    RequireFailure(static_cast<int>(readv_nid_postfix(kq, &one, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(writev_nid_postfix(kq, &one, 1)), GuestEopnotsupp);
    Require(readv_nid_postfix(kq, &none, 1) == 0);
    RequireFailure(static_cast<int>(writev_nid_postfix(kq, &none, 1)), GuestEopnotsupp);
    RequireFailure(static_cast<int>(lseek_nid_postfix(kq, 0, 0)), GuestEspipe);
    RequireFailure(fsync_nid_postfix(kq), GuestEinval);
    RequireFailure(fdatasync_nid_postfix(kq), GuestEinval);
    RequireFailure(flock_nid_postfix(kq, 1), GuestEopnotsupp);
    RequireFailure(futimes_nid_postfix(kq, nullptr), GuestEinval);
    const KernelTimeval times[2] = {{1, 0}, {2, 0}};
    Require(sceKernelFutimes(kq, times) == SceEinval);
    Require(close_nid_postfix(kq) == 0);
}

static int missedEdges = 0;

static void ExpectEvents(int kq, int expected, const char* step) {
    KernelEvent events[4]{};
    const int count = expected == 0 ? Poll(kq, events, 4) : Wait(kq, events, 4);
    if (count == expected) return;
    ++missedEdges;
    std::fprintf(stderr, "kqueue edges: %d events instead of %d after %s\n", count, expected, step);
}

static void StreamEdges() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    char buffer[16]{};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(pair[1], "abcde", 5, 0) == 5);
    ExpectEvents(kq, 1, "the first stream message");
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 5);
    Require(send_nid_postfix(pair[1], "fghij", 5, 0) == 5);
    ExpectEvents(kq, 1, "a stream message as long as the one just read");
    ExpectEvents(kq, 0, "no further stream message");
    Require(recv_nid_postfix(pair[0], buffer, 4, 0) == 4);
    ExpectEvents(kq, 0, "reading a part of the stream message");
    Require(send_nid_postfix(pair[1], "kl", 2, 0) == 2);
    ExpectEvents(kq, 1, "a shorter stream message than the part just read");
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), GuestPeek) == 3);
    ExpectEvents(kq, 0, "peeking at the stream");
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
}

static std::array<unsigned char, 16> LoopbackName(int socket) {
    std::array<unsigned char, 16> name{16, Inet, 0, 0, 127, 0, 0, 1};
    std::uint32_t length = static_cast<std::uint32_t>(name.size());
    Require(bind_nid_postfix(socket, name.data(), length) == 0);
    Require(getsockname_nid_postfix(socket, name.data(), &length) == 0);
    return name;
}

static void DatagramEdges() {
    const int kq = kqueue_nid_postfix();
    const int receiver = socket_nid_postfix(Inet, Datagram, 0);
    const int sender = socket_nid_postfix(Inet, Datagram, 0);
    Require(receiver >= 0 && sender >= 0);
    const auto name = LoopbackName(receiver);
    Require(connect_nid_postfix(sender, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
    char buffer[16]{};
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(receiver), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(sender, "abcde", 5, 0) == 5);
    ExpectEvents(kq, 1, "the first datagram");
    Require(send_nid_postfix(sender, "fghij", 5, 0) == 5);
    ExpectEvents(kq, 1, "a second datagram behind an unread one");
    Require(recv_nid_postfix(receiver, buffer, sizeof(buffer), 0) == 5);
    ExpectEvents(kq, 0, "reading one of two datagrams");
    Require(send_nid_postfix(sender, "klmno", 5, 0) == 5);
    ExpectEvents(kq, 1, "a datagram as long as the one just read");
    Require(recv_nid_postfix(receiver, buffer, 2, 0) == 2);
    Require(send_nid_postfix(sender, "p", 1, 0) == 1);
    ExpectEvents(kq, 1, "a datagram shorter than the one just cut off");
    Require(recv_nid_postfix(receiver, buffer, sizeof(buffer), 0) == 5);
    Require(recv_nid_postfix(receiver, buffer, sizeof(buffer), 0) == 1);
    Require(send_nid_postfix(sender, "", 0, 0) == 0);
    ExpectEvents(kq, 1, "an empty datagram");
    Require(recv_nid_postfix(receiver, buffer, sizeof(buffer), 0) == 0);
    Require(send_nid_postfix(sender, "", 0, 0) == 0);
    ExpectEvents(kq, 1, "an empty datagram after another");
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0 && close_nid_postfix(kq) == 0);
}

static void ConnectionEdges() {
    const int kq = kqueue_nid_postfix();
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    Require(listener >= 0);
    const auto name = LoopbackName(listener);
    Require(listen_nid_postfix(listener, 4) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(listener), EvfiltRead, EvAdd | EvClear)) == 0);
    for (const char* step : {"the first connection", "a connection after accepting the first"}) {
        const int client = socket_nid_postfix(Inet, Stream, 0);
        Require(client >= 0 && connect_nid_postfix(client, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
        ExpectEvents(kq, 1, step);
        const int accepted = accept_nid_postfix(listener, nullptr, nullptr);
        Require(accepted >= 0 && close_nid_postfix(accepted) == 0 && close_nid_postfix(client) == 0);
    }
    const int first = socket_nid_postfix(Inet, Stream, 0);
    Require(first >= 0 && connect_nid_postfix(first, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
    ExpectEvents(kq, 1, "a connection left waiting");
    const int accepted = accept_nid_postfix(listener, nullptr, nullptr);
    const int second = socket_nid_postfix(Inet, Stream, 0);
    Require(accepted >= 0 && second >= 0 && connect_nid_postfix(second, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
    ExpectEvents(kq, 1, "a connection made before the listener was seen empty");
    Require(close_nid_postfix(first) == 0 && close_nid_postfix(second) == 0 && close_nid_postfix(accepted) == 0);
    Require(close_nid_postfix(listener) == 0 && close_nid_postfix(kq) == 0);
}

static void PipeEdges() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    int other[2];
    char buffer[8]{};
    Require(pipe_nid_postfix(pipe) == 0 && pipe_nid_postfix(other) == 0);
    const int copy = dup_nid_postfix(pipe[0]);
    Require(copy >= 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(write_nid_postfix(pipe[1], "a", 1) == 1);
    ExpectEvents(kq, 1, "the first pipe byte");
    Require(read_nid_postfix(pipe[0], buffer, 1) == 1 && write_nid_postfix(pipe[1], "b", 1) == 1);
    ExpectEvents(kq, 1, "a pipe byte after the one just read");
    Require(read_nid_postfix(copy, buffer, 1) == 1 && write_nid_postfix(pipe[1], "c", 1) == 1);
    ExpectEvents(kq, 1, "a pipe byte after one read through a copy of the descriptor");
    Require(write_nid_postfix(other[1], "d", 1) == 1 && read_nid_postfix(other[0], buffer, 1) == 1);
    ExpectEvents(kq, 0, "traffic on another pipe");
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(copy) == 0 && close_nid_postfix(pipe[1]) == 0);
    Require(close_nid_postfix(other[0]) == 0 && close_nid_postfix(other[1]) == 0 && close_nid_postfix(kq) == 0);
}

#ifndef __APPLE__
template <typename TWrite, typename TRead>
static void RefilledWriterEdge(int writer, TWrite write, TRead read, const char* step) {
    const int kq = kqueue_nid_postfix();
    Require(fcntl_nid_postfix(writer, SetStatusFlags, NonBlocking) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(writer), EvfiltWrite, EvAdd | EvClear)) == 0);
    ExpectEvents(kq, 1, "registering a writer");
    std::string chunk(4096, 'x');
    std::int64_t queued = 0;
    for (std::int64_t written = 0; (written = write(chunk.data(), chunk.size())) > 0;) queued += written;
    Require(*__error_nid_postfix() == GuestEagain && queued > 0);
    while (queued > 0) {
        const auto got = read(chunk.data(), std::min<std::size_t>(chunk.size(), static_cast<std::size_t>(queued)));
        Require(got > 0);
        queued -= got;
    }
    ExpectEvents(kq, 1, step);
    ExpectEvents(kq, 0, "no further change of the writer");
    Require(close_nid_postfix(kq) == 0);
}

static void WriterEdges() {
    int pair[2];
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    RefilledWriterEdge(pair[1], [&](const char* data, std::size_t size) { return send_nid_postfix(pair[1], data, size, 0); },
        [&](char* data, std::size_t size) { return recv_nid_postfix(pair[0], data, size, 0); }, "a full socket was emptied");
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    RefilledWriterEdge(pipe[1], [&](const char* data, std::size_t size) { return write_nid_postfix(pipe[1], data, static_cast<std::int64_t>(size)); },
        [&](char* data, std::size_t size) { return read_nid_postfix(pipe[0], data, size); }, "a full pipe was emptied");
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
}
#endif

#ifndef __APPLE__
template <typename TWrite, typename TRead>
static void RefusedWriterEdges(int writer, TWrite write, TRead read) {
    const int kq = kqueue_nid_postfix();
    Require(fcntl_nid_postfix(writer, SetStatusFlags, NonBlocking) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(writer), EvfiltWrite, EvAdd | EvClear)) == 0);
    ExpectEvents(kq, 1, "registering a writer of 3000-byte chunks");
    std::string chunk(3000, 'x');
    std::int64_t queued = 0;
    for (std::int64_t written = 0; (written = write(chunk.data(), chunk.size())) > 0;) queued += written;
    for (int retry = 0; retry < 3; ++retry) {
        Require(*__error_nid_postfix() == GuestEagain);
        ExpectEvents(kq, 0, "a refused write with nobody reading");
        Require(write(chunk.data(), chunk.size()) == -1);
    }
    while (queued > 0) {
        const auto got = read(chunk.data(), chunk.size());
        Require(got > 0);
        queued -= got;
    }
    ExpectEvents(kq, 1, "the reads that followed a refused write");
    ExpectEvents(kq, 0, "no further read");
    Require(close_nid_postfix(kq) == 0);
}

#ifdef _WIN32
static void TruncatedReadWriterEdge() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0 && fcntl_nid_postfix(pair[1], SetStatusFlags, NonBlocking) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[1]), EvfiltWrite, EvAdd | EvClear)) == 0);
    ExpectEvents(kq, 1, "registering a writer of records");
    const std::string record(3000, 'x');
    while (send_nid_postfix(pair[1], record.data(), record.size(), 0) > 0) {}
    Require(*__error_nid_postfix() == GuestEagain);
    ExpectEvents(kq, 0, "a refused record with nobody reading");
    char byte = 0;
    Require(recv_nid_postfix(pair[0], &byte, 1, 0) == 1);
    ExpectEvents(kq, 1, "a record read into one byte");
    ExpectEvents(kq, 0, "no further record read");
    Require(send_nid_postfix(pair[1], record.data(), record.size(), 0) == static_cast<std::int64_t>(record.size()));
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
}
#endif

static void RefusedWriterEdges() {
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    RefusedWriterEdges(pipe[1], [&](const char* data, std::size_t size) { return write_nid_postfix(pipe[1], data, static_cast<std::int64_t>(size)); },
        [&](char* data, std::size_t size) { return read_nid_postfix(pipe[0], data, size); });
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0);
#ifdef _WIN32
    int pair[2];
    Require(socketpair_nid_postfix(Unix, SequencedPacket, 0, pair) == 0);
    RefusedWriterEdges(pair[1], [&](const char* data, std::size_t size) { return send_nid_postfix(pair[1], data, size, 0); },
        [&](char* data, std::size_t size) { return recv_nid_postfix(pair[0], data, size, 0); });
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0);
    TruncatedReadWriterEdge();
#endif
}

static void DirectionEdges() {
    const int kq = kqueue_nid_postfix();
    int pair[2];
    char buffer[16]{};
    Require(socketpair_nid_postfix(Unix, Stream, 0, pair) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltWrite, EvAdd | EvClear)) == 0);
    ExpectEvents(kq, 1, "registering a socket writer");
    Require(send_nid_postfix(pair[1], "abcde", 5, 0) == 5);
    Require(recv_nid_postfix(pair[0], buffer, sizeof(buffer), 0) == 5);
    ExpectEvents(kq, 0, "a receive on a socket watched for writing");
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltWrite, EvDelete)) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pair[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(pair[1], "abcde", 5, 0) == 5);
    ExpectEvents(kq, 1, "a message on a socket watched for reading");
    Require(fcntl_nid_postfix(pair[0], SetStatusFlags, NonBlocking) == 0);
    const std::string chunk(4096, 'x');
    while (send_nid_postfix(pair[0], chunk.data(), chunk.size(), 0) > 0) {}
    Require(*__error_nid_postfix() == GuestEagain);
    ExpectEvents(kq, 0, "a refused send on a socket watched for reading");
    Require(close_nid_postfix(pair[0]) == 0 && close_nid_postfix(pair[1]) == 0 && close_nid_postfix(kq) == 0);
}
#endif

#ifdef _WIN32
static int racingQueue = -1;
static int racingEvents = 0;
static int racingDescriptor = -1;

static void PollInRace() {
    KernelEvent events[4]{};
    racingEvents += Poll(racingQueue, events, 4);
}

static void WaitInRace() {
    KernelEvent events[4]{};
    racingEvents += Wait(racingQueue, events, 4);
}

static void CloseInRace() {
    EdgeWatchRaceForTests_nid_no_patch(nullptr);
    Require(close_nid_postfix(racingDescriptor) == 0);
}

template <typename TReceive>
static int EventsAroundReceive(int kq, void (*hook)(), TReceive receive) {
    racingQueue = kq;
    racingEvents = 0;
    EdgeWatchRaceForTests_nid_no_patch(hook);
    receive();
    EdgeWatchRaceForTests_nid_no_patch(nullptr);
    return racingEvents;
}

static void ExpectEventAtOnce(int kq, int duringReceive, const char* step) {
    KernelEvent events[4]{};
    const int again = Poll(kq, events, 4);
    if (duringReceive == 1 && again <= 1 && Poll(kq, events, 4) == 0) return;
    ++missedEdges;
    std::fprintf(stderr, "kqueue edges: %d events at once and %d later for %s\n", duringReceive, again, step);
}

static void UncountedReceiveEdges() {
    const int kq = kqueue_nid_postfix();
    const int receiver = socket_nid_postfix(Inet, Datagram, 0);
    const int sender = socket_nid_postfix(Inet, Datagram, 0);
    const auto name = LoopbackName(receiver);
    char buffer[16]{};
    const auto receive = [&] { Require(recv_nid_postfix(receiver, buffer, sizeof(buffer), 0) == 5); };
    Require(connect_nid_postfix(sender, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(receiver), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(sender, "abcde", 5, 0) == 5 && send_nid_postfix(sender, "fghij", 5, 0) == 5);
    ExpectEventAtOnce(kq, EventsAroundReceive(kq, PollInRace, receive), "datagrams seen while one is received but not counted");
    receive();
    ExpectEvents(kq, 0, "a drained datagram socket");
    Require(send_nid_postfix(sender, "abcde", 5, 0) == 5 && send_nid_postfix(sender, "fghij", 5, 0) == 5);
    const int seen = EventsAroundReceive(kq, PollInRace, receive);
    receive();
    if (seen != 1) {
        ++missedEdges;
        std::fprintf(stderr, "kqueue edges: no event for a datagram that was drained after the look\n");
    }
    ExpectEvents(kq, 0, "a datagram that was seen and drained");
    Require(send_nid_postfix(sender, "abcde", 5, 0) == 5);
    ExpectEvents(kq, 1, "a datagram before two more");
    Require(send_nid_postfix(sender, "klmno", 5, 0) == 5 && send_nid_postfix(sender, "pqrst", 5, 0) == 5);
    if (EventsAroundReceive(kq, WaitInRace, receive) != 1) {
        ++missedEdges;
        std::fprintf(stderr, "kqueue edges: no event while a receive stays uncounted\n");
    }
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0 && close_nid_postfix(kq) == 0);
}

static int racingSender = -1;

static void SendRestInRace() {
    EdgeWatchRaceForTests_nid_no_patch(nullptr);
    Require(send_nid_postfix(racingSender, "defghi", 6, 0) == 6);
    WaitInRace();
}

static void WaitAllRestEdges() {
    constexpr int GuestWaitAll = 0x40;
    const int kq = kqueue_nid_postfix();
    const int listener = socket_nid_postfix(Inet, Stream, 0);
    racingSender = socket_nid_postfix(Inet, Stream, 0);
    const auto name = LoopbackName(listener);
    char buffer[16]{};
    Require(listen_nid_postfix(listener, 1) == 0 && connect_nid_postfix(racingSender, name.data(), static_cast<std::uint32_t>(name.size())) == 0);
    const int receiver = accept_nid_postfix(listener, nullptr, nullptr);
    Require(receiver >= 0 && Apply(kq, Change(static_cast<std::uintptr_t>(receiver), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(racingSender, "abc", 3, 0) == 3);
    ExpectEvents(kq, 1, "the first part of a MSG_WAITALL receive");
    Require(EventsAroundReceive(kq, SendRestInRace, [&] { Require(recv_nid_postfix(receiver, buffer, 9, GuestWaitAll) == 9); }) == 1);
    Require(send_nid_postfix(racingSender, "jkl", 3, 0) == 3);
    ExpectEvents(kq, 1, "a message shorter than the rest of a MSG_WAITALL receive");
    for (const int descriptor : {receiver, racingSender, listener, kq}) Require(close_nid_postfix(descriptor) == 0);
}

static void UncountedPipeReadEdges() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    char buffer[8]{};
    Require(pipe_nid_postfix(pipe) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(write_nid_postfix(pipe[1], "abcde", 5) == 5);
    const int during = EventsAroundReceive(kq, PollInRace, [&] { Require(read_nid_postfix(pipe[0], buffer, 3) == 3); });
    ExpectEventAtOnce(kq, during, "pipe bytes seen while some are read but not counted");
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0 && close_nid_postfix(kq) == 0);
}

static void PipeClosedWhileRegistering() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0);
    racingDescriptor = pipe[0];
    const auto change = Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear);
    KernelEvent event{};
    EdgeWatchRaceForTests_nid_no_patch(CloseInRace);
    Require(kevent_nid_postfix(kq, &change, 1, &event, 1, nullptr) == 1);
    Require((event.flags & EvError) != 0 && event.data == GuestEbadf);
    Require(close_nid_postfix(pipe[1]) == 0 && close_nid_postfix(kq) == 0);
}

static void ReadsOutsideTheLibraryKeepLaterEdges() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    char buffer[8]{};
    Require(pipe_nid_postfix(pipe) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    for (const bool looked : {true, false}) {
        Require(write_nid_postfix(pipe[1], "abcde", 5) == 5);
        ExpectEvents(kq, 1, "bytes that are read outside the library");
        Require(::_read(pipe[0], buffer, 5) == 5);
        if (looked) ExpectEvents(kq, 0, "a pipe drained outside the library");
        Require(write_nid_postfix(pipe[1], "f", 1) == 1);
        ExpectEvents(kq, looked ? 1 : 0, looked ? "the first byte after such a read" : "fewer bytes than before without a look between");
        Require(write_nid_postfix(pipe[1], "g", 1) == 1);
        ExpectEvents(kq, 1, looked ? "the second byte after such a read" : "more bytes after a read that no look saw");
        Require(read_nid_postfix(pipe[0], buffer, 2) == 2);
        ExpectEvents(kq, 0, "a drained pipe");
    }
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0 && close_nid_postfix(kq) == 0);
}

static int replacingPipe = -1;
static int registrationSteps = 0;

static void ReplaceAfterOpening() {
    if (++registrationSteps != 2) return;
    EdgeWatchRaceForTests_nid_no_patch(nullptr);
    Require(dup2_nid_postfix(replacingPipe, racingDescriptor) == racingDescriptor);
}

static void PipeReplacedWhileRegistering() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    int other[2];
    Require(pipe_nid_postfix(pipe) == 0 && pipe_nid_postfix(other) == 0);
    racingDescriptor = pipe[0];
    replacingPipe = other[0];
    registrationSteps = 0;
    const auto change = Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear);
    EdgeWatchRaceForTests_nid_no_patch(ReplaceAfterOpening);
    Require(Apply(kq, change) == 0 && registrationSteps == 2);
    Require(Apply(kq, change) == 0 && write_nid_postfix(other[1], "a", 1) == 1);
    ExpectEvents(kq, 1, "a byte on the pipe that replaced a watched one, registered again");
    ExpectEvents(kq, 0, "no further byte on that pipe");
    for (const int descriptor : {pipe[0], pipe[1], other[0], other[1], kq}) Require(close_nid_postfix(descriptor) == 0);
}

static void SocketReplacedDuringAPoll() {
    const int kq = kqueue_nid_postfix();
    int watched[2];
    int other[2];
    char buffer[8]{};
    Require(socketpair_nid_postfix(Unix, Stream, 0, watched) == 0 && socketpair_nid_postfix(Unix, Stream, 0, other) == 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(watched[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(send_nid_postfix(watched[1], "a", 1, 0) == 1);
    ExpectEvents(kq, 1, "the first byte of a socket that is replaced");
    Require(send_nid_postfix(other[1], "bcd", 3, 0) == 3 && recv_nid_postfix(other[0], buffer, 2, 0) == 2);
    const int during = EventsAroundReceive(kq, PollInRace, [&] { Require(dup2_nid_postfix(other[0], watched[0]) == watched[0]); });
    if (during != 0) {
        ++missedEdges;
        std::fprintf(stderr, "kqueue edges: %d events of a replaced socket's watch for the socket that took its number\n", during);
    }
    ExpectEvents(kq, 0, "a replaced socket, whose watch is gone");
    for (const int descriptor : {watched[0], watched[1], other[0], other[1], kq}) Require(close_nid_postfix(descriptor) == 0);
}

static void ReplacedPipeEdges() {
    const int kq = kqueue_nid_postfix();
    int pipe[2];
    int other[2];
    char buffer[8]{};
    Require(pipe_nid_postfix(pipe) == 0 && pipe_nid_postfix(other) == 0);
    const int copy = dup_nid_postfix(pipe[0]);
    Require(copy >= 0);
    Require(Apply(kq, Change(static_cast<std::uintptr_t>(pipe[0]), EvfiltRead, EvAdd | EvClear)) == 0);
    Require(write_nid_postfix(pipe[1], "a", 1) == 1);
    ExpectEvents(kq, 1, "the first byte of a pipe that is replaced");
    Require(write_nid_postfix(other[1], "b", 1) == 1 && ::_dup2(other[0], pipe[0]) == 0);
    Require(write_nid_postfix(pipe[1], "c", 1) == 1 && read_nid_postfix(copy, buffer, 2) == 2);
    ExpectEvents(kq, 0, "traffic on the pipe a watched descriptor no longer names");
    for (const int descriptor : {pipe[0], pipe[1], other[0], other[1], copy, kq}) Require(close_nid_postfix(descriptor) == 0);
}
#endif

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "edges") {
        StreamEdges();
        DatagramEdges();
        ConnectionEdges();
        PipeEdges();
#ifndef __APPLE__
        WriterEdges();
        RefusedWriterEdges();
        DirectionEdges();
#endif
#ifdef _WIN32
        UncountedReceiveEdges();
        WaitAllRestEdges();
        UncountedPipeReadEdges();
        PipeClosedWhileRegistering();
        ReadsOutsideTheLibraryKeepLaterEdges();
        PipeReplacedWhileRegistering();
        ReplacedPipeEdges();
        SocketReplacedDuringAPoll();
#endif
        return missedEdges == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string(argv[1]) == "cleared-race") {
        ClearedKqueueKeepsConcurrentActivations();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "watched") {
        WatchedKqueueCountsQueuedPipeNotes();
        WatchedKqueueReportsFileNoteAsLastEvaluated();
        ReadsBesideBlockedPipeOfWatchedKqueue();
        ClearedKqueue();
        ClearedKqueueRechecksTheWatchedCount();
        WatchedKqueueReevaluation();
        return 0;
    }
    StandardInputReplacement();
    StandardInput();
    CreateAndClose();
    EqueueIsKqueueDescriptor();
    SocketReplacesDescriptor();
    KqueueDescriptorOperations();
    KqueueDescriptorMetadata();
    Timers();
    KsemReadWrite();
    TimerReadd();
    TimerReaddReceipt();
    UnsupportedFilters();
    ProcdescOnFiles();
    RandomDeviceReadWrite();
    SignalEvents();
    PipeRead();
    RegularFiles();
    AddedDisabledWhileAnotherThreadChangesIt();
    SharedMemoryReadWrite();
#ifndef __APPLE__
    PipeWrite();
#endif
    FilesystemEvents();
    UserEvents();
    UserEventsFollowTriggerOrder();
    UserEventsKeepTheirPlaceUntilScanned();
    DisabledScanKeepsUserActivation();
    ReenabledUserEventFollowsQueuedEvents();
    UserEventWakesEveryWaiter();
    ProcessExitOnSelf();
    WatchKqueue();
    SocketPair();
    SocketShutReadReportsEof();
    SocketWriteEofFollowsSendSide();
    EdgeTriggeredSocketRead();
    EdgeTriggeredPipeRead();
    EdgeTriggeredTcpWriteLowWater();
#if defined(__linux__) || defined(__APPLE__)
    EdgeTriggeredSocketWrite();
    EdgeTriggeredDispatch();
#endif
#ifdef __linux__
    SocketWriteLowWaterWhileFilling();
#endif
    DisableAndDispatch();
    ReportedKnotesMoveToTail();
    Errors();
    LowWaterMarks();
    SocketWriteLowWaterBelowOne();
    FileWatch();
    VnodeNotesWhileDisabledAreReportedAfterEnable();
#ifndef _WIN32
    RenameAndDeleteWatchedFile();
    VnodeOneshotWatchStops();
    PeriodicTimerFiresTwice();
    TimerDisableEnableRearm();
    TimerToggleTakesNewPeriod();
#endif
#ifdef _WIN32
    RecycleBinDeleteWatchedFile();
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
    MoveDirectoryEntries();
#endif
    DirectoryWatch();
    DeleteWatchedFile();
#ifdef _WIN32
    LongDirectoryWatch();
    DeniedParentWatch();
#endif
    Timeout();
    BadPointersFaultAndBatchesFill();
    ErrorEventsAndChangeBatches();
    return 0;
}

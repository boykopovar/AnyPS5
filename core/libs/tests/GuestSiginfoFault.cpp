#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#ifdef __linux__
#include <chrono>
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#endif

extern "C" {
std::uint64_t APS5_VABI SiginfoTestRead(std::uintptr_t address);
void SiginfoTestReadSite();
void SiginfoTestReadResume();
std::uint64_t APS5_VABI SiginfoTestWrite(std::uintptr_t address, std::uint64_t value);
void SiginfoTestWriteSite();
std::uint64_t APS5_VABI SiginfoTestDivide(std::int32_t dividend, std::int32_t divisor);
void SiginfoTestDivideSite();
void SiginfoTestDivideResume();
}

asm(".text\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestRead") "\n"
    APS5_ASM_SYMBOL("SiginfoTestRead") ":\n"
    "    xorl %eax, %eax\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestReadSite") "\n"
    APS5_ASM_SYMBOL("SiginfoTestReadSite") ":\n"
    "    movq (%rdi), %rax\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestReadResume") "\n"
    APS5_ASM_SYMBOL("SiginfoTestReadResume") ":\n"
    "    ret\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestWrite") "\n"
    APS5_ASM_SYMBOL("SiginfoTestWrite") ":\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestWriteSite") "\n"
    APS5_ASM_SYMBOL("SiginfoTestWriteSite") ":\n"
    "    movq %rsi, (%rdi)\n"
    "    movq (%rdi), %rax\n"
    "    ret\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestDivide") "\n"
    APS5_ASM_SYMBOL("SiginfoTestDivide") ":\n"
    "    movl %edi, %eax\n"
    "    cltd\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestDivideSite") "\n"
    APS5_ASM_SYMBOL("SiginfoTestDivideSite") ":\n"
    "    idivl %esi\n"
    ".globl " APS5_ASM_SYMBOL("SiginfoTestDivideResume") "\n"
    APS5_ASM_SYMBOL("SiginfoTestDivideResume") ":\n"
    "    ret\n");

static void RequireFailed(const char* expression, const char* file, int line) {
    std::fprintf(stderr, "[guest_siginfo_fault] Require failed: %s at %s:%d\n", expression, file, line);
    std::fflush(stderr);
    std::abort();
}

#define Require(...) do { if (!(__VA_ARGS__)) RequireFailed(#__VA_ARGS__, __FILE__, __LINE__); } while (false)

static constexpr int GuestSigfpe = 8;
static constexpr int GuestSigbus = 10;
static constexpr int GuestSigsegv = 11;
static constexpr int SaResethand = 0x4;
static constexpr int SaNodefer = 0x10;
static constexpr int SaSiginfo = 0x40;
static constexpr std::int32_t SegvMaperr = 1;
static constexpr std::int32_t SegvAccerr = 2;
static constexpr std::uint32_t TrapPage = 12;
static constexpr std::uint32_t TrapDivide = 18;
static constexpr std::int32_t FpeIntdiv = 2;
static constexpr std::uint64_t PageProtection = 0x1;
static constexpr std::uint64_t PageWrite = 0x2;
static constexpr std::size_t InfoCode = 8;
static constexpr std::size_t InfoAddress = 24;
static constexpr std::size_t InfoTrap = 40;
static constexpr std::size_t RaxOffset = 0x78;
static constexpr std::size_t TrapnoOffset = 0xc0;
static constexpr std::size_t AddrOffset = 0xc8;
static constexpr std::size_t ErrOffset = 0xd8;
static constexpr std::size_t RipOffset = 0xe0;
static constexpr std::uintptr_t NullAddress = 0x10;
static constexpr std::uint64_t Resumed = 0x600dcafe0000beefULL;
static constexpr std::uint64_t Stored = 0x0123456789abcdefULL;
static constexpr std::size_t PageBytes = 4096;
static constexpr std::uint64_t AnyErr = ~0ULL;
static constexpr int GuestSigalrm = 14;
static constexpr int GuestSigusr1 = 30;
static constexpr int GuestSigblock = 1;
static constexpr int GuestSigsetmask = 3;

static std::uint32_t SignalBit(int guest) { return 1u << (guest - 1); }

static std::uint32_t BlockedWord() {
    std::uint32_t blocked[4]{};
    Require(sigprocmask_nid_postfix(GuestSigblock, nullptr, blocked) == 0);
    return blocked[0];
}

template <typename TValue>
static TValue Field(const void* base, std::size_t offset) {
    TValue value{};
    std::memcpy(&value, static_cast<const unsigned char*>(base) + offset, sizeof(value));
    return value;
}

template <typename TValue>
static void SetField(void* base, std::size_t offset, TValue value) {
    std::memcpy(static_cast<unsigned char*>(base) + offset, &value, sizeof(value));
}

struct Expected {
    std::int32_t code;
    std::uintptr_t address;
    std::uintptr_t site;
    std::uintptr_t resume;
    std::uint64_t err;
    bool editMask;
};

static Expected expected{};
static void* readOnlyPage = nullptr;
static std::atomic<int> calls{0};

static void MakeWritable(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, PageBytes, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(page, PageBytes, PROT_READ | PROT_WRITE) == 0);
#endif
}

static void* ReadOnlyPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, PageBytes, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return page;
}

static void* NoAccessPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, PageBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return page;
}

static void APS5_VABI SiginfoHandler(int signum, void* info, void* context) {
    calls.fetch_add(1);
    Require(signum == GuestSigsegv);
    Require(Field<std::int32_t>(info, 0) == GuestSigsegv);
    Require(Field<std::int32_t>(info, InfoCode) == expected.code);
    Require(Field<std::uintptr_t>(info, InfoAddress) == expected.address);
    Require(Field<std::int32_t>(info, InfoTrap) == static_cast<std::int32_t>(TrapPage));
    Require(Field<std::uint32_t>(context, TrapnoOffset) == TrapPage);
    Require(Field<std::uint64_t>(context, AddrOffset) == expected.address);
    if (expected.err != AnyErr) Require((Field<std::uint64_t>(context, ErrOffset) & (PageProtection | PageWrite)) == expected.err);
    if (expected.editMask) {
        Require((Field<std::uint32_t>(context, 0) & SignalBit(GuestSigalrm)) != 0);
        SetField<std::uint32_t>(context, 0, Field<std::uint32_t>(context, 0) | SignalBit(GuestSigusr1));
    }
    Require(Field<std::uint64_t>(context, RipOffset) == expected.site);
    if (expected.resume != 0) {
        SetField<std::uint64_t>(context, RipOffset, expected.resume);
        SetField<std::uint64_t>(context, RaxOffset, Resumed);
        return;
    }
    MakeWritable(readOnlyPage);
}

static void APS5_VABI FpeHandler(int signum, void* info, void* context) {
    calls.fetch_add(1);
    const auto site = reinterpret_cast<std::uintptr_t>(&SiginfoTestDivideSite);
    Require(signum == GuestSigfpe);
    Require(Field<std::int32_t>(info, 0) == GuestSigfpe);
    Require(Field<std::int32_t>(info, InfoCode) == FpeIntdiv);
    Require(Field<std::uintptr_t>(info, InfoAddress) == site);
    Require(Field<std::int32_t>(info, InfoTrap) == static_cast<std::int32_t>(TrapDivide));
    Require(Field<std::uint32_t>(context, TrapnoOffset) == TrapDivide);
    Require(Field<std::uint64_t>(context, RipOffset) == site);
    SetField<std::uint64_t>(context, RipOffset, reinterpret_cast<std::uintptr_t>(&SiginfoTestDivideResume));
    SetField<std::uint64_t>(context, RaxOffset, Resumed);
}

static void Install(int guest, std::uintptr_t handler) {
    GuestSigaction action{};
    action.handler = handler;
    action.flags = SaSiginfo | SaNodefer;
    Require(sigaction_nid_postfix(guest, &action, nullptr) == 0);
    GuestSigaction installed{};
    Require(sigaction_nid_postfix(guest, nullptr, &installed) == 0);
    Require(installed.handler == action.handler && installed.flags == action.flags);
}

static void TestUnmappedRead() {
    calls.store(0);
    expected = {SegvMaperr, NullAddress, reinterpret_cast<std::uintptr_t>(&SiginfoTestReadSite), reinterpret_cast<std::uintptr_t>(&SiginfoTestReadResume), 0, false};
    Require(SiginfoTestRead(NullAddress) == Resumed);
    Require(calls.load() == 1);
}

static void TestWriteToReadOnly() {
    calls.store(0);
    readOnlyPage = ReadOnlyPage();
    const auto address = reinterpret_cast<std::uintptr_t>(readOnlyPage);
    Require(*static_cast<volatile const std::uint64_t*>(readOnlyPage) == 0);
    expected = {SegvAccerr, address, reinterpret_cast<std::uintptr_t>(&SiginfoTestWriteSite), 0, PageProtection | PageWrite, false};
    Require(SiginfoTestWrite(address, Stored) == Stored);
    Require(calls.load() == 1);
}

static void TestWriteToUntouchedReadOnly() {
    calls.store(0);
    readOnlyPage = ReadOnlyPage();
    const auto address = reinterpret_cast<std::uintptr_t>(readOnlyPage);
    expected = {SegvAccerr, address, reinterpret_cast<std::uintptr_t>(&SiginfoTestWriteSite), 0, AnyErr, false};
    Require(SiginfoTestWrite(address, Stored) == Stored);
    Require(calls.load() == 1);
}

static void TestReadNoAccess() {
    calls.store(0);
    const auto address = reinterpret_cast<std::uintptr_t>(NoAccessPage());
    expected = {SegvAccerr, address, reinterpret_cast<std::uintptr_t>(&SiginfoTestReadSite), reinterpret_cast<std::uintptr_t>(&SiginfoTestReadResume), AnyErr, false};
    Require(SiginfoTestRead(address) == Resumed);
    Require(calls.load() == 1);
}

static void TestReadPastEndOfFile() {
    constexpr std::size_t guestPage = 0x4000;
    const auto path = std::filesystem::path("anyps5-siginfo-past-end-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        stream.write("past", 4);
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(fd >= 0);
    for (const int kind : {0x1, 0x2}) {
        void* mapped = mmap_nid_postfix(nullptr, guestPage * 2, 3, kind, fd, 0);
        Require(mapped != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
        const auto address = reinterpret_cast<std::uintptr_t>(mapped) + guestPage + 0x10;
        calls.store(0);
        expected = {SegvAccerr, address, reinterpret_cast<std::uintptr_t>(&SiginfoTestReadSite), reinterpret_cast<std::uintptr_t>(&SiginfoTestReadResume), 0, false};
        Require(SiginfoTestRead(address) == Resumed);
        Require(calls.load() == 1);
        Require(munmap_nid_postfix(mapped, guestPage * 2) == 0);
    }
    Require(sceKernelClose(fd) == 0);
    Require(std::filesystem::remove(path));
}

static void TestContextMask() {
    std::uint32_t original[4]{};
    Require(sigprocmask_nid_postfix(GuestSigblock, nullptr, original) == 0);
    std::uint32_t alarm[4]{SignalBit(GuestSigalrm), 0, 0, 0};
    Require(sigprocmask_nid_postfix(GuestSigblock, alarm, nullptr) == 0);
    calls.store(0);
    expected = {SegvMaperr, NullAddress, reinterpret_cast<std::uintptr_t>(&SiginfoTestReadSite), reinterpret_cast<std::uintptr_t>(&SiginfoTestReadResume), 0, true};
    Require(SiginfoTestRead(NullAddress) == Resumed);
    Require(calls.load() == 1);
    Require((BlockedWord() & (SignalBit(GuestSigalrm) | SignalBit(GuestSigusr1))) == (SignalBit(GuestSigalrm) | SignalBit(GuestSigusr1)));
    Require(sigprocmask_nid_postfix(GuestSigsetmask, original, nullptr) == 0);
}

static void TestDivide(std::int32_t dividend, std::int32_t divisor) {
    calls.store(0);
    Require(SiginfoTestDivide(dividend, divisor) == Resumed);
    Require(calls.load() == 1);
}

static void APS5_VABI PlainFpeHandler(int) {
    std::abort();
}

static void TestIntegerDivide() {
    Install(GuestSigfpe, reinterpret_cast<std::uintptr_t>(&FpeHandler));
    TestDivide(1, 0);
    TestDivide(INT32_MIN, -1);
    for (const std::uintptr_t previous : {std::uintptr_t{0}, std::uintptr_t{1}, reinterpret_cast<std::uintptr_t>(&PlainFpeHandler)}) {
        GuestSigaction other{};
        other.handler = previous;
        Require(sigaction_nid_postfix(GuestSigfpe, &other, nullptr) == 0);
        Install(GuestSigfpe, reinterpret_cast<std::uintptr_t>(&FpeHandler));
        TestDivide(1, 0);
    }
    GuestSigaction reset{};
    Require(sigaction_nid_postfix(GuestSigfpe, &reset, nullptr) == 0);
}

#ifdef __linux__
static constexpr int ChildTimeoutSeconds = 10;
static constexpr std::uint16_t X87InvalidMask = 0x1;
static constexpr std::uint32_t MxcsrFlags = 0x3f;
static constexpr std::uint32_t MxcsrInvalidMask = 0x80;

static void RaiseX87Fault() {
    std::uint16_t control = 0;
    asm volatile("fnstcw %0" : "=m"(control));
    control = static_cast<std::uint16_t>(control & ~X87InvalidMask);
    asm volatile("fnclex\n\tfldcw %0\n\tfldz\n\tfldz\n\tfdivp\n\tfwait" : : "m"(control));
}

static void RaiseSimdFault() {
    std::uint32_t mxcsr = 0;
    asm volatile("stmxcsr %0" : "=m"(mxcsr));
    mxcsr &= ~(MxcsrFlags | MxcsrInvalidMask);
    asm volatile("ldmxcsr %0\n\txorpd %%xmm0, %%xmm0\n\tdivsd %%xmm0, %%xmm0" : : "m"(mxcsr) : "xmm0");
}

static int StatusOfChild(void (*body)()) {
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        const rlimit limit{1, 1};
        setrlimit(RLIMIT_CORE, &limit);
        body();
        _exit(0);
    }
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(ChildTimeoutSeconds);
    pid_t waited = 0;
    while ((waited = waitpid(child, &status, WNOHANG)) == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (waited == 0) {
        kill(child, SIGKILL);
        waitpid(child, &status, 0);
    }
    Require(waited == child);
    return status;
}

static int pastEndFile = -1;
static std::uintptr_t pastEndAddress = 0;
static constexpr std::size_t PastEndGuestPage = 0x4000;

static void MapPastEnd() {
    pastEndFile = memfd_create("anyps5-plain-past-end", 0);
    Require(pastEndFile >= 0 && ftruncate(pastEndFile, 4) == 0);
    void* mapped = mmap_nid_postfix(nullptr, PastEndGuestPage * 2, 3, 0x1, pastEndFile, 0);
    Require(mapped != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    pastEndAddress = reinterpret_cast<std::uintptr_t>(mapped) + PastEndGuestPage + 0x10;
}

static void APS5_VABI PlainSegvHandler(int signum) {
    calls.fetch_add(1);
    Require(signum == GuestSigsegv);
    Require(ftruncate(pastEndFile, PastEndGuestPage * 2) == 0);
}

static void APS5_VABI UnexpectedBusHandler(int, void*, void*) {
    std::abort();
}

static void InstallPlainSegv(int flags) {
    GuestSigaction action{};
    action.handler = reinterpret_cast<std::uintptr_t>(&PlainSegvHandler);
    action.flags = flags;
    Require(sigaction_nid_postfix(GuestSigsegv, &action, nullptr) == 0);
}

static void ReadPastEndOnce() {
    calls.store(0);
    Require(ftruncate(pastEndFile, 4) == 0);
    Require(SiginfoTestRead(pastEndAddress) == 0);
    Require(calls.load() == 1);
}

static void CopyInPastEnd() {
    calls.store(0);
    Require(ftruncate(pastEndFile, 4) == 0);
    Require(setitimer_nid_postfix(0, reinterpret_cast<const GuestItimerval*>(pastEndAddress), nullptr) == -1);
    Require(*__error_nid_postfix() == 14);
    Require(calls.load() == 0);
}

static void TestPlainHandlerPastEndOfFile() {
    const auto passes = [](void (*body)()) {
        const int status = StatusOfChild(body);
        Require(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    };
    const auto terminates = [](void (*body)()) {
        const int status = StatusOfChild(body);
        Require(WIFSIGNALED(status) && WTERMSIG(status) == SIGBUS);
    };
    passes([] {
        MapPastEnd();
        InstallPlainSegv(0);
        ReadPastEndOnce();
        ReadPastEndOnce();
        CopyInPastEnd();
        ReadPastEndOnce();
    });
    passes([] {
        MapPastEnd();
        CopyInPastEnd();
        InstallPlainSegv(0);
        CopyInPastEnd();
        ReadPastEndOnce();
    });
    passes([] {
        MapPastEnd();
        InstallPlainSegv(0);
        Install(GuestSigbus, reinterpret_cast<std::uintptr_t>(&UnexpectedBusHandler));
        ReadPastEndOnce();
        CopyInPastEnd();
    });
    passes([] {
        MapPastEnd();
        Install(GuestSigbus, reinterpret_cast<std::uintptr_t>(&UnexpectedBusHandler));
        InstallPlainSegv(0);
        ReadPastEndOnce();
        CopyInPastEnd();
    });
    passes([] {
        InstallPlainSegv(0);
        Install(GuestSigsegv, reinterpret_cast<std::uintptr_t>(&SiginfoHandler));
        TestUnmappedRead();
        TestReadPastEndOfFile();
    });
    terminates([] {
        MapPastEnd();
        InstallPlainSegv(SaResethand);
        ReadPastEndOnce();
        Require(ftruncate(pastEndFile, 4) == 0);
        SiginfoTestRead(pastEndAddress);
    });
    terminates([] {
        MapPastEnd();
        InstallPlainSegv(0);
        std::uint32_t segv[4]{SignalBit(GuestSigsegv), 0, 0, 0};
        Require(sigprocmask_nid_postfix(GuestSigblock, segv, nullptr) == 0);
        SiginfoTestRead(pastEndAddress);
    });
}

static void RequireDefaultFloatingPointTermination(bool segvFirst, void (*raise)()) {
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        const rlimit limit{1, 1};
        setrlimit(RLIMIT_CORE, &limit);
        GuestSigaction plain{};
        plain.handler = reinterpret_cast<std::uintptr_t>(&PlainFpeHandler);
        Require(sigaction_nid_postfix(GuestSigfpe, &plain, nullptr) == 0);
        if (segvFirst) Install(GuestSigsegv, reinterpret_cast<std::uintptr_t>(&SiginfoHandler));
        Install(GuestSigfpe, reinterpret_cast<std::uintptr_t>(&FpeHandler));
        TestDivide(1, 0);
        raise();
        _exit(0);
    }
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(ChildTimeoutSeconds);
    pid_t waited = 0;
    while ((waited = waitpid(child, &status, WNOHANG)) == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (waited == 0) {
        kill(child, SIGKILL);
        waitpid(child, &status, 0);
    }
    Require(waited == child);
    Require(WIFSIGNALED(status) && WTERMSIG(status) == SIGFPE);
}

static void TestFloatingPointFaultsTerminate() {
    for (const bool segvFirst : {true, false}) {
        RequireDefaultFloatingPointTermination(segvFirst, RaiseX87Fault);
        RequireDefaultFloatingPointTermination(segvFirst, RaiseSimdFault);
    }
}
#endif

int main() {
#ifdef __linux__
    TestFloatingPointFaultsTerminate();
    TestPlainHandlerPastEndOfFile();
#endif
    Install(GuestSigsegv, reinterpret_cast<std::uintptr_t>(&SiginfoHandler));
    TestUnmappedRead();
    TestWriteToReadOnly();
    TestWriteToUntouchedReadOnly();
    TestReadNoAccess();
    TestReadPastEndOfFile();
    TestContextMask();
    TestIntegerDivide();
    GuestSigaction reset{};
    Require(sigaction_nid_postfix(GuestSigsegv, &reset, nullptr) == 0);
    std::puts("guest siginfo fault tests passed");
    return 0;
}

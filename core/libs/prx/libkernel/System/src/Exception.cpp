#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostFault.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/System/include/RaiseHold.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/System/include/FaultSignals.hpp"
#include "prx/libkernel/System/include/GuestFpState.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include <vector>
#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <condition_variable>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#ifdef _WIN32
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include <string_view>
#include <windows.h>
#include <psapi.h>
#include "prx/libc/include/HostThreadSlot.hpp"
#else
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <system_error>
#include <pthread.h>
#ifndef __APPLE__
#include <ucontext.h>
#endif
#include <unistd.h>
#endif
#ifdef __linux__
#include <string_view>
#include <dlfcn.h>
#include <link.h>
#include <utility>
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 35))
#define LIBKERNEL_EXCEPTION_FIND_OBJECT 1
#endif
#endif

#ifdef _WIN32
extern "C" void Aps5RedirectedEntryStub();
extern "C" void Aps5FaultEntryStub();
extern "C" [[noreturn]] void Aps5RedirectedExit(CONTEXT* context, const void* vectors, void (*restore)(CONTEXT*, EXCEPTION_RECORD*));
#endif

namespace {

using GuestMcontext = UserMcontext;
using GuestUcontext = UserUcontext;

using GuestExceptionHandler = void (APS5_VABI *)(int, void*);

constexpr std::array<int, 6> AllowedSignals{1, 4, 8, 10, 11, 30};
constexpr int RaisedSignal = 30;
constexpr int SignalIllegal = 4;
constexpr int SignalFloatingPoint = 8;
constexpr int SignalBus = 10;
constexpr int SignalSegmentation = 11;

constexpr std::uint32_t TrapPrivilegedInstruction = 1;
constexpr std::uint32_t TrapArithmetic = 6;
constexpr std::uint32_t TrapProtection = 9;
constexpr std::uint32_t TrapPage = 12;
constexpr std::uint32_t TrapAlignment = 14;
constexpr std::uint32_t TrapDivide = 18;
constexpr std::uint32_t TrapSegmentNotPresent = 26;
constexpr std::uint32_t TrapStack = 27;
constexpr std::uint32_t TrapSimd = 29;

constexpr std::uint64_t PageProtection = 0x1;
constexpr std::uint64_t PageWrite = 0x2;
constexpr std::uint64_t PageUser = 0x4;
constexpr std::uint64_t PageFetch = 0x10;

struct Trap {
    std::uint32_t number;
    std::uint64_t address;
    std::uint64_t error;
};

struct Fault {
    int signum;
    Trap trap;
};

std::array<std::atomic<void*>, 32> handlers{};
static_assert(std::atomic<void*>::is_always_lock_free);

bool Allowed(int signum) {
    for (const int allowed : AllowedSignals)
        if (allowed == signum) return true;
    return false;
}

GuestExceptionHandler Handler(int signum) {
    return reinterpret_cast<GuestExceptionHandler>(handlers[signum].load(std::memory_order_acquire));
}

constexpr std::size_t MxcsrOffset = 24;
constexpr std::size_t MxcsrMaskOffset = 28;
constexpr std::uint32_t DefaultMxcsrMask = 0xffbf;

std::uint32_t FpWord(const GuestMcontext& m, std::size_t offset) {
    std::uint32_t value = 0;
    std::memcpy(&value, reinterpret_cast<const unsigned char*>(m.fpstate) + offset, sizeof(value));
    return value;
}

void SetFpWord(GuestMcontext& m, std::size_t offset, std::uint32_t value) {
    std::memcpy(reinterpret_cast<unsigned char*>(m.fpstate) + offset, &value, sizeof(value));
}

char* AppendText(char* output, const char* text) {
    while (*text != '\0') *output++ = *text++;
    return output;
}

char* AppendHex(char* output, std::uint64_t value, std::size_t digits) {
    static constexpr char hexDigits[] = "0123456789abcdef";
    while (digits != 0) {
        --digits;
        *output++ = hexDigits[(value >> (digits * 4)) & 0xf];
    }
    return output;
}

char* AppendHexField(char* output, const char* name, std::uint64_t value, std::size_t digits) {
    return AppendHex(AppendText(output, name), value, digits);
}

void LogGuestExceptionContext(int signum, const GuestMcontext& context) {
    char buffer[768];
    char* output = AppendText(buffer, "[exception] guest context");
    output = AppendHexField(output, " signal=0x", static_cast<std::uint32_t>(signum), 2);
    output = AppendHexField(output, " rip=0x", context.rip, 16);
    output = AppendHexField(output, " rsp=0x", context.rsp, 16);
    output = AppendHexField(output, " rflags=0x", context.rflags, 16);
    output = AppendHexField(output, " trap=0x", context.trapno, 8);
    output = AppendHexField(output, " error=0x", context.err, 16);
    output = AppendHexField(output, " fault=0x", context.addr, 16);
    output = AppendHexField(output, " rax=0x", context.rax, 16);
    output = AppendHexField(output, " rbx=0x", context.rbx, 16);
    output = AppendHexField(output, " rcx=0x", context.rcx, 16);
    output = AppendHexField(output, " rdx=0x", context.rdx, 16);
    output = AppendHexField(output, " rsi=0x", context.rsi, 16);
    output = AppendHexField(output, " rdi=0x", context.rdi, 16);
    output = AppendHexField(output, " rbp=0x", context.rbp, 16);
    output = AppendHexField(output, " r8=0x", context.r8, 16);
    output = AppendHexField(output, " r9=0x", context.r9, 16);
    output = AppendHexField(output, " r10=0x", context.r10, 16);
    output = AppendHexField(output, " r11=0x", context.r11, 16);
    output = AppendHexField(output, " r12=0x", context.r12, 16);
    output = AppendHexField(output, " r13=0x", context.r13, 16);
    output = AppendHexField(output, " r14=0x", context.r14, 16);
    output = AppendHexField(output, " r15=0x", context.r15, 16);
    *output++ = '\n';
#ifdef _WIN32
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), buffer, static_cast<DWORD>(output - buffer), &written, nullptr);
#else
    const auto written = write(STDERR_FILENO, buffer, static_cast<std::size_t>(output - buffer));
    (void)written;
#endif
}

bool FaultSignal(int signum) {
    return signum == SignalIllegal || signum == SignalFloatingPoint || signum == SignalBus || signum == SignalSegmentation;
}

bool SiginfoFault(const Fault& fault) {
    const bool delivered = fault.signum == SignalSegmentation || fault.signum == SignalBus || (fault.signum == SignalFloatingPoint && fault.trap.number == TrapDivide);
    return delivered && SiginfoFaultHandlerInstalled(fault.signum);
}

std::int32_t SiginfoCode(int signum, const Trap& trap, std::int32_t hostCode) {
    if (signum == SignalSegmentation) return hostCode != 0 ? hostCode : (trap.error & PageProtection) != 0 ? 2 : 1;
    if (signum == SignalFloatingPoint && trap.number == TrapDivide) return 2;
    return trap.number == TrapAlignment ? 1 : 3;
}

void CallHandler(GuestExceptionHandler handler, int signum, GuestUcontext& ucontext, const Trap& trap = {}, bool siginfo = false, std::int32_t hostCode = 0) {
    auto& m = ucontext.mcontext;
    m.trapno = trap.number;
    m.addr = trap.address;
    m.err = trap.error;
    m.fpformat = FpFormatXmm;
    m.ownedfp = FpOwnedFpu;
    const std::uint32_t mxcsrMask = FpWord(m, MxcsrMaskOffset);
    LogGuestExceptionContext(signum, m);
    {
        const GuestFpState::Scope guestFp;
        if (siginfo) RunSiginfoFaultHandler(signum, SiginfoCode(signum, trap, hostCode), trap.number == TrapPage ? trap.address : m.rip, trap.number, &ucontext);
        else handler(signum, &ucontext);
    }
    SetFpWord(m, MxcsrOffset, FpWord(m, MxcsrOffset) & (mxcsrMask != 0 ? mxcsrMask : DefaultMxcsrMask));
    SetFpWord(m, MxcsrMaskOffset, mxcsrMask);
}

#ifdef _WIN32
constexpr std::size_t RedZone = 128;
constexpr std::size_t HomeArea = 32;
constexpr auto RetryLimit = std::chrono::seconds(1);
constexpr std::size_t VectorBytes = 16 * 32;

struct Delivery {
    GuestExceptionHandler handler;
    int signum;
    CONTEXT context;
    std::uint8_t vectors[VectorBytes];
    std::uint64_t saveVectors;
};

const bool SaveVectors = [] {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx") != 0;
}();

void Deliver(GuestExceptionHandler handler, int signum, CONTEXT& context, const Trap& trap = {}, bool siginfo = false, std::int32_t hostCode = 0) {
    GuestUcontext ucontext{};
    auto& m = ucontext.mcontext;
    m.rdi = context.Rdi;
    m.rsi = context.Rsi;
    m.rdx = context.Rdx;
    m.rcx = context.Rcx;
    m.r8 = context.R8;
    m.r9 = context.R9;
    m.rax = context.Rax;
    m.rbx = context.Rbx;
    m.rbp = context.Rbp;
    m.r10 = context.R10;
    m.r11 = context.R11;
    m.r12 = context.R12;
    m.r13 = context.R13;
    m.r14 = context.R14;
    m.r15 = context.R15;
    m.rip = context.Rip;
    m.rsp = context.Rsp;
    m.rflags = context.EFlags;
    m.cs = context.SegCs;
    m.ss = context.SegSs;
    m.len = sizeof(GuestMcontext);
    static_assert(sizeof(context.FltSave) <= sizeof(m.fpstate));
    std::memcpy(m.fpstate, &context.FltSave, sizeof(context.FltSave));
    CallHandler(handler, signum, ucontext, trap, siginfo, hostCode);
    context.Rdi = m.rdi;
    context.Rsi = m.rsi;
    context.Rdx = m.rdx;
    context.Rcx = m.rcx;
    context.R8 = m.r8;
    context.R9 = m.r9;
    context.Rax = m.rax;
    context.Rbx = m.rbx;
    context.Rbp = m.rbp;
    context.R10 = m.r10;
    context.R11 = m.r11;
    context.R12 = m.r12;
    context.R13 = m.r13;
    context.R14 = m.r14;
    context.R15 = m.r15;
    context.Rip = m.rip;
    context.Rsp = m.rsp;
    context.EFlags = static_cast<DWORD>(m.rflags);
    std::memcpy(&context.FltSave, m.fpstate, sizeof(context.FltSave));
    context.MxCsr = context.FltSave.MxCsr;
}

bool DeliverRaise(GuestExceptionHandler handler, int signum, CONTEXT& context) {
    if (HoldBlockedDelivery(signum)) return false;
    Deliver(handler, signum, context);
    return true;
}

[[noreturn]] void RedirectedEntry(Delivery* delivery) {
    CONTEXT context = delivery->context;
    DeliverRaise(delivery->handler, delivery->signum, context);
    Aps5RedirectedExit(&context, delivery->saveVectors != 0 ? delivery->vectors : nullptr, RtlRestoreContext);
}

bool CodeReadable(DWORD64 low, DWORD64 high) {
    constexpr DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    for (DWORD64 address = low; address < high;) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) != sizeof(info)) return false;
        if (info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD) != 0 || (info.Protect & readable) == 0) return false;
        address = reinterpret_cast<DWORD64>(info.BaseAddress) + info.RegionSize;
    }
    return true;
}

bool StackWritable(DWORD64 low, DWORD64 high) {
    for (DWORD64 address = low; address < high;) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) != sizeof(info)) return false;
        if (info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD) != 0 || (info.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) == 0) return false;
        address = reinterpret_cast<DWORD64>(info.BaseAddress) + info.RegionSize;
    }
    return true;
}

struct QueuedDelivery {
    GuestExceptionHandler handler;
    int signum;
    Pthread thread;
    DWORD target;
    std::atomic<bool> taken{false};
    std::atomic<bool> waiting{false};
    std::atomic<bool> posted{false};
    std::atomic<bool> closed{false};
    std::atomic<int> references{1};
    QueuedDelivery* next = nullptr;
    CONTEXT context{};
};

constinit std::atomic<QueuedDelivery*> retiredDeliveries{nullptr};

void ReleaseQueued(QueuedDelivery* queued) {
    if (queued == nullptr || queued->references.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    queued->next = retiredDeliveries.load(std::memory_order_relaxed);
    while (!retiredDeliveries.compare_exchange_weak(queued->next, queued, std::memory_order_release, std::memory_order_relaxed)) {}
}

void FreeRetiredDeliveries() {
    for (auto* queued = retiredDeliveries.exchange(nullptr, std::memory_order_acquire); queued != nullptr;) delete std::exchange(queued, queued->next);
}

void SettleQueued(QueuedDelivery* queued) {
    if (queued != nullptr) queued->closed.store(true, std::memory_order_release);
}

bool DeferredWaitingEntry(void* parameter) {
    auto* queued = static_cast<QueuedDelivery*>(parameter);
    const auto handler = queued->handler;
    const int signum = queued->signum;
    const bool claimed = !queued->closed.load(std::memory_order_acquire) && !queued->thread->_finished.load(std::memory_order_acquire) && !queued->taken.exchange(true, std::memory_order_acq_rel);
    ReleaseQueued(queued);
    if (!claimed) return false;
    CONTEXT context{};
    RtlCaptureContext(&context);
    return DeliverRaise(handler, signum, context);
}

thread_local QueuedDelivery* ioDeliveries = nullptr;
void DeliverIoCallbacks();
void RetireIoCallbacks();

void CALLBACK WaitingEntry(ULONG_PTR parameter) {
    auto* queued = reinterpret_cast<QueuedDelivery*>(parameter);
    if (ThreadCancel::DeferIoCallback(DeliverIoCallbacks, RetireIoCallbacks)) {
        queued->next = ioDeliveries;
        ioDeliveries = queued;
        return;
    }
    const auto handler = queued->handler;
    const int signum = queued->signum;
    const bool claimed = !queued->thread->_finished.load(std::memory_order_acquire) && !queued->taken.exchange(true, std::memory_order_acq_rel);
    ReleaseQueued(queued);
    if (!claimed) return;
    CONTEXT context{};
    RtlCaptureContext(&context);
    DeliverRaise(handler, signum, context);
}

void DeliverIoCallbacks() {
    while (auto* queued = ioDeliveries) {
        if (ThreadCancel::DeferIoCallback(DeliverIoCallbacks, RetireIoCallbacks)) return;
        ioDeliveries = queued->next;
        WaitingEntry(reinterpret_cast<ULONG_PTR>(queued));
    }
}

void RetireIoCallbacks() {
    while (auto* queued = ioDeliveries) {
        ioDeliveries = queued->next;
        ReleaseQueued(queued);
    }
}

static_assert(HomeArea + 8 == 40, "Aps5RedirectedEntryStub finds the delivery 40 bytes above its stack pointer");
static_assert(offsetof(Delivery, context) == 16 && offsetof(CONTEXT, Rax) == 0x78 && offsetof(CONTEXT, Rbp) == 0xa0 && offsetof(CONTEXT, R15) == 0xf0, "Aps5RedirectedEntryStub stores the live registers into the delivery's context");
static_assert(offsetof(Delivery, vectors) == 1248 && offsetof(Delivery, saveVectors) == 1760, "Aps5RedirectedEntryStub stores ymm0-ymm15 into the delivery when saveVectors is set");

bool Exited(HANDLE native) {
    return WaitForSingleObject(native, 0) == WAIT_OBJECT_0;
}

using NtSuspendThreadFunction = LONG(NTAPI*)(HANDLE, PULONG);
constexpr LONG ThreadIsTerminating = static_cast<LONG>(0xc000004bu);

std::mutex& SuspensionLock() {
    static std::mutex lock;
    return lock;
}

LONG SuspendTarget(HANDLE native) {
    static const auto suspend = [] {
        const auto found = reinterpret_cast<NtSuspendThreadFunction>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSuspendThread")));
        if (found == nullptr) throw std::runtime_error("sceKernelRaiseException: ntdll.dll has no NtSuspendThread");
        return found;
    }();
    ULONG previous = 0;
    return suspend(native, &previous);
}

bool RestoringContext(DWORD64 rip) {
    static const std::array<DWORD64, 2> stubs = [] {
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return std::array<DWORD64, 2>{reinterpret_cast<DWORD64>(GetProcAddress(ntdll, "NtContinue")), reinterpret_cast<DWORD64>(GetProcAddress(ntdll, "NtContinueEx"))};
    }();
    for (const DWORD64 stub : stubs)
        if (stub != 0 && rip - stub < 0x20) return true;
    return false;
}

bool KernelReplacesContext(const CONTEXT& context) {
    constexpr DWORD replacing = CONTEXT_EXCEPTION_ACTIVE | CONTEXT_SERVICE_ACTIVE;
    return (context.ContextFlags & CONTEXT_EXCEPTION_REPORTING) != 0 && (context.ContextFlags & replacing) != 0;
}

enum class CodeKind : std::uint8_t { Unknown, Guest, Host };

struct ImageKinds {
    static constexpr std::size_t Capacity = 256;
    static constexpr DWORD64 Reserved = ~DWORD64{0};
    struct Entry {
        DWORD64 base = 0;
        DWORD64 size = 0;
        CodeKind kind = CodeKind::Unknown;
    };
    std::atomic<std::uint64_t> moduleChanges{0};
    std::array<std::atomic<std::uint32_t>, Capacity> versions{};
    std::array<std::atomic<DWORD64>, Capacity> bases{};
    std::array<std::atomic<DWORD64>, Capacity> sizes{};
    std::array<std::atomic<std::uint8_t>, Capacity> kinds{};
    std::atomic<std::size_t> count{0};
};

ImageKinds& Images() {
    static ImageKinds images;
    return images;
}

DWORD64 ImageBase(DWORD64 rip) {
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(reinterpret_cast<const void*>(rip), &info, sizeof(info)) != sizeof(info) || info.Type != MEM_IMAGE) return 0;
    return reinterpret_cast<DWORD64>(info.AllocationBase);
}

ImageKinds::Entry ReadImageSlot(std::size_t slot) {
    const auto& images = Images();
    const auto version = images.versions[slot].load(std::memory_order_acquire);
    const ImageKinds::Entry entry{images.bases[slot].load(std::memory_order_acquire), images.sizes[slot].load(std::memory_order_acquire),
        static_cast<CodeKind>(images.kinds[slot].load(std::memory_order_acquire))};
    if (entry.base == ImageKinds::Reserved || images.versions[slot].load(std::memory_order_acquire) != version) return {};
    return entry;
}

void PublishImageSlot(std::size_t slot, const ImageKinds::Entry& entry) {
    auto& images = Images();
    images.versions[slot].fetch_add(1, std::memory_order_acq_rel);
    images.kinds[slot].store(static_cast<std::uint8_t>(entry.kind), std::memory_order_release);
    images.sizes[slot].store(entry.size, std::memory_order_release);
    images.bases[slot].store(entry.base);
}

CodeKind CachedKind(DWORD64 base) {
    auto& images = Images();
    const auto count = std::min(images.count.load(std::memory_order_acquire), ImageKinds::Capacity);
    for (std::size_t index = 0; index < count; ++index) {
        if (const auto entry = ReadImageSlot(index); entry.base == base) return entry.kind;
    }
    return CodeKind::Unknown;
}

CodeKind CachedCodeKind(DWORD64 rip, DWORD64& image) {
    image = ImageBase(rip);
    if (image != 0) return CachedKind(image);
    const bool guest = GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(rip), 1) || GuestAllocations::GuestAllocationsTryContains_nid_no_patch(rip);
    return guest ? CodeKind::Guest : CodeKind::Host;
}

std::atomic<DWORD64>& UnclassifiedFaultImage() {
    static std::atomic<DWORD64> image{0};
    return image;
}

DWORD64 ExecutableBase() {
    static const auto executable = reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr));
    return executable;
}

bool ImageKindsFull() {
    const auto& images = Images();
    return images.count.load(std::memory_order_acquire) >= ImageKinds::Capacity &&
        std::none_of(images.bases.begin(), images.bases.end(), [](const auto& base) { return base.load(std::memory_order_acquire) == 0; });
}

CodeKind LoadedImageKind(DWORD64 base) {
    if (base == ExecutableBase()) return CodeKind::Guest;
    wchar_t path[MAX_PATH]{};
    const auto length = GetModuleFileNameW(reinterpret_cast<HMODULE>(base), path, MAX_PATH);
    const std::wstring_view name(path, length);
    constexpr std::wstring_view guestSuffix = L".guest.prx";
    return name.size() >= guestSuffix.size() && name.substr(name.size() - guestSuffix.size()) == guestSuffix ? CodeKind::Guest : CodeKind::Host;
}

DWORD64 LoadedImageSize(DWORD64 base) {
    MODULEINFO module{};
    return K32GetModuleInformation(GetCurrentProcess(), reinterpret_cast<HMODULE>(base), &module, sizeof(module)) ? module.SizeOfImage : 0;
}

CodeKind ClassifyImage(DWORD64 base) {
    auto& images = Images();
    for (;;) {
        if (const auto known = CachedKind(base); known != CodeKind::Unknown) return known;
        const auto changes = images.moduleChanges.load();
        const auto kind = LoadedImageKind(base);
        const auto size = LoadedImageSize(base);
        std::size_t slot = 0;
        for (; slot < ImageKinds::Capacity; ++slot) {
            DWORD64 expected = 0;
            if (images.bases[slot].compare_exchange_strong(expected, ImageKinds::Reserved)) break;
        }
        if (slot == ImageKinds::Capacity) return kind;
        PublishImageSlot(slot, {base, size, kind});
        auto count = images.count.load();
        while (count <= slot && !images.count.compare_exchange_weak(count, slot + 1)) {}
        if (images.moduleChanges.load() == changes) return kind;
        DWORD64 published = base;
        if (images.bases[slot].compare_exchange_strong(published, ImageKinds::Reserved)) PublishImageSlot(slot, {});
    }
}

CodeKind RunningCode(DWORD64 rip, DWORD64& base) {
    auto kind = CachedCodeKind(rip, base);
    if (kind == CodeKind::Unknown && ImageKindsFull()) kind = CodeKind::Host;
    return kind;
}

enum class Attempt : std::uint8_t { Delivered, Exited, Host, Restoring };

bool QueueWaitingDelivery(HANDLE native, QueuedDelivery* queued) {
    if (queued->waiting.exchange(true, std::memory_order_acq_rel)) return true;
    queued->references.fetch_add(1, std::memory_order_relaxed);
    if (QueueUserAPC(WaitingEntry, native, reinterpret_cast<ULONG_PTR>(queued)) != 0) return true;
    queued->references.fetch_sub(1, std::memory_order_relaxed);
    queued->waiting.store(false, std::memory_order_release);
    return false;
}

void Redirect(HANDLE native, Delivery& delivery) {
    const DWORD64 slot = (delivery.context.Rsp - RedZone - sizeof(Delivery)) & ~static_cast<DWORD64>(15);
    if (!StackWritable(slot - HomeArea - 8, delivery.context.Rsp - RedZone)) {
        ResumeThread(native);
        throw std::runtime_error("sceKernelRaiseException: the target thread stack below its red zone is not committed");
    }
    std::memcpy(reinterpret_cast<void*>(slot), &delivery, sizeof(Delivery));
    CONTEXT redirected = delivery.context;
    redirected.Rsp = slot - HomeArea - 8;
    redirected.Rip = reinterpret_cast<DWORD64>(&Aps5RedirectedEntryStub);
    if (!SetThreadContext(native, &redirected)) {
        ResumeThread(native);
        throw std::runtime_error("sceKernelRaiseException: cannot redirect the target thread");
    }
    ResumeThread(native);
}

const RUNTIME_FUNCTION* ImageFunction(DWORD64 image, DWORD64 rip) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + static_cast<DWORD64>(dos->e_lfanew));
    const auto& directory = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (directory.VirtualAddress == 0 || directory.Size < sizeof(RUNTIME_FUNCTION)) return nullptr;
    const auto* functions = reinterpret_cast<const RUNTIME_FUNCTION*>(image + directory.VirtualAddress);
    const auto count = directory.Size / sizeof(RUNTIME_FUNCTION);
    const auto offset = static_cast<DWORD>(rip - image);
    std::size_t low = 0;
    std::size_t high = count;
    while (low < high) {
        const auto middle = low + (high - low) / 2;
        if (offset < functions[middle].BeginAddress) high = middle;
        else if (offset >= functions[middle].EndAddress) low = middle + 1;
        else return &functions[middle];
    }
    return nullptr;
}

bool PushesMachineFrame(DWORD64 image, const RUNTIME_FUNCTION* function) {
    constexpr std::uint8_t ChainInfo = 4;
    constexpr std::uint8_t PushMachineFrame = 10;
    for (int links = 0; links < 32; ++links) {
        const auto* info = reinterpret_cast<const std::uint8_t*>(image + function->UnwindData);
        const std::uint8_t flags = info[0] >> 3;
        const std::uint8_t codes = info[2];
        const auto* code = info + 4;
        for (std::uint8_t index = 0; index < codes; ++index) {
            if ((code[index * 2 + 1] & 0x0f) == PushMachineFrame) return true;
        }
        if ((flags & ChainInfo) == 0) return false;
        function = reinterpret_cast<const RUNTIME_FUNCTION*>(code + ((codes + 1u) & ~1u) * 2);
    }
    return true;
}

bool ReturnSite(DWORD64 at) {
    if (at < 7 || !CodeReadable(at - 7, at)) return false;
    const auto* code = reinterpret_cast<const std::uint8_t*>(at);
    const auto callModrm = [](std::uint8_t modrm) { return (modrm & 0x38u) == 0x10u; };
    if (code[-5] == 0xe8u) return true;
    if (code[-2] == 0xffu && callModrm(code[-1]) && (code[-1] & 0xc0u) == 0xc0u) return true;
    if (code[-3] == 0xffu && callModrm(code[-2])) return true;
    if (code[-6] == 0xffu && callModrm(code[-5])) return true;
    return code[-7] == 0xffu && callModrm(code[-6]);
}

struct UnwindGuardTag;
using UnwindGuard = HostThreadSlot<void**, UnwindGuardTag>;

[[noreturn]] void UnwindRecovery() {
    __builtin_longjmp(UnwindGuard::Get(), 1);
}

bool InGuestImage(DWORD64 address) {
    const auto& images = Images();
    const auto count = std::min(images.count.load(std::memory_order_acquire), ImageKinds::Capacity);
    for (std::size_t index = 0; index < count; ++index) {
        const auto entry = ReadImageSlot(index);
        if (entry.base == 0 || address < entry.base || entry.kind != CodeKind::Guest) continue;
        if (address - entry.base < entry.size) return true;
    }
    return false;
}

bool InMappedGuestRange(DWORD64 address) {
    return GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(address), 1) || GuestAllocations::GuestAllocationsTryContains_nid_no_patch(address);
}

bool InRegion(const MEMORY_BASIC_INFORMATION& region, DWORD64 address) {
    return address - reinterpret_cast<DWORD64>(region.BaseAddress) < region.RegionSize;
}

bool InMappedGuestCode(DWORD64 address, MEMORY_BASIC_INFORMATION& region) {
    constexpr DWORD executable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (!InMappedGuestRange(address)) return false;
    if (!InRegion(region, address) && VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) != sizeof(region)) {
        region = {};
        return false;
    }
    return region.State == MEM_COMMIT && region.Type != MEM_IMAGE && (region.Protect & executable) != 0;
}

bool ScanForGuestReturn(DWORD64 stack, DWORD64& at) {
    constexpr DWORD64 ScanBytes = 4096;
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(reinterpret_cast<const void*>(stack), &info, sizeof(info)) != sizeof(info)) return false;
    const auto end = std::min(stack + ScanBytes, reinterpret_cast<DWORD64>(info.BaseAddress) + info.RegionSize);
    MEMORY_BASIC_INFORMATION region{};
    for (; stack + sizeof(DWORD64) <= end; stack += sizeof(DWORD64)) {
        const auto value = *reinterpret_cast<const DWORD64*>(stack);
        if (!InGuestImage(value) && (InRegion(info, value) || !InMappedGuestCode(value, region))) continue;
        if (!ReturnSite(value)) continue;
        at = value;
        return true;
    }
    return false;
}

bool UnwindToGuest(CONTEXT& context, DWORD64& at, DWORD64& unknown) {
    for (int depth = 0; depth < 64; ++depth) {
        DWORD64 image = 0;
        const auto kind = CachedCodeKind(context.Rip, image);
        if (kind == CodeKind::Guest) {
            at = context.Rip;
            return depth != 0 && ReturnSite(at);
        }
        if (kind == CodeKind::Unknown) unknown = image;
        if (kind != CodeKind::Host) return false;
        const auto rsp = context.Rsp;
        if (!StackWritable(rsp, rsp + sizeof(DWORD64))) return false;
        if (image == 0) return ScanForGuestReturn(rsp, at);
        if (const auto* function = ImageFunction(image, context.Rip)) {
            if (PushesMachineFrame(image, function)) return false;
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, const_cast<RUNTIME_FUNCTION*>(function), &context, &handlerData, &establisher, nullptr);
            if (context.Rsp <= rsp) return false;
        } else {
            const auto caller = *reinterpret_cast<const DWORD64*>(rsp);
            if (!ReturnSite(caller)) return ScanForGuestReturn(rsp, at);
            context.Rip = caller;
            context.Rsp += sizeof(DWORD64);
        }
    }
    return false;
}

bool GuestReturn(CONTEXT context, DWORD64& at, DWORD64& unknown) {
    void* buffer[5]{};
    if (__builtin_setjmp(buffer) != 0) {
        UnwindGuard::Set(nullptr);
        return false;
    }
    UnwindGuard::Set(buffer);
    const bool found = UnwindToGuest(context, at, unknown);
    UnwindGuard::Set(nullptr);
    return found;
}

constexpr DWORD ReservedThread = 0xffffffffu;
constexpr DWORD64 ReturnBreakBits = 0xf0003ull;

constexpr DWORD64 FaultReturn = 0;

struct ReturnBreak {
    std::atomic<DWORD> thread{0};
    std::atomic<DWORD64> at{0};
    std::atomic<QueuedDelivery*> queued{nullptr};
};

std::atomic<bool>& ReturnBreaksInstalled() {
    static std::atomic<bool> installed{false};
    return installed;
}

std::array<ReturnBreak, 256>& ReturnBreaks() {
    static std::array<ReturnBreak, 256> breaks;
    return breaks;
}

struct ArmedBreak {
    std::atomic<DWORD64> at{0};
    std::atomic<DWORD> thread{0};
};

std::array<ArmedBreak, 256>& ArmedBreaks() {
    static std::array<ArmedBreak, 256> armed;
    return armed;
}

std::atomic<std::size_t>& ArmedCount() {
    static std::atomic<std::size_t> count{0};
    return count;
}

void NoteArmedBreak(DWORD thread, DWORD64 at) {
    auto& slot = ArmedBreaks()[ArmedCount().fetch_add(1, std::memory_order_relaxed) % ArmedBreaks().size()];
    slot.at.store(0, std::memory_order_release);
    slot.thread.store(thread, std::memory_order_release);
    slot.at.store(at, std::memory_order_release);
}

bool ArmedOnThread(DWORD thread, DWORD64 at) {
    if (at == 0) return false;
    for (const auto& armed : ArmedBreaks()) {
        if (armed.at.load(std::memory_order_acquire) != at) continue;
        const DWORD owner = armed.thread.load(std::memory_order_acquire);
        if (owner == thread && armed.at.load(std::memory_order_acquire) == at) return true;
    }
    return false;
}

bool DisarmedReturnBreak(const EXCEPTION_POINTERS& info) {
    const auto& context = *info.ContextRecord;
    constexpr DWORD TrapFlag = 0x100u;
    constexpr DWORD64 BreakpointHits = 0xfu;
    constexpr DWORD64 EnabledBreakpoints = 0xffu;
    if ((context.EFlags & TrapFlag) != 0) return false;
    if ((context.ContextFlags & CONTEXT_DEBUG_REGISTERS) == CONTEXT_DEBUG_REGISTERS && ((context.Dr6 & BreakpointHits) != 0 || (context.Dr7 & EnabledBreakpoints) != 0)) return false;
    const auto at = reinterpret_cast<DWORD64>(info.ExceptionRecord->ExceptionAddress);
    return at == context.Rip && ArmedOnThread(GetCurrentThreadId(), at);
}

QueuedDelivery* ClaimReturnBreak(ReturnBreak& entry, QueuedDelivery* queued) {
    if (queued == nullptr) return nullptr;
    auto* expected = queued;
    if (!entry.queued.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) return nullptr;
    return queued;
}

QueuedDelivery* ClaimOwnReturn(ReturnBreak& entry, DWORD self) {
    auto* queued = ClaimReturnBreak(entry, entry.queued.load(std::memory_order_acquire));
    if (queued == nullptr || queued->target == self) return queued;
    ReleaseQueued(queued);
    return nullptr;
}

[[noreturn]] void ReturnBreakEntry(QueuedDelivery* queued) {
    CONTEXT context = queued->context;
    const auto handler = queued->handler;
    const int signum = queued->signum;
    ReleaseQueued(queued);
    DeliverRaise(handler, signum, context);
    Aps5RedirectedExit(&context, nullptr, RtlRestoreContext);
}

void ClearReturnBreak(CONTEXT& context) {
    context.Dr0 = 0;
    context.Dr6 = 0;
    context.Dr7 &= ~ReturnBreakBits;
    context.ContextFlags |= CONTEXT_DEBUG_REGISTERS;
}

LONG CALLBACK ReturnBreakHandler(EXCEPTION_POINTERS* info) {
    if (GuestArena::GuestArenaRecoverRead_nid_no_patch(info)) return EXCEPTION_CONTINUE_EXECUTION;
    auto* context = info->ContextRecord;
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && UnwindGuard::Get() != nullptr) {
        context->Rsp = (context->Rsp & ~static_cast<DWORD64>(15)) - 8;
        context->Rip = reinterpret_cast<DWORD64>(&UnwindRecovery);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    if ((context->Dr6 & 1u) == 0) return DisarmedReturnBreak(*info) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
    const DWORD64 at = context->Dr0;
    const DWORD self = GetCurrentThreadId();
    QueuedDelivery* queued = nullptr;
    for (auto& entry : ReturnBreaks()) {
        if (entry.thread.load(std::memory_order_acquire) != self || entry.at.load(std::memory_order_acquire) != at) continue;
        queued = ClaimOwnReturn(entry, self);
        if (queued != nullptr) break;
    }
    if (queued == nullptr && !ArmedOnThread(self, at)) return EXCEPTION_CONTINUE_SEARCH;
    ClearReturnBreak(*context);
    if (queued == nullptr) return EXCEPTION_CONTINUE_EXECUTION;
    if (context->Rip == at && !queued->taken.exchange(true, std::memory_order_acq_rel)) {
        auto& stored = queued->context;
        std::memcpy(&stored, context, sizeof(CONTEXT));
        stored.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
        stored.Dr0 = stored.Dr1 = stored.Dr2 = stored.Dr3 = stored.Dr6 = stored.Dr7 = 0;
        context->Rsp = ((context->Rsp - RedZone - 64) & ~static_cast<DWORD64>(15)) - 8;
        context->Rip = reinterpret_cast<DWORD64>(&ReturnBreakEntry);
        context->Rcx = reinterpret_cast<DWORD64>(queued);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    ReleaseQueued(queued);
    return EXCEPTION_CONTINUE_EXECUTION;
}

LONG CALLBACK FaultReturnHandler(EXCEPTION_POINTERS* info);

bool InstallReturnBreaks() {
    static const bool installed = [] {
        const bool added = AddVectoredExceptionHandler(1, ReturnBreakHandler) != nullptr && AddVectoredContinueHandler(1, FaultReturnHandler) != nullptr;
        ReturnBreaksInstalled().store(added, std::memory_order_release);
        return added;
    }();
    return installed;
}

bool SetReturnBreak(HANDLE native, DWORD64 at, bool armed) {
    CONTEXT debug{};
    debug.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(native, &debug)) return false;
    if (!armed && debug.Dr0 != at) return true;
    debug.Dr0 = armed ? at : 0;
    debug.Dr7 = (debug.Dr7 & ~ReturnBreakBits) | (armed ? 1ull : 0ull);
    debug.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    return SetThreadContext(native, &debug) != 0;
}

struct ReturnArm {
    ReturnBreak* entry = nullptr;
    QueuedDelivery* queued = nullptr;
    DWORD64 at = 0;
};

void RetireReturnBreak(HANDLE native, ReturnArm& arm, bool suspended) {
    if (auto* queued = ClaimReturnBreak(*arm.entry, arm.queued)) {
        if (arm.at != FaultReturn && suspended && !Exited(native)) static_cast<void>(SetReturnBreak(native, arm.at, false));
        ReleaseQueued(queued);
    }
    arm.entry->thread.store(0, std::memory_order_release);
    arm = {};
}

void ArmReturnBreak(HANDLE native, const CONTEXT& context, QueuedDelivery* queued, ReturnArm& arm, DWORD64& unknown, bool faulting) {
    if (!ReturnBreaksInstalled().load(std::memory_order_acquire) || queued == nullptr) return;
    DWORD64 at = FaultReturn;
    if (faulting || !GuestReturn(context, at, unknown)) {
        if (arm.entry != nullptr) return;
        at = FaultReturn;
    }
    if (arm.entry != nullptr && arm.at == at) return;
    if (arm.entry != nullptr) {
        RetireReturnBreak(native, arm, true);
    }
    const DWORD thread = GetThreadId(native);
    for (auto& entry : ReturnBreaks()) {
        DWORD expected = 0;
        if (!entry.thread.compare_exchange_strong(expected, ReservedThread, std::memory_order_acq_rel)) continue;
        entry.at.store(at, std::memory_order_relaxed);
        entry.queued.store(queued, std::memory_order_release);
        queued->references.fetch_add(1, std::memory_order_relaxed);
        entry.thread.store(thread, std::memory_order_release);
        if (at != FaultReturn) NoteArmedBreak(thread, at);
        if (at != FaultReturn && !SetReturnBreak(native, at, true)) {
            ReleaseQueued(ClaimReturnBreak(entry, queued));
            entry.thread.store(0, std::memory_order_release);
            return;
        }
        arm = {&entry, queued, at};
        return;
    }
}

void DisarmReturnBreak(HANDLE native, ReturnArm& arm) {
    if (arm.entry == nullptr) return;
    std::lock_guard exclusive(SuspensionLock());
    const bool suspended = SuspendThread(native) != static_cast<DWORD>(-1);
    RetireReturnBreak(native, arm, suspended);
    if (suspended) ResumeThread(native);
}

Attempt TryDeliver(Pthread thread, HANDLE native, GuestExceptionHandler handler, int signum, QueuedDelivery*& queued, ReturnArm* arm = nullptr) {
    alignas(16) Delivery delivery{handler, signum, {}, {}, SaveVectors ? 1u : 0u};
    FreeRetiredDeliveries();
    if (queued == nullptr) queued = new QueuedDelivery{handler, signum, thread, GetThreadId(native)};
    UnwindGuard::Set(nullptr);
    if (const DWORD64 image = UnclassifiedFaultImage().exchange(0, std::memory_order_acq_rel); image != 0) static_cast<void>(ClassifyImage(image));
    const auto contextDeadline = std::chrono::steady_clock::now() + RetryLimit;
    for (;;) {
        std::unique_lock exclusive(SuspensionLock());
        const LONG suspended = SuspendTarget(native);
        if (suspended == ThreadIsTerminating) return Attempt::Exited;
        if (suspended < 0) {
            if (Exited(native)) return Attempt::Exited;
            throw std::runtime_error("sceKernelRaiseException: cannot suspend the target thread");
        }
        if (Exited(native)) {
            ResumeThread(native);
            return Attempt::Exited;
        }
        if (queued != nullptr && queued->taken.load(std::memory_order_acquire)) {
            ResumeThread(native);
            return Attempt::Delivered;
        }
        delivery.context.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS | CONTEXT_EXCEPTION_REQUEST;
        if (!GetThreadContext(native, &delivery.context)) {
            ResumeThread(native);
            exclusive.unlock();
            if (std::chrono::steady_clock::now() >= contextDeadline) throw std::runtime_error("sceKernelRaiseException: cannot read the target thread context");
            SwitchToThread();
            continue;
        }
        const bool replaced = KernelReplacesContext(delivery.context);
        delivery.context.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
        if (thread->_finished.load(std::memory_order_acquire)) {
            ResumeThread(native);
            return Attempt::Host;
        }
        if (thread->waitCount.load(std::memory_order_seq_cst) > 0) {
            const bool accepted = QueueWaitingDelivery(native, queued);
            ResumeThread(native);
            if (!accepted) throw std::runtime_error("sceKernelRaiseException: cannot queue delivery to the waiting thread");
            ThreadCancel::WakeIoDelivery(thread);
            return Attempt::Host;
        }
        const bool restoring = RestoringContext(delivery.context.Rip);
        DWORD64 image = 0;
        const auto running = restoring ? CodeKind::Host : RunningCode(delivery.context.Rip, image);
        if (running == CodeKind::Guest && (replaced || (arm != nullptr && arm->entry != nullptr && delivery.context.Rip == arm->at) || ArmedOnThread(GetThreadId(native), delivery.context.Rip))) {
            DWORD64 unknown = 0;
            if (arm != nullptr && replaced) ArmReturnBreak(native, delivery.context, queued, *arm, unknown, true);
            ResumeThread(native);
            return Attempt::Host;
        }
        if (running == CodeKind::Guest) {
            if (queued != nullptr && queued->taken.exchange(true, std::memory_order_acq_rel)) {
                ResumeThread(native);
                return Attempt::Delivered;
            }
            Redirect(native, delivery);
            return Attempt::Delivered;
        }
        bool postAfterResume = false;
        if (running == CodeKind::Host) {
            postAfterResume = !queued->posted.exchange(true, std::memory_order_acq_rel);
            if (postAfterResume) queued->references.fetch_add(1, std::memory_order_acq_rel);
        }
        DWORD64 unknown = 0;
        if (arm != nullptr && running == CodeKind::Host) ArmReturnBreak(native, delivery.context, queued, *arm, unknown, restoring);
        ResumeThread(native);
        exclusive.unlock();
        if (postAfterResume) TimedWait::QueueForDeliveryDrain(GetThreadId(native), &thread->_finished, &DeferredWaitingEntry, queued);
        if (running == CodeKind::Unknown) {
            static_cast<void>(ClassifyImage(image));
            continue;
        }
        if (unknown != 0) {
            static_cast<void>(ClassifyImage(unknown));
            continue;
        }
        return restoring ? Attempt::Restoring : Attempt::Host;
    }
}

struct PendingRaise {
    std::shared_ptr<PthreadPrivate> thread;
    HANDLE native;
    GuestExceptionHandler handler;
    int signum;
    QueuedDelivery* queued;
    ReturnArm arm{};
};

class RaiseDeliverer {
public:
    void Add(const PendingRaise& raise) {
        {
            std::lock_guard lock(mutex);
            if (!started) {
                std::thread([this] { run(); }).detach();
                started = true;
            }
            pending.push_back(raise);
        }
        wake.notify_one();
    }

private:
    void run() {
        std::vector<PendingRaise> sweep;
        unsigned idleSweeps = 0;
        for (;;) {
            {
                std::unique_lock lock(mutex);
                if (sweep.empty()) {
                    wake.wait(lock, [this] { return !pending.empty(); });
                    idleSweeps = 0;
                }
                sweep.insert(sweep.end(), pending.begin(), pending.end());
                pending.clear();
            }
            std::vector<PendingRaise> kept;
            for (auto& raise : sweep) {
                if (std::any_of(kept.begin(), kept.end(), [&raise](const PendingRaise& earlier) { return earlier.thread == raise.thread; })) {
                    kept.push_back(raise);
                    continue;
                }
                Attempt attempt;
                try {
                    attempt = TryDeliver(raise.thread.get(), raise.native, raise.handler, raise.signum, raise.queued, &raise.arm);
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "[exception] signal 0x%x: %s\n", raise.signum, error.what());
                    std::abort();
                }
                if (attempt == Attempt::Host || attempt == Attempt::Restoring) {
                    kept.push_back(raise);
                    continue;
                }
                DisarmReturnBreak(raise.native, raise.arm);
                SettleQueued(raise.queued);
                ReleaseQueued(raise.queued);
                CloseHandle(raise.native);
            }
            sweep = std::move(kept);
            if (sweep.empty()) continue;
            const bool armed = std::all_of(sweep.begin(), sweep.end(), [](const PendingRaise& raise) { return raise.arm.entry != nullptr && raise.arm.at != FaultReturn; });
            if (!armed && ++idleSweeps < 64) SwitchToThread();
            else Sleep(1);
        }
    }

    std::mutex mutex;
    std::condition_variable wake;
    std::vector<PendingRaise> pending;
    bool started = false;
};

RaiseDeliverer& Deliverer() {
    static auto& deliverer = *new RaiseDeliverer();
    return deliverer;
}

class RaiseAttempts {
public:
    explicit RaiseAttempts(HANDLE target) : native(target) {}
    ~RaiseAttempts() {
        if (owned != nullptr) CloseHandle(owned);
        if (queued == nullptr) return;
        DisarmReturnBreak(native, arm);
        SettleQueued(queued);
        ReleaseQueued(queued);
    }
    RaiseAttempts(const RaiseAttempts&) = delete;
    RaiseAttempts& operator=(const RaiseAttempts&) = delete;
    void HandOver() {
        owned = nullptr;
        queued = nullptr;
    }

    HANDLE native;
    HANDLE owned = nullptr;
    QueuedDelivery* queued = nullptr;
    ReturnArm arm;
};

void RaiseOnSelf(GuestExceptionHandler handler, int signum) {
    CONTEXT context{};
    RtlCaptureContext(&context);
    DeliverRaise(handler, signum, context);
}

class RestoringLimit {
public:
    explicit RestoringLimit(HANDLE target) : native(target), usedBefore(Used()) {}
    bool Reached() const {
        constexpr double RequiredShare = 0.1;
        const double limits = std::chrono::duration<double>(std::chrono::steady_clock::now() - start) / std::chrono::duration<double>(RetryLimit);
        return limits >= 1 && static_cast<double>(Used() - usedBefore) * limits >= static_cast<double>(__rdtsc() - ticksBefore) * RequiredShare;
    }

private:
    ULONG64 Used() const {
        ULONG64 cycles = 0;
        if (!QueryThreadCycleTime(native, &cycles)) throw std::runtime_error("sceKernelRaiseException: cannot read the target thread's CPU time");
        return cycles;
    }

    HANDLE native;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::uint64_t ticksBefore = __rdtsc();
    ULONG64 usedBefore;
};

bool RaiseOn(const std::shared_ptr<PthreadPrivate>& thread, GuestExceptionHandler handler, int signum) {
    const auto native = static_cast<HANDLE>(thread->nativeHandle);
    std::optional<RestoringLimit> limit;
    UnwindGuard::Set(nullptr);
    static_cast<void>(InstallReturnBreaks());
    static_cast<void>(RestoringContext(0));
    static_cast<void>(ClassifyImage(ExecutableBase()));
    static_cast<void>(UnclassifiedFaultImage());
    static_cast<void>(Images());
    RaiseAttempts raise(native);
    for (;;) {
        const auto attempt = TryDeliver(thread.get(), native, handler, signum, raise.queued, &raise.arm);
        if (attempt == Attempt::Delivered || attempt == Attempt::Exited) return attempt == Attempt::Delivered;
        if (attempt == Attempt::Restoring && !limit) limit.emplace(native);
        if (attempt == Attempt::Restoring && limit->Reached()) {
            if (raise.queued->taken.exchange(true, std::memory_order_acq_rel)) return true;
            throw std::runtime_error("sceKernelRaiseException: the target thread stayed inside NtContinue for 1 s");
        }
        if (attempt == Attempt::Host) {
            if (!DuplicateHandle(GetCurrentProcess(), native, GetCurrentProcess(), &raise.owned, 0, FALSE, DUPLICATE_SAME_ACCESS))
                throw std::runtime_error("sceKernelRaiseException: cannot keep the target thread for a later delivery");
            Deliverer().Add({thread, raise.owned, handler, signum, raise.queued, raise.arm});
            raise.HandOver();
            return true;
        }
        SwitchToThread();
    }
}

constexpr DWORD FloatMultipleFaults = 0xc00002b4;
constexpr DWORD FloatMultipleTraps = 0xc00002b5;
constexpr ULONG_PTR AccessExecute = 8;
constexpr std::uint32_t MxcsrFlags = 0x3f;
constexpr int MxcsrMaskShift = 7;

struct PendingFault {
    GuestExceptionHandler handler;
    bool raised;
    bool siginfo;
    int signum;
    std::int32_t code;
    Trap trap;
    CONTEXT context;
};

struct PendingFaultSlot {
    std::atomic<DWORD> thread{0};
    PendingFault fault;
};

constinit std::array<PendingFaultSlot, 64> pendingFaults{};

PendingFaultSlot* OwnPendingFault() {
    const DWORD self = GetCurrentThreadId();
    for (auto& slot : pendingFaults)
        if (slot.thread.load(std::memory_order_acquire) == self) return &slot;
    return nullptr;
}

PendingFaultSlot* ClaimPendingFault() {
    const DWORD self = GetCurrentThreadId();
    for (auto& slot : pendingFaults) {
        DWORD expected = 0;
        if (slot.thread.compare_exchange_strong(expected, self, std::memory_order_acq_rel)) return &slot;
    }
    return nullptr;
}

void ReleasePendingFault(PendingFaultSlot& slot) {
    slot.thread.store(0, std::memory_order_release);
}

std::int32_t SegvCode(ULONG_PTR address) {
    MEMORY_BASIC_INFORMATION info{};
    return (VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT) || FileMappingPastEnd(address) ? 2 : 1;
}

bool Committed(ULONG_PTR address) {
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) == sizeof(info) && info.State == MEM_COMMIT && (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
}

std::uint32_t FloatingPointTrap(const CONTEXT& context) {
    const std::uint32_t mxcsr = context.MxCsr;
    return (mxcsr & MxcsrFlags & ~(mxcsr >> MxcsrMaskShift)) != 0 ? TrapSimd : TrapArithmetic;
}

bool Classify(const EXCEPTION_RECORD& record, const CONTEXT& context, Fault& fault) {
    switch (record.ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: {
        if (record.NumberParameters < 2) return false;
        const ULONG_PTR access = record.ExceptionInformation[0];
        const ULONG_PTR address = record.ExceptionInformation[1];
        if (address == ~static_cast<ULONG_PTR>(0)) {
            fault = {SignalBus, {TrapProtection, 0, 0}};
            return true;
        }
        std::uint64_t error = PageUser;
        if (access == 1) error |= PageWrite;
        if (access == AccessExecute) error |= PageFetch;
        if (Committed(address)) error |= PageProtection;
        fault = {SignalSegmentation, {TrapPage, address, error}};
        return true;
    }
    case EXCEPTION_ILLEGAL_INSTRUCTION:
        fault = {SignalIllegal, {TrapPrivilegedInstruction, 0, 0}};
        return true;
    case EXCEPTION_PRIV_INSTRUCTION:
        fault = {SignalBus, {TrapProtection, 0, 0}};
        return true;
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
        fault = {SignalFloatingPoint, {TrapDivide, 0, 0}};
        return true;
    case EXCEPTION_DATATYPE_MISALIGNMENT:
        fault = {SignalBus, {TrapAlignment, 0, 0}};
        return true;
    case EXCEPTION_FLT_DENORMAL_OPERAND:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_INEXACT_RESULT:
    case EXCEPTION_FLT_INVALID_OPERATION:
    case EXCEPTION_FLT_OVERFLOW:
    case EXCEPTION_FLT_STACK_CHECK:
    case EXCEPTION_FLT_UNDERFLOW:
    case FloatMultipleFaults:
    case FloatMultipleTraps:
        fault = {SignalFloatingPoint, {FloatingPointTrap(context), 0, 0}};
        return true;
    default:
        return false;
    }
}

bool GuestCode(DWORD64 rip) {
    if (GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(rip), 1)) return true;
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(reinterpret_cast<const void*>(rip), &info, sizeof(info)) != sizeof(info) || info.Type != MEM_IMAGE) return false;
    const auto* image = static_cast<const unsigned char*>(info.AllocationBase);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    const DWORD64 rva = rip - reinterpret_cast<DWORD64>(image);
    bool relinked = false;
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sections[i].Name, ".elf", 4) != 0) continue;
        relinked = true;
        if (rva >= sections[i].VirtualAddress && rva < static_cast<DWORD64>(sections[i].VirtualAddress) + sections[i].Misc.VirtualSize) return true;
    }
    return !relinked && info.AllocationBase == GetModuleHandleW(nullptr);
}

void EnterPendingFault(PendingFault& pending, CONTEXT& context) {
    std::memcpy(&pending.context, &context, sizeof(CONTEXT));
    pending.context.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
    context.Rsp = (context.Rsp - RedZone) & ~static_cast<DWORD64>(15);
    context.Rip = reinterpret_cast<DWORD64>(&Aps5FaultEntryStub);
}

bool DeliverHostFault(void* exceptionPointers) noexcept {
    auto& info = *static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
    auto& context = *info.ContextRecord;
    Fault fault{};
    if (!Classify(*info.ExceptionRecord, context, fault)) return false;
    const auto handler = Handler(fault.signum);
    const bool siginfo = handler == nullptr && SiginfoFault(fault);
    if ((handler == nullptr && !siginfo) || !GuestCode(context.Rip)) return false;
    if (OwnPendingFault() != nullptr) return false;
    auto* slot = ClaimPendingFault();
    for (; slot == nullptr; slot = ClaimPendingFault()) SwitchToThread();
    auto& pending = slot->fault;
    pending.handler = handler;
    pending.raised = false;
    pending.siginfo = siginfo;
    pending.signum = fault.signum;
    pending.code = siginfo && fault.signum == SignalSegmentation && fault.trap.number == TrapPage ? SegvCode(fault.trap.address) : 0;
    pending.trap = fault.trap;
    EnterPendingFault(pending, context);
    return true;
}

LONG CALLBACK FaultReturnHandler(EXCEPTION_POINTERS* info) {
    constexpr DWORD TrapFlag = 0x100u;
    auto& context = *info->ContextRecord;
    const DWORD self = GetCurrentThreadId();
    for (auto& entry : ReturnBreaks()) {
        if (entry.thread.load(std::memory_order_acquire) != self) continue;
        if ((context.EFlags & TrapFlag) != 0) break;
        DWORD64 image = 0;
        const auto kind = CachedCodeKind(context.Rip, image);
        if (kind == CodeKind::Unknown) UnclassifiedFaultImage().store(image, std::memory_order_release);
        if (kind != CodeKind::Guest) break;
        if (OwnPendingFault() != nullptr) break;
        auto* slot = ClaimPendingFault();
        if (slot == nullptr) break;
        auto& pending = slot->fault;
        auto* queued = ClaimOwnReturn(entry, self);
        if (queued == nullptr) {
            ReleasePendingFault(*slot);
            continue;
        }
        if (entry.at.load(std::memory_order_acquire) != FaultReturn) ClearReturnBreak(context);
        const bool claimed = !queued->taken.exchange(true, std::memory_order_acq_rel);
        if (claimed) {
            pending.handler = queued->handler;
            pending.raised = true;
            pending.siginfo = false;
            pending.signum = queued->signum;
            pending.code = 0;
            pending.trap = {};
            EnterPendingFault(pending, context);
        } else {
            ReleasePendingFault(*slot);
        }
        ReleaseQueued(queued);
        if (claimed) break;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

[[noreturn]] void FaultEntry(const void* vectors) {
    auto& slot = *OwnPendingFault();
    const PendingFault pending = slot.fault;
    ReleasePendingFault(slot);
    CONTEXT context = pending.context;
    if (pending.raised) DeliverRaise(pending.handler, pending.signum, context);
    else Deliver(pending.handler, pending.signum, context, pending.trap, pending.siginfo, pending.code);
    Aps5RedirectedExit(&context, SaveVectors ? vectors : nullptr, RtlRestoreContext);
}

void InstallFaultDelivery() {
    static const bool installed = [] {
        LibcSetHostFaultHandler_nid_no_patch(DeliverHostFault);
        return true;
    }();
    (void)installed;
}
#else
constexpr int HostSignal = SIGUSR1;
constexpr std::size_t FxsaveRegisterBytes = 416;

#ifdef __APPLE__
using HostFloatState = decltype(std::declval<mcontext_t>()->__fs);

constexpr std::size_t FxsaveImageOffset = offsetof(HostFloatState, __fpu_fcw);
static_assert(offsetof(HostFloatState, __fpu_mxcsr) - FxsaveImageOffset == 24 && offsetof(HostFloatState, __fpu_xmm0) - FxsaveImageOffset == 160
    && offsetof(HostFloatState, __fpu_xmm15) + 16 - FxsaveImageOffset == FxsaveRegisterBytes, "the Darwin float state is not an FXSAVE image");
constexpr std::size_t FxsaveImageBytes = 512;

void FromHost(const mcontext_t& host, GuestMcontext& m) {
    const auto& g = host->__ss;
    m.rdi = g.__rdi;
    m.rsi = g.__rsi;
    m.rdx = g.__rdx;
    m.rcx = g.__rcx;
    m.r8 = g.__r8;
    m.r9 = g.__r9;
    m.rax = g.__rax;
    m.rbx = g.__rbx;
    m.rbp = g.__rbp;
    m.r10 = g.__r10;
    m.r11 = g.__r11;
    m.r12 = g.__r12;
    m.r13 = g.__r13;
    m.r14 = g.__r14;
    m.r15 = g.__r15;
    m.rip = g.__rip;
    m.rsp = g.__rsp;
    m.rflags = g.__rflags;
    m.cs = g.__cs & 0xffffu;
    m.ss = 0;
    m.len = sizeof(GuestMcontext);
    static_assert(FxsaveImageBytes <= sizeof(m.fpstate));
    std::memcpy(m.fpstate, reinterpret_cast<const unsigned char*>(&host->__fs) + FxsaveImageOffset, FxsaveImageBytes);
}

void ToHost(const GuestMcontext& m, mcontext_t& host) {
    auto& g = host->__ss;
    g.__rdi = m.rdi;
    g.__rsi = m.rsi;
    g.__rdx = m.rdx;
    g.__rcx = m.rcx;
    g.__r8 = m.r8;
    g.__r9 = m.r9;
    g.__rax = m.rax;
    g.__rbx = m.rbx;
    g.__rbp = m.rbp;
    g.__r10 = m.r10;
    g.__r11 = m.r11;
    g.__r12 = m.r12;
    g.__r13 = m.r13;
    g.__r14 = m.r14;
    g.__r15 = m.r15;
    g.__rip = m.rip;
    g.__rsp = m.rsp;
    g.__rflags = m.rflags;
    std::memcpy(reinterpret_cast<unsigned char*>(&host->__fs) + FxsaveImageOffset, m.fpstate, FxsaveRegisterBytes);
}
#else
void FromHost(const mcontext_t& host, GuestMcontext& m) {
    const auto* g = host.gregs;
    m.rdi = g[REG_RDI];
    m.rsi = g[REG_RSI];
    m.rdx = g[REG_RDX];
    m.rcx = g[REG_RCX];
    m.r8 = g[REG_R8];
    m.r9 = g[REG_R9];
    m.rax = g[REG_RAX];
    m.rbx = g[REG_RBX];
    m.rbp = g[REG_RBP];
    m.r10 = g[REG_R10];
    m.r11 = g[REG_R11];
    m.r12 = g[REG_R12];
    m.r13 = g[REG_R13];
    m.r14 = g[REG_R14];
    m.r15 = g[REG_R15];
    m.rip = g[REG_RIP];
    m.rsp = g[REG_RSP];
    m.rflags = g[REG_EFL];
    m.cs = static_cast<std::uint64_t>(g[REG_CSGSFS]) & 0xffffu;
    m.ss = static_cast<std::uint64_t>(g[REG_CSGSFS]) >> 48;
    m.len = sizeof(GuestMcontext);
    static_assert(sizeof(*host.fpregs) <= sizeof(m.fpstate) && FxsaveRegisterBytes <= sizeof(*host.fpregs));
    if (host.fpregs != nullptr) std::memcpy(m.fpstate, host.fpregs, sizeof(*host.fpregs));
}

void ToHost(const GuestMcontext& m, mcontext_t& host) {
    auto* g = host.gregs;
    g[REG_RDI] = static_cast<greg_t>(m.rdi);
    g[REG_RSI] = static_cast<greg_t>(m.rsi);
    g[REG_RDX] = static_cast<greg_t>(m.rdx);
    g[REG_RCX] = static_cast<greg_t>(m.rcx);
    g[REG_R8] = static_cast<greg_t>(m.r8);
    g[REG_R9] = static_cast<greg_t>(m.r9);
    g[REG_RAX] = static_cast<greg_t>(m.rax);
    g[REG_RBX] = static_cast<greg_t>(m.rbx);
    g[REG_RBP] = static_cast<greg_t>(m.rbp);
    g[REG_R10] = static_cast<greg_t>(m.r10);
    g[REG_R11] = static_cast<greg_t>(m.r11);
    g[REG_R12] = static_cast<greg_t>(m.r12);
    g[REG_R13] = static_cast<greg_t>(m.r13);
    g[REG_R14] = static_cast<greg_t>(m.r14);
    g[REG_R15] = static_cast<greg_t>(m.r15);
    g[REG_RIP] = static_cast<greg_t>(m.rip);
    g[REG_RSP] = static_cast<greg_t>(m.rsp);
    g[REG_EFL] = static_cast<greg_t>(m.rflags);
    if (host.fpregs != nullptr) std::memcpy(host.fpregs, m.fpstate, FxsaveRegisterBytes);
}
#endif

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }
    PreservedErrno(const PreservedErrno&) = delete;
    PreservedErrno& operator=(const PreservedErrno&) = delete;

private:
    int saved;
};

void Deliver(int signum, siginfo_t*, void* context) {
    const PreservedErrno preserved;
    if (ThreadCancel::DeferIoSignal(signum)) return;
    if (TimedWait::DeferDelivery(signum)) return;
    if (HoldBlockedDelivery(RaisedSignal)) return;
    const auto handler = Handler(RaisedSignal);
    if (handler == nullptr) {
        static constexpr char message[] = "sceKernelRaiseException: the handler was removed before the signal was delivered\n";
        const auto written = write(STDERR_FILENO, message, sizeof(message) - 1);
        (void)written;
        std::abort();
    }
    auto& host = static_cast<ucontext_t*>(context)->uc_mcontext;
    GuestUcontext ucontext{};
    FromHost(host, ucontext.mcontext);
    const std::uint64_t interruptedRip = ucontext.mcontext.rip;
    const std::uint64_t interruptedRsp = ucontext.mcontext.rsp;
    {
        TimedWait::SuspendSafeWaitHidden hidden;
        CallHandler(handler, RaisedSignal, ucontext);
        hidden.ResumeAt(interruptedRip, interruptedRsp, ucontext.mcontext.rip, ucontext.mcontext.rsp);
    }
    ToHost(ucontext.mcontext, host);
}

#ifdef __linux__
constexpr std::array<int, 4> FaultSignals{SIGSEGV, SIGBUS, SIGILL, SIGFPE};
constexpr std::size_t BusFaultIndex = 1;
static_assert(FaultSignals[BusFaultIndex] == SIGBUS);
constexpr greg_t VectorDivide = 0;
constexpr greg_t VectorInvalidOpcode = 6;
constexpr greg_t VectorSegmentNotPresent = 11;
constexpr greg_t VectorStack = 12;
constexpr greg_t VectorProtection = 13;
constexpr greg_t VectorPage = 14;
constexpr greg_t VectorFloatingPoint = 16;
constexpr greg_t VectorAlignment = 17;
constexpr greg_t VectorSimd = 19;
constexpr std::string_view GuestModuleSuffix = ".guest.prx";

std::array<struct sigaction, FaultSignals.size()> previousFaultActions{};

bool Classify(int hostSignal, const mcontext_t& host, Fault& fault) {
    const auto* g = host.gregs;
    const auto error = static_cast<std::uint64_t>(g[REG_ERR]);
    switch (g[REG_TRAPNO]) {
    case VectorDivide:
        fault = {SignalFloatingPoint, {TrapDivide, 0, 0}};
        return hostSignal == SIGFPE;
    case VectorInvalidOpcode:
        fault = {SignalIllegal, {TrapPrivilegedInstruction, 0, 0}};
        return hostSignal == SIGILL;
    case VectorSegmentNotPresent:
        fault = {SignalBus, {TrapSegmentNotPresent, 0, error}};
        return true;
    case VectorStack:
        fault = {SignalBus, {TrapStack, 0, error}};
        return true;
    case VectorProtection:
        fault = {SignalBus, {TrapProtection, 0, error}};
        return true;
    case VectorPage:
        fault = {hostSignal == SIGBUS ? SignalBus : SignalSegmentation, {TrapPage, static_cast<std::uint64_t>(g[REG_CR2]), error}};
        return hostSignal == SIGSEGV || hostSignal == SIGBUS;
    case VectorFloatingPoint:
        fault = {SignalFloatingPoint, {TrapArithmetic, 0, 0}};
        return hostSignal == SIGFPE;
    case VectorAlignment:
        fault = {SignalBus, {TrapAlignment, 0, error}};
        return true;
    case VectorSimd:
        fault = {SignalFloatingPoint, {TrapSimd, 0, 0}};
        return hostSignal == SIGFPE;
    default:
        return false;
    }
}

bool GuestCode(std::uintptr_t rip) {
    if (GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(rip), 1)) return true;
#ifdef LIBKERNEL_EXCEPTION_FIND_OBJECT
    dl_find_object object{};
    if (_dl_find_object(reinterpret_cast<void*>(rip), &object) != 0) return false;
    const link_map* native = object.dlfo_link_map;
#else
    Dl_info symbol{};
    link_map* native = nullptr;
    if (!dladdr1(reinterpret_cast<const void*>(rip), &symbol, reinterpret_cast<void**>(&native), RTLD_DL_LINKMAP)) return false;
#endif
    if (!native) return false;
    const std::string_view name = native->l_name ? native->l_name : "";
    return name.empty() || name.ends_with(GuestModuleSuffix);
}

void ChainFault(int hostSignal, siginfo_t* info, void* context) {
    for (std::size_t i = 0; i < FaultSignals.size(); ++i) {
        if (FaultSignals[i] != hostSignal) continue;
        const auto& previous = previousFaultActions[i];
        if ((previous.sa_flags & SA_SIGINFO) != 0 && previous.sa_sigaction != nullptr) {
            previous.sa_sigaction(hostSignal, info, context);
            return;
        }
        if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr) {
            previous.sa_handler(hostSignal);
            return;
        }
        if (info->si_code <= 0 && previous.sa_handler == SIG_IGN) return;
    }
    ::signal(hostSignal, SIG_DFL);
    if (info->si_code <= 0) ::raise(hostSignal);
}

bool RunSegmentationAction(const siginfo_t& busFault, void* context) {
    struct sigaction action{};
    if (sigaction(SIGSEGV, nullptr, &action) != 0 || action.sa_handler == SIG_DFL || action.sa_handler == SIG_IGN) return false;
    siginfo_t info = busFault;
    info.si_signo = SIGSEGV;
    info.si_code = SEGV_ACCERR;
    if ((action.sa_flags & SA_SIGINFO) != 0) action.sa_sigaction(SIGSEGV, &info, context);
    else action.sa_handler(SIGSEGV);
    return true;
}

void DeliverFault(int hostSignal, siginfo_t* info, void* context) {
    const PreservedErrno preserved;
    if (hostSignal == SIGILL && LibcTryEmulateMonitorx_nid_no_patch(info, context)) return;
    auto& host = static_cast<ucontext_t*>(context)->uc_mcontext;
    Fault fault{};
    const bool deliverable = info->si_code > 0 && Classify(hostSignal, host, fault);
    if (deliverable && fault.trap.number == TrapPage && GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(fault.trap.address, hostSignal == SIGSEGV && (fault.trap.error & 2) != 0)) return;
    const bool pastObject = deliverable && hostSignal == SIGBUS && info->si_code == BUS_ADRERR && fault.trap.number == TrapPage;
    if (pastObject) fault.signum = SignalSegmentation;
    const auto handler = deliverable ? Handler(fault.signum) : nullptr;
    const bool siginfo = deliverable && handler == nullptr && SiginfoFault(fault);
    if ((handler == nullptr && !siginfo) || !GuestCode(static_cast<std::uintptr_t>(host.gregs[REG_RIP]))) {
        if (pastObject && PlainFaultHandlerInstalled(SignalSegmentation) && RunSegmentationAction(*info, context)) return;
        ChainFault(hostSignal, info, context);
        return;
    }
    GuestUcontext ucontext{};
    FromHost(host, ucontext.mcontext);
    const bool hostClassified = hostSignal == SIGSEGV && fault.signum == SignalSegmentation && (info->si_code == SEGV_MAPERR || info->si_code == SEGV_ACCERR);
    CallHandler(handler, fault.signum, ucontext, fault.trap, siginfo, pastObject ? SEGV_ACCERR : hostClassified ? info->si_code : 0);
    ToHost(ucontext.mcontext, host);
}

struct sigaction FaultAction() {
    struct sigaction action{};
    action.sa_sigaction = DeliverFault;
    action.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    return action;
}

template <std::size_t Index>
void InstallFaultAction() {
    static const bool installed = [] {
        const auto action = FaultAction();
        if (sigaction(FaultSignals[Index], &action, &previousFaultActions[Index]) != 0)
            throw std::system_error(errno, std::generic_category(), "sceKernelInstallExceptionHandler: cannot install the host fault handler");
        return true;
    }();
    (void)installed;
}

void InstallFaultDelivery() {
    [&]<std::size_t... Index>(std::index_sequence<Index...>) {
        (InstallFaultAction<Index>(), ...);
    }(std::make_index_sequence<FaultSignals.size()>{});
}

void RebindFaultDelivery(int hostSignal, void (*superseded)(int)) {
    for (std::size_t i = 0; i < FaultSignals.size(); ++i) {
        auto& previous = previousFaultActions[i];
        if (FaultSignals[i] == hostSignal && (previous.sa_flags & SA_SIGINFO) == 0 && previous.sa_handler == superseded) previous.sa_handler = SIG_DFL;
    }
    struct sigaction current{};
    if (sigaction(hostSignal, nullptr, &current) != 0)
        throw std::system_error(errno, std::generic_category(), "sigaction: cannot read the host fault handler");
    if ((current.sa_flags & SA_SIGINFO) != 0 && current.sa_sigaction == DeliverFault) return;
    const auto action = FaultAction();
    if (sigaction(hostSignal, &action, nullptr) != 0)
        throw std::system_error(errno, std::generic_category(), "sigaction: cannot install the host fault handler");
}
#endif

void InstallDelivery() {
    static const bool installed = [] {
        struct sigaction action{};
        action.sa_sigaction = Deliver;
        action.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&action.sa_mask);
        if (sigaction(HostSignal, &action, nullptr) != 0)
            throw std::system_error(errno, std::generic_category(), "sceKernelRaiseException: cannot install the host signal handler");
        return true;
    }();
    (void)installed;
}

bool Send(Pthread thread) {
    const int result = pthread_kill(thread->hostThread, HostSignal);
    if (result == ESRCH) return false;
    if (result != 0) throw std::system_error(result, std::generic_category(), "sceKernelRaiseException: cannot signal the target thread");
    return true;
}

class HostSignalBlock {
public:
    HostSignalBlock() {
        sigset_t blocked;
        sigemptyset(&blocked);
        sigaddset(&blocked, HostSignal);
        pthread_sigmask(SIG_BLOCK, &blocked, &previous);
    }
    ~HostSignalBlock() { pthread_sigmask(SIG_SETMASK, &previous, nullptr); }
    HostSignalBlock(const HostSignalBlock&) = delete;
    HostSignalBlock& operator=(const HostSignalBlock&) = delete;

private:
    sigset_t previous;
};

bool RaiseOn(Pthread thread) {
    InstallDelivery();
    if (thread == scePthreadSelf()) return Send(thread);
    HostSignalBlock block;
    const auto live = LockLiveGuestThread(thread);
    if (!live.owns_lock()) return false;
    std::lock_guard lock(thread->_join_mtx);
    if (thread->_finished.load(std::memory_order_acquire)) return false;
    return Send(thread);
}
#endif

}

#ifdef _WIN32
extern "C" void GuestExceptionQueueIoForTest_nid_no_patch(void (APS5_VABI* handler)(int, void*)) {
    auto* queued = new QueuedDelivery{handler, 30, scePthreadSelf()};
    WaitingEntry(reinterpret_cast<ULONG_PTR>(queued));
    DeliverIoCallbacks();
}
extern "C" [[noreturn]] void Aps5RedirectedEntry(void* delivery) {
    RedirectedEntry(static_cast<Delivery*>(delivery));
}
extern "C" [[noreturn]] void Aps5FaultEntry(const void* vectors) {
    FaultEntry(vectors);
}
extern "C" const bool Aps5FaultSavesVectors = SaveVectors;
static_assert(VectorBytes == 512, "Aps5FaultEntryStub stores ymm0-ymm15 in 512 bytes below the redirected stack pointer");
asm(".text\n"
    ".globl Aps5FaultEntryStub\n"
    "Aps5FaultEntryStub:\n"
    "    subq $512, %rsp\n"
    "    cmpb $0, Aps5FaultSavesVectors(%rip)\n"
    "    je 1f\n"
    "    vmovdqu %ymm0, 0(%rsp)\n"
    "    vmovdqu %ymm1, 32(%rsp)\n"
    "    vmovdqu %ymm2, 64(%rsp)\n"
    "    vmovdqu %ymm3, 96(%rsp)\n"
    "    vmovdqu %ymm4, 128(%rsp)\n"
    "    vmovdqu %ymm5, 160(%rsp)\n"
    "    vmovdqu %ymm6, 192(%rsp)\n"
    "    vmovdqu %ymm7, 224(%rsp)\n"
    "    vmovdqu %ymm8, 256(%rsp)\n"
    "    vmovdqu %ymm9, 288(%rsp)\n"
    "    vmovdqu %ymm10, 320(%rsp)\n"
    "    vmovdqu %ymm11, 352(%rsp)\n"
    "    vmovdqu %ymm12, 384(%rsp)\n"
    "    vmovdqu %ymm13, 416(%rsp)\n"
    "    vmovdqu %ymm14, 448(%rsp)\n"
    "    vmovdqu %ymm15, 480(%rsp)\n"
    "1:\n"
    "    movq %rsp, %rcx\n"
    "    subq $40, %rsp\n"
    "    movq $0, (%rsp)\n"
    "    jmp Aps5FaultEntry\n");
asm(".text\n"
    ".globl Aps5RedirectedEntryStub\n"
    "Aps5RedirectedEntryStub:\n"
    "    movq %rax, 176(%rsp)\n"
    "    movq %rcx, 184(%rsp)\n"
    "    movq %rdx, 192(%rsp)\n"
    "    movq %rbx, 200(%rsp)\n"
    "    movq %rbp, 216(%rsp)\n"
    "    movq %rsi, 224(%rsp)\n"
    "    movq %rdi, 232(%rsp)\n"
    "    movq %r8, 240(%rsp)\n"
    "    movq %r9, 248(%rsp)\n"
    "    movq %r10, 256(%rsp)\n"
    "    movq %r11, 264(%rsp)\n"
    "    movq %r12, 272(%rsp)\n"
    "    movq %r13, 280(%rsp)\n"
    "    movq %r14, 288(%rsp)\n"
    "    movq %r15, 296(%rsp)\n"
    "    cmpq $0, 1800(%rsp)\n"
    "    je 1f\n"
    "    vmovdqu %ymm0, 1288(%rsp)\n"
    "    vmovdqu %ymm1, 1320(%rsp)\n"
    "    vmovdqu %ymm2, 1352(%rsp)\n"
    "    vmovdqu %ymm3, 1384(%rsp)\n"
    "    vmovdqu %ymm4, 1416(%rsp)\n"
    "    vmovdqu %ymm5, 1448(%rsp)\n"
    "    vmovdqu %ymm6, 1480(%rsp)\n"
    "    vmovdqu %ymm7, 1512(%rsp)\n"
    "    vmovdqu %ymm8, 1544(%rsp)\n"
    "    vmovdqu %ymm9, 1576(%rsp)\n"
    "    vmovdqu %ymm10, 1608(%rsp)\n"
    "    vmovdqu %ymm11, 1640(%rsp)\n"
    "    vmovdqu %ymm12, 1672(%rsp)\n"
    "    vmovdqu %ymm13, 1704(%rsp)\n"
    "    vmovdqu %ymm14, 1736(%rsp)\n"
    "    vmovdqu %ymm15, 1768(%rsp)\n"
    "1:\n"
    "    leaq 40(%rsp), %rcx\n"
    "    jmp Aps5RedirectedEntry\n"
    ".globl Aps5RedirectedExit\n"
    "Aps5RedirectedExit:\n"
    "    testq %rdx, %rdx\n"
    "    je 1f\n"
    "    vmovdqu 0(%rdx), %ymm0\n"
    "    vmovdqu 32(%rdx), %ymm1\n"
    "    vmovdqu 64(%rdx), %ymm2\n"
    "    vmovdqu 96(%rdx), %ymm3\n"
    "    vmovdqu 128(%rdx), %ymm4\n"
    "    vmovdqu 160(%rdx), %ymm5\n"
    "    vmovdqu 192(%rdx), %ymm6\n"
    "    vmovdqu 224(%rdx), %ymm7\n"
    "    vmovdqu 256(%rdx), %ymm8\n"
    "    vmovdqu 288(%rdx), %ymm9\n"
    "    vmovdqu 320(%rdx), %ymm10\n"
    "    vmovdqu 352(%rdx), %ymm11\n"
    "    vmovdqu 384(%rdx), %ymm12\n"
    "    vmovdqu 416(%rdx), %ymm13\n"
    "    vmovdqu 448(%rdx), %ymm14\n"
    "    vmovdqu 480(%rdx), %ymm15\n"
    "1:\n"
    "    xorl %edx, %edx\n"
    "    jmp *%r8\n");
#endif

#ifdef _WIN32
namespace {

void CALLBACK ParkApc(ULONG_PTR) {
    ParkCurrentGuestThread_nid_no_patch();
}

CodeKind FrozenCode(HANDLE native, DWORD64& image) {
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    if (!GetThreadContext(native, &context) || RestoringContext(context.Rip)) return CodeKind::Host;
    return RunningCode(context.Rip, image);
}

}
#elif defined(__linux__)
namespace {

constexpr int ParkSignal = SIGUSR2;
constexpr std::size_t GuestRangeCapacity = 256;

struct GuestRanges {
    std::array<std::atomic<std::uintptr_t>, GuestRangeCapacity> begins{};
    std::array<std::atomic<std::uintptr_t>, GuestRangeCapacity> ends{};
    std::atomic<std::size_t> count{0};
    std::atomic<std::uint32_t> version{0};
    std::mutex refresh;
};

GuestRanges& Ranges() {
    static GuestRanges ranges;
    return ranges;
}

struct RangeSearch {
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> found;
    bool mainSeen = false;
};

int CollectGuestRanges(dl_phdr_info* info, std::size_t, void* data) {
    auto& search = *static_cast<RangeSearch*>(data);
    constexpr std::string_view guestSuffix = ".guest.prx";
    const std::string_view name = info->dlpi_name != nullptr ? info->dlpi_name : "";
    const bool main = !search.mainSeen;
    search.mainSeen = true;
    if (!main && (name.size() < guestSuffix.size() || name.substr(name.size() - guestSuffix.size()) != guestSuffix)) return 0;
    for (int index = 0; index < info->dlpi_phnum; ++index) {
        const auto& header = info->dlpi_phdr[index];
        if (header.p_type != PT_LOAD || (header.p_flags & PF_X) == 0 || header.p_memsz == 0) continue;
        const std::uintptr_t begin = info->dlpi_addr + header.p_vaddr;
        search.found.emplace_back(begin, begin + header.p_memsz);
    }
    return 0;
}

void RefreshGuestRanges() {
    RangeSearch search;
    auto& ranges = Ranges();
    std::lock_guard lock(ranges.refresh);
    dl_iterate_phdr(CollectGuestRanges, &search);
    if (search.found.size() > GuestRangeCapacity)
        throw std::length_error("pthread_suspend_np: more than 256 executable guest segments are loaded");
    const std::size_t count = search.found.size();
    ranges.version.fetch_add(1, std::memory_order_acq_rel);
    for (std::size_t index = 0; index < count; ++index) {
        ranges.begins[index].store(search.found[index].first, std::memory_order_relaxed);
        ranges.ends[index].store(search.found[index].second, std::memory_order_relaxed);
    }
    ranges.count.store(count, std::memory_order_relaxed);
    ranges.version.fetch_add(1, std::memory_order_release);
}

bool InGuestRange(std::uintptr_t address) {
    auto& ranges = Ranges();
    const std::uint32_t before = ranges.version.load(std::memory_order_acquire);
    if ((before & 1) != 0) return false;
    bool found = false;
    const std::size_t count = ranges.count.load(std::memory_order_relaxed);
    for (std::size_t index = 0; index < count && !found; ++index)
        found = address >= ranges.begins[index].load(std::memory_order_relaxed) && address < ranges.ends[index].load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_acquire);
    return found && ranges.version.load(std::memory_order_relaxed) == before;
}

void ParkOnSignal(int, siginfo_t*, void* context) {
    const int saved = errno;
    const auto address = static_cast<std::uintptr_t>(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP]);
    if (InGuestRange(address) || GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(address), 1) || TimedWait::InSuspendSafeWait())
        ParkCurrentGuestThread_nid_no_patch();
    errno = saved;
}

void InstallParkSignal() {
    static const bool installed = [] {
        static_cast<void>(Ranges());
        static_cast<void>(GuestArena::GuestArenaAvailable_nid_postfix());
        struct sigaction action{};
        action.sa_sigaction = ParkOnSignal;
        action.sa_flags = SA_SIGINFO | SA_RESTART;
        sigfillset(&action.sa_mask);
        for (const int fault : {SIGBUS, SIGFPE, SIGILL, SIGSEGV, SIGTRAP}) sigdelset(&action.sa_mask, fault);
        if (sigaction(ParkSignal, &action, nullptr) != 0)
            throw std::system_error(errno, std::generic_category(), "pthread_suspend_np: cannot install the host signal handler");
        return true;
    }();
    static_cast<void>(installed);
}

}

void UnblockGuestThreadPark() {
    sigset_t park;
    sigemptyset(&park);
    sigaddset(&park, ParkSignal);
    pthread_sigmask(SIG_UNBLOCK, &park, nullptr);
}
#endif

bool RequestGuestThreadPark(PthreadPrivate* thread) {
#ifdef _WIN32
    constexpr std::uint64_t RetryNanos = 1000000;
    constexpr unsigned YieldsPerSleep = 256;
    const auto native = static_cast<HANDLE>(thread->nativeHandle);
    bool queued = false;
    unsigned attempts = 0;
    while (thread->parked.load(std::memory_order_acquire) == 0 && thread->suspended.load(std::memory_order_seq_cst)) {
        if (SuspendThread(native) == static_cast<DWORD>(-1)) {
            constexpr DWORD ExitWaitMillis = 1000;
            const DWORD error = GetLastError();
            if (WaitForSingleObject(native, ExitWaitMillis) == WAIT_OBJECT_0) return false;
            throw std::system_error(static_cast<int>(error), std::system_category(), "pthread_suspend_np: cannot suspend the target thread");
        }
        if (thread->_finished.load(std::memory_order_acquire) || Exited(native)) {
            ResumeThread(native);
            return false;
        }
        DWORD64 image = 0;
        const auto running = FrozenCode(native, image);
        if (running == CodeKind::Guest && !HoldsSuspendAllSlot(thread)) {
            const auto live = LockLiveGuestThread(thread);
            if (live.owns_lock() && thread->parked.load(std::memory_order_seq_cst) == 0 && thread->suspended.load(std::memory_order_seq_cst)) {
                thread->parked.store(1, std::memory_order_seq_cst);
                thread->osParked.store(true, std::memory_order_seq_cst);
                return true;
            }
            ResumeThread(native);
            return live.owns_lock();
        }
        if (!queued && thread->waitCount.load(std::memory_order_seq_cst) > 0) queued = QueueUserAPC(ParkApc, native, 0) != 0;
        ResumeThread(native);
        if (running == CodeKind::Unknown) {
            static_cast<void>(ClassifyImage(image));
            continue;
        }
        if (++attempts % YieldsPerSleep == 0) TimedWait::SleepNanos(RetryNanos);
        else SwitchToThread();
        ParkCurrentGuestThread_nid_no_patch();
    }
#elif defined(__linux__)
    constexpr std::uint64_t RetryNanos = 1000000;
    constexpr unsigned YieldsPerSleep = 256;
    constexpr std::uint64_t ResendNanos = 20000;
    InstallParkSignal();
    RefreshGuestRanges();
    for (unsigned attempts = 1;; ++attempts) {
        {
            const auto live = LockLiveGuestThread(thread);
            if (!live.owns_lock()) return false;
            if (thread->parked.load(std::memory_order_acquire) != 0 || !thread->suspended.load(std::memory_order_seq_cst)) return true;
            const int result = pthread_kill(thread->hostThread, ParkSignal);
            if (result == ESRCH) return false;
            if (result != 0) throw std::system_error(result, std::generic_category(), "pthread_suspend_np: cannot signal the target thread");
        }
        TimedWait::SleepNanos(attempts % YieldsPerSleep == 0 ? RetryNanos : ResendNanos);
        if (attempts % YieldsPerSleep == 0) RefreshGuestRanges();
        ParkCurrentGuestThread_nid_no_patch();
    }
#else
    static_cast<void>(thread);
    NotImplemented_nid_no_patch("pthread_suspend_np of a running thread");
#endif
    return true;
}

void ReleaseGuestThreadPark(PthreadPrivate* thread) {
#ifdef _WIN32
    if (!thread->osParked.exchange(false, std::memory_order_seq_cst)) return;
    thread->parked.store(0, std::memory_order_release);
    ResumeThread(static_cast<HANDLE>(thread->nativeHandle));
#else
    static_cast<void>(thread);
#endif
}

void InstallSiginfoFaultDelivery(int guest, void (*dispatcher)(int)) {
#if defined(_WIN32) || defined(__linux__)
    InstallFaultDelivery();
#endif
#ifdef __linux__
    if (guest == SignalFloatingPoint) RebindFaultDelivery(SIGFPE, dispatcher);
#else
    static_cast<void>(guest);
    static_cast<void>(dispatcher);
#endif
}

#ifdef __linux__
void InstallPastObjectDelivery() {
    InstallFaultAction<BusFaultIndex>();
}
#endif

void DeliverHeldException(int signum) {
 const auto handler = Handler(signum);
 if (handler == nullptr) throw std::runtime_error("sceKernelRaiseException: the handler was removed before the signal was delivered");
#ifdef _WIN32
 RaiseOnSelf(handler, signum);
#else
 RaiseOn(scePthreadSelf());
#endif
}

extern "C" {

int APS5_VABI sceKernelInstallExceptionHandler(int signum, void* handler) {
 if (!Allowed(signum) || handler == nullptr) return SCE_KERNEL_ERROR_EINVAL;
 void* expected = nullptr;
 if (!handlers[signum].compare_exchange_strong(expected, handler, std::memory_order_acq_rel)) return SCE_KERNEL_ERROR_EAGAIN;
#if defined(_WIN32) || defined(__linux__)
 if (FaultSignal(signum)) InstallFaultDelivery();
#endif
 return 0;
}

int APS5_VABI sceKernelRemoveExceptionHandler(int signum) {
 if (!Allowed(signum)) return SCE_KERNEL_ERROR_EINVAL;
 handlers[signum].store(nullptr, std::memory_order_release);
 return 0;
}

#ifdef _WIN32
void DeliverPendingException_nid_no_patch(PthreadPrivate* thread) {
 const int signum = thread->pendingException.exchange(-1, std::memory_order_acq_rel);
 if (signum <= 0) return;
 const auto handler = Handler(signum);
 if (handler == nullptr) throw std::runtime_error("sceKernelRaiseException: the handler was removed before the signal was delivered");
 RaiseOnSelf(handler, signum);
}
#endif

int APS5_VABI sceKernelRaiseException(Pthread thread, int signum) {
 if (signum != RaisedSignal) return SCE_KERNEL_ERROR_EINVAL;
 if (thread == nullptr || !GuestThreadIsLive(thread)) return SCE_KERNEL_ERROR_ESRCH;
 const auto handler = Handler(signum);
 if (handler == nullptr) throw std::runtime_error("sceKernelRaiseException: no handler installed for the signal");
 std::int64_t target = 0;
 {
  const auto live = LockLiveGuestThread(thread);
  if (!live.owns_lock()) return SCE_KERNEL_ERROR_ESRCH;
  target = thread->tid;
 }
 if (HoldRaisedException(target, signum)) return 0;
#ifdef _WIN32
 if (thread == scePthreadSelf()) {
  RaiseOnSelf(handler, signum);
  return 0;
 }
 const auto retained = RetainLiveGuestThread(thread);
 if (retained == nullptr) return SCE_KERNEL_ERROR_ESRCH;
 if (thread->suspended.load(std::memory_order_acquire)) {
  int pending = 0;
  if (thread->pendingException.compare_exchange_strong(pending, signum, std::memory_order_acq_rel) || pending > 0) return 0;
  if (thread->suspended.load(std::memory_order_seq_cst)) throw std::runtime_error("sceKernelRaiseException: the target thread is suspended");
 }
 return RaiseOn(retained, handler, signum) ? 0 : SCE_KERNEL_ERROR_ESRCH;
#else
 return RaiseOn(thread) ? 0 : SCE_KERNEL_ERROR_ESRCH;
#endif
}

int APS5_VABI sceKernelDebugRaiseException(int c1, int c2) {
    APS5_LOG_OUT("sceKernelDebugRaiseException c1=0x%08x c2=0x%08x caller=%p", static_cast<unsigned>(c1), static_cast<unsigned>(c2), __builtin_return_address(0));
    if (c2 != 0) return SCE_KERNEL_ERROR_EINVAL;
    return 0;
}

int APS5_VABI sceKernelDebugRaiseExceptionOnReleaseMode(int c1, int c2) {
    APS5_LOG_OUT("sceKernelDebugRaiseExceptionOnReleaseMode c1=0x%08x c2=0x%08x caller=%p", static_cast<unsigned>(c1), static_cast<unsigned>(c2), __builtin_return_address(0));
    if (c2 != 0) return SCE_KERNEL_ERROR_EINVAL;
    char code[9];
    *AppendHex(code, static_cast<std::uint32_t>(c1), 8) = '\0';
    throw std::runtime_error(std::string("sceKernelDebugRaiseExceptionOnReleaseMode c1=0x") + code + ": an unconsumed debug exception terminates the process");
}

}

#ifdef _WIN32
static void RefreshImageSlots() {
    auto& images = Images();
    for (std::size_t slot = 0; slot < ImageKinds::Capacity;) {
        const auto version = images.versions[slot].load(std::memory_order_acquire);
        const auto known = ReadImageSlot(slot);
        DWORD64 base = known.base;
        if (base == 0 || base == ExecutableBase()) {
            ++slot;
            continue;
        }
        HMODULE module = nullptr;
        const bool loaded = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(base), &module) != 0 &&
            reinterpret_cast<DWORD64>(module) == base;
        const auto kind = loaded ? LoadedImageKind(base) : CodeKind::Unknown;
        const auto size = loaded ? LoadedImageSize(base) : 0;
        if (loaded && known.kind == kind && known.size == size) {
            ++slot;
            continue;
        }
        if (!images.bases[slot].compare_exchange_strong(base, ImageKinds::Reserved, std::memory_order_acq_rel)) continue;
        if (images.versions[slot].load(std::memory_order_acquire) != version) {
            images.bases[slot].store(base, std::memory_order_release);
            continue;
        }
        PublishImageSlot(slot, loaded ? ImageKinds::Entry{base, size, kind} : ImageKinds::Entry{});
        ++slot;
    }
}

extern "C" void RefreshRaiseImages_nid_no_patch() {
    auto& changes = Images().moduleChanges;
    for (auto seen = changes.fetch_add(1) + 1;;) {
        RefreshImageSlots();
        const auto latest = changes.load();
        if (latest == seen) return;
        seen = latest;
    }
}
#endif

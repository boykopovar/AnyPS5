#if defined(__linux__) && defined(__x86_64__)
#include "prx/libc/include/CallTrace.hpp"
#include "prx/libc/include/ClwbEmulation.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libc/include/CrashText.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/SyncTrace.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/HangWatchdogConfig.hpp"
#include "prx/libc/include/HostFault.hpp"
#include "prx/libc/include/LogFile.hpp"
#include "prx/libc/include/MonitorxEmulation.hpp"
#include "prx/libc/include/specifics/linux/GuestFaultCopy.hpp"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>

namespace {

constexpr int FatalSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE};
constexpr std::size_t MappingCapacity = 4096;
constexpr std::size_t NameBytes = 64;
constexpr int FrameLimit = 32;
constexpr int CandidateLimit = 24;
constexpr std::uint64_t CandidateSpan = 32 * 1024;

struct Mapping {
    std::uint64_t start;
    std::uint64_t end;
    std::uint64_t offset;
    bool executable;
    char name[NameBytes];
};

struct sigaction g_previous[std::size(FatalSignals)]{};
std::atomic<bool> g_oneShotClaimed[std::size(FatalSignals)]{};
Mapping g_mappings[MappingCapacity];
std::size_t g_mappingCount = 0;
bool g_mappingsTruncated = false;
std::atomic<bool> g_reporting{false};
bool g_monitorxEmulation = true;
alignas(16) unsigned char g_alternateStack[64 * 1024];
bool g_clwbTrace = false;
std::atomic<unsigned long long> g_clwbEmulated{0};
std::atomic<std::uint64_t> g_clwbTraceSeen[128]{};
std::atomic<bool> g_clwbTraceFull{false};

bool IsEnvironmentSet(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' && !(value[0] == '0' && value[1] == '\0');
}

class ReportLine {
public:
    ReportLine& Text(const char* text) {
        while (*text != '\0' && _length < sizeof(_buffer)) _buffer[_length++] = *text++;
        return *this;
    }

    ReportLine& Decimal(std::uint64_t value) {
        char digits[20];
        std::size_t count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count > 0 && _length < sizeof(_buffer)) _buffer[_length++] = digits[--count];
        return *this;
    }

    ReportLine& Hex(std::uint64_t value, std::size_t digits = 1) {
        while (digits < 16 && (value >> (digits * 4)) != 0) ++digits;
        Text("0x");
        for (std::size_t index = digits; index > 0 && _length < sizeof(_buffer); --index) _buffer[_length++] = "0123456789abcdef"[(value >> ((index - 1) * 4)) & 0xf];
        return *this;
    }

    void Write() {
        Text("\n");
        log_file::SignalWrite_nid_no_patch(STDERR_FILENO, _buffer, _length);
        _length = 0;
    }

private:
    char _buffer[512];
    std::size_t _length = 0;
};

bool ParseHex(const char*& cursor, const char* end, std::uint64_t& value) {
    value = 0;
    const char* first = cursor;
    while (cursor < end) {
        const char c = *cursor;
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) break;
        value = value * 16 + static_cast<std::uint64_t>(digit);
        ++cursor;
    }
    return cursor != first;
}

void SkipField(const char*& cursor, const char* end) {
    while (cursor < end && *cursor != ' ') ++cursor;
    while (cursor < end && *cursor == ' ') ++cursor;
}

void ParseMapsLine(const char* line, const char* end) {
    Mapping mapping{};
    const char* cursor = line;
    if (!ParseHex(cursor, end, mapping.start) || cursor == end || *cursor++ != '-' || !ParseHex(cursor, end, mapping.end)) return;
    while (cursor < end && *cursor == ' ') ++cursor;
    if (end - cursor < 4) return;
    mapping.executable = cursor[2] == 'x';
    SkipField(cursor, end);
    if (!ParseHex(cursor, end, mapping.offset)) return;
    SkipField(cursor, end);
    SkipField(cursor, end);
    SkipField(cursor, end);
    const char* name = cursor;
    for (const char* scan = cursor; scan < end; ++scan)
        if (*scan == '/') name = scan + 1;
    std::size_t length = 0;
    while (name + length < end && length + 1 < NameBytes) {
        mapping.name[length] = name[length];
        ++length;
    }
    if (g_mappingCount < MappingCapacity) {
        g_mappings[g_mappingCount++] = mapping;
        return;
    }
    g_mappingsTruncated = true;
    if (!mapping.executable) return;
    for (std::size_t index = g_mappingCount; index > 0; --index) {
        if (g_mappings[index - 1].executable) continue;
        g_mappings[index - 1] = mapping;
        return;
    }
}

void ReadMappings() {
    g_mappingCount = 0;
    g_mappingsTruncated = false;
    const int file = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (file < 0) return;
    static char buffer[8192];
    std::size_t kept = 0;
    for (;;) {
        const ssize_t got = read(file, buffer + kept, sizeof(buffer) - kept);
        if (got <= 0) break;
        const char* end = buffer + kept + got;
        const char* line = buffer;
        for (const char* scan = buffer; scan < end; ++scan) {
            if (*scan != '\n') continue;
            ParseMapsLine(line, scan);
            line = scan + 1;
        }
        kept = static_cast<std::size_t>(end - line);
        if (kept == sizeof(buffer)) kept = 0;
        std::memmove(buffer, line, kept);
    }
    close(file);
}

const Mapping* MappingOf(std::uint64_t address) {
    for (std::size_t index = 0; index < g_mappingCount; ++index)
        if (address >= g_mappings[index].start && address < g_mappings[index].end) return &g_mappings[index];
    return nullptr;
}

void DescribeAddress(ReportLine& line, std::uint64_t address) {
    line.Hex(address, 16);
    const Mapping* mapping = MappingOf(address);
    if (mapping == nullptr || mapping->name[0] == '\0') return;
    line.Text(" ").Text(mapping->name).Text("+").Hex(address - mapping->start + mapping->offset);
}

bool ReadMemory(std::uint64_t address, void* destination, std::size_t bytes) {
    iovec local{destination, bytes};
    iovec remote{reinterpret_cast<void*>(address), bytes};
    return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(bytes);
}

void TraceClwb(std::uint64_t rip, std::size_t size, unsigned long long count) {
    bool recorded = false;
    for (auto& slot : g_clwbTraceSeen) {
        std::uint64_t seen = slot.load(std::memory_order_acquire);
        if (seen == rip) return;
        if (seen == 0 && slot.compare_exchange_strong(seen, rip, std::memory_order_acq_rel)) {
            recorded = true;
            break;
        }
        if (seen == rip) return;
    }
    if (!recorded) {
        if (!g_clwbTraceFull.exchange(true, std::memory_order_acq_rel)) {
            ReportLine line;
            line.Text("[clwb] trace table full; suppressing further new rips").Write();
        }
        return;
    }
    ReportLine line;
    line.Text("[clwb] #").Decimal(count).Text(" clwb (").Decimal(size).Text(" bytes) at ").Hex(rip, 16).Write();
}

bool HandleClwb(int signal, void* context) {
    if (signal != SIGILL || context == nullptr) return false;
    const int savedErrno = errno;
    auto* ucontext = static_cast<ucontext_t*>(context);
    const auto rip = static_cast<std::uint64_t>(ucontext->uc_mcontext.gregs[REG_RIP]);
    std::uint8_t bytes[clwb::kMaxInstructionSize];
    std::size_t available = sizeof(bytes);
    while (available != 0 && !ReadMemory(rip, bytes, available)) --available;
    std::uint64_t nextRip = rip;
    std::size_t size = 0;
    const bool emulated = clwb::EmulateRip(bytes, available, nextRip, &size);
    if (!emulated) {
        errno = savedErrno;
        return false;
    }
    ucontext->uc_mcontext.gregs[REG_RIP] = static_cast<greg_t>(nextRip);
    const auto count = ++g_clwbEmulated;
    if (g_clwbTrace) TraceClwb(rip, size, count);
    errno = savedErrno;
    return true;
}

bool ReadWord(std::uint64_t address, std::uint64_t& value) {
    return ReadMemory(address, &value, sizeof(value));
}

bool IsCode(std::uint64_t address) {
    const Mapping* mapping = MappingOf(address);
    return mapping != nullptr && mapping->executable;
}

const char* SignalName(int signal) {
    switch (signal) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    default: return "signal";
    }
}

void ReportStack(ReportLine& line, std::uint64_t rsp, std::uint64_t rbp) {
    line.Text("  frame chain from rbp:").Write();
    for (int depth = 1; depth <= FrameLimit && rbp != 0 && rbp % 8 == 0; ++depth) {
        std::uint64_t next = 0;
        std::uint64_t returnAddress = 0;
        if (!ReadWord(rbp, next) || !ReadWord(rbp + 8, returnAddress) || !IsCode(returnAddress)) break;
        line.Text("    #").Decimal(static_cast<std::uint64_t>(depth)).Text(" ");
        DescribeAddress(line, returnAddress);
        line.Write();
        if (next <= rbp) break;
        rbp = next;
    }
    line.Text("  stack words that point at code, from rsp:").Write();
    int candidates = 0;
    for (std::uint64_t address = rsp & ~std::uint64_t{7}; address < rsp + CandidateSpan && candidates < CandidateLimit; address += 8) {
        std::uint64_t word = 0;
        if (!ReadWord(address, word)) break;
        if (!IsCode(word)) continue;
        line.Text("    [rsp+").Hex(address - rsp).Text("] ");
        DescribeAddress(line, word);
        line.Write();
        ++candidates;
    }
}

void ReportRegistersAndStack(ReportLine& line, const greg_t* registers) {
    const auto rsp = static_cast<std::uint64_t>(registers[REG_RSP]);
    const auto rbp = static_cast<std::uint64_t>(registers[REG_RBP]);
    static constexpr struct {
        const char* name;
        int index;
    } Registers[] = {{"rax", REG_RAX}, {"rbx", REG_RBX}, {"rcx", REG_RCX}, {"rdx", REG_RDX}, {"rsi", REG_RSI}, {"rdi", REG_RDI}, {"rbp", REG_RBP}, {"rsp", REG_RSP},
        {"r8", REG_R8}, {"r9", REG_R9}, {"r10", REG_R10}, {"r11", REG_R11}, {"r12", REG_R12}, {"r13", REG_R13}, {"r14", REG_R14}, {"r15", REG_R15}};
    for (std::size_t index = 0; index < std::size(Registers); index += 4) {
        line.Text(" ");
        for (std::size_t column = index; column < index + 4; ++column) line.Text(" ").Text(Registers[column].name).Text(" ").Hex(static_cast<std::uint64_t>(registers[Registers[column].index]), 16);
        line.Write();
    }
    ReportStack(line, rsp, rbp);
}

void Report(int signal, const siginfo_t* info, const ucontext_t* context) {
    ReadMappings();
    ReportLine line;
    line.Text("[libc] fatal ").Text(SignalName(signal)).Text(" (code ").Decimal(static_cast<std::uint64_t>(static_cast<std::uint32_t>(info->si_code))).Text(") at address ");
    line.Hex(reinterpret_cast<std::uint64_t>(info->si_addr), 16).Text(" in thread ").Decimal(static_cast<std::uint64_t>(syscall(SYS_gettid))).Write();
    if (g_mappingsTruncated) line.Text("  mappings truncated after ").Decimal(MappingCapacity).Text(" entries").Write();
    if (const char* hint = LibcCrashHint_nid_no_patch()) line.Text("  note: ").Text(hint).Write();
    if (context == nullptr) return;
    const greg_t* registers = context->uc_mcontext.gregs;
    const auto rip = static_cast<std::uint64_t>(registers[REG_RIP]);
    line.Text("  rip ");
    DescribeAddress(line, rip);
    line.Write();
    if (signal == SIGILL) {
        std::uint8_t bytes[clwb::kMaxInstructionSize];
        std::size_t available = sizeof(bytes);
        while (available != 0 && !ReadMemory(rip, bytes, available)) --available;
        if (const char* name = crash_text::AmdOnlyInstruction(bytes, available)) line.Text("  ").Text(name).Text(" is an AMD-only instruction this CPU lacks: relink with --to-intel, which converts the executable and its modules but not code generated at run time").Write();
        else if (clwb::InstructionLength(bytes, available) != 0) line.Text("  CLWB is a cache-line write-back instruction this CPU lacks").Write();
    }
    if (signal == SIGSEGV && info->si_code == SI_KERNEL && registers[REG_TRAPNO] == 13) {
        std::uint8_t trap[2];
        if (ReadMemory(rip, trap, sizeof(trap)) && trap[0] == 0xcd && registers[REG_ERR] == ((static_cast<greg_t>(trap[1]) << 3) | 2)) {
            if (trap[1] == 0x45) line.Text("  guest abort() (int 0x45)").Write();
            else if (trap[1] == 0x41) line.Text("  guest assert/break (int 0x41)").Write();
        }
    }
    ReportRegistersAndStack(line, registers);
}

void ReportCallTrace() {
    static CallTraceEntry entries[64];
    static CallTraceEntry own[32];
    static CallTraceCount counts[32];
    ReportLine line;
    const std::size_t count = CopyCallTrace_nid_no_patch(entries, std::size(entries));
    if (count == 0) return;
    line.Text("  last traced system library calls (APS5_TRACE_CALLS):").Write();
    for (std::size_t index = 0; index < count; ++index) {
        line.Text("    #").Decimal(entries[index].sequence).Text(" thread ").Decimal(entries[index].thread);
        line.Text(" ").Text(entries[index].library).Text(" ").Text(entries[index].name).Text(" from ");
        DescribeAddress(line, entries[index].returnAddress);
        line.Write();
    }
    const auto thread = static_cast<std::uint64_t>(syscall(SYS_gettid));
    const std::size_t owned = CopyThreadCallTrace_nid_no_patch(thread, own, std::size(own));
    if (owned != 0) {
        line.Text("  last traced calls of thread ").Decimal(thread).Text(":").Write();
        for (std::size_t index = 0; index < owned; ++index) {
            line.Text("    #").Decimal(own[index].sequence).Text(" ").Text(own[index].library).Text(" ").Text(own[index].name).Text(" from ");
            DescribeAddress(line, own[index].returnAddress);
            line.Write();
        }
    }
    std::uint64_t total = 0;
    const std::size_t counted = CopyCallCounts_nid_no_patch(counts, std::size(counts), &total);
    if (counted == 0) return;
    line.Text("  most called traced imports (").Decimal(total).Text(" calls in total):").Write();
    for (std::size_t index = 0; index < counted; ++index) line.Text("    ").Decimal(counts[index].calls).Text(" ").Text(counts[index].library).Text(" ").Text(counts[index].name).Write();
}

bool TryEmulateMonitorx(const siginfo_t* info, void* context) noexcept {
    if (!g_monitorxEmulation || info == nullptr || context == nullptr) return false;
    if (info->si_code != ILL_ILLOPN && info->si_code != ILL_ILLOPC) return false;
    auto* machine = static_cast<ucontext_t*>(context);
    if (machine->uc_mcontext.gregs[REG_TRAPNO] != 6) return false;
    const auto rip = static_cast<std::uint64_t>(machine->uc_mcontext.gregs[REG_RIP]);
    const int savedErrno = errno;
    std::uint8_t bytes[monitorx::kMaxInstructionSize]{};
    std::size_t available = sizeof(bytes);
    while (available != 0 && !ReadMemory(rip, bytes, available)) --available;
    errno = savedErrno;
    std::uint64_t nextRip = rip;
    if (!monitorx::EmulateRip(bytes, available, nextRip)) return false;
    machine->uc_mcontext.gregs[REG_RIP] = static_cast<greg_t>(nextRip);
    return true;
}

void OnFatalSignal(int signal, siginfo_t* info, void* context) {
    const int savedErrno = errno;
    if (signal == SIGSEGV && info != nullptr && info->si_code > 0 && context != nullptr) {
        const auto* state = static_cast<const ucontext_t*>(context);
        if ((state->uc_mcontext.gregs[REG_ERR] & 2) != 0 && GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(reinterpret_cast<std::uintptr_t>(info->si_addr), true)) {
            errno = savedErrno;
            return;
        }
    }
    if (GuestFaultCopy::Resume(info, context)) {
        errno = savedErrno;
        return;
    }
    if (HandleClwb(signal, context)) {
        errno = savedErrno;
        return;
    }
    if (signal == SIGILL && TryEmulateMonitorx(info, context)) {
        errno = savedErrno;
        return;
    }
    if (!g_reporting.exchange(true, std::memory_order_acq_rel)) {
        Report(signal, info, static_cast<const ucontext_t*>(context));
        ReportCallTrace();
        SyncTraceReportRing_nid_no_patch();
        g_reporting.store(false, std::memory_order_release);
    } else {
        const timespec pause{0, 1000000};
        for (int waited = 0; waited < 2000 && g_reporting.load(std::memory_order_acquire); ++waited) nanosleep(&pause, nullptr);
    }
    errno = savedErrno;
    std::size_t slot = 0;
    while (slot < std::size(FatalSignals) && FatalSignals[slot] != signal) ++slot;
    struct sigaction previous = g_previous[slot];
    if ((previous.sa_flags & SA_RESETHAND) != 0) {
        struct sigaction reset{};
        reset.sa_handler = SIG_DFL;
        sigemptyset(&reset.sa_mask);
        if (g_oneShotClaimed[slot].exchange(true, std::memory_order_acq_rel)) previous = reset;
        else sigaction(signal, &reset, nullptr);
    }
    if ((previous.sa_flags & SA_SIGINFO) != 0 && previous.sa_sigaction != nullptr) {
        previous.sa_sigaction(signal, info, context);
        return;
    }
    if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr) {
        previous.sa_handler(signal);
        return;
    }
    struct sigaction fallback{};
    fallback.sa_handler = SIG_DFL;
    sigemptyset(&fallback.sa_mask);
    sigaction(signal, &fallback, nullptr);
    if (info->si_code <= 0) raise(signal);
}

constexpr std::size_t HangThreadCapacity = 1024;
constexpr long HangAnswerMs = 200;
constexpr long HangHoldMs = 5000;
enum : int { HangIdle, HangAsked, HangCopying, HangCaptured };

std::atomic<int> g_hangState{HangIdle};
std::atomic<std::uint64_t> g_hangTurn{0};
std::atomic<pid_t> g_hangThread{0};
greg_t g_hangRegisters[NGREG];
pid_t g_hangThreads[HangThreadCapacity];
int g_hangSignal = 0;
std::uint64_t g_hangSeconds = 0;

void SleepMs(long milliseconds) {
    timespec pause{milliseconds / 1000, (milliseconds % 1000) * 1000000};
    while (nanosleep(&pause, &pause) != 0 && errno == EINTR) {}
}

void OnHangSignal(int, siginfo_t*, void* context) {
    const int savedErrno = errno;
    const std::uint64_t turn = g_hangTurn.load(std::memory_order_acquire);
    int asked = HangAsked;
    if (g_hangThread.load(std::memory_order_acquire) == static_cast<pid_t>(syscall(SYS_gettid)) && g_hangState.compare_exchange_strong(asked, HangCopying, std::memory_order_acq_rel)) {
        std::memcpy(g_hangRegisters, static_cast<const ucontext_t*>(context)->uc_mcontext.gregs, sizeof(g_hangRegisters));
        g_hangState.store(HangCaptured, std::memory_order_release);
        const timespec pause{0, 1000000};
        for (long waited = 0; waited < HangHoldMs && g_hangTurn.load(std::memory_order_acquire) == turn; ++waited) nanosleep(&pause, nullptr);
    }
    errno = savedErrno;
}

std::size_t ReadSmallFile(pid_t thread, const char* leaf, char* buffer, std::size_t capacity) {
    char path[64];
    std::size_t length = 0;
    for (const char* text = "/proc/self/task/"; *text != '\0'; ++text) path[length++] = *text;
    char digits[12];
    std::size_t count = 0;
    auto value = static_cast<std::uint32_t>(thread);
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    while (count > 0) path[length++] = digits[--count];
    path[length++] = '/';
    while (*leaf != '\0' && length + 1 < sizeof(path)) path[length++] = *leaf++;
    path[length] = '\0';
    const int file = open(path, O_RDONLY | O_CLOEXEC);
    if (file < 0) return 0;
    const ssize_t got = read(file, buffer, capacity - 1);
    close(file);
    std::size_t kept = got > 0 ? static_cast<std::size_t>(got) : 0;
    while (kept > 0 && (buffer[kept - 1] == '\n' || buffer[kept - 1] == ' ')) --kept;
    buffer[kept] = '\0';
    return kept;
}

std::size_t ListThreads() {
    const int directory = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) return 0;
    struct Entry {
        std::uint64_t inode;
        std::int64_t offset;
        unsigned short length;
        unsigned char type;
        char name[1];
    };
    static char buffer[16 * 1024];
    std::size_t count = 0;
    for (;;) {
        const long got = syscall(SYS_getdents64, directory, buffer, sizeof(buffer));
        if (got <= 0) break;
        for (long at = 0; at < got;) {
            const auto* entry = reinterpret_cast<const Entry*>(buffer + at);
            at += entry->length;
            pid_t thread = 0;
            const char* digit = entry->name;
            for (; *digit >= '0' && *digit <= '9'; ++digit) thread = thread * 10 + (*digit - '0');
            if (*digit == '\0' && thread != 0 && count < HangThreadCapacity) g_hangThreads[count++] = thread;
        }
    }
    close(directory);
    return count;
}

void ReportSilentThread(ReportLine& line, pid_t thread, const char* name) {
    char text[256];
    line.Text("thread ").Decimal(static_cast<std::uint64_t>(thread)).Text(" '").Text(name).Text("' did not answer the dump signal within ").Decimal(HangAnswerMs).Text(" ms");
    line.Write();
    std::size_t length = ReadSmallFile(thread, "stat", text, sizeof(text));
    std::size_t close = length;
    while (close > 0 && text[close - 1] != ')') --close;
    const char state[2] = {close != 0 && close + 1 < length ? text[close + 1] : '?', '\0'};
    line.Text("  state ").Text(state);
    if (ReadSmallFile(thread, "wchan", text, sizeof(text)) != 0) line.Text(", waiting in ").Text(text);
    line.Write();
    if (ReadSmallFile(thread, "syscall", text, sizeof(text)) != 0) line.Text("  syscall ").Text(text).Write();
}

void ReportAllThreads() {
    ReadMappings();
    ReportLine line;
    line.Text("[libc] timed dump after ").Decimal(g_hangSeconds).Text(" s (APS5_HANG_DUMP_SECS): every thread").Write();
    const auto self = static_cast<pid_t>(syscall(SYS_gettid));
    const std::size_t count = ListThreads();
    std::size_t silent = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const pid_t thread = g_hangThreads[index];
        if (thread == self) continue;
        char name[32];
        if (ReadSmallFile(thread, "comm", name, sizeof(name)) == 0) continue;
        g_hangThread.store(thread, std::memory_order_release);
        g_hangState.store(HangAsked, std::memory_order_release);
        if (syscall(SYS_tgkill, getpid(), thread, g_hangSignal) != 0) {
            g_hangState.store(HangIdle, std::memory_order_release);
            continue;
        }
        long waited = 0;
        for (; waited < HangAnswerMs && g_hangState.load(std::memory_order_acquire) != HangCaptured; ++waited) SleepMs(1);
        int asked = HangAsked;
        if (g_hangState.compare_exchange_strong(asked, HangIdle, std::memory_order_acq_rel)) {
            ReportSilentThread(line, thread, name);
            ++silent;
        } else {
            for (waited = 0; waited < HangHoldMs && g_hangState.load(std::memory_order_acquire) != HangCaptured; ++waited) SleepMs(1);
            if (g_hangState.load(std::memory_order_acquire) == HangCaptured) {
                line.Text("thread ").Decimal(static_cast<std::uint64_t>(thread)).Text(" '").Text(name).Text("'").Write();
                line.Text("  rip ");
                DescribeAddress(line, static_cast<std::uint64_t>(g_hangRegisters[REG_RIP]));
                line.Write();
                ReportRegistersAndStack(line, g_hangRegisters);
            }
            g_hangState.store(HangIdle, std::memory_order_release);
        }
        g_hangTurn.fetch_add(1, std::memory_order_acq_rel);
    }
    if (count == HangThreadCapacity) line.Text("  thread list cut at ").Decimal(HangThreadCapacity).Text(" threads").Write();
    line.Text("[libc] timed dump: ").Decimal(static_cast<std::uint64_t>(count == 0 ? 0 : count - 1)).Text(" threads, ").Decimal(silent).Text(" did not answer").Write();
}

void* HangWatchdog(void*) {
    timespec left{static_cast<time_t>(g_hangSeconds), 0};
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {}
    for (int waited = 0; waited < 2000 && g_reporting.exchange(true, std::memory_order_acq_rel); ++waited) SleepMs(1);
    ReportAllThreads();
    ReportCallTrace();
    g_reporting.store(false, std::memory_order_release);
    LibcRunFailureReports_nid_no_patch();
    ReportLine line;
    line.Text("[libc] FATAL: timed dump after ").Decimal(g_hangSeconds).Text(" s (APS5_HANG_DUMP_SECS); aborting").Write();
    struct sigaction fallback{};
    fallback.sa_handler = SIG_DFL;
    sigemptyset(&fallback.sa_mask);
    sigaction(SIGABRT, &fallback, nullptr);
    sigset_t abortOnly;
    sigemptyset(&abortOnly);
    sigaddset(&abortOnly, SIGABRT);
    pthread_sigmask(SIG_UNBLOCK, &abortOnly, nullptr);
    syscall(SYS_tgkill, getpid(), syscall(SYS_gettid), SIGABRT);
    _exit(134);
}

void StartHangWatchdog() {
    const auto parsed = Libc::ParseHangDumpSeconds(std::getenv("APS5_HANG_DUMP_SECS"));
    ReportLine line;
    if (parsed.status == Libc::HangDumpParseStatus::Invalid) {
        line.Text("[libc] APS5_HANG_DUMP_SECS: ignoring invalid value (expected 1 to ")
            .Decimal(Libc::MaxHangDumpSeconds)
            .Text(" seconds, or 0 to disable)")
            .Write();
        return;
    }
    if (parsed.status != Libc::HangDumpParseStatus::Enabled) return;
    const std::uint64_t seconds = parsed.seconds;
    const int signal = SIGRTMAX - 1;
    struct sigaction previous{};
    if (signal < SIGRTMIN || sigaction(signal, nullptr, &previous) != 0 || (previous.sa_flags & SA_SIGINFO) != 0 || previous.sa_handler != SIG_DFL) {
        line.Text("[libc] APS5_HANG_DUMP_SECS unavailable: host signal ").Decimal(static_cast<std::uint64_t>(signal)).Text(" is already in use").Write();
        return;
    }
    struct sigaction action{};
    action.sa_sigaction = OnHangSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (sigaction(signal, &action, nullptr) != 0) {
        line.Text("[libc] APS5_HANG_DUMP_SECS unavailable: cannot install the dump signal handler").Write();
        return;
    }
    g_hangSignal = signal;
    g_hangSeconds = seconds;
    sigset_t all, creator;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &creator);
    pthread_t thread;
    const int created = pthread_create(&thread, nullptr, HangWatchdog, nullptr);
    pthread_sigmask(SIG_SETMASK, &creator, nullptr);
    if (created != 0) {
        line.Text("[libc] APS5_HANG_DUMP_SECS unavailable: cannot start the watchdog thread").Write();
        return;
    }
    pthread_detach(thread);
}

const bool g_installed = [] {
    g_monitorxEmulation = !IsEnvironmentSet("APS5_NO_MONITORX_EMULATION");
    g_clwbTrace = IsEnvironmentSet("APS5_TRACE_CLWB");
    stack_t alternate{};
    if (sigaltstack(nullptr, &alternate) != 0) {
        constexpr char message[] = "[libc] crash report: cannot query alternate signal stack\n";
        write(STDERR_FILENO, message, sizeof(message) - 1);
        return false;
    }
    if ((alternate.ss_flags & SS_DISABLE) != 0) {
        alternate.ss_sp = g_alternateStack;
        alternate.ss_size = sizeof(g_alternateStack);
        alternate.ss_flags = 0;
        if (sigaltstack(&alternate, nullptr) != 0) {
            constexpr char message[] = "[libc] crash report: cannot install alternate signal stack\n";
            write(STDERR_FILENO, message, sizeof(message) - 1);
            return false;
        }
    }
    for (std::size_t slot = 0; slot < std::size(FatalSignals); ++slot) {
        if (sigaction(FatalSignals[slot], nullptr, &g_previous[slot]) != 0) continue;
        const auto& previous = g_previous[slot];
        if (previous.sa_handler == SIG_IGN) continue;
        struct sigaction action{};
        action.sa_sigaction = OnFatalSignal;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK | (previous.sa_flags & (SA_RESTART | SA_NODEFER));
        action.sa_mask = previous.sa_mask;
        if (sigaction(FatalSignals[slot], &action, nullptr) != 0) {
            constexpr char message[] = "[libc] crash report: cannot install signal handler\n";
            write(STDERR_FILENO, message, sizeof(message) - 1);
        }
    }
    StartHangWatchdog();
    return true;
}();

}

namespace LibcCrashReport {

void TerminateStack() noexcept {
    static thread_local bool reported = false;
    if (reported || g_reporting.exchange(true, std::memory_order_acq_rel)) return;
    reported = true;
    char name[16]{};
    syscall(SYS_prctl, PR_GET_NAME, name, 0, 0, 0);
    ReportLine line;
    line.Text("[libc] terminate in thread ").Text(name).Text(" (tid ").Decimal(static_cast<std::uint64_t>(syscall(SYS_gettid))).Text(")").Write();
    ReadMappings();
    if (g_mappingsTruncated) line.Text("  mappings truncated after ").Decimal(MappingCapacity).Text(" entries").Write();
    const auto frame = reinterpret_cast<std::uint64_t>(__builtin_frame_address(0));
    ReportStack(line, frame, frame);
    g_reporting.store(false, std::memory_order_release);
}

}

extern "C" bool LibcTryEmulateMonitorx_nid_no_patch(const void* siginfo, void* context) noexcept {
    return TryEmulateMonitorx(static_cast<const siginfo_t*>(siginfo), context);
}
#endif

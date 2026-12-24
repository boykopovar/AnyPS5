#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <codegen/x86/RedZoneFramer.hpp>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <algorithm>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#if defined(__x86_64__)
#include <cpuid.h>
#endif
#if defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__))
#include <signal.h>
#include <sys/mman.h>
#if defined(__APPLE__)
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#endif

#if (defined(__linux__) || defined(_WIN32) || defined(__APPLE__)) && (defined(__x86_64__) || defined(_M_X64))

namespace {

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::size_t kArenaBytes = 0x10000;
constexpr std::size_t kStubBase = 0x4000;
constexpr std::size_t kRunnerBase = 0xc000;
constexpr std::size_t kProbeBase = kRunnerBase - 0x100;
constexpr std::uint8_t kClobber = 0xa5;
constexpr std::uint64_t kA = 0x1111, kB = 0x2222, kC = 0x3333, kD = 0x4444;

std::uint8_t* arena = nullptr;
volatile std::sig_atomic_t steps = 0;
volatile std::sig_atomic_t outsideSteps = 0;
volatile std::sig_atomic_t calibratingSingleStep = 0;
constexpr int kCalibrationInstructions = 128;

struct SteppingDegraded : std::runtime_error {
    using std::runtime_error::runtime_error;
};

#ifdef _WIN32
DWORD steppingThread = 0;
bool singleStepping = false;
bool steppingFinished = false;
std::uintptr_t steppingReturn = 0;

LONG CALLBACK clobberBelowRsp(EXCEPTION_POINTERS* exception) {
    if (GetCurrentThreadId() != steppingThread || !singleStepping || exception->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
        return EXCEPTION_CONTINUE_SEARCH;
    auto& registers = *exception->ContextRecord;
    if (registers.Rip == steppingReturn) {
        registers.EFlags &= ~0x100u;
        steppingFinished = true;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(arena);
    if (registers.Rip < base || registers.Rip >= base + kArenaBytes) {
        registers.EFlags &= ~0x100u;
        outsideSteps = outsideSteps + 1;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (!calibratingSingleStep) std::memset(reinterpret_cast<void*>(registers.Rsp - 0x80), kClobber, 0x80);
    registers.EFlags |= 0x100u;
    steps = steps + 1;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#else

#if defined(__APPLE__)
void clobberBelowRsp(int, siginfo_t*, void* context) {
    auto* ucontext = static_cast<ucontext_t*>(context);
    if (ucontext == nullptr || ucontext->uc_mcontext == nullptr) return;
    auto& registers = ucontext->uc_mcontext->__ss;
    const auto rip = static_cast<std::uintptr_t>(registers.__rip);
    const auto base = reinterpret_cast<std::uintptr_t>(arena);
    if (rip < base || rip >= base + kArenaBytes) {
        registers.__rflags &= ~static_cast<std::uint64_t>(0x100);
        outsideSteps = outsideSteps + 1;
        return;
    }
    if (!calibratingSingleStep)
        std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(registers.__rsp) - 0x80), kClobber, 0x80);
    steps = steps + 1;
}
#else

void clobberBelowRsp(int, siginfo_t*, void* context) {
    auto& registers = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
    const auto rip = static_cast<std::uintptr_t>(registers[REG_RIP]);
    const auto base = reinterpret_cast<std::uintptr_t>(arena);
    if (rip < base || rip >= base + kArenaBytes) {
        registers[REG_EFL] &= ~static_cast<greg_t>(0x100);
        outsideSteps = outsideSteps + 1;
        return;
    }
    if (!calibratingSingleStep)
        std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(registers[REG_RSP]) - 0x80), kClobber, 0x80);
    steps = steps + 1;
}
#endif
#endif

class ExecutableArena {
public:
    ExecutableArena() {
#ifdef _WIN32
        arena = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, kArenaBytes, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
#else
#if defined(__APPLE__)
        const auto mapped = mmap(nullptr, kArenaBytes, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
#else
        const auto mapped = mmap(nullptr, kArenaBytes, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
        arena = mapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(mapped);
#endif
    }

    ~ExecutableArena() {
        if (arena == nullptr) return;
#ifdef _WIN32
        VirtualFree(arena, 0, MEM_RELEASE);
#else
        munmap(arena, kArenaBytes);
#endif
        arena = nullptr;
    }

    ExecutableArena(const ExecutableArena&) = delete;
    ExecutableArena& operator=(const ExecutableArena&) = delete;
};

class SingleStepHandler {
public:
    SingleStepHandler() {
#ifdef _WIN32
        steppingThread = GetCurrentThreadId();
        handler = AddVectoredExceptionHandler(1, clobberBelowRsp);
        require(handler != nullptr, "cannot install the single-step handler");
#else
        struct sigaction action {};
        action.sa_sigaction = clobberBelowRsp;
        action.sa_flags = SA_SIGINFO;
        sigemptyset(&action.sa_mask);
        require(sigaction(SIGTRAP, &action, &previous) == 0, "cannot install the SIGTRAP handler");
#endif
    }

    ~SingleStepHandler() {
#ifdef _WIN32
        singleStepping = false;
        RemoveVectoredExceptionHandler(handler);
#else
        sigaction(SIGTRAP, &previous, nullptr);
#endif
    }

    SingleStepHandler(const SingleStepHandler&) = delete;
    SingleStepHandler& operator=(const SingleStepHandler&) = delete;

private:
#ifdef _WIN32
    PVOID handler = nullptr;
#else
    struct sigaction previous {};
#endif
};

const std::vector<std::uint8_t> RunnerEntry{
    0x53, 0x4c, 0x89, 0xc3, 0x48, 0x89, 0xf8, 0x48, 0x89, 0xf7, 0x48, 0x89, 0xd6, 0x48, 0x89, 0xca,
    0x4d, 0x85, 0xc9, 0x74, 0x0a, 0x9c, 0x48, 0x81, 0x0c, 0x24, 0x00, 0x01, 0x00, 0x00, 0x9d,
    0xff, 0xd0,
};

const std::vector<std::uint8_t> Runner = [] {
    auto bytes = RunnerEntry;
    bytes.insert(bytes.end(), {0x9c, 0x48, 0x81, 0x24, 0x24, 0xff, 0xfe, 0xff, 0xff, 0x9d, 0x5b, 0xc3});
    return bytes;
}();

#ifdef _WIN32
std::vector<std::uint8_t> windowsRunner() {
    std::vector<std::uint8_t> bytes{0x57, 0x56, 0x48, 0x81, 0xec, 0xa8, 0x00, 0x00, 0x00};
    const auto transferXmm = [&](const std::uint8_t opcode) {
        for (std::uint8_t reg = 6; reg < 16; ++reg) {
            bytes.push_back(0xf3);
            if (reg >= 8) bytes.push_back(0x44);
            bytes.insert(bytes.end(), {0x0f, opcode, static_cast<std::uint8_t>(0x84 | ((reg & 7) << 3)), 0x24,
                                      static_cast<std::uint8_t>((reg - 6) * 16), 0x00, 0x00, 0x00});
        }
    };
    transferXmm(0x7f);
    bytes.insert(bytes.end(), {
        0x48, 0x89, 0xcf, 0x48, 0x89, 0xd6, 0x4c, 0x89, 0xc2, 0x4c, 0x89, 0xc9,
        0x4c, 0x8b, 0x84, 0x24, 0xe0, 0x00, 0x00, 0x00,
        0x4c, 0x8b, 0x8c, 0x24, 0xe8, 0x00, 0x00, 0x00,
    });
    const auto call = bytes.size();
    bytes.insert(bytes.end(), {0xe8, 0x00, 0x00, 0x00, 0x00});
    transferXmm(0x6f);
    bytes.insert(bytes.end(), {0x48, 0x81, 0xc4, 0xa8, 0x00, 0x00, 0x00, 0x5e, 0x5f, 0xc3});
    const auto displacement = static_cast<std::uint32_t>(bytes.size() - call - 5);
    for (std::size_t index = 0; index < 4; ++index) bytes[call + 1 + index] = static_cast<std::uint8_t>(displacement >> (index * 8));
    bytes.insert(bytes.end(), Runner.begin(), Runner.end());
    return bytes;
}
#endif

struct Leaf {
    const char* Name;
    std::vector<std::uint8_t> Code;
    std::uint64_t Expected;
    bool HostRuns = true;
    std::vector<std::uint8_t> Data = {};
    bool Framed = true;
};

bool hostHasBmi1() {
    return __builtin_cpu_supports("bmi") != 0;
}

bool hostHasMovbe() {
    unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
    return __get_cpuid(1u, &eax, &ebx, &ecx, &edx) != 0 && (ecx & (1u << 22)) != 0;
}

bool hostHasAvx() {
    return __builtin_cpu_supports("avx") != 0;
}

bool hostHasSse41() {
    return __builtin_cpu_supports("sse4.1") != 0;
}

const std::vector<std::uint8_t> FramelessPushes{0x53, 0x41, 0x56, 0x41, 0x57};
const std::vector<std::uint8_t> FramelessPops{0x41, 0x5f, 0x41, 0x5e, 0x5b, 0xc3};

std::vector<std::uint8_t> frameless(const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> bytes = FramelessPushes;
    bytes.insert(bytes.end(), body.begin(), body.end());
    bytes.insert(bytes.end(), FramelessPops.begin(), FramelessPops.end());
    return bytes;
}

std::vector<Leaf> framedLeaves() {
    return {
        {"frameless leaf spilling 0x10 below rsp", frameless({
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x44, 0x24, 0xf0, 0x48, 0x03, 0x44, 0x24, 0xf8, 0xff, 0xc9, 0x75, 0xf2,
        }), 8 * (kA + kB)},
        {"leaf reaching 0x28 below rsp", frameless({
            0x48, 0x89, 0x7c, 0x24, 0xd8, 0x48, 0x89, 0x74, 0x24, 0xe8, 0x48, 0x89, 0x54, 0x24, 0xf0, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x44, 0x24, 0xd8, 0x48, 0x03, 0x44, 0x24, 0xe8, 0x48, 0x03, 0x44, 0x24, 0xf0, 0xff, 0xc9, 0x75, 0xed,
        }), 8 * (kA + kB + kC)},
        {"leaf reading its saved rbx at +0x10 moved in place", frameless({
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x44, 0x24, 0xf0, 0x48, 0x03, 0x44, 0x24, 0x10, 0xff, 0xc9, 0x75, 0xf2,
        }), 8 * (kA + kD)},
        {"leaf taking the address of a slot 0x20 below rsp", frameless({
            0x4c, 0x8d, 0x74, 0x24, 0xe0, 0x49, 0x89, 0x3e, 0x49, 0x89, 0x76, 0x08, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x49, 0x03, 0x06, 0x49, 0x03, 0x46, 0x08, 0xff, 0xc9, 0x75, 0xf5,
        }), 8 * (kA + kB)},
        {"inflate_fast-shaped leaf allocating 0x40 after six pushes", {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x40,
            0x48, 0x89, 0x7c, 0x24, 0xe0, 0x48, 0x89, 0x7c, 0x24, 0x00, 0x48, 0x89, 0x74, 0x24, 0x08, 0x48, 0x89, 0x54, 0x24, 0x38,
            0xb9, 0x04, 0x00, 0x00, 0x00, 0x31, 0xc0, 0x48, 0x03, 0x44, 0x24, 0x08, 0x48, 0x03, 0x44, 0x24, 0xe0, 0x48, 0x03, 0x44, 0x24, 0x00,
            0xff, 0xc9, 0x75, 0xed, 0x48, 0x8b, 0x54, 0x24, 0x38,
            0x48, 0x83, 0xc4, 0x40, 0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3,
        }, 4 * (kB + 2 * kA)},
        {"frame-pointer function using the red zone before a call", {
            0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0x7d, 0xf8, 0x48, 0x8b, 0x45, 0xf8, 0x48, 0x01, 0xf0,
            0xe8, 0x02, 0x00, 0x00, 0x00, 0x5d, 0xc3,
        }, kA + kB, true, {0xc3}},
        {"leaf calling its own helper", {
            0x53, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0xe8, 0x0a, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x44, 0x24, 0xf0,
            0x48, 0x01, 0xf0, 0x5b, 0xc3, 0x31, 0xc9, 0xc3,
        }, kA + kB},
        {"leaf transferring a red-zone spill through xmm4 with movq", frameless({
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0xf3, 0x0f, 0x7e, 0x64, 0x24, 0xf0,
            0xf3, 0x0f, 0x7e, 0xc4, 0x66, 0x48, 0x0f, 0x7e, 0xc0,
        }), kA},
    };
}

std::vector<Leaf> skippedDirectRspLeaves() {
    return {
        {"leaf reading rsp through vmovq", {
            0x53, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x3c, 0x24, 0x48, 0x89, 0x74, 0x24, 0xf0,
            0xc4, 0xe1, 0xf9, 0x6e, 0xc4, 0xc4, 0xc1, 0xf9, 0x7e, 0xc0, 0x49, 0x8b, 0x00,
            0x48, 0x83, 0xc4, 0x10, 0x5b, 0xc3,
        }, kA, hostHasAvx()},
        {"leaf reading rsp through pinsrq", {
            0x53, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x3c, 0x24, 0x48, 0x89, 0x74, 0x24, 0xf0,
            0x66, 0x48, 0x0f, 0x3a, 0x22, 0xc4, 0x01, 0x66, 0x49, 0x0f, 0x3a, 0x16, 0xc0, 0x01, 0x49, 0x8b, 0x00,
            0x48, 0x83, 0xc4, 0x10, 0x5b, 0xc3,
        }, kA, hostHasSse41()},
        {"leaf reading rsp through movbe", {
            0x53, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x3c, 0x24, 0x4c, 0x8d, 0x4c, 0x24, 0xf0,
            0x49, 0x0f, 0x38, 0xf1, 0x21, 0x4d, 0x0f, 0x38, 0xf0, 0x01, 0x48, 0x89, 0x74, 0x24, 0xf0, 0x49, 0x8b, 0x00,
            0x48, 0x83, 0xc4, 0x10, 0x5b, 0xc3,
        }, kA, hostHasMovbe()},
        {"leaf writing rsp through immediate imul", {
            0x53, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x3c, 0x24, 0x4c, 0x8d, 0x4c, 0x24, 0xf0,
            0x4d, 0x8d, 0x41, 0x10, 0x4d, 0x89, 0x01, 0x49, 0x6b, 0x21, 0x01, 0x48, 0x8b, 0x04, 0x24,
            0x48, 0x83, 0xc4, 0x10, 0x5b, 0xc3,
        }, kA},
    };
}

std::vector<Leaf> stubbedLeaves() {
    return {
        {"inflate_fast-shaped leaf with operands at rsp and at 0x60 shifted by 0x20", {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x70,
            0x48, 0x89, 0x7c, 0x24, 0xe0, 0x48, 0x89, 0x34, 0x24, 0x48, 0x89, 0x54, 0x24, 0x60, 0xb9, 0x04, 0x00, 0x00, 0x00, 0x31, 0xc0,
            0x48, 0x03, 0x44, 0x24, 0xe0, 0x48, 0x03, 0x04, 0x24, 0x48, 0x03, 0x44, 0x24, 0x60, 0xff, 0xc9, 0x75, 0xee,
            0x48, 0x83, 0xc4, 0x70, 0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3,
        }, 4 * (kA + kB + kC)},
        {"leaf shifted by the whole red zone reading its saved rbx at +0x8", {
            0x41, 0x57, 0x53, 0x41, 0x56, 0x4c, 0x8d, 0x74, 0x24, 0xe0, 0x49, 0x89, 0x3e, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x49, 0x03, 0x06, 0x48, 0x03, 0x44, 0x24, 0x08, 0xff, 0xc9, 0x75, 0xf4, 0x41, 0x5e, 0x5b, 0x41, 0x5f, 0xc3,
        }, 8 * (kA + kD)},
    };
}

std::vector<Leaf> backwardStubbedLeaves() {
    return {
        {"inflate_fast-shaped leaf comparing at rsp between an add and a jne", {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x40,
            0x48, 0x89, 0x7c, 0x24, 0xe0, 0x48, 0x89, 0x7c, 0x24, 0x00, 0xb9, 0x04, 0x00, 0x00, 0x00, 0x31, 0xc0,
            0x48, 0x03, 0x44, 0x24, 0xe0, 0x49, 0x01, 0xf8, 0x48, 0x39, 0x3c, 0x24, 0x75, 0x03, 0x48, 0x01, 0xf0, 0xff, 0xc9, 0x75, 0xeb,
            0x48, 0x83, 0xc4, 0x40, 0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3,
        }, 4 * (kA + kB)},
        {"leaf comparing at rsp after a load below rsp that heads its loop", {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x40,
            0x48, 0x89, 0x7c, 0x24, 0xe0, 0x48, 0x89, 0x7c, 0x24, 0x00, 0xb9, 0x04, 0x00, 0x00, 0x00, 0x31, 0xc0,
            0x48, 0x03, 0x44, 0x24, 0xe0, 0x48, 0x39, 0x3c, 0x24, 0x75, 0x03, 0x48, 0x01, 0xf0, 0xff, 0xc9, 0x75, 0xee,
            0x48, 0x83, 0xc4, 0x40, 0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3,
        }, 4 * (kA + kB)},
    };
}

std::vector<Leaf> joinedStubLeaves() {
    return {
        {"leaf adding at rsp before a je right after a load at 0x60 that has its own stub", {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x70,
            0x48, 0x89, 0x7c, 0x24, 0xe0, 0x48, 0x89, 0x14, 0x24, 0x48, 0x89, 0x74, 0x24, 0x60,
            0x48, 0x8b, 0x44, 0x24, 0x60, 0x48, 0x03, 0x04, 0x24, 0x74, 0x03, 0x48, 0x01, 0xf8, 0x48, 0x03, 0x44, 0x24, 0xe0,
            0x48, 0x83, 0xc4, 0x70, 0x5b, 0x41, 0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3,
        }, 2 * kA + kB + kC},
    };
}

std::vector<Leaf> widenedLeaves() {
    return {
        {"leaf without pushes spilling 0x10 below rsp and adding a spill before its ret", {
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x44, 0x24, 0xf0, 0x48, 0x03, 0x44, 0x24, 0xf8, 0xff, 0xc9, 0x75, 0xf2,
            0x48, 0x03, 0x44, 0x24, 0xf0, 0xc3,
        }, 8 * (kA + kB) + kA},
        {"leaf pushing only rbx, spilling below rsp and adding rbx before its pop", {
            0x53, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0xf3, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x44, 0x24, 0xf0, 0x48, 0x01, 0xd8, 0xff, 0xc9, 0x75, 0xf4,
            0x48, 0x01, 0xd8, 0x5b, 0xc3,
        }, 8 * (kA + kB) + kB},
        {"frame-pointer leaf without other pushes spilling below rbp", {
            0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0x7d, 0xf0, 0x48, 0x89, 0x75, 0xf8, 0x31, 0xc0, 0xb9, 0x08, 0x00, 0x00, 0x00,
            0x48, 0x03, 0x45, 0xf0, 0x48, 0x03, 0x45, 0xf8, 0xff, 0xc9, 0x75, 0xf4,
            0x48, 0x03, 0x45, 0xf0, 0x5d, 0xc3,
        }, 8 * (kA + kB) + kA},
        {"leaf without pushes returning its first spill through the first of two widened exits", {
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x48, 0x39, 0xf7, 0x74, 0x06,
            0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
        }, kA},
        {"leaf without pushes returning its second spill through the widened exit a jne reaches", {
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x48, 0x39, 0xf7, 0x75, 0x06,
            0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
        }, kB},
        {"leaf without pushes whose widened exit carries a VEX andn below rsp", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0xc4, 0xe2, 0xf0, 0xf2, 0x44, 0x24, 0xf8, 0xc3,
        }, ~kC & kA, hostHasBmi1()},
        {"leaf allocating with a 4-byte sub widened over the spill after it", {
            0x48, 0x83, 0xec, 0x08, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x31, 0xc0, 0x48, 0x03, 0x44, 0x24, 0xf0,
            0x48, 0x83, 0xc4, 0x08, 0xc3,
        }, kA},
        {"leaf without pushes whose short ret exit is widened over a rip-relative lea", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8d, 0x0d, 0xf4, 0xff, 0xff, 0xff, 0x48, 0x8b, 0x44, 0x24, 0xf8,
            0x48, 0x01, 0xc8, 0x48, 0x8d, 0x15, 0xe5, 0xff, 0xff, 0xff, 0x48, 0x29, 0xd0, 0xc3,
        }, kA},
        {"frame-pointer leaf pushing and popping rbx in its body below a slot at rbp-0x10", {
            0x55, 0x48, 0x89, 0xe5, 0x48, 0x89, 0x7d, 0xf0, 0x53, 0x48, 0x89, 0xf3, 0x48, 0x8b, 0x45, 0xf0,
            0x48, 0x01, 0xd8, 0x5b, 0x48, 0x01, 0xd0, 0x5d, 0xc3,
        }, kA + kB + kC},
    };
}

std::vector<Leaf> thunkLeaves() {
    return {
        {"leaf without pushes whose ret is a branch target right after a load from below rsp", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0x74, 0x24, 0xf0, 0x48, 0x8b, 0x44, 0x24, 0xf8,
            0x48, 0x39, 0xf7, 0x75, 0x05, 0x48, 0x8b, 0x44, 0x24, 0xf0, 0xc3,
        }, kA},
        {"leaf without prologue pushes pushing and popping rbx around a load from below rsp", {
            0x48, 0x89, 0x7c, 0x24, 0xe8, 0x53, 0x48, 0x89, 0xf3, 0x48, 0x8b, 0x44, 0x24, 0xf0,
            0x48, 0x01, 0xd8, 0x5b, 0xc3,
        }, kA + kB},
        {"leaf pushing after an early-out ret and spilling below its pushes", {
            0x48, 0x85, 0xf6, 0x74, 0x15, 0x52, 0x52, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x8b, 0x44, 0x24, 0xf0,
            0x59, 0x5a, 0x48, 0x01, 0xd0, 0x48, 0x01, 0xc8, 0xc3, 0x31, 0xc0, 0xc3,
        }, kA + 2 * kC},
        {"leaf allocating after an early-out ret and spilling below its allocation", {
            0x48, 0x85, 0xf6, 0x74, 0x1d, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0x54, 0x24, 0x08,
            0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x8b, 0x44, 0x24, 0xf0, 0x48, 0x03, 0x44, 0x24, 0x08,
            0x48, 0x83, 0xc4, 0x20, 0xc3, 0x31, 0xc0, 0xc3,
        }, kA + kC},
        {"leaf pushing rbx whose short exit a branch lands in", {
            0x53, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0xf3, 0x48, 0x8b, 0x44, 0x24, 0xf0,
            0x85, 0xff, 0x74, 0x03, 0x48, 0x01, 0xd8, 0x5b, 0xc3,
        }, kA + kB},
        {"leaf with a push rax slot and a 0x100 allocation spilling below it", {
            0x53, 0x50, 0x48, 0x81, 0xec, 0x00, 0x01, 0x00, 0x00, 0x48, 0x89, 0x7c, 0x24, 0xf0, 0x48, 0x89, 0xf3,
            0x48, 0x8b, 0x44, 0x24, 0xf0, 0x48, 0x01, 0xd8, 0x48, 0x81, 0xc4, 0x00, 0x01, 0x00, 0x00,
            0x48, 0x83, 0xc4, 0x08, 0x5b, 0xc3,
        }, kA + kB},
    };
}

std::vector<Leaf> jumpTableLeaves() {
    return {
        {"leaf without pushes spilling below rsp and dispatching through a jump table", {
            0x48, 0x89, 0x74, 0x24, 0xf8, 0x83, 0xe7, 0x01, 0x48, 0x8d, 0x0d, 0x19, 0x00, 0x00, 0x00,
            0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xd0, 0xc3, 0xcc,
        }, kB + kC, true, {0xf0, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff}},
        {"leaf without pushes dispatching through a jump table whose lea is far before", {
            0x48, 0x8d, 0x0d, 0x32, 0x00, 0x00, 0x00, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x83, 0xe7, 0x01,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xd0, 0xc3, 0xcc,
        }, kB + kC, true, {0xf0, 0xff, 0xff, 0xff, 0xf6, 0xff, 0xff, 0xff}},
    };
}

std::vector<Leaf> tailCallLeaves() {
    return {
        {"leaf pushing rbx and spilling below rsp that pops and tail-calls the next leaf", {
            0x53, 0x48, 0x89, 0x54, 0x24, 0xf0, 0x48, 0x8b, 0x5c, 0x24, 0xf0, 0x48, 0x8d, 0x3c, 0x3b,
            0x5b, 0xe9, 0x1b, 0x00, 0x00, 0x00,
        }, kA + kB + kC},
        {"tail-called leaf without pushes adding its spill to rsi", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xf0, 0xc3,
        }, kA + kB},
    };
}

std::vector<Leaf> thunkTailCallLeaves() {
    return {
        {"thunk leaf without pushes spilling below rsp that tail-calls the next leaf", {
            0x48, 0x89, 0x54, 0x24, 0xf0, 0x48, 0x85, 0xf6, 0x74, 0x0e, 0x48, 0x8b, 0x44, 0x24, 0xf0,
            0x48, 0x8d, 0x3c, 0x38, 0xe9, 0x18, 0x00, 0x00, 0x00, 0x31, 0xc0, 0xc3,
        }, kA + kB + kC},
        {"tail-called leaf without pushes adding its spill to rsi", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xf0, 0xc3,
        }, kA + kB},
    };
}

std::vector<Leaf> relocatedLeaves() {
    return {
        {"leaf spilling below rsp whose jne lands in the middle of another function", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x85, 0xf6,
            0x0f, 0x85, 0x22, 0x00, 0x00, 0x00, 0xc3,
        }, kA + kB},
        {"function with a call whose middle adds rsi", {0xe8, 0x00, 0x00, 0x00, 0x00, 0x48, 0x01, 0xf0, 0xc3}, 0, false, {}, false},
        {"leaf using its push rax slot at rsp beside a spill below rsp", {
            0x53, 0x50, 0x48, 0x89, 0x3c, 0x24, 0x48, 0x89, 0x74, 0x24, 0xf8, 0x48, 0x8b, 0x04, 0x24,
            0x48, 0x03, 0x44, 0x24, 0xf8, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0xc3,
        }, kA + kB},
        {"leaf with an [rsp] operand between two branch targets", {
            0x53, 0x48, 0x83, 0xec, 0x10, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0x34, 0x24,
            0x31, 0xc0, 0xb9, 0x02, 0x00, 0x00, 0x00, 0x48, 0x85, 0xd2, 0x74, 0x04,
            0x48, 0x03, 0x04, 0x24, 0x48, 0x03, 0x44, 0x24, 0xf8, 0xff, 0xc9, 0x75, 0xf3,
            0x48, 0x83, 0xc4, 0x10, 0x5b, 0xc3,
        }, 2 * (kA + kB)},
        {"leaf starting with a short jmp over padding", {
            0xeb, 0x0e, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
        }, kA},
        {"leaf whose loop heads at its short first instruction", {
            0x48, 0x39, 0xd6, 0x74, 0x0a, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xd6, 0xeb, 0xf1,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3,
        }, kA},
        {"leaf looping to its start through a jump table", {
            0x48, 0x39, 0xd6, 0x74, 0x25, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xd6, 0x83, 0xe7, 0x01,
            0x48, 0x8d, 0x0d, 0x1a, 0x00, 0x00, 0x00, 0x48, 0x63, 0x04, 0xb9, 0x48, 0x01, 0xc8, 0xff, 0xe0,
            0xe9, 0xdb, 0xff, 0xff, 0xff, 0xe9, 0xd6, 0xff, 0xff, 0xff,
            0x48, 0x8b, 0x44, 0x24, 0xf8, 0xc3, 0xcc,
        }, kA, true, {0xef, 0xff, 0xff, 0xff, 0xf4, 0xff, 0xff, 0xff}},
        {"leaf reloading rsp from a buffer", {
            0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x89, 0xe0, 0x48, 0x8d, 0x15, 0x11, 0x00, 0x00, 0x00,
            0x48, 0x89, 0x42, 0x08, 0x48, 0x8b, 0x62, 0x08, 0x48, 0x8b, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xf0, 0xc3,
        }, kA + kB, true, std::vector<std::uint8_t>(16, 0)},
        {"leaf realigning rsp and restoring it with pop rsp", {
            0x48, 0x89, 0xe0, 0x48, 0x83, 0xe4, 0xf0, 0x50, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf8,
            0x48, 0x01, 0xf0, 0x5c, 0xc3,
        }, kA + kB},
        {"leaf storing rsp below rsp", {
            0x48, 0x89, 0x64, 0x24, 0xf0, 0x48, 0x89, 0x7c, 0x24, 0xf8, 0x48, 0x8b, 0x44, 0x24, 0xf0, 0x48, 0x89, 0xe1,
            0x48, 0x29, 0xc8, 0x48, 0x03, 0x44, 0x24, 0xf8, 0x48, 0x01, 0xf0, 0xc3,
        }, kA + kB},
    };
}

void writeRel32(std::uint8_t* at, const std::uint64_t target, const std::uint64_t next) {
    const auto displacement = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(next);
    require(displacement >= std::numeric_limits<std::int32_t>::min() && displacement <= std::numeric_limits<std::int32_t>::max(), "a stub jump is out of rel32 range");
    const auto value = static_cast<std::uint32_t>(static_cast<std::int32_t>(displacement));
    for (std::size_t index = 0; index < 4; ++index) at[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

std::vector<std::uint8_t> callTo(const std::size_t from, const std::size_t target) {
    std::vector<std::uint8_t> bytes{0xe8, 0, 0, 0, 0};
    const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(target) - static_cast<std::int32_t>(from + 5));
    for (std::size_t index = 0; index < 4; ++index) bytes[1 + index] = static_cast<std::uint8_t>(displacement >> (index * 8));
    return bytes;
}

struct Image {
    std::vector<std::uint8_t> Bytes;
    std::vector<std::size_t> Starts;
    std::vector<std::size_t> Ends;
};

Image place(const std::vector<Leaf>& leaves, const std::vector<std::uint8_t>& gap = {}) {
    Image image;
    std::size_t at = 0x40;
    for (const auto& leaf : leaves) {
        image.Starts.push_back(at);
        at += (leaf.Code.size() + 15) / 16 * 16 + 16;
    }
    for (const auto start : image.Starts) {
        const auto call = callTo(image.Bytes.size(), start);
        image.Bytes.insert(image.Bytes.end(), call.begin(), call.end());
    }
    image.Bytes.push_back(0xc3);
    for (std::size_t index = 0; index < leaves.size(); ++index) {
        image.Bytes.resize(image.Starts[index], 0xcc);
        image.Bytes.insert(image.Bytes.end(), leaves[index].Code.begin(), leaves[index].Code.end());
        image.Ends.push_back(image.Bytes.size());
        image.Bytes.insert(image.Bytes.end(), leaves[index].Data.begin(), leaves[index].Data.end());
        image.Bytes.insert(image.Bytes.end(), gap.begin(), gap.end());
    }
    image.Bytes.resize((image.Bytes.size() + 15) / 16 * 16 + 16, 0xcc);
    require(image.Bytes.size() <= kStubBase, "the leaves do not fit before the stubs");
    return image;
}

struct Framing {
    Codegen::RedZoneFrameReport Report;
    std::vector<Codegen::TrampolineSite> Sites;
    std::vector<Codegen::RedZoneDisplacement> Displacements;
};

Framing load(const Image& image, const bool frame) {
    std::fill_n(arena, kArenaBytes, 0xcc);
    std::copy(image.Bytes.begin(), image.Bytes.end(), arena);
#ifdef _WIN32
    const auto runner = windowsRunner();
    steppingReturn = reinterpret_cast<std::uintptr_t>(arena + kRunnerBase + runner.size() - Runner.size() + RunnerEntry.size());
#else
    const auto& runner = Runner;
#endif
    require(runner.size() <= kArenaBytes - kRunnerBase, "the runner does not fit in the executable arena");
    std::copy(runner.begin(), runner.end(), arena + kRunnerBase);
    Framing framing;
    if (!frame) return framing;
    const auto base = reinterpret_cast<std::uint64_t>(arena);
    const std::vector<Domain::ProgramHeader> segments{{1, 5, 0, base, base, image.Bytes.size(), image.Bytes.size(), 16}};
    std::vector<Codegen::RedZoneFunction> functions;
    for (std::size_t index = 0; index < image.Starts.size(); ++index) functions.push_back({base + image.Starts[index], base + image.Ends[index]});
    framing.Sites = Codegen::FrameRedZoneFunctions(image.Bytes, segments, functions, {}, framing.Report, framing.Displacements);
    for (const auto& moved : framing.Displacements) std::copy(moved.Bytes.begin(), moved.Bytes.end(), arena + moved.Offset);
    std::size_t cursor = kStubBase;
    std::vector<std::uint64_t> stubs(framing.Sites.size(), 0);
    for (std::size_t index = 0; index < framing.Sites.size(); ++index) {
        const auto& site = framing.Sites[index];
        const auto at = static_cast<std::size_t>(site.Address - base);
        require(std::equal(site.OriginalBytes.begin(), site.OriginalBytes.end(), arena + at), "a framed site's bytes changed before it was patched");
        if (site.JoinBack != 0) {
            require(site.JoinBack <= index && site.Body.empty() && stubs[index - site.JoinBack] != 0, "a join site does not follow the stub it jumps into");
            std::fill_n(arena + at, site.Length, 0x90);
            arena[at] = 0xe9;
            writeRel32(arena + at + 1, stubs[index - site.JoinBack] + site.JoinOffset, site.Address + 5);
            continue;
        }
        cursor = (cursor + 15) / 16 * 16;
        stubs[index] = base + cursor;
        require(cursor + site.Body.size() <= kProbeBase, "the stubs do not fit before the calibration probe");
        auto* stub = arena + cursor;
        std::copy(site.Body.begin(), site.Body.end(), stub);
        Codegen::ApplyStubRelocations(std::span<std::uint8_t>(stub, site.ReturnBranchOffset), site.Relocations, site.Address, base + cursor, site.Offset);
        writeRel32(stub + site.ReturnBranchOffset + 1, site.Address + site.Length, base + cursor + site.ReturnBranchOffset + 5);
        std::fill_n(arena + at, site.Length, 0x90);
        arena[at] = 0xe9;
        writeRel32(arena + at + 1, base + cursor, site.Address + 5);
        cursor += site.Body.size();
    }
    return framing;
}

struct Run {
    std::uint64_t Result;
    int Steps;
};

Run run(const std::size_t start, const bool clobber) {
    using Entry = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
    const auto entry = reinterpret_cast<Entry>(arena + kRunnerBase);
    steps = 0;
    outsideSteps = 0;
#ifdef _WIN32
    require(FlushInstructionCache(GetCurrentProcess(), arena, kArenaBytes) != 0, "cannot flush the generated code");
    singleStepping = clobber;
    steppingFinished = false;
#endif
    const auto result = entry(reinterpret_cast<std::uint64_t>(arena + start), kA, kB, kC, kD, clobber ? 1 : 0);
#ifdef _WIN32
    singleStepping = false;
    require(steppingFinished == clobber || calibratingSingleStep, "single-stepping did not finish at the runner's return point");
#endif
    require(outsideSteps == 0, "single-stepping escaped the generated code");
    require(clobber || steps == 0, "single-stepping ran without the clobber requested");
    return {result, static_cast<int>(steps)};
}

void calibrateSingleStep() {
    std::fill_n(arena + kProbeBase, kCalibrationInstructions, std::uint8_t{0x90});
    arena[kProbeBase + kCalibrationInstructions] = 0xc3;
    calibratingSingleStep = 1;
    const Run result = run(kProbeBase, true);
    calibratingSingleStep = 0;
    if (result.Steps < kCalibrationInstructions)
        throw SteppingDegraded("the host delivered only " + std::to_string(result.Steps) + " single-step traps for " +
                               std::to_string(kCalibrationInstructions) + " straight-line instructions");
}

Run clobberedRun(const std::size_t start) {
    calibrateSingleStep();
    const Run result = run(start, true);
    calibrateSingleStep();
    return result;
}

std::string hex(const std::uint64_t value) {
    std::ostringstream text;
    text << "0x" << std::hex << value;
    return text.str();
}

Codegen::RedZoneFrameReport runLeaves(const std::vector<Leaf>& leaves, const std::vector<std::uint8_t>& gap = {}) {
    const auto image = place(leaves, gap);
    load(image, false);
    std::vector<Run> plain, clobbered;
    for (std::size_t index = 0; index < leaves.size(); ++index) {
        if (!leaves[index].HostRuns) {
            plain.push_back({});
            clobbered.push_back({});
            continue;
        }
        plain.push_back(run(image.Starts[index], false));
        clobbered.push_back(clobberedRun(image.Starts[index]));
        require(plain.back().Result == leaves[index].Expected, std::string(leaves[index].Name) + ": the unframed leaf returned " + hex(plain.back().Result) + " without the clobber, not " + hex(leaves[index].Expected));
        require(clobbered.back().Steps > 0, std::string(leaves[index].Name) + ": the clobber did not run");
        require(clobbered.back().Result != leaves[index].Expected, std::string(leaves[index].Name) + ": the unframed leaf survived writes below rsp, so the case proves nothing");
    }
    const auto framing = load(image, true);
    const auto expected = static_cast<std::size_t>(std::count_if(leaves.begin(), leaves.end(), [](const Leaf& leaf) { return leaf.Framed; }));
    require(framing.Report.Framed == expected, "only " + std::to_string(framing.Report.Framed) + " of " + std::to_string(expected) + " leaves were framed");
    for (std::size_t index = 0; index < leaves.size(); ++index) {
        if (!leaves[index].Framed) continue;
        if (!leaves[index].HostRuns) {
            std::cout << leaves[index].Name << ": framed but not executed, the host CPUID does not report bmi1\n";
            continue;
        }
        const auto calm = run(image.Starts[index], false);
        const auto framed = clobberedRun(image.Starts[index]);
        require(calm.Result == leaves[index].Expected, std::string(leaves[index].Name) + ": the framed leaf returned " + hex(calm.Result) + " without the clobber, not " + hex(leaves[index].Expected));
        require(framed.Steps > 0, std::string(leaves[index].Name) + ": the clobber did not run over the framed leaf");
        require(framed.Result == leaves[index].Expected, std::string(leaves[index].Name) + ": the framed leaf returned " + hex(framed.Result) + " under writes below rsp, not " + hex(leaves[index].Expected));
        std::cout << leaves[index].Name << ": unframed " << hex(plain[index].Result) << " alone and " << hex(clobbered[index].Result) << " under the clobber (" << clobbered[index].Steps << " steps); framed " << hex(framed.Result) << " under the clobber (" << framed.Steps << " steps)\n";
    }
    return framing.Report;
}

void verifySkippedLeaves(const std::vector<Leaf>& leaves) {
    const auto image = place(leaves);
    const auto framing = load(image, true);
    for (std::size_t index = 0; index < leaves.size(); ++index) {
        if (!leaves[index].HostRuns) {
            std::cout << leaves[index].Name << ": left unframed but not executed, this CPU cannot execute an instruction in it\n";
            continue;
        }
        const auto executed = run(image.Starts[index], false);
        require(executed.Result == leaves[index].Expected,
                std::string(leaves[index].Name) + ": returned " + hex(executed.Result) + " after framing pass, not " + hex(leaves[index].Expected));
    }
    require(framing.Report.RedZoneFunctions == leaves.size() && framing.Report.Framed == 0 && framing.Sites.empty() && framing.Displacements.empty(),
            "a leaf with a direct rsp operand was framed");
    require((framing.Report.Skipped.contains("other use of rsp") ? framing.Report.Skipped.at("other use of rsp") : 0) + (framing.Report.Skipped.contains("other use of rsp in a relocated leaf") ? framing.Report.Skipped.at("other use of rsp in a relocated leaf") : 0) == leaves.size(),
            "not every leaf with a direct rsp operand was skipped as another use of rsp");
}

}

int main() {
    try {
        const ExecutableArena executableArena;
        if (arena == nullptr) {
            std::cout << "skipped: no writable and executable memory\n";
            return 77;
        }
        const SingleStepHandler singleStepHandler;
        runLeaves(framedLeaves());
        runLeaves(framedLeaves(), std::vector<std::uint8_t>(16, 0x66));
        const auto stubbed = runLeaves(stubbedLeaves());
        require(stubbed.OperandStubs == 3 && stubbed.StubbedOperands == 5, "the leaves were framed with " + std::to_string(stubbed.OperandStubs) + " operand stubs carrying " + std::to_string(stubbed.StubbedOperands) + " rsp operands, not 3 carrying 5");
        const auto backward = runLeaves(backwardStubbedLeaves());
        require(backward.OperandStubs == 2 && backward.StubbedOperands == 3 && backward.MovedOperands == 5, "the leaves comparing at rsp before a branch were framed with " + std::to_string(backward.OperandStubs) + " operand stubs carrying " + std::to_string(backward.StubbedOperands) + " rsp operands and " + std::to_string(backward.MovedOperands) + " moved in place, not 2 carrying 3 and 5");
        const auto joined = runLeaves(joinedStubLeaves());
        require(joined.OperandStubs == 2 && joined.StubbedOperands == 4 && joined.MovedOperands == 2 && joined.Relocated == 0, "the leaf adding at rsp before a je was framed with " + std::to_string(joined.OperandStubs) + " operand stubs carrying " + std::to_string(joined.StubbedOperands) + " rsp operands, " + std::to_string(joined.MovedOperands) + " moved in place and " + std::to_string(joined.Relocated) + " relocated, not 2 carrying 4, 2 and 0");
        const auto widened = runLeaves(widenedLeaves());
        require(widened.WidenedPrologues == 9 && widened.WidenedExits == 8 && widened.LeaveExits == 2 && widened.WidenedOperands == 13, "the leaves with short prologues and exits were framed with " + std::to_string(widened.WidenedPrologues) + " widened prologues, " + std::to_string(widened.WidenedExits) + " widened exits, " + std::to_string(widened.LeaveExits) + " leave exits and " + std::to_string(widened.WidenedOperands) + " rsp operands in them, not 9, 8, 2 and 13");
        const auto thunked = runLeaves(thunkLeaves());
        require(thunked.ReturnThunks == 6 && thunked.Exits == 0, "the leaves whose exits cannot be patched were framed with " + std::to_string(thunked.ReturnThunks) + " return thunks and " + std::to_string(thunked.Exits) + " exit stubs, not 6 and 0");
        const auto tailCalled = runLeaves(tailCallLeaves());
        require(tailCalled.Exits == 2, "the leaves ending in a tail call and a ret were framed with " + std::to_string(tailCalled.Exits) + " exit stubs, not 2");
        const auto thunkTail = runLeaves(thunkTailCallLeaves());
        require(thunkTail.ReturnThunks == 1 && thunkTail.Exits == 2, "the thunk leaf ending in a tail call was framed with " + std::to_string(thunkTail.ReturnThunks) + " thunks and " + std::to_string(thunkTail.Exits) + " exits, not 1 and 2");
        const auto switched = runLeaves(jumpTableLeaves());
        require(switched.Exits == 4 && switched.WidenedExits == 4, "the leaves with jump tables were framed with " + std::to_string(switched.Exits) + " exits, " + std::to_string(switched.WidenedExits) + " widened, not 4 and 4");
        const auto relocated = runLeaves(relocatedLeaves());
        require(relocated.Relocated == 9 && relocated.RelocatedCases == 2 && relocated.RelocatedOpenJumps == 0 && relocated.Skipped.empty(), "the leaves that cannot be framed in place were relocated " + std::to_string(relocated.Relocated) + " times with " + std::to_string(relocated.RelocatedCases) + " case jumps and " + std::to_string(relocated.RelocatedOpenJumps) + " open jumps and " + std::to_string(relocated.Skipped.size()) + " skip reasons, not 9, 2, 0 and 0");
        verifySkippedLeaves(skippedDirectRspLeaves());
        std::cout << "red-zone framer execution tests passed\n";
        return 0;
    } catch (const SteppingDegraded& error) {
        std::cout << "skipped: " << error.what() << '\n';
        return 77;
    } catch (const std::exception& error) {
        std::cerr << "red-zone framer execution tests failed: " << error.what() << '\n';
        return 1;
    }
}

#else

int main() {
#if defined(__APPLE__) && defined(__aarch64__)
    std::cout << "skipped, an arm64 build cannot execute x86-64 guest code\n";
#else
    std::cout << "skipped, the red-zone framer execution tests require an x86-64 Linux, Windows or macOS build\n";
#endif
    return 77;
}

#endif

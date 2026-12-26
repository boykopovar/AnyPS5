#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

namespace {

bool HasNativeMwaitx() {
    std::uint32_t maxExt = 0;
    std::uint32_t dummy1 = 0;
    std::uint32_t dummy2 = 0;
    std::uint32_t dummy3 = 0;
    asm volatile("cpuid" : "=a"(maxExt), "=b"(dummy1), "=c"(dummy2), "=d"(dummy3) : "a"(0x80000000u), "c"(0u));
    if (maxExt < 0x80000001u) return false;
    std::uint32_t eax = 0;
    std::uint32_t ebx = 0;
    std::uint32_t ecx = 0;
    std::uint32_t edx = 0;
    asm volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000001u), "c"(0u));
    return (ecx & (1u << 29)) != 0;
}

bool LoadLibc(const char* path) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG {
        TerminateProcess(GetCurrentProcess(), 3);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    if (LoadLibraryExA(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) == nullptr) {
        std::fprintf(stderr, "%s: LoadLibraryEx failed with error %lu\n", path, GetLastError());
        return false;
    }
    return true;
}

void ExecuteMonitorxDirect() {
    alignas(64) std::uint8_t line[64]{};
    asm volatile(
        "mov %0, %%rax\n\t"
        "xor %%ecx, %%ecx\n\t"
        "xor %%edx, %%edx\n\t"
        ".byte 0x0f, 0x01, 0xfa"
        :
        : "r"(line)
        : "rax", "rcx", "rdx", "cc");
}

bool ExecutesMonitorxNatively() {
    static bool faulted = false;
    void* handler = AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* info) -> LONG {
        if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
        faulted = true;
        info->ContextRecord->Rip += 3;
        return EXCEPTION_CONTINUE_EXECUTION;
    });
    if (handler == nullptr) return false;
    ExecuteMonitorxDirect();
    RemoveVectoredExceptionHandler(handler);
    return !faulted;
}

void ExecuteIllegalPrefixMonitorx() {
    alignas(64) std::uint8_t line[64]{};
    asm volatile(
        "mov %0, %%rax\n\t"
        "xor %%ecx, %%ecx\n\t"
        "xor %%edx, %%edx\n\t"
        ".byte 0xf0, 0x0f, 0x01, 0xfa"
        :
        : "r"(line)
        : "rax", "rcx", "rdx", "cc");
}

int RunEmulate(const char* libcPath) {
    if (!LoadLibc(libcPath)) return 1;

    SYSTEM_INFO sys{};
    GetSystemInfo(&sys);
    const std::size_t pageSize = sys.dwPageSize;
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    DWORD previous = 0;
    if (pages == nullptr || !VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous)) {
        std::fprintf(stderr, "VirtualAlloc/VirtualProtect failed with error %lu\n", GetLastError());
        return 1;
    }

    const std::uint8_t mainStub[] = {
        0x53,
        0x48, 0x89, 0xc8,
        0x31, 0xc9,
        0x31, 0xd2,
        0x0f, 0x01, 0xfa,
        0x3e, 0x48, 0x0f, 0x01, 0xfa,
        0x31, 0xc0,
        0xbb, 0x01, 0x00, 0x00, 0x00,
        0xb9, 0x02, 0x00, 0x00, 0x00,
        0x0f, 0x01, 0xfb,
        0x67, 0x0f, 0x01, 0xfb,
        0xb8, 0x78, 0x56, 0x34, 0x12,
        0x5b,
        0xc3,
    };
    std::uint8_t* edgeEntry = pages + pageSize - sizeof(mainStub);
    std::memcpy(edgeEntry, mainStub, sizeof(mainStub));
    FlushInstructionCache(GetCurrentProcess(), edgeEntry, sizeof(mainStub));

    alignas(64) std::uint8_t watchedLine[64]{};
    using StubFn = std::uint32_t (*)(void*);
    errno = 71;
    const std::uint32_t result = reinterpret_cast<StubFn>(edgeEntry)(watchedLine);
    if (result != 0x12345678u || errno != 71) {
        std::fprintf(stderr, "page-edge monitorx/mwaitx stub failed: result=0x%x errno=%d\n", result, errno);
        VirtualFree(pages, 0, MEM_RELEASE);
        return 1;
    }

    if (!HasNativeMwaitx()) {
        const std::uint8_t prefixedAddr32Stub[] = {
            0x53,
            0x67, 0x0f, 0x01, 0xfa,
            0x64, 0x67, 0x48, 0x0f, 0x01, 0xfa,
            0xbb, 0x01, 0x00, 0x00, 0x00,
            0xb9, 0x02, 0x00, 0x00, 0x00,
            0x0f, 0x01, 0xfb,
            0xb8, 0xef, 0xbe, 0xad, 0xde,
            0x5b,
            0xc3,
        };
        std::uint8_t* addr32Entry = pages + pageSize - sizeof(prefixedAddr32Stub);
        std::memcpy(addr32Entry, prefixedAddr32Stub, sizeof(prefixedAddr32Stub));
        FlushInstructionCache(GetCurrentProcess(), addr32Entry, sizeof(prefixedAddr32Stub));

        std::uint64_t observed[7]{};
        std::uint64_t raxReg = reinterpret_cast<std::uintptr_t>(watchedLine);
        std::uint64_t rcxReg = 0;
        std::uint64_t rdxReg = 0;
        asm volatile(
            "movabs $0x1111222233334444, %%r8\n\t"
            "movabs $0x5555666677778888, %%r9\n\t"
            "movabs $0x9999aaaabbbbcccc, %%r10\n\t"
            "movabs $0xddddeeeeffff0000, %%r11\n\t"
            "sub $32, %%rsp\n\t"
            "call *%4\n\t"
            "add $32, %%rsp\n\t"
            "mov %%rax, 0(%3)\n\t"
            "mov %%r8, 8(%3)\n\t"
            "mov %%r9, 16(%3)\n\t"
            "mov %%r10, 24(%3)\n\t"
            "mov %%r11, 32(%3)\n\t"
            "mov %%rdx, 40(%3)\n\t"
            "mov %%rcx, 48(%3)\n\t"
            : "+a"(raxReg), "+c"(rcxReg), "+d"(rdxReg)
            : "S"(observed), "D"(addr32Entry)
            : "r8", "r9", "r10", "r11", "cc", "memory");
        if (observed[0] != 0xdeadbeefu || observed[1] != 0x1111222233334444ull || observed[2] != 0x5555666677778888ull ||
            observed[3] != 0x9999aaaabbbbccccull || observed[4] != 0xddddeeeeffff0000ull || observed[5] != 0u || observed[6] != 2u) {
            std::fprintf(stderr,
                "prefixed/register preservation check failed: rax=0x%llx r8=0x%llx r9=0x%llx r10=0x%llx r11=0x%llx rdx=0x%llx rcx=0x%llx\n",
                static_cast<unsigned long long>(observed[0]), static_cast<unsigned long long>(observed[1]),
                static_cast<unsigned long long>(observed[2]), static_cast<unsigned long long>(observed[3]),
                static_cast<unsigned long long>(observed[4]), static_cast<unsigned long long>(observed[5]),
                static_cast<unsigned long long>(observed[6]));
            VirtualFree(pages, 0, MEM_RELEASE);
            return 1;
        }
    }

    VirtualFree(pages, 0, MEM_RELEASE);
    std::puts("windows monitorx emulation passed");
    return 0;
}

int RunChildExpectFault(const char* libcPath, const char* childMode, bool disableEmulation) {
    char exePath[MAX_PATH]{};
    const DWORD exeLen = GetModuleFileNameA(nullptr, exePath, sizeof(exePath));
    if (exeLen == 0 || exeLen >= sizeof(exePath)) {
        std::fprintf(stderr, "GetModuleFileNameA failed\n");
        return 1;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        std::fprintf(stderr, "CreatePipe failed\n");
        return 1;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = std::string("\"") + exePath + "\" \"" + libcPath + "\" " + childMode;
    std::vector<char> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back('\0');

    if (disableEmulation) SetEnvironmentVariableA("APS5_NO_MONITORX_EMULATION", "1");
    else SetEnvironmentVariableA("APS5_NO_MONITORX_EMULATION", nullptr);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessA(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    CloseHandle(writePipe);
    if (!ok) {
        std::fprintf(stderr, "CreateProcessA failed with error %lu\n", GetLastError());
        CloseHandle(readPipe);
        return 1;
    }

    std::string output;
    char buf[512];
    DWORD bytesRead = 0;
    while (ReadFile(readPipe, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
        output.append(buf, bytesRead);
    }
    CloseHandle(readPipe);

    WaitForSingleObject(pi.hProcess, 10000);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exitCode == 0 || output.find("0xc000001d") == std::string::npos || output.find("MONITORX is an AMD-only instruction") == std::string::npos) {
        std::fprintf(stderr, "expected 0xc000001d crash report for %s (exitCode=%lu)\nOutput:\n%s\n", childMode, exitCode, output.c_str());
        return 1;
    }
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <libc.prx> <emulate|disabled|illegal-prefix>\n", argv[0]);
        return 2;
    }
    const std::string mode = argv[2];
    if (mode == "emulate") return RunEmulate(argv[1]);
    if (mode == "disabled") {
        if (HasNativeMwaitx() || ExecutesMonitorxNatively()) {
            std::puts("host CPU executes MONITORX natively");
            return 77;
        }
        return RunChildExpectFault(argv[1], "child-disabled", true);
    }
    if (mode == "illegal-prefix") return RunChildExpectFault(argv[1], "child-illegal-prefix", false);
    if (mode == "child-disabled") {
        if (!LoadLibc(argv[1])) return 1;
        ExecuteMonitorxDirect();
        std::fputs("MONITORX did not fault when disabled\n", stderr);
        return 0;
    }
    if (mode == "child-illegal-prefix") {
        if (!LoadLibc(argv[1])) return 1;
        ExecuteIllegalPrefixMonitorx();
        std::fputs("LOCK MONITORX did not fault\n", stderr);
        return 0;
    }
    return 2;
}

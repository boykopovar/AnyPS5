#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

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

bool ExecutesMonitorxNatively() {
    const pid_t child = fork();
    if (child < 0) return false;
    if (child == 0) {
        signal(SIGILL, SIG_DFL);
        alignas(64) std::uint8_t line[64]{};
        asm volatile("mov %0, %%rax\n\txor %%ecx, %%ecx\n\txor %%edx, %%edx\n\t.byte 0x0f, 0x01, 0xfa" : : "r"(line) : "rax", "rcx", "rdx", "cc");
        _exit(0);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child) return false;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int ExpectFatalChild(const char* libcPath, bool disableEmulation, bool lockPrefix) {
    int pipeFds[2]{-1, -1};
    if (pipe(pipeFds) != 0) {
        std::perror("pipe");
        return 1;
    }
    const pid_t child = fork();
    if (child < 0) {
        std::perror("fork");
        close(pipeFds[0]);
        close(pipeFds[1]);
        return 1;
    }
    if (child == 0) {
        close(pipeFds[0]);
        dup2(pipeFds[1], STDERR_FILENO);
        close(pipeFds[1]);
        if (disableEmulation) setenv("APS5_NO_MONITORX_EMULATION", "1", 1);
        else unsetenv("APS5_NO_MONITORX_EMULATION");
        if (dlopen(libcPath, RTLD_NOW | RTLD_LOCAL) == nullptr) _exit(80);
        alignas(64) std::uint8_t line[64]{};
        if (lockPrefix) {
            asm volatile("mov %0, %%rax\n\txor %%ecx, %%ecx\n\txor %%edx, %%edx\n\t.byte 0xf0, 0x0f, 0x01, 0xfa" : : "r"(line) : "rax", "rcx", "rdx", "cc");
        } else {
            asm volatile("mov %0, %%rax\n\txor %%ecx, %%ecx\n\txor %%edx, %%edx\n\t.byte 0x0f, 0x01, 0xfa" : : "r"(line) : "rax", "rcx", "rdx", "cc");
        }
        _exit(0);
    }
    close(pipeFds[1]);
    std::string output;
    char buf[512];
    for (;;) {
        const ssize_t n = read(pipeFds[0], buf, sizeof(buf));
        if (n <= 0) break;
        output.append(buf, static_cast<std::size_t>(n));
    }
    close(pipeFds[0]);
    int status = 0;
    if (waitpid(child, &status, 0) != child) return 1;
    if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGILL) {
        std::fprintf(stderr, "expected SIGILL, got status=0x%x output:\n%s\n", status, output.c_str());
        return 1;
    }
    if (output.find("MONITORX is an AMD-only instruction") == std::string::npos) {
        std::fprintf(stderr, "missing MONITORX diagnostic in SIGILL report:\n%s\n", output.c_str());
        return 1;
    }
    return 0;
}

std::size_t CountOccurrences(const std::string& haystack, const char* needle) {
    const std::size_t needleLength = std::strlen(needle);
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needleLength;
    }
    return count;
}

int ExpectOneShotChild(const char* libcPath) {
    int pipeFds[2]{-1, -1};
    if (pipe(pipeFds) != 0) {
        std::perror("pipe");
        return 1;
    }
    const pid_t child = fork();
    if (child < 0) {
        std::perror("fork");
        close(pipeFds[0]);
        close(pipeFds[1]);
        return 1;
    }
    if (child == 0) {
        close(pipeFds[0]);
        dup2(pipeFds[1], STDERR_FILENO);
        close(pipeFds[1]);
        struct sigaction previous{};
        previous.sa_handler = [](int sig) {
            struct sigaction action{};
            if (sigaction(sig, nullptr, &action) != 0 || action.sa_handler != SIG_DFL) _exit(81);
            constexpr char reached[] = "oneshot handler reached\n";
            syscall(SYS_write, STDERR_FILENO, reached, sizeof(reached) - 1);
        };
        previous.sa_flags = SA_RESETHAND;
        sigemptyset(&previous.sa_mask);
        if (sigaction(SIGILL, &previous, nullptr) != 0) _exit(81);
        unsetenv("APS5_NO_MONITORX_EMULATION");
        if (dlopen(libcPath, RTLD_NOW | RTLD_LOCAL) == nullptr) _exit(80);
        alignas(64) std::uint8_t line[64]{};
        asm volatile("mov %0, %%rax\n\txor %%ecx, %%ecx\n\txor %%edx, %%edx\n\t.byte 0x0f, 0x01, 0xfa" : : "r"(line) : "rax", "rcx", "rdx", "cc");
        asm volatile("mov %0, %%rax\n\txor %%ecx, %%ecx\n\txor %%edx, %%edx\n\t.byte 0x0f, 0x01, 0xfa" : : "r"(line) : "rax", "rcx", "rdx", "cc");
        asm volatile("xor %%eax, %%eax\n\tmov $1, %%ebx\n\tmov $2, %%ecx\n\t.byte 0x0f, 0x01, 0xfb" : : : "rax", "rbx", "rcx", "cc");
        constexpr char completed[] = "monitorx emulation completed\n";
        syscall(SYS_write, STDERR_FILENO, completed, sizeof(completed) - 1);
        raise(SIGILL);
        raise(SIGILL);
        _exit(0);
    }
    close(pipeFds[1]);
    std::string output;
    char buf[512];
    for (;;) {
        const ssize_t n = read(pipeFds[0], buf, sizeof(buf));
        if (n <= 0) break;
        output.append(buf, static_cast<std::size_t>(n));
    }
    close(pipeFds[0]);
    int status = 0;
    if (waitpid(child, &status, 0) != child) return 1;
    if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGILL) {
        std::fprintf(stderr, "one-shot child expected SIGILL termination, got status=0x%x output:\n%s\n", status, output.c_str());
        return 1;
    }
    if (output.find("monitorx emulation completed\n") == std::string::npos) {
        std::fprintf(stderr, "emulated MONITORX/MWAITX consumed one-shot handler:\n%s\n", output.c_str());
        return 1;
    }
    if (CountOccurrences(output, "oneshot handler reached\n") != 1u || CountOccurrences(output, "[libc] fatal SIGILL") != 1u) {
        std::fprintf(stderr, "unexpected oneshot counts in output:\n%s\n", output.c_str());
        return 1;
    }
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <libc.prx>\n", argv[0]);
        return 2;
    }
    if (ExpectOneShotChild(argv[1]) != 0) return 1;
    if (ExpectFatalChild(argv[1], false, true) != 0) return 1;
    if (!HasNativeMwaitx() && !ExecutesMonitorxNatively() && ExpectFatalChild(argv[1], true, false) != 0) return 1;

    unsetenv("APS5_NO_MONITORX_EMULATION");
    if (dlopen(argv[1], RTLD_NOW | RTLD_LOCAL) == nullptr) {
        std::fprintf(stderr, "dlopen failed: %s\n", dlerror());
        return 1;
    }

    const long rawPage = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = rawPage > 0 ? static_cast<std::size_t>(rawPage) : 4096;
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (pages == MAP_FAILED || mprotect(pages + pageSize, pageSize, PROT_NONE) != 0) {
        std::perror("mmap/mprotect");
        return 1;
    }

    const std::uint8_t mainStub[] = {
        0x53,
        0x48, 0x89, 0xf8,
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
    __builtin___clear_cache(reinterpret_cast<char*>(edgeEntry), reinterpret_cast<char*>(edgeEntry + sizeof(mainStub)));

    alignas(64) std::uint8_t watchedLine[64]{};
    using StubFn = std::uint32_t (*)(void*);
    errno = 71;
    const std::uint32_t result = reinterpret_cast<StubFn>(edgeEntry)(watchedLine);
    if (result != 0x12345678u || errno != 71) {
        std::fprintf(stderr, "linux page-edge monitorx/mwaitx stub failed: result=0x%x errno=%d\n", result, errno);
        munmap(pages, 2 * pageSize);
        return 1;
    }

    munmap(pages, 2 * pageSize);
    std::puts("linux monitorx emulation passed");
    return 0;
}

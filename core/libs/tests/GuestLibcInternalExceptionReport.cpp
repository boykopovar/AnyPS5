#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/CommandLineArgument.hpp"
#include <array>
#include <bit>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <string>
#ifndef _WIN32
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dlfcn.h>
#else
#include <windows.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "exception report: %s\n", message);
    std::exit(1);
}

using Report = void (APS5_VABI *)(const LibcException::ExceptionObject*);
Report report;
using DebugMessage = void (APS5_VABI *)(const char*, const char*, std::uint32_t);
DebugMessage debugMessage;

using What = const char* (APS5_VABI *)(const void*);
const void* expectedSelf;
const char* diagnostic;
int calls;

const char* APS5_VABI GetMessage(const void* self) {
    Require(self == expectedSelf && ++calls == 1, "what receives this exactly once");
    Require(fwrite_nid_postfix("callback;", 1, 9, &_Stdout_nid_postfix) == 9, "buffer callback output");
    return diagnostic;
}

void Reject(const LibcException::ExceptionObject* object) {
    bool rejected = false;
    try { report(object); }
    catch (const std::exception&) { rejected = true; }
    Require(rejected, "unreadable input is explicitly refused");
}

void RejectDebug(const char* message, const char* file) {
    try { debugMessage(message, file, 1); }
    catch (const GuestFaultError&) { return; }
    Require(false, "bad debug string raises a guest fault");
}

#ifndef _WIN32
template<typename Action>
void CheckAbort(Action action, const std::string& expected) {
    Require(std::fflush(nullptr) == 0, "flush parent streams");
    int output[2];
    Require(pipe(output) == 0, "pipe");
    const pid_t child = fork();
    Require(child >= 0, "fork");
    if (child == 0) {
        const rlimit noCore{1, 1};
        setrlimit(RLIMIT_CORE, &noCore);
        close(output[0]);
        Require(dup2(output[1], 1) == 1 && dup2(output[1], 2) == 2, "redirect streams");
        close(output[1]);
        char buffer[4096];
        Require(setvbuf_nid_postfix(&_Stdout_nid_postfix, buffer, 0, sizeof(buffer)) == 0, "buffer stdout");
        try { action(); }
        catch (...) { _exit(87); }
        _exit(88);
    }
    close(output[1]);
    std::string captured;
    std::array<char, 4096> buffer;
    for (;;) {
        const auto count = read(output[0], buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) continue;
        Require(count >= 0, "read child output");
        if (count == 0) break;
        captured.append(buffer.data(), static_cast<std::size_t>(count));
    }
    close(output[0]);
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "waitpid");
    Require(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, "reports by aborting instead of throwing or returning");
    Require(captured.starts_with(expected), "flush-before-report order and complete diagnostic");
}

void CheckReport(const std::string& message, bool boundary) {
    CheckAbort([&] {
        const std::array<const void*, 3> table{nullptr, nullptr, std::bit_cast<const void*>(static_cast<What>(GetMessage))};
        LibcException::ExceptionObject object{table.data(), "wrong nonvirtual message"};
        const LibcException::ExceptionObject* pointer = &object;
        if (boundary) {
            const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
            auto* memory = static_cast<char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
            Require(memory != MAP_FAILED && mprotect(memory + page, page, PROT_NONE) == 0, "guard page");
            auto** slot = reinterpret_cast<const void**>(memory + page - sizeof(void*));
            *slot = table.data();
            pointer = reinterpret_cast<const LibcException::ExceptionObject*>(slot);
        }
        expectedSelf = pointer;
        diagnostic = message.c_str();
        calls = 0;
        report(pointer);
    }, "callback;" + message + "(0) : error : exception\n");
}

void CheckDebug(const std::string& message, const std::string& file, std::uint32_t line) {
    CheckAbort([&] {
        Require(fwrite_nid_postfix("pending;", 1, 8, &_Stdout_nid_postfix) == 8, "buffer debug prelude");
        debugMessage(message.c_str(), file.c_str(), line);
    }, "pending;" + file + "(" + std::to_string(line) + ") : error : " + message + "\n");
}
#endif

}

int main(int argc, char** argv) {
    Require(argc == 2, "library path argument");
#ifdef _WIN32
    auto module = LoadLibraryW(ArgumentPath(argv, 1).c_str());
    Require(module != nullptr, "load library");
    report = reinterpret_cast<Report>(GetProcAddress(module, "_ZSt6_ThrowRKSt9exception_nid_no_patch"));
    debugMessage = reinterpret_cast<DebugMessage>(GetProcAddress(module, "_ZSt14_Debug_messagePKcS0_j_nid_no_patch"));
#else
    auto* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    Require(module != nullptr, "load library");
    report = reinterpret_cast<Report>(dlsym(module, "_ZSt6_ThrowRKSt9exception_nid_no_patch"));
    debugMessage = reinterpret_cast<DebugMessage>(dlsym(module, "_ZSt14_Debug_messagePKcS0_j_nid_no_patch"));
#endif
    Require(report != nullptr, "resolve exception report entry");
    Require(debugMessage != nullptr, "resolve debug message entry");
    const auto* unreadable = reinterpret_cast<const char*>(std::numeric_limits<std::uintptr_t>::max());
    RejectDebug("message", nullptr);
    RejectDebug("message", unreadable);
    RejectDebug(nullptr, "file");
    RejectDebug(unreadable, "file");
    Reject(nullptr);
    const std::array<const void*, 3> empty{};
    LibcException::ExceptionObject object{empty.data(), nullptr};
    Reject(&object);
    object.vtable = reinterpret_cast<const void*>(std::numeric_limits<std::uintptr_t>::max() - sizeof(void*));
    Reject(&object);
#ifndef _WIN32
    CheckReport("guest failure", false);
    CheckReport("", false);
    CheckReport("100% complete: %s\nsecond line", false);
    CheckReport(std::string(12000, 'x'), false);
    CheckReport("minimal object", true);
    CheckDebug("message", "file.cpp", 42);
    CheckDebug("", "", 0);
    CheckDebug("100% complete: %s\nsecond line", "%u.cpp", UINT32_MAX);
    CheckDebug(std::string(12000, 'x'), std::string(5000, 'y'), 0x80000000u);
    std::puts("exception report: 7 input refusals and 9 fatal diagnostic cases passed");
#else
    std::puts("exception report: input refusals passed; fatal subprocess coverage is POSIX-only");
#endif
}

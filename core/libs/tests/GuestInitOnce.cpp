#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint64_t InitFailed = 4;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "init once: %s\n", message);
    std::abort();
}

int Begin(void** once) {
    int pending = -1;
    Require(__std_init_once_begin_initialize_clr_nid_postfix(once, 0, &pending, nullptr) == 1, "begin returns 1");
    return pending;
}

void RequireLinkAlternateNamesAborts() {
#ifdef _WIN32
    char path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
    Require(length > 0 && length < MAX_PATH, "module path");
    std::string command = std::string("\"") + path + "\" --abort-child";
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    Require(CreateProcessA(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != 0, "create abort child process");
    const DWORD waited = WaitForSingleObject(process.hProcess, 5000);
    DWORD exitCode = 0;
    const BOOL gotExit = GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Require(waited == WAIT_OBJECT_0, "abort child process exits");
    Require(gotExit != 0 && exitCode == 3, "link alternate names aborts with abort exit code");
#else
    const pid_t child = fork();
    Require(child >= 0, "fork");
    if (child == 0) {
        const rlimit noCore{1, 1};
        setrlimit(RLIMIT_CORE, &noCore);
        __std_init_once_link_alternate_names_and_abort_nid_postfix();
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child, "waitpid");
    Require(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, "link alternate names aborts with SIGABRT");
#endif
}

}

int main(int argc, char** argv) {
    Require(getpid_nid_postfix() > 0, "libkernel is loaded");
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "--abort-child") == 0) {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        __std_init_once_link_alternate_names_and_abort_nid_postfix();
    }
#else
    (void)argc;
    (void)argv;
#endif
    alignas(8) void* once = nullptr;
    Require(Begin(&once) == 1, "the first caller runs the initialization");
    Require(reinterpret_cast<std::uintptr_t>(once) == 1, "a running initialization marks the object");
    Require(__std_init_once_complete_clr_nid_postfix(&once, InitFailed, nullptr) == 1, "complete a failed initialization");
    Require(once == nullptr, "a failed initialization resets the object");
    Require(Begin(&once) == 1, "a caller after a failure runs the initialization again");

    std::atomic<bool> waiterDone{false};
    std::atomic<int> waiterPending{-1};
    std::thread waiter([&] {
        waiterPending = Begin(&once);
        waiterDone = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!waiterDone, "a second caller waits while the initialization runs");
    Require(__std_init_once_complete_clr_nid_postfix(&once, 0, nullptr) == 1, "complete the initialization");
    waiter.join();
    Require(waiterPending == 0, "the waiting caller sees the initialization done");
    Require(reinterpret_cast<std::uintptr_t>(once) == 2, "a completed initialization marks the object");
    Require(Begin(&once) == 0, "a later caller does not run the initialization");
    alignas(8) void* wideFlags = nullptr;
    Require(Begin(&wideFlags) == 1, "the first caller of a second object runs the initialization");
    Require(__std_init_once_complete_clr_nid_postfix(&wideFlags, (std::uint64_t{1} << 32) | InitFailed, nullptr) == 1, "complete with a flag above 32 bits");
    Require(reinterpret_cast<std::uintptr_t>(wideFlags) == 2, "only the exact failure flag resets the object");
    RequireLinkAlternateNamesAborts();
    return 0;
}

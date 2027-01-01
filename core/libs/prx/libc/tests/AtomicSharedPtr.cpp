#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/AtomicSharedPtr.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

template <typename AtomicPtr>
bool test_ownership_and_overloads() {
    int target = 42;
    int replacement = 99;
    auto ownerA = std::make_shared<int>(1);
    auto ownerB = std::make_shared<int>(2);
    auto ownerC = std::make_shared<int>(3);

    AtomicPtr atomicPtr(std::shared_ptr<int>(ownerA, &target));

    std::shared_ptr<int> wrongOwner(ownerB, &target);
    std::shared_ptr<int> desired(ownerC, &replacement);
    if (atomicPtr.compare_exchange_strong(wrongOwner, desired)) {
        return false;
    }
    if (wrongOwner.get() != &target || wrongOwner.owner_before(ownerA) || ownerA.owner_before(wrongOwner)) {
        return false;
    }

    std::shared_ptr<int> sameOwner(ownerA, &target);
    if (!atomicPtr.compare_exchange_strong(sameOwner, desired, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return false;
    }
    std::shared_ptr<int> current = atomicPtr.load();
    if (current.get() != &replacement || current.owner_before(ownerC) || ownerC.owner_before(current)) {
        return false;
    }

    atomicPtr.store(std::shared_ptr<int>(ownerA, nullptr));
    std::shared_ptr<int> emptyPtr{};
    if (atomicPtr.compare_exchange_strong(emptyPtr, desired)) {
        return false;
    }
    if (emptyPtr.get() != nullptr || emptyPtr.owner_before(ownerA) || ownerA.owner_before(emptyPtr)) {
        return false;
    }

    std::shared_ptr<int> weakExpected(ownerA, nullptr);
    while (!atomicPtr.compare_exchange_weak(weakExpected, std::shared_ptr<int>(ownerB, &target))) {
        if (weakExpected.get() != nullptr || weakExpected.owner_before(ownerA) || ownerA.owner_before(weakExpected)) {
            return false;
        }
    }
    current = atomicPtr.load();
    if (current.get() != &target || current.owner_before(ownerB) || ownerB.owner_before(current)) {
        return false;
    }

    std::shared_ptr<int> weakExpectedFourArg(ownerB, &target);
    while (!atomicPtr.compare_exchange_weak(
        weakExpectedFourArg,
        std::shared_ptr<int>(ownerC, &replacement),
        std::memory_order_acq_rel,
        std::memory_order_acquire)) {
        if (weakExpectedFourArg.get() != &target || weakExpectedFourArg.owner_before(ownerB) || ownerB.owner_before(weakExpectedFourArg)) {
            return false;
        }
    }
    current = atomicPtr.load();
    if (current.get() != &replacement || current.owner_before(ownerC) || ownerC.owner_before(current)) {
        return false;
    }

    return true;
}

bool test_unlock_before_destroy_on_cas_failure() {
    auto storedValue = std::make_shared<int>(40);
    AtomicSharedPtrFallback<int> atomicPtr(storedValue);

    int deleterCalls = 0;
    int* observedDuringDeleter = nullptr;
    std::shared_ptr<int> failureExpected(new int(50), [&](int* p) {
        ++deleterCalls;
        observedDuringDeleter = atomicPtr.load().get();
        delete p;
    });
    if (atomicPtr.compare_exchange_strong(failureExpected, std::make_shared<int>(60))) {
        return false;
    }
    if (deleterCalls != 1 || observedDuringDeleter != storedValue.get() || failureExpected.get() != storedValue.get()) {
        return false;
    }

    return true;
}

void Require(bool condition, const char* message, int line) {
    if (condition) return;
    std::fprintf(stderr, "%s (line %d)\n", message, line);
    std::exit(EXIT_FAILURE);
}

#define REQUIRE_MSG(condition, message) Require((condition), (message), __LINE__)

struct ChildResult {
    bool exitedCleanly {};
    int exitCode {};
    bool aborted {};
    std::string stderrText {};
};

void CustomExitTerminateHandler() {
    if (_ZSt13get_terminatev_nid_postfix() != &CustomExitTerminateHandler) std::_Exit(91);
    std::_Exit(42);
}

void ReturningTerminateHandler() {
    std::fputs("returning-handler-ran\n", stderr);
    std::fflush(stderr);
}

void ThrowingTerminateHandler() {
    std::fputs("throwing-handler-ran\n", stderr);
    std::fflush(stderr);
    throw 42;
}

[[noreturn]] void RunDeletedVirtualChild(const char* mode) {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#else
    struct rlimit limit {};
    if (getrlimit(RLIMIT_CORE, &limit) == 0) {
        limit.rlim_cur = (limit.rlim_max == RLIM_INFINITY || limit.rlim_max >= 1) ? 1 : 0;
        setrlimit(RLIMIT_CORE, &limit);
    }
#endif
    if (std::strcmp(mode, "--deleted-virtual-custom") == 0) {
        const auto previous = _ZSt13set_terminatePFvvE_nid_postfix(&CustomExitTerminateHandler);
        if (previous == nullptr || _ZSt13get_terminatev_nid_postfix() != &CustomExitTerminateHandler) std::_Exit(92);
        __cxa_deleted_virtual_nid_postfix();
    }
    if (std::strcmp(mode, "--deleted-virtual-returning") == 0) {
        _ZSt13set_terminatePFvvE_nid_postfix(&ReturningTerminateHandler);
        __cxa_deleted_virtual_nid_postfix();
    }
    if (std::strcmp(mode, "--deleted-virtual-throwing") == 0) {
        _ZSt13set_terminatePFvvE_nid_postfix(&ThrowingTerminateHandler);
        __cxa_deleted_virtual_nid_postfix();
    }
    if (std::strcmp(mode, "--deleted-virtual-null") == 0) {
        _ZSt13set_terminatePFvvE_nid_postfix(&ReturningTerminateHandler);
        const auto previous = _ZSt13set_terminatePFvvE_nid_postfix(nullptr);
        const auto current = _ZSt13get_terminatev_nid_postfix();
        if (previous != &ReturningTerminateHandler || current == nullptr || current == &ReturningTerminateHandler) {
            std::_Exit(93);
        }
        __cxa_deleted_virtual_nid_postfix();
    }
    if (std::strcmp(mode, "--deleted-virtual-default") == 0) {
        if (_ZSt13get_terminatev_nid_postfix() == nullptr) std::_Exit(94);
        __cxa_deleted_virtual_nid_postfix();
    }
    std::_Exit(95);
}

ChildResult SpawnDeletedVirtualChild(const char* mode) {
    ChildResult outcome {};
#ifdef _WIN32
    char executablePath[MAX_PATH] {};
    const DWORD pathLength = GetModuleFileNameA(nullptr, executablePath, MAX_PATH);
    REQUIRE_MSG(pathLength > 0 && pathLength < MAX_PATH, "GetModuleFileNameA failed");

    SECURITY_ATTRIBUTES security {sizeof(security), nullptr, TRUE};
    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    REQUIRE_MSG(CreatePipe(&readPipe, &writePipe, &security, 0) != FALSE, "CreatePipe failed");
    REQUIRE_MSG(SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0) != FALSE, "SetHandleInformation failed");

    STARTUPINFOA startup {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = writePipe;

    std::string commandLine = std::string("\"") + executablePath + "\" " + mode;
    PROCESS_INFORMATION process {};
    const BOOL created = CreateProcessA(
        executablePath,
        commandLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process);
    CloseHandle(writePipe);
    REQUIRE_MSG(created != FALSE, "CreateProcessA failed");

    char buffer[1024] {};
    DWORD bytesRead = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
        outcome.stderrText.append(buffer, bytesRead);
    }
    CloseHandle(readPipe);

    REQUIRE_MSG(WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0, "child process wait failed");
    DWORD rawCode = 0;
    REQUIRE_MSG(GetExitCodeProcess(process.hProcess, &rawCode) != FALSE, "GetExitCodeProcess failed");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    outcome.exitedCleanly = true;
    outcome.exitCode = static_cast<int>(rawCode);
    outcome.aborted = rawCode == 3;
#else
    int descriptors[2] {};
    REQUIRE_MSG(pipe(descriptors) == 0, "pipe failed");
    const pid_t child = fork();
    REQUIRE_MSG(child >= 0, "fork failed");
    if (child == 0) {
        close(descriptors[0]);
        dup2(descriptors[1], STDERR_FILENO);
        close(descriptors[1]);
        RunDeletedVirtualChild(mode);
    }
    close(descriptors[1]);
    char buffer[1024] {};
    for (ssize_t count = 0; (count = read(descriptors[0], buffer, sizeof(buffer))) > 0;) {
        outcome.stderrText.append(buffer, static_cast<std::size_t>(count));
    }
    close(descriptors[0]);

    int status = 0;
    REQUIRE_MSG(waitpid(child, &status, 0) == child, "waitpid failed");
    if (WIFEXITED(status)) {
        outcome.exitedCleanly = true;
        outcome.exitCode = WEXITSTATUS(status);
    }
    outcome.aborted = WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
#endif
    return outcome;
}

template <typename AtomicPtr>
void test_concurrent_exchanges() {
    AtomicPtr shared(std::make_shared<int>(0));
    std::atomic<bool> older {false};
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([&] {
            for (int round = 0; round < 2000; ++round) {
                auto seen = shared.load();
                while (!shared.compare_exchange_weak(seen, std::make_shared<int>(*seen + 1))) {
                }
            }
        });
        threads.emplace_back([&] {
            int newest = 0;
            for (int round = 0; round < 2000; ++round) {
                const auto seen = shared.load();
                if (*seen < newest) older.store(true);
                newest = *seen;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    REQUIRE_MSG(!older.load(), "a load returned an older pointer than the load before it");
    REQUIRE_MSG(*shared.load() == 8000, "concurrent exchanges lost a pointer");
}

#ifdef _WIN32

void test_preempted_holder_runs(bool stores) {
    AtomicSharedPtr<int> shared(std::make_shared<int>(1));
    const auto value = shared.load();
    DWORD_PTR process = 0;
    DWORD_PTR system = 0;
    REQUIRE_MSG(GetProcessAffinityMask(GetCurrentProcess(), &process, &system) != FALSE && process != 0, "the process affinity is unknown");
    const auto one = process & (~process + 1);
    std::atomic<bool> stop {false};
    std::thread holder([&] {
        SetThreadAffinityMask(GetCurrentThread(), one);
        while (!stop.load()) {
            if (stores) shared.store(value);
            else static_cast<void>(shared.load());
        }
    });
    double busy = 0.0;
    double elapsed = 0.0;
    std::thread loader([&] {
        SetThreadAffinityMask(GetCurrentThread(), one);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        const auto begin = std::chrono::steady_clock::now();
        for (int round = 0; round < 200 && elapsed < 2.0; ++round) {
            static_cast<void>(shared.load());
            Sleep(1);
            elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        }
        FILETIME created {};
        FILETIME exited {};
        FILETIME kernel {};
        FILETIME user {};
        GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user);
        const auto seconds = [](const FILETIME& time) { return static_cast<double>((static_cast<unsigned long long>(time.dwHighDateTime) << 32u) | time.dwLowDateTime) * 1e-7; };
        busy = seconds(kernel) + seconds(user);
    });
    loader.join();
    stop.store(true);
    holder.join();
    std::printf("a loader of higher priority ran %.3f s of %.3f s beside a preempted %s\n", busy, elapsed, stores ? "store" : "load");
    REQUIRE_MSG(busy < elapsed * 0.25, "a load of higher priority spins while the preempted holder of the pointer cannot run");
}

#endif

void test_cxa_deleted_virtual() {
    const auto custom = SpawnDeletedVirtualChild("--deleted-virtual-custom");
    REQUIRE_MSG(custom.exitedCleanly && custom.exitCode == 42, "__cxa_deleted_virtual must invoke custom terminate handler");

    const auto returning = SpawnDeletedVirtualChild("--deleted-virtual-returning");
    REQUIRE_MSG(returning.aborted, "__cxa_deleted_virtual must abort when custom terminate handler returns");
    REQUIRE_MSG(returning.stderrText.find("returning-handler-ran") != std::string::npos, "returning handler output missing");

    const auto throwing = SpawnDeletedVirtualChild("--deleted-virtual-throwing");
    REQUIRE_MSG(throwing.aborted, "__cxa_deleted_virtual must abort when custom terminate handler throws");
    REQUIRE_MSG(throwing.stderrText.find("throwing-handler-ran") != std::string::npos, "throwing handler output missing");

    const auto nullHandler = SpawnDeletedVirtualChild("--deleted-virtual-null");
    REQUIRE_MSG(nullHandler.aborted, "__cxa_deleted_virtual must abort after null terminate handler reset");
    REQUIRE_MSG(
        nullHandler.stderrText.find("returning-handler-ran") == std::string::npos,
        "returning handler must not run after null terminate handler reset");
    REQUIRE_MSG(
        nullHandler.stderrText.find("terminate called without an active exception") == std::string::npos,
        "default terminate diagnostic must not run after null terminate handler reset");

    const auto defaultHandler = SpawnDeletedVirtualChild("--deleted-virtual-default");
    REQUIRE_MSG(defaultHandler.aborted, "__cxa_deleted_virtual must abort under default terminate handler");
    REQUIRE_MSG(
        defaultHandler.stderrText.find("terminate called without an active exception") != std::string::npos,
        "default terminate diagnostic missing");
}

}

int main(int argc, char** argv) {
    if (argc == 2) {
        RunDeletedVirtualChild(argv[1]);
    }
    if (!test_ownership_and_overloads<AtomicSharedPtrFallback<int>>() || !test_ownership_and_overloads<AtomicSharedPtr<int>>()) {
        std::fputs("AtomicSharedPtr ownership equivalence or CAS overload check failed\n", stderr);
        return EXIT_FAILURE;
    }
    if (!test_unlock_before_destroy_on_cas_failure()) {
        std::fputs("AtomicSharedPtrFallback unlock-before-destroy CAS failure check failed\n", stderr);
        return EXIT_FAILURE;
    }
    test_concurrent_exchanges<AtomicSharedPtrFallback<int>>();
    test_concurrent_exchanges<AtomicSharedPtr<int>>();
#ifdef _WIN32
    test_preempted_holder_runs(false);
    test_preempted_holder_runs(true);
#endif
    test_cxa_deleted_virtual();
    std::puts("libc AtomicSharedPtr tests PASS");
    return EXIT_SUCCESS;
}

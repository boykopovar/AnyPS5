#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Atfork.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <stdexcept>
#else
#include <unistd.h>
#endif

namespace {

constexpr int ExpectedExit = 42;
constexpr int ParentSequence[4] = {2, 1, 3, 4};
constexpr int ChildSequence[4] = {2, 1, 5, 6};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "kernel sys fork: %s\n", message);
    std::abort();
}

int sequence[8]{};
int sequenceCount = 0;
int inheritedValue = 0;

void Record(int value) {
    if (sequenceCount < static_cast<int>(sizeof(sequence) / sizeof(sequence[0]))) sequence[sequenceCount++] = value;
}

void APS5_VABI PrepareA() { Record(1); }
void APS5_VABI PrepareB() { Record(2); }
void APS5_VABI ParentA() { Record(3); *__error_nid_postfix() = 99; }
void APS5_VABI ParentB() { Record(4); }
void APS5_VABI ChildA() { Record(5); *__error_nid_postfix() = 98; }
void APS5_VABI ChildB() { Record(6); }

#ifndef _WIN32
struct ChildReport {
    int result;
    int pid;
    int parentPid;
    int error;
    int count;
    int sequence[4];
    int inheritedAfter;
    int written;
};

void ReadAll(int descriptor, void* destination, std::size_t bytes) {
    auto* cursor = static_cast<std::uint8_t*>(destination);
    std::size_t done = 0;
    while (done < bytes) {
        const std::int64_t got = read_nid_postfix(descriptor, cursor + done, bytes - done);
        Require(got > 0, "reading the child report");
        done += static_cast<std::size_t>(got);
    }
}

void RunFork(int iteration) {
    int descriptors[2]{-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "creating the report pipe");
    sequenceCount = 0;
    for (auto& entry : sequence) entry = 0;
    inheritedValue = 0x1234;
    const int parentPid = getpid_nid_postfix();
    *__error_nid_postfix() = 73;
    const int child = fork_nid_postfix();
    const int forkError = *__error_nid_postfix();
    if (child == 0) {
        Require(forkError == 73, "child errno after fork");
        inheritedValue = 0x5678;
        ChildReport report{};
        report.result = child;
        report.pid = getpid_nid_postfix();
        report.parentPid = getppid_nid_postfix();
        report.error = *__error_nid_postfix();
        report.count = sequenceCount;
        for (int index = 0; index < 4; ++index) report.sequence[index] = sequence[index];
        report.inheritedAfter = inheritedValue;
        report.written = static_cast<int>(write_nid_postfix(descriptors[1], reinterpret_cast<const char*>(&report), sizeof(report)));
        ::_exit(ExpectedExit);
    }
    Require(child > 0, "fork returned the child pid");
    Require(forkError == 73, "parent errno after fork");
    Require(sequenceCount == 4, "parent atfork handler count");
    for (int index = 0; index < 4; ++index) Require(sequence[index] == ParentSequence[index], "parent atfork handler order");
    Require(inheritedValue == 0x1234, "parent memory unchanged by fork");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the child");
    Require(status == (ExpectedExit << 8), "child exit status");
    ChildReport report{};
    ReadAll(descriptors[0], &report, sizeof(report));
    Require(report.result == 0, "child fork result");
    Require(report.pid != parentPid, "child pid differs from parent");
    Require(report.parentPid == parentPid, "child parent pid");
    Require(report.error == 73, "child errno restored after handlers");
    Require(report.count == 4, "child atfork handler count");
    for (int index = 0; index < 4; ++index) Require(report.sequence[index] == ChildSequence[index], "child atfork handler order");
    Require(report.inheritedAfter == 0x5678, "child memory isolation");
    Require(report.written == static_cast<int>(sizeof(report)), "child report write");
    Require(close_nid_postfix(descriptors[0]) == 0, "closing report reader");
    Require(close_nid_postfix(descriptors[1]) == 0, "closing report writer");
    static_cast<void>(iteration);
}
#endif

}

int main() {
#ifdef _WIN32
    bool threw = false;
    try {
        fork_nid_postfix();
    } catch (const std::runtime_error& error) {
        threw = std::strstr(error.what(), "fork") != nullptr;
    }
    Require(threw, "fork on Windows throws");
    return 0;
#else
    Require(pthread_atfork_nid_postfix(PrepareA, ParentA, ChildA) == 0, "registering atfork A");
    Require(pthread_atfork_nid_postfix(PrepareB, ParentB, ChildB) == 0, "registering atfork B");
    RunFork(0);
    RunFork(1);
    return 0;
#endif
}

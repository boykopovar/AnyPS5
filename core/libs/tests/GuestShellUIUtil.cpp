#include "prx/libSceShellUIUtil/libSceShellUIUtil.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int NotInitialized = static_cast<int>(0x80BA0001u);
constexpr int InvalidArgument = static_cast<int>(0x80BA0020u);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ShellUIUtil: %s\n", message);
    std::abort();
}

const ShellUIUtilLaunchParameter* LaunchParameter(const std::uint32_t* words) {
    return reinterpret_cast<const ShellUIUtilLaunchParameter*>(words);
}

void CheckArguments() {
    const std::string longText(0x1000, 'a');
    const std::string longestText(0xFFF, 'a');
    std::vector<char> output(0x1000, 0);
    std::uint32_t size = 0;

    Require(sceShellUIUtilGetAppUrl(nullptr, "p", output.data(), 16, &size) == InvalidArgument, "GetAppUrl: null application");
    Require(sceShellUIUtilGetAppUrl("a", nullptr, output.data(), 16, &size) == InvalidArgument, "GetAppUrl: null parameter");
    Require(sceShellUIUtilGetAppUrl(longText.c_str(), "p", output.data(), 16, &size) == InvalidArgument, "GetAppUrl: long application");
    Require(sceShellUIUtilGetAppUrl("a", longText.c_str(), output.data(), 16, &size) == InvalidArgument, "GetAppUrl: long parameter");
    Require(sceShellUIUtilGetAppUrl("a", "p", output.data(), 0x1001, &size) == InvalidArgument, "GetAppUrl: capacity");
    Require(sceShellUIUtilGetAppUrl("a", "p", nullptr, 16, &size) == InvalidArgument, "GetAppUrl: null output");
    errno = 71;
    Require(sceShellUIUtilGetAppUrl(reinterpret_cast<const char*>(0x10), "p", output.data(), 16, &size) == InvalidArgument, "GetAppUrl: unreadable application");
    Require(errno == 71, "GetAppUrl: errno preserved for application");
    errno = 71;
    Require(sceShellUIUtilGetAppUrl("a", reinterpret_cast<const char*>(0x10), output.data(), 16, &size) == InvalidArgument, "GetAppUrl: unreadable parameter");
    Require(errno == 71, "GetAppUrl: errno preserved for parameter");
    errno = 71;
    Require(sceShellUIUtilGetAppUrl("a", "p", reinterpret_cast<char*>(0x10), 16, &size) == InvalidArgument, "GetAppUrl: unwritable output");
    Require(errno == 71, "GetAppUrl: errno preserved for output");
    errno = 71;
    Require(sceShellUIUtilGetAppUrl("a", "p", output.data(), 16, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidArgument, "GetAppUrl: unwritable outputSize");
    Require(errno == 71, "GetAppUrl: errno preserved for outputSize");
    Require(sceShellUIUtilGetAppUrl(longestText.c_str(), longestText.c_str(), nullptr, 0, nullptr) == NotInitialized,
        "GetAppUrl: the longest strings, no output, before Initialize");
    Require(sceShellUIUtilGetAppUrl("a", "p", output.data(), 0x1000, nullptr) == NotInitialized, "GetAppUrl: capacity 0x1000");

    const std::uint32_t good[2] = {8, 0};
    for (const std::uint32_t bad : {0u, 7u, 9u, 16u}) {
        const std::uint32_t words[2] = {bad, 0};
        Require(sceShellUIUtilLaunchByUri("u", LaunchParameter(words)) == InvalidArgument, "LaunchByUri: parameter size");
    }
    Require(sceShellUIUtilLaunchByUri(nullptr, LaunchParameter(good)) == InvalidArgument, "LaunchByUri: null uri");
    Require(sceShellUIUtilLaunchByUri("u", nullptr) == InvalidArgument, "LaunchByUri: null parameter");
    errno = 71;
    Require(sceShellUIUtilLaunchByUri(reinterpret_cast<const char*>(0x10), LaunchParameter(good)) == InvalidArgument, "LaunchByUri: unreadable uri");
    Require(errno == 71, "LaunchByUri: errno preserved for uri");
    errno = 71;
    Require(sceShellUIUtilLaunchByUri("u", reinterpret_cast<const ShellUIUtilLaunchParameter*>(0x10)) == InvalidArgument, "LaunchByUri: unreadable parameter");
    Require(errno == 71, "LaunchByUri: errno preserved");
    Require(sceShellUIUtilLaunchByUri(longText.c_str(), LaunchParameter(good)) == InvalidArgument, "LaunchByUri: long uri");
    Require(sceShellUIUtilLaunchByUri(longestText.c_str(), LaunchParameter(good)) == NotInitialized, "LaunchByUri before Initialize");

    std::vector<char> taskOutput(0x1000, 'x');
    Require(sceShellUIUtilLaunchTask(1, nullptr, taskOutput.data(), 0x1000) == InvalidArgument, "LaunchTask: null uri");
    Require(sceShellUIUtilLaunchTask(1, "u", taskOutput.data(), 0xFFF) == InvalidArgument, "LaunchTask: capacity");
    Require(sceShellUIUtilLaunchTask(1, "u", nullptr, 0x1000) == InvalidArgument, "LaunchTask: null output");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, reinterpret_cast<const char*>(0x10), taskOutput.data(), 0x1000) == InvalidArgument, "LaunchTask: unreadable uri");
    Require(errno == 71, "LaunchTask: errno preserved for uri");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", reinterpret_cast<char*>(0x10), 0x1000) == InvalidArgument, "LaunchTask: unwritable output");
    Require(errno == 71, "LaunchTask: errno preserved");
    Require(sceShellUIUtilLaunchTask(1, longText.c_str(), taskOutput.data(), 0x1000) == InvalidArgument, "LaunchTask: long uri");
    for (const char byte : taskOutput) Require(byte == 'x', "LaunchTask: a rejected call leaves the output");
    Require(sceShellUIUtilLaunchTask(1, "u", taskOutput.data(), 0x1000) == NotInitialized, "LaunchTask before Initialize");
    for (const char byte : taskOutput) Require(byte == 0, "LaunchTask clears the output before the service call");

    Require(sceShellUIUtilAbortTask(1) == NotInitialized, "AbortTask before Initialize");

    constexpr std::uint32_t largeCapacity = 0xFFFF0000u;
#ifdef _WIN32
    SYSTEM_INFO pageInfo{};
    GetSystemInfo(&pageInfo);
    const auto page = static_cast<std::size_t>(pageInfo.dwPageSize);
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", reinterpret_cast<char*>(0x10), largeCapacity) == InvalidArgument, "LaunchTask: unmapped large output");
    Require(errno == 71, "LaunchTask: errno preserved for unmapped large output");
    void* readonlyPage = VirtualAlloc(nullptr, page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(readonlyPage != nullptr, "allocate readonly LaunchTask page");
    std::memset(readonlyPage, 'y', page);
    DWORD previous = 0;
    Require(VirtualProtect(readonlyPage, page, PAGE_READONLY, &previous), "protect readonly LaunchTask page");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", static_cast<char*>(readonlyPage), largeCapacity) == InvalidArgument, "LaunchTask: readonly large output");
    Require(errno == 71, "LaunchTask: errno preserved for readonly large output");
    Require(VirtualProtect(readonlyPage, page, PAGE_READWRITE, &previous), "restore readonly LaunchTask page");
    for (std::size_t index = 0; index < page; ++index) Require(static_cast<char*>(readonlyPage)[index] == 'y', "LaunchTask: readonly large output unchanged");
    Require(VirtualFree(readonlyPage, 0, MEM_RELEASE), "release readonly LaunchTask page");
    void* pages = VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(pages != nullptr, "allocate straddling LaunchTask pages");
    std::memset(pages, 'z', 2 * page);
    Require(VirtualProtect(static_cast<char*>(pages) + page, page, PAGE_NOACCESS, &previous), "protect straddling LaunchTask tail");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", static_cast<char*>(pages) + page - 16, 0x1000) == InvalidArgument, "LaunchTask: straddling output");
    Require(errno == 71, "LaunchTask: errno preserved for straddling output");
    for (std::size_t index = 0; index < page; ++index) Require(static_cast<char*>(pages)[index] == 'z', "LaunchTask: straddling output leaves writable prefix");
    Require(VirtualProtect(static_cast<char*>(pages) + page, page, PAGE_READWRITE, &previous), "restore straddling LaunchTask tail");
    Require(VirtualFree(pages, 0, MEM_RELEASE), "release straddling LaunchTask pages");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0, "LaunchTask: page size");
    const auto page = static_cast<std::size_t>(pageSize);
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", reinterpret_cast<char*>(0x10), largeCapacity) == InvalidArgument, "LaunchTask: unmapped large output");
    Require(errno == 71, "LaunchTask: errno preserved for unmapped large output");
    void* readonlyPage = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(readonlyPage != MAP_FAILED, "allocate readonly LaunchTask page");
    std::memset(readonlyPage, 'y', page);
    Require(mprotect(readonlyPage, page, PROT_READ) == 0, "protect readonly LaunchTask page");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", static_cast<char*>(readonlyPage), largeCapacity) == InvalidArgument, "LaunchTask: readonly large output");
    Require(errno == 71, "LaunchTask: errno preserved for readonly large output");
    Require(mprotect(readonlyPage, page, PROT_READ | PROT_WRITE) == 0, "restore readonly LaunchTask page");
    for (std::size_t index = 0; index < page; ++index) Require(static_cast<char*>(readonlyPage)[index] == 'y', "LaunchTask: readonly large output unchanged");
    Require(munmap(readonlyPage, page) == 0, "release readonly LaunchTask page");
    void* pages = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED, "allocate straddling LaunchTask pages");
    std::memset(pages, 'z', 2 * page);
    Require(mprotect(static_cast<char*>(pages) + page, page, PROT_NONE) == 0, "protect straddling LaunchTask tail");
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", static_cast<char*>(pages) + page - 16, 0x1000) == InvalidArgument, "LaunchTask: straddling output");
    Require(errno == 71, "LaunchTask: errno preserved for straddling output");
    for (std::size_t index = 0; index < page; ++index) Require(static_cast<char*>(pages)[index] == 'z', "LaunchTask: straddling output leaves writable prefix");
    Require(mprotect(static_cast<char*>(pages) + page, page, PROT_READ | PROT_WRITE) == 0, "restore straddling LaunchTask tail");
    Require(munmap(pages, 2 * page) == 0, "release straddling LaunchTask pages");
#endif
    std::vector<char> multiChunk(0x2001, 'x');
    errno = 71;
    Require(sceShellUIUtilLaunchTask(1, "u", multiChunk.data(), static_cast<std::uint32_t>(multiChunk.size())) == NotInitialized, "LaunchTask: multi-chunk output");
    Require(errno == 71, "LaunchTask: errno preserved for multi-chunk output");
    for (const char byte : multiChunk) Require(byte == 0, "LaunchTask zeros every multi-chunk byte");
}

void CheckState() {
    Require(sceShellUIUtilTerminate() == NotInitialized, "Terminate before Initialize");
    const int first = sceShellUIUtilCreateTaskToken();
    Require(first >= 1, "CreateTaskToken starts at 1");
    Require(sceShellUIUtilCreateTaskToken() == first + 1, "CreateTaskToken counts up");
    Require(sceShellUIUtilInitialize() == 0, "Initialize");
    Require(sceShellUIUtilInitialize() == 0, "Initialize twice");
    Require(sceShellUIUtilCreateTaskToken() == first + 2, "CreateTaskToken does not depend on Initialize");
    Require(sceShellUIUtilTerminate() == 0, "Terminate");
    Require(sceShellUIUtilTerminate() == NotInitialized, "Terminate twice");
    Require(sceShellUIUtilAbortTask(1) == NotInitialized, "AbortTask after Terminate");
}

}

int main() {
    Require(sceShellUIUtilCreateTaskToken() == 1, "the first token is 1");
    CheckArguments();
    CheckState();
    std::puts("ShellUIUtil tests passed");
    return 0;
}

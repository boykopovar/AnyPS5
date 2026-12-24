#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/ThreadName.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#ifdef _WIN32
#include <string>
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <cstddef>
#include <fcntl.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t SceEsrch = static_cast<std::int32_t>(0x80020003u);
constexpr std::int32_t SceEfault = static_cast<std::int32_t>(0x8002000eu);
constexpr std::int32_t SceEnametoolong = static_cast<std::int32_t>(0x8002003fu);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "thread name check failed at line %u\n", location.line());
        std::abort();
    }
}

std::atomic<std::uint32_t> workerId{0};
std::atomic<bool> release{false};

void* APS5_VABI Worker(void*) {
    workerId.store(static_cast<std::uint32_t>(scePthreadGetthreadid()));
    while (!release.load()) scePthreadYield();
    return nullptr;
}

#ifdef _WIN32
void VerifyWin32ThreadName(const char* name, const std::wstring& expected) {
    using GetThreadDescriptionFunction = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    const HRESULT result = ThreadName::SetCurrent(name);
    Require(SUCCEEDED(result));
    const auto getThreadDescription = ThreadName::Resolve<GetThreadDescriptionFunction>("GetThreadDescription");
    if (result != S_FALSE && getThreadDescription != nullptr) {
        PWSTR description = nullptr;
        Require(SUCCEEDED(getThreadDescription(GetCurrentThread(), &description)));
        Require(description != nullptr);
        Require(std::wstring(description) == expected);
        LocalFree(description);
    }
}
#elif defined(__linux__)
std::string ReadTaskComm(int tid) {
    const auto path = "/proc/self/task/" + std::to_string(tid) + "/comm";
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    Require(file >= 0);
    char buffer[64];
    const ssize_t count = read(file, buffer, sizeof(buffer));
    Require(count >= 0);
    close(file);
    std::string comm(buffer, static_cast<std::size_t>(count));
    while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\0')) {
        comm.pop_back();
    }
    return comm;
}
#endif

void TestHostThreadName() {
#ifdef _WIN32
    Require(ThreadName::SetCurrent(nullptr) == E_INVALIDARG);
    VerifyWin32ThreadName("caf\xc3\xa9", L"caf\u00e9");
    VerifyWin32ThreadName("\xe3\x83\xa1\xe3\x82\xa4\xe3\x83\xb3", L"\u30e1\u30a4\u30f3");
    const std::string longName(72, 'x');
    const std::wstring expectedLong(72, L'x');
    VerifyWin32ThreadName(longName.c_str(), expectedLong);
    VerifyWin32ThreadName("\xff", L"\u00ff");
    VerifyWin32ThreadName("", L"");
#elif defined(__linux__)
    const int tid = static_cast<int>(syscall(SYS_gettid));
    Require(tid > 0);
    Require(ThreadName::SetTask(tid, nullptr) == EINVAL);
    Require(ThreadName::SetTask(tid, "task-before") == 0);
    Require(ReadTaskComm(tid) == "task-before");
    Require(ThreadName::SetTask(tid, "") == 0);
    Require(ReadTaskComm(tid).empty());
#endif
}

} // namespace

int main() {
    Pthread worker{};
    Require(scePthreadCreate(&worker, nullptr, Worker, nullptr, "name-test") == 0);
    while (workerId.load() == 0) scePthreadYield();

    char name[64];
    std::memset(name, 0xa5, sizeof(name));
    Require(sceKernelGetThreadName(workerId.load(), name) == 0);
    Require(std::strcmp(name, "name-test") == 0);
    Require(static_cast<unsigned char>(name[10]) == 0xa5);

    Require(scePthreadRename(worker, "abcdefghijklmnopqrstuvwxyz01234") == 0);
    Require(sceKernelGetThreadName(workerId.load(), name) == 0);
    Require(std::strlen(name) == 31);
    for (const char* tooLong : {"abcdefghijklmnopqrstuvwxyz012345", "abcdefghijklmnopqrstuvwxyz0123456789"}) {
        Require(scePthreadRename(worker, tooLong) == SceEnametoolong);
        Require(sceKernelGetThreadName(workerId.load(), name) == 0);
        Require(std::strcmp(name, "abcdefghijklmnopqrstuvwxyz01234") == 0);
    }

    Require(scePthreadRename(worker, reinterpret_cast<const char*>(0x1000)) == SceEfault);
    Require(sceKernelGetThreadName(workerId.load(), name) == 0);
    Require(std::strcmp(name, "abcdefghijklmnopqrstuvwxyz01234") == 0);

    Require(scePthreadRename(worker, "") == 0);
    std::memset(name, 0xa5, sizeof(name));
    Require(sceKernelGetThreadName(workerId.load(), name) == 0);
    Require(name[0] == '\0' && static_cast<unsigned char>(name[1]) == 0xa5);

    Pthread invalid = reinterpret_cast<Pthread>(0x12345);
    for (const char* bad : {"ok", "abcdefghijklmnopqrstuvwxyz0123456789", reinterpret_cast<const char*>(0x1000)}) {
        Require(scePthreadRename(invalid, bad) == SceEsrch);
    }

    Require(sceKernelGetThreadName(workerId.load(), nullptr) == SceEfault);
    Require(sceKernelGetThreadName(workerId.load(), reinterpret_cast<char*>(1)) == SceEfault);
    Require(sceKernelGetThreadName(99999999, name) == SceEsrch);
    Require(sceKernelGetThreadName(0, name) == SceEsrch);
    Require(sceKernelGetThreadName(99999999, nullptr) == SceEsrch);
    Require(sceKernelGetThreadName(99999999, reinterpret_cast<char*>(1)) == SceEsrch);

    release.store(true);
    Require(scePthreadJoin(worker, nullptr) == 0);
    Require(sceKernelGetThreadName(workerId.load(), name) == SceEsrch);

    char self[64];
    Require(sceKernelGetThreadName(static_cast<std::uint32_t>(scePthreadGetthreadid()), self) == 0);
    TestHostThreadName();
    return 0;
}

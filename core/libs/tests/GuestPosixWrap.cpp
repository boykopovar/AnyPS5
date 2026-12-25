#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include "prx/libc/include/RemoveTree.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

constexpr int Enoent = 2;
constexpr int Ebadf = 9;
constexpr int Enomem = 12;
constexpr int Efault = 14;
constexpr int Eexist = 17;
constexpr int Einval = 22;
constexpr int ClockMonotonicFast = 12;
constexpr std::uint32_t Unchanged = 0xffffffffu;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "WebKit wrapper check failed at line %u (guest errno %d)\n", location.line(), *__error_nid_postfix());
        std::abort();
    }
}

#ifndef _WIN32
std::string CapturedLog;

int CaptureLogLine(std::FILE*, const char* text, std::size_t length) {
    CapturedLog.append(text, length);
    *__error_nid_postfix() = 73;
    return 0;
}
#endif

bool Fails(std::int64_t result, int error) {
    return result == -1 && *__error_nid_postfix() == error;
}

template<typename TException, typename TAction> bool Throws(TAction action) {
    try {
        action();
    } catch (const TException&) {
        return true;
    }
    return false;
}

template<typename TAction>
bool Faults(TAction action, const char* function) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

void TestClockGettimeNp() {
    KernelTimespec first{};
    KernelTimespec second{};
    Require(clock_gettime_np(ClockMonotonicFast, &first) == 0 && clock_gettime_np(ClockMonotonicFast, &second) == 0);
    Require(first.tv_nsec >= 0 && first.tv_nsec < 1000000000 && second.tv_nsec >= 0 && second.tv_nsec < 1000000000);
    Require(second.tv_sec > first.tv_sec || (second.tv_sec == first.tv_sec && second.tv_nsec >= first.tv_nsec));
    KernelTimespec plain{};
    Require(clock_gettime_nid_postfix(ClockMonotonicFast, &plain) == 0 && plain.tv_sec >= second.tv_sec);
    Require(Fails(clock_gettime_np(3, &first), Einval));
}

void TestGetenvNp() {
    Require(setenv_nid_postfix("ANYPS5_GETENV_NP_TEST", "ja-JP", 1) == 0);
    char buffer[16];
    std::memset(buffer, 'x', sizeof(buffer));
    Require(getenv_np("ANYPS5_GETENV_NP_TEST", buffer, sizeof(buffer)) == 0 && std::strcmp(buffer, "ja-JP") == 0);
    std::memset(buffer, 'x', sizeof(buffer));
    Require(getenv_np("ANYPS5_GETENV_NP_TEST", buffer, 6) == 0 && std::strcmp(buffer, "ja-JP") == 0);
    std::memset(buffer, 'x', sizeof(buffer));
    Require(unsetenv_nid_postfix("ANYPS5_GETENV_NP_TEST") == 0);
    Require(getenv_np("ANYPS5_GETENV_NP_TEST", buffer, sizeof(buffer)) != 0 && buffer[0] == 'x');
    Require(setenv_nid_postfix("ANYPS5_GETENV_NP_TEST", "ja-JP", 1) == 0);
    Require(Throws<std::runtime_error>([&] { getenv_np("ANYPS5_GETENV_NP_TEST", buffer, 5); }));
    Require(Throws<std::invalid_argument>([&] { getenv_np(nullptr, buffer, sizeof(buffer)); }));
    Require(Throws<std::invalid_argument>([&] { getenv_np("ANYPS5_GETENV_NP_TEST", nullptr, sizeof(buffer)); }));
    errno = 73;
    Require(Throws<std::invalid_argument>([&] { getenv_np("ANYPS5_GETENV_NP_TEST", reinterpret_cast<char*>(0x10), sizeof(buffer)); }));
    Require(errno == 73);
    Require(unsetenv_nid_postfix("ANYPS5_GETENV_NP_TEST") == 0);
}

void TestSysinfoAndSetenvNp() {
    Require(Fails(setenv_np(nullptr, "1", 1), Einval));
    Require(Fails(setenv_np("A", nullptr, 1), Einval));
    errno = 73;
    Require(Throws<std::invalid_argument>([] { setenv_np(reinterpret_cast<const char*>(std::uintptr_t{0x10}), "1", 1); }));
    Require(errno == 73);
    Require(setenv_np("TOTAL_MEMORY_SIZE_ASSUMPTION", "3221225472", 1) == 0);
    Require(setenv_np("TOTAL_MEMORY_SIZE_ASSUMPTION", "4294967296", 0) == 0);
    char buffer[32]{};
    Require(getenv_np("TOTAL_MEMORY_SIZE_ASSUMPTION", buffer, sizeof(buffer)) == 0);
    Require(std::strcmp(buffer, "3221225472") == 0);
    Require(Fails(scePosixForWebKit_sysinfo(nullptr), Efault));
    struct PaddedSysinfo {
        PosixForWebKitSysinfo info{};
        std::uint32_t tail = 0xdeadbeefu;
    } output{};
    Require(scePosixForWebKit_sysinfo(&output.info) == 0);
    Require(output.info.total == 3221225472ULL && output.info.one == 1u && output.tail == 0xdeadbeefu);
    Require(setenv_np("TOTAL_MEMORY_SIZE_ASSUMPTION", "4294967296", 1) == 0);
    PosixForWebKitSysinfo cached{};
    Require(scePosixForWebKit_sysinfo(&cached) == 0);
    Require(cached.total == 3221225472ULL && cached.one == 1u);
    errno = 73;
    Require(Throws<std::invalid_argument>([] { scePosixForWebKit_sysinfo(reinterpret_cast<PosixForWebKitSysinfo*>(std::uintptr_t{0x10})); }));
    Require(errno == 73);
}

void TestMsetnameSchedAndMmapNp() {
    Require(msetname(nullptr, 0, nullptr) == 0);
    void* flex = nullptr;
    Require(sceKernelMapFlexibleMemory(&flex, 16384, 3, 0) == 0 && flex != nullptr);
    Require(msetname(flex, 16384, "Heap") == 0);
    VirtualQueryInfo query{};
    Require(sceKernelVirtualQuery(flex, 0, &query, sizeof(query)) == 0);
    Require(std::strcmp(query.name, "SceNKHeap") == 0);
    Require(msetname(flex, 16384, "SceNKCustom") == 0);
    Require(sceKernelVirtualQuery(flex, 0, &query, sizeof(query)) == 0);
    Require(std::strcmp(query.name, "SceNKCustom") == 0);
    errno = 73;
    Require(Throws<std::invalid_argument>([&] { msetname(flex, 16384, reinterpret_cast<const char*>(std::uintptr_t{0x10})); }));
    Require(errno == 73);
    Require(sceKernelReleaseFlexibleMemory(flex, 16384) == 0);

    Pthread self = pthread_self_nid_postfix();
    const int originalPriority = pthread_getprio_nid_postfix(self);
    KernelSchedParam param{896};
    *__error_nid_postfix() = 73;
    Require(pthread_setschedparam_np(self, 2, &param) == 0);
    Require(pthread_getprio_nid_postfix(self) == 896 && *__error_nid_postfix() == 73);
    param.sched_priority = originalPriority;
    Require(pthread_setschedparam_np(self, 2, &param) == 0);
    param.sched_priority = 100;
    *__error_nid_postfix() = 73;
    Require(pthread_setschedparam_np(self, 2, &param) == Einval && *__error_nid_postfix() == Einval);
    *__error_nid_postfix() = 73;
    Require(pthread_setschedparam_np(nullptr, 2, &param) == Einval && *__error_nid_postfix() == 73);
    *__error_nid_postfix() = 73;
    Require(Faults([&] { pthread_setschedparam_np(nullptr, 2, nullptr); }, "pthread_setschedparam_np"));
    Require(*__error_nid_postfix() == 73);
    *__error_nid_postfix() = 73;
    Require(Faults([&] { pthread_setschedparam_np(nullptr, 2, reinterpret_cast<const KernelSchedParam*>(std::uintptr_t{0x10})); }, "pthread_setschedparam_np"));
    Require(*__error_nid_postfix() == 73);
    *__error_nid_postfix() = 73;
    Require(Faults([&] { pthread_setschedparam_np(self, 2, nullptr); }, "pthread_setschedparam_np"));
    Require(*__error_nid_postfix() == 73);
    *__error_nid_postfix() = 73;
    Require(Faults([&] { pthread_setschedparam_np(self, 2, reinterpret_cast<const KernelSchedParam*>(std::uintptr_t{0x10})); }, "pthread_setschedparam_np"));
    Require(*__error_nid_postfix() == 73);
    Require(pthread_setschedparam_np(self, 0, &param) == pthread_setschedparam_nid_postfix(self, 0, &param));

    *__error_nid_postfix() = 0;
    Require(mmap_np(nullptr, 16384, 3, 0x1012, -1, 0, nullptr) == reinterpret_cast<void*>(-1));
    Require(*__error_nid_postfix() == Einval);
    *__error_nid_postfix() = 0;
    Require(mmap_np(nullptr, 16384, 3, (5 << 24) | 0x1002, -1, 0, nullptr) == reinterpret_cast<void*>(-1));
    Require(*__error_nid_postfix() == Einval);
    Require(Throws<std::runtime_error>([] { mmap_np(nullptr, 16384, 3, 0x1002, -1, 0, nullptr); }));
    Require(mmap_np(nullptr, 16384, 3, 1, -1, 0, nullptr) == reinterpret_cast<void*>(-1));
}

void TestMmapNpEnomem(const std::string& path) {
    std::ofstream(path, std::ios::binary) << std::string(16384, 'p');
    const int descriptor = open_nid_postfix(path.c_str(), 0, 0);
    Require(descriptor >= 0);
    void* mapped = mmap_np(nullptr, 16384, 1, 1, descriptor, 0, nullptr);
    Require(mapped != reinterpret_cast<void*>(-1));
#ifndef _WIN32
    CapturedLog.clear();
    LogSink().store(&CaptureLogLine, std::memory_order_release);
#endif
    *__error_nid_postfix() = 0;
    void* conflicting = mmap_np(mapped, 16384, 1, 0x91, descriptor, 0, nullptr);
    const int error = *__error_nid_postfix();
#ifndef _WIN32
    LogSink().store(nullptr, std::memory_order_release);
    Require(CapturedLog.find("sceKernelDebugRaiseException c1=0xa0020405 c2=0x00000000") != std::string::npos);
#endif
    Require(conflicting == reinterpret_cast<void*>(-1) && error == Enomem);
    Require(static_cast<const char*>(mapped)[16383] == 'p');
    Require(munmap_nid_postfix(mapped, 16384) == 0);
    Require(close_nid_postfix(descriptor) == 0);
}

}

int main() {
    TestClockGettimeNp();
    TestGetenvNp();
    TestSysinfoAndSetenvNp();
    TestMsetnameSchedAndMmapNp();
    const auto root = std::filesystem::path("anyps5-posix-wrap-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root));
    const auto file = (root / "data.bin").string();
    std::ofstream(file, std::ios::binary) << "abcdefgh";
    const auto missing = (root / "missing").string();
    TestMmapNpEnomem((root / "page.bin").string());

    const int descriptor = open_nid_postfix(file.c_str(), 0, 0);
    Require(descriptor >= 0);
    Require(__wrap_fchown(descriptor, Unchanged, Unchanged) == 0);
    Require(close_nid_postfix(descriptor) == 0);
    Require(Fails(__wrap_fchown(-1, Unchanged, Unchanged), Ebadf));

    const auto linked = (root / "linked.bin").string();
    Require(__wrap_link(file.c_str(), linked.c_str()) == 0 && std::filesystem::hard_link_count(file) == 2);
    Require(Fails(__wrap_link(file.c_str(), linked.c_str()), Eexist));
    Require(Fails(__wrap_link(missing.c_str(), (root / "other.bin").string().c_str()), Enoent));

    char target[64] = {};
    Require(Fails(__wrap_readlink(file.c_str(), target, sizeof(target)), Einval));
    Require(Fails(__wrap_readlink(missing.c_str(), target, sizeof(target)), Enoent));

    LibcStatvfs wrapped{};
    LibcStatvfs plain{};
    Require(__wrap_statvfs(root.string().c_str(), &wrapped) == 0 && statvfs_nid_postfix(root.string().c_str(), &plain) == 0);
    Require(wrapped.f_bsize != 0 && wrapped.f_bsize == plain.f_bsize && wrapped.f_namemax == plain.f_namemax && wrapped.f_fsid == plain.f_fsid);
    Require(Fails(__wrap_statvfs(missing.c_str(), &wrapped), Enoent));

    Require(Fails(__wrap_symlink("data.bin", linked.c_str()), Eexist));
    const auto symbolic = (root / "symbolic").string();
    if (__wrap_symlink("data.bin", symbolic.c_str()) == 0) {
        FileStat status{};
        Require(__wrap_readlink(symbolic.c_str(), target, sizeof(target)) == 8 && std::memcmp(target, "data.bin", 8) == 0);
        Require(lstat_nid_postfix(symbolic.c_str(), &status) == 0 && (status.st_mode & 0170000) == 0120000);
    }

    std::error_code error;
    RemoveTree(root, error);
    return 0;
}

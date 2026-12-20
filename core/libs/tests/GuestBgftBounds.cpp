#include "prx/libSceBgft/include/Api.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrInvalidArgument = static_cast<int>(0x80990004u);
constexpr int kErrNotSupported = static_cast<int>(0x80990006u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Bgft bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    std::byte* Guard() const {
        return base + pageSize;
    }
};

void TestInitBounds() {
    GuardSpan span;

    errno = 71;
    Require(sceBgftServiceInit(nullptr) == kErrInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceInit(reinterpret_cast<const BgftInitParam*>(span.Guard())) == kErrInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceInit(reinterpret_cast<const BgftInitParam*>(span.Guard() - sizeof(BgftInitParam) + 1)) == kErrInvalidArgument);
    Require(errno == 71);

    BgftInitParam param{};
    param.heap = nullptr;
    param.heapSize = 0x10000;
    auto* exactParam = span.Guard() - sizeof(BgftInitParam);
    std::memcpy(exactParam, &param, sizeof(param));

    errno = 71;
    Require(sceBgftServiceInit(reinterpret_cast<const BgftInitParam*>(exactParam)) == 0);
    Require(errno == 71);
    Require(sceBgftServiceTerm() == 0);

    errno = 71;
    Require(sceBgftServiceIntInit(reinterpret_cast<const BgftInitParam*>(span.Guard() - sizeof(BgftInitParam) + 1)) == kErrInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceIntInit(reinterpret_cast<const BgftInitParam*>(exactParam)) == 0);
    Require(errno == 71);
}

void TestRegisterTaskByStorageBounds() {
    GuardSpan paramSpan;
    GuardSpan contentSpan;
    GuardSpan text16Span;
    GuardSpan text32Span;
    GuardSpan text40Span;
    int32_t taskId = 0;

    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(nullptr, &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(paramSpan.Guard()), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(paramSpan.Guard() - sizeof(BgftStorageTaskParam) + 1), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    constexpr char kCid[] = "cid";
    constexpr char kT16[] = "t16";
    constexpr char kT32[] = "t32";
    constexpr char kT40[] = "t40";

    auto* exactCid = contentSpan.Guard() - sizeof(kCid);
    std::memcpy(exactCid, kCid, sizeof(kCid));
    auto* exactT16 = text16Span.Guard() - sizeof(kT16);
    std::memcpy(exactT16, kT16, sizeof(kT16));
    auto* exactT32 = text32Span.Guard() - sizeof(kT32);
    std::memcpy(exactT32, kT32, sizeof(kT32));
    auto* exactT40 = text40Span.Guard() - sizeof(kT40);
    std::memcpy(exactT40, kT40, sizeof(kT40));

    auto* exactParam = paramSpan.Guard() - sizeof(BgftStorageTaskParam);
    BgftStorageTaskParam task{};

    task.contentId = reinterpret_cast<const char*>(contentSpan.Guard());
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    GuardSpan unterminatedSpan;
    std::memset(unterminatedSpan.Guard() - 4, 'C', 4);
    task.contentId = reinterpret_cast<const char*>(unterminatedSpan.Guard() - 4);
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    task.contentId = reinterpret_cast<const char*>(exactCid);
    task.text16 = reinterpret_cast<const char*>(text16Span.Guard());
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    task.text16 = reinterpret_cast<const char*>(unterminatedSpan.Guard() - 4);
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    task.text16 = reinterpret_cast<const char*>(exactT16);
    task.text32 = reinterpret_cast<const char*>(unterminatedSpan.Guard() - 4);
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    task.text32 = reinterpret_cast<const char*>(exactT32);
    task.text40 = reinterpret_cast<const char*>(unterminatedSpan.Guard() - 4);
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrInvalidArgument);
    Require(errno == 71);

    task.text40 = reinterpret_cast<const char*>(exactT40);
    std::memcpy(exactParam, &task, sizeof(task));
    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorageEx(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrNotSupported);
    Require(errno == 71);

    errno = 71;
    Require(sceBgftServiceIntDownloadRegisterTaskByStorage(
        reinterpret_cast<const BgftStorageTaskParam*>(exactParam), &taskId) == kErrNotSupported);
    Require(errno == 71);
}

}

int main() {
    TestInitBounds();
    TestRegisterTaskByStorageBounds();
    Require(sceBgftServiceTerm() == 0);
    return 0;
}

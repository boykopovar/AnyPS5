#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "SceTypes.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif

static void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s (guest errno %d)\n", message, *__error_nid_postfix());
        std::exit(1);
    }
}

static bool Same(const KernelTimespec& actual, const KernelTimeval& expected) {
    return actual.tv_sec == expected.tv_sec && actual.tv_nsec == expected.tv_usec * 1000;
}

static void CheckTimes(const std::string& path, int fd, const KernelTimeval* expected) {
    FileStat byPath{}, byFd{}, byKernel{}, byAlias{};
    Require(stat_nid_postfix(path.c_str(), &byPath) == 0, "stat");
    Require(fstat_nid_disambig1_nid_postfix(fd, &byFd) == 0, "fstat");
    Require(sceKernelFstat(fd, &byKernel) == 0, "sceKernelFstat");
    Require(_fstat_nid_postfix(fd, &byAlias) == 0, "_fstat");
    for (const auto* status : {&byPath, &byFd, &byKernel, &byAlias}) {
        Require(Same(status->st_atim, expected[0]), "access time preserves microseconds");
        Require(Same(status->st_mtim, expected[1]), "modification time preserves microseconds");
    }
#ifdef _WIN32
    FILETIME access{}, modified{};
    Require(GetFileTime(reinterpret_cast<HANDLE>(_get_osfhandle(fd)), nullptr, &access, &modified), "native GetFileTime");
    const auto ticks = [](FILETIME time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    Require(ticks(access) == static_cast<std::uint64_t>(expected[0].tv_sec + 11644473600LL) * 10000000 + expected[0].tv_usec * 10,
        "native access time preserves microseconds");
    Require(ticks(modified) == static_cast<std::uint64_t>(expected[1].tv_sec + 11644473600LL) * 10000000 + expected[1].tv_usec * 10,
        "native modification time preserves microseconds");
#endif
}

#ifdef _WIN32
static std::uint64_t Ticks(const FILETIME& time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

static void CheckBirthtime(const std::string& path, int fd, std::uint64_t expected) {
    FILETIME creation{};
    Require(GetFileTime(reinterpret_cast<HANDLE>(_get_osfhandle(fd)), &creation, nullptr, nullptr), "native creation time");
    Require(Ticks(creation) == expected, "native birth time follows an earlier mtime and never advances");
    FileStat byPath{}, byFd{};
    Require(stat_nid_postfix(path.c_str(), &byPath) == 0, "stat birth time");
    Require(sceKernelFstat(fd, &byFd) == 0, "fstat birth time");
    for (const auto* status : {&byPath, &byFd}) {
        Require(status->st_birthtim.tv_sec == static_cast<std::int64_t>(expected / 10000000) - 11644473600LL &&
            status->st_birthtim.tv_nsec == static_cast<std::int64_t>(expected % 10000000) * 100, "guest birth time matches native metadata");
    }
}

template<typename TUpdate>
static void CheckBirthtimeUpdates(const std::string& path, int fd, TUpdate update) {
    const auto handle = CreateFileW(std::filesystem::path(path).c_str(), FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Require(handle != INVALID_HANDLE_VALUE, "open birth time fixture");
    constexpr std::uint64_t initial = 116444736000000000ULL + 2000000000ULL * 10000000 + 1234567;
    const FILETIME creation{static_cast<DWORD>(initial), static_cast<DWORD>(initial >> 32)};
    Require(SetFileTime(handle, &creation, nullptr, nullptr), "seed native birth time");
    const KernelTimeval later[2]{{1900000000, 654321}, {2100000000, 123456}};
    Require(update(later) == 0, "update later modification time");
    CheckTimes(path, fd, later);
    CheckBirthtime(path, fd, initial);
    const KernelTimeval earlier[2]{{1800000000, 1}, {2000000000, 123456}};
    Require(update(earlier) == 0, "update modification time less than a microsecond before birth");
    CheckTimes(path, fd, earlier);
    constexpr std::uint64_t lowered = initial - 7;
    CheckBirthtime(path, fd, lowered);
    const KernelTimeval equal[2]{{1700000000, 999999}, earlier[1]};
    Require(update(equal) == 0, "update equal modification time");
    CheckTimes(path, fd, equal);
    CheckBirthtime(path, fd, lowered);
    const KernelTimeval invalid[2]{{1600000000, 0}, {std::numeric_limits<std::int64_t>::max(), 0}};
    Require(update(invalid) != 0, "reject invalid modification time before changing birth");
    CheckTimes(path, fd, equal);
    CheckBirthtime(path, fd, lowered);
    FILETIME future{};
    GetSystemTimePreciseAsFileTime(&future);
    const auto futureTicks = Ticks(future) + 600ULL * 10000000;
    future = {static_cast<DWORD>(futureTicks), static_cast<DWORD>(futureTicks >> 32)};
    Require(SetFileTime(handle, &future, nullptr, nullptr), "seed future birth time");
    Require(CloseHandle(handle), "close birth time fixture");
    const auto before = std::chrono::system_clock::now();
    Require(update(nullptr) == 0, "current time lowers a future birth time");
    const auto after = std::chrono::system_clock::now();
    FILETIME nativeCreation{}, access{}, modified{};
    Require(GetFileTime(reinterpret_cast<HANDLE>(_get_osfhandle(fd)), &nativeCreation, &access, &modified), "read current native times");
    Require(Ticks(nativeCreation) == Ticks(access) && Ticks(access) == Ticks(modified), "current times share one snapshot including lowered birth");
    CheckBirthtime(path, fd, Ticks(modified));
    FileStat status{};
    Require(sceKernelFstat(fd, &status) == 0, "fstat current birth time");
    const auto recorded = std::chrono::seconds(status.st_birthtim.tv_sec) + std::chrono::nanoseconds(status.st_birthtim.tv_nsec);
    Require(recorded >= before.time_since_epoch() - std::chrono::seconds(1) &&
        recorded <= after.time_since_epoch() + std::chrono::seconds(1), "current birth time uses host clock");
}
#endif

int main() {
    const auto root = std::filesystem::path("anyps5-file-times-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Require(std::filesystem::create_directory(root), "create fixture directory");
    const auto path = (root / "file.txt").string();
    { std::ofstream file(path); file << "timestamp fixture"; }
    const int fd = open_nid_postfix(path.c_str(), 0, 0);
    Require(fd >= 0, "open read-only descriptor");

#ifdef _WIN32
    for (const auto update : {utimes_nid_postfix, lutimes_nid_postfix, sceKernelUtimes_nid_postfix}) {
        CheckBirthtimeUpdates(path, fd, [&](const KernelTimeval* times) { return update(path.c_str(), times); });
    }
    for (const auto update : {futimes_nid_postfix, sceKernelFutimes}) {
        CheckBirthtimeUpdates(path, fd, [&](const KernelTimeval* times) { return update(fd, times); });
    }
#endif

    const KernelTimeval first[2]{{1000000000, 123456}, {1000000001, 500000}};
    Require(utimes_nid_postfix(path.c_str(), first) == 0, "utimes fractional timestamp");
    CheckTimes(path, fd, first);
    const KernelTimeval second[2]{{1000000002, 1}, {1000000003, 999999}};
    Require(futimes_nid_postfix(fd, second) == 0, "futimes on read-only descriptor");
    CheckTimes(path, fd, second);
    const auto* unmapped = reinterpret_cast<const KernelTimeval*>(std::uintptr_t{0x10});
    for (const auto update : {utimes_nid_postfix, lutimes_nid_postfix}) {
        *__error_nid_postfix() = 0;
        Require(update(path.c_str(), unmapped) == -1 && *__error_nid_postfix() == 14, "unreadable times fault in utimes and lutimes");
    }
    *__error_nid_postfix() = 0;
    Require(futimes_nid_postfix(fd, unmapped) == -1 && *__error_nid_postfix() == 14, "unreadable times fault in futimes");
    Require(sceKernelUtimes_nid_postfix(path.c_str(), unmapped) == static_cast<int>(0x8002000eu), "unreadable times fault in sceKernelUtimes");
    Require(sceKernelFutimes(fd, unmapped) == static_cast<int>(0x8002000eu), "unreadable times fault in sceKernelFutimes");
    CheckTimes(path, fd, second);
    Require(sceKernelUtimes_nid_postfix(path.c_str(), first) == 0, "sceKernelUtimes fractional timestamp");
    CheckTimes(path, fd, first);
    Require(lutimes_nid_postfix(path.c_str(), second) == 0, "lutimes fractional timestamp");
    CheckTimes(path, fd, second);

    for (int index = 0; index < 2; ++index) {
        for (const auto micros : {-1LL, 1000000LL}) {
            KernelTimeval invalid[2]{first[0], first[1]};
            invalid[index].tv_usec = micros;
            Require(utimes_nid_postfix(path.c_str(), invalid) == -1 && *__error_nid_postfix() == 22, "utimes rejects invalid microseconds");
            Require(futimes_nid_postfix(fd, invalid) == -1 && *__error_nid_postfix() == 22, "futimes rejects invalid microseconds");
            Require(sceKernelUtimes_nid_postfix(path.c_str(), invalid) == static_cast<int>(0x80020016u), "sceKernelUtimes rejects invalid microseconds");
            Require(lutimes_nid_postfix(path.c_str(), invalid) == -1 && *__error_nid_postfix() == 22, "lutimes rejects invalid microseconds");
            CheckTimes(path, fd, second);
        }
    }

    const KernelTimeval invalidBeforePath[2]{{1000000000, -1}, {1000000001, 0}};
    for (const char* pathless : {static_cast<const char*>(nullptr), ""}) {
        Require(utimes_nid_postfix(pathless, invalidBeforePath) == -1 && *__error_nid_postfix() == 22, "utimes checks microseconds before the path");
        Require(lutimes_nid_postfix(pathless, invalidBeforePath) == -1 && *__error_nid_postfix() == 22, "lutimes checks microseconds before the path");
        Require(sceKernelUtimes_nid_postfix(pathless, invalidBeforePath) == static_cast<int>(0x80020016u), "sceKernelUtimes checks microseconds before the path");
    }
    Require(utimes_nid_postfix(nullptr, nullptr) == -1 && *__error_nid_postfix() == 14, "utimes still reports EFAULT for a null path");
    Require(utimes_nid_postfix("", nullptr) == -1 && *__error_nid_postfix() == 2, "utimes still reports ENOENT for an empty path");

#ifdef _WIN32
    const auto handle = CreateFileW(std::filesystem::path(path).c_str(), FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    Require(handle != INVALID_HANDLE_VALUE, "open native timestamp handle");
    constexpr std::uint64_t ticks = 116444736000000000ULL + 1000000000ULL * 10000000 + 1234567;
    const FILETIME precise{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    Require(SetFileTime(handle, &precise, &precise, &precise), "set native 100-nanosecond timestamps");
    FILE_BASIC_INFO native{};
    Require(GetFileInformationByHandleEx(handle, FileBasicInfo, &native, sizeof(native)), "read native basic info");
    FileStat status{};
    Require(stat_nid_postfix(path.c_str(), &status) == 0, "stat native timestamps");
    Require(status.st_birthtim.tv_sec == 1000000000 && status.st_birthtim.tv_nsec == 123456700, "creation time retains native precision");
    Require(status.st_atim.tv_sec == 1000000000 && status.st_atim.tv_nsec == 123456700, "access time retains native precision");
    Require(status.st_mtim.tv_sec == 1000000000 && status.st_mtim.tv_nsec == 123456700, "modification time retains native precision");
    Require(status.st_ctim.tv_sec == native.ChangeTime.QuadPart / 10000000 - 11644473600LL &&
        status.st_ctim.tv_nsec == native.ChangeTime.QuadPart % 10000000 * 100, "change time uses native metadata change time");
    Require(CloseHandle(handle), "close native timestamp handle");

    const KernelTimeval preEpoch[2]{{-1, 500000}, {0, 1}};
    Require(utimes_nid_postfix(path.c_str(), preEpoch) == 0, "timestamps around Unix epoch");
    CheckTimes(path, fd, preEpoch);
    Require(utimes_nid_postfix(path.c_str(), first) == 0, "restore valid times");
    for (const auto seconds : {std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max(), -11644473601LL, -11644473600LL}) {
        const KernelTimeval invalid[2]{first[0], {seconds, 0}};
        Require(utimes_nid_postfix(path.c_str(), invalid) == -1 && *__error_nid_postfix() == 22, "reject unrepresentable Windows timestamp");
        Require(futimes_nid_postfix(fd, invalid) == -1 && *__error_nid_postfix() == 22, "futimes rejects unrepresentable Windows timestamp");
        CheckTimes(path, fd, first);
    }
#endif

    const auto before = std::chrono::system_clock::now();
    Require(futimes_nid_postfix(fd, nullptr) == 0, "futimes current time");
    const auto after = std::chrono::system_clock::now();
    FileStat now{};
    Require(stat_nid_postfix(path.c_str(), &now) == 0, "stat current time");
    const auto recorded = std::chrono::seconds(now.st_mtim.tv_sec) + std::chrono::nanoseconds(now.st_mtim.tv_nsec);
    Require(recorded >= before.time_since_epoch() - std::chrono::seconds(1) &&
        recorded <= after.time_since_epoch() + std::chrono::seconds(1), "null times use current clock");
    Require(utimes_nid_postfix(path.c_str(), nullptr) == 0, "utimes current time");
    Require(close_nid_postfix(fd) == 0, "close fixture descriptor");

    const auto directory = (root / "directory").string();
    Require(std::filesystem::create_directory(directory), "create timestamp directory");
    const int directoryFd = open_nid_postfix(directory.c_str(), 0, 0);
    Require(directoryFd >= 0, "open directory descriptor");
#ifdef _WIN32
    for (const auto update : {utimes_nid_postfix, lutimes_nid_postfix, sceKernelUtimes_nid_postfix}) {
        CheckBirthtimeUpdates(directory, directoryFd, [&](const KernelTimeval* times) { return update(directory.c_str(), times); });
    }
    for (const auto update : {futimes_nid_postfix, sceKernelFutimes}) {
        CheckBirthtimeUpdates(directory, directoryFd, [&](const KernelTimeval* times) { return update(directoryFd, times); });
    }
#endif
    Require(utimes_nid_postfix(directory.c_str(), first) == 0, "directory utimes");
    FileStat directoryStatus{};
    Require(stat_nid_postfix(directory.c_str(), &directoryStatus) == 0 && Same(directoryStatus.st_mtim, first[1]), "directory stat precision");
    Require(futimes_nid_postfix(directoryFd, second) == 0, "directory futimes");
    Require(sceKernelFstat(directoryFd, &directoryStatus) == 0 && Same(directoryStatus.st_mtim, second[1]), "directory fstat precision");
    Require(close_nid_postfix(directoryFd) == 0, "close directory descriptor");

    Require(utimes_nid_postfix((root / "missing").string().c_str(), first) == -1 && *__error_nid_postfix() == 2, "missing path reports ENOENT");
    Require(lutimes_nid_postfix(nullptr, first) == -1 && *__error_nid_postfix() == 14, "lutimes rejects null path");
    Require(lutimes_nid_postfix("", first) == -1 && *__error_nid_postfix() == 2, "lutimes rejects empty path");
    Require(lutimes_nid_postfix((root / "missing").string().c_str(), first) == -1 && *__error_nid_postfix() == 2, "lutimes missing path reports ENOENT");
    Require(utimes_nid_postfix(path.c_str(), second) == 0, "utimes target to second");
    std::error_code symlinkError;
    const auto linkPath = (root / "link.txt").string();
#ifdef _WIN32
    if (!CreateSymbolicLinkW(std::filesystem::path(linkPath).c_str(), std::filesystem::path(path).c_str(),
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        symlinkError = std::error_code(GetLastError(), std::system_category());
    }
#else
    std::filesystem::create_symlink(path, linkPath, symlinkError);
#endif
    if (!symlinkError) {
        Require(lutimes_nid_postfix(linkPath.c_str(), first) == 0, "lutimes modifies symlink");
        FileStat targetStatus{};
        Require(stat_nid_postfix(path.c_str(), &targetStatus) == 0 && Same(targetStatus.st_mtim, second[1]), "target file unchanged");
#ifdef _WIN32
        const HANDLE handle = CreateFileW(std::filesystem::path(linkPath).c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Require(handle != INVALID_HANDLE_VALUE, "open symlink");
        FILETIME modified{};
        Require(GetFileTime(handle, nullptr, nullptr, &modified), "get symlink time");
        CloseHandle(handle);
        const auto ticks = [](FILETIME time) {
            return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        Require(ticks(modified) == static_cast<std::uint64_t>(first[1].tv_sec + 11644473600LL) * 10000000 + first[1].tv_usec * 10,
            "symlink mtime updated");
#else
        FileStat linkStatus{};
        Require(lstat_nid_postfix(linkPath.c_str(), &linkStatus) == 0 && Same(linkStatus.st_mtim, first[1]), "symlink mtime updated");
#endif
        Require(unlink_nid_postfix(linkPath.c_str()) == 0, "remove the symlink");
    }
    int pipe[2];
    Require(pipe_nid_postfix(pipe) == 0, "create pipe");
    FileStat pipeStatus{};
    Require(sceKernelFstat(pipe[0], &pipeStatus) == 0, "pipe stat still works");
    Require(futimes_nid_postfix(pipe[0], first) == -1 && *__error_nid_postfix() == 22, "pipe timestamp update fails");
    Require(futimes_nid_postfix(pipe[1], first) == -1 && *__error_nid_postfix() == 22, "pipe write end timestamp update fails");
    const KernelTimeval invalidUsec[2] = {{first[0].tv_sec, -1}, {first[1].tv_sec, 0}};
    Require(futimes_nid_postfix(pipe[0], invalidUsec) == -1 && *__error_nid_postfix() == 22, "negative usec rejected in futimes");
    Require(futimes_nid_postfix(-1, first) == -1 && *__error_nid_postfix() == 9, "bad file descriptor in futimes");
    Require(close_nid_postfix(pipe[0]) == 0 && close_nid_postfix(pipe[1]) == 0, "close pipe");
    const auto throughFile = (root / "file.txt" / "child").string();
    for (const auto update : {utimes_nid_postfix, lutimes_nid_postfix}) {
        Require(update(throughFile.c_str(), first) == -1 && *__error_nid_postfix() == 20, "a path through a file reports ENOTDIR");
    }
#ifdef _WIN32
    const auto fileLink = (root / "file-link.txt").string();
    const auto directoryLink = (root / "directory-link").string();
    const auto danglingLink = (root / "dangling-link").string();
    const auto createLink = [](const std::string& link, const std::string& target, DWORD flags) {
        wchar_t full[MAX_PATH];
        GetFullPathNameW(std::filesystem::path(target).c_str(), MAX_PATH, full, nullptr);
        return CreateSymbolicLinkW(std::filesystem::path(link).c_str(), full, flags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
    };
    if (createLink(fileLink, path, 0) && createLink(directoryLink, directory, SYMBOLIC_LINK_FLAG_DIRECTORY) &&
        createLink(danglingLink, (root / "missing").string(), 0)) {
        const auto modified = [](const char* name, bool link) {
            FileStat status{};
            Require((link ? lstat_nid_postfix(name, &status) : stat_nid_postfix(name, &status)) == 0, "stat a link fixture");
            return status.st_mtim.tv_sec;
        };
        Require(utimes_nid_postfix(fileLink.c_str(), first) == 0 && modified(path.c_str(), false) == first[1].tv_sec, "utimes follows a file link");
        Require(modified(fileLink.c_str(), true) != first[1].tv_sec, "utimes leaves the file link alone");
        Require(utimes_nid_postfix(directoryLink.c_str(), second) == 0 && modified(directory.c_str(), false) == second[1].tv_sec,
            "utimes follows a directory link");
        Require(utimes_nid_postfix(danglingLink.c_str(), first) == -1 && *__error_nid_postfix() == 2, "utimes through a dangling link reports ENOENT");
        Require(lutimes_nid_postfix(directoryLink.c_str(), first) == 0 && modified(directoryLink.c_str(), true) == first[1].tv_sec &&
            modified(directory.c_str(), false) == second[1].tv_sec, "lutimes changes a directory link and not its target");
        Require(lutimes_nid_postfix(danglingLink.c_str(), first) == 0 && modified(danglingLink.c_str(), true) == first[1].tv_sec,
            "lutimes changes a dangling link");
        const auto throughLink = fileLink + "/child";
        for (const auto update : {utimes_nid_postfix, lutimes_nid_postfix}) {
            Require(update(throughLink.c_str(), first) == -1 && *__error_nid_postfix() == 20, "a path through a file link reports ENOTDIR");
        }
        Require(RemoveDirectoryW(std::filesystem::path(directoryLink).c_str()) && DeleteFileW(std::filesystem::path(fileLink).c_str()) &&
            DeleteFileW(std::filesystem::path(danglingLink).c_str()), "remove the link fixtures");
    }
#endif
#ifdef _WIN32
    DeleteFileW(std::filesystem::path(linkPath).c_str());
#endif
    const auto escapePath = std::filesystem::path("..") / (root.filename().string() + "-escape.txt");
    {
        std::ofstream escape(escapePath);
        escape << "escape fixture";
    }
    const auto escapeTime = std::filesystem::last_write_time(escapePath);
    const auto inRootPath = std::filesystem::path(root.filename().string() + "-inroot.txt");
    {
        std::ofstream inroot(inRootPath);
        inroot << "in-root fixture";
    }
    const int descriptor = sceKernelOpen(root.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(descriptor >= 0, "open guest directory descriptor");
    const KernelTimeval escapeTimes[2]{{1600000000, 0}, {1600000001, 0}};
    const auto escapeName = "../../" + escapePath.filename().string();
    const int escaped = futimesat_nid_postfix(descriptor, escapeName.c_str(), escapeTimes);
    Require(std::filesystem::last_write_time(escapePath) == escapeTime, "dirfd-relative .. does not leave the guest root");
    Require(escaped == -1 && *__error_nid_postfix() == 2, "dirfd-relative .. reports ENOENT for the clamped target");
    const KernelTimeval inRootTimes[2]{{1700000000, 0}, {1700000001, 0}};
    Require(futimesat_nid_postfix(descriptor, ("../../" + inRootPath.filename().string()).c_str(), inRootTimes) == 0, "dirfd-relative .. reaches the guest root");
    FileStat inRootStatus{};
    Require(stat_nid_postfix(inRootPath.string().c_str(), &inRootStatus) == 0 && Same(inRootStatus.st_mtim, inRootTimes[1]),
        "dirfd-relative .. updates the in-root target");
    Require(close_nid_postfix(descriptor) == 0, "close guest directory descriptor");
    const int rootDescriptor = sceKernelOpen("/", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(rootDescriptor >= 0, "open guest root descriptor");
    const auto inRootTime = std::filesystem::last_write_time(inRootPath);
    const KernelTimeval rootedTimes[2]{{1750000000, 0}, {1750000001, 0}};
    for (const auto argument : {"\\" + inRootPath.filename().string(), std::string("\\\\server\\share\\x")}) {
        *__error_nid_postfix() = 0;
        Require(futimesat_nid_postfix(rootDescriptor, argument.c_str(), rootedTimes) == -1 && *__error_nid_postfix() == 2,
            "a leading backslash dirfd argument reports ENOENT");
    }
    Require(std::filesystem::last_write_time(inRootPath) == inRootTime, "a leading backslash dirfd argument leaves the guest-root file alone");
    Require(close_nid_postfix(rootDescriptor) == 0, "close guest root descriptor");
#ifndef _WIN32
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto linkRoot = std::filesystem::path("anyps5-futimesat-link-root-" + stamp);
    const auto linkRootTarget = std::filesystem::path("anyps5-futimesat-link-target-" + stamp + ".txt");
    const auto linkSubDirectory = linkRoot / "sub";
    Require(std::filesystem::create_directories(linkSubDirectory), "create link-root fixture");
    { std::ofstream file(linkRootTarget); file << "guest root target"; }
    { std::ofstream file(linkSubDirectory / "target.txt"); file << "descriptor target"; }
    const auto linkSubTime = std::filesystem::last_write_time(linkSubDirectory / "target.txt");
    std::error_code linkError;
    std::filesystem::create_directory_symlink("../..", linkSubDirectory / "link", linkError);
    Require(!linkError, "link the descriptor to the guest root");
    const int linkDescriptor = sceKernelOpen(linkSubDirectory.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(linkDescriptor >= 0, "open the link-root descriptor");
    const KernelTimeval linkTimes[2]{{1800000000, 0}, {1800000001, 0}};
    const std::string linkArgument = "link/../" + linkRootTarget.filename().string();
    Require(futimesat_nid_postfix(linkDescriptor, linkArgument.c_str(), linkTimes) == 0, "dirfd-relative .. after a root link resolves");
    FileStat linkStatus{};
    Require(stat_nid_postfix(linkRootTarget.string().c_str(), &linkStatus) == 0 && Same(linkStatus.st_mtim, linkTimes[1]),
        "a root link clamps .. to the guest root target");
    Require(std::filesystem::last_write_time(linkSubDirectory / "target.txt") == linkSubTime, "a root link leaves the descriptor target alone");
    Require(close_nid_postfix(linkDescriptor) == 0, "close the link-root descriptor");
    Require(std::filesystem::remove(linkRootTarget), "remove the link-root target fixture");
    Require(std::filesystem::remove_all(linkRoot) != 0, "remove the link-root fixture");

    const auto anchorRoot = std::filesystem::path("anyps5-futimesat-anchor-root-" + stamp);
    const auto anchorTarget = std::filesystem::path("anyps5-futimesat-anchor-target-" + stamp + ".txt");
    const auto anchorSubDirectory = anchorRoot / "sub";
    Require(std::filesystem::create_directories(anchorSubDirectory), "create anchor-root fixture");
    { std::ofstream file(anchorTarget); file << "anchored root target"; }
    { std::ofstream file(anchorSubDirectory / "target.txt"); file << "anchored descriptor target"; }
    const auto anchorSubTime = std::filesystem::last_write_time(anchorSubDirectory / "target.txt");
    std::error_code anchorError;
    std::filesystem::create_directory_symlink("../..", anchorSubDirectory / "link", anchorError);
    Require(!anchorError, "link the anchored descriptor to the guest root");
    const int anchorDescriptor = sceKernelOpen(anchorSubDirectory.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(anchorDescriptor >= 0, "open the anchor-root descriptor");
    BlockPathAlias_nid_no_patch(anchorRoot.string().c_str());
    const KernelTimeval anchorTimes[2]{{1900000000, 0}, {1900000001, 0}};
    const std::string anchorArgument = "link/../" + anchorTarget.filename().string();
    Require(futimesat_nid_postfix(anchorDescriptor, anchorArgument.c_str(), anchorTimes) == 0, "anchored dirfd-relative .. after a root link resolves");
    FileStat anchorStatus{};
    Require(stat_nid_postfix(anchorTarget.string().c_str(), &anchorStatus) == 0 && Same(anchorStatus.st_mtim, anchorTimes[1]),
        "an anchored root link clamps .. to the guest root target");
    Require(std::filesystem::last_write_time(anchorSubDirectory / "target.txt") == anchorSubTime, "an anchored root link leaves the descriptor target alone");
    Require(close_nid_postfix(anchorDescriptor) == 0, "close the anchor-root descriptor");
    Require(std::filesystem::remove(anchorTarget), "remove the anchor-root target fixture");
    Require(std::filesystem::remove_all(anchorRoot) != 0, "remove the anchor-root fixture");

    const auto unmappedDirectory = std::filesystem::canonical(std::filesystem::current_path()).parent_path() / ("anyps5-futimesat-unmapped-" + stamp);
    Require(std::filesystem::create_directory(unmappedDirectory), "create unmapped fixture");
    { std::ofstream file(unmappedDirectory / "hidden.txt"); file << "host target"; }
    const auto unmappedTime = std::filesystem::last_write_time(unmappedDirectory / "hidden.txt");
    const auto unmappedLink = std::filesystem::path("anyps5-futimesat-unmapped-link-" + stamp);
    std::error_code unmappedError;
    std::filesystem::create_directory_symlink(unmappedDirectory, unmappedLink, unmappedError);
    Require(!unmappedError, "link the unmapped fixture");
    const int unmappedDescriptor = sceKernelOpen(unmappedLink.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(unmappedDescriptor >= 0, "open the unmapped descriptor");
    const KernelTimeval unmappedTimes[2]{{2000000000, 0}, {2000000001, 0}};
    Require(futimesat_nid_postfix(unmappedDescriptor, "hidden.txt", unmappedTimes) == 0, "an unmapped descriptor updates its own file");
    Require(std::filesystem::last_write_time(unmappedDirectory / "hidden.txt") != unmappedTime, "an unmapped descriptor updates the file in its host directory");
    const auto unmappedEscape = std::filesystem::path("anyps5-futimesat-unmapped-secret-" + stamp + ".txt");
    { std::ofstream file(unmappedDirectory.parent_path() / unmappedEscape); file << "host secret"; }
    const auto unmappedEscapeTime = std::filesystem::last_write_time(unmappedDirectory.parent_path() / unmappedEscape);
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(unmappedDescriptor, ("../" + unmappedEscape.filename().string()).c_str(), unmappedTimes) == -1 && *__error_nid_postfix() == 2,
        "an unmapped descriptor rejects a parent traversal");
    Require(std::filesystem::last_write_time(unmappedDirectory.parent_path() / unmappedEscape) == unmappedEscapeTime,
        "an unmapped descriptor does not update a host parent file");
    Require(std::filesystem::remove(unmappedDirectory.parent_path() / unmappedEscape), "remove the unmapped escape fixture");
    Require(close_nid_postfix(unmappedDescriptor) == 0, "close the unmapped descriptor");
    Require(unlink_nid_postfix(unmappedLink.string().c_str()) == 0, "remove the unmapped link");
    Require(std::filesystem::remove_all(unmappedDirectory) != 0, "remove the unmapped fixture");

    const auto confinedDirectory = std::filesystem::canonical(std::filesystem::current_path()).parent_path() / ("anyps5-futimesat-confined-" + stamp);
    Require(std::filesystem::create_directory(confinedDirectory), "create confined fixture");
    Require(std::filesystem::create_directories(confinedDirectory / "inner"), "create confined inner fixture");
    { std::ofstream file(confinedDirectory / "hidden.txt"); file << "host target"; }
    const auto confinedTime = std::filesystem::last_write_time(confinedDirectory / "hidden.txt");
    const auto confinedSecretName = "anyps5-futimesat-confined-secret-" + stamp + ".txt";
    const auto confinedSecret = confinedDirectory.parent_path() / confinedSecretName;
    { std::ofstream file(confinedSecret); file << "host secret"; }
    const auto confinedSecretTime = std::filesystem::last_write_time(confinedSecret);
    std::error_code confinedError;
    std::filesystem::create_directory_symlink(".", confinedDirectory / "self", confinedError);
    Require(!confinedError, "link the confined descriptor directory to itself");
    std::filesystem::create_directory_symlink(".", confinedDirectory / "inner" / "self", confinedError);
    Require(!confinedError, "link the confined inner directory to itself");
    std::filesystem::create_directory_symlink("inner", confinedDirectory / "childlink", confinedError);
    Require(!confinedError, "link the confined child directory");
    const auto confinedLink = std::filesystem::path("anyps5-futimesat-confined-link-" + stamp);
    std::filesystem::create_directory_symlink(confinedDirectory, confinedLink, confinedError);
    Require(!confinedError, "link the confined fixture");
    const int confinedDescriptor = sceKernelOpen(confinedLink.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(confinedDescriptor >= 0, "open the confined descriptor");
    const KernelTimeval confinedTimes[2]{{2700000000, 0}, {2700000001, 0}};
    const std::string confinedEscape = "self/../" + confinedSecretName;
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(confinedDescriptor, confinedEscape.c_str(), confinedTimes) == -1 && *__error_nid_postfix() == 2,
        "a confined descriptor rejects a symlinked parent traversal");
    *__error_nid_postfix() = 0;
    Require(openat_nid_postfix(confinedDescriptor, confinedEscape.c_str(), SCE_KERNEL_O_RDONLY) == -1 && *__error_nid_postfix() == 2,
        "a confined descriptor rejects a symlinked parent traversal in openat");
    FileStat confinedStatus{};
    *__error_nid_postfix() = 0;
    Require(fstatat_nid_postfix(confinedDescriptor, confinedEscape.c_str(), &confinedStatus, 0) == -1 && *__error_nid_postfix() == 2,
        "a confined descriptor rejects a symlinked parent traversal in fstatat");
    const std::string confinedNested = "inner/self/../../" + confinedSecretName;
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(confinedDescriptor, confinedNested.c_str(), confinedTimes) == -1 && *__error_nid_postfix() == 2,
        "a confined descriptor rejects a nested symlinked parent traversal");
    Require(std::filesystem::last_write_time(confinedSecret) == confinedSecretTime, "a confined descriptor leaves the host parent file alone");
    Require(futimesat_nid_postfix(confinedDescriptor, "hidden.txt", confinedTimes) == 0, "a confined descriptor updates its own file");
    Require(std::filesystem::last_write_time(confinedDirectory / "hidden.txt") != confinedTime, "a confined descriptor updates the file in its host directory");
    Require(futimesat_nid_postfix(confinedDescriptor, "self/hidden.txt", confinedTimes) == 0, "a confined descriptor follows a child link");
    Require(futimesat_nid_postfix(confinedDescriptor, "childlink/../hidden.txt", confinedTimes) == 0, "a confined descriptor allows a parent step inside its directory");
    Require(futimesat_nid_postfix(confinedDescriptor, "inner/../hidden.txt", confinedTimes) == 0, "a confined descriptor allows a lexical parent step at its directory");
    const std::filesystem::path confinedSpelling = confinedDirectory.parent_path() / ("anyps5-futimesat-confined-alias-" + stamp);
    std::filesystem::create_directory_symlink(confinedDirectory, confinedSpelling, confinedError);
    Require(!confinedError, "link the confined descriptor directory spelling");
    std::filesystem::path confinedResolved;
    Require(ResolvePathInDirectory_nid_no_patch(confinedSpelling, confinedEscape.c_str(), confinedResolved) == 2,
        "a symlinked descriptor spelling rejects a symlinked parent traversal");
    Require(ResolvePathInDirectory_nid_no_patch(confinedSpelling, "hidden.txt", confinedResolved) == 0,
        "a symlinked descriptor spelling resolves its child");
    Require(std::filesystem::remove(confinedSpelling), "remove the confined descriptor directory spelling");
    Require(std::filesystem::last_write_time(confinedDirectory.parent_path() / confinedSecretName) == confinedSecretTime,
        "a confined descriptor never updates the host parent file");
    Require(sceKernelClose(confinedDescriptor) == 0, "close the confined descriptor");
    Require(unlink_nid_postfix(confinedLink.string().c_str()) == 0, "remove the confined link");
    Require(std::filesystem::remove(confinedSecret), "remove the confined secret fixture");
    Require(std::filesystem::remove_all(confinedDirectory) != 0, "remove the confined fixture");

    const auto slashRoot = std::filesystem::path("anyps5-futimesat-backslash-" + stamp);
    const auto slashWrongDirectory = slashRoot / "a" / "b";
    const auto slashRealDirectory = slashRoot / std::string("a\\b");
    Require(std::filesystem::create_directories(slashWrongDirectory), "create backslash fixture");
    Require(std::filesystem::create_directories(slashRealDirectory), "create the literal backslash directory");
    { std::ofstream file(slashWrongDirectory / "target.txt"); file << "wrong target"; }
    { std::ofstream file(slashRealDirectory / "target.txt"); file << "real target"; }
    const auto slashWrongTime = std::filesystem::last_write_time(slashWrongDirectory / "target.txt");
    const auto slashRealTime = std::filesystem::last_write_time(slashRealDirectory / "target.txt");
    const auto slashLink = slashRoot / "link";
    std::error_code slashError;
    std::filesystem::create_directory_symlink(std::filesystem::absolute(slashRealDirectory), slashLink, slashError);
    Require(!slashError, "link the literal backslash directory");
    const int slashDescriptor = sceKernelOpen(slashLink.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(slashDescriptor >= 0, "open the backslash descriptor");
    const KernelTimeval slashTimes[2]{{2200000000, 0}, {2200000001, 0}};
    Require(futimesat_nid_postfix(slashDescriptor, "target.txt", slashTimes) == 0, "a descriptor spelling with a backslash keeps its host identity");
    Require(std::filesystem::last_write_time(slashRealDirectory / "target.txt") != slashRealTime, "a backslash descriptor updates its own directory");
    Require(std::filesystem::last_write_time(slashWrongDirectory / "target.txt") == slashWrongTime, "a backslash descriptor does not update the alternate directory");
    Require(close_nid_postfix(slashDescriptor) == 0, "close the backslash descriptor");
    Require(std::filesystem::remove_all(slashRoot) != 0, "remove the backslash fixture");

    const auto parentRoot = std::filesystem::path("anyps5-futimesat-linkparent-" + stamp);
    const auto parentSub = parentRoot / "sub";
    const auto parentActual = parentRoot / "actual";
    const auto parentBackslash = parentActual / std::string("a\\b");
    Require(std::filesystem::create_directories(parentSub), "create link-parent descriptor directory");
    Require(std::filesystem::create_directories(parentBackslash), "create link-parent backslash target directory");
    { std::ofstream file(parentActual / "target.txt"); file << "link target parent"; }
    { std::ofstream file(parentSub / "target.txt"); file << "descriptor target"; }
    const auto parentSubTime = std::filesystem::last_write_time(parentSub / "target.txt");
    std::error_code parentError;
    std::filesystem::create_directory_symlink(std::filesystem::absolute(parentBackslash), parentSub / "link", parentError);
    Require(!parentError, "link the backslash target directory");
    const int parentDescriptor = sceKernelOpen(parentSub.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(parentDescriptor >= 0, "open the link-parent descriptor");
    const KernelTimeval parentTimes[2]{{2400000000, 0}, {2400000001, 0}};
    Require(futimesat_nid_postfix(parentDescriptor, "link/../target.txt", parentTimes) == 0, "dirfd-relative .. after a backslash link resolves");
    FileStat parentStatus{};
    Require(stat_nid_postfix((parentActual / "target.txt").string().c_str(), &parentStatus) == 0 && Same(parentStatus.st_mtim, parentTimes[1]),
        "a backslash link resolves .. to the link target's parent");
    Require(std::filesystem::last_write_time(parentSub / "target.txt") == parentSubTime, "a backslash link leaves the descriptor target alone");
    Require(close_nid_postfix(parentDescriptor) == 0, "close the link-parent descriptor");
    Require(std::filesystem::remove_all(parentRoot) != 0, "remove the link-parent fixture");

#ifndef __APPLE__
    const auto longRoot = std::filesystem::path("anyps5-futimesat-long-" + stamp);
    const auto longDirectory = longRoot / std::string(70, 'a') / std::string(70, 'b');
    std::string longArgument(250, 'c');
    auto longTargetDirectory = longDirectory / std::string(250, 'c');
    for (const char fill : {'d', 'e', 'f'}) {
        longArgument += "/" + std::string(250, fill);
        longTargetDirectory /= std::string(250, fill);
    }
    longArgument += "/target.txt";
    const auto longTarget = longTargetDirectory / "target.txt";
    Require(longDirectory.generic_string().size() + longArgument.size() + 2 >= 1024, "the long fixture reaches the guest path limit");
    Require(std::filesystem::create_directories(longTargetDirectory), "create the long fixture");
    { std::ofstream file(longTarget); file << "long target"; }
    const auto longTime = std::filesystem::last_write_time(longTarget);
    const int longDescriptor = sceKernelOpen(longDirectory.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(longDescriptor >= 0, "open the long fixture descriptor");
    const KernelTimeval longTimes[2]{{2300000000, 0}, {2300000001, 0}};
    Require(futimesat_nid_postfix(longDescriptor, longArgument.c_str(), longTimes) == 0, "a long relative argument is measured without the descriptor prefix");
    Require(std::filesystem::last_write_time(longTarget) != longTime, "the long relative argument updates its target");
    Require(close_nid_postfix(longDescriptor) == 0, "close the long fixture descriptor");
    Require(std::filesystem::remove_all(longRoot) != 0, "remove the long fixture");
#endif

    const auto missingRoot = std::filesystem::path("anyps5-futimesat-noparent-" + stamp);
    const std::string missingLead = missingRoot.generic_string();
    const std::size_t missingFill = 298 - missingLead.size() - 183;
    Require(missingFill >= 1 && missingFill <= 255, "the missing fixture fits the 300-byte descriptor prefix");
    const auto missingDirectory = missingRoot / std::string(90, 'g') / std::string(90, 'h') / std::string(missingFill, 'i');
    Require(missingDirectory.generic_string().size() + 2 == 300, "the missing fixture descriptor prefix is 300 bytes");
    Require(std::filesystem::create_directories(missingDirectory), "create the missing fixture descriptor directory");
    const int missingDescriptor = sceKernelOpen(missingDirectory.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(missingDescriptor >= 0, "open the missing fixture descriptor");
    const KernelTimeval missingTimes[2]{{2500000000, 0}, {2500000001, 0}};
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(missingDescriptor, std::string(256, 'z').c_str(), missingTimes) == -1 && *__error_nid_postfix() == 63,
        "a long final component with an existing parent directory reports ENAMETOOLONG");
#ifndef __APPLE__
    const std::string missingArgument =
        std::string(253, 'j') + "/" + std::string(253, 'k') + "/" + std::string(252, 'l') + "/" + std::string(256, 'z');
    Require(missingArgument.size() == 1017, "the missing fixture argument stays under the 1024-byte limit");
    Require(missingArgument.rfind('/') != std::string::npos && missingArgument.size() - missingArgument.rfind('/') - 1 >= 256,
        "the missing fixture final component exceeds 255 bytes");
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(missingDescriptor, missingArgument.c_str(), missingTimes) == -1 && *__error_nid_postfix() == 2,
        "a long argument with a missing parent reports the host operation's ENOENT");
#endif
    Require(close_nid_postfix(missingDescriptor) == 0, "close the missing fixture descriptor");
    Require(std::filesystem::remove_all(missingRoot) != 0, "remove the missing fixture");

    const auto prefixRoot = std::filesystem::path("anyps5-futimesat-prefix-" + stamp);
    const auto prefixDirectory = prefixRoot / "inner";
    const auto prefixShadow = std::filesystem::path("anyps5-futimesat-prefix-shadow-" + stamp);
    Require(std::filesystem::create_directories(prefixDirectory), "create the prefix fixture descriptor directory");
    Require(std::filesystem::create_directory(prefixShadow), "create the prefix fixture shadow directory");
    { std::ofstream file(prefixDirectory / "target.txt"); file << "prefix target"; }
    const auto prefixTime = std::filesystem::last_write_time(prefixDirectory / "target.txt");
    const int prefixDescriptor = sceKernelOpen(prefixDirectory.string().c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    Require(prefixDescriptor >= 0, "open the prefix fixture descriptor");
    const std::string prefixComponent(300, 'p');
    const std::string prefixSpelling = "anyps5-futimesat-prefix-step-" + stamp;
    const std::string prefixMount = "/" + prefixSpelling + "/" + prefixComponent;
    AddPathAlias_nid_no_patch(prefixMount.c_str(), std::filesystem::canonical(prefixDirectory).string().c_str());
    AddPathAlias_nid_no_patch(prefixRoot.generic_string().c_str(), std::filesystem::canonical(prefixShadow).string().c_str());
    const KernelTimeval prefixTimes[2]{{2600000000, 0}, {2600000001, 0}};
    *__error_nid_postfix() = 0;
    Require(futimesat_nid_postfix(prefixDescriptor, "target.txt", prefixTimes) == 0,
        "a descriptor spelling with a component over 255 bytes does not underflow the recursive length check");
    Require(std::filesystem::last_write_time(prefixDirectory / "target.txt") != prefixTime,
        "a descriptor spelling with a component over 255 bytes reaches its host target");
    RemovePathAlias_nid_no_patch(prefixMount.c_str());
    RemovePathAlias_nid_no_patch(prefixRoot.generic_string().c_str());
    Require(close_nid_postfix(prefixDescriptor) == 0, "close the prefix fixture descriptor");
    Require(std::filesystem::remove_all(prefixRoot) != 0, "remove the prefix fixture");
    Require(std::filesystem::remove_all(prefixShadow) != 0, "remove the prefix fixture shadow");
#endif
    Require(std::filesystem::remove(escapePath), "remove escape fixture");
    Require(std::filesystem::remove(inRootPath), "remove in-root fixture");
    std::filesystem::remove_all(root);
}

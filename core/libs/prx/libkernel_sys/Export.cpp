#include "prx/libkernel/include/LibKernelSysProviders.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/stat.h>
#include <cerrno>
#include <ctime>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/FilesystemForwards.hpp"
#include "prx/libc/include/GuestFileName.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/File/include/DescriptorControl.hpp"
#include "prx/libc/include/CreationMask.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <sys/stat.h>
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif
#endif

namespace {

struct FilesystemLinkForwardsRegistration {
    FilesystemLinkForwardsRegistration() {
        static const FilesystemLinkForwards_nid_no_patch forwards{link_nid_postfix, symlink_nid_postfix, readlink_nid_postfix};
        RegisterFilesystemLinkForwards_nid_no_patch(&forwards);
    }
    ~FilesystemLinkForwardsRegistration() { RegisterFilesystemLinkForwards_nid_no_patch(nullptr); }
    FilesystemLinkForwardsRegistration(const FilesystemLinkForwardsRegistration&) = delete;
    FilesystemLinkForwardsRegistration& operator=(const FilesystemLinkForwardsRegistration&) = delete;
};

const FilesystemLinkForwardsRegistration linkRegistration;

#ifdef _WIN32
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
static void IgnoreInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {}
static int GuestFstat(int fd, bool* withoutVnode = nullptr) {
    const auto previous = _set_thread_local_invalid_parameter_handler(IgnoreInvalidParameter);
    struct _stat64 status{};
    const int result = ::_fstat64(fd, &status);
    _set_thread_local_invalid_parameter_handler(previous);
    if (result == 0 && withoutVnode != nullptr) *withoutVnode = (status.st_mode & _S_IFMT) == _S_IFIFO;
    return result;
}
#endif

constexpr int GuestEnoent = 2;
constexpr int GuestEperm = 1;
constexpr int GuestEsrch = 3;
constexpr int GuestEio = 5;
constexpr int GuestEbadf = 9;
constexpr int GuestEnomem = 12;
constexpr int GuestEfault = 14;
constexpr int GuestEnotblk = 15;
constexpr int GuestEnotdir = 20;
constexpr int GuestEisdir = 21;
constexpr int GuestEinval = 22;
constexpr int GuestErange = 34;
constexpr int GuestEexist = 17;
constexpr int GuestExdev = 18;
constexpr int GuestEdeadlk = 11;
constexpr int GuestEopnotsupp = 45;
constexpr int GuestEagain = 35;
constexpr int GuestEnosys = 78;
constexpr int GuestEloop = 62;
constexpr int GuestEnametoolong = 63;
constexpr int GuestEnotempty = 66;
constexpr int GuestEoverflow = 84;
constexpr std::uint64_t TerminalSetControlling = 0x20007461;
constexpr int GuestAtFdcwd = -100;
constexpr int GuestAtRemovedir = 0x800;
constexpr std::size_t GuestPathMax = 1024;
constexpr std::size_t GuestNameMax = 255;

constexpr int PcLinkMax = 1;
constexpr int PcNameMax = 4;
constexpr int PcPathMax = 5;
constexpr int PcPipeBuf = 6;
constexpr int PcChownRestricted = 7;
constexpr int PcNoTrunc = 8;
constexpr int PcAllocSizeMin = 10;
constexpr int PcFileSizeBits = 12;
constexpr int PcRecIncrXferSize = 14;
constexpr int PcRecMaxXferSize = 15;
constexpr int PcRecMinXferSize = 16;
constexpr int PcRecXferAlign = 17;
constexpr int PcSymlinkMax = 18;
constexpr int PcMinHoleSize = 21;
constexpr int PcAsyncIo = 53;
constexpr std::int64_t PosixAsynchronousIo = 200112;
constexpr int PcPrioIo = 54;
constexpr int PcSyncIo = 55;
constexpr int PcAclExtended = 59;
constexpr int PcAclPathMax = 60;
constexpr int PcMacPresent = 63;
constexpr int PcAclNfs4 = 64;
constexpr int GuestAtSymlinkNofollow = 0x0200;
constexpr int GuestAtSymlinkFollow = 0x0400;

int GuestFileError(int error) {
    switch (error) {
    case ENOENT: return GuestEnoent;
    case EACCES: return 13;
    case ENOTDIR: return 20;
    case EINVAL: return GuestEinval;
    case EPERM: return GuestEperm;
    case EROFS: return 30;
    case ENAMETOOLONG: return GuestEnametoolong;
    case EIO: return GuestEio;
#ifdef ELOOP
    case ELOOP: return GuestEloop;
#endif
    default: return GuestEio;
    }
}

std::int64_t Fail(int error) {
    *__error_nid_no_patch() = error;
    return -1;
}

constexpr int KenvGet = 0;
constexpr int KenvSet = 1;
constexpr int KenvUnset = 2;
constexpr int KenvDump = 3;
constexpr std::size_t KenvNameLength = 128;

std::int64_t PathConfigurationValue(int name) {
    switch (name) {
    case PcLinkMax: return 32767;
    case PcNameMax: return static_cast<std::int64_t>(GuestNameMax);
    case PcPathMax: return static_cast<std::int64_t>(GuestPathMax);
    case PcPipeBuf: return 512;
    case PcChownRestricted: return 1;
    case PcNoTrunc: return 1;
    case PcFileSizeBits: return 64;
    case PcRecMaxXferSize: return -1;
    case PcSymlinkMax: return static_cast<std::int64_t>(GuestPathMax);
    case PcPrioIo: return 0;
    case PcSyncIo: return 0;
    case PcAllocSizeMin: return 65536;
    case PcRecIncrXferSize: return 65536;
    case PcRecMinXferSize: return 65536;
    case PcRecXferAlign: return 16384;
    case PcMinHoleSize: return 65536;
    case PcAclExtended: return 0;
    case PcAclPathMax: return 3;
    case PcMacPresent: return 0;
    case PcAclNfs4: return 0;
    default: return Fail(GuestEinval);
    }
}

int CopyPath(const char*& path, std::string& copy) {
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return error;
    path = copy.c_str();
    return copy.empty() ? GuestEnoent : 0;
}

int GuestError(const std::error_code& error) {
    const auto condition = error.default_error_condition();
    if (condition == std::errc::resource_unavailable_try_again) return GuestEagain;
    if (condition == std::errc::resource_deadlock_would_occur) return GuestEdeadlk;
    if (condition == std::errc::too_many_symbolic_link_levels) return GuestEloop;
    if (condition == std::errc::filename_too_long) return GuestEnametoolong;
    if (condition == std::errc::directory_not_empty) return GuestEnotempty;
    if (condition == std::errc::value_too_large) return GuestEoverflow;
    const int value = condition.value();
    return value > 0 && value <= 34 ? value : GuestEio;
}

std::int64_t CopyLinkTarget(const std::string& target, char* buffer, std::size_t size) {
    const auto count = std::min(size, target.size());
    if (count != 0 && (buffer == nullptr || !GuestCopyOut_nid_no_patch(buffer, target.data(), count))) return Fail(GuestEfault);
    return static_cast<std::int64_t>(count);
}

std::filesystem::path HostLongPath(const std::filesystem::path& native) {
    std::error_code error;
    auto verbatim = NativeVerbatimPath_nid_no_patch(native, error);
    if (error || !verbatim.native().starts_with(std::filesystem::path(R"(\\?\)").native())) return native;
    return verbatim;
}

bool DirectoryIsEmpty(const std::filesystem::path& directory, std::error_code& error) {
#ifdef _WIN32
    WIN32_FIND_DATAW entry{};
    const HANDLE find = ::FindFirstFileW((directory.wstring() + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        error.assign(static_cast<int>(::GetLastError()), std::system_category());
        return false;
    }
    bool empty = true;
    do {
        const std::wstring_view name(entry.cFileName);
        if (name != L"." && name != L"..") empty = false;
    } while (empty && ::FindNextFileW(find, &entry));
    ::FindClose(find);
    return empty;
#else
    return std::filesystem::is_empty(directory, error);
#endif
}

bool HasNonDirectoryPrefix(const std::filesystem::path& native) {
    std::error_code error;
    for (auto prefix = native.parent_path(); prefix.has_relative_path(); prefix = prefix.parent_path()) {
        const auto link = LinkPrefixState_nid_no_patch(prefix);
        if (link != LinkPrefix_nid_no_patch::Resolves) return link == LinkPrefix_nid_no_patch::BlockedByFile;
        const auto status = std::filesystem::status(prefix, error);
        if (std::filesystem::exists(status)) return !std::filesystem::is_directory(status);
    }
    return false;
}

void RequireGuestOwner(const char* call, std::uint32_t uid, std::uint32_t gid) {
    constexpr std::uint32_t Unchanged = 0xFFFFFFFFu;
    if (uid != 0 && uid != Unchanged) NotImplemented_nid_no_patch((std::string(call) + ": an owner other than the guest user").c_str());
    if (gid != 0 && gid != Unchanged) NotImplemented_nid_no_patch((std::string(call) + ": a group other than the guest group").c_str());
}

bool IsSymbolicLink(const std::filesystem::path& native) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(native.wstring().c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    std::error_code error;
    return std::filesystem::is_symlink(std::filesystem::symlink_status(native, error));
#endif
}

bool IsWindowsLink([[maybe_unused]] const std::filesystem::path& path) {
#ifdef _WIN32
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(HostLongPath(path).c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return false;
    FindClose(search);
    return (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
        (entry.dwReserved0 == IO_REPARSE_TAG_SYMLINK || entry.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
#else
    return false;
#endif
}

bool ReadSymbolicLinkTarget(const std::filesystem::path& native, std::filesystem::path& target) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(native.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return false;
    std::string text;
    if (!File::WindowsSymbolicLink::Read(native, text, "link")) return false;
    target = std::filesystem::path(reinterpret_cast<const char8_t*>(text.c_str()));
    return true;
#else
    std::error_code error;
    if (!std::filesystem::is_symlink(std::filesystem::symlink_status(native, error))) return false;
    target = std::filesystem::read_symlink(native, error);
    if (error) throw std::system_error(error, "link: read_symlink");
    return true;
#endif
}

int SymbolicLinkLimitError(const std::filesystem::path& native, bool followLast, std::filesystem::path* resolved = nullptr) {
    constexpr int MaxSymbolicLinks = 32;
    std::vector<std::filesystem::path> pending;
    const auto push = [&pending](const std::filesystem::path& path) {
        const std::vector<std::filesystem::path> parts(path.begin(), path.end());
        pending.insert(pending.end(), parts.rbegin(), parts.rend());
    };
    push(native.relative_path());
    std::filesystem::path current = native.root_path();
    int links = 0;
    while (!pending.empty()) {
        const auto part = pending.back();
        pending.pop_back();
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            std::error_code error;
            if (!std::filesystem::is_directory(current, error)) return 0;
            current = current.parent_path();
            continue;
        }
        const auto next = current / part;
        std::filesystem::path target;
        if ((followLast || !pending.empty()) && ReadSymbolicLinkTarget(next, target)) {
            if (++links > MaxSymbolicLinks) return GuestEloop;
            if (target.has_root_path()) current = target.root_path();
            push(target.relative_path());
            continue;
        }
        current = next;
    }
    if (resolved != nullptr) {
        const bool trailingSeparator = !native.has_filename();
        *resolved = current;
        if (trailingSeparator) *resolved /= "";
    }
    return 0;
}

int LeavesGuestFolders(int resolveError) {
    constexpr int GuestEacces = 13;
    return resolveError == GuestEacces ? resolveError : 0;
}

std::int64_t ReadNativeLink(const std::filesystem::path& requested, char* buffer, std::size_t size, bool checkContainment) {
    if (AppArchiveOnly_nid_no_patch(requested)) return Fail(GuestEinval);
    auto resolved = requested;
    if (const int error = SymbolicLinkLimitError(requested, false, &resolved)) return Fail(error);
    const auto native = HostLongPath(requested);
    resolved = HostLongPath(resolved);
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(resolved.wstring().c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        std::string target;
        if (!File::WindowsSymbolicLink::Read(resolved, target, "readlink") && !File::WindowsSymbolicLink::ReadJunction(resolved, target, "readlink"))
            return Fail(GuestEinval);
        if (checkContainment) {
            auto preferred = std::filesystem::path(reinterpret_cast<const char8_t*>(target.c_str()));
            preferred.make_preferred();
            const std::filesystem::path targetPath(preferred.native());
            if (const int refusal = LeavesGuestFolders(ReadLinkTargetError_nid_no_patch(requested, targetPath))) return Fail(refusal);
        }
        return CopyLinkTarget(GuestFileName::FromHost(target), buffer, size);
    }
#endif
    std::error_code error;
    const auto status = std::filesystem::symlink_status(resolved, error);
    if (status.type() == std::filesystem::file_type::not_found && AppArchiveHasFilePrefix_nid_no_patch(requested)) return Fail(GuestEnotdir);
    if (error)
        return Fail(error == std::errc::no_such_file_or_directory && HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestError(error));
    if (status.type() == std::filesystem::file_type::not_found)
        return Fail(HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestEnoent);
    if (!std::filesystem::is_symlink(status)) return Fail(GuestEinval);
    const auto target = std::filesystem::read_symlink(resolved, error);
    if (error) return Fail(GuestError(error));
    if (checkContainment) {
        if (const int refusal = LeavesGuestFolders(ReadLinkTargetError_nid_no_patch(requested, target))) return Fail(refusal);
    }
#ifdef _WIN32
    return CopyLinkTarget(target.generic_string(), buffer, size);
#else
    return CopyLinkTarget(target.native(), buffer, size);
#endif
}

bool HasLongComponent(std::string_view path) {
    for (std::size_t start = 0; start < path.size();) {
        const auto end = std::min(path.find('/', start), path.size());
        if (end - start > GuestNameMax) {
            if (start == 0) return true;
            std::filesystem::path prefix;
            if (ResolvePathError_nid_no_patch(std::string(path.substr(0, start)).c_str(), prefix, false, true)) return false;
            if (AppArchiveOnly_nid_no_patch(prefix)) return AppArchiveHasDirectory_nid_no_patch(prefix);
            std::error_code error;
            return std::filesystem::is_directory(prefix, error);
        }
        start = end + 1;
    }
    return false;
}

bool HostFollowsGuestTarget(const char* created, const char* target, const std::filesystem::path& native) {
    auto directory = native.parent_path();
    for (const auto& part : std::filesystem::path(GuestFileName::ToHost(target))) {
        if (part.empty() || part == ".") continue;
        if (part != "..") {
            directory /= part;
            continue;
        }
        std::error_code error;
        if (!std::filesystem::is_directory(directory, error) || IsSymbolicLink(directory)) return false;
        directory = directory.parent_path();
    }
    const std::string_view link(created);
    const auto separator = link.find_last_of("/\\");
    std::string guest = separator == std::string_view::npos ? std::string(".") : std::string(link.substr(0, separator == 0 ? 1 : separator));
    guest += '/';
    guest += target;
    std::filesystem::path resolved;
    if (ResolvePathError_nid_no_patch(guest.c_str(), resolved)) return false;
    const auto trimmed = [](std::filesystem::path path) {
        path = path.lexically_normal();
        if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
        return path;
    };
    return trimmed(resolved) == trimmed(directory);
}

bool IsDotOrDotDot(std::string_view path) {
    while (!path.empty() && (path.back() == '/' || path.back() == '\\')) path.remove_suffix(1);
    const auto separator = path.find_last_of("/\\");
    const auto component = path.substr(separator == std::string_view::npos ? 0 : separator + 1);
    return component == "." || component == "..";
}

#ifdef _WIN32
std::error_code ReplaceEmptyDirectory(const std::filesystem::path& source, const std::filesystem::path& destination, const std::error_code& refused) {
    static std::atomic<std::uint64_t> next{0};
    const auto aside = destination.parent_path() / (".renameat-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(next.fetch_add(1)));
    if (RenameNative_nid_no_patch(destination, aside, false)) return refused;
    std::error_code listing;
    const bool empty = std::filesystem::is_empty(aside, listing);
    if (!empty || RenameNative_nid_no_patch(source, destination, false)) {
        const auto restored = RenameNative_nid_no_patch(aside, destination, false);
        if (restored) return restored;
        return empty || listing ? refused : std::make_error_code(std::errc::directory_not_empty);
    }
    std::error_code ignored;
    std::filesystem::remove(aside, ignored);
    return {};
}
#endif

int RenamePath(const std::filesystem::path& source, const std::filesystem::path& destination, bool guestDestination) {
    namespace fs = std::filesystem;
    std::error_code error;
    const auto sourceStatus = fs::symlink_status(source, error);
    if (error && error != std::errc::no_such_file_or_directory) return FilesystemError(error);
    const bool sourceIsLink = fs::is_symlink(sourceStatus) || IsWindowsLink(source);
    if (sourceStatus.type() == fs::file_type::not_found && !sourceIsLink)
        return HasNonDirectoryPrefix(source) ? GuestEnotdir : GuestEnoent;

    const auto parent = destination.parent_path().empty() ? fs::path(".") : destination.parent_path();
    error.clear();
    const auto parentStatus = fs::status(parent, error);
    if (error) return FilesystemError(error);
    if (!fs::exists(parentStatus))
        return HasNonDirectoryPrefix(destination) ? GuestEnotdir : GuestEnoent;
    if (!fs::is_directory(parentStatus)) return GuestEnotdir;

    error.clear();
    const auto destinationStatus = fs::symlink_status(destination, error);
    if (error && error != std::errc::no_such_file_or_directory) return FilesystemError(error);
    const bool destinationIsLink = fs::is_symlink(destinationStatus) || IsWindowsLink(destination);
    const bool destinationExists = destinationStatus.type() != fs::file_type::not_found || destinationIsLink;
    const bool sourceIsDirectory = fs::is_directory(sourceStatus) && !sourceIsLink;
    const bool destinationIsDirectory = destinationExists && fs::is_directory(destinationStatus) && !destinationIsLink;
    bool sameFile = false;
    if (destinationExists) {
        error.clear();
        sameFile = fs::equivalent(source, destination, error);
        if (error == std::errc::no_such_file_or_directory) error.clear();
        if (error) return FilesystemError(error);
        if (!sameFile && sourceIsDirectory && !destinationIsDirectory) return GuestEnotdir;
        if (!sameFile && !sourceIsDirectory && destinationIsDirectory) return GuestEisdir;
    }
    if (sourceIsDirectory && !sameFile) {
        error.clear();
        const auto canonicalSource = fs::weakly_canonical(source, error);
        if (error) return FilesystemError(error);
        const auto canonicalDestination = fs::weakly_canonical(destination, error);
        if (error) return FilesystemError(error);
        const auto relative = canonicalDestination.lexically_relative(canonicalSource);
        if (!relative.empty() && *relative.begin() != "..") return GuestEinval;
    }
    if (guestDestination && (!sameFile || sourceIsLink || destinationIsLink))
        if (const int linkError = MovedLinksError_nid_no_patch(source, destination)) return linkError;
#ifdef _WIN32
    if (destinationExists && IsOtherHardLink_nid_no_patch(source, destination)) return 0;
    if (destinationExists && !sameFile && destinationIsDirectory) {
        error.clear();
        if (!fs::is_empty(destination, error)) {
            return error ? FilesystemError(error) : GuestEnotempty;
        }
    }
#endif

    error = RenameNative_nid_no_patch(source, destination, destinationExists && !sameFile);
#ifdef _WIN32
    const bool refused = error.category() == std::system_category() && (error.value() == ERROR_ACCESS_DENIED || error.value() == ERROR_ALREADY_EXISTS);
    if (refused && !sameFile && sourceIsDirectory && destinationIsDirectory)
        error = ReplaceEmptyDirectory(source, destination, error);
#endif
    return error ? FilesystemError(error) : 0;
}
}

extern "C" {

int APS5_VABI is_in_sandbox_nid_postfix(void) {
    return 1;
}

int APS5_VABI sceKernelIsInSandbox(void) {
    return is_in_sandbox_nid_postfix();
}

int APS5_VABI fork_nid_postfix(void) {
    NotImplemented_nid_no_patch("fork: child processes");
    return -1;
}

int APS5_VABI setsid_nid_postfix(void) {
    return static_cast<int>(Fail(GuestEperm));
}

int APS5_VABI profil_nid_postfix(void* samples, std::size_t size, std::size_t offset, unsigned int scale) {
    (void)samples;
    (void)size;
    (void)offset;
    constexpr unsigned int MaxScale = 1u << 16;
    if (scale > MaxScale) return static_cast<int>(Fail(GuestEinval));
    if (scale != 0) NotImplemented_nid_no_patch("profil: the profiling clock");
    return 0;
}

int APS5_VABI sigqueue_nid_postfix(int pid, int guest, void* value) {
    return GuestSigqueue_nid_no_patch(pid, guest, value);
}

std::uint16_t APS5_VABI umask_nid_postfix(std::uint16_t mask) {
    return File::ExchangeCreationMask_nid_no_patch(mask);
}

std::int64_t APS5_VABI pwrite_nid_postfix(int d, const void* buf, std::size_t nbytes, std::int64_t offset) {
    return PosixPwrite_nid_no_patch(d, buf, nbytes, offset);
}

int APS5_VABI sceKernelGetOpenPsIdForSystem(void* id) {
    if (id == nullptr) return GuestEinval;
    return sceKernelGetOpenPsId_nid_no_patch(id);
}

int APS5_VABI sceKernelGetCpumodeGame(int* mode) {
    const int val = KernelGetCpumodeGame_nid_no_patch();
    if (!GuestCopyOut_nid_no_patch(mode, &val, sizeof(val))) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceKernelSetCpumodeGame(int mode) {
    if (static_cast<unsigned int>(mode) > 1) return SCE_KERNEL_ERROR_EINVAL;
    KernelSetCpumodeGame_nid_no_patch(mode);
    return 0;
}

int APS5_VABI sceKernelIsCEX(void) {
    return 1;
}

int APS5_VABI sceKernelIsDevKit(void) {
    return 0;
}

int APS5_VABI sceKernelIsGenuineCEX(void) {
    return 1;
}

int APS5_VABI sceKernelIsGenuineDevKit(void) {
    return 0;
}

int APS5_VABI sceKernelIsGenuineTestKit(void) {
    return 0;
}

int APS5_VABI sceKernelIsTestKit(void) {
    return 0;
}

int APS5_VABI sceKernelIsProspero(void) {
    return 1;
}

int APS5_VABI sceKernelIsKratos(void) {
    return 0;
}

bool IsPs4Process() {
    try {
        const auto titleId = GetAppTitleId_nid_postfix();
        const std::string_view id(titleId.value, strnlen(titleId.value, sizeof(titleId.value)));
        return id.starts_with("CUSA");
    } catch (const std::runtime_error&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}

int APS5_VABI sceKernelIsPs4Process(void) {
    return IsPs4Process() ? 1 : 0;
}

int APS5_VABI get_authinfo_nid_postfix(int pid, KernelAuthInfo* info) {
    if (info == nullptr) return static_cast<int>(Fail(GuestEperm));
    if (pid != 0 && pid != getpid_nid_no_patch()) return static_cast<int>(Fail(GuestEsrch));
    KernelAuthInfo local{};
    local.capabilities[0] = 0x2000000000000000;
    if (!GuestCopyOut_nid_no_patch(info, &local, sizeof(local))) return static_cast<int>(Fail(GuestEfault));
    return 0;
}

int APS5_VABI setlogin_nid_postfix(const char* name) {
    constexpr std::size_t MaxLoginName = 33;
    std::string copy;
    const int copied = CopyGuestString_nid_no_patch(name, MaxLoginName, copy);
    if (copied == GuestEnametoolong) return static_cast<int>(Fail(GuestEinval));
    if (copied != 0) return static_cast<int>(Fail(copied));
    if (const int error = SetLogin_nid_no_patch(copy.c_str())) return static_cast<int>(Fail(error));
    return 0;
}

int APS5_VABI sceKernelFlock(int d, int operation) {
    return flock_nid_no_patch(d, operation) == 0 ? 0 : SceKernelError(*__error_nid_no_patch());
}

int APS5_VABI fstatfs_nid_postfix(int d, KernelStatfs* buf) {
    return _fstatfs_nid_no_patch(d, buf);
}

int APS5_VABI kenv_nid_postfix(int what, const char* name, char* value, int len) {
    static_cast<void>(value);
    static_cast<void>(len);
    if (what == KenvDump) return 0;
    if (what == KenvSet || what == KenvUnset) return static_cast<int>(Fail(GuestEperm));
    std::string key;
    if (const int error = CopyGuestString_nid_no_patch(name, KenvNameLength + 1, key)) return static_cast<int>(Fail(error));
    if (what == KenvGet) return static_cast<int>(Fail(GuestEnoent));
    return static_cast<int>(Fail(GuestEinval));
}

int APS5_VABI getfsstat_nid_postfix(KernelStatfs* buf, std::int64_t bufsize, int mode) {
    constexpr int MntWait = 1;
    constexpr int MntNowait = 2;
    if (bufsize < 0 || (mode != MntWait && mode != MntNowait)) return static_cast<int>(Fail(GuestEinval));
    if (buf == nullptr || bufsize == 0) return 1;
    if (static_cast<std::size_t>(bufsize) < sizeof(KernelStatfs)) return 0;
    const int root = open_nid_no_patch("/", 0, 0);
    if (root < 0) return 0;
    KernelStatfs result{};
    const int status = _fstatfs_nid_no_patch(root, &result);
    const int saved = *__error_nid_no_patch();
    close_nid_no_patch(root);
    *__error_nid_no_patch() = saved;
    if (status != 0) return 0;
    if (!GuestCopyOut_nid_no_patch(buf, &result, sizeof(result))) return static_cast<int>(Fail(GuestEfault));
    return 1;
}

int GetModuleInfoExByHandle_nid_no_patch(KernelModule handle, ModuleInfoEx* info);

int APS5_VABI sceKernelGetModuleInfoInternal(KernelModule handle, ModuleInfoEx* info) {
    return GetModuleInfoExByHandle_nid_no_patch(handle, info);
}

int APS5_VABI sceKernelGetModuleListInternal(KernelModule* handles, std::size_t count, std::size_t* actual) {
    return sceKernelGetModuleList_nid_no_patch(handles, count, actual);
}

KernelModule APS5_VABI sceKernelLoadStartModuleForSysmodule(const char* moduleFileName, std::size_t args, const void* argp, std::uint32_t flags, const KernelLoadModuleOpt* opt, int* res) {
    (void)flags;
    return sceKernelLoadStartModule_nid_no_patch(moduleFileName, args, argp, 0, opt, res);
}

int APS5_VABI sceKernelIsModuleLoaded(const char* name) {
    if (!name) GuestFault_nid_no_patch(__func__);
    KernelModule handles[0x300];
    std::size_t count = 0;
    if (const int result = sceKernelGetModuleListInternal(handles, std::size(handles), &count)) return result;
    std::string copy;
    const int copied = CopyGuestString_nid_no_patch(name, 256, copy);
    if (copied == 63) return SCE_KERNEL_ERROR_ESRCH;
    if (copied == 14) GuestFault_nid_no_patch(__func__);
    if (copied != 0) return SCE_KERNEL_ERROR_EFAULT;
    for (std::size_t i = 0; i < count; ++i) {
        ModuleInfo info{};
        info.st_size = sizeof(info);
        if (sceKernelGetModuleInfo_nid_no_patch(handles[i], &info) == 0 && std::strncmp(info.name, copy.c_str(), sizeof(info.name)) == 0) return 0;
    }
    return SCE_KERNEL_ERROR_ESRCH;
}

int APS5_VABI fstat_nid_postfix(int d, FileStat* sb) {
    return static_cast<int>(_fstat_nid_no_patch(d, sb));
}

std::int64_t APS5_VABI readlink_nid_postfix(const char* path, char* buffer, std::size_t size) {
    if (size > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) return Fail(GuestEinval);
    std::string copy;
    if (const int error = CopyPath(path, copy)) return Fail(error);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native, false, true, false)) return Fail(error);
    return ReadNativeLink(native, buffer, size, !std::filesystem::path(copy).has_root_name());
}

static int ResolveDirectoryPath(int fd, const char* path, std::filesystem::path& native, bool followFinal = true) {
    int error = 0;
    const char* base = GetDirectoryDescriptorPath_nid_no_patch(fd, &error);
    if (base == nullptr) return error;
    return ResolvePathInDirectory_nid_no_patch(std::filesystem::path(reinterpret_cast<const char8_t*>(base)), path, native, followFinal);
}

std::int64_t APS5_VABI readlinkat_nid_postfix(int fd, const char* path, char* buffer, std::size_t size) {
    if (size > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) return Fail(GuestEinval);
    std::string copy;
    if (const int error = CopyPath(path, copy)) return Fail(error);
    if (fd == GuestAtFdcwd || copy[0] == '/') return readlink_nid_postfix(copy.c_str(), buffer, size);
    std::filesystem::path native;
    if (const int error = ResolveDirectoryPath(fd, copy.c_str(), native, false)) return Fail(error);
    return ReadNativeLink(native, buffer, size, !std::filesystem::path(copy).has_root_name());
}

std::int64_t APS5_VABI pathconf_nid_postfix(const char* path, int name) {
    std::string copy;
    if (const int error = CopyPath(path, copy)) return Fail(error);
    if (copy.size() >= GuestPathMax || HasLongComponent(copy.c_str())) return Fail(GuestEnametoolong);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native, false, true)) return Fail(error);
    if (AppArchiveOnly_nid_no_patch(native)) return PathConfigurationValue(name);
    std::error_code error;
    const auto status = std::filesystem::status(native, error);
    if (status.type() == std::filesystem::file_type::not_found && AppArchiveHasFilePrefix_nid_no_patch(native)) return Fail(GuestEnotdir);
    if (error) return Fail(error == std::errc::no_such_file_or_directory && HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestError(error));
    if (!std::filesystem::exists(status)) return Fail(HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestEnoent);
    return PathConfigurationValue(name);
}

std::int64_t APS5_VABI _fpathconf_nid_postfix(int fd, int name) {
    if (fd < 0) return Fail(GuestEbadf);
    bool withoutVnode = false;
#ifdef _WIN32
    if (GuestFstat(fd, &withoutVnode) != 0) return Fail(GuestEbadf);
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    withoutVnode = withoutVnode || KernelLookupSocketNative_nid_no_patch(fd, &owner, &native);
#else
    struct stat status{};
    if (::fstat(fd, &status) != 0) return Fail(GuestEbadf);
    withoutVnode = S_ISFIFO(status.st_mode) || S_ISSOCK(status.st_mode);
#endif
    if (name == PcAsyncIo) return PosixAsynchronousIo;
    if (withoutVnode) return name == PcPipeBuf ? 512 : Fail(GuestEinval);
    if (File::IsSharedMemoryDescriptor_nid_no_patch(fd) || DescriptorHasNoVnode_nid_no_patch(fd)) return Fail(GuestEopnotsupp);
    return PathConfigurationValue(name);
}

std::int64_t APS5_VABI fpathconf_nid_postfix(int fd, int name) {
    return _fpathconf_nid_postfix(fd, name);
}

#ifdef _WIN32
static int FollowLinkPath(const std::filesystem::path& source, std::filesystem::path& target) {
    target = source;
    const DWORD attributes = GetFileAttributesW(source.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return 0;
    const HANDLE handle = CreateFileW(source.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return GuestEnoent;
        if (code == ERROR_CANT_RESOLVE_FILENAME) return GuestEloop;
        throw std::system_error(static_cast<int>(code), std::system_category(), "link: CreateFileW");
    }
    std::wstring name(MAX_PATH, L'\0');
    DWORD length = GetFinalPathNameByHandleW(handle, name.data(), static_cast<DWORD>(name.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length >= name.size()) {
        name.resize(length);
        length = GetFinalPathNameByHandleW(handle, name.data(), static_cast<DWORD>(name.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    }
    const DWORD code = GetLastError();
    CloseHandle(handle);
    if (length == 0 || length >= name.size())
        throw std::system_error(static_cast<int>(code), std::system_category(), "link: GetFinalPathNameByHandleW");
    name.resize(length);
    target = std::filesystem::path(name);
    return 0;
}
#endif

static int LinkSourceError(const std::filesystem::path& source) {
    std::error_code error;
    const auto status = std::filesystem::status(source, error);
    if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory) return GuestError(error);
    if (!std::filesystem::exists(status)) {
#ifdef _WIN32
        std::filesystem::path target;
        if (const int followError = FollowLinkPath(source, target)) return followError;
#endif
        return HasNonDirectoryPrefix(source) ? GuestEnotdir : GuestEnoent;
    }
    return std::filesystem::is_directory(status) ? GuestEperm : 0;
}

static int LinkDestinationError(const std::filesystem::path& destination) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(destination, error);
    if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory) return GuestError(error);
    if (std::filesystem::exists(status)) return GuestEexist;
    error.clear();
    const bool parentIsDirectory = std::filesystem::is_directory(destination.parent_path(), error);
    if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory) return GuestError(error);
    if (!parentIsDirectory) return HasNonDirectoryPrefix(destination) ? GuestEnotdir : GuestEnoent;
    return 0;
}

static int LinkNative(const std::filesystem::path& source, const std::filesystem::path& destination) {
    if (const int destinationError = LinkDestinationError(destination)) return static_cast<int>(Fail(destinationError));
    std::error_code error;
#ifdef _WIN32
    std::filesystem::path target;
    if (const int followError = FollowLinkPath(source, target)) return static_cast<int>(Fail(followError));
    if (std::filesystem::is_directory(target, error)) return static_cast<int>(Fail(GuestEperm));
#else
    const auto target = std::filesystem::is_symlink(source, error) ? std::filesystem::canonical(source, error) : source;
#endif
    if (!error) std::filesystem::create_hard_link(target, destination, error);
    if (error == std::errc::cross_device_link) return static_cast<int>(Fail(GuestExdev));
    if (error) return static_cast<int>(Fail(GuestError(error)));
    RecordWrittenPath_nid_no_patch(destination);
    return 0;
}

static int LinkSymbolicLinkItself(const std::filesystem::path& source, const std::filesystem::path& destination) {
    if (const int error = LinkDestinationError(destination)) return static_cast<int>(Fail(error));
#ifdef _WIN32
    if ((GetFileAttributesW(source.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0)
        NotImplemented_nid_no_patch("linkat: a hard link to a directory symbolic link itself on Windows");
    if (!CreateHardLinkW(destination.c_str(), source.c_str(), nullptr)) {
        const DWORD error = GetLastError();
        if (error == ERROR_NOT_SAME_DEVICE) return static_cast<int>(Fail(GuestExdev));
        return static_cast<int>(Fail(GuestError({static_cast<int>(error), std::system_category()})));
    }
#else
    if (::linkat(AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), 0) != 0) {
        if (errno == EXDEV) return static_cast<int>(Fail(GuestExdev));
        return static_cast<int>(Fail(GuestError({errno, std::generic_category()})));
    }
#endif
    InvalidateLinkCache_nid_no_patch();
    RecordWrittenPath_nid_no_patch(destination);
    return 0;
}

int APS5_VABI link_nid_postfix(const char* existing, const char* created) {
    std::string existingCopy, createdCopy;
    if (const int error = CopyPath(existing, existingCopy)) return static_cast<int>(Fail(error));
    std::filesystem::path source, destination;
    if (const int error = ResolvePathError_nid_no_patch(existingCopy.c_str(), source)) return static_cast<int>(Fail(error));
    if (const int error = SymbolicLinkLimitError(source, true, &source)) return static_cast<int>(Fail(error));
    if (const int error = LinkSourceError(source)) return static_cast<int>(Fail(error));
    if (const int error = CopyPath(created, createdCopy)) return static_cast<int>(Fail(error));
    if (const int error = ResolvePathError_nid_no_patch(createdCopy.c_str(), destination, false, false, false)) return static_cast<int>(Fail(error));
    if (const int error = SymbolicLinkLimitError(destination, false, &destination)) return static_cast<int>(Fail(error));
    return LinkNative(source, destination);
}

static int ResolveAtPath(int fd, const char* path, std::filesystem::path& native, bool followFinal = true) {
    if (fd == GuestAtFdcwd || *path == '/') return ResolvePathError_nid_no_patch(path, native, false, false, followFinal);
    if (std::strlen(path) >= GuestPathMax || HasLongComponent(path)) return GuestEnametoolong;
    return ResolveDirectoryPath(fd, path, native, followFinal);
}

int APS5_VABI linkat_nid_postfix(int fd1, const char* path1, int fd2, const char* path2, int flag) {
    if (flag & ~GuestAtSymlinkFollow) return static_cast<int>(Fail(GuestEinval));
    std::string copy1, copy2;
    if (const int error = CopyPath(path1, copy1)) return static_cast<int>(Fail(error));
    std::filesystem::path source, destination;
    if (const int error = ResolveAtPath(fd1, copy1.c_str(), source, flag != 0)) return static_cast<int>(Fail(error));
    if (const int error = SymbolicLinkLimitError(source, flag != 0, &source)) return static_cast<int>(Fail(error));
    const bool linkItself = flag == 0 && IsSymbolicLink(source);
    if (!linkItself)
        if (const int error = LinkSourceError(source)) return static_cast<int>(Fail(error));
    if (const int error = CopyPath(path2, copy2)) return static_cast<int>(Fail(error));
    if (const int error = ResolveAtPath(fd2, copy2.c_str(), destination, false)) return static_cast<int>(Fail(error));
    const auto destinationTraversed = destination;
    if (const int error = SymbolicLinkLimitError(destination, false, &destination)) return static_cast<int>(Fail(error));
    if (linkItself) {
        if (!std::filesystem::path(copy2).has_root_name())
            if (const int linkError = MovedLinksError_nid_no_patch(source, destinationTraversed)) return static_cast<int>(Fail(linkError));
        return LinkSymbolicLinkItself(source, destination);
    }
    return LinkNative(source, destination);
}

int APS5_VABI fchdir_nid_postfix(int fd) {
    int error = 0;
    const char* path = GetDirectoryDescriptorPath_nid_no_patch(fd, &error);
    if (path == nullptr && error == GuestEnotdir && DescriptorHasNoVnode_nid_no_patch(fd)) return static_cast<int>(Fail(GuestEinval));
    if (path == nullptr) return static_cast<int>(Fail(error));
#ifndef _WIN32
    if (::faccessat(fd, ".", X_OK, AT_EACCESS) != 0) return static_cast<int>(Fail(errno));
#endif
    error = SetWorkingDirectory_nid_no_patch(path);
    if (error != 0) return static_cast<int>(Fail(error));
    return 0;
}

int APS5_VABI __getcwd_nid_postfix(char* buffer, std::size_t size) {
    const std::size_t limit = std::min<std::size_t>(static_cast<std::uint32_t>(size), GuestPathMax);
    if (limit < 2) return static_cast<int>(Fail(GuestEinval));
    std::array<char, GuestPathMax> path{};
    if (getcwd_nid_postfix(path.data(), path.size()) == nullptr) {
        const int error = *__error_nid_no_patch();
        return static_cast<int>(Fail(error == GuestErange ? GuestEnomem : error));
    }
    const std::size_t required = std::strlen(path.data()) + 1;
    if (required > limit) return static_cast<int>(Fail(GuestEnomem));
    if (!GuestCopyOut_nid_no_patch(buffer, path.data(), required)) return static_cast<int>(Fail(GuestEfault));
    return 0;
}

int SetTimeOfDay_nid_no_patch(const KernelTimeval* tv, const KernelTimezone* tz);

int APS5_VABI settimeofday_nid_postfix(const KernelTimeval* tv, const KernelTimezone* tz) {
    return SetTimeOfDay_nid_no_patch(tv, tz);
}

int APS5_VABI chroot_nid_postfix(const char* path) {
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (copy.size() >= GuestPathMax || HasLongComponent(copy.c_str())) return static_cast<int>(Fail(GuestEnametoolong));
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native)) return static_cast<int>(Fail(error));
    std::error_code error;
    const auto status = std::filesystem::status(native, error);
    if (status.type() == std::filesystem::file_type::not_found) return static_cast<int>(Fail(HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestEnoent));
    if (error) return static_cast<int>(Fail(GuestError(error)));
    if (!std::filesystem::is_directory(status)) return static_cast<int>(Fail(GuestEnotdir));
    const bool root = std::filesystem::equivalent(native, ResolvePath_nid_no_patch("/"), error);
    if (error) return static_cast<int>(Fail(GuestError(error)));
    if (root) return 0;
    throw std::runtime_error(std::string("chroot: changing the root directory to ") + path + " is not supported, the guest path resolver keeps a fixed root");
}

int APS5_VABI kldfind_nid_postfix(const char* file) {
    (void)file;
    return static_cast<int>(Fail(GuestEnosys));
}

int APS5_VABI kldload_nid_postfix(const char* file) {
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(file, copy)) return static_cast<int>(Fail(error));
    return static_cast<int>(Fail(GuestEperm));
}

int APS5_VABI kldfirstmod_nid_postfix(int fileid) {
    (void)fileid;
    return static_cast<int>(Fail(GuestEnosys));
}

int APS5_VABI kldnext_nid_postfix(int fileid) {
    (void)fileid;
    return static_cast<int>(Fail(GuestEnosys));
}

int APS5_VABI kldunload_nid_postfix(int fileid) {
    (void)fileid;
    return static_cast<int>(Fail(GuestEperm));
}

int APS5_VABI kldstat_nid_postfix(int fileid, void* stat) {
    (void)fileid;
    (void)stat;
    return static_cast<int>(Fail(GuestEnosys));
}

int APS5_VABI kldsym_nid_postfix(int fileid, int cmd, void* data) {
    (void)fileid;
    (void)cmd;
    (void)data;
    return static_cast<int>(Fail(GuestEnosys));
}

int APS5_VABI swapon_nid_postfix(const char* name) {
    std::string copy;
    if (const int error = CopyPath(name, copy)) return static_cast<int>(Fail(error));
    if (copy.size() >= GuestPathMax || HasLongComponent(copy)) return static_cast<int>(Fail(GuestEnametoolong));
    FileStat status{};
    if (stat_nid_no_patch(copy.c_str(), &status) != 0) return -1;
    constexpr std::uint16_t TypeMask = 0170000;
    constexpr std::uint16_t CharacterDevice = 0020000;
    constexpr std::uint16_t BlockDevice = 0060000;
    const std::uint16_t type = status.st_mode & TypeMask;
    if (type == CharacterDevice || type == BlockDevice) {
        throw std::runtime_error("swapon: adding the device " + copy + " as swap space is not supported");
    }
    return static_cast<int>(Fail(GuestEnotblk));
}

int APS5_VABI mount_nid_postfix(const char* type, const char* path, int flags, void* data) {
    constexpr std::size_t MaxFileSystemName = 16;
    (void)path;
    (void)flags;
    (void)data;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(type, MaxFileSystemName, copy)) return static_cast<int>(Fail(error));
    if (copy.empty()) return static_cast<int>(Fail(GuestEnoent));
    throw std::runtime_error("mount: mounting the file system " + copy + " is not supported");
}

int APS5_VABI unmount_nid_postfix(const char* path, int flags) {
    (void)path;
    (void)flags;
    return static_cast<int>(Fail(GuestEperm));
}

static int CreateSymlinkAt(const char* target, int dirfd, const char* created) {
    std::string targetCopy, createdCopy;
    if (const int error = CopyPath(target, targetCopy)) return static_cast<int>(Fail(error));
    if (const int error = CopyPath(created, createdCopy)) return static_cast<int>(Fail(error));
    if (const std::filesystem::path guestTarget(targetCopy); guestTarget.has_root_name() || guestTarget.has_root_directory()) {
        NotImplemented_nid_no_patch("symlink: absolute targets");
        return -1;
    }
    const std::filesystem::path contents(GuestFileName::ToHost(targetCopy));
    std::filesystem::path native;
    if (createdCopy.size() >= GuestPathMax || HasLongComponent(createdCopy.c_str())) return static_cast<int>(Fail(GuestEnametoolong));
    if (dirfd == GuestAtFdcwd || createdCopy.c_str()[0] == '/') {
        if (const int error = ResolvePathError_nid_no_patch(createdCopy.c_str(), native, false, false, false)) return static_cast<int>(Fail(error));
    } else {
        if (const int error = ResolveDirectoryPath(dirfd, createdCopy.c_str(), native, false)) return static_cast<int>(Fail(error));
    }
    std::error_code error;
#ifdef _WIN32
    if (GetFileAttributesW(native.wstring().c_str()) != INVALID_FILE_ATTRIBUTES) return static_cast<int>(Fail(GuestEexist));
#else
    if (std::filesystem::exists(std::filesystem::symlink_status(native, error))) return static_cast<int>(Fail(GuestEexist));
#endif
    if (!std::filesystem::is_directory(native.parent_path(), error)) return static_cast<int>(Fail(HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestEnoent));
    if (std::any_of(contents.begin(), contents.end(), [](const std::filesystem::path& part) { return part == ".."; }) &&
        !HostFollowsGuestTarget(createdCopy.c_str(), targetCopy.c_str(), native)) {
        NotImplemented_nid_no_patch("symlink: a parent-directory target the host would not follow to the guest path it names");
        return -1;
    }
    if (!std::filesystem::path(createdCopy).has_root_name())
        if (const int linkError = LinkTargetError_nid_no_patch(native, contents)) return static_cast<int>(Fail(linkError));
    const bool directory = std::filesystem::is_directory(native.parent_path() / contents, error);
#ifdef _WIN32
    DWORD flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (directory) flags |= SYMBOLIC_LINK_FLAG_DIRECTORY;
    if (!CreateSymbolicLinkW(native.wstring().c_str(), std::filesystem::path(contents).make_preferred().wstring().c_str(), flags)) {
        const DWORD code = GetLastError();
        if (code == ERROR_PRIVILEGE_NOT_HELD) return static_cast<int>(Fail(GuestEperm));
        if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS) return static_cast<int>(Fail(GuestEexist));
        if (code == ERROR_PATH_NOT_FOUND) return static_cast<int>(Fail(GuestEnoent));
        return static_cast<int>(Fail(GuestError(std::error_code(static_cast<int>(code), std::system_category()))));
    }
#else
    if (directory)
        std::filesystem::create_directory_symlink(contents, native, error);
    else
        std::filesystem::create_symlink(contents, native, error);
    if (error) return static_cast<int>(Fail(GuestError(error)));
#endif
    InvalidateLinkCache_nid_no_patch();
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI symlink_nid_postfix(const char* target, const char* created) {
    return CreateSymlinkAt(target, GuestAtFdcwd, created);
}

int APS5_VABI symlinkat_nid_postfix(const char* target, int directory, const char* created) {
    return CreateSymlinkAt(target, directory, created);
}

int APS5_VABI openat_nid_postfix(int fd, const char* path, int flags, ...) {
    int mode = 0;
    if (flags & SCE_KERNEL_O_CREAT) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, flags);
        mode = __builtin_va_arg(arguments, int);
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, int);
        va_end(arguments);
#endif
    }
    if (File::InvalidOpenFlags(flags)) return static_cast<int>(Fail(GuestEinval));
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (fd == GuestAtFdcwd || copy[0] == '/') return open_nid_no_patch(copy.c_str(), flags, mode);
    const int result = OpenInDirectory_nid_no_patch(fd, copy.c_str(), flags, static_cast<std::uint16_t>(mode));
    if (result < 0) return static_cast<int>(Fail(result & 0xffff));
    return result;
}

int APS5_VABI _openat_nid_postfix(int fd, const char* path, int flags, ...) {
    int mode = 0;
    if (flags & SCE_KERNEL_O_CREAT) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, flags);
        mode = __builtin_va_arg(arguments, int);
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, int);
        va_end(arguments);
#endif
    }
    return openat_nid_postfix(fd, path, flags, mode);
}


int APS5_VABI mkfifoat_nid_postfix(int fd, const char* path, std::uint16_t mode) {
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (fd == GuestAtFdcwd || copy[0] == '/') return mkfifo_nid_postfix(copy.c_str(), mode);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI mkdirat_nid_postfix(int fd, const char* path, std::uint16_t mode) {
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (fd == GuestAtFdcwd || copy[0] == '/') return mkdir_nid_no_patch(copy.c_str(), mode);
    if (copy.size() >= GuestPathMax || HasLongComponent(copy.c_str())) return static_cast<int>(Fail(GuestEnametoolong));
    std::filesystem::path native;
    if (const int error = ResolveDirectoryPath(fd, copy.c_str(), native)) return static_cast<int>(Fail(error));
    while (!native.has_filename() && native.has_relative_path()) native = native.parent_path();
#ifdef _WIN32
    const auto host = HostLongPath(native);
    if (!CreateDirectoryW(host.wstring().c_str(), nullptr)) {
        const DWORD code = GetLastError();
        if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS) return static_cast<int>(Fail(GuestEexist));
        if (code == ERROR_ACCESS_DENIED) return static_cast<int>(Fail(GuestEperm));
        if (code == ERROR_FILENAME_EXCED_RANGE) return static_cast<int>(Fail(GuestEnametoolong));
        if (code == ERROR_CANT_RESOLVE_FILENAME) return static_cast<int>(Fail(GuestEloop));
        if (code == ERROR_PATH_NOT_FOUND) {
            if (HasNonDirectoryPrefix(host)) return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestEnoent));
        }
        return static_cast<int>(Fail(GuestEio));
    }
    const auto permissions = static_cast<std::uint16_t>((mode & 0777) & ~File::GetCreationMask_nid_no_patch());
    if (const DWORD code = File::WindowsPermissions::Store(host, permissions); code != ERROR_SUCCESS) {
        RemoveDirectoryW(host.wstring().c_str());
        return static_cast<int>(Fail(GuestError(std::error_code(static_cast<int>(code), std::system_category()))));
    }
#else
    if (::mkdir(native.c_str(), static_cast<mode_t>(mode & 0777)) != 0) {
        const int nativeError = errno;
        if ((nativeError == ENOENT || nativeError == ENOTDIR) && HasNonDirectoryPrefix(native))
            return static_cast<int>(Fail(GuestEnotdir));
        return static_cast<int>(Fail(GuestError(std::error_code(nativeError, std::generic_category()))));
    }
#endif
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI fchmodat_nid_postfix(int fd, const char* path, int mode, int flag) {
    if (flag != 0 && flag != GuestAtSymlinkNofollow) return static_cast<int>(Fail(GuestEinval));
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    std::filesystem::path native;
    if (fd == GuestAtFdcwd || copy[0] == '/') {
        if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native, false, false, flag == 0)) return static_cast<int>(Fail(error));
    } else {
        if (const int error = ResolveDirectoryPath(fd, copy.c_str(), native, flag == 0)) return static_cast<int>(Fail(error));
    }
    const auto change = flag == GuestAtSymlinkNofollow ? ChmodNativeLink_nid_no_patch : ChmodNative_nid_no_patch;
    if (change(native, mode & 0777) != 0) return static_cast<int>(Fail(errno == ENOENT && HasNonDirectoryPrefix(native) ? GuestEnotdir : GuestFileError(errno)));
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI lchmod_nid_postfix(const char* path, std::uint16_t mode) {
    std::string copy;
    if (path != nullptr) {
        if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    }
    return fchmodat_nid_postfix(GuestAtFdcwd, path, mode, GuestAtSymlinkNofollow);
}

int APS5_VABI fchown_nid_postfix(int fd, std::uint32_t uid, std::uint32_t gid) {
#ifdef _WIN32
    if (GuestFstat(fd) != 0) return static_cast<int>(Fail(GuestEbadf));
#else
    struct stat status{};
    if (::fstat(fd, &status) != 0) return static_cast<int>(Fail(GuestEbadf));
#endif
    if (IsKqueueDescriptor_nid_no_patch(fd)) return static_cast<int>(Fail(GuestEinval));
    RequireGuestOwner("fchown", uid, gid);
    return 0;
}

int APS5_VABI sched_rr_get_interval_nid_postfix(int pid, KernelTimespec* interval) {
    constexpr int GuestEsrch = 3;
    const int self = getpid_nid_no_patch();
    if (pid != 0 && pid != 1 && pid != self) return static_cast<int>(Fail(GuestEsrch));
    const KernelTimespec quantum{0, 4000000};
    if (interval == nullptr || !GuestCopyOut_nid_no_patch(interval, &quantum, sizeof(quantum))) return static_cast<int>(Fail(GuestEfault));
    return 0;
}

int APS5_VABI chown_nid_postfix(const char* path, std::uint32_t uid, std::uint32_t gid) {
    FileStat status{};
    if (stat_nid_no_patch(path, &status) != 0) return -1;
    RequireGuestOwner("chown", uid, gid);
    return 0;
}

int APS5_VABI lchown_nid_postfix(const char* path, std::uint32_t uid, std::uint32_t gid) {
    FileStat status{};
    if (lstat_nid_no_patch(path, &status) != 0) return -1;
    RequireGuestOwner("lchown", uid, gid);
    return 0;
}

int APS5_VABI fchownat_nid_postfix(int fd, const char* path, std::uint32_t uid, std::uint32_t gid, int flag) {
    if (flag & ~GuestAtSymlinkNofollow) return static_cast<int>(Fail(GuestEinval));
    FileStat status{};
    if (fstatat_nid_postfix(fd, path, &status, flag) != 0) return -1;
    RequireGuestOwner("fchownat", uid, gid);
    return 0;
}

int APS5_VABI fstatat_nid_postfix(int fd, const char* path, FileStat* sb, int flag) {
    if (flag & ~GuestAtSymlinkNofollow) return static_cast<int>(Fail(GuestEinval));
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (fd == GuestAtFdcwd || copy[0] == '/') return flag ? lstat_nid_no_patch(copy.c_str(), sb) : stat_nid_no_patch(copy.c_str(), sb);
    const int result = StatInDirectory_nid_no_patch(fd, copy.c_str(), sb, flag == 0);
    if (result < 0) return static_cast<int>(Fail(result & 0xffff));
    return 0;
}

int ChangeFileFlags_nid_no_patch(const char* function, const char* path, std::uint64_t flags, bool follow);

int APS5_VABI lchflags_nid_postfix(const char* path, std::uint64_t flags) {
    return ChangeFileFlags_nid_no_patch("lchflags", path, flags, false);
}

int APS5_VABI unlinkat_nid_postfix(int fd, const char* path, int flag) {
    if (flag & ~GuestAtRemovedir) return static_cast<int>(Fail(GuestEinval));
    std::string copy;
    if (const int error = CopyPath(path, copy)) return static_cast<int>(Fail(error));
    if (fd == GuestAtFdcwd || copy[0] == '/') return (flag & GuestAtRemovedir) ? rmdir_nid_no_patch(copy.c_str()) : unlink_nid_no_patch(copy.c_str());
    if (copy.size() >= GuestPathMax || HasLongComponent(copy.c_str())) return static_cast<int>(Fail(GuestEnametoolong));
    std::filesystem::path native;
    if (const int error = ResolveDirectoryPath(fd, copy.c_str(), native, false)) return static_cast<int>(Fail(error));
    const bool trailingSlash = !native.has_filename() && native.has_relative_path();
    while (!native.has_filename() && native.has_relative_path()) native = native.parent_path();
    const auto recorded = native;
    native = HostLongPath(native);
    std::error_code statusError;
    const auto symlinkStatus = std::filesystem::symlink_status(native, statusError);
    if (IsDotOrDotDot(copy.c_str())) return static_cast<int>(Fail((flag & GuestAtRemovedir) ? GuestEinval : GuestEperm));
    if (flag & GuestAtRemovedir) {
        if (std::filesystem::is_symlink(symlinkStatus)) return static_cast<int>(Fail(GuestEnotdir));
#ifdef _WIN32
        const DWORD attributes = GetFileAttributesW(native.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            std::string junctionTarget;
            if (File::WindowsSymbolicLink::ReadJunction(native, junctionTarget, "unlinkat")) return static_cast<int>(Fail(GuestEnotdir));
        }
#endif
        if (!std::filesystem::is_directory(symlinkStatus)) {
            if (HasNonDirectoryPrefix(native) || std::filesystem::exists(symlinkStatus))
                return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestEnoent));
        }
#ifdef _WIN32
        if (!DirectoryIsEmpty(native, statusError)) return static_cast<int>(Fail(GuestEnotempty));
        struct _stat64 status{};
        const bool unlocked = ::_wstat64(native.c_str(), &status) == 0 && !(status.st_mode & _S_IWRITE) &&
            ::_wchmod(native.c_str(), _S_IREAD | _S_IWRITE) == 0;
        if (!std::filesystem::remove(native, statusError)) {
            if (unlocked) ::_wchmod(native.c_str(), _S_IREAD);
            return static_cast<int>(Fail(GuestEio));
        }
#else
        if (::rmdir(native.c_str()) != 0) {
            const int nativeError = errno;
            if ((nativeError == ENOENT || nativeError == ENOTDIR) && HasNonDirectoryPrefix(native))
                return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestError(std::error_code(nativeError, std::generic_category()))));
        }
#endif
    } else {
        if (trailingSlash) {
            if (std::filesystem::is_directory(symlinkStatus)) return static_cast<int>(Fail(GuestEperm));
            if (std::filesystem::exists(symlinkStatus) || HasNonDirectoryPrefix(native))
                return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestEnoent));
        }
#ifdef _WIN32
        const DWORD attributes = GetFileAttributesW(native.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            std::string junctionTarget;
            if (File::WindowsSymbolicLink::ReadJunction(native, junctionTarget, "unlinkat")) {
                if (RemoveDirectoryW(native.c_str()) == 0) return static_cast<int>(Fail(GuestEperm));
                InvalidateLinkCache_nid_no_patch();
                RecordWrittenPath_nid_no_patch(recorded);
                return 0;
            }
        }
#endif
        if (std::filesystem::is_directory(symlinkStatus)) return static_cast<int>(Fail(GuestEperm));
#ifdef _WIN32
        struct _stat64 status{};
        const bool unlocked = ::_wstat64(native.c_str(), &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG &&
            !(status.st_mode & _S_IWRITE) && ::_wchmod(native.c_str(), _S_IREAD | _S_IWRITE) == 0;
        if (::_wunlink(native.c_str()) != 0) {
            const int nativeError = errno;
            if (unlocked) ::_wchmod(native.c_str(), _S_IREAD);
            if (HasNonDirectoryPrefix(native)) return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestError(std::error_code(nativeError, std::generic_category()))));
        }
#else
        if (::unlink(native.c_str()) != 0) {
            const int nativeError = errno;
            if ((nativeError == ENOENT || nativeError == ENOTDIR) && HasNonDirectoryPrefix(native))
                return static_cast<int>(Fail(GuestEnotdir));
            return static_cast<int>(Fail(GuestError(std::error_code(nativeError, std::generic_category()))));
        }
#endif
    }
    InvalidateLinkCache_nid_no_patch();
    RecordWrittenPath_nid_no_patch(recorded);
    return 0;
}

int APS5_VABI scePthreadCondattrGetclock(const PthreadCondattr* attr, KernelClockid* clockId) {
    if (!attr) return SCE_KERNEL_ERROR_EINVAL;
    PthreadCondattr localAttr{};
    if (!GuestCopyIn_nid_no_patch(&localAttr, attr, sizeof(localAttr)) || !localAttr) return SCE_KERNEL_ERROR_EINVAL;
    if (!clockId) GuestFault_nid_no_patch(__func__);
    const auto val = localAttr->_clockid;
    if (!GuestCopyOut_nid_no_patch(clockId, &val, sizeof(val))) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI renameat_nid_postfix(int oldfd, const char* from, int newfd, const char* to) {
    std::string fromCopy, toCopy;
    if (const int error = CopyPath(from, fromCopy)) return static_cast<int>(Fail(error));
    if ((oldfd == GuestAtFdcwd || fromCopy[0] == '/') && newfd == GuestAtFdcwd)
        return RenameGuestPath_nid_no_patch(fromCopy.c_str(), to);
    if (fromCopy.size() >= GuestPathMax || HasLongComponent(fromCopy.c_str()))
        return static_cast<int>(Fail(GuestEnametoolong));
    if (IsDotOrDotDot(fromCopy.c_str())) return static_cast<int>(Fail(GuestEinval));

    std::filesystem::path source;
    if (oldfd == GuestAtFdcwd || fromCopy[0] == '/') {
        if (const int error = ResolvePathError_nid_no_patch(fromCopy.c_str(), source, false, false, false)) return static_cast<int>(Fail(error));
    } else {
        if (const int error = ResolveDirectoryPath(oldfd, fromCopy.c_str(), source, false)) return static_cast<int>(Fail(error));
    }
    const std::string_view fromView(fromCopy);
    const bool oldTrailingSlash = !fromView.empty() && fromView.back() == '/';
    while (!source.has_filename() && source.has_relative_path()) source = source.parent_path();
    const auto hostSource = HostLongPath(source);
    std::error_code statusError;
    const auto sourceStatus = std::filesystem::symlink_status(hostSource, statusError);
    if (statusError && statusError != std::errc::no_such_file_or_directory)
        return static_cast<int>(Fail(FilesystemError(statusError)));
    if (sourceStatus.type() == std::filesystem::file_type::not_found && !IsWindowsLink(hostSource))
        return static_cast<int>(Fail(HasNonDirectoryPrefix(hostSource) ? GuestEnotdir : GuestEnoent));
    if (oldTrailingSlash && !std::filesystem::is_directory(sourceStatus)) return static_cast<int>(Fail(GuestEnotdir));

    if (const int error = CopyPath(to, toCopy)) return static_cast<int>(Fail(error));
    if (toCopy.size() >= GuestPathMax || HasLongComponent(toCopy.c_str())) return static_cast<int>(Fail(GuestEnametoolong));
    if (IsDotOrDotDot(toCopy.c_str())) return static_cast<int>(Fail(GuestEinval));

    std::filesystem::path destination;
    if (newfd == GuestAtFdcwd || toCopy[0] == '/') {
        if (const int error = ResolvePathError_nid_no_patch(toCopy.c_str(), destination, false, false, false)) return static_cast<int>(Fail(error));
    } else {
        if (const int error = ResolveDirectoryPath(newfd, toCopy.c_str(), destination, false)) return static_cast<int>(Fail(error));
    }

    const std::string_view toView(toCopy);
    const bool newTrailingSlash = !toView.empty() && toView.back() == '/';

    while (!destination.has_filename() && destination.has_relative_path()) destination = destination.parent_path();

    if (newTrailingSlash && sourceStatus.type() != std::filesystem::file_type::not_found &&
        !std::filesystem::is_directory(sourceStatus))
        return static_cast<int>(Fail(GuestEnotdir));

    const int error = RenamePath(hostSource, HostLongPath(destination), !std::filesystem::path(toCopy).has_root_name());
    if (error) return static_cast<int>(Fail(error));
    InvalidateLinkCache_nid_no_patch();
    RecordWrittenPath_nid_no_patch(source);
    RecordWrittenPath_nid_no_patch(destination);
    return 0;
}

bool SetDefaultStackSize_nid_no_patch(std::size_t size);

int APS5_VABI pthread_set_defaultstacksize_np_nid_postfix(std::size_t size) {
    return SetDefaultStackSize_nid_no_patch(size) ? 0 : GuestEinval;
}

int APS5_VABI scePthreadSetDefaultstacksize(std::size_t size) {
    return SetDefaultStackSize_nid_no_patch(size) ? 0 : SceKernelError(GuestEinval);
}

void APS5_VABI scePthreadSetName(Pthread thread, const char* name) {
    pthread_set_name_np_nid_no_patch(thread, name);

}

int APS5_VABI sceKernelTitleWorkdaroundIsEnabled(const KernelTitleWorkaround* workaround, std::int32_t bit, std::int32_t* enabled) {
    return sceKernelTitleWorkaroundIsEnabled(workaround, bit, enabled);
}

int APS5_VABI sceKernelTitleWorkaroundIsEnabled2(const KernelTitleWorkaround* workaround, std::uint64_t selector, std::uint32_t bit, std::int32_t* enabled) {
    if (!workaround || !enabled) return static_cast<int>(0x8002000E);
    if (selector >= 0x29) return static_cast<int>(0x80020016);
    return sceKernelTitleWorkaroundIsEnabled(workaround, static_cast<std::int32_t>(bit), enabled);
}

int APS5_VABI sceKernelGetProcessType(int pid) {
    if (pid == 0 || pid == 1) return static_cast<int>(0x80020002);
    if (pid != getpid_nid_no_patch() && pid != -1) return static_cast<int>(0x80020003);
    return 0;
}

int APS5_VABI scePthreadMutexIsowned(PthreadMutex* mutex) {
    const int owned = pthread_mutex_isowned_np_nid_no_patch(mutex);
    return owned == 0 ? 0 : SceKernelError(owned);
}

int APS5_VABI utrace_nid_postfix(const void* address, std::size_t length) {
    (void)address;
    (void)length;
    return 0;
}

int APS5_VABI tcsetsid_nid_postfix(int fd, int pid) {
    if (pid != getsid_nid_no_patch(0)) return static_cast<int>(Fail(GuestEinval));
    return ioctl_nid_no_patch(fd, TerminalSetControlling, nullptr);
}

int APS5_VABI sceKernelGetPrefixVersion_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceKernelIccGetThermalAlert_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}

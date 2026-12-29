#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include "prx/libc/include/HostThread.hpp"
#include <exception>
#include <list>
#include <optional>
#include <deque>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libkernel/Apr/include/AmmPool.hpp"
#include "prx/libkernel/Apr/include/SubmissionDelivery.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <functional>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

constexpr int GUEST_ENOENT = 2;
constexpr int GUEST_EFAULT = 14;
constexpr int GUEST_ENOTSUP = 45;
constexpr int GUEST_EINVAL = 22;
constexpr int GUEST_ENAMETOOLONG = 63;

struct AprFile {
    std::filesystem::path path;
    std::filesystem::path hostPath;
    std::string guestPath;
    std::uint64_t aliasGeneration = 0;
    std::uint64_t size = 0;
    bool archived = false;
    bool cacheHandle = false;
    AppArchiveNode node{};
    mutable std::mutex eligibilityLock;
    mutable std::atomic<std::uint64_t> checkedGeneration{std::numeric_limits<std::uint64_t>::max()};
    mutable std::atomic<bool> checkedEligible{false};
};

std::mutex& g_filesLock = *new std::mutex();
std::vector<std::shared_ptr<AprFile>>& g_files = *new std::vector<std::shared_ptr<AprFile>>();
std::unordered_map<std::string, std::uint32_t>& g_idsByPath = *new std::unordered_map<std::string, std::uint32_t>();

// File sizes by directory, listed on first use. Titles resolve thousands of package paths at startup,
// and one size query per path took over 20 s; a listing costs one directory read. Names are compared
// case-insensitively, like the host file system.
struct ListedFile {
    std::uint64_t size;
    std::filesystem::path name;
    bool ambiguous = false;
};

std::mutex& g_directoriesLock = *new std::mutex();
std::unordered_map<std::filesystem::path, std::unordered_map<std::string, ListedFile>>& g_directories = *new std::unordered_map<std::filesystem::path, std::unordered_map<std::string, ListedFile>>();

std::string _foldCase(std::string text) {
    for (auto& character : text) {
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    }
    return text;
}

std::filesystem::path _hostPath(const std::filesystem::path& path) {
    std::error_code error;
    auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    return error ? path : verbatim;
}

void _addListed(std::unordered_map<std::string, ListedFile>& files, std::filesystem::path name, std::uint64_t size) {
    auto [file, added] = files.try_emplace(_foldCase(name.string()), ListedFile{size, name});
    if (!added) file->second.ambiguous = true;
}

std::mutex& g_hostDirectoriesLock = *new std::mutex();
std::unordered_map<std::string, std::filesystem::path>& g_hostDirectories = *new std::unordered_map<std::string, std::filesystem::path>();
std::uint64_t g_hostDirectoriesGeneration = 0;

bool _listedSize(const std::filesystem::path& path, std::uint64_t& bytes, std::filesystem::path* listedName = nullptr) {
    {
        std::lock_guard lock(g_directoriesLock);
        const auto directory = path.parent_path();
        auto listed = g_directories.find(directory);
        if (listed == g_directories.end()) {
            std::unordered_map<std::string, ListedFile> sizes;
#ifdef _WIN32
            // The find data carries each size; std::filesystem would query every entry again.
            WIN32_FIND_DATAW entry{};
            const HANDLE find = FindFirstFileExW((_hostPath(path.parent_path()) / L"*").c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (find != INVALID_HANDLE_VALUE) {
                do {
                    if ((entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) continue;
                    const auto size = (static_cast<std::uint64_t>(entry.nFileSizeHigh) << 32u) | entry.nFileSizeLow;
                    try {
                        _addListed(sizes, std::filesystem::path(entry.cFileName), size);
                    } catch (const std::exception&) {
                    }
                } while (FindNextFileW(find, &entry));
                FindClose(find);
            }
#else
            std::error_code error;
            for (std::filesystem::directory_iterator it(path.parent_path(), error), end; !error && it != end; it.increment(error)) {
                std::error_code entryError;
                if (!it->is_regular_file(entryError)) continue;
                const auto size = it->file_size(entryError);
                if (!entryError) _addListed(sizes, it->path().filename(), size);
            }
#endif
            listed = g_directories.emplace(directory, std::move(sizes)).first;
        }
        if (const auto file = listed->second.find(_foldCase(path.filename().string())); file != listed->second.end() && !file->second.ambiguous) {
            bytes = file->second.size;
            if (listedName) *listedName = file->second.name;
            return true;
        }
    }
    return false;
}

bool _fileSize(const std::filesystem::path& path, std::uint64_t& bytes, bool listed) {
    if (listed && _listedSize(path, bytes)) return true;
    // Not in the listing (created since, or an unusual name): ask the file system directly.
    std::error_code error;
    if (!std::filesystem::is_regular_file(_hostPath(path), error)) return false;
    FileStat stat{};
    if (!File::TryFillFileStat(path, &stat)) return false;
    bytes = static_cast<std::uint64_t>(stat.st_size);
    return true;
}

int _fail(int guestErrno) {
    *__error_nid_postfix() = guestErrno;
    return -1;
}

constexpr std::size_t MAX_PATH_LENGTH = 1024;
constexpr std::size_t MAX_NAME_LENGTH = 255;

bool _listedPathIn(const std::string& directory, const std::string& name, std::filesystem::path& hostPath, std::uint64_t& bytes);

bool _listedPath(const char* guestPath, std::filesystem::path& hostPath, std::uint64_t& bytes) {
    const std::string_view text(guestPath);
    const auto separator = text.find_last_of('/');
    if (text.empty() || text.front() != '/' || separator == 0 || text.size() >= MAX_PATH_LENGTH) return false;
    const std::string name(text.substr(separator + 1));
    if (name.empty() || name == "." || name == ".." || name.size() > MAX_NAME_LENGTH || name.find_first_of("\\:") != std::string::npos) return false;
    const std::string directory(text.substr(0, separator));
    try {
        return _listedPathIn(directory, name, hostPath, bytes);
    } catch (const std::exception&) {
        return false;
    }
}

bool _listedPathIn(const std::string& directory, const std::string& name, std::filesystem::path& hostPath, std::uint64_t& bytes) {
    std::filesystem::path hostDirectory;
    std::uint64_t generation = 0;
    {
        std::lock_guard lock(g_hostDirectoriesLock);
        generation = PathAliasGeneration_nid_no_patch();
        if (generation != g_hostDirectoriesGeneration) {
            g_hostDirectories.clear();
            g_hostDirectoriesGeneration = generation;
        }
        if (const auto found = g_hostDirectories.find(directory); found != g_hostDirectories.end()) hostDirectory = found->second;
    }
    if (hostDirectory.empty()) {
        if (ResolvePathError_nid_no_patch(directory.c_str(), hostDirectory, false, true) != 0) return false;
        if (AppArchiveOnly_nid_no_patch(hostDirectory)) return false;
        std::error_code error;
        if (!std::filesystem::is_directory(hostDirectory, error)) return false;
        std::lock_guard lock(g_hostDirectoriesLock);
        if (PathAliasGeneration_nid_no_patch() == generation && g_hostDirectoriesGeneration == generation) g_hostDirectories.emplace(directory, hostDirectory);
    }
    const std::filesystem::path guestName(name);
    std::filesystem::path listedName;
    hostPath = hostDirectory / guestName;
    return _listedSize(hostPath, bytes, &listedName) && listedName == guestName;
}

void _clearHandleCacheOnAliasChange();

bool _hasDotDotComponent(std::string_view path) {
    constexpr std::string_view separators = "/\\";
    std::size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && separators.find(path[pos]) != std::string_view::npos) ++pos;
        const std::size_t end = path.find_first_of(separators, pos);
        const auto component = end == std::string_view::npos ? path.substr(pos) : path.substr(pos, end - pos);
        if (component == "..") return true;
        if (end == std::string_view::npos) break;
        pos = end + 1;
    }
    return false;
}

bool _isAppPath(std::string_view guestPath) {
    return guestPath.starts_with("/app0/") && !_hasDotDotComponent(guestPath);
}

bool _isReadOnlyAppContent(const char* guestPath, const std::filesystem::path& resolvedPath) {
    if (!guestPath || !_isAppPath(guestPath)) return false;
    std::filesystem::path rawApp0;
    if (ResolvePathError_nid_no_patch("/app0", rawApp0, false, true) != 0 || rawApp0.empty()) return false;
    std::error_code error;
    const auto app0Root = std::filesystem::weakly_canonical(rawApp0, error);
    if (error || app0Root.empty()) return false;
    const auto canonicalTarget = std::filesystem::weakly_canonical(resolvedPath, error);
    if (error || canonicalTarget.empty()) return false;
    const auto relative = canonicalTarget.lexically_relative(app0Root);
    return !relative.empty() && relative != "." && *relative.begin() != "..";
}

bool _isCacheEligible(const AprFile& file, std::uint64_t currentGeneration) {
    if (!file.cacheHandle) return false;
    if (file.checkedGeneration.load(std::memory_order_acquire) == currentGeneration) {
        return file.checkedEligible.load(std::memory_order_relaxed);
    }
    std::lock_guard lock(file.eligibilityLock);
    if (file.checkedGeneration.load(std::memory_order_relaxed) == currentGeneration) {
        return file.checkedEligible.load(std::memory_order_relaxed);
    }
    const bool eligible = _isReadOnlyAppContent(file.guestPath.c_str(), file.path);
    file.checkedEligible.store(eligible, std::memory_order_relaxed);
    file.checkedGeneration.store(currentGeneration, std::memory_order_release);
    return eligible;
}

bool _resolve(const char* guestPath, std::uint32_t* id, std::uint64_t* size) {
    _clearHandleCacheOnAliasChange();
    if (!guestPath) return false;
    const std::uint64_t aliasGeneration = PathAliasGeneration_nid_no_patch();
    std::filesystem::path hostPath;
    std::uint64_t bytes = 0;
    bool archived = false;
    AppArchiveNode node{};
    const bool listed = _isAppPath(guestPath);
    if (!listed || !_listedPath(guestPath, hostPath, bytes)) {
        if (ResolvePathError_nid_no_patch(guestPath, hostPath, false, true) != 0) return false;
        if (AppArchiveOnly_nid_no_patch(hostPath)) {
            if (!AppArchiveLookup_nid_no_patch(hostPath, &node)) throw std::logic_error("APR: " + hostPath.string() + " left app0.zar while resolving it");
            if (node.Directory) return false;
            archived = true;
            bytes = node.Size;
        } else if (!_fileSize(hostPath, bytes, listed)) {
            return false;
        }
    }
    const bool cacheHandle = !archived && listed;
    std::lock_guard lock(g_filesLock);
    const auto key = hostPath.string();
    auto found = g_idsByPath.find(key);
    if (found == g_idsByPath.end()) {
        auto entry = std::make_shared<AprFile>();
        entry->path = std::move(hostPath);
        if (!archived) entry->hostPath = _hostPath(entry->path);
        entry->guestPath = guestPath;
        entry->aliasGeneration = aliasGeneration;
        entry->size = bytes;
        entry->archived = archived;
        entry->cacheHandle = cacheHandle;
        entry->node = node;
        found = g_idsByPath.emplace(key, static_cast<std::uint32_t>(g_files.size())).first;
        g_files.push_back(std::move(entry));
    } else {
        auto& current = g_files[found->second];
        if (current->cacheHandle != cacheHandle || current->archived != archived || current->size != bytes ||
            current->aliasGeneration != aliasGeneration || current->guestPath != guestPath ||
            (archived && (current->node.Handle != node.Handle || current->node.Size != node.Size))) {
            auto updated = std::make_shared<AprFile>();
            updated->path = std::move(hostPath);
            if (!archived) updated->hostPath = _hostPath(updated->path);
            updated->guestPath = guestPath;
            updated->aliasGeneration = aliasGeneration;
            updated->size = bytes;
            updated->archived = archived;
            updated->cacheHandle = cacheHandle;
            updated->node = node;
            current = std::move(updated);
        }
    }
    if (id) *id = found->second;
    if (size) *size = bytes;
    return true;
}

std::shared_ptr<AprFile> _file(std::uint32_t id) {
    std::lock_guard lock(g_filesLock);
    if (id >= g_files.size()) throw std::runtime_error("APR: unknown file id " + std::to_string(id));
    return g_files[id];
}

bool _known(std::uint32_t id) {
    std::lock_guard lock(g_filesLock);
    return id < g_files.size();
}

constexpr std::uint32_t INVALID_FILE_ID = 0xFFFFFFFFu;
constexpr int SCE_KERNEL_ERROR_ENOENT = static_cast<int>(0x80020002);

struct PathPrefix {
    bool fits = true;
    std::string text;
};

int _copyPrefix(const char* prefix, PathPrefix& copy) {
    if (!prefix) return 0;
    const int error = CopyGuestPath_nid_no_patch(prefix, copy.text);
    if (error != 0 && error != GUEST_ENAMETOOLONG) return error;
    copy.fits = error == 0;
    return 0;
}

int _entryPath(const PathPrefix& prefix, const char** paths, uint32_t index, std::string& path) {
    path.clear();
    const char* entry = nullptr;
    if (!GuestCopyIn_nid_no_patch(&entry, paths + index, sizeof(entry))) return GUEST_EFAULT;
    if (!entry || !prefix.fits) return 0;
    std::string tail;
    const int error = CopyGuestPath_nid_no_patch(entry, tail);
    if (error != 0 && error != GUEST_ENAMETOOLONG) return error;
    if (error == 0) path = prefix.text + tail;
    return 0;
}

template <typename T>
bool _store(T* destination, T value) {
    return GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
}

int _resolveForEach(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, int* results) {
    if (!paths || !ids) return _fail(GUEST_EINVAL);
    PathPrefix copiedPrefix;
    if (const int error = count != 0 ? _copyPrefix(prefix, copiedPrefix) : 0) return _fail(error);
    std::uint32_t resolvedCount = 0;
    for (uint32_t index = 0; index < count; ++index) {
        std::string path;
        if (const int error = _entryPath(copiedPrefix, paths, index, path)) return _fail(error);
        std::uint32_t id = INVALID_FILE_ID;
        std::uint64_t size = 0;
        const bool resolved = !path.empty() && _resolve(path.c_str(), &id, sizes ? &size : nullptr);
        if (!resolved) {
            id = INVALID_FILE_ID;
            size = 0;
        }
        if (!_store(&ids[index], id) || (sizes && !_store(&sizes[index], size))) return _fail(GUEST_EFAULT);
        if (resolved) ++resolvedCount;
        static const bool trace = std::getenv("APS5_TRACE_APR") != nullptr;
        if (!resolved && trace) {
            if (path.empty()) std::fprintf(stderr, "[apr] resolve entry %u of %u: null or over-long path, reported as not found\n", index, count);
            else std::fprintf(stderr, "[apr] resolve entry %u of %u: %s not found\n", index, count, path.c_str());
        }
        if (results && !_store(&results[index], resolved ? 0 : SCE_KERNEL_ERROR_ENOENT)) return _fail(GUEST_EFAULT);
    }
    return static_cast<int>(resolvedCount);
}

int _resolveAll(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, uint32_t* error_index) {
    PathPrefix copiedPrefix;
    if (const int error = count != 0 ? _copyPrefix(prefix, copiedPrefix) : 0) return _fail(error);
    for (uint32_t index = 0; index < count; ++index) {
        std::string path;
        if (const int error = _entryPath(copiedPrefix, paths, index, path)) return _fail(error);
        std::uint32_t id = INVALID_FILE_ID;
        std::uint64_t size = 0;
        const bool resolved = !path.empty() && _resolve(path.c_str(), &id, sizes ? &size : nullptr);
        if (!resolved) {
            id = INVALID_FILE_ID;
            size = 0;
        }
        if (!_store(&ids[index], id) || (sizes && !_store(&sizes[index], size))) return _fail(GUEST_EFAULT);
        if (!resolved) {
            if (error_index && !_store(error_index, index)) return _fail(GUEST_EFAULT);
            return _fail(GUEST_ENOENT);
        }
    }
    return 0;
}

std::shared_ptr<AprFile> _findFile(std::uint32_t id) {
    std::lock_guard lock(g_filesLock);
    if (id >= g_files.size()) return nullptr;
    return g_files[id];
}

constexpr std::size_t MaxConcurrentReads = 8;
constexpr std::uint64_t MaxSingleWin32Read = 0x40000000ull;
constexpr std::size_t StagedChunkBytes = 1024u * 1024u;

bool _traceApr() {
    static const bool trace = std::getenv("APS5_TRACE_APR") != nullptr;
    return trace;
}

int _failedRead(std::uint32_t fileId, int status, const char* why) {
    if (_traceApr()) std::fprintf(stderr, "[apr] read of file %u failed: %s (0x%x)\n", fileId, why, static_cast<unsigned>(status));
    return status;
}

void _traceRead(const AprFile& file, const Apr::ReadFileCommand& command) {
    if (_traceApr()) {
        std::fprintf(stderr, "[apr] read %s offset=0x%llx size=0x%llx -> 0x%llx\n",
            file.path.string().c_str(),
            static_cast<unsigned long long>(command.offset),
            static_cast<unsigned long long>(command.size),
            static_cast<unsigned long long>(command.destination));
    }
}

bool _rangesOverlap(std::uint64_t aStart, std::uint64_t aSize, std::uint64_t bStart, std::uint64_t bSize) {
    if (aSize == 0 || bSize == 0) return false;
    const auto maxU64 = (std::numeric_limits<std::uint64_t>::max)();
    const std::uint64_t aEnd = aStart <= maxU64 - aSize ? aStart + aSize : maxU64;
    const std::uint64_t bEnd = bStart <= maxU64 - bSize ? bStart + bSize : maxU64;
    return aStart < bEnd && bStart < aEnd;
}

bool _isShortBeforeEof(std::uint64_t offset, std::uint64_t read, std::uint64_t fileSize) {
    return offset < fileSize && read < fileSize - offset;
}

#ifdef _WIN32
bool _isWritableProtect(DWORD protect) {
    const DWORD base = protect & 0xFFu;
    return base == PAGE_READWRITE || base == PAGE_EXECUTE_READWRITE;
}

bool _canDirectRead(std::uint64_t destination, std::uint64_t size) {
    if (size == 0) return true;
    const auto maxPtr = (std::numeric_limits<std::uintptr_t>::max)();
    if (destination == 0 || destination > maxPtr || size > maxPtr - static_cast<std::uintptr_t>(destination)) return false;
    if (GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(destination), 1) ||
        GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(destination + size - 1), 1)) return false;
    std::uintptr_t current = static_cast<std::uintptr_t>(destination);
    const std::uintptr_t end = current + static_cast<std::uintptr_t>(size);
    while (current < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(current), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 || !_isWritableProtect(mbi.Protect)) return false;
        const std::uintptr_t regionBase = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const std::uintptr_t regionEnd = mbi.RegionSize <= maxPtr - regionBase ? regionBase + mbi.RegionSize : maxPtr;
        if (regionEnd <= current) return false;
        if (regionEnd >= end) break;
        current = regionEnd;
    }
    return true;
}

DWORD _injectedDirectReadError() {
    static const DWORD error = [] {
        const char* value = std::getenv("APS5_APR_DIRECT_READ_ERROR");
        return value == nullptr ? DWORD{0} : static_cast<DWORD>(std::strtoul(value, nullptr, 10));
    }();
    return error;
}
#endif

struct OpenHandle {
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
    ULONGLONG volumeSerial = 0;
    std::array<std::uint8_t, 16> fileId{};
    bool hasFileId = false;
#else
    int fd = -1;
    dev_t dev = 0;
    ino_t ino = 0;
#endif
    ~OpenHandle() {
#ifdef _WIN32
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
#else
        if (fd != -1) ::close(fd);
#endif
    }
};

#ifdef _WIN32
bool _canCacheHandle(const OpenHandle& handle) {
    return handle.hasFileId;
}

bool _isWindowsHandleLive(HANDLE handle) {
    FILE_STANDARD_INFO info{};
    return GetFileInformationByHandleEx(handle, FileStandardInfo, &info, sizeof(info)) != 0 && !info.DeletePending && info.NumberOfLinks != 0;
}

int _mapWindowsOpenError(DWORD error) {
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_DRIVE) return SCE_KERNEL_ERROR_ENOENT;
    return SCE_KERNEL_ERROR_EIO;
}

std::shared_ptr<OpenHandle> _openHandle(const AprFile& file, int& openError, bool* fdExhausted = nullptr) {
    if (fdExhausted) *fdExhausted = false;
    openError = 0;
    const HANDLE opened = CreateFileW(
        file.hostPath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED | FILE_FLAG_RANDOM_ACCESS,
        nullptr);
    if (opened == INVALID_HANDLE_VALUE) {
        openError = _mapWindowsOpenError(GetLastError());
        return nullptr;
    }
    auto handle = std::make_shared<OpenHandle>();
    handle->handle = opened;
    FILE_ID_INFO info{};
    if (GetFileInformationByHandleEx(opened, FileIdInfo, &info, sizeof(info)) != 0) {
        handle->volumeSerial = info.VolumeSerialNumber;
        std::memcpy(handle->fileId.data(), info.FileId.Identifier, sizeof(info.FileId.Identifier));
        handle->hasFileId = true;
    }
    return handle;
}

bool _isCachedHandleValid(const OpenHandle& handle, const std::filesystem::path& hostPath) {
    if (!handle.hasFileId || handle.handle == INVALID_HANDLE_VALUE || !_isWindowsHandleLive(handle.handle)) return false;
    const HANDLE probe = CreateFileW(
        hostPath.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (probe == INVALID_HANDLE_VALUE) return false;
    FILE_ID_INFO info{};
    const BOOL ok = GetFileInformationByHandleEx(probe, FileIdInfo, &info, sizeof(info));
    CloseHandle(probe);
    return ok != 0 &&
           info.VolumeSerialNumber == handle.volumeSerial &&
           std::memcmp(info.FileId.Identifier, handle.fileId.data(), sizeof(info.FileId.Identifier)) == 0;
}

class OverlappedEventPool {
public:
    static constexpr std::size_t MaxIdleEvents = 32;

    HANDLE Acquire() {
        {
            std::lock_guard lock(mutex_);
            if (!free_.empty()) {
                const HANDLE event = free_.back();
                free_.pop_back();
                return event;
            }
        }
        const HANDLE created = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (created == nullptr) throw std::runtime_error("APR: CreateEventW failed");
        return created;
    }

    void Release(HANDLE event) {
        if (event == nullptr) return;
        {
            std::lock_guard lock(mutex_);
            if (free_.size() < MaxIdleEvents) {
                free_.push_back(event);
                return;
            }
        }
        CloseHandle(event);
    }

private:
    std::mutex mutex_;
    std::vector<HANDLE> free_;
};

OverlappedEventPool& _eventPool() {
    static auto* const pool = new OverlappedEventPool();
    return *pool;
}

struct WindowsReadSlot {
    bool active = false;
    bool pending = false;
    bool direct = true;
    std::size_t orderIndex = 0;
    Apr::ReadFileCommand command{};
    std::shared_ptr<OpenHandle> openHandle;
    HANDLE fileHandle = INVALID_HANDLE_VALUE;
    std::optional<GuestArena::HostWrite> hostWrite;
    std::uint64_t read = 0;
    std::uint64_t chunkRequested = 0;
    std::vector<char> staging;
    OVERLAPPED overlapped{};
};

int _finishShortWindowsRead(const WindowsReadSlot& slot) {
    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(slot.fileHandle, &fileSize) || fileSize.QuadPart < 0 ||
        _isShortBeforeEof(slot.command.offset, slot.read, static_cast<std::uint64_t>(fileSize.QuadPart))) {
        return _failedRead(slot.command.fileId, SCE_KERNEL_ERROR_EIO, "the read came back short before the end of the file");
    }
    if (slot.read < slot.command.size) {
        if (_traceApr()) std::fprintf(stderr, "[apr] read of file %u SHORT: 0x%llx of 0x%llx at offset 0x%llx (rest zero-filled)\n", slot.command.fileId, static_cast<unsigned long long>(slot.read), static_cast<unsigned long long>(slot.command.size), static_cast<unsigned long long>(slot.command.offset));
        std::memset(reinterpret_cast<char*>(slot.command.destination) + slot.read, 0, static_cast<std::size_t>(slot.command.size - slot.read));
    }
    return 0;
}
#else
bool _isPosixHandleMatchesPath(const OpenHandle& handle, const std::filesystem::path& hostPath) {
    if (handle.fd == -1) return false;
    struct stat fdStat {};
    struct stat pathStat {};
    return ::fstat(handle.fd, &fdStat) == 0 && fdStat.st_nlink > 0 &&
           ::stat(hostPath.c_str(), &pathStat) == 0 &&
           fdStat.st_dev == pathStat.st_dev && fdStat.st_ino == pathStat.st_ino;
}

int _mapPosixOpenError(int err) {
    if (err == ENOENT || err == ENOTDIR) return SCE_KERNEL_ERROR_ENOENT;
    return SCE_KERNEL_ERROR_EIO;
}

std::shared_ptr<OpenHandle> _openHandle(const AprFile& file, int& openError, bool* fdExhausted = nullptr) {
    if (fdExhausted) *fdExhausted = false;
    openError = 0;
    const int opened = ::open(file.hostPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (opened == -1) {
        const int err = errno;
        if (fdExhausted && (err == EMFILE || err == ENFILE)) *fdExhausted = true;
        openError = _mapPosixOpenError(err);
        return nullptr;
    }
    struct stat st {};
    if (::fstat(opened, &st) != 0) {
        const int err = errno;
        ::close(opened);
        openError = _mapPosixOpenError(err);
        return nullptr;
    }
    auto handle = std::make_shared<OpenHandle>();
    handle->fd = opened;
    handle->dev = st.st_dev;
    handle->ino = st.st_ino;
    return handle;
}

bool _canCacheHandle(const OpenHandle&) {
    return true;
}

bool _isCachedHandleValid(const OpenHandle& handle, const std::filesystem::path& hostPath) {
    return _isPosixHandleMatchesPath(handle, hostPath);
}

int _readPosixRegular(int fd, const Apr::ReadFileCommand& command) {
    const GuestArena::HostWrite destination(reinterpret_cast<void*>(command.destination), command.size);
    if (!destination.Open()) return _failedRead(command.fileId, SCE_KERNEL_ERROR_EFAULT, "the destination is not writable guest memory");
    if (command.offset > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)())) {
        return _failedRead(command.fileId, SCE_KERNEL_ERROR_EIO, "the host read failed");
    }
    if (command.size == 0) return 0;
    bool direct = true;
    std::vector<char> staging;
    std::uint64_t read = 0;
    while (read < command.size) {
        const auto pos = command.offset + read;
        if (pos > static_cast<std::uint64_t>((std::numeric_limits<off_t>::max)())) {
            return _failedRead(command.fileId, SCE_KERNEL_ERROR_EIO, "the host read failed");
        }
        const std::size_t wanted = direct
            ? static_cast<std::size_t>(std::min<std::uint64_t>(command.size - read, 0x40000000ull))
            : static_cast<std::size_t>(std::min<std::uint64_t>(command.size - read, StagedChunkBytes));
        if (!direct && staging.size() < wanted) staging.resize(wanted);
        void* const buf = direct ? reinterpret_cast<char*>(command.destination) + read : staging.data();
        const ssize_t got = ::pread(fd, buf, wanted, static_cast<off_t>(pos));
        if (got < 0) {
            if (errno == EINTR) continue;
            if (errno == EFAULT && direct) {
                direct = false;
                continue;
            }
            return _failedRead(command.fileId, SCE_KERNEL_ERROR_EIO, "the host read failed");
        }
        if (got == 0) break;
        if (!direct) std::memcpy(reinterpret_cast<char*>(command.destination) + read, staging.data(), static_cast<std::size_t>(got));
        read += static_cast<std::uint64_t>(got);
    }
    if (read != command.size) {
        struct stat st {};
        if (::fstat(fd, &st) != 0 || st.st_size < 0 || _isShortBeforeEof(command.offset, read, static_cast<std::uint64_t>(st.st_size))) {
            return _failedRead(command.fileId, SCE_KERNEL_ERROR_EIO, "the read came back short before the end of the file");
        }
        if (_traceApr()) std::fprintf(stderr, "[apr] read of file %u SHORT: 0x%llx of 0x%llx at offset 0x%llx (rest zero-filled)\n", command.fileId, static_cast<unsigned long long>(read), static_cast<unsigned long long>(command.size), static_cast<unsigned long long>(command.offset));
        std::memset(reinterpret_cast<char*>(command.destination) + read, 0, static_cast<std::size_t>(command.size - read));
    }
    return 0;
}

class PosixReadPool {
public:
    static constexpr std::size_t WorkerCount = MaxConcurrentReads - 1;

    template <class Fn>
    void Dispatch(std::size_t taskCount, Fn&& fn) {
        if (taskCount <= 1) {
            for (std::size_t i = 0; i < taskCount; ++i) fn(i);
            return;
        }
        std::unique_lock dispatchLock(dispatchMutex_, std::try_to_lock);
        if (!dispatchLock.owns_lock()) {
            for (std::size_t i = 0; i < taskCount; ++i) fn(i);
            return;
        }
        EnsureStarted();
        std::atomic<std::size_t> next{0};
        std::mutex doneMutex;
        std::condition_variable doneCv;
        std::size_t activeWorkers = std::min(taskCount - 1, WorkerCount);
        std::size_t remainingWorkers = activeWorkers;
        std::exception_ptr firstException = nullptr;
        std::size_t firstExceptionIndex = taskCount;
        std::function<void()> job = [&] {
            for (;;) {
                const std::size_t idx = next.fetch_add(1, std::memory_order_relaxed);
                if (idx >= taskCount) break;
                try {
                    fn(idx);
                } catch (...) {
                    std::lock_guard lock(doneMutex);
                    if (idx < firstExceptionIndex) {
                        firstExceptionIndex = idx;
                        firstException = std::current_exception();
                    }
                }
            }
        };
        {
            std::lock_guard lock(mutex_);
            job_ = &job;
            pendingWorkers_ = activeWorkers;
            doneMutex_ = &doneMutex;
            doneCv_ = &doneCv;
            remainingWorkers_ = &remainingWorkers;
            ++generation_;
        }
        cv_.notify_all();
        job();
        {
            std::unique_lock doneLock(doneMutex);
            doneCv.wait(doneLock, [&] { return remainingWorkers == 0; });
        }
        {
            std::lock_guard lock(mutex_);
            job_ = nullptr;
            doneMutex_ = nullptr;
            doneCv_ = nullptr;
            remainingWorkers_ = nullptr;
        }
        if (firstException) std::rethrow_exception(firstException);
    }

private:
    void EnsureStarted() {
        std::call_once(started_, [&] {
            for (std::size_t i = 0; i < WorkerCount; ++i) {
                Libc::StartHostThread([this] {
                    std::uint64_t seen = 0;
                    for (;;) {
                        std::function<void()>* job = nullptr;
                        std::mutex* doneMutex = nullptr;
                        std::condition_variable* doneCv = nullptr;
                        std::size_t* remaining = nullptr;
                        bool work = false;
                        {
                            std::unique_lock lock(mutex_);
                            cv_.wait(lock, [&] { return generation_ != seen; });
                            seen = generation_;
                            if (pendingWorkers_ > 0) {
                                --pendingWorkers_;
                                job = job_;
                                doneMutex = doneMutex_;
                                doneCv = doneCv_;
                                remaining = remainingWorkers_;
                                work = true;
                            }
                        }
                        if (!work) continue;
                        (*job)();
                        {
                            std::lock_guard doneLock(*doneMutex);
                            if (--(*remaining) == 0) doneCv->notify_one();
                        }
                    }
                }).detach();
            }
        });
    }

    std::once_flag started_;
    std::mutex dispatchMutex_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::uint64_t generation_ = 0;
    std::size_t pendingWorkers_ = 0;
    std::function<void()>* job_ = nullptr;
    std::mutex* doneMutex_ = nullptr;
    std::condition_variable* doneCv_ = nullptr;
    std::size_t* remainingWorkers_ = nullptr;
};

PosixReadPool& _posixPool() {
    static auto* const pool = new PosixReadPool();
    return *pool;
}
#endif

class HandleCache {
public:
    static constexpr std::size_t MaxCachedHandles = 64;

    void MaybeClearForAliasChange() {
        const std::uint64_t aliasGeneration = PathAliasGeneration_nid_no_patch();
        if (generation_.load(std::memory_order_acquire) == aliasGeneration) return;
        std::unordered_map<std::uint32_t, Entry> stale;
        {
            std::lock_guard lock(mutex_);
            if (generation_.load(std::memory_order_relaxed) == aliasGeneration) return;
            generation_.store(aliasGeneration, std::memory_order_release);
            stale.swap(entries_);
            lru_.clear();
        }
    }

    std::shared_ptr<OpenHandle> Acquire(std::uint32_t fileId, const AprFile& file, int& openError, bool* fdExhausted = nullptr, bool* cacheable = nullptr) {
        MaybeClearForAliasChange();
        openError = 0;
        if (fdExhausted) *fdExhausted = false;
        if (cacheable) *cacheable = false;
        const std::uint64_t aliasGeneration = PathAliasGeneration_nid_no_patch();
        if (!_isCacheEligible(file, aliasGeneration)) return _openHandle(file, openError, fdExhausted);

        std::shared_ptr<OpenHandle> cached;
        {
            std::lock_guard lock(mutex_);
            if (generation_.load(std::memory_order_relaxed) != aliasGeneration) {
                generation_.store(aliasGeneration, std::memory_order_release);
                entries_.clear();
                lru_.clear();
            } else if (const auto it = entries_.find(fileId); it != entries_.end()) {
                lru_.splice(lru_.begin(), lru_, it->second.lruIt);
                cached = it->second.handle;
            }
        }

        if (cached && _isCachedHandleValid(*cached, file.hostPath)) {
            if (cacheable) *cacheable = true;
            return cached;
        }

        auto reopened = _openHandle(file, openError, fdExhausted);
        if (reopened && !_canCacheHandle(*reopened)) return reopened;
        std::shared_ptr<OpenHandle> displaced;
        {
            std::lock_guard lock(mutex_);
            if (generation_.load(std::memory_order_relaxed) != aliasGeneration) {
                return reopened;
            }
            if (const auto it = entries_.find(fileId); it != entries_.end()) {
                if (!reopened) {
                    if (it->second.handle == cached) {
                        displaced = std::move(it->second.handle);
                        lru_.erase(it->second.lruIt);
                        entries_.erase(it);
                    }
                    return nullptr;
                }
                if (it->second.handle && it->second.handle != cached && _isCachedHandleValid(*it->second.handle, file.hostPath)) {
                    lru_.splice(lru_.begin(), lru_, it->second.lruIt);
                    if (cacheable) *cacheable = true;
                    return it->second.handle;
                }
                displaced = std::move(it->second.handle);
                it->second.handle = reopened;
                lru_.splice(lru_.begin(), lru_, it->second.lruIt);
                if (cacheable) *cacheable = true;
                return reopened;
            }
            if (!reopened) return nullptr;
            lru_.push_front(fileId);
            entries_.emplace(fileId, Entry{reopened, lru_.begin()});
            if (entries_.size() > MaxCachedHandles) {
                const std::uint32_t victim = lru_.back();
                lru_.pop_back();
                if (const auto vit = entries_.find(victim); vit != entries_.end()) {
                    displaced = std::move(vit->second.handle);
                    entries_.erase(vit);
                }
            }
            if (cacheable) *cacheable = true;
        }
        return reopened;
    }

private:
    struct Entry {
        std::shared_ptr<OpenHandle> handle;
        std::list<std::uint32_t>::iterator lruIt;
    };

    std::atomic<std::uint64_t> generation_{0};
    std::mutex mutex_;
    std::list<std::uint32_t> lru_;
    std::unordered_map<std::uint32_t, Entry> entries_;
};

HandleCache& _handleCache() {
    static auto* const cache = new HandleCache();
    return *cache;
}

void _clearHandleCacheOnAliasChange() {
    _handleCache().MaybeClearForAliasChange();
}

struct PhysicalInterval {
    std::uint64_t start;
    std::uint64_t end;
};

struct DestinationAliasInfo {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    bool classified = false;
    bool mayAliasAny = false;
    std::vector<PhysicalInterval> phys;
};

void _snapshotAmmWindow(std::uintptr_t& base, std::uint64_t& end);
void _classifyDestination(const Apr::ReadFileCommand& command, std::uintptr_t ammBase, std::uint64_t ammEnd, DestinationAliasInfo& info);
bool _destinationsMayAlias(const DestinationAliasInfo& a, const DestinationAliasInfo& b);

int _readArchived(const AprFile& file, const Apr::ReadFileCommand& command) {
    const GuestArena::HostWrite destination(reinterpret_cast<void*>(command.destination), command.size);
    if (!destination.Open()) return _failedRead(command.fileId, SCE_KERNEL_ERROR_EFAULT, "the destination is not writable guest memory");
#ifdef _WIN32
    const bool direct = _canDirectRead(command.destination, command.size);
#else
    const bool direct = true;
#endif
    constexpr std::uint64_t MaxDirectArchiveChunkBytes = 16u * 1024u * 1024u;
    std::vector<char> staging;
    if (!direct) staging.resize(static_cast<std::size_t>(std::min<std::uint64_t>(command.size, 64u * 1024u)));
    std::uint64_t read = 0;
    while (read < command.size && _isShortBeforeEof(command.offset, read, file.node.Size)) {
        const auto wanted = std::min<std::uint64_t>(command.size - read, direct ? MaxDirectArchiveChunkBytes : staging.size());
        char* const target = direct ? reinterpret_cast<char*>(command.destination) + read : staging.data();
        const auto obtained = AppArchiveRead_nid_no_patch(file.node.Handle, command.offset + read, target, wanted);
        if (!direct && obtained != 0) std::memcpy(reinterpret_cast<char*>(command.destination) + read, staging.data(), static_cast<std::size_t>(obtained));
        read += obtained;
        if (obtained != wanted) break;
    }
    if (read != command.size) {
        if (_isShortBeforeEof(command.offset, read, file.node.Size)) return _failedRead(command.fileId, SCE_KERNEL_ERROR_EIO, "the archive read came back short before the end of the entry");
        if (_traceApr()) std::fprintf(stderr, "[apr] read of file %u SHORT: 0x%llx of 0x%llx at offset 0x%llx (rest zero-filled)\n", command.fileId, static_cast<unsigned long long>(read), static_cast<unsigned long long>(command.size), static_cast<unsigned long long>(command.offset));
        std::memset(reinterpret_cast<char*>(command.destination) + read, 0, static_cast<std::size_t>(command.size - read));
    }
    return 0;
}

void _executeReads(const std::vector<Apr::ReadFileCommand>& commands, int& status) {
    if (commands.empty()) return;
    _clearHandleCacheOnAliasChange();
    std::vector<std::shared_ptr<AprFile>> files;
    files.reserve(commands.size());
    {
        std::lock_guard lock(g_filesLock);
        for (const auto& cmd : commands) {
            files.push_back(cmd.fileId < g_files.size() ? g_files[cmd.fileId] : nullptr);
        }
    }

    std::size_t firstErrorIndex = commands.size();
    int firstError = 0;
    const auto recordError = [&](std::size_t index, int err) {
        if (err != 0 && index < firstErrorIndex) {
            firstErrorIndex = index;
            firstError = err;
        }
    };

    constexpr std::size_t MaxBatchCachedHandles = 32;
#ifdef _WIN32
    std::unordered_map<std::uint32_t, std::shared_ptr<OpenHandle>> batchHandles;
    std::array<HANDLE, MaxConcurrentReads> events{};
    struct EventGuard {
        std::array<HANDLE, MaxConcurrentReads>& events;
        ~EventGuard() {
            for (HANDLE ev : events) {
                if (ev != nullptr) _eventPool().Release(ev);
            }
        }
    } eventGuard{events};

    std::array<WindowsReadSlot, MaxConcurrentReads> slots;
    struct SlotGuard {
        std::array<WindowsReadSlot, MaxConcurrentReads>& slots;
        ~SlotGuard() {
            for (auto& slot : slots) {
                if (slot.active && slot.pending) {
                    CancelIoEx(slot.fileHandle, &slot.overlapped);
                    DWORD unused = 0;
                    GetOverlappedResult(slot.fileHandle, &slot.overlapped, &unused, TRUE);
                    slot.pending = false;
                }
            }
            for (auto& slot : slots) {
                slot.hostWrite.reset();
                slot.fileHandle = INVALID_HANDLE_VALUE;
                slot.openHandle.reset();
                slot.active = false;
            }
        }
    } slotGuard{slots};

    const auto finishSlot = [&](WindowsReadSlot& slot, int err) {
        if (err != 0) recordError(slot.orderIndex, err);
        slot.hostWrite.reset();
        slot.fileHandle = INVALID_HANDLE_VALUE;
        slot.openHandle.reset();
        slot.active = false;
        slot.pending = false;
    };

    const auto handleChunkOutcome = [&](WindowsReadSlot& slot, BOOL ok, DWORD transferred, DWORD err) -> bool {
        if (ok) {
            if (transferred != 0 && !slot.direct) {
                std::memcpy(reinterpret_cast<char*>(slot.command.destination) + slot.read, slot.staging.data(), transferred);
            }
            slot.read += transferred;
            if (transferred < slot.chunkRequested) {
                finishSlot(slot, _finishShortWindowsRead(slot));
                return false;
            }
            if (slot.read == slot.command.size) {
                finishSlot(slot, 0);
                return false;
            }
            return true;
        }
        if (err == ERROR_IO_PENDING) {
            slot.pending = true;
            return false;
        }
        if (err == ERROR_HANDLE_EOF) {
            finishSlot(slot, _finishShortWindowsRead(slot));
            return false;
        }
        if (slot.direct) {
            slot.direct = false;
            return true;
        }
        finishSlot(slot, _failedRead(slot.command.fileId, SCE_KERNEL_ERROR_EIO, "the host read failed"));
        return false;
    };

    const auto driveSlot = [&](std::size_t slotIndex) {
        auto& slot = slots[slotIndex];
        for (;;) {
            const std::uint64_t remaining = slot.command.size - slot.read;
            const std::size_t wantedStaging = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, StagedChunkBytes));
            if (!slot.direct && slot.staging.size() < wantedStaging) slot.staging.resize(wantedStaging);
            const DWORD toRead = static_cast<DWORD>(slot.direct
                ? std::min<std::uint64_t>(remaining, MaxSingleWin32Read)
                : std::min<std::uint64_t>(remaining, StagedChunkBytes));
            slot.chunkRequested = toRead;
            void* const readBuffer = slot.direct
                ? reinterpret_cast<char*>(slot.command.destination) + slot.read
                : slot.staging.data();

            if (events[slotIndex] == nullptr) events[slotIndex] = _eventPool().Acquire();
            const HANDLE ev = events[slotIndex];
            ResetEvent(ev);
            const std::uint64_t pos = slot.command.offset + slot.read;
            slot.overlapped = {};
            slot.overlapped.Offset = static_cast<DWORD>(pos & 0xFFFFFFFFull);
            slot.overlapped.OffsetHigh = static_cast<DWORD>(pos >> 32u);
            slot.overlapped.hEvent = ev;

            DWORD transferred = 0;
            if (slot.direct && _injectedDirectReadError() != 0) {
                if (!handleChunkOutcome(slot, FALSE, 0, _injectedDirectReadError())) return;
                continue;
            }
            BOOL ok = ReadFile(slot.fileHandle, readBuffer, toRead, &transferred, &slot.overlapped);
            DWORD err = ok ? ERROR_SUCCESS : GetLastError();
            if (ok && !GetOverlappedResult(slot.fileHandle, &slot.overlapped, &transferred, FALSE)) {
                ok = FALSE;
                err = GetLastError();
            }
            if (!handleChunkOutcome(slot, ok, transferred, err)) return;
        }
    };

    const auto reapSlot = [&](std::size_t slotIndex, BOOL wait) {
        auto& slot = slots[slotIndex];
        DWORD transferred = 0;
        const BOOL ok = GetOverlappedResult(slot.fileHandle, &slot.overlapped, &transferred, wait);
        const DWORD err = ok ? ERROR_SUCCESS : GetLastError();
        if (!ok && !wait && err == ERROR_IO_INCOMPLETE) return;
        slot.pending = false;
        if (handleChunkOutcome(slot, ok, transferred, err)) driveSlot(slotIndex);
    };

    std::vector<DestinationAliasInfo> aliasInfos;
    std::uintptr_t batchAmmBase = 0;
    std::uint64_t batchAmmEnd = 0;
    const auto ensureClassified = [&](std::size_t cmdIndex) -> const DestinationAliasInfo& {
        if (aliasInfos.empty()) {
            aliasInfos.resize(commands.size());
            _snapshotAmmWindow(batchAmmBase, batchAmmEnd);
        }
        auto& info = aliasInfos[cmdIndex];
        if (!info.classified) _classifyDestination(commands[cmdIndex], batchAmmBase, batchAmmEnd, info);
        return info;
    };

    const auto hasActiveOverlap = [&](std::size_t candidateIndex) {
        const auto& candidate = commands[candidateIndex];
        for (const auto& slot : slots) {
            if (!slot.active) continue;
            if (slot.command.size == 0 || candidate.size == 0) continue;
            if (_rangesOverlap(slot.command.destination, slot.command.size, candidate.destination, candidate.size)) {
                return true;
            }
            if (_destinationsMayAlias(ensureClassified(slot.orderIndex), ensureClassified(candidateIndex))) {
                return true;
            }
        }
        return false;
    };

    const auto startCommand = [&](std::size_t slotIndex, std::size_t cmdIndex) {
        const auto& cmd = commands[cmdIndex];
        const auto& filePtr = files[cmdIndex];
        if (!filePtr) {
            recordError(cmdIndex, _failedRead(cmd.fileId, SCE_KERNEL_ERROR_ENOENT, "unknown file id"));
            return;
        }
        _traceRead(*filePtr, cmd);
        if (filePtr->archived) {
            recordError(cmdIndex, _readArchived(*filePtr, cmd));
            return;
        }
        int openError = 0;
        std::shared_ptr<OpenHandle> handle;
        const bool cacheEligible = _isCacheEligible(*filePtr, PathAliasGeneration_nid_no_patch());
        if (cacheEligible) {
            if (const auto it = batchHandles.find(cmd.fileId); it != batchHandles.end()) {
                handle = it->second;
            }
        }
        if (!handle) {
            bool cacheable = false;
            handle = _handleCache().Acquire(cmd.fileId, *filePtr, openError, nullptr, &cacheable);
            if (cacheable && handle && handle->handle != INVALID_HANDLE_VALUE && batchHandles.size() < MaxBatchCachedHandles) {
                batchHandles.emplace(cmd.fileId, handle);
            }
        }
        if (!handle || handle->handle == INVALID_HANDLE_VALUE) {
            recordError(cmdIndex, _failedRead(cmd.fileId, openError != 0 ? openError : SCE_KERNEL_ERROR_ENOENT, "cannot open the file"));
            return;
        }
        auto& slot = slots[slotIndex];
        slot.hostWrite.emplace(reinterpret_cast<void*>(cmd.destination), cmd.size);
        if (!slot.hostWrite->Open()) {
            slot.hostWrite.reset();
            recordError(cmdIndex, _failedRead(cmd.fileId, SCE_KERNEL_ERROR_EFAULT, "the destination is not writable guest memory"));
            return;
        }
        if (cmd.offset > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)())) {
            slot.hostWrite.reset();
            recordError(cmdIndex, _failedRead(cmd.fileId, SCE_KERNEL_ERROR_EIO, "the host read failed"));
            return;
        }
        if (cmd.size == 0) {
            slot.hostWrite.reset();
            return;
        }
        slot.active = true;
        slot.pending = false;
        slot.orderIndex = cmdIndex;
        slot.command = cmd;
        slot.openHandle = std::move(handle);
        slot.fileHandle = slot.openHandle->handle;
        slot.read = 0;
        slot.direct = _canDirectRead(cmd.destination, cmd.size);
        driveSlot(slotIndex);
    };

    std::size_t nextIndex = 0;
    for (;;) {
        while (nextIndex < commands.size()) {
            std::size_t freeSlot = MaxConcurrentReads;
            for (std::size_t i = 0; i < MaxConcurrentReads; ++i) {
                if (!slots[i].active) {
                    freeSlot = i;
                    break;
                }
            }
            if (freeSlot == MaxConcurrentReads) break;
            if (hasActiveOverlap(nextIndex)) break;
            startCommand(freeSlot, nextIndex);
            ++nextIndex;
        }

        std::array<HANDLE, MaxConcurrentReads> waitHandles{};
        std::array<std::size_t, MaxConcurrentReads> waitSlotIndices{};
        DWORD waitCount = 0;
        for (std::size_t i = 0; i < MaxConcurrentReads; ++i) {
            if (slots[i].active && slots[i].pending) {
                waitHandles[waitCount] = slots[i].overlapped.hEvent;
                waitSlotIndices[waitCount] = i;
                ++waitCount;
            }
        }
        if (waitCount == 0) {
            if (nextIndex >= commands.size()) break;
            continue;
        }

        const DWORD waited = WaitForMultipleObjects(waitCount, waitHandles.data(), FALSE, INFINITE);
        if (waited < WAIT_OBJECT_0 || waited >= WAIT_OBJECT_0 + waitCount) {
            throw std::runtime_error("APR: WaitForMultipleObjects failed");
        }
        const DWORD signaledPos = waited - WAIT_OBJECT_0;
        reapSlot(waitSlotIndices[signaledPos], TRUE);
        for (DWORD pos = 0; pos < waitCount; ++pos) {
            if (pos == signaledPos) continue;
            const std::size_t slotIdx = waitSlotIndices[pos];
            if (slots[slotIdx].active && slots[slotIdx].pending) reapSlot(slotIdx, FALSE);
        }
    }
#else
    std::unordered_map<std::uint32_t, std::shared_ptr<OpenHandle>> batchHandles;

    const auto runOne = [&](std::size_t cmdIndex, bool allowDefer, bool traceRead, bool& deferredFdLimit) -> int {
        deferredFdLimit = false;
        const auto& cmd = commands[cmdIndex];
        const auto& filePtr = files[cmdIndex];
        if (!filePtr) return _failedRead(cmd.fileId, SCE_KERNEL_ERROR_ENOENT, "unknown file id");
        if (traceRead) _traceRead(*filePtr, cmd);
        if (filePtr->archived) return _readArchived(*filePtr, cmd);
        int openError = 0;
        bool fdExhausted = false;
        std::shared_ptr<OpenHandle> handle;
        const bool cacheEligible = _isCacheEligible(*filePtr, PathAliasGeneration_nid_no_patch());
        if (cacheEligible) {
            if (const auto it = batchHandles.find(cmd.fileId); it != batchHandles.end()) {
                handle = it->second;
            }
        }
        if (!handle) handle = _handleCache().Acquire(cmd.fileId, *filePtr, openError, &fdExhausted);
        if (!handle || handle->fd == -1) {
            if (allowDefer && fdExhausted) {
                deferredFdLimit = true;
                return 0;
            }
            return _failedRead(cmd.fileId, openError != 0 ? openError : SCE_KERNEL_ERROR_ENOENT, "cannot open the file");
        }
        return _readPosixRegular(handle->fd, cmd);
    };

    if (commands.size() <= 1) {
        bool unused = false;
        recordError(0, runOne(0, false, true, unused));
    } else {
        std::vector<int> waveErrors(commands.size(), 0);
        std::vector<char> waveDeferred(commands.size(), 0);
        std::vector<DestinationAliasInfo> aliasInfos(commands.size());
        std::uintptr_t batchAmmBase = 0;
        std::uint64_t batchAmmEnd = 0;
        _snapshotAmmWindow(batchAmmBase, batchAmmEnd);
        const auto ensureClassified = [&](std::size_t cmdIndex) -> const DestinationAliasInfo& {
            auto& info = aliasInfos[cmdIndex];
            if (!info.classified) _classifyDestination(commands[cmdIndex], batchAmmBase, batchAmmEnd, info);
            return info;
        };
        std::size_t waveStart = 0;
        while (waveStart < commands.size()) {
            std::size_t waveEnd = waveStart;
            while (waveEnd < commands.size() && waveEnd - waveStart < MaxConcurrentReads) {
                bool conflicts = false;
                for (std::size_t j = waveStart; j < waveEnd; ++j) {
                    if (commands[j].size == 0 || commands[waveEnd].size == 0) continue;
                    if (_rangesOverlap(commands[j].destination, commands[j].size, commands[waveEnd].destination, commands[waveEnd].size) ||
                        _destinationsMayAlias(ensureClassified(j), ensureClassified(waveEnd))) {
                        conflicts = true;
                        break;
                    }
                }
                if (conflicts) break;
                ++waveEnd;
            }
            if (waveEnd - waveStart > 1) {
                const std::uint64_t waveGeneration = PathAliasGeneration_nid_no_patch();
                for (std::size_t i = waveStart; i < waveEnd && batchHandles.size() < MaxBatchCachedHandles; ++i) {
                    const auto fileId = commands[i].fileId;
                    const auto& filePtr = files[i];
                    if (!filePtr || filePtr->archived || !_isCacheEligible(*filePtr, waveGeneration)) continue;
                    if (batchHandles.find(fileId) != batchHandles.end()) continue;
                    int unusedError = 0;
                    bool unusedExhausted = false;
                    bool cacheable = false;
                    auto cached = _handleCache().Acquire(fileId, *filePtr, unusedError, &unusedExhausted, &cacheable);
                    if (cacheable && cached && cached->fd != -1) batchHandles.emplace(fileId, std::move(cached));
                }
            }
            _posixPool().Dispatch(waveEnd - waveStart, [&](std::size_t offset) {
                const std::size_t idx = waveStart + offset;
                bool deferred = false;
                waveErrors[idx] = runOne(idx, true, true, deferred);
                waveDeferred[idx] = deferred ? 1 : 0;
            });
            bool anyDeferred = false;
            for (std::size_t idx = waveStart; idx < waveEnd; ++idx) {
                if (waveDeferred[idx] != 0) {
                    anyDeferred = true;
                    break;
                }
            }
            if (anyDeferred) batchHandles.clear();
            for (std::size_t idx = waveStart; idx < waveEnd; ++idx) {
                if (waveDeferred[idx] != 0) {
                    bool unused = false;
                    waveErrors[idx] = runOne(idx, false, false, unused);
                }
                recordError(idx, waveErrors[idx]);
            }
            batchHandles.clear();
            waveStart = waveEnd;
        }
    }
#endif

    if (status == 0 && firstError != 0) status = firstError;
}

std::string _addressText(std::uint64_t address) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(address));
    return text;
}

void _storeGuestAddress(std::uint64_t address, std::uint64_t value) {
    auto* target = reinterpret_cast<std::uint64_t*>(address);
    if (target != nullptr && address % std::atomic_ref<std::uint64_t>::required_alignment == 0) {
        const GuestArena::HostWrite writeAccess(target, sizeof(value));
        if (writeAccess.Open() && GuestWritable_nid_no_patch(target, sizeof(value))) {
            std::atomic_ref<std::uint64_t>(*target).store(value, std::memory_order_release);
            return;
        }
    }
    throw std::runtime_error("APR: the write address " + _addressText(address) + " is not writable guest memory");
}

std::uint64_t _loadGuestAddress(std::uint64_t address) {
    std::uint64_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(address), sizeof(value)))
        throw std::runtime_error("APR: the wait address " + _addressText(address) + " is not readable guest memory");
    return value;
}

void _writeAddress(const Apr::WriteAddressCommand& command) {
    if (command.flags != 0) throw std::runtime_error("APR: WriteAddress flags " + std::to_string(command.flags) + " not implemented");
    _storeGuestAddress(command.address, command.value);
}

std::array<std::atomic<std::uint32_t>, 256> g_counters{};

std::mutex& g_counterWrites = *new std::mutex();

std::uint32_t _counter(std::uint32_t index) {
    return g_counters[index % g_counters.size()].load(std::memory_order_acquire);
}

struct CounterField {
    std::uint32_t bits;
    std::uint32_t shift;
};

CounterField _counterField(Apr::CounterAccess access) {
    const auto value = static_cast<std::uint32_t>(access);
    if (value == 0) return {64, 0};
    if (value == 1) return {32, 0};
    if (value < 4) return {16, (value - 2) * 16};
    if (value < 8) return {8, (value - 4) * 8};
    throw std::runtime_error("APR: counter access " + std::to_string(value) + " not implemented");
}

std::uint64_t _fieldMask(std::uint32_t bits) {
    return bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1u;
}

std::uint64_t _readCounter(std::uint32_t index, Apr::CounterAccess access) {
    const auto field = _counterField(access);
    if (field.bits == 64) return _counter(index) | static_cast<std::uint64_t>(_counter(index + 1u)) << 32u;
    return (_counter(index) >> field.shift) & _fieldMask(field.bits);
}

std::uint64_t _applyCounterOperation(Apr::CounterOperation operation, std::uint64_t current, std::uint64_t value) {
    switch (operation) {
        case Apr::CounterOperation::Store: return value;
        case Apr::CounterOperation::AtomicOr: return current | value;
        case Apr::CounterOperation::AtomicAndComplement: return current & ~value;
        case Apr::CounterOperation::AtomicXor: return current ^ value;
        case Apr::CounterOperation::AtomicAdd: return current + value;
    }
    throw std::runtime_error("APR: counter operation " + std::to_string(static_cast<std::uint32_t>(operation)) + " not implemented");
}

void _writeCounter(const Apr::WriteCounterCommand& command) {
    const auto field = _counterField(command.access);
    const std::lock_guard lock(g_counterWrites);
    const std::uint64_t current = _readCounter(command.counter, command.access);
    const std::uint64_t next = _applyCounterOperation(command.operation, current, command.value) & _fieldMask(field.bits);
    auto& low = g_counters[command.counter % g_counters.size()];
    if (field.bits == 64) {
        g_counters[(command.counter + 1u) % g_counters.size()].store(static_cast<std::uint32_t>(next >> 32u), std::memory_order_release);
        low.store(static_cast<std::uint32_t>(next), std::memory_order_release);
        return;
    }
    const auto mask = static_cast<std::uint32_t>(_fieldMask(field.bits) << field.shift);
    const auto bits = static_cast<std::uint32_t>(next << field.shift);
    low.store((low.load(std::memory_order_relaxed) & ~mask) | bits, std::memory_order_release);
}

bool _waitSatisfied(std::uint32_t compare, std::uint64_t value, std::uint64_t reference) {
    constexpr std::uint64_t sign = std::uint64_t{1} << 63u;
    switch (compare) {
        case 0: return value == reference;
        case 1: return value > reference;
        case 2: return value < reference;
        case 3: return value != reference;
        case 4: return value - reference < sign;
        case 5: return (value ^ sign) > (reference ^ sign);
        case 6: return (value ^ sign) < (reference ^ sign);
        default: throw std::runtime_error("APR: wait compare function " + std::to_string(compare) + " not implemented");
    }
}

[[noreturn]] void _reject(const Apr::CommandBufferObject& buffer, std::uintptr_t origin, std::uint32_t cursor, std::string_view reason) {
    std::string text(reason);
    char part[96];
    std::snprintf(part, sizeof(part), " at offset 0x%x of the 0x%x-byte command buffer at 0x%llx", cursor, buffer.offset, static_cast<unsigned long long>(origin));
    text += part;
    const auto left = cursor < buffer.offset ? std::min<std::uint32_t>(buffer.offset - cursor, 16u) : 0u;
    if (left != 0) text += ':';
    std::uint32_t at = 0;
    for (; left - at >= sizeof(std::uint32_t); at += sizeof(std::uint32_t)) {
        std::uint32_t word;
        std::memcpy(&word, buffer.base + cursor + at, sizeof(word));
        std::snprintf(part, sizeof(part), " 0x%08x", word);
        text += part;
    }
    for (; at < left; ++at) {
        std::snprintf(part, sizeof(part), " 0x%02x", buffer.base[cursor + at]);
        text += part;
    }
    throw std::runtime_error(text);
}

template<class TCommand>
TCommand _read(const Apr::CommandBufferObject& buffer, std::uintptr_t origin, std::uint32_t cursor) {
    Apr::CommandHeader header;
    std::memcpy(&header, buffer.base + cursor, sizeof(header));
    if (header.bytes < sizeof(TCommand)) _reject(buffer, origin, cursor, "APR: truncated command payload (opcode " + std::to_string(static_cast<std::uint32_t>(header.opcode)) + ", has " + std::to_string(header.bytes) + ", needs " + std::to_string(sizeof(TCommand)) + ")");
    TCommand command;
    std::memcpy(&command, buffer.base + cursor, sizeof(command));
    return command;
}

constexpr std::uint64_t AmmRangeBytes = 480ull << 30;
constexpr std::uint64_t AmmMultimapRangeBytes = 32ull << 30;
constexpr std::uint64_t AmmReservedBytes = AmmRangeBytes + AmmMultimapRangeBytes;
constexpr int GuestMapFixed = 0x10;
constexpr int GuestMapNoOverwrite = 0x80;

static_assert(AmmPool::PageBytes == PS5_PAGE_SIZE);
static_assert(AmmReservedBytes == GuestArena::MapperWindowBytes);

using AmmPage = AmmPool::Page;

struct AmmState : AmmPool::Records {
    std::mutex gift;
    std::mutex lock;
    std::mutex pagesLock;
    std::uintptr_t base = 0;
    std::atomic<std::uintptr_t> publishedBase{0};
    std::set<std::uintptr_t> prt;
};

AmmState& _amm() {
    static auto& state = *new AmmState();
    return state;
}

std::uintptr_t _ammBase(AmmState& state) {
    if (state.base == 0) {
        std::uintptr_t windowBase = 0;
        std::size_t windowBytes = 0;
        int windowError = 0;
        GuestArena::GuestArenaMapperWindow_nid_no_patch(&windowBase, &windowBytes, &windowError);
        if (windowBase == 0 || windowBytes < AmmReservedBytes) {
            char message[160];
            std::snprintf(message, sizeof(message), "AMM: the host cannot reserve the AMM virtual address range at 0x%llx (OS error %d)", static_cast<unsigned long long>(GuestArena::MapperWindowStart), windowError);
            throw std::runtime_error(message);
        }
        void* address = reinterpret_cast<void*>(windowBase);
        const GuestArena::MapperAccess access;
        if (DoReserveVirtual(&address, AmmReservedBytes, GuestMapFixed | GuestMapNoOverwrite, 0) != 0) throw std::runtime_error("AMM: cannot reserve the virtual address range");
        state.base = reinterpret_cast<std::uintptr_t>(address);
        state.publishedBase.store(state.base, std::memory_order_release);
    }
    return state.base;
}

void _ammCheckRange(AmmState& state, std::uint64_t address, std::uint64_t size) {
    const auto base = _ammBase(state);
    if (address < base || size > AmmReservedBytes || address - base > AmmReservedBytes - size) throw std::runtime_error("AMM: range outside the AMM virtual address range");
}

void _pushPhysicalInterval(std::vector<PhysicalInterval>& out, std::uint64_t start, std::uint64_t end) {
    if (start >= end) return;
    if (!out.empty() && out.back().end == start) {
        out.back().end = end;
        return;
    }
    out.push_back({start, end});
}

void _snapshotAmmWindow(std::uintptr_t& base, std::uint64_t& end) {
    base = _amm().publishedBase.load(std::memory_order_acquire);
    end = base != 0 ? static_cast<std::uint64_t>(base) + AmmReservedBytes : 0;
}

void _classifyDestination(
    const Apr::ReadFileCommand& command,
    std::uintptr_t ammBase,
    std::uint64_t ammEnd,
    DestinationAliasInfo& info) {
    info.classified = true;
    info.mayAliasAny = false;
    info.phys.clear();
    if (command.size == 0) {
        info.begin = command.destination;
        info.end = command.destination;
        return;
    }
    const auto maxU64 = (std::numeric_limits<std::uint64_t>::max)();
    info.begin = command.destination;
    info.end = command.size <= maxU64 - command.destination ? command.destination + command.size : maxU64;
    std::uint64_t cur = info.begin;
    while (cur < info.end) {
        if (ammBase != 0 && cur >= ammBase && cur < ammEnd) {
            std::lock_guard lock(_amm().pagesLock);
            while (cur < info.end && cur < ammEnd) {
                const std::uint64_t page = (cur / PS5_PAGE_SIZE) * PS5_PAGE_SIZE;
                const auto found = _amm().pages.find(page);
                if (found == _amm().pages.end()) {
                    info.mayAliasAny = true;
                    return;
                }
                const std::uint64_t pageEnd = page <= maxU64 - PS5_PAGE_SIZE ? page + PS5_PAGE_SIZE : maxU64;
                const std::uint64_t sliceEnd = std::min(info.end, std::min(ammEnd, pageEnd));
                _pushPhysicalInterval(info.phys, found->second.physical + (cur - page), found->second.physical + (sliceEnd - page));
                cur = sliceEnd;
            }
            continue;
        }
        const std::uint64_t segLimit = (ammBase != 0 && cur < ammBase) ? std::min<std::uint64_t>(info.end, static_cast<std::uint64_t>(ammBase)) : info.end;
        while (cur < segLimit) {
            std::uintptr_t dmStart = 0;
            std::uintptr_t dmEnd = 0;
            std::uint64_t dmOffset = 0;
            if (QueryNextDirectMapping(static_cast<std::uintptr_t>(cur), static_cast<std::uintptr_t>(segLimit), &dmStart, &dmEnd, &dmOffset)) {
                if (dmStart > cur) {
                    if (QuerySharedMapping(static_cast<std::uintptr_t>(cur), dmStart)) {
                        info.mayAliasAny = true;
                        return;
                    }
                    cur = static_cast<std::uint64_t>(dmStart);
                }
                const std::uint64_t sliceEnd = std::min<std::uint64_t>(segLimit, static_cast<std::uint64_t>(dmEnd));
                const std::uint64_t physStart = dmOffset + (cur - static_cast<std::uint64_t>(dmStart));
                _pushPhysicalInterval(info.phys, physStart, physStart + (sliceEnd - cur));
                cur = sliceEnd;
            } else {
                if (QuerySharedMapping(static_cast<std::uintptr_t>(cur), static_cast<std::uintptr_t>(segLimit))) {
                    info.mayAliasAny = true;
                    return;
                }
                cur = segLimit;
            }
        }
    }
    std::sort(info.phys.begin(), info.phys.end(), [](const PhysicalInterval& lhs, const PhysicalInterval& rhs) {
        return lhs.start < rhs.start || (lhs.start == rhs.start && lhs.end < rhs.end);
    });
}

bool _destinationsMayAlias(const DestinationAliasInfo& a, const DestinationAliasInfo& b) {
    if (a.begin >= a.end || b.begin >= b.end) return false;
    if (a.begin < b.end && b.begin < a.end) return true;
    if (a.mayAliasAny || b.mayAliasAny) return true;
    std::size_t ia = 0;
    std::size_t ib = 0;
    while (ia < a.phys.size() && ib < b.phys.size()) {
        if (a.phys[ia].end <= b.phys[ib].start) {
            ++ia;
        } else if (b.phys[ib].end <= a.phys[ia].start) {
            ++ib;
        } else {
            return true;
        }
    }
    return false;
}

int _ammHostProtection(std::int32_t protection) {
    int host = protection & 0x33;
    if ((protection & 0x140) != 0) host |= 1;
    if ((protection & 0x280) != 0) host |= 3;
    if ((host & 2) != 0) host |= 1;
    return host;
}

void _returnPoolPages(AmmState& state, std::uint64_t offset, std::uint64_t bytes) {
    AmmPool::ReturnPages(state, offset, bytes);
}

bool _tryTakePoolPages(AmmState& state, std::uint64_t bytes, std::uint64_t& offset) {
    return AmmPool::TryTakeRun(state, bytes, offset);
}

void _addPage(AmmState& state, std::uint64_t address, const AmmPage& page) {
    const std::lock_guard pages(state.pagesLock);
    AmmPool::AddPage(state, address, page);
}

void _releasePage(AmmState& state, const AmmPage& page) {
    if (!page.pooled) return;
    const auto uses = state.pooledUses.find(page.physical);
    if (--uses->second == 0) {
        state.pooledUses.erase(uses);
        _returnPoolPages(state, page.physical, PS5_PAGE_SIZE);
    }
}

class AmmPageReferences {
public:
    AmmPageReferences(AmmState& state, const std::vector<AmmPage>& pages) : state(state), pages(pages) {
        for (const auto& page : pages) {
            if (page.pooled) ++state.pooledUses.find(page.physical)->second;
        }
    }

    AmmPageReferences(const AmmPageReferences&) = delete;
    AmmPageReferences& operator=(const AmmPageReferences&) = delete;

    ~AmmPageReferences() {
        for (const auto& page : pages) _releasePage(state, page);
    }

private:
    AmmState& state;
    const std::vector<AmmPage>& pages;
};

void _forgetPages(AmmState& state, std::uint64_t address, std::uint64_t size) {
    const std::lock_guard pages(state.pagesLock);
    for (auto it = state.pages.lower_bound(address); it != state.pages.end() && it->first < address + size;) {
        _releasePage(state, it->second);
        it = state.pages.erase(it);
    }
}

std::vector<AmmPage> _mappedPages(AmmState& state, std::uint64_t address, std::uint64_t size) {
    std::vector<AmmPage> pages;
    for (std::uint64_t offset = 0; offset < size; offset += PS5_PAGE_SIZE) {
        const auto found = state.pages.find(address + offset);
        if (found == state.pages.end()) throw std::runtime_error("AMM: range is not fully mapped");
        pages.push_back(found->second);
    }
    return pages;
}

void _reserve(std::uint64_t address, std::uint64_t size) {
    void* target = reinterpret_cast<void*>(address);
    const GuestArena::MapperAccess access;
    if (DoReserveVirtual(&target, size, GuestMapFixed, 0) != 0) throw std::runtime_error("AMM: cannot return the range to the reservation");
}

void _mapRun(std::uint64_t address, std::uint64_t physical, std::uint64_t size, std::int32_t protection) {
    void* target = reinterpret_cast<void*>(address);
    const GuestArena::MapperAccess access;
    if (DoMapDirect(&target, size, _ammHostProtection(protection), GuestMapFixed, static_cast<std::int64_t>(physical), 0, KeepMemoryType, false) != 0) throw std::runtime_error("AMM: map failed");
}

void _mapPages(AmmState& state, std::uint64_t address, const std::vector<AmmPage>& pages) {
    for (std::size_t first = 0; first < pages.size();) {
        std::size_t last = first + 1;
        while (last < pages.size() && pages[last].physical == pages[last - 1].physical + PS5_PAGE_SIZE && pages[last].protection == pages[first].protection) ++last;
        _mapRun(address + first * PS5_PAGE_SIZE, pages[first].physical, (last - first) * PS5_PAGE_SIZE, pages[first].protection);
        for (std::size_t index = first; index < last; ++index) _addPage(state, address + index * PS5_PAGE_SIZE, pages[index]);
        first = last;
    }
}

void _clearPrt(AmmState& state, std::uint64_t address, std::uint64_t size) {
    state.prt.erase(state.prt.lower_bound(address), state.prt.lower_bound(address + size));
}

void _requirePrt(AmmState& state, std::uint64_t address, std::uint64_t size) {
    for (std::uint64_t offset = 0; offset < size; offset += PS5_PAGE_SIZE) {
        if (!state.prt.contains(address + offset)) throw std::runtime_error("AMM: range is not a PRT range");
    }
}

void _zeroPrt(std::uint64_t address, std::uint64_t size) {
    constexpr int GpuRead = 0x10;
    void* target = reinterpret_cast<void*>(address);
    const GuestArena::MapperAccess access;
    if (DoMapZero(&target, size, GpuRead, GuestMapFixed) != 0) throw std::runtime_error("AMM: cannot map the unbacked PRT pages");
}

void _ammUnmap(const Apr::AmmUnmapCommand& command) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _forgetPages(state, command.address, command.size);
    _clearPrt(state, command.address, command.size);
    _reserve(command.address, command.size);
}

void _ammMapAsPrt(const Apr::AmmUnmapCommand& command) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _forgetPages(state, command.address, command.size);
    _zeroPrt(command.address, command.size);
    for (std::uint64_t offset = 0; offset < command.size; offset += PS5_PAGE_SIZE) state.prt.insert(command.address + offset);
}

void _ammUnmapToPrt(const Apr::AmmUnmapCommand& command) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _requirePrt(state, command.address, command.size);
    _forgetPages(state, command.address, command.size);
    _zeroPrt(command.address, command.size);
}

void _ammAllocatePrt(const Apr::AmmProtectCommand& command) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _requirePrt(state, command.address, command.size);
    for (std::uint64_t offset = 0; offset < command.size;) {
        const auto address = command.address + offset;
        const bool backed = state.pages.contains(address);
        std::uint64_t end = offset + PS5_PAGE_SIZE;
        while (end < command.size && state.pages.contains(command.address + end) == backed) end += PS5_PAGE_SIZE;
        const auto bytes = end - offset;
        if (backed) {
            {
                const std::lock_guard pages(state.pagesLock);
                for (std::uint64_t page = 0; page < bytes; page += PS5_PAGE_SIZE) {
                    auto& entry = state.pages[address + page];
                    entry.type = command.type;
                    entry.protection = command.protection;
                }
            }
            const GuestArena::MapperAccess access;
            if (DoMprotect(reinterpret_cast<void*>(address), bytes, _ammHostProtection(command.protection)) != 0) throw std::runtime_error("AMM: protection change failed");
        } else {
            try {
                AmmPool::MapScattered(state, address, bytes, command.type, command.protection, [&](std::uint64_t at, std::uint64_t physical, std::uint64_t size) { _mapRun(at, physical, size, command.protection); }, [&](auto&& change) {
                    const std::lock_guard pages(state.pagesLock);
                    change();
                });
            } catch (...) {
                _zeroPrt(address, bytes);
                throw;
            }
        }
        offset = end;
    }
}

void _ammMap(const Apr::AmmMapCommand& command, bool direct) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _reserve(command.address, command.size);
    _forgetPages(state, command.address, command.size);
    _clearPrt(state, command.address, command.size);
    std::uint64_t physical = direct ? command.directOffset : 0;
    if (!direct && !_tryTakePoolPages(state, command.size, physical)) {
        try {
            AmmPool::MapScattered(state, command.address, command.size, command.type, command.protection, [&](std::uint64_t address, std::uint64_t physicalRun, std::uint64_t size) { _mapRun(address, physicalRun, size, command.protection); }, [&](auto&& change) {
                const std::lock_guard pages(state.pagesLock);
                change();
            });
        } catch (...) {
            _reserve(command.address, command.size);
            throw;
        }
        return;
    }
    try {
        _mapRun(command.address, physical, command.size, command.protection);
    } catch (...) {
        _reserve(command.address, command.size);
        if (!direct) _returnPoolPages(state, physical, command.size);
        throw;
    }
    for (std::uint64_t offset = 0; offset < command.size; offset += PS5_PAGE_SIZE) _addPage(state, command.address + offset, {physical + offset, command.type, command.protection, !direct});
}

void _ammRemap(const Apr::AmmRemapCommand& command, bool alias, bool intoPrt) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    _ammCheckRange(state, command.source, command.size);
    if ((alias || intoPrt) && command.address < command.source + command.size && command.source < command.address + command.size) throw std::runtime_error("AMM: remap onto its own source range");
    if (intoPrt) _requirePrt(state, command.address, command.size);
    auto pages = _mappedPages(state, command.source, command.size);
    for (auto& page : pages) page.protection = command.protection;
    const AmmPageReferences references(state, pages);
    if (!alias) {
        _reserve(command.source, command.size);
        _forgetPages(state, command.source, command.size);
        _clearPrt(state, command.source, command.size);
    }
    _reserve(command.address, command.size);
    _forgetPages(state, command.address, command.size);
    if (!intoPrt) _clearPrt(state, command.address, command.size);
    _mapPages(state, command.address, pages);
}

void _ammProtect(const Apr::AmmProtectCommand& command, bool type) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    _ammCheckRange(state, command.address, command.size);
    auto pages = _mappedPages(state, command.address, command.size);
    for (std::size_t index = 0; index < pages.size(); ++index) {
        auto& page = pages[index];
        page.protection = (page.protection & ~command.mask) | (command.protection & command.mask);
        if (type) page.type = command.type;
        const std::lock_guard view(state.pagesLock);
        state.pages[command.address + index * PS5_PAGE_SIZE] = page;
    }
    for (std::size_t first = 0; first < pages.size();) {
        const int host = _ammHostProtection(pages[first].protection);
        std::size_t last = first + 1;
        while (last < pages.size() && _ammHostProtection(pages[last].protection) == host) ++last;
        const GuestArena::MapperAccess access;
        if (DoMprotect(reinterpret_cast<void*>(command.address + first * PS5_PAGE_SIZE), (last - first) * PS5_PAGE_SIZE, host) != 0) throw std::runtime_error("AMM: protection change failed");
        first = last;
    }
}

struct ReadCursor {
    bool valid = false;
    std::uint32_t fileId = 0;
    std::uint64_t nextDestination = 0;
    std::uint64_t nextOffset = 0;
};

void _queueRead(Apr::Opcode opcode, Apr::ReadFileCommand command, ReadCursor& read, std::vector<Apr::ReadFileCommand>& pendingReads, int& status) {
    if (opcode != Apr::Opcode::ReadFile) {
        if (!read.valid) {
            if (!pendingReads.empty()) {
                _executeReads(pendingReads, status);
                pendingReads.clear();
            }
            throw std::runtime_error("APR: gather or scatter read without a preceding read");
        }
        command.fileId = read.fileId;
        if (opcode == Apr::Opcode::ReadFileGather) command.destination = read.nextDestination;
        if (opcode == Apr::Opcode::ReadFileScatter) command.offset = read.nextOffset;
    }
    pendingReads.push_back(command);
    read = {true, command.fileId, command.destination + command.size, command.offset + command.size};
}

void _flushReads(std::vector<Apr::ReadFileCommand>& pendingReads, int& status) {
    if (pendingReads.empty()) return;
    _executeReads(pendingReads, status);
    pendingReads.clear();
}

struct Deferred {
    std::uint32_t cursor = 0;
    ReadCursor read;
    int status = 0;
};

std::optional<Deferred> _execute(const Apr::CommandBufferObject& buffer, std::uintptr_t origin, int& status, std::uint32_t start = 0, ReadCursor read = {}, bool defer = false) {
    std::uint32_t cursor = start;
    std::vector<Apr::ReadFileCommand> pendingReads;
    const auto reject = [&](std::string_view reason) {
        _flushReads(pendingReads, status);
        _reject(buffer, origin, cursor, reason);
    };
    while (cursor < buffer.offset) {
        if (buffer.offset - cursor < Apr::NopHeaderBytes) reject("APR: truncated command buffer");
        std::uint32_t first;
        std::memcpy(&first, buffer.base + cursor, sizeof(first));
        if (Apr::IsNopHeader(first)) {
            const std::uint32_t bytes = Apr::NopDwords(first) * Apr::NopHeaderBytes;
            if (bytes > buffer.offset - cursor) reject("APR: malformed command");
            cursor += bytes;
            continue;
        }
        if ((first & 0xffu) == 0x28u) {
            const auto format = first & 0xc0000fffu;
            if (format != 0x428u && format != 0x528u) reject("APR: unsupported native read header");
            const std::uint32_t bytes = format == 0x528u ? 24u : 20u;
            if (bytes > buffer.offset - cursor) reject("APR: truncated native read command");
            std::array<std::uint32_t, 6> words{};
            std::memcpy(words.data(), buffer.base + cursor, bytes);
            if ((words[2] & 0x80000000u) != 0u || (words[4] & 0x30000u) != 0u || words[5] > 0xffu)
                reject("APR: unsupported native read flags");
            const auto destination = (static_cast<std::uint64_t>(words[4] & 0xffffu) << 32u) | words[3];
            const auto size = static_cast<std::uint64_t>(words[1]) + 1u;
            constexpr std::uint64_t userLimit = 0xf00000000000ull;
            if (destination > userLimit || size > userLimit - destination) reject("APR: malformed native read range");
            const auto offset = (static_cast<std::uint64_t>(words[5]) << 32u) | (words[4] & 0xfffc0000u) | (first >> 12u);
            _queueRead(Apr::Opcode::ReadFile, Apr::ReadFileCommand{{}, words[2], 0, destination, size, offset}, read, pendingReads, status);
            cursor += bytes;
            continue;
        }
        if ((first & 0xfffu) == 0x205u) {
            constexpr std::uint32_t writeBytes = 12u;
            if (writeBytes > buffer.offset - cursor) reject("APR: truncated compact write-address command");
            _flushReads(pendingReads, status);
            std::array<std::uint32_t, 3> words{};
            std::memcpy(words.data(), buffer.base + cursor, writeBytes);
            const auto address = (static_cast<std::uint64_t>((words[0] >> 16) & 0xffu) << 32u) | words[1];
            const auto value = static_cast<std::uint64_t>((words[0] >> 12u) & 0xfu);
            _writeAddress(Apr::WriteAddressCommand{{}, address, value, 0, 0});
            cursor += writeBytes;
            continue;
        }
        if (cursor + sizeof(Apr::CommandHeader) > buffer.offset) reject("APR: truncated command buffer");
        Apr::CommandHeader header;
        std::memcpy(&header, buffer.base + cursor, sizeof(header));
        if ((first & 0xffu) == static_cast<std::uint32_t>(Apr::Opcode::CompactReadFileGather)) {
            const bool inlineOffset = (first & Apr::CompactInlineOffset) != 0u;
            const std::uint32_t bytes = inlineOffset ? 8u : 12u;
            if (bytes > buffer.offset - cursor) reject("APR: truncated compact gather command");
            Apr::CompactReadFileGatherCommand command{};
            std::memcpy(&command, buffer.base + cursor, bytes);
            const auto offset = inlineOffset
                ? static_cast<std::uint64_t>((first & ~Apr::CompactInlineOffset) >> 8u)
                : static_cast<std::uint64_t>(command.opcodeAndOffsetHigh >> 8u) << 32u | command.offsetLow;
            if (offset >= 0x10000000000ull) reject("APR: malformed compact gather offset");
            _queueRead(Apr::Opcode::ReadFileGather, Apr::ReadFileCommand{{}, 0, 0, 0, static_cast<std::uint64_t>(command.sizeMinusOne) + 1u, offset}, read, pendingReads, status);
            cursor += bytes;
            continue;
        }
        const auto compact = static_cast<Apr::Opcode>(first & 0xffu);
        if (compact == Apr::Opcode::CompactReadFileScatter || compact == Apr::Opcode::CompactReadFileGatherScatter) {
            const bool gather = compact == Apr::Opcode::CompactReadFileGatherScatter;
            const std::uint32_t bytes = !gather ? Apr::ReadFileScatterBytes : (first & Apr::CompactWideOffset) != 0u ? 20u : 16u;
            if (bytes > buffer.offset - cursor) reject("APR: truncated compact scatter command");
            Apr::CompactReadFileScatterCommand command{};
            std::memcpy(&command, buffer.base + cursor, bytes);
            const auto destination = static_cast<std::uint64_t>(first >> 8u & 0xffffu) << 32u | command.destinationLow;
            const auto offset = static_cast<std::uint64_t>(command.offsetHigh) << 32u | command.offsetLow;
            if (offset >= 0x10000000000ull) reject("APR: malformed compact scatter offset");
            _queueRead(gather ? Apr::Opcode::ReadFileGatherScatter : Apr::Opcode::ReadFileScatter,
                Apr::ReadFileCommand{{}, 0, 0, destination, static_cast<std::uint64_t>(command.sizeMinusOne) + 1u, offset}, read, pendingReads, status);
            cursor += bytes;
            continue;
        }
        if (header.bytes < sizeof(header) || header.bytes > buffer.offset - cursor) reject("APR: malformed command");
        switch (header.opcode) {
        case Apr::Opcode::PushMarker:
        case Apr::Opcode::PopMarker:
        case Apr::Opcode::SetMarker:
            break;
        case Apr::Opcode::ReadFile:
        case Apr::Opcode::ReadFileGather:
        case Apr::Opcode::ReadFileScatter:
        case Apr::Opcode::ReadFileGatherScatter:
            if (header.bytes < sizeof(Apr::ReadFileCommand)) _flushReads(pendingReads, status);
            _queueRead(header.opcode, _read<Apr::ReadFileCommand>(buffer, origin, cursor), read, pendingReads, status);
            break;
        case Apr::Opcode::ResetGatherScatterState:
            read = {};
            break;
        case Apr::Opcode::AmmMap:
        case Apr::Opcode::AmmMapDirect:
            _flushReads(pendingReads, status);
            _ammMap(_read<Apr::AmmMapCommand>(buffer, origin, cursor), header.opcode == Apr::Opcode::AmmMapDirect);
            break;
        case Apr::Opcode::AmmUnmap:
            _flushReads(pendingReads, status);
            _ammUnmap(_read<Apr::AmmUnmapCommand>(buffer, origin, cursor));
            break;
        case Apr::Opcode::AmmRemap:
        case Apr::Opcode::AmmMultiMap:
            _flushReads(pendingReads, status);
            _ammRemap(_read<Apr::AmmRemapCommand>(buffer, origin, cursor), header.opcode == Apr::Opcode::AmmMultiMap, false);
            break;
        case Apr::Opcode::AmmRemapIntoPrt:
            _flushReads(pendingReads, status);
            _ammRemap(_read<Apr::AmmRemapCommand>(buffer, origin, cursor), false, true);
            break;
        case Apr::Opcode::AmmMapAsPrt:
            _flushReads(pendingReads, status);
            _ammMapAsPrt(_read<Apr::AmmUnmapCommand>(buffer, origin, cursor));
            break;
        case Apr::Opcode::AmmUnmapToPrt:
            _flushReads(pendingReads, status);
            _ammUnmapToPrt(_read<Apr::AmmUnmapCommand>(buffer, origin, cursor));
            break;
        case Apr::Opcode::AmmAllocatePaForPrt:
            _flushReads(pendingReads, status);
            _ammAllocatePrt(_read<Apr::AmmProtectCommand>(buffer, origin, cursor));
            break;
        case Apr::Opcode::AmmModifyProtect:
        case Apr::Opcode::AmmModifyMtypeProtect:
            _flushReads(pendingReads, status);
            _ammProtect(_read<Apr::AmmProtectCommand>(buffer, origin, cursor), header.opcode == Apr::Opcode::AmmModifyMtypeProtect);
            break;
        case Apr::Opcode::MapEnd:
            _flushReads(pendingReads, status);
            break;
        case Apr::Opcode::WriteAddress: {
            _flushReads(pendingReads, status);
            const auto command = _read<Apr::WriteAddressCommand>(buffer, origin, cursor);
            _writeAddress(command);
            break;
        }
        case Apr::Opcode::WriteCounter: {
            _flushReads(pendingReads, status);
            _writeCounter(_read<Apr::WriteCounterCommand>(buffer, origin, cursor));
            break;
        }
        case Apr::Opcode::WaitOnAddress:
        case Apr::Opcode::WaitOnCounter: {
            _flushReads(pendingReads, status);
            const auto command = _read<Apr::WaitCommand>(buffer, origin, cursor);
            const bool counter = header.opcode == Apr::Opcode::WaitOnCounter;
            const std::uint32_t unused = counter ? 64u - _counterField(command.access).bits : 0u;
            if (!counter) static_cast<void>(_loadGuestAddress(command.address));
            const auto current = [&]() -> std::uint64_t {
                if (counter) return _readCounter(command.counter, command.access);
                return std::atomic_ref<std::uint64_t>(*reinterpret_cast<std::uint64_t*>(command.address)).load(std::memory_order_acquire);
            };
            const std::uint64_t reference = (command.reference & command.mask) << unused;
            while (!_waitSatisfied(command.compare, (current() & command.mask) << unused, reference)) {
                if (defer) return Deferred{cursor, read, status};
                PreciseSleepUs(50);
            }
            break;
        }
        case Apr::Opcode::WriteKernelEventQueue: {
            _flushReads(pendingReads, status);
            const auto command = _read<Apr::WriteKernelEventQueueCommand>(buffer, origin, cursor);
            EqueueTriggerEvent_nid_postfix(static_cast<KernelEqueue>(command.equeue), static_cast<uintptr_t>(command.ident), EVFILT_AMPR, reinterpret_cast<void*>(command.data));

            break;
        }
        case Apr::Opcode::WriteAddressFromTimeCounter: {
            _flushReads(pendingReads, status);
            const auto command = _read<Apr::WriteAddressFromCounterCommand>(buffer, origin, cursor);
            _storeGuestAddress(command.address, sceKernelGetProcessTimeCounter());
            break;
        }
        case Apr::Opcode::WriteAddressFromCounter:
        case Apr::Opcode::WriteAddressFromCounterPair: {
            _flushReads(pendingReads, status);
            const auto command = _read<Apr::WriteAddressFromCounterCommand>(buffer, origin, cursor);
            std::uint64_t value = _counter(command.counter0);
            if (header.opcode == Apr::Opcode::WriteAddressFromCounterPair) value |= static_cast<std::uint64_t>(_counter(command.counter1)) << 32u;
            _storeGuestAddress(command.address, value);
            break;
        }
        default:
            reject("APR: unknown opcode " + std::to_string(static_cast<std::uint32_t>(header.opcode)));
        }
        cursor += header.bytes;
    }
    _flushReads(pendingReads, status);
    return std::nullopt;
}

}

extern "C" {

int AmmGiveDirectMemory_nid_no_patch(std::int64_t searchStart, std::int64_t searchEnd, std::size_t size, std::size_t alignment, int usage, std::int64_t* offset) {
    if (usage != 0 && usage != 1) return SCE_KERNEL_ERROR_EINVAL;
    if (!DirectMemoryAllocationValid(searchStart, searchEnd, size, alignment, offset)) return SCE_KERNEL_ERROR_EINVAL;
    auto& state = _amm();
    const std::lock_guard gift(state.gift);
    if (usage == 1) {
        const std::lock_guard lock(state.lock);
        _ammBase(state);
    }
    std::int64_t physical = 0;
    const int result = sceKernelAllocateDirectMemory(searchStart, searchEnd, size, alignment, 0, &physical);
    if (result != 0) return result;
    if (!GuestCopyOut_nid_no_patch(offset, &physical, sizeof(physical))) {
        DirectMemoryFree(physical, size);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    if (usage == 0) return 0;
    const std::lock_guard lock(state.lock);
    _returnPoolPages(state, static_cast<std::uint64_t>(physical), size);
    return 0;
}

void AmmVirtualAddressRanges_nid_no_patch(std::uint64_t* start, std::uint64_t* end, std::uint64_t* multimapStart, std::uint64_t* multimapEnd) {
    auto& state = _amm();
    const std::lock_guard lock(state.lock);
    const auto base = _ammBase(state);
    if (start) *start = base;
    if (end) *end = base + AmmRangeBytes;
    if (multimapStart) *multimapStart = base + AmmRangeBytes;
    if (multimapEnd) *multimapEnd = base + AmmReservedBytes;
}

bool AmmClaimRelease_nid_no_patch(std::int64_t start, std::size_t bytes, bool requireAllocated) {
    auto& state = _amm();
    const auto first = static_cast<std::uint64_t>(start);
    const auto end = first + bytes;
    for (;;) {
        {
            const std::lock_guard gift(state.gift);
            {
                const std::lock_guard lock(state.lock);
                const auto run = state.pool.upper_bound(first);
                const bool free = (run != state.pool.begin() && std::prev(run)->first + std::prev(run)->second > first) || (run != state.pool.end() && run->first < end);
                const auto used = state.pooledUses.lower_bound(first);
                if (free || (used != state.pooledUses.end() && used->first < end)) {
                    char message[128];
                    std::snprintf(message, sizeof(message), "releasing direct memory 0x%llx+0x%llx given to the AMM pool", static_cast<unsigned long long>(first), static_cast<unsigned long long>(bytes));
                    NotImplemented_nid_no_patch(message);
                }
            }
            const auto claim = DirectMemoryTryClaimRelease(start, bytes, requireAllocated);
            if (claim != DirectMemoryReleaseClaim::Busy) return claim == DirectMemoryReleaseClaim::Claimed;
        }
        if (DirectMemoryAwaitReleaseClaim(start, bytes, requireAllocated) == DirectMemoryReleaseClaim::Refused) return false;
    }
}

struct AprQueue {
    std::mutex submit;
    std::mutex mutex;
    std::condition_variable ready;
    struct Work {
        std::vector<std::uint8_t> commands;
        Deferred resume;
        std::uint32_t id = 0;
        std::uintptr_t origin = 0;
    };
    std::deque<Work> pending;
    bool running = false;
};

struct AprCompletion {
    std::mutex mutex;
    TimedWait::Condition done;
    std::set<std::uint32_t> outstanding;
    std::map<std::uint32_t, int> failures;
    std::uint32_t issued = 0;
};

class CompletionLock {
public:
    explicit CompletionLock(AprCompletion& completion) : mutex(completion.mutex) { lock(); }
    ~CompletionLock() {
        if (locked) unlock();
    }
    CompletionLock(const CompletionLock&) = delete;
    CompletionLock& operator=(const CompletionLock&) = delete;

    void lock() {
#ifndef _WIN32
        deferral.emplace();
#endif
        mutex.lock();
        locked = true;
    }

    void unlock() {
        locked = false;
        mutex.unlock();
#ifndef _WIN32
        deferral.reset();
        TimedWait::DeliverDeferred();
#endif
    }

private:
    std::mutex& mutex;
    bool locked = false;
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral;
#endif
};

constexpr std::size_t MaxRecordedFailures = 4096;

AprCompletion& _completion(bool amm) {
    static AprCompletion* const completions[2] = {new AprCompletion(), new AprCompletion()};
    return *completions[amm ? 1 : 0];
}

void _complete(bool amm, std::uint32_t id, int status) {
    auto& completion = _completion(amm);
    {
        std::lock_guard lock(completion.mutex);
        completion.outstanding.erase(id);
        if (status != 0) {
            completion.failures[id] = status;
            while (completion.failures.size() > MaxRecordedFailures) completion.failures.erase(completion.failures.begin());
        }
    }
    completion.done.NotifyAll();
}

AprQueue* _startQueue(bool amm) {
    auto* created = new AprQueue();
    Libc::StartHostThread([created, amm] {
        for (;;) {
            AprQueue::Work work;
            {
                std::unique_lock lock(created->mutex);
                created->ready.wait(lock, [&] { return !created->pending.empty(); });
                work = std::move(created->pending.front());
                created->pending.pop_front();
                created->running = true;
            }
            int status = work.resume.status;
            try {
                const auto bytes = static_cast<std::uint32_t>(work.commands.size());
                _execute(Apr::CommandBufferObject{Apr::BufferType::Generic, 0, bytes, 0, bytes, work.commands.data()}, work.origin, status, work.resume.cursor, work.resume.read);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "APR: %s\n", error.what());
                std::fflush(stderr);
                std::abort();
            }
            {
                std::lock_guard lock(created->mutex);
                created->running = false;
            }
            _complete(amm, work.id, status);
        }
    }).detach();
    return created;
}

AprQueue& _queue(bool amm, std::uint32_t priority) {
    if (amm) {
        static AprQueue* const ammQueue = _startQueue(true);
        return *ammQueue;
    }
    static std::mutex& queuesLock = *new std::mutex();
    static std::map<std::uint32_t, AprQueue*>& queues = *new std::map<std::uint32_t, AprQueue*>();
    std::lock_guard lock(queuesLock);
    auto& queue = queues[priority];
    if (queue == nullptr) queue = _startQueue(false);
    return *queue;
}

std::optional<std::uint32_t> _submit(const std::uint8_t* base, std::uint32_t bytes, std::uintptr_t origin, bool amm, std::uint32_t priority = 0, std::uint32_t* guestId = nullptr, std::uint32_t* guestResult = nullptr) {
    const SubmissionDelivery delivery;
    auto& queue = _queue(amm, priority);
    auto& completion = _completion(amm);
    std::lock_guard submitLock(queue.submit);
    std::uint32_t id;
    {
        std::lock_guard lock(completion.mutex);
        id = ++completion.issued;
        completion.outstanding.insert(id);
    }
    const std::uint32_t succeeded = 0;
    if ((guestId && !GuestCopyOut_nid_no_patch(guestId, &id, sizeof(id))) || (guestResult && !GuestCopyOut_nid_no_patch(guestResult, &succeeded, sizeof(succeeded)))) {
        _complete(amm, id, 0);
        return std::nullopt;
    }
    bool queued;
    {
        std::lock_guard lock(queue.mutex);
        queued = queue.running || !queue.pending.empty();
    }
    const auto enqueue = [&](Deferred resume) {
        {
            std::lock_guard lock(queue.mutex);
            queue.pending.push_back({std::vector<std::uint8_t>(base, base + bytes), resume, id, origin});
        }
        queue.ready.notify_one();
    };
    if (queued) {
        enqueue({});
        return id;
    }
    int status = 0;
    if (const auto deferred = _execute(Apr::CommandBufferObject{Apr::BufferType::Generic, 0, bytes, 0, bytes, const_cast<std::uint8_t*>(base)}, origin, status, 0, {}, true)) {
        enqueue(*deferred);
        return id;
    }
    _complete(amm, id, status);
    return id;
}

int _submissionStatus(std::uint32_t id, bool amm, bool wait) {
    auto& completion = _completion(amm);
    CompletionLock lock(completion);
    if (wait) completion.done.Wait(lock, [&] { return id > completion.issued || !completion.outstanding.contains(id); });
    const auto failure = completion.failures.find(id);
    return failure == completion.failures.end() ? 0 : failure->second;
}

void _waitSubmitted(std::uint32_t id, bool amm) {
    _submissionStatus(id, amm, true);
}

std::uint32_t AmmSubmit_nid_no_patch(void* base, std::uint32_t bytes, std::uint32_t* guestId) {
    return _submit(static_cast<const std::uint8_t*>(base), bytes, reinterpret_cast<std::uintptr_t>(base), true, 0, guestId).value_or(0u);
}

bool AmmSubmitted_nid_no_patch(std::uint32_t id) {
    if (id == 0) return false;
    {
        auto& completion = _completion(true);
        CompletionLock lock(completion);
        if (id > completion.issued) return false;
    }
    _waitSubmitted(id, true);
    return true;
}

int APS5_VABI sceKernelAprResolveFilepathsToIds(const char** paths, uint32_t count, uint32_t* ids, uint32_t* error_index) {
    if (!paths || !ids) return _fail(GUEST_EINVAL);
    return _resolveAll(nullptr, paths, count, ids, nullptr, error_index);
}

int APS5_VABI sceKernelAprResolveFilepathsToIdsAndFileSizes(const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, uint32_t* error_index) {
    if (!paths || !ids || !sizes) return _fail(GUEST_EINVAL);
    return _resolveAll(nullptr, paths, count, ids, sizes, error_index);
}

int APS5_VABI sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, uint32_t* error_index) {
    if (!prefix || !paths || !ids) return _fail(GUEST_EINVAL);
    return _resolveAll(prefix, paths, count, ids, sizes, error_index);
}

int APS5_VABI sceKernelAprResolveFilepathsWithPrefixToIds(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, uint32_t* error_index) {
    return sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizes(prefix, paths, count, ids, nullptr, error_index);
}

int APS5_VABI sceKernelAprGetFileSize(uint32_t id, uint64_t* size) {
    if (!_known(id)) return _fail(GUEST_ENOTSUP);
    if (!size) return _fail(GUEST_EINVAL);
    const std::uint64_t bytes = _file(id)->size;
    if (!GuestCopyOut_nid_no_patch(size, &bytes, sizeof(bytes))) return _fail(GUEST_EFAULT);
    return 0;
}

int APS5_VABI sceKernelAprGetFileStat(uint32_t id, FileStat* stat) {
    if (!_known(id)) return _fail(GUEST_ENOTSUP);
    if (!stat) return _fail(GUEST_EINVAL);
    FileStat result{};
    const auto file = _file(id);
    if (!file->archived || !File::FillArchivedStat(file->path, &result)) File::FillFileStat(file->path, &result);
    if (!GuestCopyOut_nid_no_patch(stat, &result, sizeof(result))) return _fail(GUEST_EFAULT);
    return 0;
}

std::optional<std::vector<std::uint8_t>> _guestCommands(const Apr::CommandBufferObject& object) {
    if (object.offset > object.size) return std::nullopt;
    std::vector<std::uint8_t> commands;
    try {
        commands.resize(object.offset);
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    }
    if (object.offset != 0 && !GuestCopyIn_nid_no_patch(commands.data(), object.base, object.offset)) return std::nullopt;
    return commands;
}

int _submitGuest(const Apr::CommandBufferObject* buffer, uint32_t priority, uint32_t* id, uint32_t* result) {
    if (!buffer) return _fail(GUEST_EINVAL);
    Apr::CommandBufferObject object{};
    if (!GuestCopyIn_nid_no_patch(&object, buffer, sizeof(object))) return _fail(GUEST_EFAULT);
    const auto commands = _guestCommands(object);
    if (!commands) return _fail(GUEST_EFAULT);
    if (!_submit(commands->data(), static_cast<std::uint32_t>(commands->size()), reinterpret_cast<std::uintptr_t>(object.base), false, priority, id, result)) return _fail(GUEST_EFAULT);
    return 0;
}

int APS5_VABI sceKernelAprSubmitCommandBuffer(const Apr::CommandBufferObject* buffer, uint32_t priority) {
    return _submitGuest(buffer, priority, nullptr, nullptr);
}

int APS5_VABI sceKernelAprSubmitCommandBufferAndGetId(const Apr::CommandBufferObject* buffer, uint32_t priority, uint32_t* id) {
    if (!id) return _fail(GUEST_EINVAL);
    return _submitGuest(buffer, priority, id, nullptr);
}

int APS5_VABI sceKernelAprSubmitCommandBufferAndGetResult(const Apr::CommandBufferObject* buffer, uint32_t priority, uint32_t* result, uint32_t* id) {
    if (!result) return _fail(GUEST_EINVAL);
    if (!id) return _fail(GUEST_EINVAL);
    return _submitGuest(buffer, priority, id, result);
}

int APS5_VABI sceKernelAprWaitCommandBuffer(uint32_t id) {
    return _submissionStatus(id, false, true);
}

int APS5_VABI sceKernelAprResolveFilepathsToIdsForEach(const char** paths, uint32_t count, uint32_t* ids, int* results) {
    return _resolveForEach(nullptr, paths, count, ids, nullptr, results);
}

int APS5_VABI sceKernelAprResolveFilepathsToIdsAndFileSizesForEach(const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, int* results) {
    if (!sizes) return _fail(GUEST_EINVAL);
    return _resolveForEach(nullptr, paths, count, ids, sizes, results);
}

int APS5_VABI sceKernelAprResolveFilepathsWithPrefixToIdsForEach(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, int* results) {
    if (!prefix) return _fail(GUEST_EINVAL);
    return _resolveForEach(prefix, paths, count, ids, nullptr, results);
}

int APS5_VABI sceKernelAprResolveFilepathsWithPrefixToIdsAndFileSizesForEach(const char* prefix, const char** paths, uint32_t count, uint32_t* ids, uint64_t* sizes, int* results) {
    if (!prefix || !sizes) return _fail(GUEST_EINVAL);
    return _resolveForEach(prefix, paths, count, ids, sizes, results);
}

bool _validWriteRange(std::uint64_t address, std::uint64_t size) {
    constexpr std::uint64_t pageMask = 0x3FFFu;
    return address != 0u && size != 0u && ((address | size) & pageMask) == 0u && address + size > address;
}

bool _validWriteProtection(std::uint64_t protection) {
    return (protection & ~0x3F3ULL) == 0u;
}

int APS5_VABI sceKernelWriteModifyMtypeProtectCommand(void* dst, std::uint64_t address, std::uint64_t size, std::uint64_t type, std::uint64_t protection, std::uint64_t mask, std::uint64_t* outSize) {
    if (!_validWriteRange(address, size) || !_validWriteProtection(protection) || !_validWriteProtection(mask)) return SCE_KERNEL_ERROR_EINVAL;
    const Apr::AmmProtectCommand command{{Apr::Opcode::AmmModifyMtypeProtect, sizeof(command)}, address, size, static_cast<std::int32_t>(type), static_cast<std::int32_t>(protection), static_cast<std::int32_t>(mask), 0};
    if (dst && !GuestCopyOut_nid_no_patch(dst, &command, sizeof(command))) return SCE_KERNEL_ERROR_EFAULT;
    const std::uint64_t commandSize = sizeof(command);
    if (outSize && !GuestCopyOut_nid_no_patch(outSize, &commandSize, sizeof(commandSize))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI sceKernelWriteRemapIntoPrtCommand(std::uint32_t* dst, std::uint64_t address, std::uint64_t source, std::uint64_t size, int protection, int opcode, std::uint64_t* outSize) {
    if (!_validWriteRange(address, size) || !_validWriteRange(source, size) || !_validWriteProtection(static_cast<std::uint32_t>(protection))) return SCE_KERNEL_ERROR_EINVAL;
    const Apr::AmmRemapCommand command{{Apr::Opcode::AmmRemapIntoPrt, sizeof(command)}, address, source, size, protection, opcode ? opcode : 1011};
    if (dst && !GuestCopyOut_nid_no_patch(dst, &command, sizeof(command))) return SCE_KERNEL_ERROR_EFAULT;
    const std::uint64_t commandSize = sizeof(command);
    if (outSize && !GuestCopyOut_nid_no_patch(outSize, &commandSize, sizeof(commandSize))) return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

}

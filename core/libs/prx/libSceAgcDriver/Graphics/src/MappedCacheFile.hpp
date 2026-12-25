#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_SRC_MAPPEDCACHEFILE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_SRC_MAPPEDCACHEFILE_HPP

#ifdef _WIN32
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace AgcDriver::Graphics {

class MappedCacheFile {
public:
    static constexpr std::size_t TrimmedFromBytes = std::size_t{64} << 20u;

    struct OrphanSweep {
        std::size_t removed = 0;
        bool complete = false;
    };

    static OrphanSweep RemoveOrphans(const std::filesystem::path& destination) {
        const SaveGuard guard(destination);
        if (!guard.Acquired()) return {};
        const auto prefix = destination.filename().native() + std::wstring(TemporaryInfix);
        const auto directory = destination.parent_path();
        WIN32_FIND_DATAW entry{};
        const HANDLE found = FindFirstFileW((directory / (prefix + L"*")).c_str(), &entry);
        if (found == INVALID_HANDLE_VALUE) return {0, GetLastError() == ERROR_FILE_NOT_FOUND};
        struct Close {
            HANDLE search;
            ~Close() { FindClose(search); }
        } close{found};
        OrphanSweep result{0, true};
        do {
            if ((entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 || !isMappedTemporary(entry.cFileName, prefix)) continue;
            if (DeleteFileW((directory / entry.cFileName).c_str())) ++result.removed;
            else if (GetLastError() != ERROR_FILE_NOT_FOUND) result.complete = false;
        } while (FindNextFileW(found, &entry));
        result.complete = result.complete && GetLastError() == ERROR_NO_MORE_FILES;
        return result;
    }

    static std::unique_ptr<MappedCacheFile> Create(const std::filesystem::path& destination, std::size_t bytes, std::size_t window, const std::function<std::thread(std::function<void()>)>& startThread) {
        if (bytes == 0) return nullptr;
        std::error_code error;
        std::filesystem::create_directories(destination.parent_path(), error);
        if (error) return nullptr;
        std::unique_ptr<MappedCacheFile> created(new MappedCacheFile(destination));
        if (!created->guard.Acquired()) return nullptr;
        static std::atomic<std::uint64_t> serial{0};
        created->temporary = destination;
        created->temporary += std::wstring(TemporaryInfix) + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) + L"." + std::to_wstring(serial.fetch_add(1, std::memory_order_relaxed));
        created->file = CreateFileW(created->temporary.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (created->file == INVALID_HANDLE_VALUE) {
            created->temporary.clear();
            return nullptr;
        }
        if (!deleteOnClose(created->file, true)) return nullptr;
        created->mapping = CreateFileMappingW(created->file, nullptr, PAGE_READWRITE, static_cast<DWORD>(static_cast<std::uint64_t>(bytes) >> 32u), static_cast<DWORD>(bytes & 0xffffffffu), nullptr);
        if (created->mapping == nullptr) return nullptr;
        created->view = static_cast<std::byte*>(MapViewOfFile(created->mapping, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, bytes));
        if (created->view == nullptr) return nullptr;
        created->bytes = bytes;
        created->opened.store(bytes, std::memory_order_relaxed);
        if (window != 0 && window < bytes) {
            SYSTEM_INFO system{};
            GetSystemInfo(&system);
            const std::size_t granule = std::max<std::size_t>(system.dwPageSize, 4096u);
            window = (window + granule - 1) / granule * granule;
            if (window < bytes) {
                DWORD previous = 0;
                if (!enroll(created.get()) || refuseProtection().load(std::memory_order_relaxed) || !VirtualProtect(created->view + window, bytes - window, PAGE_NOACCESS, &previous)) return nullptr;
                created->window = window;
                created->opened.store(window, std::memory_order_release);
            }
        }
        if (startThread && bytes >= TrimmedFromBytes) {
            auto* self = created.get();
            try {
                created->trimmer = startThread([self] { self->trim(); });
            } catch (const std::system_error&) {
                return nullptr;
            }
        }
        return created;
    }

    MappedCacheFile(const MappedCacheFile&) = delete;
    MappedCacheFile& operator=(const MappedCacheFile&) = delete;

    ~MappedCacheFile() {
        release();
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (!committed && !temporary.empty()) DeleteFileW(temporary.c_str());
    }

    std::byte* Data() const { return view; }
    std::uint64_t WindowsOpened() const { return windowsOpened.load(std::memory_order_relaxed); }
    std::uint64_t ReleaseFailures() const { return releaseFailures.load(std::memory_order_relaxed); }

    bool Commit(std::size_t finalBytes) {
        if (view == nullptr || finalBytes == 0 || finalBytes > bytes) return false;
        stopTrimmer();
        withdraw(this);
        DWORD previous = 0;
        if (window != 0 && !VirtualProtect(view, bytes, PAGE_READWRITE, &previous)) return false;
        const bool flushed = FlushViewOfFile(view, finalBytes) != 0;
        release();
        if (!flushed) return false;
        LARGE_INTEGER end{};
        end.QuadPart = static_cast<LONGLONG>(finalBytes);
        if (!SetFilePointerEx(file, end, nullptr, FILE_BEGIN) || !SetEndOfFile(file) || !FlushFileBuffers(file)) return false;
        struct RenameInfo {
            DWORD flags;
            HANDLE root;
            DWORD nameBytes;
            WCHAR name[1];
        };
        const auto nameBytes = destination.native().size() * sizeof(wchar_t);
        std::string buffer(sizeof(RenameInfo) + nameBytes, '\0');
        auto* rename = reinterpret_cast<RenameInfo*>(buffer.data());
        constexpr DWORD replaceExisting = 0x00000001, posixSemantics = 0x00000002;
        rename->flags = replaceExisting | posixSemantics;
        rename->nameBytes = static_cast<DWORD>(nameBytes);
        std::memcpy(rename->name, destination.c_str(), nameBytes);
        if (!deleteOnClose(file, false)) return false;
        constexpr auto renameInfoEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
        if (SetFileInformationByHandle(file, renameInfoEx, rename, static_cast<DWORD>(buffer.size()))) {
            committed = true;
        } else {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
            committed = MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        }
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
        }
        return committed;
    }

    friend struct MappedCacheFileTestAccess;

private:
    class SaveGuard {
    public:
        explicit SaveGuard(const std::filesystem::path& destination) {
            auto path = destination;
            path += L".tmp.map.lock";
            file = CreateFileW(path.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        }

        ~SaveGuard() { if (Acquired()) CloseHandle(file); }
        SaveGuard(const SaveGuard&) = delete;
        SaveGuard& operator=(const SaveGuard&) = delete;
        bool Acquired() const { return file != INVALID_HANDLE_VALUE; }

    private:
        HANDLE file = INVALID_HANDLE_VALUE;
    };

    explicit MappedCacheFile(const std::filesystem::path& path) : destination(path), guard(path) {}

    static constexpr std::wstring_view TemporaryInfix = L".tmp.map.guarded.";

    static bool isMappedTemporary(std::wstring_view name, std::wstring_view prefix) {
        if (!name.starts_with(prefix)) return false;
        name.remove_prefix(prefix.size());
        std::array<std::uint64_t, 3> fields{};
        for (std::size_t index = 0; index < fields.size(); ++index) {
            const auto separator = name.find(L'.');
            if ((separator == name.npos) != (index + 1 == fields.size())) return false;
            const auto digits = name.substr(0, separator);
            if (digits.empty() || (digits.size() > 1 && digits.front() == L'0')) return false;
            auto& value = fields[index];
            for (const auto digit : digits) {
                if (digit < L'0' || digit > L'9') return false;
                const auto part = static_cast<std::uint64_t>(digit - L'0');
                if (value > (std::numeric_limits<std::uint64_t>::max() - part) / 10u) return false;
                value = value * 10u + part;
            }
            if (separator != name.npos) name.remove_prefix(separator + 1);
        }
        return fields[0] != 0 && fields[0] <= MAXDWORD && fields[1] != 0 && fields[1] <= MAXDWORD;
    }

    static bool deleteOnClose(HANDLE handle, bool remove) {
        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = remove;
        return SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition)) != 0;
    }

    static std::atomic<bool>& refuseProtection() {
        static std::atomic<bool> refuse{false};
        return refuse;
    }

    struct Registry {
        SRWLOCK lock = SRWLOCK_INIT;
        std::array<MappedCacheFile*, 4> files{};
        std::atomic<std::uint32_t> enrolled{0};
        void* handler = nullptr;
        DWORD entered = TLS_OUT_OF_INDEXES;
    };

    static Registry& registry() {
        static auto* shared = new Registry();
        return *shared;
    }

    static bool enroll(MappedCacheFile* file) {
        auto& shared = registry();
        AcquireSRWLockExclusive(&shared.lock);
        if (shared.entered == TLS_OUT_OF_INDEXES) shared.entered = TlsAlloc();
        if (shared.entered != TLS_OUT_OF_INDEXES && shared.handler == nullptr) shared.handler = AddVectoredExceptionHandler(1, &MappedCacheFile::onFault);
        bool placed = false;
        if (shared.handler != nullptr) {
            for (auto& slot : shared.files) {
                if (slot != nullptr) continue;
                slot = file;
                shared.enrolled.fetch_add(1, std::memory_order_release);
                placed = true;
                break;
            }
        }
        ReleaseSRWLockExclusive(&shared.lock);
        return placed;
    }

    static void withdraw(MappedCacheFile* file) {
        auto& shared = registry();
        AcquireSRWLockExclusive(&shared.lock);
        for (auto& slot : shared.files) {
            if (slot != file) continue;
            slot = nullptr;
            shared.enrolled.fetch_sub(1, std::memory_order_release);
        }
        ReleaseSRWLockExclusive(&shared.lock);
    }

    static LONG CALLBACK onFault(EXCEPTION_POINTERS* info) {
        if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || info->ExceptionRecord->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
        const auto address = static_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionInformation[1]);
        auto& shared = registry();
        if (shared.enrolled.load(std::memory_order_acquire) == 0) return EXCEPTION_CONTINUE_SEARCH;
        const DWORD lastError = GetLastError();
        if (TlsGetValue(shared.entered) != nullptr) {
            SetLastError(lastError);
            return EXCEPTION_CONTINUE_SEARCH;
        }
        TlsSetValue(shared.entered, &shared);
        LONG verdict = EXCEPTION_CONTINUE_SEARCH;
        AcquireSRWLockShared(&shared.lock);
        for (auto* file : shared.files) {
            if (file == nullptr) continue;
            const auto base = reinterpret_cast<std::uintptr_t>(file->view);
            if (address < base || address - base >= file->bytes) continue;
            if (file->openThrough(address - base)) verdict = EXCEPTION_CONTINUE_EXECUTION;
            break;
        }
        ReleaseSRWLockShared(&shared.lock);
        TlsSetValue(shared.entered, nullptr);
        SetLastError(lastError);
        return verdict;
    }

    bool openThrough(std::size_t offset) {
        AcquireSRWLockExclusive(&gate);
        const bool mended = openThroughLocked(offset);
        ReleaseSRWLockExclusive(&gate);
        return mended;
    }

    bool openThroughLocked(std::size_t offset) {
        const auto open = opened.load(std::memory_order_relaxed);
        if (offset < open) {
            if (lastFault == offset && ++repeats > 16u) return false;
            if (lastFault != offset) repeats = 0;
            lastFault = offset;
            return true;
        }
        if (open > written) {
            writeOutAndLetGo(written, open - written);
            written = open;
        }
        const auto end = std::min(bytes, (offset / window + 1) * window);
        DWORD previous = 0;
        if (!VirtualProtect(view + open, end - open, PAGE_READWRITE, &previous)) return false;
        opened.store(end, std::memory_order_release);
        windowsOpened.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void writeOutAndLetGo(std::size_t at, std::size_t length) {
        if (!FlushViewOfFile(view + at, length)) releaseFailures.fetch_add(1, std::memory_order_relaxed);
        if (!VirtualUnlock(view + at, length) && GetLastError() != ERROR_NOT_LOCKED) releaseFailures.fetch_add(1, std::memory_order_relaxed);
    }

    void stopTrimmer() {
        stop.store(true, std::memory_order_release);
        if (trimmer.joinable()) trimmer.join();
    }

    void release() {
        stopTrimmer();
        withdraw(this);
        if (view != nullptr) UnmapViewOfFile(view);
        view = nullptr;
        if (mapping != nullptr) CloseHandle(mapping);
        mapping = nullptr;
    }

    void trim() {
        constexpr std::size_t Step = std::size_t{64} << 20u;
        while (!stop.load(std::memory_order_acquire)) {
            const auto end = opened.load(std::memory_order_acquire);
            for (std::size_t at = 0; at < end && !stop.load(std::memory_order_acquire); at += Step) {
                writeOutAndLetGo(at, std::min(Step, end - at));
            }
            for (int wait = 0; wait < 5 && !stop.load(std::memory_order_acquire); ++wait) Sleep(10);
        }
    }

    std::filesystem::path destination;
    const SaveGuard guard;
    std::filesystem::path temporary;
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE mapping = nullptr;
    SRWLOCK gate = SRWLOCK_INIT;
    std::byte* view = nullptr;
    std::size_t bytes = 0;
    std::size_t window = 0;
    std::size_t written = 0;
    std::size_t lastFault = ~std::size_t{0};
    std::uint32_t repeats = 0;
    bool committed = false;
    std::atomic<std::size_t> opened{0};
    std::atomic<bool> stop{false};
    std::atomic<std::uint64_t> windowsOpened{0};
    std::atomic<std::uint64_t> releaseFailures{0};
    std::thread trimmer;
};

struct MappedCacheFileTestAccess {
    static void RefuseWindowProtection(bool refuse) {
        MappedCacheFile::refuseProtection().store(refuse, std::memory_order_relaxed);
    }
};

}
#endif

#endif

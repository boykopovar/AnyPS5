#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_FILESTREAM_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_FILESTREAM_HPP

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <cstdint>
#include <cstddef>
#include <type_traits>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#include "prx/libc/include/FileLock.hpp"
#include "prx/libc/include/PipeSize.hpp"
extern "C" void* HostStandardHandle_nid_no_patch(int descriptor);
extern "C" void KeepStandardHandle_nid_no_patch(int descriptor, void* handle);
extern "C" void PrepareStandardStreams_nid_no_patch();
struct UcrtStreamState {
    char* pointer;
    char* base;
    int count;
    long flags;
    long descriptor;
    int characterBuffer;
    int bufferSize;
};
extern "C" void LibcRegisterDirectoryStreams_nid_no_patch(int (*open)(const wchar_t* path), void (*forget)(int descriptor), void (*duplicate)(int from, int to));
extern "C" void ForgetDirectoryStream_nid_no_patch(int descriptor);
extern "C" void DuplicateDirectoryStream_nid_no_patch(int from, int to);
extern "C" void LibcRegisterPipes_nid_no_patch(bool (*isPipe)(int descriptor));
extern "C" bool IsGuestPipe_nid_no_patch(int descriptor);
#else
#include <sys/stat.h>
#include <unistd.h>
#endif
#if defined(__GLIBC__)
#include <stdio_ext.h>
extern "C" int _IO_switch_to_get_mode(std::FILE* stream);
extern "C" void _IO_free_backup_area(std::FILE* stream);
#endif
extern "C" int DuplicateHostDescriptor_nid_no_patch(int descriptor);
extern "C" void LibcRegisterClosedDescriptors_nid_no_patch(void* (*begin)(int descriptor), void (*end)(void* closing));
extern "C" void* BeginClosingDescriptor_nid_no_patch(int descriptor);
extern "C" void EndClosingDescriptor_nid_no_patch(void* closing);

class ClosingDescriptor {
public:
    ClosingDescriptor([[maybe_unused]] std::FILE* stream, int descriptor)
#ifdef _WIN32
        : _stream(stream), _closing(BeginClosingDescriptor_nid_no_patch(descriptor)) {}
#else
        : _closing(BeginClosingDescriptor_nid_no_patch(descriptor)) {}
#endif
    ~ClosingDescriptor() { EndClosingDescriptor_nid_no_patch(_closing); }
    ClosingDescriptor(const ClosingDescriptor&) = delete;
    ClosingDescriptor& operator=(const ClosingDescriptor&) = delete;

private:
#ifdef _WIN32
    struct LockedStream {
        explicit LockedStream(std::FILE* value) : stream(value) { ::_lock_file(stream); }
        ~LockedStream() { ::_unlock_file(stream); }
        LockedStream(const LockedStream&) = delete;
        LockedStream& operator=(const LockedStream&) = delete;
        std::FILE* stream;
    } _stream;
#endif
    void* _closing;
};

class NativeStreamLock {
public:
    explicit NativeStreamLock(std::FILE* stream) : _stream(stream) {
#ifdef _WIN32
        ::_lock_file(_stream);
#else
        ::flockfile(_stream);
#endif
    }
    ~NativeStreamLock() {
#ifdef _WIN32
        ::_unlock_file(_stream);
#else
        ::funlockfile(_stream);
#endif
    }
    NativeStreamLock(const NativeStreamLock&) = delete;
    NativeStreamLock& operator=(const NativeStreamLock&) = delete;

private:
    std::FILE* _stream;
};

struct GuestFilePrefix {
    unsigned char* position = nullptr;
    std::int32_t readRemaining = 0;
    std::int32_t writeRemaining = 0;
    std::int16_t flags = 0;
    std::int16_t descriptor = -1;
    unsigned char* buffer = nullptr;
    std::int32_t bufferSize = 0;
    std::int32_t bufferPadding = 0;
    std::int32_t lineBufferSize = 0;
};
static_assert(offsetof(GuestFilePrefix, flags) == 16);
static_assert(offsetof(GuestFilePrefix, descriptor) == 18);
static_assert(offsetof(GuestFilePrefix, buffer) == 24);
static_assert(offsetof(GuestFilePrefix, lineBufferSize) == 40);

// FileStream is not standard-layout; mirror only its fixed host-handle prefix so
// the probe offset is computed from a standard-layout type without starting a FileStream lifetime.
struct FileStreamHostProbeLayout {
    GuestFilePrefix guest;
    std::byte reserved[256 - sizeof(GuestFilePrefix)];
    std::FILE* handle;
};
static_assert(std::is_standard_layout_v<FileStreamHostProbeLayout>);
static_assert(offsetof(FileStreamHostProbeLayout, handle) == 256);

static constexpr const char* FOPEN_EXT_VERT = ".vert";
static constexpr const char* FOPEN_MSG_NOT_FOUND = "file not found";
static constexpr const char* FOPEN_MSG_OPEN_FAILED = "open failed";

extern "C" int KeepHostStandardError_nid_no_patch();
extern "C" int KeepHostStandardOutput_nid_no_patch();

class FileStream;
struct FileStreamGate {
    std::recursive_mutex mutex;
    std::FILE* pushbackHandle = nullptr;
    std::string pushedBackBytes;
#ifdef __GLIBC__
    struct PositionedRead {
        const char* base = nullptr;
        const char* pointer = nullptr;
        const char* end = nullptr;
    };
    std::mutex positionedReadsMutex;
    std::map<std::FILE*, PositionedRead> positionedReads;
#endif
};

extern "C" std::recursive_mutex& FileStreamRegistryMutex_nid_no_patch();
extern "C" FileStream*& FileStreamRegistryHead_nid_no_patch();
extern "C" bool FileStreamIsClosed_nid_no_patch(FileStream* stream);
void RegisterFileStream_nid_no_patch(FileStream* stream, std::shared_ptr<FileStreamGate> preallocatedGate = {});
void UnlinkFileStream_nid_no_patch(FileStream* stream);
std::shared_ptr<std::recursive_mutex> PinFileStreamIfValid_nid_no_patch(FileStream* stream, bool allowRetiredStatic = false);
void UnpinFileStream_nid_no_patch(FileStream* stream);
void RetireFileStream_nid_no_patch(FileStream* stream);
std::optional<std::uint64_t> ReserveFileStreamReopen_nid_no_patch(FileStream* stream);
void PublishFileStreamReopen_nid_no_patch(FileStream* stream, std::uint64_t reservation);
void CancelFileStreamReopenReservation_nid_no_patch(std::uint64_t reservation);
bool IsFileStreamInSnapshot_nid_no_patch(FileStream* stream, std::uint64_t snapshot);
std::uint64_t FileStreamRegistrySnapshot_nid_no_patch();
std::pair<FileStream*, std::shared_ptr<std::recursive_mutex>>
    PinNextFileStream_nid_no_patch(std::uint64_t& cursor);
void DetachFileStreamAliasesForNative_nid_no_patch(FileStream* source, std::FILE* native);
void SynchronizeFileStreamAliases_nid_no_patch(FileStream* source, std::FILE* members,
    std::uint64_t snapshot = std::numeric_limits<std::uint64_t>::max());
#ifdef _WIN32
void ReleaseFileStreamAliasPushbackBuffers_nid_no_patch(FileStream* source, std::FILE* native);
#endif
extern "C" void NoteExplicitNativeLock_nid_no_patch(std::FILE* native);
extern "C" bool ForgetExplicitNativeLock_nid_no_patch(std::FILE* native);
extern "C" void ReleaseExplicitNativeLocks_nid_no_patch(std::FILE* native);
extern "C" std::uint32_t SuspendExplicitNativeLocks_nid_no_patch(std::FILE* native);
extern "C" void ResumeExplicitNativeLocks_nid_no_patch(std::FILE* native, std::uint32_t held);
extern "C" void DropIdleExplicitNativeLocks_nid_no_patch(std::FILE* native);
extern "C" int CloseNativeReleasingExplicitLocks_nid_no_patch(std::FILE* native);

class FileStream {
    GuestFilePrefix _guest{};
    std::byte _reserved[256 - sizeof(GuestFilePrefix)]{};
    std::FILE* _handle;
    bool _dynamic;
    bool guestError = false;
    bool randomDevice = false;
    bool directory = false;
    bool archivedDirectory = false;
    std::atomic<int> _orientation{0};
    char16_t lowSurrogate = 0;
    unsigned pushedBack = 0;
    FileStream* _nextStream_nid_no_patch = nullptr;
    std::shared_ptr<FileStreamGate> _gate_nid_no_patch;
    std::uint64_t _registryId_nid_no_patch = 0;
    std::uint32_t _pinCount_nid_no_patch = 0;
    bool _registered_nid_no_patch = false;
    bool _retired_nid_no_patch = false;

    friend void RegisterFileStream_nid_no_patch(FileStream*, std::shared_ptr<FileStreamGate>);
    friend void UnlinkFileStream_nid_no_patch(FileStream*);
    friend std::shared_ptr<std::recursive_mutex> PinFileStreamIfValid_nid_no_patch(FileStream*, bool);
    friend void UnpinFileStream_nid_no_patch(FileStream*);
    friend void RetireFileStream_nid_no_patch(FileStream*);
    friend std::optional<std::uint64_t> ReserveFileStreamReopen_nid_no_patch(FileStream*);
    friend void PublishFileStreamReopen_nid_no_patch(FileStream*, std::uint64_t);
    friend bool IsFileStreamInSnapshot_nid_no_patch(FileStream*, std::uint64_t);
    friend std::pair<FileStream*, std::shared_ptr<std::recursive_mutex>>
        PinNextFileStream_nid_no_patch(std::uint64_t&);
    friend void DetachFileStreamAliasesForNative_nid_no_patch(FileStream*, std::FILE*);
    friend void SynchronizeFileStreamAliases_nid_no_patch(FileStream*, std::FILE*, std::uint64_t);
#ifdef _WIN32
    friend void ReleaseFileStreamAliasPushbackBuffers_nid_no_patch(FileStream*, std::FILE*);
#endif

    std::FILE* LoadHandleAtomic_nid_no_patch() const {
        return __atomic_load_n(const_cast<std::FILE* const*>(&_handle), __ATOMIC_ACQUIRE);
    }

    void StoreHandleAtomic_nid_no_patch(std::FILE* value) {
        __atomic_store_n(&_handle, value, __ATOMIC_RELEASE);
    }
    signed char seekableCache = -1;
#ifdef _WIN32
    std::FILE* lineBufferedHandle = nullptr;
    char* pushbackBuffer = nullptr;
    bool bufferHoldsPushback = false;

    void ReleasePushbackBuffer(std::FILE* native) {
        bufferHoldsPushback = false;
        if (!pushbackBuffer) return;
        if (native) {
            auto* state = reinterpret_cast<UcrtStreamState*>(native);
            if (state->base == pushbackBuffer) {
                state->base = reinterpret_cast<char*>(&state->characterBuffer);
                state->pointer = state->base;
                state->count = 0;
            }
        }
        std::free(std::exchange(pushbackBuffer, nullptr));
    }

    void MakePushbackRoomUnlocked() {
        constexpr long UcrtCrtBuffer = 0x0040;
        constexpr long UcrtNoBuffer = 0x0400;
        auto* state = reinterpret_cast<UcrtStreamState*>(GetHandle());
        if (state->base == nullptr || state->pointer != state->base || state->count <= 0) return;
        const long flags = std::atomic_ref<long>(state->flags).load();
        const bool ownedHere = state->base == pushbackBuffer;
        if (!ownedHere && (flags & (UcrtCrtBuffer | UcrtNoBuffer)) == 0) return;
        const std::size_t count = static_cast<std::size_t>(state->count);
        const std::size_t size = std::max({count * 2, count + 16, static_cast<std::size_t>(state->bufferSize > 0 ? state->bufferSize : 0)});
        auto* const grown = static_cast<char*>(std::malloc(size));
        if (!grown) return;
        std::memcpy(grown + size - count, state->pointer, count);
        if (ownedHere || (flags & UcrtCrtBuffer) == 0) std::free(std::exchange(pushbackBuffer, grown));
        else std::free(state->base);
        state->base = grown;
        state->pointer = grown + size - count;
    }
#endif

    void ClearPushbackFor(std::FILE* native) {
        if (_gate_nid_no_patch && _gate_nid_no_patch->pushbackHandle == native) {
            _gate_nid_no_patch->pushedBackBytes.clear();
            _gate_nid_no_patch->pushbackHandle = nullptr;
        }
    }

public:
    std::string_view PushedBackBytes() const {
        if (!_gate_nid_no_patch || _gate_nid_no_patch->pushbackHandle != LoadHandleAtomic_nid_no_patch()) return {};
        return _gate_nid_no_patch->pushedBackBytes;
    }
    bool PushbackLive() const { return !PushedBackBytes().empty(); }
    void ClearPushback() { ClearPushbackFor(LoadHandleAtomic_nid_no_patch()); }
#ifdef __GLIBC__
    void ClearPositionedFor(std::FILE* native) {
        if (!_gate_nid_no_patch || !native) return;
        std::lock_guard<std::mutex> lock(_gate_nid_no_patch->positionedReadsMutex);
        _gate_nid_no_patch->positionedReads.erase(native);
    }
    void ClearPositioned() { ClearPositionedFor(LoadHandleAtomic_nid_no_patch()); }
    void NotePositioned() {
        auto* native = LoadHandleAtomic_nid_no_patch();
        if (!native || !_gate_nid_no_patch) return;
        const bool positioned = !::__fwriting(native) && (native->_flags & 0x100) == 0 && native->_IO_save_base == nullptr;
        const FileStreamGate::PositionedRead record{native->_IO_read_base, native->_IO_read_ptr, native->_IO_read_end};
        std::lock_guard<std::mutex> lock(_gate_nid_no_patch->positionedReadsMutex);
        if (positioned) {
            _gate_nid_no_patch->positionedReads[native] = record;
        } else {
            _gate_nid_no_patch->positionedReads.erase(native);
        }
    }
    bool PositionedSinceReadUnlocked(std::FILE* native) const {
        if (!native || !_gate_nid_no_patch) return false;
        std::lock_guard<std::mutex> lock(_gate_nid_no_patch->positionedReadsMutex);
        const auto& positionedReads = _gate_nid_no_patch->positionedReads;
        const auto entry = positionedReads.find(native);
        if (entry == positionedReads.end()) return false;
        return (native->_flags & 0x100) == 0 &&
            native->_IO_save_base == nullptr &&
            native->_IO_read_base == entry->second.base &&
            native->_IO_read_ptr == entry->second.pointer &&
            native->_IO_read_end == entry->second.end;
    }
#endif

    bool IsRegularFile() {
        if (seekableCache < 0) {
#ifdef _WIN32
            struct _stat64 status{};
            seekableCache = ::_fstat64(::_fileno(GetHandle()), &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG ? 1 : 0;
#else
            struct stat status{};
            seekableCache = ::fstat(::fileno(GetHandle()), &status) == 0 && S_ISREG(status.st_mode) ? 1 : 0;
#endif
        }
        return seekableCache == 1;
    }

#ifdef _WIN32
    std::size_t LargestRead(std::size_t bytes) {
        return bytes > LargestPipeStreamRead && IsGuestPipe_nid_no_patch(::_fileno(GetHandle())) ? LargestPipeStreamRead : bytes;
    }
#endif

    std::int64_t TellSeekable() {
        if (!IsRegularFile()) return -1;
#ifdef _WIN32
        return ::_ftelli64(GetHandle());
#else
        return ::ftello(GetHandle());
#endif
    }

    void NotePushedBackByte(char byte) {
        auto& gate = *_gate_nid_no_patch;
        auto* native = LoadHandleAtomic_nid_no_patch();
        if (gate.pushbackHandle != native) {
            gate.pushedBackBytes.clear();
            gate.pushbackHandle = native;
        }
        gate.pushedBackBytes.push_back(byte);
    }


    enum class Registration { Immediate, Deferred };

    explicit FileStream(std::FILE* handle, bool dynamic = false, Registration registration = Registration::Immediate)
        : _handle(handle), _dynamic(dynamic) {
        if (!_handle) throw std::runtime_error("FileStream: null handle");
#ifdef _WIN32
        PrepareStandardStreams_nid_no_patch();
#endif
        _guest.flags = handle == stdin ? 4 : handle == stdout || handle == stderr ? 8 : 0x10;
#ifdef _WIN32
        const int descriptor = _fileno(handle);
#else
        const int descriptor = ::fileno(handle);
#endif
        _guest.descriptor = descriptor >= 0 && descriptor <= 32767 ? static_cast<std::int16_t>(descriptor) : -1;
        if (registration == Registration::Immediate) RegisterFileStream_nid_no_patch(this);
    }

    ~FileStream() {
#ifdef _WIN32
        ReleasePushbackBuffer(LoadHandleAtomic_nid_no_patch());
#endif
        if (_registered_nid_no_patch) UnlinkFileStream_nid_no_patch(this);
    }

    void Register_nid_no_patch(std::shared_ptr<FileStreamGate> preallocatedGate = {}) {
        RegisterFileStream_nid_no_patch(this, std::move(preallocatedGate));
    }

    static std::recursive_mutex& RegistryMutex_nid_no_patch() { return FileStreamRegistryMutex_nid_no_patch(); }
    static FileStream* RegistryHead_nid_no_patch() { return FileStreamRegistryHead_nid_no_patch(); }
    FileStream* NextStream_nid_no_patch() const { return _nextStream_nid_no_patch; }
    std::FILE* RawHandle_nid_no_patch() const { return LoadHandleAtomic_nid_no_patch(); }
    std::shared_ptr<std::recursive_mutex> GatePtr_nid_no_patch() const {
        if (!_gate_nid_no_patch) return {};
        return {_gate_nid_no_patch, &_gate_nid_no_patch->mutex};
    }
    bool IsRetired_nid_no_patch() const { return _retired_nid_no_patch; }

    FileStream(const FileStream&) = delete;
    FileStream& operator=(const FileStream&) = delete;

    std::FILE* GetHandle() const {
        auto* h = LoadHandleAtomic_nid_no_patch();
        if (!h) throw std::runtime_error("FileStream: closed stream");
        return h;
    }

    bool IsOpen() const {
        return LoadHandleAtomic_nid_no_patch() != nullptr;
    }

    template <std::size_t N>
    static bool IsOpenInBytes(const std::byte (&raw)[N]) {
        static_assert(N == sizeof(FileStream), "raw must hold a complete FileStream");
        std::FILE* handle = nullptr;
        std::memcpy(&handle, raw + offsetof(FileStreamHostProbeLayout, handle), sizeof(handle));
        return handle != nullptr;
    }

    int Orientation(int mode) {
        if (mode == 0) return _orientation.load(std::memory_order_relaxed);
        int expected = 0;
        _orientation.compare_exchange_strong(expected, mode > 0 ? 1 : -1, std::memory_order_relaxed);
        return _orientation.load(std::memory_order_relaxed);
    }

    bool IsDynamic() const {
        return _dynamic;
    }

    GuestFilePrefix& GuestState() { return _guest; }
    bool IsHostStandard() const {
        auto* h = LoadHandleAtomic_nid_no_patch();
#ifdef _WIN32
        return h == __acrt_iob_func(0) || h == __acrt_iob_func(1) || h == __acrt_iob_func(2);
#else
        return h == stdin || h == stdout || h == stderr;
#endif
    }

    void Detach() {
#ifdef _WIN32
        if (auto* native = LoadHandleAtomic_nid_no_patch()) {
            ::_lock_file(native);
            ReleasePushbackBuffer(native);
            ::_unlock_file(native);
        }
#endif
        _orientation.store(0, std::memory_order_relaxed);
        StoreHandleAtomic_nid_no_patch(nullptr);
        _guest.flags = 0;
        _guest.descriptor = -1;
        lowSurrogate = 0;
        pushedBack = 0;
        seekableCache = -1;
    }

    void RestoreHostStandard(std::FILE* stream, int kept) {
        const int error = errno;
#ifdef _WIN32
        const bool restored = _handle || (::_wfreopen(L"NUL", stream == stdin ? L"r" : L"w", stream) && ::_dup2(kept, ::_fileno(stream)) == 0);
        ::_unlock_file(stream);
        ::_close(kept);
#else
        const bool restored = _handle || (std::freopen("/dev/null", stream == stdin ? "r" : "w", stream) && ::dup2(kept, ::fileno(stream)) >= 0);
        ::funlockfile(stream);
        ::close(kept);
#endif
        if (!restored) throw std::runtime_error("FileStream: cannot restore the host standard stream");
        errno = error;
    }

    void MarkRandomDevice() {
        randomDevice = true;
        _guest.descriptor = -1;
        lowSurrogate = 0;
        pushedBack = 0;
        seekableCache = -1;
    }

    bool IsRandomDevice() const {
        return randomDevice;
    }

    void MarkDirectory() {
        directory = true;
    }

    void MarkArchivedDirectory() {
        directory = true;
        archivedDirectory = true;
    }

    bool IsDirectory() const {
        return directory;
    }

    bool Adopt(std::FILE* handle) {
#ifdef _WIN32
        ReleasePushbackBuffer(nullptr);
#endif
        _guest = {};
        ClearPushback();
#ifdef __GLIBC__
        ClearPositionedFor(LoadHandleAtomic_nid_no_patch());
        ClearPositionedFor(handle);
#endif
        guestError = false;
        randomDevice = false;
        lowSurrogate = 0;
        pushedBack = 0;
        directory = false;
        archivedDirectory = false;
        seekableCache = -1;
        if (!handle) {
            StoreHandleAtomic_nid_no_patch(nullptr);
            return false;
        }
        _guest.flags = 0x10;
#ifdef _WIN32
        const int descriptor = _fileno(handle);
#else
        const int descriptor = ::fileno(handle);
#endif
        _guest.descriptor = descriptor >= 0 && descriptor <= 32767 ? static_cast<std::int16_t>(descriptor) : -1;
        StoreHandleAtomic_nid_no_patch(handle);
        return true;
    }

#ifdef _WIN32
    using NativeOpener = int (*)(const std::filesystem::path&, const std::string&);

    static std::FILE* StreamFromDescriptor(int descriptor, const char* mode, bool directoryStream) {
        if (descriptor < 0) return nullptr;
        std::wstring streamMode;
        for (const char character : std::string_view(mode))
            if (character != 'x') streamMode.push_back(static_cast<unsigned char>(character));
        std::FILE* const stream = ::_wfdopen(descriptor, streamMode.c_str());
        if (!stream) {
            const int error = errno;
            if (directoryStream) ForgetDirectoryStream_nid_no_patch(descriptor);
            ::_close(descriptor);
            errno = error;
        }
        return stream;
    }
#else
    using NativeOpener = std::FILE* (*)(const std::filesystem::path&, const std::string&);
#endif

    bool Reopen(const std::filesystem::path& filename, const char* mode, [[maybe_unused]] NativeOpener open = nullptr,
        [[maybe_unused]] bool directoryStream = false) {
        auto* previous = LoadHandleAtomic_nid_no_patch();
        struct SynchronizeAliases {
            FileStream* source;
            std::FILE* members;
            std::uint64_t snapshot;
            ~SynchronizeAliases() { SynchronizeFileStreamAliases_nid_no_patch(source, members, snapshot); }
        } synchronizeAliases{this, previous, FileStreamRegistrySnapshot_nid_no_patch()};
        if (!previous) {
            if (!open || filename.empty()) {
                errno = ENOENT;
                return false;
            }
#ifdef _WIN32
            std::unique_ptr<std::FILE, int (*)(std::FILE*)> replacement(
                StreamFromDescriptor(open(filename, mode), mode, directoryStream), std::fclose);
#else
            std::unique_ptr<std::FILE, int (*)(std::FILE*)> replacement(open(filename, mode), std::fclose);
#endif
            if (!Adopt(replacement.get())) return false;
            replacement.release();
            _orientation.store(0, std::memory_order_relaxed);
            return true;
        }
#ifdef _WIN32
        ::_lock_file(previous);
        ReleasePushbackBuffer(previous);
        ::_unlock_file(previous);
        ReleaseFileStreamAliasPushbackBuffers_nid_no_patch(this, previous);
#endif
        _guest = {};
        guestError = false;
        randomDevice = false;
        _orientation.store(0, std::memory_order_relaxed);
        lowSurrogate = 0;
        pushedBack = 0;
#ifdef _WIN32
        lineBufferedHandle = nullptr;
#endif
        seekableCache = -1;
#ifdef _WIN32
        std::wstring wideMode;
        for (const char character : std::string_view(mode)) wideMode.push_back(static_cast<unsigned char>(character));
        const int replaced = previous ? _fileno(previous) : -1;
        if (std::exchange(directory, false)) ForgetDirectoryStream_nid_no_patch(replaced);
        auto* const standard = HostStandardHandle_nid_no_patch(replaced);
        GuestFileLockForget_nid_no_patch(replaced);
        const int error = errno;
        if (IsHostStandard() && replaced == 1 && KeepHostStandardOutput_nid_no_patch() < 0) errno = error;
        if (IsHostStandard() && replaced == 2 && KeepHostStandardError_nid_no_patch() < 0) errno = error;
        std::optional<ClosingDescriptor> closing(std::in_place, previous, replaced);
        errno = error;
        if (open && !filename.empty()) {
            if (!IsHostStandard()) {
                StoreHandleAtomic_nid_no_patch(nullptr);
                std::erase(wideMode, L'x');
                std::unique_ptr<std::FILE, int (*)(std::FILE*)> original(
                    ::_wfreopen(L"NUL", wideMode.c_str(), previous), CloseNativeReleasingExplicitLocks_nid_no_patch);
                closing.reset();
                if (original) {
                    const int source = open(filename, mode);
                    if (source >= 0) {
                        const int destination = ::_fileno(original.get());
                        const int moved = ::_dup2(source, destination);
                        const int error = errno;
                        if (directoryStream) {
                            try {
                                if (moved == 0) DuplicateDirectoryStream_nid_no_patch(source, destination);
                            } catch (...) {
                                ForgetDirectoryStream_nid_no_patch(source);
                                ::_close(source);
                                errno = error;
                                throw;
                            }
                            ForgetDirectoryStream_nid_no_patch(source);
                        }
                        ::_close(source);
                        if (moved == 0) StoreHandleAtomic_nid_no_patch(original.release());
                        errno = error;
                    }
                    const int error = errno;
                    original.reset();
                    errno = error;
                }
            } else {
                std::wstring resetMode;
                for (const char character : std::string_view(mode))
                    if (character != 'x') resetMode.push_back(static_cast<unsigned char>(character));
                const int kept = DuplicateHostDescriptor_nid_no_patch(replaced);
                if (kept >= 0) ::_lock_file(previous);
                StoreHandleAtomic_nid_no_patch(nullptr);
                try {
                    const int source = open(filename, mode);
                    if (source >= 0) {
                        const auto release = [&] {
                            const int error = errno;
                            if (directoryStream) ForgetDirectoryStream_nid_no_patch(source);
                            ::_close(source);
                            errno = error;
                        };
                        try {
                            if (::_wfreopen(L"NUL", resetMode.c_str(), previous) == previous) {
                                const int moved = ::_dup2(source, replaced);
                                const int error = errno;
                                if (moved == 0 && directoryStream) DuplicateDirectoryStream_nid_no_patch(source, replaced);
                                if (moved == 0) StoreHandleAtomic_nid_no_patch(previous);
                                else errno = error;
                            }
                        } catch (...) {
                            release();
                            throw;
                        }
                        release();
                    }
                } catch (...) {
                    if (kept >= 0) RestoreHostStandard(previous, kept);
                    KeepStandardHandle_nid_no_patch(replaced, standard);
                    throw;
                }
                if (kept >= 0) RestoreHostStandard(previous, kept);
            }
        } else {
            const int kept = IsHostStandard() ? DuplicateHostDescriptor_nid_no_patch(replaced) : -1;
            if (kept >= 0) ::_lock_file(previous);
            const auto reopened = ::_wfreopen(filename.c_str(), wideMode.c_str(), previous);
            StoreHandleAtomic_nid_no_patch(reopened);
            if (kept >= 0) RestoreHostStandard(previous, kept);
        }
        KeepStandardHandle_nid_no_patch(replaced, standard);
#else
        const int error = errno;
        try {
#ifndef __EMSCRIPTEN__
            if (::fileno(previous) == 1 && KeepHostStandardOutput_nid_no_patch() < 0) errno = error;
#endif
            if (::fileno(previous) == 2 && KeepHostStandardError_nid_no_patch() < 0) errno = error;
        } catch (const std::system_error&) {
            errno = error;
        }
        const ClosingDescriptor closing(previous, ::fileno(previous));
        const int kept = IsHostStandard() ? DuplicateHostDescriptor_nid_no_patch(::fileno(previous)) : -1;
        errno = error;
        if (kept >= 0) ::flockfile(previous);
        const bool standardNative = previous == stdin || previous == stdout || previous == stderr;
        const std::uint32_t explicitLocks = standardNative ? 0 : SuspendExplicitNativeLocks_nid_no_patch(previous);
#ifdef __GLIBC__
        ClearPositionedFor(previous);
#endif
        StoreHandleAtomic_nid_no_patch(std::freopen(filename.c_str(), mode, previous));
        if (auto* const reopened = LoadHandleAtomic_nid_no_patch()) ResumeExplicitNativeLocks_nid_no_patch(reopened, explicitLocks);
        else if (standardNative) ReleaseExplicitNativeLocks_nid_no_patch(previous);
        else DropIdleExplicitNativeLocks_nid_no_patch(previous);
        if (kept >= 0) RestoreHostStandard(previous, kept);
#endif
        return Adopt(LoadHandleAtomic_nid_no_patch());
    }
    void PublishStatus(bool endOfFile, bool error) {
        __atomic_store_n(&_guest.readRemaining, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&_guest.writeRemaining, 0, __ATOMIC_RELAXED);
        auto old = __atomic_load_n(&_guest.flags, __ATOMIC_RELAXED);
        std::int16_t next;
        do next = static_cast<std::int16_t>((old & ~0x60) | (endOfFile ? 0x20 : 0) | (error ? 0x40 : 0));
        while (!__atomic_compare_exchange_n(&_guest.flags, &old, next, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    }
    void DropFailedUnbufferedWrite() {
#ifdef __APPLE__
        auto* h = LoadHandleAtomic_nid_no_patch();
        if (h && (h->_flags & __SNBF) != 0) ::fpurge(h);
#endif
    }

#ifdef _WIN32
    void SetLineBuffered(bool enabled) {
        lineBufferedHandle = enabled ? LoadHandleAtomic_nid_no_patch() : nullptr;
    }

    void WriteCompleteLines() {
        auto* const native = LoadHandleAtomic_nid_no_patch();
        if (!native || lineBufferedHandle != native) return;
        constexpr long UcrtWriting = 0x0002;
        const NativeStreamLock lock(native);
        auto* const state = reinterpret_cast<UcrtStreamState*>(native);
        if ((std::atomic_ref<long>(state->flags).load() & UcrtWriting) == 0 || !state->base || state->pointer <= state->base) return;
        const std::string_view pending(state->base, static_cast<std::size_t>(state->pointer - state->base));
        const auto newline = pending.rfind('\n');
        if (newline == std::string_view::npos) return;
        const std::string rest(pending.substr(newline + 1));
        state->pointer -= rest.size();
        state->count += static_cast<int>(rest.size());
        const int previousError = errno;
        if (std::fflush(native) == 0 && !rest.empty()) std::fwrite(rest.data(), 1, rest.size(), native);
        errno = previousError;
    }
#endif

    void SyncStatus() {
#ifdef _WIN32
        WriteCompleteLines();
#endif
        ClearPushback();
        RefreshStatus();
    }

    void RefreshStatus() {
        auto* h = LoadHandleAtomic_nid_no_patch();
        if (!h) return;
        PublishStatus(std::feof(h) != 0, std::ferror(h) != 0 || guestError);
    }

    void SyncUnlockedStatus() {
#ifdef _WIN32
        WriteCompleteLines();
#endif
        ClearPushback();
        RefreshUnlockedStatus();
    }

    void RefreshUnlockedStatus() {
        auto* h = LoadHandleAtomic_nid_no_patch();
        if (!h) return;
#ifdef _WIN32
        const bool endOfFile = std::feof(h) != 0;
        const bool error = std::ferror(h) != 0;
#elif defined(__APPLE__)
        const bool endOfFile = feof_unlocked(h) != 0;
        const bool error = ferror_unlocked(h) != 0;
#else
        const bool endOfFile = feof_unlocked(h) != 0;
        const bool error = ferror_unlocked(h) != 0;
#endif
        PublishStatus(endOfFile, error || guestError);
    }

    bool SwitchToReading() {
        const NativeStreamLock lock(GetHandle());
        return SwitchToReadingUnlocked();
    }

    bool ReadyToReadUnlocked() {
        if (!SwitchToReadingUnlocked()) return false;
#ifdef _WIN32
        const bool ended = std::feof(GetHandle()) != 0;
#else
        const bool ended = feof_unlocked(GetHandle()) != 0;
#endif
        if (ended) RefreshUnlockedStatus();
        return !ended;
    }

    bool ReadyToRead() {
        const NativeStreamLock lock(GetHandle());
        return ReadyToReadUnlocked();
    }

    bool OpenForReading() {
#ifdef _WIN32
        constexpr long UcrtReading = 0x0001;
        constexpr long UcrtUpdate = 0x0004;
        std::atomic_ref<long> state(reinterpret_cast<UcrtStreamState*>(GetHandle())->flags);
        return (state.load() & (UcrtReading | UcrtUpdate)) != 0;
#elif defined(__GLIBC__)
        return ::__freadable(GetHandle()) != 0;
#elif defined(__APPLE__)
        return (GetHandle()->_flags & (__SRD | __SRW)) != 0;
#else
        return true;
#endif
    }

    bool OpenForWriting() {
#ifdef _WIN32
        constexpr long UcrtWriting = 0x0002;
        constexpr long UcrtUpdate = 0x0004;
        std::atomic_ref<long> state(reinterpret_cast<UcrtStreamState*>(GetHandle())->flags);
        return (state.load() & (UcrtWriting | UcrtUpdate)) != 0;
#elif defined(__GLIBC__)
        return ::__fwritable(GetHandle()) != 0;
#elif defined(__APPLE__)
        return (GetHandle()->_flags & (__SWR | __SRW)) != 0;
#else
        return true;
#endif
    }

    bool SwitchToReadingUnlocked() {
        if (archivedDirectory) {
            guestError = true;
            SyncUnlockedStatus();
            errno = EISDIR;
            return false;
        }
#ifdef _WIN32
        constexpr long UcrtReading = 0x0001;
        constexpr long UcrtWriting = 0x0002;
        constexpr long UcrtUpdate = 0x0004;
        auto* native = GetHandle();
        std::atomic_ref<long> state(reinterpret_cast<UcrtStreamState*>(native)->flags);
        if ((state.load() & (UcrtReading | UcrtUpdate)) == 0) {
            guestError = true;
            SyncUnlockedStatus();
            return false;
        }
        if ((state.load() & (UcrtReading | UcrtUpdate)) != UcrtUpdate) return true;
        const bool switched = (state.load() & UcrtWriting) == 0 || ::_fflush_nolock(native) == 0;
        if (switched) {
            state.fetch_and(~UcrtWriting);
            state.fetch_or(UcrtReading);
        }
        SyncUnlockedStatus();
        return switched;
#elif defined(__GLIBC__)
        auto* native = GetHandle();
        if (!::__freadable(native)) {
            guestError = true;
            SyncUnlockedStatus();
            return false;
        }
        if (!::__fwriting(native)) return true;
        const bool switched = ::_IO_switch_to_get_mode(native) == 0;
        ClearPositioned();
        SyncUnlockedStatus();
        return switched;
#elif defined(__APPLE__)
        if (!OpenForReading()) {
            guestError = true;
            SyncUnlockedStatus();
            return false;
        }
        return true;
#else
        return true;
#endif
    }

    bool SwitchToWriting() {
        const NativeStreamLock lock(GetHandle());
        return SwitchToWritingUnlocked();
    }

    bool SwitchToWritingUnlocked() {
#ifdef _WIN32
        constexpr long UcrtReading = 0x0001;
        constexpr long UcrtWriting = 0x0002;
        constexpr long UcrtUpdate = 0x0004;
        constexpr long UcrtEndOfFile = 0x0008;
        auto* native = reinterpret_cast<UcrtStreamState*>(GetHandle());
        std::atomic_ref<long> state(native->flags);
        if (randomDevice || (state.load() & (UcrtWriting | UcrtUpdate)) == 0) {
            guestError = true;
            SyncUnlockedStatus();
            return false;
        }
        if ((state.load() & (UcrtReading | UcrtUpdate)) != (UcrtReading | UcrtUpdate)) return true;
        native->count = 0;
        native->pointer = native->base;
        state.fetch_and(~(UcrtReading | UcrtEndOfFile));
        SyncUnlockedStatus();
        return true;
#else
        if (!randomDevice && OpenForWriting()) {
#ifdef __GLIBC__
            auto* native = GetHandle();
            if (!::__fwriting(native)) {
                if (!PositionedSinceReadUnlocked(native)) {
                    ClearPositioned();
                    if ((native->_flags & 0x100) != 0 || native->_IO_save_base != nullptr) {
                        ::_IO_free_backup_area(native);
                        ClearPushback();
                    }
                    native->_IO_read_ptr = native->_IO_read_end;
                }
                native->_flags &= ~_IO_EOF_SEEN;
                RefreshUnlockedStatus();
            } else {
                ClearPositioned();
            }
#endif
            return true;
        }
        guestError = true;
        SyncUnlockedStatus();
        return false;
#endif
    }

    int PushBack(int value) {
#ifdef _WIN32
        auto* native = GetHandle();
        const NativeStreamLock lock(native);
        if (value != EOF) {
            MakePushbackRoomUnlocked();
            bufferHoldsPushback = true;
        }
        return ::_ungetc_nolock(value, native);
#else
        return std::ungetc(value, GetHandle());
#endif
    }

#ifdef _WIN32
    void DropPushbackBuffer() {
        if (!bufferHoldsPushback || !IsRegularFile()) return;
        bufferHoldsPushback = false;
        auto* state = reinterpret_cast<UcrtStreamState*>(GetHandle());
        state->pointer = state->base;
        state->count = 0;
    }

    bool HasUnreadInput() const {
        constexpr long UcrtWriting = 0x0002;
        auto* state = reinterpret_cast<UcrtStreamState*>(GetHandle());
        return (std::atomic_ref<long>(state->flags).load() & UcrtWriting) == 0 && state->count > 0;
    }

    void ClearEndOfFile() {
        constexpr long UcrtEndOfFile = 0x0008;
        std::atomic_ref<long>(reinterpret_cast<UcrtStreamState*>(GetHandle())->flags).fetch_and(~UcrtEndOfFile);
        SyncStatus();
    }
#endif

    void KeepDirectoryReadError(bool failed) {
        if (failed && directory && (__atomic_load_n(&_guest.flags, __ATOMIC_RELAXED) & 0x40) != 0) errno = 21;
    }

    void SetError() {
        guestError = true;
        RefreshStatus();
    }

    void ClearError() {
        auto* h = LoadHandleAtomic_nid_no_patch();
        if (!h) return;
        std::clearerr(h);
        guestError = false;
        RefreshStatus();
    }

    bool HasLowSurrogate() const { return lowSurrogate != 0; }

    char16_t TakeLowSurrogate() {
        if (pushedBack != 0) return 0;
        return std::exchange(lowSurrogate, char16_t{0});
    }

    void SetLowSurrogate(char16_t unit) {
        lowSurrogate = unit;
        pushedBack = 0;
        seekableCache = -1;
    }

    void NotePushback() {
        if (lowSurrogate != 0) ++pushedBack;
    }

    void DiscardPushback() {
        ClearPushback();
        pushedBack = 0;
    }

    void NoteWideRead() {
        if (pushedBack != 0) --pushedBack;
    }

    int CloseNativeUnderGate_nid_no_patch() {
        auto* native = LoadHandleAtomic_nid_no_patch();
        if (!native) { errno = 9; return -1; }
#ifdef _WIN32
        const int descriptor = ::_fileno(native);
        GuestFileLockForget_nid_no_patch(descriptor);
        if (std::exchange(directory, false)) ForgetDirectoryStream_nid_no_patch(descriptor);
        const ClosingDescriptor closing(native, descriptor);
#else
        const ClosingDescriptor closing(native, ::fileno(native));
#endif
#ifdef _WIN32
        ::_lock_file(native);
        ReleasePushbackBuffer(native);
        ::_unlock_file(native);
#endif
        ClearPushbackFor(native);
#ifdef __GLIBC__
        ClearPositioned();
#endif
        StoreHandleAtomic_nid_no_patch(nullptr);
        _guest.flags = 0;
        _guest.descriptor = -1;
        _orientation.store(0, std::memory_order_relaxed);
        lowSurrogate = 0;
        pushedBack = 0;
        seekableCache = -1;
        DetachFileStreamAliasesForNative_nid_no_patch(this, native);
        return CloseNativeReleasingExplicitLocks_nid_no_patch(native);
    }

    int Close() {
        auto gate = PinFileStreamIfValid_nid_no_patch(this);
        if (!gate) { errno = 9; return -1; }
        struct PinGuard {
            FileStream* stream;
            ~PinGuard() { UnpinFileStream_nid_no_patch(stream); }
        } pinGuard{this};
        std::lock_guard<std::recursive_mutex> gateLock(*gate);
        if (!LoadHandleAtomic_nid_no_patch()) { errno = 9; return -1; }
        return CloseNativeUnderGate_nid_no_patch();
    }
};
static_assert(std::is_standard_layout_v<FileStream>);

inline std::FILE* GetStreamHandle(FileStream* stream) {
    if (!stream) throw std::runtime_error("FileStream: null stream");
    return stream->GetHandle();
}

inline std::FILE* GetNativeStream(FileStream* stream) {
    auto* handle = GetStreamHandle(stream);
    if (stream->IsRandomDevice()) throw std::runtime_error("FileStream: this function is not implemented on a /dev/random or /dev/urandom stream");
    return handle;
}

class FileStreamLease_nid_no_patch {
    FileStream* _stream;
    std::shared_ptr<std::recursive_mutex> _gate;
public:
    FileStreamLease_nid_no_patch(FileStream* stream, std::shared_ptr<std::recursive_mutex> gate)
        : _stream(stream), _gate(std::move(gate)) {}
    FileStreamLease_nid_no_patch(const FileStreamLease_nid_no_patch&) = delete;
    FileStreamLease_nid_no_patch& operator=(const FileStreamLease_nid_no_patch&) = delete;
    FileStreamLease_nid_no_patch(FileStreamLease_nid_no_patch&& other) noexcept
        : _stream(other._stream), _gate(std::move(other._gate)) { other._stream = nullptr; }
    FileStreamLease_nid_no_patch& operator=(FileStreamLease_nid_no_patch&&) = delete;
    ~FileStreamLease_nid_no_patch() {
        if (_stream) UnpinFileStream_nid_no_patch(_stream);
    }
    FileStream* Stream() const { return _stream; }
    const std::shared_ptr<std::recursive_mutex>& Gate() const { return _gate; }
    bool Valid() const { return _stream != nullptr && _gate != nullptr; }
};

inline FileStreamLease_nid_no_patch AcquireFileStreamLease_nid_no_patch(FileStream* stream, bool allowRetiredStatic = false) {
    auto gate = PinFileStreamIfValid_nid_no_patch(stream, allowRetiredStatic);
    FileStream* const pinned = gate ? stream : nullptr;
    return FileStreamLease_nid_no_patch(pinned, std::move(gate));
}

class FileStreamOperation_nid_no_patch {
    FileStreamLease_nid_no_patch _lease;
    std::unique_lock<std::recursive_mutex> _lock;
public:
    explicit FileStreamOperation_nid_no_patch(FileStream* stream)
        : _lease(AcquireFileStreamLease_nid_no_patch(stream, true)) {
        if (_lease.Valid()) _lock = std::unique_lock<std::recursive_mutex>(*_lease.Gate());
    }
    FileStreamOperation_nid_no_patch(const FileStreamOperation_nid_no_patch&) = delete;
    FileStreamOperation_nid_no_patch& operator=(const FileStreamOperation_nid_no_patch&) = delete;
    bool Valid() const { return _lease.Valid(); }
    bool Open() const { return Valid() && _lease.Stream()->IsOpen(); }
    void Require(const char* function) const {
        if (!Valid()) throw std::runtime_error(std::string(function) + ": null or closed stream");
    }
};

extern "C" std::int64_t LibcFilePosition_nid_no_patch(FileStream* stream, std::int64_t* position);
extern "C" int LibcSetFilePosition_nid_no_patch(FileStream* stream, const std::int64_t* position, std::int64_t offset, int way);

extern "C" {
extern FileStream* __stdinp_nid_postfix;
extern FileStream _Stdout_nid_postfix;
extern FileStream _Stderr_nid_postfix;
}

#endif

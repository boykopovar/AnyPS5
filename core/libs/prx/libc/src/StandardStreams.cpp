#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include "prx/libc/include/HostStandardStreams.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef _WIN32
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
#endif

namespace {
#ifdef _WIN32
constexpr std::intptr_t NoStreamHandle = -2;

std::intptr_t StandardHandle(int descriptor) {
    const auto previous = _set_thread_local_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {});
    const std::intptr_t handle = ::_get_osfhandle(descriptor);
    _set_thread_local_invalid_parameter_handler(previous);
    return handle;
}

}

extern "C" void PrepareStandardStreams_nid_no_patch() {
    static const bool ready = [] {
        const int savedErrno = errno;
        for (int descriptor = 0; descriptor <= 2; ++descriptor) {
            const std::intptr_t handle = StandardHandle(descriptor);
            if (handle != -1 && handle != NoStreamHandle && handle != 0) continue;
            auto* const stream = __acrt_iob_func(descriptor);
            const int existing = ::_fileno(stream);
            if (existing >= 0) {
                const std::intptr_t existingHandle = StandardHandle(existing);
                if (existingHandle != -1 && existingHandle != NoStreamHandle) {
                    if (::_dup2(existing, descriptor) != 0)
                        throw std::runtime_error("cannot restore a standard descriptor from its stream");
                    continue;
                }
            }
            const int opened = ::_open("NUL", (descriptor == 0 ? _O_RDONLY : _O_WRONLY) | _O_BINARY);
            if (opened < 0) throw std::runtime_error("cannot open NUL for a missing standard descriptor");
            if (opened > descriptor) {
                const int moved = ::_dup2(opened, descriptor);
                ::_close(opened);
                if (moved != 0) throw std::runtime_error("cannot restore a missing standard descriptor");
            }
            if (::_fileno(stream) != descriptor && ::_close(descriptor) != 0)
                throw std::runtime_error("cannot release a restored standard descriptor");
            if (::_wfreopen(L"NUL", descriptor == 0 ? L"rb" : L"wb", stream) != stream || ::_fileno(stream) != descriptor)
                throw std::runtime_error("cannot attach a standard stream to its NUL descriptor");
        }
        errno = savedErrno;
        return true;
    }();
    static_cast<void>(ready);
}

namespace {
#else
const bool standardDescriptorsOpen = [] {
    const int savedErrno = errno;
    for (int descriptor = 0; descriptor <= 2; ++descriptor) {
        if (::fcntl(descriptor, F_GETFD) != -1 || errno != EBADF) continue;
        const int opened = ::open("/dev/null", descriptor == 0 ? O_RDONLY : O_WRONLY);
        if (opened > descriptor) {
            ::dup2(opened, descriptor);
            ::close(opened);
        }
    }
    errno = savedErrno;
    return true;
}();
#endif
FileStream input{stdin};
}
extern "C" {

FileStream* __stdinp_nid_postfix = &input;
FileStream* __stdoutp_nid_postfix = &_Stdout_nid_postfix;
FileStream* __stderrp_nid_postfix = &_Stderr_nid_postfix;
int __isthreaded_nid_postfix = 1;
int _thread_autoinit_dummy_decl_nid_postfix = 0;
#if defined(__EMSCRIPTEN__) || defined(_MSC_VER)
int _thread_autoinit_dummy_decl_stub_nid_postfix = 0;
#elif defined(__APPLE__)
__asm__(".globl \"__thread_autoinit_dummy_decl_stub_nid_postfix\"\n\t"
        ".set \"__thread_autoinit_dummy_decl_stub_nid_postfix\", __thread_autoinit_dummy_decl_nid_postfix");
#else
__asm__(".globl \"_thread_autoinit_dummy_decl_stub_nid_postfix\"\n\t"
        ".set \"_thread_autoinit_dummy_decl_stub_nid_postfix\", _thread_autoinit_dummy_decl_nid_postfix");
#endif

int APS5_VABI fwide_nid_postfix(FileStream* stream, int mode) {
    const FileStreamOperation_nid_no_patch operation(stream);
    operation.Require(__func__);
    return stream->Orientation(mode);
}

static int GetCharacter(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    if (stream && stream->IsRandomDevice()) {
        stream->Orientation(-1);
        unsigned char byte = 0;
        HostEntropy_nid_no_patch(&byte, 1);
        stream->SyncStatus();
        return byte;
    }
    auto* native = GetNativeStream(stream);
    stream->Orientation(-1);
    const int previousError = errno;
    errno = 0;
    if (!stream->ReadyToRead()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return -1; }
    const int result = std::fgetc(native);
    const int nativeError = errno;
    stream->SyncStatus();
    if (nativeError != 0) errno = GuestErrnoFromHost_nid_no_patch(nativeError);
    else errno = previousError;
    stream->KeepDirectoryReadError(result == -1);
    return result;
}
int APS5_VABI fgetc_nid_no_patch(FileStream* stream) { return GetCharacter(stream); }

int APS5_VABI fgetc_nid_postfix(FileStream* stream) {
    return fgetc_nid_no_patch(stream);
}
std::int32_t APS5_VABI fgetwc_nid_postfix(FileStream* stream) {
    if (stream == nullptr) GuestFault_nid_no_patch(__func__);
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Valid()) { errno = 9; return -1; }
    static_cast<void>(GetNativeStream(stream));
    stream->Orientation(1);
    if (const char16_t low = stream->TakeLowSurrogate(); low != 0) return low;
    stream->NoteWideRead();
    const auto invalid = [stream] {
        errno = 86;
        stream->SetError();
        return -1;
    };
    const int first = GetCharacter(stream);
    if (first == -1) return -1;
    const unsigned char lead = static_cast<unsigned char>(first);
    if (lead < 0x80) return lead;
    const std::size_t extra = lead >= 0xf8 ? 0 : lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : lead >= 0xc0 ? 1 : 0;
    if (extra == 0) return invalid();
    std::uint32_t code = extra == 3 ? (lead & 0x07) : extra == 2 ? (lead & 0x0f) : (lead & 0x1f);
    for (std::size_t index = 0; index < extra; ++index) {
        const int next = GetCharacter(stream);
        if (next == -1 || (static_cast<unsigned char>(next) & 0xc0) != 0x80) return invalid();
        code = (code << 6) | (static_cast<unsigned char>(next) & 0x3f);
    }
    constexpr std::uint32_t smallest[] = {0, 0x80, 0x800, 0x10000};
    if (code < smallest[extra] || code > 0x10ffff) return invalid();
    if (code < 0x10000) return static_cast<std::int32_t>(code);
    code -= 0x10000;
    stream->SetLowSurrogate(static_cast<char16_t>(0xdc00 | (code & 0x3ff)));
    return static_cast<std::int32_t>(0xd800 | (code >> 10));
}

std::int32_t APS5_VABI ungetwc_nid_postfix(std::int32_t value, FileStream* stream) {
    if (stream == nullptr) GuestFault_nid_no_patch(__func__);
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    stream->Orientation(1);
    if (value == -1) return -1;
    if (value < 0 || value > 0xffff) {
        errno = 86;
        stream->SetError();
        return -1;
    }
    static_cast<void>(GetNativeStream(stream));
    if (!stream->OpenForReading()) return -1;
    const int previousError = errno;
    errno = 0;
    if (!stream->SwitchToReading()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return -1; }
    errno = previousError;
    const char16_t low = value >= 0xd800 && value < 0xdc00 ? stream->TakeLowSurrogate() : 0;
    const std::uint32_t code = low != 0 ? 0x10000 + ((static_cast<std::uint32_t>(value) & 0x3ff) << 10) + (low & 0x3ffu) : static_cast<std::uint32_t>(value);
    unsigned char bytes[4];
    std::size_t count = 0;
    if (code < 0x80) {
        bytes[count++] = static_cast<unsigned char>(code);
    } else if (code < 0x800) {
        bytes[count++] = static_cast<unsigned char>(0xc0 | (code >> 6));
        bytes[count++] = static_cast<unsigned char>(0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
        bytes[count++] = static_cast<unsigned char>(0xe0 | (code >> 12));
        bytes[count++] = static_cast<unsigned char>(0x80 | ((code >> 6) & 0x3f));
        bytes[count++] = static_cast<unsigned char>(0x80 | (code & 0x3f));
    } else {
        bytes[count++] = static_cast<unsigned char>(0xf0 | (code >> 18));
        bytes[count++] = static_cast<unsigned char>(0x80 | ((code >> 12) & 0x3f));
        bytes[count++] = static_cast<unsigned char>(0x80 | ((code >> 6) & 0x3f));
        bytes[count++] = static_cast<unsigned char>(0x80 | (code & 0x3f));
    }
    const std::size_t total = count;
    int result = 0;
    while (count != 0 && result != -1) result = stream->PushBack(bytes[--count]);
    stream->RefreshStatus();
    if (stream->IsRegularFile()) {
        const std::size_t first = result == -1 ? count + 1 : count;
        for (std::size_t index = total; index > first; --index) stream->NotePushedBackByte(static_cast<char>(bytes[index - 1]));
    }
    if (result == -1) {
        if (low != 0 && count + 1 == total) stream->SetLowSurrogate(low);
        return -1;
    }
    stream->NotePushback();
    return value;
}
int APS5_VABI getc_nid_postfix(FileStream* stream) { return fgetc_nid_postfix(stream); }
int APS5_VABI getc_unlocked_nid_postfix(FileStream* stream) {
    if (stream && !stream->IsOpen()) { errno = 9; return -1; }
    if (stream && stream->IsRandomDevice()) {
        stream->Orientation(-1);
        unsigned char byte = 0;
        HostEntropy_nid_no_patch(&byte, 1);
        stream->SyncUnlockedStatus();
        return byte;
    }
    auto* native = GetNativeStream(stream);
    stream->Orientation(-1);
    const int previousError = errno;
    errno = 0;
    if (!stream->ReadyToReadUnlocked()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return -1; }
#ifdef _WIN32
    const int result = _fgetc_nolock(native);
#else
    const int result = getc_unlocked(native);
#endif
    const int nativeError = errno;
    stream->SyncUnlockedStatus();
    if (nativeError != 0) errno = GuestErrnoFromHost_nid_no_patch(nativeError);
    else errno = previousError;
    stream->KeepDirectoryReadError(result == -1);
    return result;
}
int APS5_VABI __srget_nid_postfix(FileStream* stream) { return fgetc_nid_postfix(stream); }
int APS5_VABI getchar_nid_postfix() { return fgetc_nid_postfix(__stdinp_nid_postfix); }
char* APS5_VABI gets_nid_postfix(char* buffer) {
    if (buffer == nullptr) throw std::invalid_argument("gets: null buffer");
    auto* stream = __stdinp_nid_postfix;
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return nullptr; }
    static_cast<void>(GetNativeStream(stream));
    flockfile_nid_postfix(stream);

    struct Unlock {
        FileStream* stream;
        ~Unlock() { funlockfile_nid_postfix(stream); }
    } unlock{stream};
    char* cursor = buffer;
    for (;;) {
        const int value = GetCharacter(stream);
        if (value == EOF) {
            if (cursor == buffer) return nullptr;
            *cursor = 0;
            return buffer;
        }
        if (value == '\n') {
            *cursor = 0;
            return buffer;
        }
        *cursor++ = static_cast<char>(value);
    }
}
std::int64_t APS5_VABI getdelim_nid_postfix(char** lineptr, std::size_t* n, int delimiter, FileStream* stream) {
    if (lineptr == nullptr || n == nullptr || stream == nullptr) { errno = 22; return -1; }
    char* buffer = nullptr;
    std::size_t capacity = 0;
    if (!GuestCopyIn_nid_no_patch(&buffer, lineptr, sizeof(buffer)) || !GuestCopyIn_nid_no_patch(&capacity, n, sizeof(capacity))) { errno = 14; return -1; }
    if (capacity == 0) buffer = nullptr;
    const FileStreamOperation_nid_no_patch operation(stream);
    if (!operation.Open()) { errno = 9; return -1; }
    static_cast<void>(GetNativeStream(stream));
    flockfile_nid_postfix(stream);

    struct Unlock {
        FileStream* stream;
        ~Unlock() { funlockfile_nid_postfix(stream); }
    } unlock{stream};
    const bool failedBefore = ferror_nid_postfix(stream) != 0;
    const auto stop = static_cast<unsigned char>(delimiter);
    std::string line;
    try {
        for (;;) {
            const int value = fgetc_nid_postfix(stream);
            if (value == EOF) break;
            line.push_back(static_cast<char>(value));
            if (static_cast<unsigned char>(value) == stop) break;
        }
    } catch (const std::bad_alloc&) {
        errno = 12;
        return -1;
    }
    if (ferror_nid_postfix(stream) != 0 && !failedBefore) return -1;
    if (line.empty()) {
        if (buffer == nullptr) {
            auto* created = static_cast<char*>(realloc_nid_postfix(nullptr, 1));
            if (created == nullptr) { errno = 12; return -1; }
            const std::size_t one = 1;
            if (!GuestCopyOut_nid_no_patch(n, &one, sizeof(one))) {
                free_nid_postfix(created);
                errno = 14;
                return -1;
            }
            if (!GuestCopyOut_nid_no_patch(lineptr, &created, sizeof(created))) {
                GuestCopyOut_nid_no_patch(n, &capacity, sizeof(capacity));
                free_nid_postfix(created);
                errno = 14;
                return -1;
            }
            buffer = created;
        }
        if (!GuestCopyOut_nid_no_patch(buffer, "", 1)) { errno = 14; return -1; }
        return -1;
    }

    const std::size_t needed = line.size() + 1;
    if (buffer != nullptr && capacity >= needed) {
        if (!GuestCopyOut_nid_no_patch(buffer, line.c_str(), needed)) { errno = 14; return -1; }
        return static_cast<std::int64_t>(line.size());
    }
    auto* grown = static_cast<char*>(realloc_nid_postfix(nullptr, needed));
    if (grown == nullptr) { errno = 12; return -1; }
    if (!GuestCopyOut_nid_no_patch(grown, line.c_str(), needed)) {
        free_nid_postfix(grown);
        errno = 14;
        return -1;
    }
    if (!GuestCopyOut_nid_no_patch(n, &needed, sizeof(needed))) {
        free_nid_postfix(grown);
        errno = 14;
        return -1;
    }
    if (!GuestCopyOut_nid_no_patch(lineptr, &grown, sizeof(grown))) {
        GuestCopyOut_nid_no_patch(n, &capacity, sizeof(capacity));
        free_nid_postfix(grown);
        errno = 14;
        return -1;
    }
    if (buffer != nullptr) free_nid_postfix(buffer);
    return static_cast<std::int64_t>(line.size());
}
std::int64_t APS5_VABI getline_nid_postfix(char** lineptr, std::size_t* n, FileStream* stream) {
    return getdelim_nid_postfix(lineptr, n, '\n', stream);
}
std::int32_t APS5_VABI getwc_nid_postfix(FileStream* stream) { return fgetwc_nid_postfix(stream); }
std::int32_t APS5_VABI getwchar_nid_postfix() { return fgetwc_nid_postfix(__stdinp_nid_postfix); }
int APS5_VABI getchar_unlocked_nid_postfix() { return getc_unlocked_nid_postfix(__stdinp_nid_postfix); }
int APS5_VABI fputc_nid_no_patch(int value, FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) return -1;
    auto* native = GetStreamHandle(stream);
    stream->Orientation(-1);
    if (!stream->SwitchToWriting()) return -1;
    const bool writable = stream->OpenForWriting();
    const int previousError = errno;
    errno = 0;
    const int result = std::fputc(value, native);
    const int nativeError = errno;
    if (result == EOF) stream->DropFailedUnbufferedWrite();
    stream->SyncStatus();
    errno = nativeError != 0 && writable ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return result;
}

int APS5_VABI fputc_nid_postfix(int value, FileStream* stream) {
    return fputc_nid_no_patch(value, stream);
}
int APS5_VABI putc_nid_postfix(int value, FileStream* stream) { return fputc_nid_postfix(value, stream); }
int APS5_VABI putc_unlocked_nid_postfix(int value, FileStream* stream) {
    if (stream && !stream->IsOpen()) { errno = 9; return -1; }
    auto* native = GetStreamHandle(stream);
    if (!stream->SwitchToWritingUnlocked()) return -1;
    const bool writable = stream->OpenForWriting();
    const int previousError = errno;
    errno = 0;
#ifdef _WIN32
    const int result = _fputc_nolock(value, native);
#else
    const int result = putc_unlocked(value, native);
#endif
    const int nativeError = errno;
    if (result == EOF) stream->DropFailedUnbufferedWrite();
    stream->SyncUnlockedStatus();
    stream->Orientation(-1);
    errno = nativeError != 0 && writable ? GuestErrnoFromHost_nid_no_patch(nativeError) : previousError;
    return result;
}
int APS5_VABI __swbuf_nid_postfix(int value, FileStream* stream) { return fputc_nid_postfix(value, stream); }
int APS5_VABI putchar_nid_no_patch(int value) { return fputc_nid_postfix(value, __stdoutp_nid_postfix); }

int APS5_VABI putchar_nid_postfix(int value) {
    return putchar_nid_no_patch(value);
}
int APS5_VABI putchar_unlocked_nid_postfix(int value) { return putc_unlocked_nid_postfix(value, __stdoutp_nid_postfix); }
int APS5_VABI ungetc_nid_no_patch(int value, FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    if (value != EOF && stream && !stream->OpenForReading()) return -1;
    static_cast<void>(GetNativeStream(stream));
    stream->Orientation(-1);
    if (value != EOF) {
        const int previousError = errno;
        errno = 0;
        if (!stream->SwitchToReading()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return -1; }
        errno = previousError;
    }
    const int result = stream->PushBack(value);
    stream->RefreshStatus();
    if (result != EOF && stream->IsRegularFile()) stream->NotePushedBackByte(static_cast<char>(result));
    return result;
}

int APS5_VABI ungetc_nid_postfix(int value, FileStream* stream) {
    return ungetc_nid_no_patch(value, stream);
}
char* APS5_VABI fgets_nid_no_patch(char* buffer, int size, FileStream* stream) {
    if (size < 2) return nullptr;
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return nullptr; }
    if (stream) stream->Orientation(-1);
    auto* native = GetNativeStream(stream);
    const int previousError = errno;
    errno = 0;
    if (!stream->ReadyToRead()) { errno = errno != 0 ? GuestErrnoFromHost_nid_no_patch(errno) : previousError; return nullptr; }
    auto* result = std::fgets(buffer, size, native);
    const int nativeError = errno;
    stream->SyncStatus();
    if (nativeError != 0) errno = GuestErrnoFromHost_nid_no_patch(nativeError);
    else errno = previousError;
    stream->KeepDirectoryReadError(result == nullptr);
    return result;
}

char* APS5_VABI fgets_nid_postfix(char* buffer, int size, FileStream* stream) {
    return fgets_nid_no_patch(buffer, size, stream);
}
int APS5_VABI feof_nid_no_patch(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    operation.Require("feof_nid_postfix");
    stream->RefreshStatus();
    return (stream->GuestState().flags & 0x20) != 0;
}

int APS5_VABI feof_nid_postfix(FileStream* stream) {
    return feof_nid_no_patch(stream);
}
int APS5_VABI ferror_nid_no_patch(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    operation.Require("ferror_nid_postfix");
    stream->RefreshStatus();
    return (stream->GuestState().flags & 0x40) != 0;
}

int APS5_VABI ferror_nid_postfix(FileStream* stream) {
    return ferror_nid_no_patch(stream);
}

int APS5_VABI feof_unlocked_nid_postfix(FileStream* stream) {
    stream->RefreshUnlockedStatus();
    return (stream->GuestState().flags & 0x20) != 0;
}

int APS5_VABI ferror_unlocked_nid_postfix(FileStream* stream) {
    stream->RefreshUnlockedStatus();
    return (stream->GuestState().flags & 0x40) != 0;
}
void APS5_VABI clearerr_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    operation.Require(__func__);
    stream->ClearError();
}
static int StreamDescriptor(FileStream* stream) {
    if (stream && !stream->IsOpen()) { errno = 9; return -1; }
#ifdef _WIN32
    const int descriptor = _fileno(GetNativeStream(stream));
#else
    const int descriptor = ::fileno(GetNativeStream(stream));
#endif
    stream->GuestState().descriptor = static_cast<std::int16_t>(descriptor);
    return descriptor;
}
int APS5_VABI fileno_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Valid()) { errno = 9; return -1; }
    return StreamDescriptor(stream);
}
void APS5_VABI clearerr_unlocked_nid_postfix(FileStream* stream) {
    stream->ClearError();
}
int APS5_VABI fileno_unlocked_nid_postfix(FileStream* stream) {
    if (stream == nullptr || !stream->IsOpen()) return -1;
    return StreamDescriptor(stream);
}
[[noreturn]] char* APS5_VABI fgetln_nid_postfix(FileStream*, std::size_t*) {
    GuestFault_nid_no_patch(__func__);
}
int APS5_VABI setvbuf_nid_no_patch(FileStream* stream, char* buffer, int mode, std::size_t size) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    if (mode < 0 || mode > 2) return -1;
    const int native = mode == 0 ? _IOFBF : mode == 1 ? _IOLBF : _IONBF;
    if (native != _IONBF && (size & 0x80000000u) != 0) return -1;
    if (native != _IONBF && size == 0) {
        buffer = nullptr;
        size = BUFSIZ;
    }
    auto* handle = GetStreamHandle(stream);
#ifdef _WIN32
    if (handle == __acrt_iob_func(1) && KeepHostStandardOutput_nid_no_patch() < 0) return -1;
    if (handle == __acrt_iob_func(2) && KeepHostStandardError_nid_no_patch() < 0) return -1;
    buffer = nullptr;
    if (native != _IONBF) {
        if (size > 0x7FFFFFFFu) throw std::length_error("setvbuf: buffer size above the host C library's limit");
        if (size < 2) size = 2;
        if (stream->OpenForReading()) size = stream->LargestRead(size);
    }
    ::_lock_file(handle);
    const int result = std::setvbuf(handle, buffer, native, size);
    if (result == 0 && native == _IONBF) reinterpret_cast<UcrtStreamState*>(handle)->bufferSize = 1;
    if (result == 0) stream->SetLineBuffered(native == _IOLBF);
    ::_unlock_file(handle);
#else
    ::flockfile(handle);
#ifdef __GLIBC__
    if (!::__fwriting(handle)) {
        for (auto pending = stream->PushedBackBytes().size(); pending != 0; --pending) ::getc_unlocked(handle);
    }
    ::_IO_free_backup_area(handle);
#endif
    const int result = std::setvbuf(handle, buffer, native, size);
    ::funlockfile(handle);
#endif
    stream->DiscardPushback();
    return result;
}

int APS5_VABI setvbuf_nid_postfix(FileStream* stream, char* buffer, int mode, std::size_t size) {
    return setvbuf_nid_no_patch(stream, buffer, mode, size);
}
void APS5_VABI setbuf_nid_postfix(FileStream* stream, char* buffer) {
    setvbuf_nid_postfix(stream, buffer, buffer ? 0 : 2, buffer ? 1024 : 0);

}
}

struct LibcxxStandardOstream {
    const GuestLocale::StreamDestructors* vtable;
    GuestLocale::LibcxxIosBase ios;
    void* tie;
    int fill;
};

static_assert(offsetof(LibcxxStandardOstream, ios) == 0x08);
static_assert(offsetof(LibcxxStandardOstream, tie) == 0x90);
static_assert(offsetof(LibcxxStandardOstream, fill) == 0x98);
static_assert(sizeof(LibcxxStandardOstream) == 0xa0);

extern "C" const LibcException::TypeRecord libcxxStandardOutputBufferType_nid_no_patch;

namespace {

struct OutputBuffer {
    LibcxxStreambuf base;
    FileStream* file;
};

struct OutputBufferVtable {
    std::ptrdiff_t offsetToTop;
    const LibcException::TypeRecord* type;
    LibcxxStreambufVtable methods;
};

static_assert(offsetof(OutputBuffer, base) == 0);
static_assert(offsetof(OutputBufferVtable, methods) == 0x10);
static_assert(sizeof(OutputBufferVtable) == 0x80);

FileStream* OutputFile(void* self) {
    return reinterpret_cast<OutputBuffer*>(self)->file;
}

void APS5_VABI DeleteOutputBuffer(LibcxxStreambuf* self) {
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI ImbueOutputBuffer(void*, const void* locale) {
    const auto codecvt = [](const GuestLocale::LibcxxLocale* source) {
        return _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(source, &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix);
    };
    if (codecvt(static_cast<const GuestLocale::LibcxxLocale*>(locale)) != codecvt(_ZNSt3__16locale7classicEv_nid_postfix()))
        NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI SyncOutputBuffer(void* self) {
    return fflush_nid_postfix(OutputFile(self));
}

std::int64_t APS5_VABI WriteOutputBuffer(LibcxxStreambuf* self, const char* source, std::int64_t size) {
    if (size <= 0) return 0;
    return static_cast<std::int64_t>(fwrite_nid_postfix(source, 1, static_cast<std::size_t>(size), OutputFile(self)));
}

int APS5_VABI OverflowOutputBuffer(void* self, int value) {
    if (value == EOF) return 0;
    return fputc_nid_postfix(static_cast<unsigned char>(value), OutputFile(self));
}

constinit const OutputBufferVtable outputVtable {
    0,
    &libcxxStandardOutputBufferType_nid_no_patch,
    {
        .destroy = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix,
        .deleteObject = DeleteOutputBuffer,
        .imbue = ImbueOutputBuffer,
        .setbuf = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix,
        .seekoff = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix,
        .seekpos = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix,
        .sync = SyncOutputBuffer,
        .showmanyc = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv_nid_postfix,
        .xsgetn = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix,
        .underflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix,
        .uflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix,
        .pbackfail = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix,
        .xsputn = WriteOutputBuffer,
        .overflow = OverflowOutputBuffer,
    },
};

constinit OutputBuffer coutBuffer {{&outputVtable.methods, {}, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}, &_Stdout_nid_postfix};
constinit OutputBuffer cerrBuffer {{&outputVtable.methods, {}, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}, &_Stderr_nid_postfix};

constexpr const auto& ostreamVtable = _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;

}

extern "C" {

constinit LibcxxStandardOstream _ZNSt3__14coutE_nid_postfix {
    &ostreamVtable.primary.destructors, {.vtable = &ostreamVtable.secondary.destructors}, nullptr, -1,
};

constinit LibcxxStandardOstream _ZNSt3__14cerrE_nid_postfix {
    &ostreamVtable.primary.destructors, {.vtable = &ostreamVtable.secondary.destructors}, &_ZNSt3__14coutE_nid_postfix, -1,
};

}

namespace {

const bool standardOutputInitialized = [] {
    _ZNSt3__16localeC1Ev_nid_postfix(&coutBuffer.base.locale);
    _ZNSt3__16localeC1Ev_nid_postfix(&cerrBuffer.base.locale);
    constexpr std::uint32_t SkipWhitespace = 0x1000;
    constexpr std::uint32_t Decimal = 0x2;
    constexpr std::uint32_t Unitbuf = 0x2000;
    auto& out = _ZNSt3__14coutE_nid_postfix.ios;
    auto& err = _ZNSt3__14cerrE_nid_postfix.ios;
    out.flags = SkipWhitespace | Decimal;
    err.flags = out.flags | Unitbuf;
    out.precision = err.precision = 6;
    out.buffer = &coutBuffer.base;
    err.buffer = &cerrBuffer.base;
    _ZNSt3__16localeC1Ev_nid_postfix(&out.locale);
    _ZNSt3__16localeC1Ev_nid_postfix(&err.locale);
    return true;
}();

}

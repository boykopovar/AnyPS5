#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstdio>
#include <string>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#if defined(__linux__)
#include <stdio_ext.h>
#endif

namespace {

class LockedStream {
    FileStream* stream;

public:
    explicit LockedStream(FileStream* value) : stream(value) { flockfile_nid_postfix(stream); }
    ~LockedStream() { funlockfile_nid_postfix(stream); }
};

std::int64_t DescriptorPosition(std::FILE* native) {
#ifdef _WIN32
    return ::_telli64(::_fileno(native));
#else
    return ::lseek(::fileno(native), 0, SEEK_CUR);
#endif
}

bool SeekDescriptor(std::FILE* native, std::int64_t position) {
#ifdef _WIN32
    return ::_lseeki64(::_fileno(native), position, SEEK_SET) >= 0;
#else
    return ::fseeko(native, static_cast<off_t>(position), SEEK_SET) == 0;
#endif
}

}

extern "C" int APS5_VABI fpurge_nid_postfix(FileStream* stream) {
    const FileStreamOperation_nid_no_patch operation(stream);
    if (stream && !operation.Open()) { errno = 9; return -1; }
    auto* native = GetStreamHandle(stream);
    const LockedStream lock(stream);
    std::string kept;
    std::int64_t resume = -1;
    const std::int64_t logical = stream->TellSeekable();
    if (logical >= 0) {
        if (stream->PushbackLive() && !stream->PushedBackBytes().empty()) {
            kept = stream->PushedBackBytes();
            resume = logical + static_cast<std::int64_t>(kept.size());
        } else {
            const std::int64_t descriptor = DescriptorPosition(native);
            if (descriptor >= 0 && logical < descriptor) resume = logical;
        }
    }
#if defined(__linux__)
    if (resume >= 0 && !SeekDescriptor(native, resume)) return -1;
#endif
    stream->ClearPushback();
    bool synchronized = true;
#ifdef _WIN32
    auto* state = reinterpret_cast<UcrtStreamState*>(native);
    state->pointer = state->base;
    state->count = 0;
#elif defined(__linux__)
    if (resume < 0) ::__fpurge(native);
    else synchronized = std::fflush(native) == 0;
#else
    if (::fpurge(native) != 0) return -1;
#endif
    const int syncError = errno;
    std::size_t restored = 0;
    if (resume >= 0 && synchronized) {
#if !defined(__linux__)
        SeekDescriptor(native, resume);
#endif
        for (const char byte : kept) {
            if (stream->PushBack(static_cast<unsigned char>(byte)) == EOF) break;
            ++restored;
        }
    }
    const bool complete = synchronized && restored == kept.size();
    const int restoreError = synchronized ? errno : syncError;
    kept.resize(restored);
    stream->GuestState().position = stream->GuestState().buffer;
    stream->SyncUnlockedStatus();
    for (const char byte : kept) stream->NotePushedBackByte(byte, stream->PushbackLive());
    if (!complete) errno = restoreError;
    return complete ? 0 : -1;
}

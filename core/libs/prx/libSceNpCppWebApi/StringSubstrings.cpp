#include "prx/libSceNpCppWebApi/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace {

constexpr int StringOutOfMemory = static_cast<int>(0x80553504);
constexpr int StringPositionError = static_cast<int>(0x8055351a);
constexpr int StringLengthError = static_cast<int>(0x8055351c);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::size_t HostPageSize() {
    static const std::size_t pageSize = [] {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : std::size_t{4096};
#elif !defined(__EMSCRIPTEN__)
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<std::size_t>(size) : std::size_t{4096};
#else
        return std::size_t{4096};
#endif
    }();
    return pageSize;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template <typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyInCString(const char* source, std::string& out) {
    out.clear();
    if (!source) return true;
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    const std::size_t pageSize = HostPageSize();
    std::array<char, 4096> chunk{};
    std::size_t offset = 0;
    while (true) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t pageRemaining = pageSize - (current % pageSize);
        const std::size_t toRead = std::min(pageRemaining, chunk.size());
        if (!CopyInBytes(chunk.data(), reinterpret_cast<const void*>(current), toRead)) return false;
        if (const void* terminator = std::memchr(chunk.data(), '\0', toRead)) {
            out.append(chunk.data(), static_cast<const char*>(terminator) - chunk.data());
            return true;
        }
        out.append(chunk.data(), toRead);
        if (offset > std::numeric_limits<std::size_t>::max() - toRead) return false;
        offset += toRead;
    }
}

}

extern "C" {

std::size_t _ZN3sce2Np9CppWebApi6Common6String4nposE = std::string_view::npos;

std::size_t APS5_VABI _ZNK3sce2Np9CppWebApi6Common6String4findERKS3_(const CommonString* self, const CommonString* needle) {
    return _ZNK3sce2Np9CppWebApi6Common6String4findERKS3_m(self, needle, 0);
}

std::size_t APS5_VABI _ZNK3sce2Np9CppWebApi6Common6String4findERKS3_m(const CommonString* self, const CommonString* needle, std::size_t position) {
    CommonString selfState{};
    CommonString needleState{};
    if (!self || !CopyIn(self, selfState) || !needle || !CopyIn(needle, needleState))
        throw std::invalid_argument("Common::String::find requires readable string objects");
    std::string source;
    std::string target;
    if (!CopyInCString(selfState.buffer, source) || !CopyInCString(needleState.buffer, target))
        throw std::invalid_argument("Common::String::find requires readable string buffers");
    const auto found = source.find(target, position);
    return found == std::string::npos ? _ZN3sce2Np9CppWebApi6Common6String4nposE : found;
}

int APS5_VABI _ZN3sce2Np9CppWebApi6Common6String7replaceEmmRS3_(CommonString* self, std::size_t position, std::size_t count, CommonString* replacement) {
    CommonString selfState{};
    CommonString replacementState{};
    if (!self || !CopyIn(self, selfState) || !Writable(self, sizeof(*self)) ||
        !replacement || !CopyIn(replacement, replacementState))
        throw std::invalid_argument("Common::String::replace requires valid string objects");
    try {
        std::string source;
        if (!CopyInCString(selfState.buffer, source))
            throw std::invalid_argument("Common::String::replace requires a readable source buffer");
        if (position > source.size()) return StringPositionError;
        if (!selfState.buffer && !replacementState.buffer) return 0;
        if (!selfState.libContext) return StringOutOfMemory;
        std::uint64_t contextValue = 0;
        if (!CopyIn(selfState.libContext, contextValue))
            throw std::invalid_argument("Common::String::replace requires a readable library context");
        if (!contextValue) return StringOutOfMemory;
        std::string inserted;
        if (!CopyInCString(replacementState.buffer, inserted))
            throw std::invalid_argument("Common::String::replace requires a readable replacement buffer");
        if (selfState.buffer && !Writable(selfState.buffer, source.size() + 1))
            throw std::invalid_argument("Common::String::replace requires a writable source buffer");
        const auto removed = std::min(count, source.size() - position);
        const auto retained = source.size() - removed;
        if (retained == 0) return _ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(self, inserted.c_str());
        if (inserted.size() >= std::numeric_limits<std::size_t>::max() - retained) return StringLengthError;
        std::string result;
        result.reserve(retained + inserted.size());
        result.append(source, 0, position);
        result.append(inserted);
        result.append(source, position + removed, std::string::npos);
        return _ZN3sce2Np9CppWebApi6Common6String8copyFromEPKc(self, result.c_str());
    } catch (const std::length_error&) {
        return StringLengthError;
    } catch (const std::bad_alloc&) {
        return StringOutOfMemory;
    }
}

}

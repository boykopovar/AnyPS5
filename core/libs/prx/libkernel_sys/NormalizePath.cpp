#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>

namespace {

constexpr std::size_t MaxNormalizedLength = 1023;
constexpr std::size_t CopyChunkBytes = 4096;

enum class ReadStatus {
    Ok,
    Unterminated,
    Fault,
};

struct PathNormalizer {
    std::string normalized;
    std::string component;
    int error = 0;

    void FinishComponent(bool last) {
        if (component == "..") {
            const auto slash = normalized.rfind('/');
            if (slash != std::string::npos) normalized.resize(slash);
        } else if (component != "." && (last || !component.empty())) {
            if (normalized.size() + 1 + component.size() > MaxNormalizedLength) {
                error = SCE_KERNEL_ERROR_ENAMETOOLONG;
                return;
            }
            normalized.push_back('/');
            normalized.append(component);
        }
        component.clear();
    }

    void Consume(std::string_view chunk, bool first, bool last) {
        if (error != 0) return;
        if (first) {
            if (!chunk.starts_with('/')) {
                error = SCE_KERNEL_ERROR_EINVAL;
                return;
            }
            chunk.remove_prefix(1);
        }
        while (!chunk.empty()) {
            const auto slash = chunk.find('/');
            const auto part = chunk.substr(0, slash);
            if (component.size() + part.size() >= MaxNormalizedLength) {
                error = SCE_KERNEL_ERROR_ENAMETOOLONG;
                return;
            }
            component.append(part);
            if (slash == std::string_view::npos) break;
            FinishComponent(false);
            if (error != 0) return;
            chunk.remove_prefix(slash + 1);
        }
        if (last) FinishComponent(true);
    }
};

ReadStatus ReadGuestPath(const char* path, std::size_t pathSize, PathNormalizer& result) {
    if (pathSize == 0) return ReadStatus::Unterminated;
    const auto base = reinterpret_cast<std::uintptr_t>(path);
    constexpr auto maxAddress = std::numeric_limits<std::uintptr_t>::max();
    std::size_t offset = 0;
    while (offset < pathSize) {
        if (offset > maxAddress - base) return ReadStatus::Fault;
        const auto address = base + offset;
        const std::size_t pageRemaining = CopyChunkBytes - (address % CopyChunkBytes);
        const std::size_t bytes = std::min(pageRemaining, pathSize - offset);
        char chunk[CopyChunkBytes];
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), bytes)) {
            return ReadStatus::Fault;
        }
        if (const auto* terminator = static_cast<const char*>(std::memchr(chunk, '\0', bytes))) {
            result.Consume({chunk, static_cast<std::size_t>(terminator - chunk)}, offset == 0, true);
            return ReadStatus::Ok;
        }
        result.Consume({chunk, bytes}, offset == 0, false);
        offset += bytes;
    }
    return ReadStatus::Unterminated;
}

}

extern "C" {

int APS5_VABI sceKernelNormalizePath(const char* path, std::size_t pathSize, char* normalizedPath, std::size_t normalizedSize) {
    if (path == nullptr) return SCE_KERNEL_ERROR_EINVAL;

    PathNormalizer input;
    const ReadStatus readStatus = ReadGuestPath(path, pathSize, input);
    if (readStatus == ReadStatus::Fault) GuestFault_nid_no_patch(__func__);
    if (readStatus == ReadStatus::Unterminated) return SCE_KERNEL_ERROR_EINVAL;

    if (normalizedSize < 2 || normalizedPath == nullptr) return SCE_KERNEL_ERROR_EINVAL;

    const auto inputAddress = reinterpret_cast<std::uintptr_t>(path);
    const auto outputAddress = reinterpret_cast<std::uintptr_t>(normalizedPath);
    constexpr auto maxAddress = std::numeric_limits<std::uintptr_t>::max();
    if (pathSize > maxAddress - inputAddress || normalizedSize > maxAddress - outputAddress) {
        return SCE_KERNEL_ERROR_EINVAL;
    }
    const auto inputEnd = inputAddress + pathSize;
    const auto outputEnd = outputAddress + normalizedSize;
    if (inputEnd > outputAddress && outputEnd > inputAddress) {
        return SCE_KERNEL_ERROR_EINVAL;
    }

    if (input.error != 0) return input.error;
    auto& normalized = input.normalized;
    if (normalized.empty()) normalized = "/";
    if (normalized.size() + 1 > normalizedSize) return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestCopyOut_nid_no_patch(normalizedPath, normalized.c_str(), normalized.size() + 1)) {
        GuestFault_nid_no_patch(__func__);
    }
    return 0;
}

}

#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace savedata {

inline bool flush_file(std::FILE* file) {
    if (std::fflush(file) != 0) return false;
#ifdef _WIN32
    return ::FlushFileBuffers(reinterpret_cast<HANDLE>(::_get_osfhandle(::_fileno(file)))) != 0;
#else
    return ::fsync(::fileno(file)) == 0;
#endif
}

template <typename ReplaceOperation>
inline bool replace_file_with(const std::filesystem::path& path, const void* data, std::size_t size,
                              ReplaceOperation&& replace_operation) {
    if (size != 0 && data == nullptr) return false;
    if (path.empty()) return false;
    const auto filename = path.filename();
    if (filename.empty() || filename == "." || filename == "..") return false;
    std::error_code status_error;
    const auto status = std::filesystem::symlink_status(path, status_error);
    if (!status_error && std::filesystem::is_directory(status)) return false;

    const auto parent = path.parent_path();
    std::error_code error;
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
        if (error) {
            return false;
        }
    }

    std::filesystem::path temporary;
    std::FILE* file = nullptr;
    std::random_device random;
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        temporary = path;
        temporary += ".tmp." + std::to_string(random()) + "." + std::to_string(random());
#ifdef _WIN32
        file = _wfopen(temporary.c_str(), L"wbx");
#else
        file = std::fopen(temporary.c_str(), "wbx");
#endif
        if (file) break;
        if (errno != EEXIST) return false;
    }
    if (!file) return false;

    struct Cleanup {
        const std::filesystem::path& path;
        std::FILE*& file;
        bool remove = true;
        ~Cleanup() {
            if (file) std::fclose(file);
            std::error_code ignored;
            if (remove) std::filesystem::remove(path, ignored);
        }
    } cleanup{temporary, file};

    const bool written = (size == 0 || std::fwrite(data, 1, size, file) == size) && flush_file(file);
    const bool closed = std::fclose(file) == 0;
    file = nullptr;
    if (!written || !closed) return false;
    const bool replaced = replace_operation(temporary, path);
    cleanup.remove = !replaced;
    return replaced;
}

#ifdef _WIN32
inline bool try_move_replacing(const std::filesystem::path& source, const std::filesystem::path& destination) {
    constexpr DWORD move_flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    if (::MoveFileExW(source.c_str(), destination.c_str(), move_flags) != 0) {
        return true;
    }
    const DWORD move_error = ::GetLastError();
    if (move_error != ERROR_ACCESS_DENIED) {
        return false;
    }
    const DWORD attributes = ::GetFileAttributesW(destination.c_str());
    constexpr DWORD non_regular_attributes = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_READONLY) == 0 || (attributes & non_regular_attributes) != 0) {
        ::SetLastError(move_error);
        return false;
    }
    const DWORD cleared_attributes = attributes & ~FILE_ATTRIBUTE_READONLY;
    const DWORD writable_attributes = cleared_attributes != 0 ? cleared_attributes : FILE_ATTRIBUTE_NORMAL;
    if (::SetFileAttributesW(destination.c_str(), writable_attributes) == 0) {
        return false;
    }
    if (::MoveFileExW(source.c_str(), destination.c_str(), move_flags) != 0) {
        return true;
    }
    const DWORD retry_error = ::GetLastError();
    ::SetFileAttributesW(destination.c_str(), attributes);
    ::SetLastError(retry_error);
    return false;
}
#endif

inline bool move_replacing(const std::filesystem::path& source, const std::filesystem::path& destination) {
    if (source.empty() || destination.empty()) return false;
#ifdef _WIN32
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (try_move_replacing(source, destination)) return true;
        const DWORD error = ::GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION) return false;
        ::Sleep(5);
    }
    return try_move_replacing(source, destination);
#else
    std::error_code error;
    std::filesystem::rename(source, destination, error);
    return !error;
#endif
}

inline bool replace_file(const std::filesystem::path& path, const void* data, std::size_t size) {
    return replace_file_with(path, data, size, [](const auto& temporary, const auto& destination) {
        return move_replacing(temporary, destination);
    });
}

}

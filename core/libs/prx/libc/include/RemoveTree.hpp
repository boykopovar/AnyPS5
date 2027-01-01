#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_REMOVETREE_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_REMOVETREE_HPP

#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>
#ifdef _WIN32
#include <string_view>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace File {

template<typename TVisitor>
inline void ForEachDirectoryEntry(const std::filesystem::path& directory, std::error_code& error, TVisitor visit) {
#ifdef _WIN32
    error.clear();
    WIN32_FIND_DATAW data{};
    const auto handle = FindFirstFileW((directory / L"*").c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND) error = std::error_code(code, std::system_category());
        return;
    }
    struct Search { HANDLE handle; ~Search() { FindClose(handle); } } search{handle};
    do {
        const std::wstring_view name(data.cFileName);
        if (name == L"." || name == L"..") continue;
        visit(directory / data.cFileName);
        if (error) return;
    } while (FindNextFileW(handle, &data));
    const auto code = GetLastError();
    if (code != ERROR_NO_MORE_FILES) error = std::error_code(code, std::system_category());
#else
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        visit(it->path());
        if (error) return;
    }
#endif
}

#ifdef _WIN32
inline bool EntryIsGone(DWORD code) {
    return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
}

inline bool EntryIsHeld(const std::wstring& path, DWORD code) {
    if (code != ERROR_ACCESS_DENIED) return code == ERROR_SHARING_VIOLATION;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_READONLY) == 0;
}

inline constexpr ULONGLONG HeldEntryMilliseconds = 100;
inline constexpr DWORD HeldEntryPauseMilliseconds = 5;

inline DWORD EntryAttributes(const std::wstring& path) {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_ACCESS_DENIED) return attributes;
        if (GetTickCount64() - start >= HeldEntryMilliseconds) {
            SetLastError(ERROR_ACCESS_DENIED);
            return attributes;
        }
        Sleep(HeldEntryPauseMilliseconds);
    }
}

inline DWORD RemoveEntry(const std::wstring& path, bool directory, bool wait) {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        if (directory ? RemoveDirectoryW(path.c_str()) != 0 : DeleteFileW(path.c_str()) != 0) return ERROR_SUCCESS;
        const DWORD code = GetLastError();
        if (EntryIsGone(code)) return ERROR_SUCCESS;
        if (!wait || GetTickCount64() - start >= HeldEntryMilliseconds || !EntryIsHeld(path, code)) return code;
        Sleep(HeldEntryPauseMilliseconds);
    }
}
#endif

}

inline void RemoveTree(const std::filesystem::path& target, std::error_code& error) {
    error.clear();
#ifdef _WIN32
    std::wstring wide = target.wstring();
    const std::size_t rootLength = target.root_path().wstring().size();
    const std::size_t minLength = rootLength > 0 ? rootLength : (wide.empty() ? 0 : 1);
    while (wide.size() > minLength && (wide.back() == L'/' || wide.back() == L'\\')) {
        wide.pop_back();
    }
    const DWORD attributes = File::EntryAttributes(wide);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD missing = GetLastError();
        if (!File::EntryIsGone(missing))
            error = std::error_code(static_cast<int>(missing), std::system_category());
        return;
    }
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const bool reparsePoint = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    if (directory && !reparsePoint) {
        File::ForEachDirectoryEntry(std::filesystem::path(wide), error, [&](const auto& child) { RemoveTree(child, error); });
        if (error && File::EntryIsGone(static_cast<DWORD>(error.value()))) error.clear();
        if (error) return;
    }
    const DWORD failed = File::RemoveEntry(wide, directory, true);
    if (failed == ERROR_SUCCESS) return;
    if (!reparsePoint && (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
        const DWORD writableAttributes = attributes & ~(FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY);
        if (SetFileAttributesW(wide.c_str(), writableAttributes != 0 ? writableAttributes : FILE_ATTRIBUTE_NORMAL) != 0) {
            if (File::RemoveEntry(wide, directory, false) == ERROR_SUCCESS) return;
            SetFileAttributesW(wide.c_str(), attributes);
        }
    }
    error = std::error_code(static_cast<int>(failed), std::system_category());
#else
    std::error_code removal;
    std::filesystem::remove_all(target, removal);
    if (removal) error = removal;
#endif
}

inline void RemoveTree(const std::filesystem::path& target) {
    std::error_code error;
    RemoveTree(target, error);
    if (error) throw std::filesystem::filesystem_error("RemoveTree", target, error);
}

#endif

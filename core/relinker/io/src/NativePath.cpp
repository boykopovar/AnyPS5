#include <io/NativePath.hpp>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <memory>
#endif

namespace Io {

std::filesystem::path NativePath(const std::string& path) {
    if (path.find('\0') != std::string::npos)
        throw std::invalid_argument("File path contains a NUL byte");
    const std::u8string utf8(path.begin(), path.end());
    return std::filesystem::path(utf8);
}

std::string Utf8Path(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}


#ifdef _WIN32
namespace {

bool NeedsUncPathHandling(const std::filesystem::path& path) {
    if (path.is_absolute()) return false;
    const auto& text = path.native();
    if (text.starts_with(L"\\\\?\\"))
        return text.size() >= 8 && CompareStringOrdinal(text.data() + 4, 4, L"UNC\\", 4, TRUE) == CSTR_EQUAL;
    return text.starts_with(L"//") || (text.starts_with(L"\\\\") && !text.starts_with(L"\\\\.\\"));
}

template<class TReadPath>
std::filesystem::path ReadWindowsPath(TReadPath read, std::error_code& error) {
    const auto size = read(nullptr, 0);
    if (size == 0) {
        error = {static_cast<int>(GetLastError()), std::system_category()};
        return {};
    }
    std::wstring result(size, L'\0');
    const auto written = read(result.data(), size);
    if (written == 0) {
        error = {static_cast<int>(GetLastError()), std::system_category()};
        return {};
    }
    if (written >= size) {
        error = std::make_error_code(std::errc::filename_too_long);
        return {};
    }
    result.resize(written);
    error.clear();
    return result;
}

}
#endif

std::filesystem::path AbsolutePath(const std::filesystem::path& path) {
#ifdef _WIN32
    if (NeedsUncPathHandling(path)) return path;
#endif
    return std::filesystem::absolute(path);
}

std::filesystem::path NormalizePath(const std::filesystem::path& path) {
#ifdef _WIN32
    if (NeedsUncPathHandling(path)) {
        std::error_code error;
        const auto normalized = ReadWindowsPath([&](wchar_t* output, const DWORD count) {
            return GetFullPathNameW(path.c_str(), count, output, nullptr);
        }, error);
        if (error) throw std::filesystem::filesystem_error("Cannot normalize path", path, error);
        return normalized;
    }
#endif
    return path.lexically_normal();
}

std::filesystem::path CanonicalPath(const std::filesystem::path& path, std::error_code& error) {
#ifdef _WIN32
    if (NeedsUncPathHandling(path)) {
        const auto handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            error = {static_cast<int>(GetLastError()), std::system_category()};
            return {};
        }
        const std::unique_ptr<void, decltype(&CloseHandle)> held(handle, CloseHandle);
        return ReadWindowsPath([&](wchar_t* output, const DWORD count) {
            return GetFinalPathNameByHandleW(handle, output, count, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        }, error);
    }
#endif
    return std::filesystem::canonical(path, error);
}

std::filesystem::path CanonicalPath(const std::filesystem::path& path) {
    std::error_code error;
    auto result = CanonicalPath(path, error);
    if (error) throw std::filesystem::filesystem_error("Cannot canonicalize path", path, error);
    return result;
}

std::filesystem::path WeaklyCanonicalPath(const std::filesystem::path& path) {
#ifdef _WIN32
    if (NeedsUncPathHandling(path)) {
        auto existing = NormalizePath(path);
        std::filesystem::path suffix;
        while (!std::filesystem::exists(existing)) {
            const auto parent = existing.parent_path();
            if (parent == existing || parent.empty()) return NormalizePath(path);
            suffix = suffix.empty() ? existing.filename() : existing.filename() / suffix;
            existing = parent;
        }
        const auto canonical = CanonicalPath(existing);
        return suffix.empty() ? canonical : canonical / suffix;
    }
#endif
    return std::filesystem::weakly_canonical(path);
}

}

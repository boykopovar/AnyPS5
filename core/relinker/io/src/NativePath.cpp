#include <io/NativePath.hpp>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#include <array>
#include <cstddef>
#include <cstring>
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

bool NeedsNativePathHandling(const std::filesystem::path& path) {
    const auto& text = path.native();
    if (text.starts_with(L"\\\\?\\") || text.starts_with(L"\\\\.\\")) return true;
    return !path.is_absolute() && (text.starts_with(L"//") || text.starts_with(L"\\\\"));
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
    if (NeedsNativePathHandling(path)) return path;
#endif
    return std::filesystem::absolute(path);
}

std::filesystem::path NormalizePath(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto& text = path.native();
    if (text.starts_with(L"\\\\?\\") && (text.ends_with(L'.') || text.ends_with(L' '))) {
        const auto leaf = path.filename();
        if (leaf != L"." && leaf != L"..") return path;
    }
    if (NeedsNativePathHandling(path)) {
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

std::filesystem::path LexicallyRelative(const std::filesystem::path& path, const std::filesystem::path& base) {
#ifdef _WIN32
    const auto& name = path.native();
    if ((name.starts_with(L"\\\\?\\") || name.starts_with(L"\\\\.\\")) &&
        name.size() >= 7 && name[5] == L':' && name[6] == L'\\' && base.native().compare(0, 7, name, 0, 7) == 0)
        return std::filesystem::path(name.substr(4)).lexically_relative(base.native().substr(4));
#endif
    return path.lexically_relative(base);
}

std::filesystem::path CanonicalPath(const std::filesystem::path& path, std::error_code& error) {
#ifdef _WIN32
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
#else
    return std::filesystem::canonical(path, error);
#endif
}

std::filesystem::path CanonicalPath(const std::filesystem::path& path) {
    std::error_code error;
    auto result = CanonicalPath(path, error);
    if (error) throw std::filesystem::filesystem_error("Cannot canonicalize path", path, error);
    return result;
}

std::filesystem::path WeaklyCanonicalPath(const std::filesystem::path& path) {
#ifdef _WIN32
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
#else
    return std::filesystem::weakly_canonical(path);
#endif
}

bool OutputPathExists(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
        return std::filesystem::exists(path);
    }
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
    const auto handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
        throw std::filesystem::filesystem_error("Cannot follow output link", path, {static_cast<int>(error), std::system_category()});
    }
    CloseHandle(handle);
    return true;
#else
    return std::filesystem::exists(path);
#endif
}

std::optional<std::filesystem::path> ReadSymlinkTarget(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return std::nullopt;
        throw std::filesystem::filesystem_error("Cannot inspect output link", path, {static_cast<int>(error), std::system_category()});
    }
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return std::nullopt;
    const auto handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw std::filesystem::filesystem_error("Cannot open output link", path, {static_cast<int>(GetLastError()), std::system_category()});
    const std::unique_ptr<void, decltype(&CloseHandle)> held(handle, CloseHandle);
    std::array<std::byte, MAXIMUM_REPARSE_DATA_BUFFER_SIZE> data{};
    DWORD size = 0;
    if (!DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, data.data(), static_cast<DWORD>(data.size()), &size, nullptr))
        throw std::filesystem::filesystem_error("Cannot read output link", path, {static_cast<int>(GetLastError()), std::system_category()});

    struct SymlinkHeader {
        ULONG tag;
        USHORT dataLength;
        USHORT reserved;
        USHORT substituteOffset;
        USHORT substituteLength;
        USHORT printOffset;
        USHORT printLength;
        ULONG flags;
    } header{};
    const auto malformed = [&] {
        throw std::filesystem::filesystem_error("Invalid output link", path, std::make_error_code(std::errc::invalid_argument));
    };
    if (size < sizeof(header.tag)) malformed();
    std::memcpy(&header, data.data(), sizeof(header));
    if (header.tag != IO_REPARSE_TAG_SYMLINK) return std::nullopt;
    const auto end = offsetof(SymlinkHeader, substituteOffset) + header.dataLength;
    const auto begin = sizeof(header) + header.substituteOffset;
    if (end > size || begin + header.substituteLength > end || !header.substituteLength ||
        header.substituteLength % sizeof(wchar_t) || header.substituteOffset % sizeof(wchar_t)) malformed();
    std::wstring name(header.substituteLength / sizeof(wchar_t), L'\0');
    std::memcpy(name.data(), data.data() + begin, header.substituteLength);
    if (name.find(L'\0') != std::wstring::npos) malformed();
    if (header.flags & SYMLINK_FLAG_RELATIVE) return name;
    if (name.starts_with(L"\\??\\")) return L"\\\\?\\" + name.substr(4);
    return name;
#else
    if (!std::filesystem::is_symlink(path)) return std::nullopt;
    return std::filesystem::read_symlink(path);
#endif
}

}

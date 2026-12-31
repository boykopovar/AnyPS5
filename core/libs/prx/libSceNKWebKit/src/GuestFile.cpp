#include "prx/libSceNKWebKit/src/GuestFile.hpp"

#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <memory>
#include <windows.h>
#endif

namespace NKWebKit {

namespace {

std::string WithSlashes(std::string path) {
    std::ranges::replace(path, '\\', '/');
    return path;
}

bool IsGuestPath(std::string_view path) {
    return path.starts_with('/') && !path.starts_with("//");
}

std::vector<std::string> NamesOf(std::string_view path) {
    std::vector<std::string> names;
    while (!path.empty()) {
        const auto end = std::min(path.find('/'), path.size());
        const auto name = path.substr(0, end);
        if (name == "..") {
            if (!names.empty()) names.pop_back();
        } else if (!name.empty() && name != ".") {
            names.emplace_back(name);
        }
        path.remove_prefix(std::min(end + 1, path.size()));
    }
    return names;
}

#ifdef _WIN32
std::optional<std::filesystem::path> WithoutLinks(const std::filesystem::path& path) {
    std::error_code error;
    const auto native = NativeVerbatimPath_nid_no_patch(path, error);
    if (error) return std::nullopt;
    const std::unique_ptr<void, decltype([](HANDLE handle) { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); })> handle(
        CreateFileW(native.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (handle.get() == INVALID_HANDLE_VALUE) return std::nullopt;
    std::wstring name(GetFinalPathNameByHandleW(handle.get(), nullptr, 0, FILE_NAME_NORMALIZED), L'\0');
    const auto length = GetFinalPathNameByHandleW(handle.get(), name.data(), static_cast<DWORD>(name.size()), FILE_NAME_NORMALIZED);
    if (length == 0 || length >= name.size()) return std::nullopt;
    name.resize(length);
    return std::filesystem::path(name);
}
#else
std::optional<std::filesystem::path> WithoutLinks(const std::filesystem::path& path) {
    std::error_code error;
    const auto target = std::filesystem::canonical(path, error);
    return error ? std::nullopt : std::optional(target);
}
#endif

std::filesystem::path WithoutLastSeparator(const std::filesystem::path& path) {
    return path.has_filename() ? path : path.parent_path();
}

std::optional<std::filesystem::path> MountOf(const std::vector<std::string>& names) {
    std::filesystem::path root, host;
    if (ResolvePathError_nid_no_patch("/", root) != 0) return std::nullopt;
    auto parent = WithoutLastSeparator(root);
    auto mount = parent;
    std::string guest;
    for (std::size_t i = 0; i < names.size(); ++i) {
        guest += "/" + names[i];
        if (ResolvePathError_nid_no_patch(guest.c_str(), host) != 0) return std::nullopt;
        host = WithoutLastSeparator(host);
        const bool isFolderOfRoot = i == 0 && names.size() > 1;
        if (isFolderOfRoot || host.parent_path() != parent) mount = host;
        parent = host;
    }
    return mount;
}

bool IsInside(const std::filesystem::path& file, const std::filesystem::path& folder) {
    return std::ranges::mismatch(folder, file).in1 == folder.end();
}

}  // namespace

bool IsGuestDevice(const std::string& path) {
    const auto guest = WithSlashes(path);
    if (!IsGuestPath(guest)) return false;
    const auto names = NamesOf(guest);
    return !names.empty() && names.front() == "dev";
}

bool StaysInGuestFolder(const std::string& path) {
    const auto guest = WithSlashes(path);
    if (!IsGuestPath(guest)) return false;
    std::filesystem::path host;
    if (ResolvePathError_nid_no_patch(guest.c_str(), host) != 0) return false;
    std::error_code error;
    if (!std::filesystem::exists(std::filesystem::symlink_status(host, error))) return true;
    const auto mount = MountOf(NamesOf(guest));
    const auto file = WithoutLinks(host), folder = mount ? WithoutLinks(*mount) : std::nullopt;
    return file && folder && IsInside(*file, *folder);
}

}  // namespace NKWebKit

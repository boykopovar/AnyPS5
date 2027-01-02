#include "prx/libc/include/LinkContainment.hpp"
#include <algorithm>
#include <chrono>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#ifdef _WIN32
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include <windows.h>
#include <winioctl.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#else
#include <climits>
#endif

namespace LinkContainment {
namespace {

using Path = std::filesystem::path;

constexpr unsigned MaxHostLinks = 64;
constexpr std::size_t MaxCachedDirectories = 4096;
constexpr auto CacheLifetime = std::chrono::seconds(5);

struct DirectoryCache {
    std::shared_mutex mutex;
    std::unordered_map<Path::string_type, std::chrono::steady_clock::time_point> directories;
};

DirectoryCache& Cache() {
    static auto* cache = new DirectoryCache;
    return *cache;
}

bool IsCachedPlainDirectory(const Path& path) {
    if (!path.is_absolute()) return false;
    const auto now = std::chrono::steady_clock::now();
    auto& cache = Cache();
    std::shared_lock lock(cache.mutex);
    const auto found = cache.directories.find(path.native());
    return found != cache.directories.end() && now < found->second;
}

void CachePlainDirectory(const Path& path) {
    if (!path.is_absolute()) return;
    const auto expires = std::chrono::steady_clock::now() + CacheLifetime;
    auto& cache = Cache();
    std::unique_lock lock(cache.mutex);
    if (cache.directories.size() >= MaxCachedDirectories) cache.directories.clear();
    cache.directories[path.native()] = expires;
}

Path PreferredPath(const Path& path) {
    auto preferred = path;
    preferred.make_preferred();
    return Path(preferred.native());
}

std::vector<Path> Components(const Path& path) {
    std::vector<Path> parts;
    for (const auto& part : path.relative_path()) {
        if (!part.empty() && part != ".") parts.push_back(part);
    }
    return parts;
}

bool HasTrailingSeparator(const Path& path) {
    return !path.has_filename() && path.has_relative_path();
}

Path WithoutTrailingSeparators(Path path) {
    while (HasTrailingSeparator(path)) path = path.parent_path();
    return path;
}

#ifdef _WIN32
bool SameText(const std::wstring& left, const std::wstring& right) {
    return CompareStringOrdinal(left.c_str(), static_cast<int>(left.size()), right.c_str(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

Path WithoutVerbatimPrefix(std::wstring text) {
    if (text.starts_with(LR"(\\?\UNC\)")) text.replace(0, 8, LR"(\\)");
    else if (text.starts_with(LR"(\\?\)")) text.erase(0, 4);
    return PreferredPath(Path(std::move(text)));
}

Path Queryable(const Path& path) {
    std::error_code error;
    auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    return error ? path : verbatim;
}

bool SameDirectoryIdentity(const Path& left, const Path& right) {
    const auto identity = [](const Path& path, BY_HANDLE_FILE_INFORMATION& information) {
        const HANDLE handle = CreateFileW(Queryable(path).c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        const std::unique_ptr<void, decltype(&CloseHandle)> owner(handle, &CloseHandle);
        return GetFileInformationByHandle(handle, &information) != 0;
    };
    BY_HANDLE_FILE_INFORMATION leftInformation{};
    BY_HANDLE_FILE_INFORMATION rightInformation{};
    if (!identity(left, leftInformation) || !identity(right, rightInformation)) return false;
    return leftInformation.dwVolumeSerialNumber == rightInformation.dwVolumeSerialNumber &&
        leftInformation.nFileIndexHigh == rightInformation.nFileIndexHigh &&
        leftInformation.nFileIndexLow == rightInformation.nFileIndexLow;
}

std::optional<Path> FinalPath(const Path& path) {
    const HANDLE handle = CreateFileW(Queryable(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
    const std::unique_ptr<void, decltype(&CloseHandle)> owner(handle, &CloseHandle);
    std::wstring text(MAX_PATH, L'\0');
    DWORD length = GetFinalPathNameByHandleW(handle, text.data(), static_cast<DWORD>(text.size()), FILE_NAME_NORMALIZED);
    if (length >= text.size()) {
        text.resize(length);
        length = GetFinalPathNameByHandleW(handle, text.data(), length, FILE_NAME_NORMALIZED);
    }
    if (length == 0 || length >= text.size()) return std::nullopt;
    text.resize(length);
    return WithoutVerbatimPrefix(std::move(text));
}

Path LongName(const Path& parent, const Path& name) {
    if (name.native().find(L'~') == std::wstring::npos) return name;
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(Queryable(parent / name).c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return name;
    FindClose(search);
    return Path(entry.cFileName);
}

bool MatchesVolumePattern(const std::wstring& text, std::wstring_view prefix) {
    constexpr std::wstring_view suffix = LR"(hhhhhhhh-hhhh-hhhh-hhhh-hhhhhhhhhhhh}\)";
    if (text.size() != prefix.size() + suffix.size()) return false;
    if (!SameText(text.substr(0, prefix.size()), std::wstring(prefix))) return false;
    for (std::size_t index = 0; index < suffix.size(); ++index) {
        const wchar_t letter = text[prefix.size() + index];
        const bool hex = (letter >= L'0' && letter <= L'9') || (letter >= L'a' && letter <= L'f') || (letter >= L'A' && letter <= L'F');
        if (suffix[index] == L'h' ? !hex : letter != suffix[index]) return false;
    }
    return true;
}

bool IsVolumeDevice(const std::wstring& text) {
    return MatchesVolumePattern(text, LR"(\Device\Volume{)") ||
        MatchesVolumePattern(text, LR"(\??\Volume{)") ||
        MatchesVolumePattern(text, LR"(\\?\Volume{)");
}

struct LinkNames {
    ULONG tag;
    USHORT dataLength;
    USHORT reserved;
    USHORT substituteNameOffset;
    USHORT substituteNameLength;
    USHORT printNameOffset;
    USHORT printNameLength;
};

LinkKind ParseLink(const std::byte* data, std::size_t size, Path& target) {
    LinkNames names{};
    if (size < sizeof(names)) return LinkKind::Unreadable;
    std::memcpy(&names, data, sizeof(names));
    std::size_t begin = sizeof(names);
    bool relative = false;
    if (names.tag == IO_REPARSE_TAG_SYMLINK) {
        ULONG flags = 0;
        if (size < begin + sizeof(flags)) return LinkKind::Unreadable;
        std::memcpy(&flags, data + begin, sizeof(flags));
        relative = (flags & 1) != 0;
        begin += sizeof(flags);
    } else if (names.tag != IO_REPARSE_TAG_MOUNT_POINT) {
        return LinkKind::Unreadable;
    }
    begin += names.substituteNameOffset;
    const std::size_t length = names.substituteNameLength;
    if (length == 0 || length % sizeof(wchar_t) != 0 || begin > size || length > size - begin) return LinkKind::Unreadable;
    std::wstring text(length / sizeof(wchar_t), L'\0');
    std::memcpy(text.data(), data + begin, length);
    if (names.tag == IO_REPARSE_TAG_MOUNT_POINT && IsVolumeDevice(text)) return LinkKind::VolumeMount;
    if (!relative) {
        if (text.starts_with(LR"(\??\UNC\)") || text.starts_with(LR"(\\?\UNC\)")) text.replace(0, 8, LR"(\\)");
        else if (text.starts_with(LR"(\??\)") || text.starts_with(LR"(\\?\)")) text.erase(0, 4);
        const bool drive = text.size() >= 3 && ((text[0] >= L'A' && text[0] <= L'Z') || (text[0] >= L'a' && text[0] <= L'z')) &&
            text[1] == L':' && text[2] == L'\\';
        const bool share = text.size() >= 3 && text[0] == L'\\' && text[1] == L'\\' && text[2] != L'\\' && text[2] != L'?' && text[2] != L'.';
        if (!drive && !share) return LinkKind::Unreadable;
    }
    target = PreferredPath(Path(std::move(text)));
    return LinkKind::Link;
}
#else
Path Queryable(const Path& path) {
    if (path.native().size() < PATH_MAX) return path;
    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (error) return path;
    const auto relative = path.lexically_relative(current);
    return relative.empty() || *relative.begin() == ".." ? path : relative;
}

Path LongName(const Path&, const Path& name) {
    return name;
}
#endif

LinkKind InspectEntry(const Path& path, Path& target, bool& plainDirectory) {
    plainDirectory = false;
#ifdef _WIN32
    const auto query = Queryable(path);
    const DWORD attributes = GetFileAttributesW(query.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return LinkKind::None;
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
        plainDirectory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        return LinkKind::None;
    }
    const HANDLE handle = CreateFileW(query.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return LinkKind::Unreadable;
    const std::unique_ptr<void, decltype(&CloseHandle)> owner(handle, &CloseHandle);
    FILE_ATTRIBUTE_TAG_INFO information{};
    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &information, sizeof(information))) return LinkKind::Unreadable;
    if ((information.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 || !IsReparseTagNameSurrogate(information.ReparseTag)) {
        plainDirectory = (information.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        return LinkKind::None;
    }
    std::array<std::byte, MAXIMUM_REPARSE_DATA_BUFFER_SIZE> data{};
    DWORD size = 0;
    if (!DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, data.data(), static_cast<DWORD>(data.size()), &size, nullptr)) return LinkKind::Unreadable;
    return ParseLink(data.data(), size, target);
#else
    std::error_code error;
    const auto query = Queryable(path);
    const auto status = std::filesystem::symlink_status(query, error);
    if (!error && std::filesystem::is_directory(status)) {
        plainDirectory = true;
        return LinkKind::None;
    }
    if (!std::filesystem::is_symlink(status)) return LinkKind::None;
    target = std::filesystem::read_symlink(query, error);
    return error ? LinkKind::Unreadable : LinkKind::Link;
#endif
}

bool IsAppName(const Path& part) {
    const auto text = part.generic_string();
    return text.size() == 4 &&
        (text[0] == 'a' || text[0] == 'A') &&
        (text[1] == 'p' || text[1] == 'P') &&
        (text[2] == 'p' || text[2] == 'P') &&
        text[3] == '0';
}

bool InAppDir(const Path& physical, const Path& sandbox) {
    if (!Within(physical, sandbox)) return false;
    auto part = physical.begin();
    for (const auto& expected : sandbox) {
        if (expected.empty()) continue;
        if (part == physical.end()) return false;
        ++part;
    }
    while (part != physical.end() && (part->empty() || *part == ".")) ++part;
    return part != physical.end() && IsAppName(*part);
}

bool IsAppMount(LinkKind kind, const Path& path, const Path& root) {
    return kind == LinkKind::VolumeMount && Within(path, root / "app0") && Within(root / "app0", path);
}

std::optional<Path> CommonAncestor(std::span<const Path> roots) {
    if (roots.empty()) return std::nullopt;
    Path prefix = roots.front();
    for (std::size_t index = 1; index < roots.size(); ++index) {
        Path shared;
        auto left = prefix.begin();
        auto right = roots[index].begin();
        while (left != prefix.end() && right != roots[index].end()) {
            if (left->empty()) { ++left; continue; }
            if (right->empty()) { ++right; continue; }
#ifdef _WIN32
            if (left->native() != right->native()) {
                if (!SameText(left->native(), right->native())) break;
                if (shared.has_root_directory() && !SameDirectoryIdentity(shared / *left, shared / *right)) break;
            }
#else
            if (*left != *right) break;
#endif
            shared /= *left;
            ++left;
            ++right;
        }
        if (shared.empty()) return std::nullopt;
        prefix = std::move(shared);
    }
    return prefix;
}

class Walk {
public:
    Walk(Path start, std::span<const Path> allowed, const std::optional<Moved>& relocation, std::optional<Path> appSandbox = std::nullopt)
        : current(std::move(start)), roots(allowed), moved(relocation), common(CommonAncestor(allowed)),
          appRoot(std::move(appSandbox)), inUserLinkTree(appRoot && !Within(current, *appRoot)) {}

    void Append(const std::vector<Path>& parts) {
        pending.insert(pending.end(), parts.begin(), parts.end());
    }

    void Enter(const Path& target) {
        if (target.has_root_directory()) {
            current = target.has_root_name() ? target.root_path() : current.root_path();
        }
        const auto parts = Components(target);
        pending.insert(pending.begin(), parts.begin(), parts.end());
    }

    std::error_code Run(FinalLink final) {
        for (unsigned links = 0; !pending.empty();) {
            const Path part = std::move(pending.front());
            pending.pop_front();
            if (part == "..") {
                if (current.has_relative_path()) current = current.parent_path();
                if (!inUserLinkTree && !Inside() && (!common || !Within(current, *common) || !AncestorOfRoot())) return Outside();
                continue;
            }
            const Path parent = current;
            current /= LongName(parent, part);
            if (!inUserLinkTree && !Inside() && !AncestorOfRoot()) return Outside();
            if (pending.empty() && final == FinalLink::Keep) break;
            Path target;
            const auto kind = ReadLink(Existing(), target);
            if (kind == LinkKind::None) continue;
            const bool allowLink = appRoot && (InAppDir(current, *appRoot) || (inUserLinkTree && !Within(current, *appRoot)));
            if (kind == LinkKind::VolumeMount && (allowLink || std::any_of(roots.begin(), roots.end(), [&](const Path& root) { return IsAppMount(kind, current, root); }))) {
                if (allowLink) inUserLinkTree = true;
                continue;
            }
            if (kind != LinkKind::Link || (!allowLink && !Inside())) return Outside();
            if (++links >= MaxHostLinks) return pending.empty() ? std::error_code{} : std::make_error_code(std::errc::too_many_symbolic_link_levels);
            inUserLinkTree = allowLink;
            current = parent;
            Enter(target);
        }
        return (Inside() || inUserLinkTree) ? std::error_code{} : Outside();
    }

private:
    static std::error_code Outside() {
        return std::make_error_code(std::errc::permission_denied);
    }

    bool Inside() const {
        return std::any_of(roots.begin(), roots.end(), [this](const Path& root) { return Within(current, root); });
    }

    bool AncestorOfRoot() const {
        return std::any_of(roots.begin(), roots.end(), [this](const Path& root) { return Within(root, current); });
    }

    Path Existing() const {
        if (!moved || !Within(current, moved->first)) return current;
        const auto below = current.lexically_relative(moved->first);
        return below == "." ? moved->second : moved->second / below;
    }

    Path current;
    std::span<const Path> roots;
    const std::optional<Moved>& moved;
    std::optional<Path> common;
    std::optional<Path> appRoot;
    bool inUserLinkTree = false;
    std::deque<Path> pending;
};

}

LinkKind ReadLink(const Path& path, Path& target) {
    bool plainDirectory = false;
    return InspectEntry(path, target, plainDirectory);
}

Path StripVerbatimPrefix(const Path& path) {
#ifdef _WIN32
    return WithoutVerbatimPrefix(path.native());
#else
    return PreferredPath(path);
#endif
}

void InvalidateDirectoryCache() noexcept {
    auto& cache = Cache();
    std::unique_lock lock(cache.mutex);
    cache.directories.clear();
}

Path PhysicalRoot(const Path& directory) {
#ifdef _WIN32
    std::error_code error;
    auto existing = WithoutTrailingSeparators(WindowsAbsolutePath_nid_no_patch(WithoutVerbatimPrefix(directory.native()), error));
    if (error) return directory;
    std::vector<Path> missing;
    for (;;) {
        if (auto physical = FinalPath(existing)) {
            auto result = WithoutTrailingSeparators(std::move(*physical));
            for (auto name = missing.rbegin(); name != missing.rend(); ++name) result /= *name;
            return result;
        }
        if (!existing.has_relative_path()) return WithoutTrailingSeparators(WindowsAbsolutePath_nid_no_patch(directory, error));
        missing.push_back(existing.filename());
        existing = existing.parent_path();
    }
#else
    std::error_code error;
    auto physical = std::filesystem::weakly_canonical(directory.empty() ? Path(".") : directory, error);
    if (error) physical = std::filesystem::absolute(directory, error).lexically_normal();
    return WithoutTrailingSeparators(std::move(physical));
#endif
}

bool Within(const Path& physical, const Path& root) {
    auto part = physical.begin();
#ifdef _WIN32
    bool folded = false;
    Path prefix;
#endif
    for (const auto& expected : root) {
        if (expected.empty()) continue;
        if (part == physical.end()) return false;
#ifdef _WIN32
        if (part->native() != expected.native()) {
            if (!SameText(part->native(), expected.native())) return false;
            folded = true;
        }
        prefix /= *part;
#else
        if (*part != expected) return false;
#endif
        ++part;
    }
#ifdef _WIN32
    if (folded && !SameDirectoryIdentity(prefix, root)) return false;
#endif
    return true;
}

std::error_code CheckBelow(const Path& rootPath, const Path& resolvedPath, std::span<const Path> otherRoots, FinalLink final,
    const std::optional<Path>& appSandbox) {
    const auto root = PreferredPath(rootPath);
    const auto resolved = PreferredPath(resolvedPath);
    if (!Within(resolved, root)) return std::make_error_code(std::errc::permission_denied);
    const auto parts = Components(resolved);
    if (HasTrailingSeparator(resolved)) final = FinalLink::Follow;
    auto part = parts.begin() + static_cast<std::ptrdiff_t>(Components(root).size());
    auto current = root;
    for (; part != parts.end(); ++part) {
        if (final == FinalLink::Keep && std::next(part) == parts.end()) return {};
        const auto next = current / *part;
        if (IsCachedPlainDirectory(next)) {
            current = next;
            continue;
        }
        Path target;
        bool plainDirectory = false;
        const auto kind = InspectEntry(next, target, plainDirectory);
        if (kind != LinkKind::None && !IsAppMount(kind, next, root)) break;
        if (plainDirectory) CachePlainDirectory(next);
        current = next;
    }
    if (part == parts.end()) return {};
    std::vector<Path> roots{PhysicalRoot(root)};
    for (const auto& other : otherRoots) roots.push_back(PhysicalRoot(other));
    const std::optional<Path> physicalAppSandbox = appSandbox ? std::optional<Path>(PhysicalRoot(*appSandbox)) : std::nullopt;
    const std::optional<Moved> unmoved;
    Walk walk(PhysicalRoot(current), roots, unmoved, physicalAppSandbox);
    walk.Append({part, parts.end()});
    return walk.Run(final);
}

std::error_code CheckTarget(const Path& physicalParent, const Path& target, std::span<const Path> physicalRoots, const std::optional<Moved>& moved) {
    Walk walk(physicalParent, physicalRoots, moved);
    walk.Enter(PreferredPath(target));
    return walk.Run(FinalLink::Follow);
}

}

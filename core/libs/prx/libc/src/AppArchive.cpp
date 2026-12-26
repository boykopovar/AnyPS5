#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestFileName.hpp"

#include <zarchive/zarchivereader.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <condition_variable>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

struct Archive {
    std::mutex mutex;
    bool opened = false;
    std::unique_ptr<ZArchiveReader> reader;
    std::filesystem::path path;
    std::filesystem::path app0;
};

Archive& State() {
    static auto* archive = new Archive;
    return *archive;
}

bool SameComponent(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    const auto fold = [](unsigned char value) { return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value; };
    for (std::size_t i = 0; i < left.size(); ++i) if (fold(left[i]) != fold(right[i])) return false;
    return true;
}

Archive& Opened() {
    auto& archive = State();
    {
        std::lock_guard lock(archive.mutex);
        if (archive.opened) return archive;
    }
    const auto app0 = ResolveDiskPath_nid_no_patch("/app0").lexically_normal();
    std::lock_guard lock(archive.mutex);
    if (archive.opened) return archive;
    auto candidate = app0;
    candidate += ".zar";
    std::error_code error;
    if (std::filesystem::is_regular_file(candidate, error)) {
        archive.reader.reset(ZArchiveReader::OpenFromFile(candidate));
        if (!archive.reader) throw std::runtime_error("app0.zar is not a readable ZArchive: " + candidate.string());
        archive.path = candidate;
    }
    archive.app0 = app0;
    archive.opened = true;
    return archive;
}

#ifdef _WIN32
std::wstring LongDirectoryName(const std::filesystem::path& directory) {
    const auto size = GetLongPathNameW(directory.c_str(), nullptr, 0);
    if (size == 0) return {};
    std::wstring name(size, L' ');
    const auto length = GetLongPathNameW(directory.c_str(), name.data(), size);
    if (length == 0 || length >= size) return {};
    name.resize(length);
    return name;
}

bool ArchiveRootAlias(const std::filesystem::path& app0, const std::filesystem::path& normal, std::filesystem::path::iterator& part) {
    if (!normal.is_absolute()) return false;
    auto next = normal.begin();
    std::filesystem::path candidate;
    for (auto component = app0.begin(); component != app0.end(); ++component) {
        if (next == normal.end()) return false;
        candidate /= *next++;
    }
    if (!SameComponent(candidate.filename().generic_string(), app0.filename().generic_string())) return false;
    const auto root = LongDirectoryName(app0.parent_path());
    const auto other = LongDirectoryName(candidate.parent_path());
    if (root.empty() || other.empty() || CompareStringOrdinal(root.c_str(), -1, other.c_str(), -1, TRUE) != CSTR_EQUAL) return false;
    part = next;
    return true;
}
#endif

bool ArchiveRelative(const Archive& archive, const std::filesystem::path& hostPath, std::string& relative) {
    const auto normal = hostPath.lexically_normal();
    auto part = normal.begin();
    for (const auto& component : archive.app0) {
        if (part == normal.end()) return false;
        if (!SameComponent(part->generic_string(), component.generic_string())) {
#ifdef _WIN32
            if (ArchiveRootAlias(archive.app0, normal, part)) break;
#endif
            return false;
        }
        ++part;
    }
    relative.clear();
    for (; part != normal.end(); ++part) {
        const auto name = part->generic_string();
        if (name.empty() || name == ".") continue;
        if (name == "..") return false;
        if (!relative.empty()) relative += '/';
        const auto member = relative + name;
        relative = archive.reader->LookUp(member) == ZARCHIVE_INVALID_NODE ? relative + GuestFileName::FromHost(name) : member;
    }
    return true;
}

bool LookUpMember(const Archive& archive, const std::string& relative, AppArchiveNode& node) {
    const auto handle = archive.reader->LookUp(relative);
    if (handle == ZARCHIVE_INVALID_NODE) return false;
    node.Handle = handle;
    node.Directory = archive.reader->IsDirectory(handle);
    node.Size = node.Directory ? 0 : archive.reader->GetFileSize(handle);
    return true;
}

struct OpenArchiveFile {
    AppArchiveNode node;
    std::uint64_t position = 0;
    std::mutex mutex;
    std::mutex lockMutex;
    int lock = 0;

    ~OpenArchiveFile() {
        if (lock != 0) AppArchiveLock_nid_no_patch(node.Handle, &lock, 8);
    }
};

struct LockHolders {
    int shared = 0;
    bool exclusive = false;
};

std::mutex g_lockMutex;
std::condition_variable g_lockChanged;
std::map<std::uint32_t, LockHolders> g_locks;

std::mutex g_descriptorMutex;
std::map<int, std::shared_ptr<OpenArchiveFile>> g_descriptors;
std::map<int, AppArchiveNode> g_materializedDescriptors;

std::shared_ptr<OpenArchiveFile> Attached(int descriptor) {
    std::lock_guard lock(g_descriptorMutex);
    const auto found = g_descriptors.find(descriptor);
    return found == g_descriptors.end() ? nullptr : found->second;
}

ZArchiveReader& Reader(std::uint32_t handle) {
    auto& archive = Opened();
    if (!archive.reader) throw std::logic_error("app0.zar handle " + std::to_string(handle) + " used without an archive");
    return *archive.reader;
}

}

extern "C" {

bool AppArchiveLookup_nid_no_patch(const std::filesystem::path& hostPath, AppArchiveNode* node) {
    if (node == nullptr) throw std::invalid_argument("AppArchiveLookup: null node");
    auto& archive = Opened();
    if (!archive.reader) return false;
    std::string relative;
    return ArchiveRelative(archive, hostPath, relative) && LookUpMember(archive, relative, *node);
}

std::uint64_t AppArchiveRead_nid_no_patch(std::uint32_t handle, std::uint64_t offset, void* buffer, std::uint64_t length) {
    auto& reader = Reader(handle);
    if (!reader.IsFile(handle)) throw std::invalid_argument("AppArchiveRead: handle " + std::to_string(handle) + " is not a file");
    const auto size = reader.GetFileSize(handle);
    if (length == 0 || offset >= size) return 0;
    if (buffer == nullptr) throw std::invalid_argument("AppArchiveRead: null buffer");
    const auto expected = std::min(length, size - offset);
    const auto read = reader.ReadFromFile(handle, offset, length, buffer);
    if (read != expected) throw std::runtime_error("app0.zar is damaged: a compressed block of handle " + std::to_string(handle) + " cannot be read");
    return read;
}

std::vector<AppArchiveDirectoryEntry> AppArchiveList_nid_no_patch(std::uint32_t handle) {
    auto& reader = Reader(handle);
    if (!reader.IsDirectory(handle)) throw std::invalid_argument("AppArchiveList: handle " + std::to_string(handle) + " is not a directory");
    std::vector<AppArchiveDirectoryEntry> entries;
    const auto count = reader.GetDirEntryCount(handle);
    entries.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        ZArchiveReader::DirEntry entry{};
        if (!reader.GetDirEntry(handle, index, entry)) throw std::runtime_error("app0.zar is damaged: directory entry " + std::to_string(index) + " cannot be read");
        entries.push_back({std::string(entry.name), entry.isDirectory, 0, entry.size});
    }
    return entries;
}

std::vector<AppArchiveDirectoryEntry> AppArchiveListDirectory_nid_no_patch(const std::filesystem::path& hostPath) {
    AppArchiveNode directory{};
    if (!AppArchiveLookup_nid_no_patch(hostPath, &directory) || !directory.Directory)
        throw std::invalid_argument("AppArchiveListDirectory: path is not an app0.zar directory");
    const auto& archive = Opened();
    std::string relative;
    if (!ArchiveRelative(archive, hostPath, relative)) throw std::logic_error("AppArchiveListDirectory: " + hostPath.string() + " left app0.zar");
    if (!relative.empty()) relative += '/';
    auto entries = AppArchiveList_nid_no_patch(directory.Handle);
    for (auto& entry : entries) {
        AppArchiveNode node{};
        if (!LookUpMember(archive, relative + entry.Name, node))
            throw std::runtime_error("app0.zar is damaged: directory child " + entry.Name + " cannot be looked up");
        entry.Handle = node.Handle;
        entry.Size = node.Size;
    }
    return entries;
}

std::vector<AppArchiveDirectoryEntry> AppArchiveListUnshadowedDirectory_nid_no_patch(const std::filesystem::path& hostPath, const std::vector<std::string>& hostNames) {
    auto entries = AppArchiveListDirectory_nid_no_patch(hostPath);
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&hostNames](const AppArchiveDirectoryEntry& entry) {
        return std::any_of(hostNames.begin(), hostNames.end(), [&entry](const std::string& name) {
            return SameComponent(name, GuestFileName::FromHost(entry.Name));
        });
    }), entries.end());
    return entries;
}

bool AppArchiveNameMatches_nid_no_patch(const std::string& left, const std::string& right) {
    return SameComponent(left, right);
}

void AppArchiveReady_nid_no_patch() {
    (void)Opened();
}

void AppArchiveRefuseOnly_nid_no_patch(const std::filesystem::path& hostPath, const char* guestPath, const char* operation) {
    if (!AppArchiveOnly_nid_no_patch(hostPath)) return;
    NotImplemented_nid_no_patch((std::string(operation) + " " + guestPath + " in app0.zar").c_str());
}

void AppArchiveRefuseMergedListing_nid_no_patch(const std::filesystem::path& hostPath, const char* guestPath) {
    if (AppArchiveHasDirectory_nid_no_patch(hostPath)) NotImplemented_nid_no_patch((std::string("listing ") + guestPath + " merged with app0.zar").c_str());
}

void AppArchiveRefuseDescriptor_nid_no_patch(int descriptor, const char* operation) {
    if (AppArchiveDescriptor_nid_no_patch(descriptor, nullptr, nullptr)) NotImplemented_nid_no_patch((std::string(operation) + " of a file read from app0.zar").c_str());
}

std::filesystem::path AppArchivePath_nid_no_patch() {
    return Opened().path;
}

int AppArchiveCreateError_nid_no_patch(const std::filesystem::path& hostPath) {
    auto target = hostPath;
    while (!target.has_filename() && target.has_relative_path()) target = target.parent_path();
    const auto parent = target.parent_path();
    if (!AppArchiveOnly_nid_no_patch(parent)) return 0;
    AppArchiveNode node{};
    if (!AppArchiveLookup_nid_no_patch(parent, &node)) throw std::logic_error("creating in " + parent.string() + " left app0.zar");
    return node.Directory ? 30 : 20;
}

bool AppArchiveOnly_nid_no_patch(const std::filesystem::path& hostPath) {
    auto& archive = Opened();
    if (!archive.reader) return false;
    std::error_code error;
    const auto status = std::filesystem::symlink_status(hostPath, error);
    if (std::filesystem::exists(status) || (error && error != std::errc::no_such_file_or_directory)) return false;
    AppArchiveNode node{};
    return AppArchiveLookup_nid_no_patch(hostPath, &node);
}

bool AppArchiveHasDirectory_nid_no_patch(const std::filesystem::path& hostPath) {
    AppArchiveNode node{};
    return AppArchiveLookup_nid_no_patch(hostPath, &node) && node.Directory;
}

bool AppArchiveHasFilePrefix_nid_no_patch(const std::filesystem::path& directory) {
    if (!Opened().reader) return false;
    for (auto prefix = directory; prefix.has_relative_path(); prefix = prefix.parent_path()) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(prefix, &node)) continue;
        return !node.Directory && AppArchiveOnly_nid_no_patch(prefix);
    }
    return false;
}

void AppArchiveAttach_nid_no_patch(int descriptor, const AppArchiveNode& node) {
    if (node.Directory) throw std::invalid_argument("AppArchiveAttach: descriptor " + std::to_string(descriptor) + " cannot hold an app0.zar directory");
    auto file = std::make_shared<OpenArchiveFile>();
    file->node = node;
    std::lock_guard lock(g_descriptorMutex);
    g_descriptors[descriptor] = std::move(file);
    g_materializedDescriptors.erase(descriptor);
}

void AppArchiveAttachMaterialized_nid_no_patch(int descriptor, const AppArchiveNode& node) {
    if (node.Directory) throw std::invalid_argument("AppArchiveAttachMaterialized: descriptor " + std::to_string(descriptor) + " cannot hold an app0.zar directory");
    std::lock_guard lock(g_descriptorMutex);
    g_descriptors.erase(descriptor);
    g_materializedDescriptors[descriptor] = node;
}

bool AppArchiveMaterializedDescriptor_nid_no_patch(int descriptor, AppArchiveNode* node) {
    std::lock_guard lock(g_descriptorMutex);
    const auto found = g_materializedDescriptors.find(descriptor);
    if (found == g_materializedDescriptors.end()) return false;
    if (node != nullptr) *node = found->second;
    return true;
}

void AppArchiveShare_nid_no_patch(int from, int to) {
    std::lock_guard lock(g_descriptorMutex);
    const auto found = g_descriptors.find(from);
    if (found == g_descriptors.end()) g_descriptors.erase(to);
    else g_descriptors[to] = found->second;
    const auto materialized = g_materializedDescriptors.find(from);
    if (materialized == g_materializedDescriptors.end()) g_materializedDescriptors.erase(to);
    else g_materializedDescriptors[to] = materialized->second;
}

void AppArchiveDetach_nid_no_patch(int descriptor) {
    std::lock_guard lock(g_descriptorMutex);
    g_descriptors.erase(descriptor);
    g_materializedDescriptors.erase(descriptor);
}

bool AppArchiveDescriptor_nid_no_patch(int descriptor, AppArchiveNode* node, std::uint64_t* position) {
    const auto file = Attached(descriptor);
    if (!file) return false;
    std::lock_guard lock(file->mutex);
    if (node != nullptr) *node = file->node;
    if (position != nullptr) *position = file->position;
    return true;
}

bool AppArchiveMappingDescriptor_nid_no_patch(int descriptor, std::uint64_t offset, std::uint64_t length, int* backing) {
    const auto file = Attached(descriptor);
    if (!file) return false;
    if (backing == nullptr) throw std::invalid_argument("AppArchiveMappingDescriptor: null output");
    std::lock_guard lock(file->mutex);
    *backing = AppArchiveMaterialize_nid_no_patch(file->node, offset, length);
    return true;
}

bool AppArchiveDescriptorRead_nid_no_patch(int descriptor, const AppArchiveBuffer* buffers, int count, const std::int64_t* offset, std::uint64_t* read) {
    const auto file = Attached(descriptor);
    if (!file) return false;
    if (read == nullptr || count < 0 || (buffers == nullptr && count != 0)) throw std::invalid_argument("AppArchiveDescriptorRead: invalid arguments for descriptor " + std::to_string(descriptor));
    if (offset != nullptr && *offset < 0) throw std::invalid_argument("AppArchiveDescriptorRead: negative offset for descriptor " + std::to_string(descriptor));
    std::lock_guard lock(file->mutex);
    auto cursor = offset != nullptr ? static_cast<std::uint64_t>(*offset) : file->position;
    std::uint64_t total = 0;
    std::array<unsigned char, 4096> storage{};
    const auto finish = [&] {
        if (offset == nullptr) file->position = cursor;
        *read = total;
        return true;
    };
    for (int i = 0; i < count; ++i) {
        std::size_t done = 0;
        const auto base = reinterpret_cast<std::uintptr_t>(buffers[i].Base);
        while (done < buffers[i].Length && cursor < file->node.Size) {
            if (done > UINTPTR_MAX - base) {
                if (total != 0) return finish();
                throw std::system_error(EFAULT, std::generic_category(), "read app0.zar: destination overflow");
            }
            const auto address = base + done;
            const auto amount = std::min({buffers[i].Length - done, storage.size() - (address & (storage.size() - 1)),
                static_cast<std::size_t>(std::min<std::uint64_t>(storage.size(), file->node.Size - cursor))});
            const auto copied = AppArchiveRead_nid_no_patch(file->node.Handle, cursor, storage.data(), amount);
            if (copied != amount) throw std::runtime_error("read app0.zar: inconsistent entry size");
            if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address), storage.data(), static_cast<std::size_t>(copied))) {
                if (total != 0) return finish();
                throw std::system_error(EFAULT, std::generic_category(), "read app0.zar: unwritable destination");
            }
            cursor += copied;
            total += copied;
            done += static_cast<std::size_t>(copied);
        }
        if (done != buffers[i].Length) break;
    }
    return finish();
}

bool AppArchiveDescriptorSeek_nid_no_patch(int descriptor, std::int64_t offset, int whence, std::int64_t* position) {
    const auto file = Attached(descriptor);
    if (!file) return false;
    if (position == nullptr) throw std::invalid_argument("AppArchiveDescriptorSeek: null position");
    std::lock_guard lock(file->mutex);
    constexpr auto limit = std::numeric_limits<std::int64_t>::max();
    std::int64_t base = 0;
    if (whence == 1) base = static_cast<std::int64_t>(file->position);
    else if (whence == 2) base = static_cast<std::int64_t>(file->node.Size);
    else if (whence != 0) throw std::invalid_argument("AppArchiveDescriptorSeek: invalid whence " + std::to_string(whence));
    if ((offset > 0 && base > limit - offset) || base + offset < 0) {
        *position = -1;
        return true;
    }
    file->position = static_cast<std::uint64_t>(base + offset);
    *position = base + offset;
    return true;
}

int AppArchiveLock_nid_no_patch(std::uint32_t handle, int* held, int operation) {
    constexpr int shared = 1;
    constexpr int exclusive = 2;
    constexpr int nonblocking = 4;
    constexpr int unlock = 8;
    const int mode = (operation & unlock) != 0 ? unlock : (operation & exclusive) != 0 ? exclusive : shared;
    std::unique_lock lock(g_lockMutex);
    const auto release = [&] {
        const auto found = g_locks.find(handle);
        if (found != g_locks.end()) {
            if (*held == exclusive) found->second.exclusive = false;
            else if (*held == shared) --found->second.shared;
            if (!found->second.exclusive && found->second.shared == 0) g_locks.erase(found);
        }
        *held = 0;
    };
    const auto busy = [&] {
        const auto found = g_locks.find(handle);
        if (found == g_locks.end()) return false;
        const int others = found->second.shared - (*held == shared ? 1 : 0);
        return (found->second.exclusive && *held != exclusive) || (mode == exclusive && others != 0);
    };
    if (mode != unlock && busy()) {
        if ((operation & nonblocking) != 0) return 35;
        if (*held != 0) {
            release();
            g_lockChanged.notify_all();
        }
        g_lockChanged.wait(lock, [&] { return !busy(); });
    }
    release();
    if (mode == exclusive) g_locks[handle].exclusive = true;
    else if (mode == shared) ++g_locks[handle].shared;
    if (mode != unlock) *held = mode;
    g_lockChanged.notify_all();
    return 0;
}

bool AppArchiveDescriptorLock_nid_no_patch(int descriptor, int operation, int* error) {
    const auto file = Attached(descriptor);
    if (!file) return false;
    std::lock_guard lock(file->lockMutex);
    *error = AppArchiveLock_nid_no_patch(file->node.Handle, &file->lock, operation);
    return true;
}

}

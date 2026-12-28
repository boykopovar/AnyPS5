//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/filesystem/operations.cpp

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using LibcxxFilesystem::Attributes;
using LibcxxFilesystem::ErrorReporter;
using LibcxxFilesystem::FileType;
using LibcxxFilesystem::Inspect;
using LibcxxFilesystem::InspectLink;
using LibcxxFilesystem::Kernel;
using LibcxxFilesystem::ReadPath;

constexpr int NoSuchFile = 2;
constexpr int Exists = 17;
constexpr int NotDirectory = 20;
constexpr int IsDirectory = 21;
constexpr int Invalid = 22;
constexpr int ReadOnlyFilesystem = 30;
constexpr int NotSupported = 45;
constexpr std::uint32_t KernelErrnoMask = 0xffffu;
constexpr std::uint16_t DefaultDirectoryMode = 0777;
constexpr std::uint32_t PermissionMask = 07777;
constexpr std::uint32_t UnknownPermissions = 0xffff;
constexpr std::uint64_t UnknownSize = UINT64_MAX;
constexpr std::int64_t NanosecondsPerSecond = 1000000000;
constexpr auto EarliestTime = static_cast<__int128>(static_cast<unsigned __int128>(1) << 127);

struct FileStatus {
    FileType type;
    std::uint32_t permissions;
};

static_assert(sizeof(FileStatus) == 8);
static_assert(offsetof(FileStatus, permissions) == 4);

bool Present(const Attributes& attributes) {
    return attributes.type != FileType::None && attributes.type != FileType::NotFound;
}

bool MakeDirectory(const std::string& path, int& error) {
    const int result = Kernel().mkdir(path.c_str(), DefaultDirectoryMode);
    if (result == 0) return true;
    const int failure = static_cast<int>(static_cast<std::uint32_t>(result) & KernelErrnoMask);
    if (failure != Exists || Inspect(path).type != FileType::Directory) error = failure;
    *__error_nid_postfix() = failure;
    return false;
}

std::optional<bool> MakeDirectories(const std::string& path, void* error, const char* caller) {
    const ErrorReporter reporter(caller, "create_directories", error, &path);
    const auto fail = [&reporter](int failure) {
        reporter.Report(failure);
        return std::nullopt;
    };
    const auto attributes = Inspect(path);
    if (attributes.type == FileType::None) return fail(attributes.error);
    if (attributes.type == FileType::Directory) return false;
    if (attributes.type != FileType::NotFound) return fail(Exists);
    const auto parent = path.substr(0, LibcxxFilesystem::ParentLength(path));
    if (!parent.empty()) {
        const auto parentAttributes = Inspect(parent);
        if (parentAttributes.type == FileType::None) return fail(parentAttributes.error);
        if (parentAttributes.type == FileType::NotFound) {
            if (parent == path) return fail(Invalid);
            if (!MakeDirectories(parent, error, caller)) return std::nullopt;
        } else if (parentAttributes.type != FileType::Directory) {
            return fail(NotDirectory);
        }
    }
    int failure = 0;
    const bool created = MakeDirectory(path, failure);
    if (failure != 0) return fail(failure);
    return created;
}

void* WriteStatus(void* result, const std::string& path, void* error, Attributes (*inspect)(const std::string&), const char* caller) {
    const auto attributes = inspect(path);
    const ErrorReporter reporter(caller, "posix_stat", error, &path);
    if (attributes.error != 0 && (error != nullptr || attributes.type != FileType::NotFound)) {
        reporter.Report(attributes.error, "failed to determine attributes for the specified path");
    }
    const std::uint32_t permissions = attributes.error == 0 ? attributes.stat.st_mode & PermissionMask : UnknownPermissions;
    auto* bytes = static_cast<unsigned char*>(result);
    if (!GuestCopyOut_nid_no_patch(bytes + offsetof(FileStatus, type), &attributes.type, sizeof(attributes.type)) ||
        !GuestCopyOut_nid_no_patch(bytes + offsetof(FileStatus, permissions), &permissions, sizeof(permissions))) {
        GuestFault_nid_no_patch(caller);
    }
    return result;
}

std::vector<std::string> ReadNames(void* directory, int& failure) {
    std::vector<std::string> names;
    while (true) {
        *__error_nid_postfix() = 0;
        const auto* const entry = readdir_nid_postfix(directory);
        if (entry == nullptr) break;
        std::string name(entry->name, entry->nameLength);
        if (name != "." && name != "..") names.push_back(std::move(name));
    }
    failure = *__error_nid_postfix();
    closedir_nid_postfix(directory);
    return names;
}

int ProtectApp0(const std::string& path) {
    try {
        std::filesystem::path directory;
        if (const int error = ResolvePathError_nid_no_patch(path.c_str(), directory)) return error;
        return HoldsApp0_nid_no_patch(directory) ? ReadOnlyFilesystem : 0;
    } catch (const std::filesystem::filesystem_error& error) {
        return FilesystemError(error.code());
    }
}

std::uint64_t RemoveAll(const std::string& path, int& failure) {
    const auto attributes = InspectLink(path);
    if (attributes.error == NoSuchFile) return 0;
    if (attributes.error != 0) {
        failure = attributes.error;
        return 0;
    }
    std::uint64_t count = 0;
    if (attributes.type == FileType::Directory) {
        failure = ProtectApp0(path);
        if (failure != 0) return 0;
        void* const directory = opendir_nid_postfix(path.c_str());
        if (directory == nullptr) {
            failure = *__error_nid_postfix();
            return 0;
        }
        const auto prefix = path.back() == '/' ? path : path + "/";
        int unreadable = 0;
        for (const auto& name : ReadNames(directory, unreadable)) {
            count += RemoveAll(prefix + name, failure);
            if (failure != 0) break;
        }
        if (failure == 0) failure = unreadable;
    }
    if (remove_nid_postfix(path.c_str()) == 0) return count + 1;
    failure = *__error_nid_postfix();
    return count;
}

}

extern "C" {

void* APS5_VABI _ZNSt3__14__fs10filesystem8__statusERKNS1_4pathEPNS_10error_codeE_nid_postfix(void* result, const void* path, void* error) {
    return WriteStatus(result, ReadPath(path, __func__).text, error, Inspect, __func__);
}

void* APS5_VABI _ZNSt3__14__fs10filesystem16__symlink_statusERKNS1_4pathEPNS_10error_codeE_nid_postfix(void* result, const void* path, void* error) {
    return WriteStatus(result, ReadPath(path, __func__).text, error, InspectLink, __func__);
}

__int128 APS5_VABI _ZNSt3__14__fs10filesystem17__last_write_timeERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "last_write_time", error, &text);
    const auto attributes = Inspect(text);
    if (attributes.error != 0) {
        reporter.Report(attributes.error);
        return EarliestTime;
    }
    return static_cast<__int128>(attributes.stat.st_mtim.tv_sec) * NanosecondsPerSecond + attributes.stat.st_mtim.tv_nsec;
}

std::uint64_t APS5_VABI _ZNSt3__14__fs10filesystem12__remove_allERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "remove_all", error, &text);
    int failure = 0;
    const auto count = RemoveAll(text, failure);
    if (failure == 0) return count;
    reporter.Report(failure);
    return UnknownSize;
}

std::uint64_t APS5_VABI _ZNSt3__14__fs10filesystem11__file_sizeERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "file_size", error, &text);
    const auto attributes = Inspect(text);
    if (attributes.type == FileType::Regular) return static_cast<std::uint64_t>(attributes.stat.st_size);
    const int kind = attributes.type == FileType::Directory ? IsDirectory : NotSupported;
    reporter.Report(attributes.error != 0 ? attributes.error : kind);
    return UnknownSize;
}

void* APS5_VABI _ZNSt3__14__fs10filesystem14__current_pathEPNS_10error_codeE_nid_postfix(void* result, void* error) {
    const ErrorReporter reporter(__func__, "current_path", error);
    std::string current;
    if (!LibcxxFilesystem::CurrentDirectory(current)) reporter.Report(*__error_nid_postfix(), "call to getcwd failed");
    LibcxxFilesystem::WritePath(result, current, LibcxxFilesystem::RecommendCapacity(current.size()), __func__);
    return result;
}

void APS5_VABI _ZNSt3__14__fs10filesystem14__current_pathERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "current_path", error, &text);
    if (chdir_nid_postfix(text.c_str()) != 0) reporter.Report(*__error_nid_postfix());
}

bool APS5_VABI _ZNSt3__14__fs10filesystem18__create_directoryERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "create_directory", error, &text);
    int failure = 0;
    const bool created = MakeDirectory(text, failure);
    if (failure != 0) reporter.Report(failure);
    return created;
}

bool APS5_VABI _ZNSt3__14__fs10filesystem20__create_directoriesERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    return MakeDirectories(ReadPath(path, __func__).text, error, __func__).value_or(false);
}

bool APS5_VABI _ZNSt3__14__fs10filesystem8__removeERKNS1_4pathEPNS_10error_codeE_nid_postfix(const void* path, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "remove", error, &text);
    if (remove_nid_postfix(text.c_str()) == 0) return true;
    const int failure = *__error_nid_postfix();
    if (failure != NoSuchFile) reporter.Report(failure);
    return false;
}

void APS5_VABI _ZNSt3__14__fs10filesystem8__renameERKNS1_4pathES4_PNS_10error_codeE_nid_postfix(const void* from, const void* to, void* error) {
    const auto source = ReadPath(from, __func__).text;
    const auto target = ReadPath(to, __func__).text;
    const ErrorReporter reporter(__func__, "rename", error, &source, &target);
    if (rename_nid_postfix(source.c_str(), target.c_str()) != 0) reporter.Report(*__error_nid_postfix());
}

bool APS5_VABI _ZNSt3__14__fs10filesystem12__equivalentERKNS1_4pathES4_PNS_10error_codeE_nid_postfix(const void* path1, const void* path2, void* error) {
    const auto first = ReadPath(path1, __func__).text;
    const auto second = ReadPath(path2, __func__).text;
    const ErrorReporter reporter(__func__, "equivalent", error, &first, &second);
    const auto firstAttributes = Inspect(first);
    const auto secondAttributes = Present(firstAttributes) ? Inspect(second) : Attributes{};
    if (!Present(secondAttributes)) {
        reporter.Report(NotSupported);
        return false;
    }
    File::FileIdentity firstIdentity{};
    File::FileIdentity secondIdentity{};
    if (!Kernel().pathIdentity(first.c_str(), &firstIdentity) || !Kernel().pathIdentity(second.c_str(), &secondIdentity)) {
        reporter.Report(NotSupported);
        return false;
    }
    return firstIdentity == secondIdentity;
}

}

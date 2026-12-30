//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/filesystem/operations.cpp

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using LibcxxFilesystem::Attributes;
using LibcxxFilesystem::ErrorReporter;
using LibcxxFilesystem::FileType;
using LibcxxFilesystem::Inspect;
using LibcxxFilesystem::InspectLink;
using LibcxxFilesystem::Kernel;
using LibcxxFilesystem::ReadPath;

constexpr int IoError = 5;
constexpr int BadDescriptor = 9;
constexpr int Exists = 17;
constexpr int NotDirectory = 20;
constexpr int IsDirectory = 21;
constexpr int NotSupported = 45;
constexpr int FunctionNotSupported = 78;
constexpr int Overflow = 84;
constexpr std::size_t GuestSymlinkMax = 1024;
constexpr std::uint32_t KernelErrnoMask = 0xffffu;
constexpr std::size_t CopyBlock = 0x10000;

constexpr int OpenSourceFlags = 0x4;
constexpr int OpenTargetFlags = 0x1;
constexpr int OpenCreateFlag = 0x200;

constexpr std::uint16_t OptionNone = 0;
constexpr std::uint16_t OptionSkipExisting = 1;
constexpr std::uint16_t OptionOverwriteExisting = 2;
constexpr std::uint16_t OptionUpdateExisting = 4;
constexpr std::uint16_t OptionRecursive = 8;
constexpr std::uint16_t OptionCopySymlinks = 16;
constexpr std::uint16_t OptionSkipSymlinks = 32;
constexpr std::uint16_t OptionDirectoriesOnly = 64;
constexpr std::uint16_t OptionCreateSymlinks = 128;
constexpr std::uint16_t OptionCreateHardLinks = 256;
constexpr std::uint16_t OptionInRecursiveCopy = 512;

class Descriptor {
public:
    explicit Descriptor(int value) : value(value) {}
    ~Descriptor() {
        if (value < 0) return;
        try {
            Kernel().close(value);
        } catch (const std::exception&) {
        }
    }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;

    int Value() const { return value; }

private:
    int value;
};

class Directory {
public:
    explicit Directory(const std::string& path) : handle(opendir_nid_postfix(path.c_str())) {}
    ~Directory() {
        if (handle != nullptr) closedir_nid_postfix(handle);
    }
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;

    bool Good() const { return handle != nullptr; }

    bool Next(std::string& name) {
        while (const auto* const entry = readdir_nid_postfix(handle)) {
            name.assign(entry->name, entry->nameLength);
            if (name != "." && name != "..") return true;
        }
        return false;
    }

private:
    void* handle;
};

int KernelFailure(std::int64_t result) {
    const int failure = static_cast<int>(static_cast<std::uint32_t>(result) & KernelErrnoMask);
    *__error_nid_postfix() = failure;
    return failure;
}

bool Present(const Attributes& attributes) {
    return attributes.type != FileType::None && attributes.type != FileType::NotFound;
}

bool Other(const Attributes& attributes) {
    return Present(attributes) && attributes.type != FileType::Regular && attributes.type != FileType::Directory &&
        attributes.type != FileType::Symlink;
}

bool SameStat(const FileStat& first, const FileStat& second) {
    return first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}

bool SameFile(const std::string& first, const Attributes& firstAttributes, const std::string& second, const Attributes& secondAttributes) {
    if (!Present(firstAttributes) || !Present(secondAttributes) || firstAttributes.type != secondAttributes.type) return false;
    if (firstAttributes.type != FileType::Symlink) {
        File::FileIdentity firstIdentity{};
        File::FileIdentity secondIdentity{};
        if (Kernel().pathIdentity(first.c_str(), &firstIdentity) && Kernel().pathIdentity(second.c_str(), &secondIdentity)) {
            return firstIdentity == secondIdentity;
        }
    }
    return SameStat(firstAttributes.stat, secondAttributes.stat);
}

std::string Join(const std::string& directory, const std::string& name) {
    return directory.empty() || directory.back() == '/' ? directory + name : directory + "/" + name;
}

bool Newer(const FileStat& first, const FileStat& second) {
    if (first.st_mtim.tv_sec != second.st_mtim.tv_sec) return first.st_mtim.tv_sec > second.st_mtim.tv_sec;
    return first.st_mtim.tv_nsec > second.st_mtim.tv_nsec;
}

bool CopyContents(int source, int target) {
    std::vector<std::byte> buffer(CopyBlock);
    while (true) {
        const auto count = Kernel().read(source, buffer.data(), buffer.size());
        if (count <= 0) return count == 0;
        for (std::int64_t done = 0; done < count;) {
            const auto written = Kernel().write(target, buffer.data() + done, static_cast<std::size_t>(count - done));
            if (written <= 0) return false;
            done += written;
        }
    }
}

std::optional<bool> CopyFile(const std::string& from, const std::string& to, std::uint16_t options, void* error, const char* caller) {
    const ErrorReporter reporter(caller, "copy_file", error, &to, &from);
    const auto fail = [&reporter](int failure) {
        reporter.Report(failure);
        return std::nullopt;
    };
    const Descriptor source(Kernel().open(from.c_str(), OpenSourceFlags, 0));
    if (source.Value() < 0) return fail(KernelFailure(source.Value()));
    Attributes sourceAttributes;
    if (const int result = Kernel().fstat(source.Value(), &sourceAttributes.stat); result != 0) return fail(KernelFailure(result));
    sourceAttributes.type = LibcxxFilesystem::TypeOfMode(sourceAttributes.stat.st_mode);
    if (sourceAttributes.type != FileType::Regular) return fail(NotSupported);

    const auto targetAttributes = Inspect(to);
    if (targetAttributes.type == FileType::None) return fail(targetAttributes.error);
    const bool exists = Present(targetAttributes);
    if (exists) {
        if (targetAttributes.type != FileType::Regular) return fail(NotSupported);
        if (SameStat(sourceAttributes.stat, targetAttributes.stat)) return fail(Exists);
        if ((options & OptionSkipExisting) != 0) return false;
        if ((options & OptionUpdateExisting) != 0) {
            if (!Newer(sourceAttributes.stat, targetAttributes.stat)) return false;
        } else if ((options & OptionOverwriteExisting) == 0) {
            return fail(Exists);
        }
    }

    const auto mode = sourceAttributes.stat.st_mode;
    const Descriptor target(Kernel().open(to.c_str(), exists ? OpenTargetFlags : OpenTargetFlags | OpenCreateFlag, mode));
    if (target.Value() < 0) return fail(KernelFailure(target.Value()));
    FileStat opened{};
    if (const int result = Kernel().fstat(target.Value(), &opened); result != 0) return fail(KernelFailure(result));
    if (exists) {
        if (!SameStat(targetAttributes.stat, opened)) return fail(BadDescriptor);
        if (const int result = Kernel().fchmod(target.Value(), mode); result != 0) return fail(KernelFailure(result));
        if (const int result = Kernel().ftruncate(target.Value(), 0); result != 0) return fail(KernelFailure(result));
    }
    if (!CopyContents(source.Value(), target.Value())) return fail(IoError);
    return true;
}

bool CreateDirectoryLike(const std::string& path, const std::string& model, void* error, const char* caller) {
    const ErrorReporter reporter(caller, "create_directory", error, &path, &model);
    const auto attributes = Inspect(model);
    if (attributes.type == FileType::None) {
        reporter.Report(attributes.error);
        return false;
    }
    if (attributes.type != FileType::Directory) {
        reporter.Report(NotDirectory, "the specified attribute path is invalid");
        return false;
    }
    if (Kernel().posixMkdir(path.c_str(), attributes.stat.st_mode) == 0) return true;
    const int failure = *__error_nid_postfix();
    if (failure == Exists && Inspect(path).type == FileType::Directory) return true;
    reporter.Report(failure);
    return false;
}

const FilesystemLinkForwards_nid_no_patch& LinkCalls() {
    const auto* forwards = RegisteredFilesystemLinkForwards_nid_no_patch();
    if (forwards == nullptr) throw std::runtime_error("libc++ filesystem: libkernel_sys link calls are not registered");
    return *forwards;
}

bool CreateLink(const FilesystemLinkForwards_nid_no_patch& calls, const std::string& from, const std::string& to,
                bool symbolic, void* error, const char* caller) {
    const ErrorReporter reporter(caller, symbolic ? "create_symlink" : "create_hard_link", error, &from, &to);
    const auto create = symbolic ? calls.symlink : calls.link;
    if (create(from.c_str(), to.c_str()) == 0) return true;
    reporter.Report(*__error_nid_postfix());
    return false;
}

bool CopySymlink(const std::string& from, const std::string& to, void* error, const char* caller) {
    const auto& calls = LinkCalls();
    const ErrorReporter reporter(caller, "read_symlink", error, &from);
    std::array<char, GuestSymlinkMax + 1> buffer;
    const auto count = calls.readlink(from.c_str(), buffer.data(), buffer.size());
    if (count < 0) {
        reporter.Report(*__error_nid_postfix());
        return false;
    }
    if (static_cast<std::size_t>(count) >= buffer.size()) {
        reporter.Report(Overflow);
        return false;
    }
    const std::string target(buffer.data(), static_cast<std::size_t>(count));
    return CreateLink(calls, target, to, true, error, caller);
}

bool Copy(const std::string& from, const std::string& to, std::uint16_t options, void* error, const char* caller);

bool CopyDirectory(const std::string& from, const std::string& to, bool create, std::uint16_t options, void* error, const char* caller) {
    if (create && !CreateDirectoryLike(to, from, error, caller)) return false;
    const ErrorReporter reporter(caller, "directory_iterator::directory_iterator(...)", error, &from);
    Directory directory(from);
    if (!directory.Good()) {
        reporter.Report(*__error_nid_postfix());
        return false;
    }
    std::string name;
    *__error_nid_postfix() = 0;
    bool more = directory.Next(name);
    if (const int failure = *__error_nid_postfix(); !more && failure != 0) {
        reporter.Report(failure);
        return false;
    }
    for (; more; more = directory.Next(name)) {
        if (!Copy(Join(from, name), Join(to, name), options | OptionInRecursiveCopy, error, caller)) return false;
    }
    return true;
}

bool Copy(const std::string& from, const std::string& to, std::uint16_t options, void* error, const char* caller) {
    const ErrorReporter reporter(caller, "copy", error, &from, &to);
    const auto fail = [&reporter](int failure) {
        reporter.Report(failure);
        return false;
    };
    const bool inspectLinks = (options & (OptionCreateSymlinks | OptionSkipSymlinks)) != 0;
    const auto source = inspectLinks || (options & OptionCopySymlinks) != 0 ? InspectLink(from) : Inspect(from);
    if (source.error != 0) return fail(source.error);
    const auto target = inspectLinks ? InspectLink(to) : Inspect(to);
    if (target.type == FileType::None) return fail(target.error);
    if (Other(source) || Other(target) || (source.type == FileType::Directory && target.type == FileType::Regular) ||
        SameFile(from, source, to, target)) {
        return fail(FunctionNotSupported);
    }

    if (source.type == FileType::Symlink) {
        if ((options & OptionSkipSymlinks) != 0) return true;
        if (Present(target)) return fail(Exists);
        return CopySymlink(from, to, error, caller);
    }
    if (source.type == FileType::Regular) {
        if ((options & OptionDirectoriesOnly) != 0) return true;
        if ((options & OptionCreateSymlinks) != 0) return CreateLink(LinkCalls(), from, to, true, error, caller);
        if ((options & OptionCreateHardLinks) != 0) return CreateLink(LinkCalls(), from, to, false, error, caller);
        const auto destination = target.type == FileType::Directory ? Join(to, from.substr(from.rfind('/') + 1)) : to;
        return CopyFile(from, destination, options, error, caller).has_value();
    }
    if ((options & OptionCreateSymlinks) != 0) return fail(IsDirectory);
    if ((options & OptionRecursive) == 0 && options != OptionNone) return true;
    return CopyDirectory(from, to, !Present(target), options, error, caller);
}

}

extern "C" {

void APS5_VABI _ZNSt3__14__fs10filesystem6__copyERKNS1_4pathES4_NS1_12copy_optionsEPNS_10error_codeE_nid_postfix(const void* from, const void* to, std::uint16_t options, void* error) {
    const auto source = ReadPath(from, __func__).text;
    const auto target = ReadPath(to, __func__).text;
    Copy(source, target, options, error, __func__);
}

bool APS5_VABI _ZNSt3__14__fs10filesystem11__copy_fileERKNS1_4pathES4_NS1_12copy_optionsEPNS_10error_codeE_nid_postfix(const void* from, const void* to, std::uint16_t options, void* error) {
    const auto source = ReadPath(from, __func__).text;
    const auto target = ReadPath(to, __func__).text;
    return CopyFile(source, target, options, error, __func__).value_or(false);
}

}

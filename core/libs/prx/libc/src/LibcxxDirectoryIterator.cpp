//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/filesystem/directory_iterator.cpp

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestDirectory.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
}

namespace {

using LibcxxFilesystem::ErrorReporter;
using LibcxxFilesystem::FileType;
using LibcxxFilesystem::ReadPath;

constexpr int PermissionDenied = 13;
constexpr std::uint8_t FollowSymlinks = 1;
constexpr std::uint8_t SkipPermissionDenied = 2;
constexpr std::uint32_t UnknownPermissions = 0xffff;
constexpr std::uint64_t UnknownSize = UINT64_MAX;

enum class CacheType : std::uint8_t {
    Empty = 0,
    IteratedSymlink = 1,
    IteratedNonSymlink = 2,
};

struct alignas(16) DirectoryEntry {
    std::array<unsigned char, 24> path {};
    std::uint64_t padding = 0;
    std::uint64_t size = UnknownSize;
    std::uint64_t links = UnknownSize;
    std::uint64_t writeTimeLow = 0;
    std::int64_t writeTimeHigh = INT64_MIN;
    std::uint32_t symlinkPermissions = UnknownPermissions;
    std::uint32_t permissions = UnknownPermissions;
    FileType type = FileType::None;
    CacheType cache = CacheType::Empty;
};

static_assert(sizeof(DirectoryEntry) == 80);
static_assert(alignof(DirectoryEntry) == 16);
static_assert(offsetof(DirectoryEntry, size) == 32);
static_assert(offsetof(DirectoryEntry, writeTimeLow) == 48);
static_assert(offsetof(DirectoryEntry, symlinkPermissions) == 64);
static_assert(offsetof(DirectoryEntry, type) == 72);
static_assert(offsetof(DirectoryEntry, cache) == 73);

FileType TypeOfEntry(std::uint8_t type) {
    switch (type) {
        case 1: return FileType::Fifo;
        case 2: return FileType::Character;
        case 4: return FileType::Directory;
        case 6: return FileType::Block;
        case 8: return FileType::Regular;
        case 10: return FileType::Symlink;
        case 12: return FileType::Socket;
        default: return FileType::None;
    }
}

class Stream {
public:
    Stream(const std::string& directory, std::uint8_t options, int& failure) : root(directory), handle(opendir_nid_postfix(directory.c_str())) {
        if (handle == nullptr) {
            const int value = *__error_nid_postfix();
            if (value != PermissionDenied || (options & SkipPermissionDenied) == 0) failure = value;
            return;
        }
        Advance(failure);
    }

    ~Stream() {
        Close();
        LibcxxFilesystem::ReleasePath(entry.path.data());
    }

    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    bool Advance(int& failure) {
        while (true) {
            *__error_nid_postfix() = 0;
            const auto* const next = readdir_nid_postfix(handle);
            if (next == nullptr) {
                failure = *__error_nid_postfix();
                Close();
                return false;
            }
            const std::string name(next->name, next->nameLength);
            if (name == "." || name == "..") continue;
            Assign(name, TypeOfEntry(next->type));
            return true;
        }
    }

    bool Good() const { return handle != nullptr; }
    const std::string& Root() const { return root; }
    const std::string& Path() const { return path; }
    const DirectoryEntry* Current() const { return &entry; }

    FileType LinkType(int& failure) const {
        if (entry.cache != CacheType::Empty) return entry.type;
        return Checked(LibcxxFilesystem::InspectLink(path), failure);
    }

    FileType TargetType(int& failure) const {
        if (entry.cache == CacheType::IteratedNonSymlink) return entry.type;
        return Checked(LibcxxFilesystem::Inspect(path), failure);
    }

private:
    static FileType Checked(const LibcxxFilesystem::Attributes& attributes, int& failure) {
        if (attributes.type == FileType::None) failure = attributes.error;
        return attributes.type;
    }

    void Assign(const std::string& name, FileType type) {
        path = root.empty() || root.back() == '/' ? root + name : root + "/" + name;
        DirectoryEntry next;
        LibcxxFilesystem::WritePath(next.path.data(), path, LibcxxFilesystem::RecommendCapacity(path.size()), __func__);
        next.type = type;
        if (type == FileType::Symlink) next.cache = CacheType::IteratedSymlink;
        else if (type != FileType::None) next.cache = CacheType::IteratedNonSymlink;
        LibcxxFilesystem::ReleasePath(entry.path.data());
        entry = next;
    }

    void Close() {
        if (handle != nullptr) closedir_nid_postfix(handle);
        handle = nullptr;
    }

    std::string root;
    std::string path;
    void* handle;
    DirectoryEntry entry;
};

struct Control {
    LibcxxWeakCount count;
    std::vector<std::unique_ptr<Stream>> streams;
    std::uint8_t options;
};

struct Iterator {
    void* implementation;
    Control* control;
    bool recursion;
};

static_assert(offsetof(Iterator, control) == 8);
static_assert(offsetof(Iterator, recursion) == 16);

struct ControlVtable {
    std::ptrdiff_t offset;
    const LibcException::TypeRecord* type;
    void (APS5_VABI* destroy)(Control*);
    void (APS5_VABI* deleteObject)(Control*);
    void (APS5_VABI* onZeroShared)(Control*);
    const void* (APS5_VABI* deleter)(const void*, const std::type_info*);
    void (APS5_VABI* onZeroSharedWeak)(Control*);
};

void APS5_VABI DestroyControl(Control* self) {
    self->~Control();
}

void APS5_VABI FreeControl(Control* self) {
    self->~Control();
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI CloseStreams(Control* self) {
    self->streams.clear();
}

const LibcException::TypeRecord controlType {
    reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix) + 2,
    "NSt3__120__shared_ptr_emplaceINS_4__fs10filesystem12__dir_streamENS_9allocatorIS3_EEEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__119__shared_weak_countE_nid_postfix),
};

const ControlVtable controlVtable {
    0, &controlType, DestroyControl, FreeControl, CloseStreams,
    _ZNKSt3__119__shared_weak_count13__get_deleterERKSt9type_info_nid_postfix, FreeControl,
};

Control* MakeControl(std::unique_ptr<Stream> stream, std::uint8_t options) {
    std::vector<std::unique_ptr<Stream>> streams;
    streams.push_back(std::move(stream));
    return new (_Znwm_nid_postfix(sizeof(Control))) Control{{&controlVtable.destroy, 0, 0}, std::move(streams), options};
}

template <typename Value>
void WriteField(void* self, std::size_t offset, const Value& value) {
    if (!GuestCopyOut_nid_no_patch(static_cast<unsigned char*>(self) + offset, &value, sizeof(value))) GuestFault_nid_no_patch(__func__);
}

template <typename Value>
Value ReadField(const void* self, std::size_t offset) {
    Value value {};
    if (!GuestCopyIn_nid_no_patch(&value, static_cast<const unsigned char*>(self) + offset, sizeof(value))) GuestFault_nid_no_patch(__func__);
    return value;
}

void Attach(void* self, Control* control) {
    WriteField<void*>(self, offsetof(Iterator, implementation), control == nullptr ? nullptr : &control->streams);
    WriteField(self, offsetof(Iterator, control), control);
}

Control& ControlOf(const void* self) {
    auto* const control = ReadField<Control*>(self, offsetof(Iterator, control));
    if (control == nullptr) _ZSt18_Xinvalid_argumentPKc_nid_postfix("libc++ filesystem: end directory iterator");
    return *control;
}

void Reset(void* self) {
    auto& control = ControlOf(self);
    Attach(self, nullptr);
    if (std::atomic_ref<std::uint64_t>(control.count.sharedOwners).fetch_sub(1, std::memory_order_acq_rel) != 0) return;
    controlVtable.onZeroShared(&control);
    _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&control.count);
}

bool RecursionPending(const void* self) {
    return ReadField<std::uint8_t>(self, offsetof(Iterator, recursion)) != 0;
}

void SetRecursion(void* self, bool pending) {
    WriteField<std::uint8_t>(self, offsetof(Iterator, recursion), pending);
}

std::string AtRoot(const std::string& root) {
    return "at root \"" + root + "\"";
}

void AdvanceRecursive(void* self, const ErrorReporter& reporter) {
    auto& streams = ControlOf(self).streams;
    while (!streams.empty()) {
        int failure = 0;
        if (streams.back()->Advance(failure)) return;
        if (failure != 0) {
            const auto root = streams.back()->Root();
            Reset(self);
            reporter.Report(failure, AtRoot(root).c_str());
            return;
        }
        streams.pop_back();
    }
    Reset(self);
}

enum class Recursion {
    Entered,
    Skipped,
    Failed,
};

Recursion EnterDirectory(void* self, const ErrorReporter& reporter) {
    auto& control = ControlOf(self);
    const auto& current = *control.streams.back();
    int failure = 0;
    const auto type = (control.options & FollowSymlinks) != 0 ? current.TargetType(failure) : current.LinkType(failure);
    if (failure == 0 && type == FileType::Directory) {
        auto next = std::make_unique<Stream>(current.Path(), control.options, failure);
        if (next->Good()) {
            control.streams.push_back(std::move(next));
            return Recursion::Entered;
        }
    }
    if (failure == 0 || (failure == PermissionDenied && (control.options & SkipPermissionDenied) != 0)) return Recursion::Skipped;
    const auto detail = "attempting recursion into \"" + current.Path() + "\"";
    Reset(self);
    reporter.Report(failure, detail.c_str());
    return Recursion::Failed;
}

}

extern "C" {

void APS5_VABI _ZNSt3__14__fs10filesystem18directory_iteratorC2ERKNS1_4pathEPNS_10error_codeENS1_17directory_optionsE_nid_postfix(void* self, const void* path, void* error, std::uint8_t options) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "directory_iterator::directory_iterator(...)", error, &text);
    Attach(self, nullptr);
    int failure = 0;
    auto stream = std::make_unique<Stream>(text, options, failure);
    if (stream->Good()) Attach(self, MakeControl(std::move(stream), options));
    else if (failure != 0) reporter.Report(failure);
}

void* APS5_VABI _ZNSt3__14__fs10filesystem18directory_iterator11__incrementEPNS_10error_codeE_nid_postfix(void* self, void* error) {
    const ErrorReporter reporter(__func__, "directory_iterator::operator++()", error);
    auto& stream = *ControlOf(self).streams.back();
    int failure = 0;
    if (stream.Advance(failure)) return self;
    const auto root = stream.Root();
    Reset(self);
    if (failure != 0) reporter.Report(failure, AtRoot(root).c_str());
    return self;
}

const void* APS5_VABI _ZNKSt3__14__fs10filesystem18directory_iterator13__dereferenceEv_nid_postfix(const void* self) {
    return ControlOf(self).streams.back()->Current();
}

void APS5_VABI _ZNSt3__14__fs10filesystem28recursive_directory_iteratorC2ERKNS1_4pathENS1_17directory_optionsEPNS_10error_codeE_nid_postfix(void* self, const void* path, std::uint8_t options, void* error) {
    const auto text = ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "recursive_directory_iterator", error, &text);
    Attach(self, nullptr);
    SetRecursion(self, true);
    int failure = 0;
    auto stream = std::make_unique<Stream>(text, options, failure);
    if (failure != 0) reporter.Report(failure);
    else if (stream->Good()) Attach(self, MakeControl(std::move(stream), options));
}

void* APS5_VABI _ZNSt3__14__fs10filesystem28recursive_directory_iterator11__incrementEPNS_10error_codeE_nid_postfix(void* self, void* error) {
    const ErrorReporter reporter(__func__, "recursive_directory_iterator::operator++()", error);
    if (RecursionPending(self) && EnterDirectory(self, reporter) != Recursion::Skipped) return self;
    SetRecursion(self, true);
    AdvanceRecursive(self, reporter);
    return self;
}

const void* APS5_VABI _ZNKSt3__14__fs10filesystem28recursive_directory_iterator13__dereferenceEv_nid_postfix(const void* self) {
    return ControlOf(self).streams.back()->Current();
}

int APS5_VABI _ZNKSt3__14__fs10filesystem28recursive_directory_iterator5depthEv_nid_postfix(const void* self) {
    return static_cast<int>(ControlOf(self).streams.size()) - 1;
}

}

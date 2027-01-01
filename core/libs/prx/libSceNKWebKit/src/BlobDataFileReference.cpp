// Derived from Source/WebCore/platform/network/BlobDataFileReference.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WTF/wtf/FileSystem.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2007-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2015 Canon Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestFilesystemPrimitives.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceNKWebKit/include/BlobDataFileReferenceExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ReturnedSeconds.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::BlobDataFileReference;
using NKWebKit::WebCoreAbi::BlobDataFileReferenceRef;
using NKWebKit::WebCoreAbi::ReturnedPair;
using NKWebKit::WtfAbi::CString;
using NKWebKit::WtfAbi::String;

struct FileMetadata {
    double modificationTime;
    long long length;
};

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

template<class Reference>
Reference& Checked(Reference* self, const char* caller) {
    if (!self) throw std::invalid_argument(std::string("WebCore::BlobDataFileReference::") + caller + ": null this");
    if constexpr (std::is_const_v<Reference>)
        RequireReadable(self, sizeof(*self), caller);
    else
        RequireWritable(self, sizeof(*self), caller);
    return *self;
}

const String& CheckedPath(const String* path, const char* caller) {
    if (!path) throw std::invalid_argument(std::string("WebCore::BlobDataFileReference::") + caller + ": null path");
    RequireReadable(path, sizeof(*path), caller);
    if (const auto* impl = ReadGuest(&path->impl, caller)) static_cast<void>(ReadGuest(&impl->refCount, caller));
    return *path;
}

bool IsNull(const String& string, const char* caller) {
    return !ReadGuest(&string.impl, caller);
}

bool IsEmpty(const String& string, const char* caller) {
    const auto* impl = ReadGuest(&string.impl, caller);
    return !impl || !ReadGuest(&impl->length, caller);
}

CString FileSystemRepresentation(const String& path) {
    return _ZNK3WTF6String4utf8ENS_14ConversionModeE(&path, 0);
}

const char* Data(const CString& representation) {
    return representation.buffer ? reinterpret_cast<const char*>(representation.buffer + 1) : nullptr;
}

double ModificationSeconds(const KernelTimespec& time) {
    auto seconds = static_cast<std::int64_t>(time.tv_sec);
    if (seconds < 0 && time.tv_nsec > 0) ++seconds;
    return static_cast<double>(seconds);
}

std::optional<FileMetadata> FileMetadataFollowingSymlinks(const String& path, const char* caller) {
    if (IsEmpty(path, caller)) return std::nullopt;
    const auto representation = FileSystemRepresentation(path);
    const char* data = Data(representation);
    if (!data) return std::nullopt;
    FileStat status{};
    if (stat_nid_postfix(data, &status) != 0) return std::nullopt;
    const bool regular = GuestFilesystem::TypeOfMode(status.st_mode) == GuestFilesystem::TypeRegular;
    return FileMetadata{ModificationSeconds(status.st_mtim), regular ? static_cast<long long>(status.st_size) : 0};
}

bool DeleteFile(const String& path) {
    const auto representation = FileSystemRepresentation(path);
    const char* data = Data(representation);
    if (!data) return false;
    FileStat status{};
    if (lstat_nid_postfix(data, &status) != 0) return false;
    if (GuestFilesystem::TypeOfMode(status.st_mode) == GuestFilesystem::TypeDirectory) return false;
    return unlink_nid_postfix(data) == 0;
}

const void* const Vtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<const void*>(&_ZN7WebCore21BlobDataFileReferenceD1Ev),
    reinterpret_cast<const void*>(&_ZN7WebCore21BlobDataFileReferenceD0Ev),
    reinterpret_cast<const void*>(&_ZN7WebCore21BlobDataFileReference20prepareForFileAccessEv),
    reinterpret_cast<const void*>(&_ZN7WebCore21BlobDataFileReference16revokeFileAccessEv),
};

void Construct(BlobDataFileReference* self, const String* path, const String* replacementPath, const char* caller) {
    auto& object = Checked(self, caller);
    const auto& source = CheckedPath(path, caller);
    const auto& replacement = CheckedPath(replacementPath, caller);
    const void* const* const vtable = &Vtable[2];
    WriteGuest(&object.vtable, vtable, caller);
    WriteGuest(&object.refCount, decltype(object.refCount){1}, caller);
    new (&object.path) String(source);
    new (&object.replacementPath) String(replacement);
    WriteGuest(&object.size, std::uint64_t{0}, caller);
    WriteGuest(&object.expectedModificationTime, std::numeric_limits<double>::quiet_NaN(), caller);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore21BlobDataFileReferenceC1ERKN3WTF6StringES4_(BlobDataFileReference* self, const String* path, const String* replacementPath) {
    Construct(self, path, replacementPath, __func__);
}

void APS5_VABI _ZN7WebCore21BlobDataFileReferenceC2ERKN3WTF6StringES4_(BlobDataFileReference* self, const String* path, const String* replacementPath) {
    Construct(self, path, replacementPath, __func__);
}

void APS5_VABI _ZN7WebCore21BlobDataFileReferenceD1Ev(BlobDataFileReference* self) {
    const char* const caller = __func__;
    auto& object = Checked(self, caller);
    const void* const* const vtable = &Vtable[2];
    WriteGuest(&object.vtable, vtable, caller);
    if (!IsNull(object.replacementPath, caller)) DeleteFile(object.replacementPath);
    object.replacementPath.~String();
    object.path.~String();
}

void APS5_VABI _ZN7WebCore21BlobDataFileReferenceD2Ev(BlobDataFileReference* self) {
    _ZN7WebCore21BlobDataFileReferenceD1Ev(self);
}

void APS5_VABI _ZN7WebCore21BlobDataFileReferenceD0Ev(BlobDataFileReference* self) {
    _ZN7WebCore21BlobDataFileReferenceD1Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

BlobDataFileReferenceRef APS5_VABI _ZN7WebCore21BlobDataFileReference6createERKN3WTF6StringES4_(const String* path, const String* replacementPath) {
    const char* const caller = __func__;
    CheckedPath(path, caller);
    CheckedPath(replacementPath, caller);
    auto* object = static_cast<BlobDataFileReference*>(_ZN3WTF10fastMallocEm(sizeof(BlobDataFileReference)));
    Construct(object, path, replacementPath, caller);
    return BlobDataFileReferenceRef(object);
}

const String* APS5_VABI _ZN7WebCore21BlobDataFileReference4pathEv(BlobDataFileReference* self) {
    const char* const caller = __func__;
    const auto& object = Checked(static_cast<const BlobDataFileReference*>(self), caller);
    return IsNull(object.replacementPath, caller) ? &object.path : &object.replacementPath;
}

ReturnedPair APS5_VABI _ZN7WebCore21BlobDataFileReference24expectedModificationTimeEv(void* first, const void* second) {
    const char* const caller = __func__;
    return NKWebKit::WebCoreAbi::ReturnSeconds(first, second, [caller](const void* reference) {
        const auto& object = Checked(static_cast<const BlobDataFileReference*>(reference), caller);
        const double time = ReadGuest(&object.expectedModificationTime, caller);
        return std::isnan(time) ? std::nullopt : std::optional(time);
    });
}

void APS5_VABI _ZN7WebCore21BlobDataFileReference26startTrackingModificationsEv(BlobDataFileReference* self) {
    const char* const caller = __func__;
    auto& object = Checked(self, caller);
    auto metadata = FileMetadataFollowingSymlinks(object.path, caller);
    if (!metadata) return;
    WriteGuest(&object.expectedModificationTime, metadata->modificationTime, caller);
    if (!IsNull(object.replacementPath, caller)) {
        metadata = FileMetadataFollowingSymlinks(object.replacementPath, caller);
        if (!metadata) return;
    }
    WriteGuest(&object.size, static_cast<std::uint64_t>(metadata->length), caller);
}

void APS5_VABI _ZN7WebCore21BlobDataFileReference20prepareForFileAccessEv(BlobDataFileReference* self) {
    Checked(static_cast<const BlobDataFileReference*>(self), __func__);
}

void APS5_VABI _ZN7WebCore21BlobDataFileReference16revokeFileAccessEv(BlobDataFileReference* self) {
    Checked(static_cast<const BlobDataFileReference*>(self), __func__);
}

}

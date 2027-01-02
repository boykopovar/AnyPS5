// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/FileHandle.cpp
/*
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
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

#include "prx/libSceNKWebKit/include/FileHandleExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <cstdarg>
#include <cstddef>
#include <memory>
#include <new>
#include <utility>
#include <vector>

using NKWebKit::WtfAbi::String;

namespace NKWebKit::WebCoreAbi {
namespace {

constexpr int GuestEintr = 4;

template<typename TOperation>
int RetryInterrupted(TOperation&& operation) {
    do {
        const int count = static_cast<int>(operation());
        if (count >= 0) return count;
    } while (*__error_nid_postfix() == GuestEintr);
    return -1;
}

}  // namespace

FileHandle::FileHandle(const String& pathToOpen, std::int32_t openMode) : path(pathToOpen), mode(openMode) {}

FileHandle::FileHandle(const String& pathToOpen, std::int32_t openMode, std::uint32_t fileLockMode)
    : path(pathToOpen), mode(openMode), lockMode(fileLockMode), shouldLock(1) {}

FileHandle::FileHandle(FileHandle&& other) noexcept
    : path(std::move(other.path)), mode(other.mode), handle(std::exchange(other.handle, InvalidHandle)) {}

FileHandle& FileHandle::operator=(FileHandle&& other) {
    Close();
    String movedPath(std::move(other.path));
    path = std::move(movedPath);
    mode = other.mode;
    handle = std::exchange(other.handle, InvalidHandle);
    if (ProgramWebKitVersion() == WebKitVersion::V610) return *this;
    shouldLock = other.shouldLock;
    lockMode = other.lockMode;
    return *this;
}

FileHandle::~FileHandle() {
    Close();
}

bool FileHandle::Open() {
    if (!path.impl || !path.impl->length) return false;
    if (handle == InvalidHandle) {
        handle = shouldLock ? _ZN3WTF14FileSystemImpl15openAndLockFileERKNS_6StringENS0_12FileOpenModeENS_9OptionSetINS0_12FileLockModeEEE(path, mode, lockMode)
                            : _ZN3WTF14FileSystemImpl8openFileERKNS_6StringENS0_12FileOpenModeENS0_20FileAccessPermissionEb(path, mode, true, false);
    }
    return handle != InvalidHandle;
}

void FileHandle::Close() {
    if (shouldLock && handle != InvalidHandle) _ZN3WTF14FileSystemImpl18unlockAndCloseFileEi(handle);
    else _ZN3WTF14FileSystemImpl9closeFileERi(handle);
}

int FileHandle::Write(const void* data, int length) {
    if (!Open()) return -1;
    return RetryInterrupted([&] { return write_nid_postfix(handle, static_cast<const char*>(data), static_cast<std::size_t>(length)); });
}

}  // namespace NKWebKit::WebCoreAbi

using namespace NKWebKit::WebCoreAbi;

#ifdef _WIN32
using GuestArguments = __builtin_sysv_va_list;
#define StartGuestArguments(arguments, last) __builtin_sysv_va_start(arguments, last)
#define CopyGuestArguments(target, source) __builtin_sysv_va_copy(target, source)
#define EndGuestArguments(arguments) __builtin_sysv_va_end(arguments)
#else
using GuestArguments = std::va_list;
#define StartGuestArguments(arguments, last) va_start(arguments, last)
#define CopyGuestArguments(target, source) va_copy(target, source)
#define EndGuestArguments(arguments) va_end(arguments)
#endif

extern "C" {

void APS5_VABI _ZN7WebCore10FileHandleC1Ev(NKWebKit::WebCoreAbi::FileHandle* self) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle;
}

void APS5_VABI _ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE(NKWebKit::WebCoreAbi::FileHandle* self, const NKWebKit::WtfAbi::String& path, std::int32_t mode) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(NKWebKit::CheckedGuest(&path, __func__), mode);
}

void APS5_VABI _ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE(NKWebKit::WebCoreAbi::FileHandle* self, const NKWebKit::WtfAbi::String& path, std::int32_t mode, std::uint32_t lockMode) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(NKWebKit::CheckedGuest(&path, __func__), mode, lockMode);
}

void APS5_VABI _ZN7WebCore10FileHandleC1EOS0_(NKWebKit::WebCoreAbi::FileHandle* self, NKWebKit::WebCoreAbi::FileHandle& other) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(std::move(NKWebKit::CheckedGuest(&other, __func__)));
}

void APS5_VABI _ZN7WebCore10FileHandleC2Ev(NKWebKit::WebCoreAbi::FileHandle* self) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle;
}

void APS5_VABI _ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE(NKWebKit::WebCoreAbi::FileHandle* self, const NKWebKit::WtfAbi::String& path, std::int32_t mode) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(NKWebKit::CheckedGuest(&path, __func__), mode);
}

void APS5_VABI _ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE(NKWebKit::WebCoreAbi::FileHandle* self, const NKWebKit::WtfAbi::String& path, std::int32_t mode, std::uint32_t lockMode) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(NKWebKit::CheckedGuest(&path, __func__), mode, lockMode);
}

void APS5_VABI _ZN7WebCore10FileHandleC2EOS0_(NKWebKit::WebCoreAbi::FileHandle* self, NKWebKit::WebCoreAbi::FileHandle& other) {
    new (&NKWebKit::CheckedGuest(self, __func__)) FileHandle(std::move(NKWebKit::CheckedGuest(&other, __func__)));
}

void APS5_VABI _ZN7WebCore10FileHandleD1Ev(NKWebKit::WebCoreAbi::FileHandle* self) {
    std::destroy_at(&NKWebKit::CheckedGuest(self, __func__));
}

void APS5_VABI _ZN7WebCore10FileHandleD2Ev(NKWebKit::WebCoreAbi::FileHandle* self) {
    std::destroy_at(&NKWebKit::CheckedGuest(self, __func__));
}

NKWebKit::WebCoreAbi::FileHandle& APS5_VABI _ZN7WebCore10FileHandleaSEOS0_(NKWebKit::WebCoreAbi::FileHandle* self, NKWebKit::WebCoreAbi::FileHandle& other) {
    return NKWebKit::CheckedGuest(self, __func__) = std::move(NKWebKit::CheckedGuest(&other, __func__));
}

bool APS5_VABI _ZNK7WebCore10FileHandlecvbEv(const NKWebKit::WebCoreAbi::FileHandle* self) {
    return NKWebKit::CheckedGuest(self, __func__).handle != FileHandle::InvalidHandle;
}

bool APS5_VABI _ZN7WebCore10FileHandle4openERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE(NKWebKit::WebCoreAbi::FileHandle* self, const NKWebKit::WtfAbi::String& path, std::int32_t mode) {
    FileHandle& file = NKWebKit::CheckedGuest(self, __func__);
    const String& target = NKWebKit::CheckedGuest(&path, __func__);
    if (file.handle != FileHandle::InvalidHandle && mode == file.mode && _ZN3WTF5equalEPKNS_10StringImplES2_(target.impl, file.path.impl)) return true;
    file.Close();
    file.path = target;
    file.mode = mode;
    return file.Open();
}

bool APS5_VABI _ZN7WebCore10FileHandle4openEv(NKWebKit::WebCoreAbi::FileHandle* self) {
    return NKWebKit::CheckedGuest(self, __func__).Open();
}

void APS5_VABI _ZN7WebCore10FileHandle5closeEv(NKWebKit::WebCoreAbi::FileHandle* self) {
    NKWebKit::CheckedGuest(self, __func__).Close();
}

int APS5_VABI _ZN7WebCore10FileHandle4readEPvi(NKWebKit::WebCoreAbi::FileHandle* self, void* data, int length) {
    FileHandle& file = NKWebKit::CheckedGuest(self, __func__);
    if (!file.Open()) return -1;
    return RetryInterrupted([&] { return read_nid_postfix(file.handle, data, static_cast<std::size_t>(length)); });
}

int APS5_VABI _ZN7WebCore10FileHandle5writeEPKvi(NKWebKit::WebCoreAbi::FileHandle* self, const void* data, int length) {
    return NKWebKit::CheckedGuest(self, __func__).Write(data, length);
}

bool APS5_VABI _ZN7WebCore10FileHandle6printfEPKcz(NKWebKit::WebCoreAbi::FileHandle* self, const char* format, ...) {
    FileHandle& file = NKWebKit::CheckedGuest(self, __func__);
    GuestArguments arguments;
    StartGuestArguments(arguments, format);
    GuestArguments preflightArguments;
    CopyGuestArguments(preflightArguments, arguments);
    const int length = vsnprintf_nid_postfix(nullptr, 0, format, reinterpret_cast<VaList*>(preflightArguments));
    EndGuestArguments(preflightArguments);
    std::vector<char> text(static_cast<std::size_t>(length) + 1);
    vsnprintf_nid_postfix(text.data(), text.size(), format, reinterpret_cast<VaList*>(arguments));
    EndGuestArguments(arguments);
    return file.Write(text.data(), length) >= 0;
}

}

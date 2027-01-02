// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CurlRequest.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/src/LocalFile.hpp"

#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/GuestFile.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/WtfFileSystem.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestFilesystemPrimitives.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr int kNoHandle = -1;
constexpr std::size_t kReadSize = std::size_t{1} << 16;

LoadError CurlError(std::int32_t code, const char16_t* description) {
    return {u"CurlErrorDomain", code, description};
}

bool HasParentSegment(std::string_view path) {
    while (!path.empty()) {
        const auto end = path.find_first_of("/\\");
        if (path.substr(0, end) == "..") return true;
        if (end == std::string_view::npos) return false;
        path.remove_prefix(end + 1);
    }
    return false;
}

std::string WithOneSlashAtStart(const std::string& path) {
    const auto start = path.find_first_not_of("/\\");
    return start == 0 ? path : "/" + path.substr(std::min(start, path.size()));
}

bool IsDevice(const FileStat& status) {
    const auto type = GuestFilesystem::TypeOfMode(status.st_mode);
    return type != GuestFilesystem::TypeRegular && type != GuestFilesystem::TypeDirectory;
}

}  // namespace

OpenFile::OpenFile(const WtfAbi::String& path)
    : handle(_ZN3WTF14FileSystemImpl8openFileERKNS_6StringENS0_12FileOpenModeENS0_20FileAccessPermissionEb(path, 0, true, false)) {}

OpenFile::~OpenFile() { _ZN3WTF14FileSystemImpl9closeFileERi(handle); }

bool OpenFile::IsOpen() const { return handle != kNoHandle; }

bool OpenFile::IsDevice() const {
    FileStat status{};
    return _fstat_nid_postfix(handle, &status) == 0 && NKWebKit::IsDevice(status);
}

std::optional<std::size_t> OpenFile::Read(void* buffer, std::size_t size) const {
    const auto count = read_nid_postfix(handle, buffer, size);
    return count < 0 ? std::nullopt : std::optional(static_cast<std::size_t>(count));
}

std::vector<std::uint8_t> OpenFile::ReadAll() const {
    std::vector<std::uint8_t> bytes;
    for (std::size_t end = 0;;) {
        bytes.resize(end + kReadSize);
        const auto size = Read(bytes.data() + end, kReadSize).value_or(0);
        end += size;
        bytes.resize(end);
        if (size == 0) return bytes;
    }
}

bool IsDeviceFile(const WtfAbi::String& path) {
    FileStat status{};
    return WtfAbi::Status(path, status, true) && IsDevice(status);
}

bool IsLocalFile(const WtfAbi::URL& url) {
    return _ZNK3WTF3URL10protocolIsENS_10StringViewE(&url, {"file", 4, true});
}

std::optional<std::string> PathOfLocalFile(const WtfAbi::URL& url) {
    const WtfAbi::String path = _ZNK3WTF3URL14fileSystemPathEv(&url);
    if (!path.impl) return std::nullopt;
    return Text(WtfAbi::ViewOf(path.impl));
}

std::string MimeTypeOfLocalFile(const WtfAbi::URL& url) {
    const auto encodedPath = Text(_ZNK3WTF3URL4pathEv(&url));
    const WtfAbi::String path = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(encodedPath.c_str()));
    const WtfAbi::String mimeType = _ZN7WebCore16MIMETypeRegistry15mimeTypeForPathERKN3WTF6StringE(path);
    return Text(WtfAbi::ViewOf(mimeType.impl));
}

LocalFile ReadLocalFile(const WtfAbi::URL& url, const char* caller) {
    auto path = PathOfLocalFile(url);
    if (!path || path->find('\0') != std::string::npos) return {{}, CurlError(3, u"URL using bad/illegal format or missing URL")};
    if (HasParentSegment(*path)) NotImplemented_nid_no_patch((std::string(caller) + ": a file address with an encoded parent directory").c_str());
    path = WithOneSlashAtStart(*path);
    const auto refuseDevice = [&] { NotImplemented_nid_no_patch((std::string(caller) + ": the device " + *path).c_str()); };
    const auto unreadable = [] { return LocalFile{{}, CurlError(37, u"Couldn't read a file:// file")}; };
    const bool isGuestDevice = IsGuestDevice(*path);
    if (!isGuestDevice && !StaysInGuestFolder(*path)) return unreadable();
    const WtfAbi::String systemPath = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(path->c_str()));
    if (IsDeviceFile(systemPath)) refuseDevice();
    const OpenFile file(systemPath);
    if (!file.IsOpen()) return unreadable();
    if (isGuestDevice || file.IsDevice()) refuseDevice();
    return {file.ReadAll(), std::nullopt};
}

}  // namespace NKWebKit

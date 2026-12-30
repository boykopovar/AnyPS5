/*
 * Copyright (C) 2007-2017 Apple Inc. All rights reserved.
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
 *
 * Derived from Source/WTF/wtf/posix/FileSystemPOSIX.cpp@c55364d53f971f63a709976f168d932d558b8909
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
/*
 * Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/posix/FileSystemPOSIX.cpp
 * Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/FileSystem.cpp
 */

#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceJsc/include/WtfFileSystemExports.hpp"
#include "prx/libSceJsc/include/WtfStringCreateExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int GuestEintr = 4;

const char* CStringData(const Jsc::WtfAbi::CString& string) {
    return string.buffer ? reinterpret_cast<const char*>(string.buffer + 1) : nullptr;
}

using Jsc::WtfAbi::String;
using Jsc::WtfAbi::StringImpl;
using NKWebKit::WebKitVersion;

constexpr unsigned MaxPathLength = 0x7fffffffu;

struct PathText {
    std::u16string units;
    bool is8Bit = true;
};

void ReplaceUnpairedSurrogatesExceptFinalLead(std::u16string& units) {
    for (std::size_t i = 0; i < units.size(); ++i) {
        auto& unit = units[i];
        if (unit < 0xd800 || unit > 0xdfff) continue;
        if (unit < 0xdc00) {
            if (i + 1 == units.size()) break;
            if (units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff) {
                ++i;
                continue;
            }
        }
        unit = u'\ufffd';
    }
}

PathText ReadPath(const String* input, WebKitVersion version, const char* caller) {
    StringImpl* impl = nullptr;
    if (!GuestPtr<StringImpl*>(input).CopyIn(impl)) GuestFault_nid_no_patch(caller);
    if (!impl) return {};
    StringImpl header{};
    if (!GuestPtr<StringImpl>(impl).CopyIn(header)) GuestFault_nid_no_patch(caller);
    const bool is8Bit = (header.hashAndFlags & Jsc::WtfAbi::StringImplFlag8Bit) != 0;
    unsigned limit = MaxPathLength;
    if (version != WebKitVersion::V610) limit /= (version == WebKitVersion::V616 && is8Bit) ? 2u : 3u;
    if (header.length > limit) throw std::length_error("WTF path above maximum string length");
    const auto bytes = std::size_t{header.length} * (is8Bit ? 1 : sizeof(char16_t));
    if (!GuestReadable_nid_no_patch(header.data, bytes)) GuestFault_nid_no_patch(caller);
    PathText text;
    text.is8Bit = is8Bit;
    if (is8Bit) {
        std::vector<unsigned char> latin1(header.length);
        if (!GuestPtr<unsigned char>(header.data).CopyIn(latin1.data(), latin1.size())) GuestFault_nid_no_patch(caller);
        text.units.assign(latin1.begin(), latin1.end());
    } else {
        text.units.resize(header.length);
        if (!GuestPtr<char16_t>(header.data).CopyIn(text.units.data(), text.units.size())) GuestFault_nid_no_patch(caller);
        if (version != WebKitVersion::V610) ReplaceUnpairedSurrogatesExceptFinalLead(text.units);
    }
    return text;
}

String PathString(const std::u16string& path, bool is8Bit) {
    if (path.empty()) return _ZN3WTF10StringImpl6createEPKh(nullptr);
    if (path.size() > MaxPathLength) throw std::length_error("WTF joined path above maximum string length");
    if (is8Bit) return _ZN3WTF6String23make8BitFrom16BitSourceEPKDsm(path.data(), path.size());
    String result;
    _ZN3WTF6String6appendEPKDsj(&result, path.data(), static_cast<unsigned>(path.size()));
    return result;
}

} // namespace

extern "C" {

int APS5_VABI _ZN3WTF14FileSystemImpl12readFromFileEiPci(int handle, char* data, int length) {
    do {
        const std::int64_t bytesRead = read_nid_postfix(handle, data, static_cast<std::size_t>(length));
        if (bytesRead >= 0) return static_cast<int>(bytesRead);
    } while (*__error_nid_postfix() == GuestEintr);
    return -1;
}

Jsc::WtfAbi::OptionalInt32 APS5_VABI _ZN3WTF14FileSystemImpl15getFileDeviceIdERKNS_7CStringE(const Jsc::WtfAbi::CString* fsFile) {
    Jsc::WtfAbi::CString file{};
    if (!GuestPtr<Jsc::WtfAbi::CString>(fsFile).CopyIn(file)) throw std::invalid_argument("WTF::FileSystemImpl::getFileDeviceId: invalid CString reference");
    FileStat fileStat{};
    if (stat_nid_postfix(CStringData(file), &fileStat) == -1) return {};
    return {true, static_cast<std::int32_t>(fileStat.st_dev)};
}

Jsc::WtfAbi::String APS5_VABI _ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_(
    const Jsc::WtfAbi::String* path, const Jsc::WtfAbi::String* component) {
    const auto version = NKWebKit::ProgramWebKitVersion();
    PathText base = ReadPath(path, version, __func__);
    PathText part = ReadPath(component, version, __func__);
    if (version == WebKitVersion::V610) {
        if (!base.units.ends_with(u'/')) base.units.push_back(u'/');
        base.units.append(part.units);
        return PathString(base.units, base.is8Bit && part.is8Bit);
    }
    const auto baseEnd = base.units.find(char16_t{});
    const auto partEnd = part.units.find(char16_t{});
    if (baseEnd != std::u16string::npos) base.units.resize(baseEnd);
    if (partEnd != std::u16string::npos) part.units.resize(partEnd);
    if (part.units.starts_with(u'/')) base.units.clear();
    if (!base.units.empty() && !base.units.ends_with(u'/')) base.units.push_back(u'/');
    base.units.append(part.units);

    std::size_t utf8Bytes = 0;
    bool malformed = false;
    for (std::size_t i = 0; i < base.units.size(); ++i) {
        const auto unit = base.units[i];
        if (unit < 0x80) ++utf8Bytes;
        else if (unit < 0x800) utf8Bytes += 2;
        else if (unit < 0xd800 || unit > 0xdfff) utf8Bytes += 3;
        else if (unit < 0xdc00 && i + 1 < base.units.size() && base.units[i + 1] >= 0xdc00 && base.units[i + 1] <= 0xdfff) {
            utf8Bytes += 4;
            ++i;
        } else {
            utf8Bytes += 3;
            malformed = true;
        }
    }
    if (utf8Bytes > MaxPathLength) throw std::length_error("WTF joined path above maximum UTF-8 length");
    if (malformed) return String();
    return PathString(base.units, utf8Bytes == base.units.size());
}

}

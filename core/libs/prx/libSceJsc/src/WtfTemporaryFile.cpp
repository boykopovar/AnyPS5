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
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Derived from Source/WTF/wtf/text/WTFString.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Derived from Source/WTF/wtf/text/StringImpl.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/WtfFileSystemExports.hpp"
#include "prx/libSceJsc/include/WtfUnicodeExports.hpp"
#include "prx/libSceJsc/src/WtfFastMalloc.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Jsc::WtfAbi::StringHandle;
using Jsc::WtfAbi::StringImpl;

constexpr int InvalidPlatformFileHandle = -1;
constexpr std::size_t GuestPathMax = 1024;
constexpr unsigned MaxLength = 0x7fffffffu;
constexpr std::size_t CharactersOffset = offsetof(StringImpl, hashAndFlags) + sizeof(StringImpl::hashAndFlags);
constexpr unsigned RefCountIncrement = 2;

void Require(bool copied, int savedErrno, const char* message) {
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

bool Writable(void* pointer, std::size_t bytes) {
    const GuestArena::HostWrite guard(pointer, bytes);
    return guard.Open() && GuestWritable_nid_no_patch(pointer, bytes);
}

void AppendUtf8Triple(std::string& output, char16_t character) {
    output.push_back(static_cast<char>(((character >> 12) & 0x0F) | 0xE0));
    output.push_back(static_cast<char>(((character >> 6) & 0x3F) | 0x80));
    output.push_back(static_cast<char>((character & 0x3F) | 0x80));
}

std::string Latin1ToUtf8(const std::vector<unsigned char>& characters) {
    std::string output;
    output.reserve(characters.size() * 2);
    for (const unsigned char character : characters) {
        if (character < 0x80) {
            output.push_back(static_cast<char>(character));
        } else {
            output.push_back(static_cast<char>(0xC0 | (character >> 6)));
            output.push_back(static_cast<char>(0x80 | (character & 0x3F)));
        }
    }
    return output;
}

std::string LenientUtf16ToUtf8(const std::vector<char16_t>& characters) {
    std::vector<char> buffer(characters.size() * 3);
    const char16_t* source = characters.data();
    const char16_t* const sourceEnd = source + characters.size();
    char* target = buffer.data();
    const auto result = _ZN3WTF7Unicode18convertUTF16ToUTF8EPPKDsS2_PPcS4_b(&source, sourceEnd, &target, buffer.data() + buffer.size(), false);
    if (result == Jsc::WtfAbi::ConversionResult::TargetExhausted || result == Jsc::WtfAbi::ConversionResult::SourceIllegal)
        throw std::logic_error("WTF::FileSystemImpl::openTemporaryFile: lenient UTF-8 conversion did not complete");
    std::string output(buffer.data(), target);
    if (result == Jsc::WtfAbi::ConversionResult::SourceExhausted) {
        if (source + 1 != sourceEnd || *source < 0xD800 || *source > 0xDBFF)
            throw std::logic_error("WTF::FileSystemImpl::openTemporaryFile: unexpected unconverted UTF-16 input");
        AppendUtf8Triple(output, *source);
    }
    return output;
}

std::string StringUtf8(const StringHandle* string, int savedErrno) {
    StringHandle value{};
    Require(GuestPtr<StringHandle>(string).CopyIn(value), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unreadable prefix String");
    if (!value.impl) return {};
    StringImpl header{};
    Require(GuestBytes(value.impl).CopyIn(&header, CharactersOffset), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unreadable prefix StringImpl");
    if (!header.length) return {};
    if (header.length > MaxLength / 3) throw std::length_error("WTF::FileSystemImpl::openTemporaryFile: prefix too long for UTF-8 conversion");
    if (header.hashAndFlags & Jsc::WtfAbi::StringImplFlag8Bit) {
        std::vector<unsigned char> characters(header.length);
        Require(GuestBytes(header.data).CopyIn(characters.data(), characters.size()), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unreadable prefix characters");
        return Latin1ToUtf8(characters);
    }
    std::vector<char16_t> characters(header.length);
    Require(GuestBytes(header.data).CopyIn(characters.data(), characters.size() * sizeof(char16_t)), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unreadable prefix characters");
    return LenientUtf16ToUtf8(characters);
}

const Jsc::WtfAbi::PersistenceAllocator& FastMalloc() {
    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("WTF::FileSystemImpl::openTemporaryFile: the path String requires libSceNKWebKit fastMalloc");
    return *allocator;
}

template<typename CharacterType>
StringImpl* CreateStringImpl(const CharacterType* characters, std::size_t length, unsigned flags) {
    const auto* allocator = &FastMalloc();
    void* storage = allocator->allocate(CharactersOffset + length * sizeof(CharacterType));
    if (!storage) throw std::bad_alloc();
    auto* data = reinterpret_cast<CharacterType*>(static_cast<unsigned char*>(storage) + CharactersOffset);
    auto* string = new (storage) StringImpl{RefCountIncrement, static_cast<unsigned>(length), data, flags};
    std::memcpy(data, characters, length * sizeof(CharacterType));
    return string;
}

StringImpl* StringFromUtf8(const char* path) {
    const std::size_t length = std::strlen(path);
    const auto* bytes = reinterpret_cast<const unsigned char*>(path);
    bool allAscii = true;
    for (std::size_t i = 0; i < length; ++i) allAscii = allAscii && bytes[i] < 0x80;
    if (allAscii) return CreateStringImpl(bytes, length, Jsc::WtfAbi::StringImplFlag8Bit);
    std::vector<char16_t> buffer(length);
    char16_t* cursor = buffer.data();
    if (!_ZN3WTF7Unicode18convertUTF8ToUTF16EPKcS2_PPDsS3_Pb(path, path + length, &cursor, buffer.data() + buffer.size(), nullptr)) return nullptr;
    return CreateStringImpl(buffer.data(), static_cast<std::size_t>(cursor - buffer.data()), 0);
}

void ReleaseStringImpl(StringImpl* string) {
    if (string) FastMalloc().deallocate(string);
}

void Discard(StringImpl* path, int created, const char* name) {
    ReleaseStringImpl(path);
    if (created < 0) return;
    close_nid_postfix(created);
    unlink_nid_postfix(name);
}

} // namespace

extern "C" {

Jsc::WtfAbi::StringHandle* APS5_VABI _ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_(Jsc::WtfAbi::StringHandle* result, const Jsc::WtfAbi::StringHandle* prefix, int* handle, const Jsc::WtfAbi::StringHandle*) {
    if (!result) throw std::invalid_argument("WTF::FileSystemImpl::openTemporaryFile: null return storage");
    if (!prefix) throw std::invalid_argument("WTF::FileSystemImpl::openTemporaryFile: null prefix reference");
    if (!handle) throw std::invalid_argument("WTF::FileSystemImpl::openTemporaryFile: null handle reference");
    FastMalloc();
    const int savedErrno = errno;
    Require(Writable(result, sizeof(*result)), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unwritable return storage");
    Require(Writable(handle, sizeof(*handle)), savedErrno, "WTF::FileSystemImpl::openTemporaryFile: unwritable handle");
    const std::string prefixUtf8 = StringUtf8(prefix, savedErrno);
    const char* tmpDir = getenv_nid_postfix("TMPDIR");
    if (!tmpDir) tmpDir = "/tmp";
    std::array<char, GuestPathMax> buffer{};
    StringImpl* path = nullptr;
    int created = InvalidPlatformFileHandle;
    if (std::snprintf(buffer.data(), buffer.size(), "%s/%sXXXXXX", tmpDir, prefixUtf8.c_str()) < static_cast<int>(buffer.size())) {
        created = mkstemp_nid_postfix(buffer.data());
        if (created >= 0) {
            try {
                path = StringFromUtf8(buffer.data());
            } catch (...) {
                Discard(nullptr, created, buffer.data());
                errno = savedErrno;
                throw;
            }
        }
    }
    if (created < 0) created = InvalidPlatformFileHandle;
    const int resultErrno = errno;
    const StringHandle string{path};
    bool copied = false;
    try {
        copied = GuestPtr<int>(handle).CopyOut(created) && GuestPtr<StringHandle>(result).CopyOut(string);
        if (!copied && created >= 0) GuestPtr<int>(handle).CopyOut(InvalidPlatformFileHandle);
    } catch (...) {
        Discard(path, created, buffer.data());
        errno = savedErrno;
        throw;
    }
    if (!copied) Discard(path, created, buffer.data());
    Require(copied, resultErrno, "WTF::FileSystemImpl::openTemporaryFile: unwritable result");
    return result;
}

}

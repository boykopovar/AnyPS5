// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/FileHandle.h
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

#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct FileHandle {
    static constexpr int InvalidHandle = -1;

    WtfAbi::String path;
    std::int32_t mode{0};
    int handle{InvalidHandle};
    std::uint32_t lockMode{0};
    std::uint8_t shouldLock{0};
    std::uint8_t padding[3]{};

    FileHandle() = default;
    FileHandle(const WtfAbi::String& pathToOpen, std::int32_t openMode);
    FileHandle(const WtfAbi::String& pathToOpen, std::int32_t openMode, std::uint32_t fileLockMode);
    FileHandle(FileHandle&& other) noexcept;
    FileHandle& operator=(FileHandle&& other);
    ~FileHandle();

    bool Open();
    void Close();
    int Write(const void* data, int length);
};

static_assert(sizeof(FileHandle) == 24);
static_assert(offsetof(FileHandle, path) == 0);
static_assert(offsetof(FileHandle, mode) == 8);
static_assert(offsetof(FileHandle, handle) == 12);
static_assert(offsetof(FileHandle, lockMode) == 16);
static_assert(offsetof(FileHandle, shouldLock) == 20);

}  // namespace NKWebKit::WebCoreAbi

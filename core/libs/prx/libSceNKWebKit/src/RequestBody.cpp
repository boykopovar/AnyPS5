// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CurlFormDataStream.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2008 Apple Inc.  All rights reserved.
 * Copyright (C) 2006 Michael Emmel mike.emmel@gmail.com
 * Copyright (C) 2007 Alp Toker <alp.toker@collabora.co.uk>
 * Copyright (C) 2007 Holger Hans Peter Freyther
 * Copyright (C) 2008 Collabora Ltd.
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 * All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/RequestBody.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>

namespace NKWebKit {

std::optional<std::size_t> RequestBodyReader::Read(char* buffer, std::size_t size) {
    std::size_t total = 0;
    while (position < body.parts.size() && total < size) {
        const auto count = readPart(body.parts[position], buffer + total, size - total);
        if (!count) return std::nullopt;
        total += *count;
    }
    return total;
}

std::optional<std::size_t> RequestBodyReader::readPart(const RequestBody::Part& part, char* buffer, std::size_t size) {
    if (!part.filePath) {
        const auto count = std::min(size, part.bytes.size() - offset);
        std::copy_n(part.bytes.begin() + static_cast<std::ptrdiff_t>(offset), count, buffer);
        offset += count;
        if (offset == part.bytes.size()) {
            offset = 0;
            ++position;
        }
        return count;
    }
    if (!file) file.emplace(_ZN3WTF6String8fromUTF8EPKhm(reinterpret_cast<const unsigned char*>(part.filePath->data()), part.filePath->size()));
    const auto count = file->IsOpen() && !file->IsDevice() ? file->Read(buffer, size) : std::nullopt;
    if (!count || *count == 0) {
        file.reset();
        ++position;
    }
    return count;
}

}  // namespace NKWebKit

// Derived from WebKit/WebKit/Source/WebKit/Platform/IPC/Encoder.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010-2020 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/Shared/SessionState.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/LegacySessionStateCodingNone.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"
#include <cstddef>
#include <limits>
#include <type_traits>
#include <utility>

namespace NKWebKit {

namespace {

std::uint16_t LegacySessionStateMessage(WebKitVersion version) {
    switch (version) {
        case WebKitVersion::V610:
            return 2013;
        case WebKitVersion::V616:
            return 1922;
        default:
            return 2206;
    }
}

class SessionEncoder {
public:
    explicit SessionEncoder(WebKitVersion version) : version(version) {
        Write(std::uint8_t{0});
        Write(LegacySessionStateMessage(version));
        Write(std::uint64_t{0});
    }

    void Write(const SessionHistory& history) {
        WriteList(history.items);
        WriteOptional(history.currentIndex);
        Write(history.renderTreeSize);
        Write(history.provisionalURL);
    }

    SessionBytes bytes;

private:
    template<typename Value>
        requires std::is_arithmetic_v<Value>
    void Write(Value value) {
        WriteAligned(&value, sizeof(value), alignof(Value));
    }

    void Write(const SessionText& text) {
        const auto* const latin1 = std::get_if<std::string>(&text);
        const auto* const utf16 = std::get_if<std::u16string>(&text);
        if (!latin1 && !utf16) {
            Write(std::numeric_limits<std::uint32_t>::max());
            return;
        }
        const bool is8Bit = latin1 || utf16->empty();
        Write(static_cast<std::uint32_t>(latin1 ? latin1->size() : utf16->size()));
        Write(is8Bit);
        if (latin1) WriteAligned(latin1->data(), latin1->size(), alignof(char));
        else if (!is8Bit) WriteAligned(utf16->data(), utf16->size() * sizeof(char16_t), alignof(char16_t));
    }

    void Write(const SessionBytes& data) {
        Write(std::uint64_t{data.size()});
        WriteAligned(data.data(), data.size(), alignof(std::uint8_t));
    }

    void Write(const SessionFormElement& element) {
        if (version != WebKitVersion::V616) {
            Write(static_cast<std::int32_t>(element.kind));
            Write(element.data);
            WriteFile(element);
            Write(element.blobURL);
            return;
        }
        Write(static_cast<std::uint8_t>(element.kind));
        switch (element.kind) {
            case SessionFormElement::Kind::Data:
                Write(element.data);
                break;
            case SessionFormElement::Kind::File:
                WriteFile(element);
                break;
            case SessionFormElement::Kind::Blob:
                Write(element.blobURL);
                break;
        }
    }

    void WriteFile(const SessionFormElement& element) {
        Write(element.filePath);
        Write(element.fileStart);
        WriteOptional(element.fileLength);
        WriteOptional(element.fileModificationTime);
    }

    void Write(const SessionForm& form) {
        Write(form.contentType);
        WriteList(form.elements);
    }

    void Write(const SessionFrame& frame) {
        Write(frame.url);
        Write(frame.originalURL);
        Write(frame.referrer);
        Write(frame.target);
        if (version != WebKitVersion::V616) WriteList(frame.documentState);
        WriteOptional(frame.stateObject);
        Write(frame.documentSequenceNumber);
        Write(frame.itemSequenceNumber);
        Write(frame.scrollX);
        Write(frame.scrollY);
        Write(frame.shouldRestoreScrollPosition);
        Write(frame.pageScaleFactor);
        WriteOptional(frame.form);
        WriteList(frame.children);
        if (version == WebKitVersion::V616) WriteList(frame.documentState);
    }

    void Write(const SessionItem& item) {
        const bool isProcessFirst = version != WebKitVersion::V616;
        Write(isProcessFirst ? item.processIdentifier : item.itemIdentifier);
        Write(isProcessFirst ? item.itemIdentifier : item.processIdentifier);
        Write(item.title);
        Write(item.mainFrame);
        if (version == WebKitVersion::V616) {
            constexpr bool hasTransferredArrayBuffers = false;
            Write(item.externalURLsPolicy);
            WriteOptional(item.stateObject);
            if (item.stateObject) Write(hasTransferredArrayBuffers);
            Write(item.createdByScriptWithoutUserInteraction);
        } else {
            WriteOptional(item.stateObject);
            Write(item.externalURLsPolicy);
        }
        Write(item.hasCachedPage);
    }

    template<typename Value>
    void WriteOptional(const std::optional<Value>& value) {
        Write(value.has_value());
        if (value) Write(*value);
    }

    template<typename Value>
    void WriteList(const std::vector<Value>& values) {
        Write(std::uint64_t{values.size()});
        for (const auto& value : values) Write(value);
    }

    void WriteAligned(const void* data, std::size_t size, std::size_t alignment) {
        bytes.resize((bytes.size() + alignment - 1) / alignment * alignment);
        const auto* const first = static_cast<const std::uint8_t*>(data);
        bytes.insert(bytes.end(), first, first + size);
    }

    const WebKitVersion version;
};

}  // namespace

SessionBytes EncodeSessionHistory(const SessionHistory& history, WebKitVersion version) {
    SessionEncoder encoder(version);
    encoder.Write(history);
    return std::move(encoder.bytes);
}

}  // namespace NKWebKit

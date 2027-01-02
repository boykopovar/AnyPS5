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

#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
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
            Write(item.externalURLsPolicy);
            WriteOptional(item.stateObject);
            if (item.stateObject) {
                Write(!item.stateObjectBuffers.empty());
                if (!item.stateObjectBuffers.empty()) WriteList(item.stateObjectBuffers);
            }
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

class SessionDecoder {
public:
    SessionDecoder(std::span<const std::uint8_t> bytes, WebKitVersion version) : bytes(bytes), version(version) {}

    bool Read(SessionHistory& history) {
        return ReadHeader() && ReadList(history.items) && ReadOptional(history.currentIndex) && Read(history.renderTreeSize) && Read(history.provisionalURL);
    }

private:
    bool IsKnownMessage(std::uint16_t message) const {
        constexpr std::uint16_t kLastMessageOfEveryBuild = 2280;
        return version == WebKitVersion::V616 ? message <= kLastMessageOfEveryBuild : message == LegacySessionStateMessage(version);
    }

    bool ReadHeader() {
        const bool goesOnAfterUnknownMessage = version == WebKitVersion::V610;
        std::uint8_t flags = 0;
        std::uint16_t message = 0;
        std::uint64_t destination = 0;
        if (!Read(flags) || !Read(message)) return false;
        if (!IsKnownMessage(message)) return goesOnAfterUnknownMessage;
        return Read(destination);
    }

    template<typename Value>
        requires std::is_arithmetic_v<Value>
    bool Read(Value& value) {
        const auto* const data = Take(sizeof(value), alignof(Value));
        if (data) std::memcpy(&value, data, sizeof(value));
        return data != nullptr;
    }

    bool ReadFlag(std::uint8_t& flag) {
        const bool refusesOtherValues = version == WebKitVersion::V616;
        return Read(flag) && (!refusesOtherValues || flag <= 1);
    }

    bool Read(bool& value) {
        std::uint8_t flag = 0;
        const bool isRead = ReadFlag(flag);
        value = flag != 0;
        return isRead;
    }

    bool Read(SessionText& text) {
        std::uint32_t length = 0;
        if (!Read(length)) return false;
        if (length == std::numeric_limits<std::uint32_t>::max()) {
            text = std::monostate();
            return true;
        }
        bool is8Bit = false;
        if (!Read(is8Bit)) return false;
        if (is8Bit) return ReadCharacters(text.emplace<std::string>(), length);
        if (!ReadCharacters(text.emplace<std::u16string>(), length)) return false;
        if (!length) text = std::string();
        return true;
    }

    template<typename Characters>
    bool ReadCharacters(Characters& characters, std::size_t length) {
        using Character = typename Characters::value_type;
        const auto* const data = Take(length * sizeof(Character), alignof(Character));
        if (!data) return false;
        characters.resize(length);
        std::memcpy(characters.data(), data, length * sizeof(Character));
        return true;
    }

    bool Read(SessionBytes& data) {
        std::uint64_t size = 0;
        if (!Read(size)) return false;
        const auto* const first = Take(size, alignof(std::uint8_t));
        if (first) data.assign(first, first + size);
        return first != nullptr;
    }

    template<typename Value>
    bool ReadKind(SessionFormElement::Kind& kind) {
        Value value = 0;
        if (!Read(value) || value < 0 || value > static_cast<Value>(SessionFormElement::Kind::Blob)) return false;
        kind = static_cast<SessionFormElement::Kind>(value);
        return true;
    }

    bool Read(SessionFormElement& element) {
        if (version != WebKitVersion::V616) return ReadKind<std::int32_t>(element.kind) && Read(element.data) && ReadFile(element) && Read(element.blobURL);
        if (!ReadKind<std::uint8_t>(element.kind)) return false;
        switch (element.kind) {
            case SessionFormElement::Kind::Data:
                return Read(element.data);
            case SessionFormElement::Kind::File:
                return ReadFile(element);
            case SessionFormElement::Kind::Blob:
                return Read(element.blobURL);
        }
        return false;
    }

    bool ReadFile(SessionFormElement& element) {
        return Read(element.filePath) && Read(element.fileStart) && ReadOptional(element.fileLength) && ReadOptional(element.fileModificationTime);
    }

    bool Read(SessionForm& form) {
        return Read(form.contentType) && ReadList(form.elements);
    }

    bool ReadChildren(std::vector<SessionFrame>& children) {
        constexpr int kDeepestFrame = 4096;
        if (++depth > kDeepestFrame) NotImplemented_nid_no_patch("WebKit::FrameState::decode: more than 4096 nested frames");
        const bool isRead = ReadList(children);
        --depth;
        return isRead;
    }

    bool Read(SessionFrame& frame) {
        const bool isDocumentStateLast = version == WebKitVersion::V616;
        return Read(frame.url) && Read(frame.originalURL) && Read(frame.referrer) && Read(frame.target)
            && (isDocumentStateLast || ReadList(frame.documentState)) && ReadOptional(frame.stateObject)
            && Read(frame.documentSequenceNumber) && Read(frame.itemSequenceNumber) && Read(frame.scrollX) && Read(frame.scrollY)
            && ReadFlag(frame.shouldRestoreScrollPosition) && Read(frame.pageScaleFactor) && ReadOptional(frame.form)
            && ReadChildren(frame.children) && (!isDocumentStateLast || ReadList(frame.documentState));
    }

    bool ReadIdentifier(std::uint64_t& identifier) {
        return Read(identifier) && identifier != 0 && identifier != std::numeric_limits<std::uint64_t>::max();
    }

    bool ReadPolicy(std::uint8_t& policy) {
        constexpr std::uint8_t kLastPolicy = 2;
        return Read(policy) && policy <= kLastPolicy;
    }

    bool ReadStateObjectBuffers(SessionItem& item) {
        if (!item.stateObject) return true;
        bool hasBuffers = false;
        return Read(hasBuffers) && (!hasBuffers || ReadList(item.stateObjectBuffers));
    }

    bool Read(SessionItem& item) {
        const bool isProcessFirst = version != WebKitVersion::V616;
        if (!ReadIdentifier(isProcessFirst ? item.processIdentifier : item.itemIdentifier)) return false;
        if (!ReadIdentifier(isProcessFirst ? item.itemIdentifier : item.processIdentifier)) return false;
        if (!Read(item.title) || !Read(item.mainFrame)) return false;
        if (version == WebKitVersion::V616) {
            if (!ReadPolicy(item.externalURLsPolicy) || !ReadOptional(item.stateObject) || !ReadStateObjectBuffers(item)) return false;
            if (!ReadFlag(item.createdByScriptWithoutUserInteraction)) return false;
        } else if (!ReadOptional(item.stateObject) || !ReadPolicy(item.externalURLsPolicy)) {
            return false;
        }
        return ReadFlag(item.hasCachedPage);
    }

    template<typename Value>
    bool ReadOptional(std::optional<Value>& value) {
        bool hasValue = false;
        return Read(hasValue) && (!hasValue || Read(value.emplace()));
    }

    template<typename Value>
    bool ReadList(std::vector<Value>& values) {
        std::uint64_t count = 0;
        if (!Read(count)) return false;
        for (; count; --count) {
            if (!Read(values.emplace_back())) return false;
        }
        return true;
    }

    const std::uint8_t* Take(std::uint64_t size, std::size_t alignment) {
        const std::size_t first = (position + alignment - 1) / alignment * alignment;
        if (first > bytes.size() || size > bytes.size() - first) return nullptr;
        position = first + static_cast<std::size_t>(size);
        return bytes.data() + first;
    }

    const std::span<const std::uint8_t> bytes;
    const WebKitVersion version;
    std::size_t position = 0;
    int depth = 0;
};

}  // namespace

SessionText ToSessionText(std::u16string text) {
    constexpr char16_t kLast8BitCharacter = 0xFF;
    if (std::ranges::any_of(text, [](char16_t character) { return character > kLast8BitCharacter; })) return text;
    std::string latin1(text.size(), '\0');
    std::ranges::transform(text, latin1.begin(), [](char16_t character) { return static_cast<char>(character); });
    return latin1;
}

std::u16string CharactersOf(const SessionText& text) {
    if (const auto* const utf16 = std::get_if<std::u16string>(&text)) return *utf16;
    const auto* const latin1 = std::get_if<std::string>(&text);
    if (!latin1) return {};
    std::u16string characters(latin1->size(), u'\0');
    std::ranges::transform(*latin1, characters.begin(), [](char character) { return static_cast<unsigned char>(character); });
    return characters;
}

SessionBytes EncodeSessionHistory(const SessionHistory& history, WebKitVersion version) {
    SessionEncoder encoder(version);
    encoder.Write(history);
    return std::move(encoder.bytes);
}

std::optional<SessionHistory> DecodeSessionHistory(std::span<const std::uint8_t> bytes, WebKitVersion version) {
    SessionHistory history;
    if (!SessionDecoder(bytes, version).Read(history)) return std::nullopt;
    return history;
}

}  // namespace NKWebKit

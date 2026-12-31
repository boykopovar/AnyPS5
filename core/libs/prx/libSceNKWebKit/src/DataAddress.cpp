// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/DataURLDecoder.cpp
/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/DataAddress.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <string>

namespace NKWebKit {

namespace {

constexpr std::string_view kBase64 = "base64";

int HexValue(char digit) {
    if (digit >= '0' && digit <= '9') return digit - '0';
    const char lowered = static_cast<char>(digit | 0x20);
    return lowered >= 'a' && lowered <= 'f' ? lowered - 'a' + 10 : -1;
}

std::vector<std::uint8_t> Unescape(std::string_view text) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        const bool isEscape = text[index] == '%' && text.size() - index > 2 && HexValue(text[index + 1]) >= 0 && HexValue(text[index + 2]) >= 0;
        bytes.push_back(static_cast<std::uint8_t>(isEscape ? HexValue(text[index + 1]) << 4 | HexValue(text[index + 2]) : text[index]));
        if (isEscape) index += 2;
    }
    return bytes;
}

enum class Alphabet : std::uint8_t { Plain, Address };

int Base64Value(std::uint8_t unit, Alphabet alphabet) {
    if (unit >= 'A' && unit <= 'Z') return unit - 'A';
    if (unit >= 'a' && unit <= 'z') return unit - 'a' + 26;
    if (unit >= '0' && unit <= '9') return unit - '0' + 52;
    if (unit == (alphabet == Alphabet::Plain ? '+' : '-')) return 62;
    return unit == (alphabet == Alphabet::Plain ? '/' : '_') ? 63 : -1;
}

std::optional<std::vector<std::uint8_t>> DecodeBase64(std::vector<std::uint8_t> text, Alphabet alphabet, bool isPaddingChecked) {
    if (alphabet == Alphabet::Plain) std::erase_if(text, [](std::uint8_t unit) { return unit == ' ' || unit == '\t' || unit == '\n' || unit == '\f' || unit == '\r'; });
    const auto length = text.size();
    while (!text.empty() && text.back() == '=') text.pop_back();
    const auto padding = length - text.size();
    if (text.size() % 4 == 1 || (text.empty() && padding) || (isPaddingChecked && padding && (padding > 2 || length % 4))) return std::nullopt;
    std::vector<std::uint8_t> bytes;
    std::uint32_t bits = 0;
    unsigned bitCount = 0;
    for (const auto unit : text) {
        const int value = Base64Value(unit, alphabet);
        if (value < 0) return std::nullopt;
        bits = bits << 6 | static_cast<std::uint32_t>(value);
        bitCount += 6;
        if (bitCount < 8) continue;
        bitCount -= 8;
        bytes.push_back(static_cast<std::uint8_t>(bits >> bitCount));
    }
    return bytes;
}

std::optional<std::vector<std::uint8_t>> DecodeContent(std::string_view content) {
    const bool isPaddingChecked = ProgramWebKitVersion() == WebKitVersion::V616;
    if (!isPaddingChecked) {
        if (auto bytes = DecodeBase64({content.begin(), content.end()}, Alphabet::Address, false)) return bytes;
    }
    return DecodeBase64(Unescape(content), Alphabet::Plain, isPaddingChecked);
}

std::string_view TakeFormat(std::string_view& header) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) {
        constexpr std::string_view ending = ";base64";
        if (header.size() < ending.size() || !EqualsIgnoringAsciiCase(header.substr(header.size() - ending.size()), ending)) return {};
        header.remove_suffix(ending.size());
        return kBase64;
    }
    const auto position = header.rfind(';');
    const auto format = StripSpace(position == std::string_view::npos ? std::string_view() : header.substr(position + 1));
    if (!EqualsIgnoringAsciiCase(format, kBase64)) return {};
    header = header.substr(0, position);
    return kBase64;
}

HttpResponse ResponseWith(std::string_view mediaType) {
    std::string type(StripSpace(mediaType));
    if (type.starts_with(';')) type.insert(0, "text/plain");
    const auto slash = type.find('/');
    if (slash == 0 || slash == std::string::npos || slash + 1 == type.size()) type = "text/plain;charset=US-ASCII";
    return {200, -1, {"Content-Type: " + type}};
}

}  // namespace

std::optional<DataFile> ReadDataAddress(std::string_view address) {
    address.remove_prefix(std::string_view("data:").size());
    const auto comma = address.find(',');
    if (comma == std::string_view::npos) return std::nullopt;
    auto header = address.substr(0, comma);
    auto content = address.substr(comma + 1);
    const bool dropsFragment = ProgramWebKitVersion() != WebKitVersion::V610;
    if (dropsFragment && header.find('#') != std::string_view::npos) return std::nullopt;
    if (dropsFragment) content = content.substr(0, content.find('#'));

    const bool isBase64 = !TakeFormat(header).empty();
    auto bytes = isBase64 ? DecodeContent(content) : std::optional(Unescape(content));
    if (!bytes) return std::nullopt;
    DataFile file{ResponseWith(header), std::move(*bytes)};
    file.response.expectedLength = static_cast<std::int64_t>(file.bytes.size());
    return file;
}

}  // namespace NKWebKit

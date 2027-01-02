#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace NKWebKit {

using SessionText = std::variant<std::monostate, std::string, std::u16string>;
using SessionBytes = std::vector<std::uint8_t>;

struct SessionFormElement {
    enum class Kind : std::int32_t { Data, File, Blob };

    Kind kind = Kind::Data;
    SessionBytes data;
    SessionText filePath;
    std::int64_t fileStart = 0;
    std::optional<std::int64_t> fileLength;
    std::optional<double> fileModificationTime;
    SessionText blobURL;
};

struct SessionForm {
    SessionText contentType;
    std::vector<SessionFormElement> elements;
    bool isOfLoad = false;
};

struct SessionFrame {
    SessionText url;
    SessionText originalURL;
    SessionText referrer;
    SessionText target;
    std::vector<SessionText> documentState;
    std::optional<SessionBytes> stateObject;
    std::int64_t documentSequenceNumber = 0;
    std::int64_t itemSequenceNumber = 0;
    std::int32_t scrollX = 0;
    std::int32_t scrollY = 0;
    std::uint8_t shouldRestoreScrollPosition = 1;
    float pageScaleFactor = 0.0f;
    std::optional<SessionForm> form;
    std::vector<SessionFrame> children;
};

struct SessionItem {
    std::uint64_t processIdentifier = 0;
    std::uint64_t itemIdentifier = 0;
    SessionText title;
    SessionFrame mainFrame;
    std::uint8_t externalURLsPolicy = 0;
    std::optional<SessionBytes> stateObject;
    std::vector<SessionBytes> stateObjectBuffers;
    std::uint8_t createdByScriptWithoutUserInteraction = 0;
    std::uint8_t hasCachedPage = 0;
};

struct SessionHistory {
    std::vector<SessionItem> items;
    std::optional<std::uint32_t> currentIndex;
    std::uint64_t renderTreeSize = 0;
    SessionText provisionalURL;
};

SessionText ToSessionText(std::u16string text);
std::u16string CharactersOf(const SessionText& text);
SessionBytes EncodeSessionHistory(const SessionHistory& history, WebKitVersion version);
std::optional<SessionHistory> DecodeSessionHistory(std::span<const std::uint8_t> bytes, WebKitVersion version);

}  // namespace NKWebKit

#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include <cstdint>
#include <optional>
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
    bool shouldRestoreScrollPosition = true;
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
    bool createdByScriptWithoutUserInteraction = false;
    bool hasCachedPage = false;
};

struct SessionHistory {
    std::vector<SessionItem> items;
    std::optional<std::uint32_t> currentIndex;
    std::uint64_t renderTreeSize = 0;
    SessionText provisionalURL;
};

SessionBytes EncodeSessionHistory(const SessionHistory& history, WebKitVersion version);

}  // namespace NKWebKit

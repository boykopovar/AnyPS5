#pragma once

#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"
#include "prx/libSceNKWebKit/src/DocumentNeeds.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit {

struct DocumentSource {
    std::vector<std::uint8_t> bytes;
    std::u16string encoding;
    WebCoreAbi::OwnedUrl url;
    bool isMarkup = false;
    std::u16string mimeType;
    std::u16string contentLanguage{};
    std::u16string policy{};
    std::u16string reportOnlyPolicy{};
    std::string lastModified{};
    bool isComplete = true;
};

struct LoadedDocument {
    DecodedDocument decoded;
    Dom::Ref<Dom::Document> document;
    std::optional<std::u16string> title;
    bool isTitleOpen = false;
    Dom::InsecureContent insecureContent{};
    std::size_t readLength = 0;
};

LoadedDocument ReadDocument(const DocumentSource& source, const DocumentSettings& settings, WebCoreAbi::Settings* pageSettings, const std::string& caller);
void RequireEncoding(const DecodedDocument& decoded, const DocumentSettings& settings, const std::string& caller);

}  // namespace NKWebKit

#pragma once

#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"
#include "prx/libSceNKWebKit/src/DocumentNeeds.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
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
};

using DocumentTitle = std::optional<std::u16string>;

struct DocumentFindings {
    std::vector<DocumentTitle> titles;
    Dom::InsecureContent insecureContent{};
};

class DocumentReader {
public:
    DocumentReader(const DocumentSource& source, const DocumentSettings& settings, WebCoreAbi::Settings* pageSettings, std::string caller);

    DocumentFindings Read(std::span<const std::uint8_t> bytes, bool isComplete);
    void Break();
    void Stop();

    Dom::Document& Document() const { return *document; }
    const DocumentEncoding& KnownEncoding() const { return decoder.KnownEncoding(); }
    bool HoldsText() const { return !decoder.HasDecided(); }
    bool IsReading() const { return static_cast<bool>(parser); }
    std::vector<Dom::Ref<Dom::Element>> TakePlacedElements() { return std::exchange(*placed, {}); }

private:
    void noteTitle();

    DocumentSettings settings;
    std::string caller;
    DocumentDecoder decoder;
    bool isMarkup;
    std::shared_ptr<UncheckedElements> unchecked = std::make_shared<UncheckedElements>();
    std::shared_ptr<std::vector<Dom::Ref<Dom::Element>>> placed = std::make_shared<std::vector<Dom::Ref<Dom::Element>>>();
    Dom::Ref<Dom::Document> document;
    std::unique_ptr<Html::DocumentParser> parser;
    DocumentTitle lastTitle;
    DocumentFindings findings;
};

void RequireEncoding(const DocumentEncoding& encoding, const DocumentSettings& settings, const std::string& caller);

}  // namespace NKWebKit

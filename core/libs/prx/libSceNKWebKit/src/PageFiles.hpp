#pragma once

#include "prx/libSceNKWebKit/src/DocumentFiles.hpp"
#include "prx/libSceNKWebKit/src/FileQueue.hpp"
#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/LoadError.hpp"
#include "prx/libSceNKWebKit/src/NetworkTransfer.hpp"
#include "prx/libSceNKWebKit/src/ShownText.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace NKWebKit {

struct SheetUse {
    std::vector<std::string> parents;
    std::u16string integrity;
    Dom::Ref<Dom::Element> owner{};
    bool isInactive{};
    bool isAlternate{};
    std::shared_ptr<bool> mayChangeStyle = std::make_shared<bool>(false);
};

struct PageFile {
    std::uint64_t identifier{};
    DocumentFile request;
    FileKind requestedKind{};
    std::string requestedAddress;
    std::vector<SheetUse> uses;
    FileQueue::Ticket ticket{};
    std::unique_ptr<NetworkTransfer> transfer;
    HttpResponse response;
    std::string mimeType;
    std::vector<std::uint8_t> bytes;
    WtfAbi::String referrer;
    std::string multipartEnd;
    std::string multipartTail;
    std::size_t multipartEnds{};
    std::size_t untoldBytes{};
    int redirects{};
    bool isCrossOrigin{};
    bool hasOpaqueOrigin{};
    bool hasLostMetadata{};
    bool isUpToOtherSites{};
    bool isUpToOtherOrigins{};
    bool holdsLoad{};
    bool isTracked{};
    bool isPreloaded{};
    bool isDone{};
    bool hasFailed{};
    bool isCancelled{};

    bool HasFirstPart() const { return multipartEnds > 1; }
};

class PageFiles {
public:
    using File = std::shared_ptr<PageFile>;

    PageFiles(std::string caller, float deviceScale) : finder(std::move(caller), deviceScale) {}
    PageFiles(const PageFiles&) = delete;
    PageFiles& operator=(const PageFiles&) = delete;
    ~PageFiles() { Close(); }

    File Find(const std::string& address) const;
    File Add(DocumentFile request, std::string address, const PageFile* first);
    void End(const File& file);
    void Close();
    std::size_t HeldBy() const;
    bool HoldsLayout(const Dom::Document& document, bool isReading);
    bool HasLoaded(const std::string& address) const;
    bool HasTrackedFile() const;

    DocumentFiles finder;
    std::vector<DocumentFile> namedInHeader;
    std::optional<LoadError> documentError;
    std::vector<std::string> namedDomains;
    std::optional<ShownText> shownText;
    bool isDocumentRead{};
    bool isReadEarly{};
    bool hasNewStyle{};
    bool hasShownLayout{};
    bool isFinished{};

private:
    std::vector<File> files;
    std::map<std::string, File> filesByAddress;
    std::uint64_t lastIdentifier{};
};

}  // namespace NKWebKit

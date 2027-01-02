#pragma once

#include "prx/libSceNKWebKit/src/DocumentAbi.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/RequestReferrer.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace NKWebKit {

enum class FileKind : std::uint8_t { Sheet, StyleText, Image };
enum class CrossOriginMode : std::uint8_t { None, Anonymous, UseCredentials };

struct DocumentFile {
    FileKind kind{};
    WebCoreAbi::OwnedUrl url{};
    std::u16string text{};
    CrossOriginMode crossOrigin{};
    RequestReferrerPolicy referrerPolicy{};
    std::u16string nonce{};
    std::u16string charset{};
    std::u16string integrity{};
    bool isPreload{};
    Dom::Ref<Dom::Element> owner{};
    bool isInactive{};
    bool isAlternate{};
    bool isUpgraded{};
    bool isDecided{};
};

enum class MediaAnswer : std::uint8_t { No, Yes, Unknown };

MediaAnswer AnswerForMedia(std::u16string_view media);
bool IsOtherMedium(std::u16string_view medium);

class DocumentFiles {
public:
    DocumentFiles(std::string caller, float deviceScale) : caller(std::move(caller)), deviceScale(deviceScale) {}

    std::vector<DocumentFile> ReadHeaders(Dom::Document& document, std::string_view referrerPolicies, std::u16string_view links);
    std::vector<DocumentFile> FindNew(std::vector<Dom::Ref<Dom::Element>> placed);
    RequestReferrerPolicy ReferrerPolicy() const { return referrerPolicy; }

private:
    void readElement(const Dom::Element& element);
    void readMeta(const Dom::Element& meta);
    void readImage(const Dom::Element& image);
    void readLink(const Dom::Element& link);
    void readPreload(const Dom::Element& link);
    void readStyle(const Dom::Element& style);
    void readStyleAttribute(const Dom::Element& element);
    void addImage(const Dom::Element& element, std::u16string_view address);
    void addLink(const Dom::Element& link, DocumentFile file);
    void add(const Dom::Element& element, DocumentFile file);
    bool matchesMedia(std::u16string_view media, const char* subject) const;
    WebCoreAbi::OwnedUrl complete(const Dom::Element& element, std::u16string_view address) const;
    std::optional<std::u16string> addressFromPicture(const Dom::Element& image);
    std::u16string chooseImage(std::u16string_view sourceSet, std::u16string_view source) const;

    std::string caller;
    float deviceScale;
    std::unordered_set<const Dom::Element*> knownElements;
    std::vector<Dom::Ref<Dom::Element>> openStyles;
    std::vector<DocumentFile> found;
    const Dom::Element* imageInPicture = nullptr;
    std::optional<std::u16string> pictureAddress;
    RequestReferrerPolicy referrerPolicy = RequestReferrerPolicy::NoReferrerWhenDowngrade;
    bool hasBase{};
    bool upgrades{};
};

}  // namespace NKWebKit

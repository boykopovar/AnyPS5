#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::Dom {

using WebCoreAbi::OwnedUrl;
using WebCoreAbi::ScriptExecutionContextIdentifier;

struct DocumentsMapTraits {
    struct Entry {
        ScriptExecutionContextIdentifier key;
        Document* document;
    };
    using Key = ScriptExecutionContextIdentifier;

    static constexpr std::uint64_t DeletedProcessIdentifier = ~std::uint64_t{0};

    static unsigned Hash(const Key& key);
    static bool IsEmpty(const Entry& entry) { return !(entry.key.object | entry.key.processIdentifier); }
    static bool IsDeleted(const Entry& entry) { return entry.key.processIdentifier == DeletedProcessIdentifier; }
    static bool Matches(const Entry& entry, const Key& key) {
        return entry.key.object == key.object && entry.key.processIdentifier == key.processIdentifier;
    }
    static void Store(Entry& entry, const Key& key) { entry.key = key; }
    static const Key& KeyOf(const Entry& entry) { return entry.key; }
    static void MarkDeleted(Entry& entry) { entry.key = {0, DeletedProcessIdentifier}; }
};

using DocumentsMap = WtfAbi::HashTable<DocumentsMapTraits>;

static_assert(sizeof(DocumentsMap) == 8);
static_assert(sizeof(DocumentsMapTraits::Entry) == 24);
static_assert(offsetof(DocumentsMapTraits::Entry, document) == 16);

DocumentsMap& AllDocumentsMap();
Document* DocumentByIdentifier(const ScriptExecutionContextIdentifier& identifier);
void RequireNoFrame(const Document& document, const char* function);
void RequireNoPage(const Document& document, const char* function);
Document& TopDocumentOf(const Document& document);
Document& EnsureTemplateDocument(Document& document);

void InitializeDocument(Document& document, const WtfAbi::URL& url, std::uint16_t documentClasses);
void DestroyDocumentMembers(Document& document);

inline bool IsValid(const WtfAbi::URL& url) { return (url.bits & 1) != 0; }
void SetDocumentUrl(Document& document, const WtfAbi::URL& url);
void UpdateBaseUrl(Document& document);
void SetBaseElementUrl(Document& document, const String& href);
WebCoreAbi::OwnedUrl ParseUrl(const WtfAbi::URL& base, const WtfAbi::String& relative, const void* queryEncoding = nullptr);
OwnedUrl CompleteUrl(const Document& document, const String& url, bool isUtf8Forced);
OwnedUrl CompleteFallbackUrl(const Document& document, const String& url, bool isUtf8Forced);
WebCoreAbi::SecurityOrigin& SecurityOriginOf(const Document& document);
void EnforceSandbox(Document& document, std::uint32_t flags);
String CreateUniqueOriginIdentifier();

void ReleaseConsoleMessageListener(WebCoreAbi::StringCallback* listener);
WebCoreAbi::SvgDocumentExtensions& EnsureSvgExtensions(Document& document);

}

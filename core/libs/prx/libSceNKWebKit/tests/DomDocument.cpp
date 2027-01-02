#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "DOM document check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

bool Is(const String& string, std::string_view text) {
    return WtfAbi::EqualsLiteral(string.impl, text);
}

bool Is(const WtfAbi::URL& url, std::string_view text) {
    return WtfAbi::EqualsLiteral(url.impl, text);
}

OwnedUrl Url(std::u16string text) {
    const OwnedUrl base;
    const String relative = WtfAbi::MakeString(std::move(text));
    OwnedUrl url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &relative, nullptr);
    return url;
}

Dom::Ref<Document> NewDocument(std::u16string url = {}) {
    return Dom::CreateDocument(true, {}, Url(std::move(url)));
}

template <typename TMember>
std::size_t OffsetOf(const Document& document, const TMember& member) {
    return static_cast<std::size_t>(reinterpret_cast<const unsigned char*>(&member) - reinterpret_cast<const unsigned char*>(&document));
}

void TestLayout() {
    const auto document = NewDocument();
    Require(OffsetOf(*document, document->frame) == 0x188);
    Require(OffsetOf(*document, document->svgExtensions) == 0x508);
    Require(OffsetOf(*document, document->styleRecalcCount) == 0x898);
    Require(OffsetOf(*document, document->createRenderers) == 0x8dc);
    Require(sizeof(HTMLDocument) == 0x9f0);
}

void TestInitialState() {
    const auto document = NewDocument();
    Require(document->treeScope == &document->scope && document->scope.documentScope == document.Get() && document->scope.rootNode == document.Get());
    Require(!document->frame && !document->documentElement && !document->focusedElement && !document->templateDocument);
    Require(document->documentClasses == DocumentClassHTML && !document->xmlVersion.impl);
    Require(document->compatibilityMode == CompatibilityMode::NoQuirks && !document->compatibilityModeLocked);
    Require(document->readyState == ReadyStateComplete && document->createRenderers && document->visualUpdatesAllowed);
    Require(document->xmlStandalone == XmlStandalone::Unspecified && !document->overrideLastModified.hasValue);
    Require(document->designMode == DesignMode::Inherit && document->loadEventDelayCount == 0 && document->context.reasonForSuspendingActiveDOMObjects == NoReasonForSuspension);
    Require(!document->url.impl && !document->documentURI.impl);
    Require(Is(_ZNK7WebCore14SecurityOrigin8toStringEv(&Dom::SecurityOriginOf(*document)), "null"));

    const auto xml = Dom::CreateDocument(false, {}, Url(u""));
    Require(!xml->documentClasses && Is(xml->xmlVersion, "1.0"));
    Require(xml->domTreeVersion > document->domTreeVersion);
}

void TestDocumentsMap() {
    Dom::DocumentsMap& documents = Dom::AllDocumentsMap();
    const unsigned count = documents.KeyCount();
    ScriptExecutionContextIdentifier identifier{};
    {
        const auto first = NewDocument();
        const auto second = NewDocument();
        identifier = first->context.identifier;
        Require(identifier.object && second->context.identifier.object == identifier.object + 1);
        Require(identifier.processIdentifier == second->context.identifier.processIdentifier && identifier.processIdentifier);
        Require(documents.KeyCount() == count + 2);
        Require(Dom::DocumentByIdentifier(identifier) == first.Get());
        Require(Dom::DocumentByIdentifier(second->context.identifier) == second.Get());
    }
    Require(documents.KeyCount() == count && !Dom::DocumentByIdentifier(identifier));
    for (unsigned round = 0; round < 100; ++round) NewDocument();
    Require(documents.KeyCount() == count && documents.DeletedCount() < documents.TableSize());

    const ScriptExecutionContextIdentifier other{identifier.object ^ 1, identifier.processIdentifier};
    const ScriptExecutionContextIdentifier otherProcess{identifier.object, identifier.processIdentifier + 1};
    const Dom::DocumentsMapTraits::Entry entry{identifier, nullptr};
    Require(Dom::DocumentsMapTraits::Matches(entry, identifier) && !Dom::DocumentsMapTraits::Matches(entry, other));
    Require(!Dom::DocumentsMapTraits::Matches(entry, otherProcess));

    struct Hashed {
        ScriptExecutionContextIdentifier identifier;
        unsigned hash;
    };
    constexpr std::array<Hashed, 3> Expected{{
        {{1, 1}, 1605454783},
        {{0x123456789, 7}, 3347328036},
        {{0xfedcba9876543210, 0x0123456789abcdef}, 2120722491},
    }};
    for (const Hashed& expected : Expected) Require(Dom::DocumentsMapTraits::Hash(expected.identifier) == expected.hash);

    Dom::DocumentsMap colliding;
    const auto* const first = colliding.Add({5, 1}).entry;
    Require(first == colliding.table);
    const auto* const second = colliding.Add({13, 1}).entry;
    Require(second == colliding.table + 3);
    Require(colliding.Find({13, 1}) == colliding.table + 3 && colliding.TableSize() == 8);
    colliding.Remove(colliding.Find({5, 1}));
    Require(!colliding.table->key.object && colliding.table->key.processIdentifier == ~std::uint64_t{0} && colliding.DeletedCount() == 1);
    Require(colliding.Find({13, 1}) == colliding.table + 3);
    colliding.Destroy();
}

void TestUrl() {
    const auto document = NewDocument(u"http://example.com/a/b?q#one:~:text=two:~:three");
    constexpr std::string_view Expected = "http://example.com/a/b?q#one:~:text=two:~:three";
    Require(Is(document->url, Expected) && Is(document->documentURI, Expected) && Is(document->baseURL, Expected));

    document->documentURI = WtfAbi::MakeString(u"unchanged");
    Dom::SetDocumentUrl(*document, Url(u"http://example.com/a/b?q#one:~:text=two:~:three"));
    Require(Is(document->documentURI, "unchanged"));
    Dom::SetDocumentUrl(*document, Url(u"https://other.example/c"));
    Require(Is(document->documentURI, "https://other.example/c") && Is(document->baseURL, "https://other.example/c"));
    Dom::SetDocumentUrl(*document, OwnedUrl());
    Require(Is(document->url, "about:blank"));

    document->baseURLOverride = Url(u"http://override.example/");
    Dom::UpdateBaseUrl(*document);
    Require(Is(document->baseURL, "http://override.example/"));
    document->baseElementURL = Url(u"http://element.example/");
    Dom::UpdateBaseUrl(*document);
    Require(Is(document->baseURL, "http://element.example/"));

    Require(Is(NewDocument(u"foo://host/x")->url, "foo://host/x"));
    Require(Is(NewDocument(u"about://host/path")->url, "about:///path"));
    Require(Is(NewDocument(u"data://host/x")->url, "data:///x"));
    Require(Is(NewDocument(u"javascript://host/x")->url, "javascript:///x"));
}

struct OriginCase {
    const char16_t* url;
    Dom::OriginSettings settings;
    std::string_view origin;
    bool enforcesFilePathSeparation;
    bool universalAccess;
    bool isInitialized;
};

void TestOriginOfAPage() {
    using enum StorageBlockingPolicy;
    constexpr OriginCase Cases[] = {
        {u"https://a.example:8443/x?q", {}, "https://a.example:8443", false, false, true},
        {u"file:///app0/x.html", {}, "null", true, false, true},
        {u"file:///app0/x.html", {true, false, true, false, BlockAll}, "file://", false, false, true},
        {u"file:///app0/x.html", {true, true, false, true, BlockThirdParty}, "file://", false, true, true},
        {u"file:///app0/x.html", {false, false, false, false, AllowAll}, "file://", false, true, true},
        {u"https://a.example/", {true, true, false, true, AllowAll}, "https://a.example", false, false, true},
        {u"https://a.example/", {false, false, false, true, AllowAll}, "https://a.example", false, true, true},
        {u"about:blank#x", {}, "null", false, false, false},
        {u"about:srcdoc", {}, "null", false, false, false},
    };
    for (const std::uint32_t version : {0x03200001u, 0x09000000u, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        for (const OriginCase& test : Cases) {
            const Dom::ParserEnvironment environment{true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/plain"), WtfAbi::MakeString(u"UTF-8"), test.settings}};
            const auto document = Dom::CreateDocument(true, environment, Url(test.url));
            const SecurityOrigin& origin = Dom::SecurityOriginOf(*document);
            const SecurityOriginView view = ViewSecurityOrigin(origin);
            Require(Is(_ZNK7WebCore14SecurityOrigin8toStringEv(&origin), test.origin));
            Require(view.enforcesFilePathSeparation == test.enforcesFilePathSeparation && view.universalAccess == test.universalAccess);
            Require(view.needsStorageAccessFromFileURLsQuirk == test.settings.needsStorageAccessFromFilesQuirk);
            Require(view.storageBlockingPolicy.value_or(test.settings.storageBlockingPolicy) == test.settings.storageBlockingPolicy);
            Require(document->context.haveInitializedSecurityOrigin == test.isInitialized);
            Require(WtfAbi::EqualStrings(document->cookieURL.impl, document->url.impl));
        }
    }
}

void TestPageOfADocument() {
    const Dom::ParserEnvironment environment{true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(u"UTF-8"), {}}};
    const auto document = Html::ParseDocument(u"<template>x</template>", environment, Url(u"https://a.example/"));
    const Dom::LoadedPage* page = Dom::LoadedPageOf(*document);
    Require(page && Is(page->mimeType, "text/html") && Is(page->encoding, "UTF-8"));
    Require(document->templateDocument && !Dom::LoadedPageOf(*document->templateDocument) && !Dom::LoadedPageOf(*NewDocument()));
}

void TestContentLanguage() {
    struct Case {
        std::u16string_view text;
        const char* language;
    };
    constexpr Case cases[] = {
        {u"<meta http-equiv=Content-Language content='de, en'><p>x", "de, en"},
        {u"<p>x<meta http-equiv=content-language content=fr>", "fr"},
        {u"<meta http-equiv=content-language content=fr><p><meta content=ja http-equiv=content-language>", "ja"},
        {u"<meta http-equiv=content-language content=fr><meta http-equiv=content-language content=''>", ""},
        {u"<meta http-equiv=content-language content=fr><meta http-equiv=content-language>", "fr"},
        {u"<meta http-equiv=content-language>", nullptr},
        {u"<meta http-equiv='content&#13;language' content=fr>", nullptr},
        {u"<meta http-equiv='content-language ' content=fr><meta name=content-language content=fr>", nullptr},
        {u"<template><meta http-equiv=content-language content=fr></template>", nullptr},
        {u"<svg><g http-equiv=content-language content=fr /></svg>", nullptr},
    };
    for (const Case& test : cases) {
        const auto document = Html::ParseDocument(test.text, false);
        const WtfAbi::StringImpl* language = document->contentLanguage.impl;
        Require(test.language ? WtfAbi::EqualsLiteral(language, test.language) : !language);
    }
    for (const bool isEnabled : {true, false}) {
        const Dom::ParserEnvironment environment{true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(u"UTF-8"), {}, isEnabled}};
        const auto document = Html::ParseDocument(cases[0].text, environment, Url(u"https://a.example/"));
        Require(static_cast<bool>(document->contentLanguage.impl) == isEnabled);
    }
}

void TestDocumentElement() {
    Node* element = nullptr;
    {
        const auto document = Html::ParseDocument(u"<p>x", false);
        element = document->documentElement;
        Require(element && element->refCountAndParentBit == 3);
        Require(document->compatibilityMode == CompatibilityMode::Quirks);
    }
    Require(Html::ParseDocument(u"<!DOCTYPE html>", false)->compatibilityMode == CompatibilityMode::NoQuirks);
}

void TestPolicyInMetadata() {
    const String relative = WtfAbi::MakeString(u"a");
    const auto complete = [&](std::u16string_view name) {
        const auto document = Html::ParseDocument(u"<meta http-equiv='" + std::u16string(name) + u"' content=\"base-uri 'none'\"><base href=http://base.example/>", false);
        return Is(Dom::CompleteUrl(*document, relative, false), "http://base.example/a");
    };
    Require(complete(u"content&#13;security&#13;policy") && complete(u"Content-Security-Policy-Report-Only"));
    bool isStopped = false;
    try {
        complete(u"Content-Security-Policy");
    } catch (const std::runtime_error&) {
        isStopped = true;
    }
    Require(isStopped);
}

void TestTemplateDocuments() {
    const unsigned count = Dom::AllDocumentsMap().KeyCount();
    Dom::Ref<Document> kept;
    DefaultWeakPtrImpl* contentAsWeak = nullptr;
    {
        const auto document = Html::ParseDocument(u"<template>a<template>b</template></template><template>c</template>", false);
        Document* templateDocument = document->templateDocument;
        Require(templateDocument && Dom::AllDocumentsMap().KeyCount() == count + 2);
        Require(templateDocument->templateDocumentHost->ptr == document.Get());
        Require(templateDocument->contextDocument->ptr == document.Get());
        Require(&Dom::EnsureTemplateDocument(*document) == templateDocument);
        Require(&Dom::EnsureTemplateDocument(*templateDocument) == templateDocument);
        Require(Is(templateDocument->url, "about:blank"));

        auto& element = static_cast<HTMLTemplateElement&>(*static_cast<const ContainerNode*>(document->documentElement->firstChild)->firstChild);
        auto& content = static_cast<TemplateContentDocumentFragment&>(*element.content);
        Require(content.host == &element && content.treeScope == &templateDocument->scope);
        contentAsWeak = Dom::CreateWeakPointer(content);
        Require(contentAsWeak->ptr == &content && contentAsWeak == content.weakPtrFactory && contentAsWeak->refCount == 2);
        kept = Dom::Ref<Document>(templateDocument);
    }
    Require(!kept->templateDocumentHost && !kept->contextDocument->ptr);
    Require(!contentAsWeak->ptr && contentAsWeak->refCount == 1);
    ReleaseWeakImpl(contentAsWeak);
    Require(Dom::AllDocumentsMap().KeyCount() == count + 1);
    kept = {};
    Require(Dom::AllDocumentsMap().KeyCount() == count);

    const auto context = NewDocument();
    DefaultWeakPtrImpl* contextAsWeak = Dom::CreateWeakPointer(*context);
    const std::uint32_t references = contextAsWeak->refCount;
    {
        const auto document = NewDocument();
        document->contextDocument = Dom::CreateWeakPointer(*context);
        Require(Dom::EnsureTemplateDocument(*document).contextDocument->ptr == context.Get());
        Require(contextAsWeak->refCount == references + 2);
    }
    Require(contextAsWeak->refCount == references);
    ReleaseWeakImpl(contextAsWeak);
}

void TestTemplateContentOutlivesTemplate() {
    Dom::Ref<ContainerNode> content;
    {
        const auto document = Html::ParseDocument(u"<template><b></b></template>", false);
        auto& element = static_cast<HTMLTemplateElement&>(*static_cast<const ContainerNode*>(document->documentElement->firstChild)->firstChild);
        content = Dom::Ref<ContainerNode>(element.content);
        Require(static_cast<TemplateContentDocumentFragment&>(*content).host == &element);
    }
    Require(!static_cast<TemplateContentDocumentFragment&>(*content).host && content->firstChild);
}

struct CountingListener : StringCallback {
    Document* document;
    int deletions;
};

void APS5_VABI AbortListener(StringCallback*) {
    std::abort();
}

void APS5_VABI DeleteCountingListener(StringCallback* self) {
    auto& listener = static_cast<CountingListener&>(*self);
    if (++listener.deletions > 1) return;
    Require(Dom::DocumentOf(*listener.document).refCountAndParentBit == 2);
    Dom::Retain(*listener.document);
    Dom::Release(*listener.document);
    ++listener.refCount;
    Dom::ReleaseConsoleMessageListener(&listener);
}

constexpr StringCallbackVtable CountingListenerVtable{AbortListener, AbortListener, DeleteCountingListener};

void TestDestructionReachedFromListener() {
    const unsigned count = Dom::AllDocumentsMap().KeyCount();
    for (const std::u16string_view text : {u"", u"<p id=a>x</p><template>y</template>"}) {
        CountingListener listener{{&CountingListenerVtable, nullptr, 1}, nullptr, 0};
        {
            const auto document = Html::ParseDocument(text, false);
            listener.document = document.Get();
            document->consoleMessageListener = &listener;
        }
        Require(listener.deletions == 1 && listener.refCount == 1);
        Require(Dom::AllDocumentsMap().KeyCount() == count);
    }

    CountingListener listener{{&CountingListenerVtable, nullptr, 1}, nullptr, 0};
    Dom::Ref<Element> element;
    {
        const auto document = Html::ParseDocument(u"<p>x", false);
        listener.document = document.Get();
        document->consoleMessageListener = &listener;
        element = Dom::Ref<Element>(document->documentElement);
    }
    Require(!listener.deletions && Dom::AllDocumentsMap().KeyCount() == count + 1);
    element = {};
    Require(listener.deletions == 1 && Dom::AllDocumentsMap().KeyCount() == count);
}

struct InspectingListener : StringCallback {
    Document* document;
    int deletions;
};

void APS5_VABI InspectDocument(StringCallback* self) {
    auto& listener = static_cast<InspectingListener&>(*self);
    ++listener.deletions;
    Document& document = *listener.document;
    Require(!document.consoleMessageListener && !Dom::DocumentByIdentifier(document.context.identifier));
    Require(document.context.securityOriginPolicy && ViewSecurityOrigin(Dom::SecurityOriginOf(document)).isUnique);
    Require(document.svgExtensions && document.svgExtensions->document == &document);
    if (document.templateDocument) Require(!document.templateDocument->templateDocumentHost && !document.contextDocument);
    else Require(document.contextDocument && document.contextDocument->ptr && !document.templateDocumentHost);
}

constexpr StringCallbackVtable InspectingListenerVtable{AbortListener, AbortListener, InspectDocument};

void TestListenerFindsTheOtherMembers() {
    InspectingListener listeners[2]{{{&InspectingListenerVtable, nullptr, 1}, nullptr, 0}, {{&InspectingListenerVtable, nullptr, 1}, nullptr, 0}};
    {
        const auto document = Html::ParseDocument(u"<template>x</template>", false);
        listeners[0].document = document.Get();
        listeners[1].document = document->templateDocument;
        for (InspectingListener& listener : listeners) {
            Dom::EnsureSvgExtensions(*listener.document);
            listener.document->consoleMessageListener = &listener;
        }
    }
    Require(listeners[0].deletions == 1 && listeners[1].deletions == 1);
}

void TestWeakPointerSet() {
    std::array<int, 40> objects{};
    std::array<DefaultWeakPtrImpl*, 40> factories{};
    {
        WeakPointerSet set;
        for (std::size_t index = 0; index < 30; ++index) {
            for (int time = 0; time < 2; ++time) set.Add(*EnsureWeakImpl(factories[index], &objects[index]));
            EnsureWeakImpl(factories[index + 10], &objects[index + 10]);
        }
        Require(set.set.KeyCount() == 30 && factories[0]->refCount == 2 && factories[0]->ptr == &objects[0]);
        Require(!set.Remove(nullptr) && !set.Remove(factories[35]));
        Require(set.Remove(factories[0]) && factories[0]->refCount == 1 && !set.Remove(factories[0]));
        factories[1]->ptr = nullptr;
        Require(!set.Remove(factories[1]) && set.set.KeyCount() == 29 && factories[1]->refCount == 2);
    }
    for (DefaultWeakPtrImpl* impl : factories) {
        Require(impl->refCount == 1);
        ReleaseWeakImpl(impl);
    }
}

}

int main() {
    ProgramSdkVersion::Set(0x06000000u);
    TestLayout();
    TestInitialState();
    TestDocumentsMap();
    TestUrl();
    TestOriginOfAPage();
    TestPageOfADocument();
    TestContentLanguage();
    TestDocumentElement();
    TestPolicyInMetadata();
    TestTemplateDocuments();
    TestTemplateContentOutlivesTemplate();
    TestDestructionReachedFromListener();
    TestListenerFindsTheOtherMembers();
    TestWeakPointerSet();
    std::puts("DOM document tests passed");
    return 0;
}

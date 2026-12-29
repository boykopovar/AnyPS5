#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramOrigin.hpp"
#include "prx/libSceNKWebKit/tests/ResourceRequestPrograms.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>

using NKWebKit::HttpAbi::HTTPHeaderMap;
using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::SecurityOrigin;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

namespace {

const auto Clean = &_ZN7WebCore39cleanHTTPRequestHeadersForAccessControlERNS_15ResourceRequestEN3WTF9OptionSetINS_29HTTPHeadersToKeepFromCleaningEEE;
const auto Update = &_ZN7WebCore29updateRequestForAccessControlERNS_15ResourceRequestERNS_14SecurityOriginENS_23StoredCredentialsPolicyE;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "CORS request check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename TAction> bool Throws(TAction action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct Text {
    StringImpl impl;
    explicit Text(const char* characters) : impl{0x40000002, static_cast<unsigned>(std::strlen(characters)), characters, 4} {}
    String Value() {
        impl.refCount += 2;
        return String(&impl);
    }
};

HTTPHeaderMap& Headers(auto& request) {
    return *reinterpret_cast<HTTPHeaderMap*>(&request.httpHeaderFields);
}

std::string Read(const String& value) {
    if (!value.impl) return "<null>";
    std::string text;
    for (unsigned index = 0; index < value.impl->length; ++index) {
        text.push_back(value.impl->hashAndFlags & 4 ? static_cast<const char*>(value.impl->data)[index]
                                                    : static_cast<char>(static_cast<const char16_t*>(value.impl->data)[index]));
    }
    return text;
}

std::string Header(auto& request, HTTPHeaderName name) {
    const String value = _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(&Headers(request), name);
    return Read(value);
}

void Set(auto& request, HTTPHeaderName name, Text& value) {
    const String text = value.Value();
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&request, name, &text);
}

template<typename Request>
Request* NewRequest() {
    auto* request = new Request{};
    request->allowCookies = true;
    request->resourceRequestUpdated = true;
    request->platformRequestUpdated = true;
    request->resourceRequestBodyUpdated = true;
    return request;
}

bool HasFetchMetadata() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

bool IsKeptByProgram(HTTPHeaderName name) {
    return name == HTTPHeaderName::CacheControl && ResourceRequestPrograms::IsWebKit610();
}

Text json("application/json");
Text plain("text/plain; charset=utf-8");
Text referrer("https://a.example/page");
Text originValue("https://a.example");
Text agent("agent/1.0");
Text encoding("gzip");
Text cache("no-cache");
Text dest("empty");
Text mode("cors");
Text site("cross-site");
Text accept("text/html");

template<typename Request>
Request* FilledRequest(Text& contentType) {
    auto* request = NewRequest<Request>();
    Set(*request, HTTPHeaderName::ContentType, contentType);
    Set(*request, HTTPHeaderName::Referer, referrer);
    Set(*request, HTTPHeaderName::Origin, originValue);
    Set(*request, HTTPHeaderName::UserAgent, agent);
    Set(*request, HTTPHeaderName::AcceptEncoding, encoding);
    Set(*request, HTTPHeaderName::CacheControl, cache);
    if (HasFetchMetadata()) {
        Set(*request, HTTPHeaderName::SecFetchDest, dest);
        Set(*request, HTTPHeaderName::SecFetchMode, mode);
        Set(*request, HTTPHeaderName::SecFetchSite, site);
    }
    Set(*request, HTTPHeaderName::Accept, accept);
    request->platformRequestUpdated = true;
    return request;
}

struct Expectation {
    std::uint8_t bit;
    HTTPHeaderName name;
    const char* value;
};

const Expectation Kept[] = {
    {NKWebKit::CorsAbi::KeepContentType, HTTPHeaderName::ContentType, "application/json"},
    {NKWebKit::CorsAbi::KeepReferer, HTTPHeaderName::Referer, "https://a.example/page"},
    {NKWebKit::CorsAbi::KeepOrigin, HTTPHeaderName::Origin, "https://a.example"},
    {NKWebKit::CorsAbi::KeepUserAgent, HTTPHeaderName::UserAgent, "agent/1.0"},
    {NKWebKit::CorsAbi::KeepAcceptEncoding, HTTPHeaderName::AcceptEncoding, "gzip"},
    {NKWebKit::CorsAbi::KeepCacheControl, HTTPHeaderName::CacheControl, "no-cache"},
};

template<typename Request>
void TestClean() {
    for (unsigned keep = 0; keep < 256; ++keep) {
        auto* request = FilledRequest<Request>(json);
        Clean(request, static_cast<std::uint8_t>(keep));
        for (const auto& expectation : Kept)
            Require(Header(*request, expectation.name) == ((keep & expectation.bit) || IsKeptByProgram(expectation.name) ? expectation.value : "<null>"));
        if (HasFetchMetadata()) {
            Require(Header(*request, HTTPHeaderName::SecFetchDest) == "<null>");
            Require(Header(*request, HTTPHeaderName::SecFetchMode) == "<null>");
            Require(Header(*request, HTTPHeaderName::SecFetchSite) == "<null>");
        }
        Require(Header(*request, HTTPHeaderName::Accept) == "text/html");
        const bool keepsAll = std::ranges::all_of(Kept, [&](const auto& expectation) { return (keep & expectation.bit) || IsKeptByProgram(expectation.name); });
        Require(request->platformRequestUpdated == (keepsAll && !HasFetchMetadata()));
        Require(request->allowCookies && request->resourceRequestUpdated);
    }
}

template<typename Request>
void TestCleanContentType() {
    auto* safe = FilledRequest<Request>(plain);
    Clean(safe, 0);
    Require(Header(*safe, HTTPHeaderName::ContentType) == "text/plain; charset=utf-8");
    Require(Header(*safe, HTTPHeaderName::Referer) == "<null>");

    auto* absent = NewRequest<Request>();
    Clean(absent, 0);
    Require(Header(*absent, HTTPHeaderName::ContentType) == "<null>");
    Require(!absent->platformRequestUpdated);
}

template<typename Request>
void TestCleanReleasesAtoms() {
    const auto* text = reinterpret_cast<const unsigned char*>("https://atom.example/");
    auto* request = NewRequest<Request>();
    String atom = _ZN3WTF14AtomStringImpl3addEPKhj(text, 21);
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(request, HTTPHeaderName::Referer, &atom);
    Require(atom.impl->refCount == 4);
    atom = String();
    Clean(request, 0);
    Require(Header(*request, HTTPHeaderName::Referer) == "<null>");
    Require(!_ZN3WTF14AtomStringImpl6lookUpEPKhj(text, 21).impl);
}

template<typename Request>
void TestCleanWithoutFetchMetadata() {
    if (HasFetchMetadata()) return;
    auto* request = NewRequest<Request>();
    const String name = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("Sec-Fetch-Dest"), 14);
    const String value = dest.Value();
    _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(request, &name, &value);
    Set(*request, HTTPHeaderName::UserAgent, agent);
    Clean(request, 0);
    Require(!Headers(*request).common.size && Headers(*request).uncommon.size == 1);
}

template<typename Request>
void TestCleanRejects() {
    Require(Throws([] { Clean(nullptr, 0); }));
    for (const std::uint8_t keep : {std::uint8_t(0), std::uint8_t(0x3F), std::uint8_t(0xFF)}) {
        auto* request = FilledRequest<Request>(json);
        request->resourceRequestUpdated = false;
        Require(Throws([&] { Clean(request, keep); }));
        request->resourceRequestUpdated = true;
        for (const auto& expectation : Kept)
            Require(Header(*request, expectation.name) == expectation.value);
        if (HasFetchMetadata()) Require(Header(*request, HTTPHeaderName::SecFetchDest) == "empty");
        Require(request->platformRequestUpdated);
    }
}

Text https("https");
Text host("b.example");
Text address("https://b.example:8443");

SecurityOrigin* TupleOrigin() {
    return (new ProgramOrigin(https.Value(), host.Value()))->Get();
}

SecurityOrigin* OpaqueOrigin() {
    return (new ProgramOrigin(ProgramOrigin::OpaqueOriginIdentifier{}))->Get();
}

template<typename Request>
void TestUpdate() {
    for (const unsigned policy : {0u, 1u, 2u, 3u, 7u, 255u}) {
        for (const bool allowed : {false, true}) {
            auto* request = FilledRequest<Request>(json);
            request->allowCookies = allowed;
            Update(request, TupleOrigin(), static_cast<std::uint8_t>(policy));
            Require(request->allowCookies == (policy == 1 && (allowed || !HasFetchMetadata())));
            Require(Header(*request, HTTPHeaderName::Origin) == "https://b.example");
            Require(Header(*request, HTTPHeaderName::Referer) == "https://a.example/page");
            Require(Header(*request, HTTPHeaderName::ContentType) == "application/json");
            Require(!request->platformRequestUpdated);
        }
    }

    auto* fresh = NewRequest<Request>();
    Update(fresh, OpaqueOrigin(), 1);
    Require(Header(*fresh, HTTPHeaderName::Origin) == "null");
    Require(fresh->allowCookies);
    Require(!fresh->platformRequestUpdated);
}

template<typename Request>
void TestUpdateWithCreatedOrigins() {
    const String text = address.Value();
    const auto origin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&text);
    const auto unique = _ZN7WebCore14SecurityOrigin12createUniqueEv();
    auto* request = NewRequest<Request>();
    Update(request, origin.get(), 1);
    Require(Header(*request, HTTPHeaderName::Origin) == "https://b.example:8443");
    Update(request, unique.get(), 1);
    Require(Header(*request, HTTPHeaderName::Origin) == "null");
}

template<typename Request>
void TestUpdateRejects() {
    auto* request = FilledRequest<Request>(json);
    Require(Throws([&] { Update(nullptr, TupleOrigin(), 1); }));
    Require(Throws([&] { Update(request, nullptr, 0); }));
    request->resourceRequestUpdated = false;
    Require(Throws([&] { Update(request, TupleOrigin(), 0); }));
    request->resourceRequestUpdated = true;
    Require(request->allowCookies && request->platformRequestUpdated);
    Require(Header(*request, HTTPHeaderName::Origin) == "https://a.example");
}

}

int main() {
    ResourceRequestPrograms::ForEachRequestLayout([]<typename Request>() {
        TestClean<Request>();
        TestCleanContentType<Request>();
        TestCleanReleasesAtoms<Request>();
        TestCleanWithoutFetchMetadata<Request>();
        TestCleanRejects<Request>();
        TestUpdate<Request>();
        TestUpdateWithCreatedOrigins<Request>();
        TestUpdateRejects<Request>();
    });
    return 0;
}

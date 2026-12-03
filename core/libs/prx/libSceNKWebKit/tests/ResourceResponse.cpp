#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseStatusAbi.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WebCoreAbi::ResourceResponseStatusLayout;
using NKWebKit::WtfAbi::StringImpl;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ResourceResponseBase check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static StringImpl Make(const char* text) {
    return StringImpl{2, static_cast<unsigned>(std::strlen(text)), text, 4};
}

static void TestFields() {
    auto urlText = Make("http://a/");
    auto mime = Make("text/html");
    auto encoding = Make("utf-8");
    auto status = Make("OK");
    auto version = Make("HTTP/1.1");
    ResourceResponseBase response{};
    response.url.impl = &urlText;
    response.url.bits = 1 | (4 << 6);
    response.mimeType.impl = &mime;
    response.expectedContentLength = 1234567890123LL;
    response.textEncodingName.impl = &encoding;
    response.httpStatusText.impl = &status;
    response.httpVersion.impl = &version;
    response.httpHeaderFields.common.capacity = 9;

    Require(&_ZNK7WebCore20ResourceResponseBase3urlEv(&response) == &response.url);
    Require(&_ZNK7WebCore20ResourceResponseBase8mimeTypeEv(&response) == &response.mimeType);
    Require(_ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(&response) == 1234567890123LL);
    Require(&_ZNK7WebCore20ResourceResponseBase16textEncodingNameEv(&response) == &response.textEncodingName);
    Require(&_ZNK7WebCore20ResourceResponseBase14httpStatusTextEv(&response) == &response.httpStatusText);
    Require(&_ZNK7WebCore20ResourceResponseBase11httpVersionEv(&response) == &response.httpVersion);
    Require(&_ZNK7WebCore20ResourceResponseBase16httpHeaderFieldsEv(&response) == &response.httpHeaderFields);
    Require(_ZNK7WebCore20ResourceResponseBase16httpHeaderFieldsEv(&response).common.capacity == 9);
    Require(urlText.refCount == 2 && mime.refCount == 2);
    response.expectedContentLength = -1;
    Require(_ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(&response) == -1);
}

static void TestHTTPFamily() {
    auto http = Make("http://a/");
    auto https = Make("HTTPS://a/");
    auto file = Make("file:///a");
    auto ftp = Make("ftp://a/");
    ResourceResponseBase response{};
    Require(!_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
    response.url.impl = &http;
    response.url.bits = 1 | (4 << 6);
    Require(_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
    response.url.impl = &https;
    Require(_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
    response.url.impl = &file;
    Require(!_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
    response.url.impl = &ftp;
    Require(!_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
    response.url.impl = &http;
    response.url.bits = 0;
    Require(!_ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(&response));
}

static void TestNull() {
    bool thrown = false;
    try {
        _ZNK7WebCore20ResourceResponseBase3urlEv(nullptr);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown);
}

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WtfAbi::String;

static String Text(std::string_view value) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(value.data()), static_cast<unsigned>(value.size()));
}

static String Text(std::u16string_view value) {
    return _ZN3WTF10StringImpl6createEPKDsj(value.data(), static_cast<unsigned>(value.size()));
}

static std::u16string Contents(const String& value) {
    Require(value.impl != nullptr);
    if (value.impl->hashAndFlags & 4) {
        const auto* bytes = static_cast<const unsigned char*>(value.impl->data);
        return {bytes, bytes + value.impl->length};
    }
    return {static_cast<const char16_t*>(value.impl->data), value.impl->length};
}

template<class Entry>
static void ReleaseHeaders(NKWebKit::HttpAbi::HeaderVector<Entry>& entries) {
    if (entries.buffer) {
        std::destroy_n(entries.buffer, entries.size);
        _ZN3WTF8fastFreeEPv(entries.buffer);
    }
}

struct ResponseFixture {
    ResourceResponseBase response{};

    ~ResponseFixture() {
        ReleaseHeaders(response.httpHeaderFields.common);
        ReleaseHeaders(response.httpHeaderFields.uncommon);
    }

    void Set(HTTPHeaderName header, const String& value) {
        _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&response, header, value);
    }

    String Get(HTTPHeaderName header) const {
        return _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(&response, header);
    }
};

static void TestHeaderMutation() {
    ResponseFixture fixture;
    const auto* borrowed = &_ZNK7WebCore20ResourceResponseBase16httpHeaderFieldsEv(&fixture.response);
    Require(!fixture.Get(HTTPHeaderName::ContentType).impl);

    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(
        &fixture.response, Text(u"cOnTeNt-tYpE"), Text("text/plain"));
    _ZN7WebCore20ResourceResponseBase18addHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(
        &fixture.response, HTTPHeaderName::ContentType, Text(u"text/html"));
    Require(Contents(fixture.Get(HTTPHeaderName::ContentType)) == u"text/plain, text/html");
    Require(borrowed->common.size == 1);

    _ZN7WebCore20ResourceResponseBase18addHTTPHeaderFieldERKN3WTF6StringES4_(
        &fixture.response, Text("X-Example"), Text("one"));
    _ZN7WebCore20ResourceResponseBase18addHTTPHeaderFieldERKN3WTF6StringES4_(
        &fixture.response, Text(u"x-example"), Text("two"));
    Require(borrowed->uncommon.size == 1);
    Require(Contents(borrowed->uncommon.buffer[0].value) == u"one, two");
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(
        &fixture.response, Text("X-EXAMPLE"), Text("replacement"));
    Require(borrowed->uncommon.size == 1);
    Require(Contents(borrowed->uncommon.buffer[0].value) == u"replacement");

    const auto oldValue = fixture.Get(HTTPHeaderName::ContentType);
    fixture.Set(HTTPHeaderName::ContentType, Text("text/xml"));
    Require(Contents(oldValue) == u"text/plain, text/html");
    Require(Contents(fixture.Get(HTTPHeaderName::ContentType)) == u"text/xml");
}

static void TestCacheControl() {
    ResponseFixture fixture;
    const auto* response = &fixture.response;
    Require(!_ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoCacheEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoStoreEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase29cacheControlContainsImmutableEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase34cacheControlContainsMustRevalidateEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase18cacheControlMaxAgeEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase32cacheControlStaleWhileRevalidateEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase23hasCacheValidatorFieldsEv(response));

    fixture.Set(HTTPHeaderName::Pragma, Text("no-cache"));
    Require(_ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoCacheEv(response));
    fixture.Set(HTTPHeaderName::CacheControl, Text(u"max-age=60, stale-while-revalidate=0, no-store, immutable, must-revalidate"));
    const auto maxAge = _ZNK7WebCore20ResourceResponseBase18cacheControlMaxAgeEv(response);
    const auto stale = _ZNK7WebCore20ResourceResponseBase32cacheControlStaleWhileRevalidateEv(response);
    Require(maxAge.hasValue && maxAge.seconds == 60);
    Require(stale.hasValue && stale.seconds == 0);
    Require(_ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoStoreEv(response));
    Require(_ZNK7WebCore20ResourceResponseBase29cacheControlContainsImmutableEv(response));
    Require(_ZNK7WebCore20ResourceResponseBase34cacheControlContainsMustRevalidateEv(response));

    fixture.Set(HTTPHeaderName::Pragma, Text(""));
    fixture.Set(HTTPHeaderName::CacheControl, Text("max-age=broken"));
    Require(!_ZNK7WebCore20ResourceResponseBase18cacheControlMaxAgeEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoCacheEv(response));
    fixture.Set(HTTPHeaderName::ETag, Text("\"abc\""));
    Require(_ZNK7WebCore20ResourceResponseBase23hasCacheValidatorFieldsEv(response));
    fixture.Set(HTTPHeaderName::ETag, Text(""));
    fixture.Set(HTTPHeaderName::LastModified, Text("invalid date"));
    Require(_ZNK7WebCore20ResourceResponseBase23hasCacheValidatorFieldsEv(response));
}

static void TestTimes() {
    ResponseFixture fixture;
    const auto* response = &fixture.response;
    Require(!_ZNK7WebCore20ResourceResponseBase4dateEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase7expiresEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase12lastModifiedEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase3ageEv(response).hasValue);

    fixture.Set(HTTPHeaderName::Date, Text("Sun, 06 Nov 1994 08:49:37 GMT"));
    fixture.Set(HTTPHeaderName::Expires, Text(u"Sunday, 06-Nov-94 08:49:37 GMT"));
    fixture.Set(HTTPHeaderName::LastModified, Text("Thu, 01 Jan 1970 00:00:00 GMT"));
    fixture.Set(HTTPHeaderName::Age, Text(u"  -2.5"));
    const auto date = _ZNK7WebCore20ResourceResponseBase4dateEv(response);
    const auto expires = _ZNK7WebCore20ResourceResponseBase7expiresEv(response);
    const auto modified = _ZNK7WebCore20ResourceResponseBase12lastModifiedEv(response);
    const auto age = _ZNK7WebCore20ResourceResponseBase3ageEv(response);
    Require(date.hasValue && date.seconds == 784111777);
    Require(expires.hasValue && expires.seconds == date.seconds);
    Require(modified.hasValue && modified.seconds == 0);
    Require(age.hasValue && age.seconds == -2.5);

    fixture.Set(HTTPHeaderName::Date, Text("invalid"));
    fixture.Set(HTTPHeaderName::Age, Text("10 "));
    Require(!_ZNK7WebCore20ResourceResponseBase4dateEv(response).hasValue);
    Require(!_ZNK7WebCore20ResourceResponseBase3ageEv(response).hasValue);
    fixture.Set(HTTPHeaderName::Age, Text("10x"));
    Require(!_ZNK7WebCore20ResourceResponseBase3ageEv(response).hasValue);
}

static void TestDisposition() {
    ResponseFixture fixture;
    const auto* response = &fixture.response;
    Require(!_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response).impl);

    fixture.Set(HTTPHeaderName::ContentDisposition, Text(u"  AtTaChMeNt ; filename=\"caf\u00e9.txt\""));
    Require(_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"caf\u00e9.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("inline; filename=plain.txt"));
    Require(!_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"plain.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment; Filename=ignored"));
    Require(_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(!_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment; filename=\"\""));
    Require(_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)).empty());
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment; filename=\""));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"\"");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text(u"\u2003attachment; filename=x"));
    Require(!_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("\v\f attachment\t\v; \vfilename\v=\va.txt\v"));
    Require(_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(_ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"a.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text(u"attachment\v;\vfilename=\v\"caf\u00e9 \v.txt\"\v"));
    Require(_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"caf\u00e9 \v.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment\x1f; filename=\x0e" "a.txt"));
    Require(!_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"\u000ea.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text(u"attachment\u00a0; filename=\u0085x"));
    Require(!_ZNK7WebCore20ResourceResponseBase12isAttachmentEv(response));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"\u0085x");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment; filename=caf\xc3\xa9.txt"));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"caf\u00e9.txt");
    fixture.Set(HTTPHeaderName::ContentDisposition, Text("attachment; filename=caf\xe9.txt"));
    Require(Contents(_ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(response)) == u"caf\u00e9.txt");

    auto sanitize = _ZN7WebCore20ResourceResponseBase25sanitizeSuggestedFilenameERKN3WTF6StringE;
    Require(!sanitize(String()).impl);
    Require(Contents(sanitize(Text(u"caf\u00e9.txt"))) == u"caf\u00e9.txt");
    Require(Contents(sanitize(Text("a\\b\"c"))) == u"a\\\\b\\\"c");
    Require(Contents(sanitize(Text("name;rest"))) == u"nam");
}

static void TestHTTP09() {
    auto version = Make("HTTP/0.9");
    auto suffix = Make("HTTP/0.9 extra");
    auto other = Make("HTTP/1.0");
    ResourceResponseBase response{};
    Require(!_ZNK7WebCore20ResourceResponseBase8isHTTP09Ev(&response));
    response.httpVersion.impl = &version;
    Require(_ZNK7WebCore20ResourceResponseBase8isHTTP09Ev(&response));
    response.httpVersion.impl = &suffix;
    Require(_ZNK7WebCore20ResourceResponseBase8isHTTP09Ev(&response));
    response.httpVersion.impl = &other;
    Require(!_ZNK7WebCore20ResourceResponseBase8isHTTP09Ev(&response));
}

using namespace NKWebKit::WebCoreAbi;

static bool IsNull(const ResourceResponseStatusLayout& response) {
    return response.stateBits & responseNullMask;
}

template<class Call>
static bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

static void TestDefaultConstruction() {
    for (auto construct : {_ZN7WebCore20ResourceResponseBaseC1Ev, _ZN7WebCore20ResourceResponseBaseC2Ev}) {
        alignas(ResourceResponseStatusLayout) unsigned char storage[sizeof(ResourceResponseStatusLayout)];
        std::memset(storage, 0xAB, sizeof(storage));
        auto& response = *reinterpret_cast<ResourceResponseStatusLayout*>(storage);
        construct(&response.head);

        Require(!response.head.url.impl && response.head.url.bits == 0 && response.head.url.queryEnd == 0);
        Require(!response.head.mimeType.impl && !response.head.textEncodingName.impl);
        Require(!response.head.httpStatusText.impl && !response.head.httpVersion.impl);
        Require(_ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(&response.head) == 0);
        Require(!response.head.httpHeaderFields.common.buffer && !response.head.httpHeaderFields.common.capacity);
        Require(!response.head.httpHeaderFields.common.size && !response.head.httpHeaderFields.uncommon.size);
        Require(!response.head.httpHeaderFields.uncommon.buffer && !response.head.httpHeaderFields.uncommon.capacity);
        Require(!response.networkLoadMetrics);
        Require(!response.certificateInfo.hasValue);
        Require(response.httpStatusCode == 0);
        Require(std::isnan(response.age) && std::isnan(response.date));
        Require(std::isnan(response.expires) && std::isnan(response.lastModified));
        Require(response.contentRange.firstBytePosition == 0 && response.contentRange.lastBytePosition == 0);
        Require(response.contentRange.instanceLength == ParsedContentRange::invalidLength);
        const auto& directives = response.cacheControlDirectives;
        Require(std::isnan(directives.maxAge) && std::isnan(directives.maxStale) && std::isnan(directives.staleWhileRevalidate));
        Require(!directives.noCache && !directives.noStore && !directives.mustRevalidate && !directives.immutable);
        Require(response.stateBits == responseNullMask && response.parseBits == 0 && response.taintingSourceBits == 0);
        Require(response.typeBits == static_cast<std::uint8_t>(ResponseType::Default));
        Require(IsNull(response));
        Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response.head) == 0);
        Require(_ZNK7WebCore20ResourceResponseBase6sourceEv(&response.head) == ResponseSource::Unknown);
        Require(!_ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(&response.head));
        Require(!_ZNK7WebCore20ResourceResponseBase13isRedirectionEv(&response.head));
    }
    Require(Throws([] { _ZN7WebCore20ResourceResponseBaseC1Ev(nullptr); }));
    Require(Throws([] { _ZN7WebCore20ResourceResponseBaseC2Ev(nullptr); }));
}

static void TestStatusCode() {
    ResourceResponseStatusLayout response{};
    Require(IsNull(response));
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(&response.head, 200);
    Require(!IsNull(response));
    Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response.head) == 200);
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(&response.head, -1);
    Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response.head) == -1);
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(&response.head, 70000);
    Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response.head) == 4464);

    for (int code = 0; code < 600; ++code) {
        _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(&response.head, code);
        Require(_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response.head) == code);
        Require(_ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(&response.head) == (code >= 200 && code < 300));
        Require(_ZNK7WebCore20ResourceResponseBase13isRedirectionEv(&response.head)
            == (code == 301 || code == 302 || code == 303 || code == 307 || code == 308));
    }

    ResourceResponseStatusLayout untouched{};
    Require(!_ZNK7WebCore20ResourceResponseBase13isRedirectionEv(&untouched.head));
    Require(IsNull(untouched));
    Require(Throws([] { _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(nullptr); }));
    Require(Throws([] { _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(nullptr, 200); }));
    Require(Throws([] { _ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(nullptr); }));
    Require(Throws([] { _ZNK7WebCore20ResourceResponseBase13isRedirectionEv(nullptr); }));
}

static void TestSetURL() {
    auto first = Make("http://a/");
    auto second = Make("https://b/path?q");
    NKWebKit::WtfAbi::URL url{&first, 1 | (4 << 6), 1, 2, 3, 4, 5, 6, 7};
    ResourceResponseStatusLayout response{};
    Require(IsNull(response));

    _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(&response.head, url);
    Require(!IsNull(response));
    Require(response.head.url.impl == &first && first.refCount == 4);
    Require(response.head.url.bits == url.bits && response.head.url.userStart == 1 && response.head.url.userEnd == 2);
    Require(response.head.url.passwordEnd == 3 && response.head.url.hostEnd == 4 && response.head.url.pathAfterLastSlash == 5);
    Require(response.head.url.pathEnd == 6 && response.head.url.queryEnd == 7);

    _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(&response.head, response.head.url);
    Require(response.head.url.impl == &first && first.refCount == 4 && response.head.url.queryEnd == 7);

    url.impl = &second;
    url.queryEnd = 9;
    _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(&response.head, url);
    Require(response.head.url.impl == &second && second.refCount == 4 && first.refCount == 2 && response.head.url.queryEnd == 9);

    _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(&response.head, NKWebKit::WtfAbi::URL{});
    Require(!response.head.url.impl && second.refCount == 2 && response.head.url.bits == 0);
    Require(Throws([&] { _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(nullptr, url); }));
}

static void TestExpectedContentLength() {
    ResourceResponseStatusLayout response{};
    Require(IsNull(response));
    _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(&response.head, -1);
    Require(!IsNull(response));
    Require(_ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(&response.head) == -1);
    _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(&response.head, 1234567890123LL);
    Require(_ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(&response.head) == 1234567890123LL);
    Require(Throws([] { _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(nullptr, 1); }));
}

static void TestTypeAndSource() {
    ResourceResponseStatusLayout response{};
    Require(IsNull(response));
    for (auto type : {ResponseType::Basic, ResponseType::Cors, ResponseType::Error, ResponseType::Opaque, ResponseType::Opaqueredirect, ResponseType::Default}) {
        response.stateBits = 0xFF;
        response.parseBits = 0xFF;
        response.taintingSourceBits = 0x10;
        response.typeBits = 0xF8;
        _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(&response.head, type);
        Require(!IsNull(response));
        Require(response.stateBits == 0xFE && response.parseBits == 0xFF && response.taintingSourceBits == 0x10);
        Require(response.typeBits == (0xF8 | static_cast<unsigned>(type)));
        Require(_ZNK7WebCore20ResourceResponseBase6sourceEv(&response.head) == ResponseSource::MemoryCache);
    }
    for (unsigned source = 0; source <= static_cast<unsigned>(ResponseSource::InspectorOverride); ++source) {
        response.taintingSourceBits = static_cast<std::uint8_t>((source << responseSourceShift) | 0xC3);
        Require(static_cast<unsigned>(_ZNK7WebCore20ResourceResponseBase6sourceEv(&response.head)) == source);
    }
    Require(Throws([] { _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(nullptr, ResponseType::Basic); }));
    Require(Throws([] { _ZNK7WebCore20ResourceResponseBase6sourceEv(nullptr); }));
}

static void TestCertificateInfo() {
    ResourceResponseStatusLayout response{};
    response.certificateInfo.value.verificationError = 9;
    response.certificateInfo.value.privateKeyPassword = reinterpret_cast<StringImpl*>(&response);
    _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(&response.head);
    const auto& certificate = response.certificateInfo;
    Require(certificate.hasValue && certificate.value.verificationError == 0);
    Require(!certificate.value.certificateChain.buffer && !certificate.value.certificateChain.size);
    Require(!certificate.value.certificateChain.capacity && !certificate.value.privateKey.buffer);
    Require(!certificate.value.privateKey.size && !certificate.value.privateKeyPassword);
    response.certificateInfo.value.verificationError = 7;
    _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(&response.head);
    Require(certificate.hasValue && certificate.value.verificationError == 7);
    Require(Throws([] { _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(nullptr); }));
}

static std::vector<HTTPHeaderName> CommonKeys(const ResourceResponseBase& response) {
    const auto& common = response.httpHeaderFields.common;
    std::vector<HTTPHeaderName> keys;
    for (unsigned index = 0; index < common.size; ++index) keys.push_back(common.buffer[index].key);
    return keys;
}

struct StatusFixture {
    ResourceResponseStatusLayout layout{};
    ResourceResponseBase& response{layout.head};

    ~StatusFixture() {
        ReleaseHeaders(response.httpHeaderFields.common);
        ReleaseHeaders(response.httpHeaderFields.uncommon);
    }

    void Set(HTTPHeaderName header, const String& value) {
        _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&response, header, value);
    }

    String Get(HTTPHeaderName header) const {
        return _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(&response, header);
    }
};

static void Populate(StatusFixture& fixture) {
    fixture.Set(HTTPHeaderName::SetCookie, Text("a=b"));
    fixture.Set(HTTPHeaderName::SetCookie2, Text("c=d"));
    fixture.Set(HTTPHeaderName::ContentType, Text("text/html"));
    fixture.Set(HTTPHeaderName::Location, Text("http://b/"));
    fixture.Set(HTTPHeaderName::Connection, Text("close"));
    fixture.Set(HTTPHeaderName::CacheControl, Text("no-store"));
    fixture.Set(HTTPHeaderName::ContentLength, Text("5"));
    fixture.Set(HTTPHeaderName::Authorization, Text("secret"));
    fixture.Set(HTTPHeaderName::CrossOriginOpenerPolicy, Text("same-origin"));
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&fixture.response, Text("X-Custom"), Text("v"));
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&fixture.response, Text("X-Other"), Text("w"));
}

static void SetTainting(ResourceResponseStatusLayout& response, ResponseTainting tainting) {
    response.taintingSourceBits = static_cast<std::uint8_t>(
        (response.taintingSourceBits & ~(responseTaintingMask << responseTaintingShift))
        | (static_cast<unsigned>(tainting) << responseTaintingShift));
}

static void Sanitize(StatusFixture& fixture, ResponseSanitizationType type) {
    _ZN7WebCore20ResourceResponseBase24sanitizeHTTPHeaderFieldsENS0_16SanitizationTypeE(&fixture.response, type);
}

static std::vector<std::u16string> UncommonKeys(const ResourceResponseBase& response) {
    const auto& uncommon = response.httpHeaderFields.uncommon;
    std::vector<std::u16string> keys;
    for (unsigned index = 0; index < uncommon.size; ++index) keys.push_back(Contents(uncommon.buffer[index].key));
    return keys;
}

static void TestSanitize() {
    using Keys = std::vector<HTTPHeaderName>;
    using Names = std::vector<std::u16string>;
    const Keys withoutCookies{HTTPHeaderName::ContentType, HTTPHeaderName::Location, HTTPHeaderName::Connection,
        HTTPHeaderName::CacheControl, HTTPHeaderName::ContentLength, HTTPHeaderName::Authorization, HTTPHeaderName::CrossOriginOpenerPolicy};
    {
        StatusFixture fixture;
        Populate(fixture);
        Require(CommonKeys(fixture.response).size() == 9 && fixture.response.httpHeaderFields.uncommon.size == 2);
        Sanitize(fixture, ResponseSanitizationType::RemoveCookies);
        Require(CommonKeys(fixture.response) == withoutCookies);
        Require(UncommonKeys(fixture.response) == Names({u"X-Custom", u"X-Other"}));
        Require(Contents(fixture.Get(HTTPHeaderName::Location)) == u"http://b/");
    }
    {
        StatusFixture fixture;
        Populate(fixture);
        _ZN7WebCore13HTTPHeaderMap6appendERKN3WTF6StringES4_(&fixture.response.httpHeaderFields, Text("Location"), Text("http://c/"));
        Require(CommonKeys(fixture.response).size() == 10);
        Sanitize(fixture, ResponseSanitizationType::Redirection);
        Require(CommonKeys(fixture.response) == Keys({HTTPHeaderName::Location, HTTPHeaderName::CacheControl,
            HTTPHeaderName::CrossOriginOpenerPolicy, HTTPHeaderName::Location}));
        Require(fixture.response.httpHeaderFields.uncommon.size == 0);
        Require(Contents(fixture.Get(HTTPHeaderName::Location)) == u"http://b/");
        Require(Contents(fixture.Get(HTTPHeaderName::CrossOriginOpenerPolicy)) == u"same-origin");
    }
    {
        StatusFixture fixture;
        Populate(fixture);
        SetTainting(fixture.layout, ResponseTainting::Basic);
        Sanitize(fixture, ResponseSanitizationType::CrossOriginSafe);
        Require(CommonKeys(fixture.response) == withoutCookies);
        Require(UncommonKeys(fixture.response) == Names({u"X-Custom", u"X-Other"}));
    }
    for (auto tainting : {ResponseTainting::Opaque, ResponseTainting::Opaqueredirect}) {
        StatusFixture fixture;
        Populate(fixture);
        fixture.Set(HTTPHeaderName::AccessControlExposeHeaders, Text("Connection, X-Custom"));
        SetTainting(fixture.layout, tainting);
        Sanitize(fixture, ResponseSanitizationType::CrossOriginSafe);
        Require(CommonKeys(fixture.response) == Keys({HTTPHeaderName::ContentType, HTTPHeaderName::Location,
            HTTPHeaderName::CacheControl, HTTPHeaderName::ContentLength, HTTPHeaderName::AccessControlExposeHeaders}));
        Require(fixture.response.httpHeaderFields.uncommon.size == 0);
        Require(Contents(fixture.Get(HTTPHeaderName::ContentType)) == u"text/html");
    }
    struct CorsCase {
        const char* expose;
        Keys common;
        Names uncommon;
    };
    const Keys safe{HTTPHeaderName::ContentType, HTTPHeaderName::Location, HTTPHeaderName::CacheControl, HTTPHeaderName::ContentLength};
    const auto with = [&](HTTPHeaderName extra) {
        auto keys = safe;
        keys.push_back(extra);
        return keys;
    };
    const Keys exposedSafe = with(HTTPHeaderName::AccessControlExposeHeaders);
    const std::vector<CorsCase> cases{
        {nullptr, safe, {}},
        {"x-custom ,, CONNECTION\t", {HTTPHeaderName::ContentType, HTTPHeaderName::Location, HTTPHeaderName::Connection,
            HTTPHeaderName::CacheControl, HTTPHeaderName::ContentLength, HTTPHeaderName::AccessControlExposeHeaders}, {u"X-Custom"}},
        {"x-custom, bad token, Connection", exposedSafe, {}},
        {"x-custom, na(me", exposedSafe, {}},
        {"*", withoutCookies, {u"X-Custom", u"X-Other"}},
        {"x-other, *", withoutCookies, {u"X-Custom", u"X-Other"}},
    };
    for (const auto& test : cases) {
        StatusFixture fixture;
        Populate(fixture);
        if (test.expose) fixture.Set(HTTPHeaderName::AccessControlExposeHeaders, Text(test.expose));
        SetTainting(fixture.layout, ResponseTainting::Cors);
        Sanitize(fixture, ResponseSanitizationType::CrossOriginSafe);
        auto expected = test.common;
        if (test.expose && expected == withoutCookies) expected.push_back(HTTPHeaderName::AccessControlExposeHeaders);
        Require(CommonKeys(fixture.response) == expected);
        Require(UncommonKeys(fixture.response) == test.uncommon);
    }
    {
        StatusFixture fixture;
        Populate(fixture);
        Require(Throws([&] { Sanitize(fixture, static_cast<ResponseSanitizationType>(3)); }));
        Require(CommonKeys(fixture.response).size() == 9);
        Require(Throws([] { _ZN7WebCore20ResourceResponseBase24sanitizeHTTPHeaderFieldsENS0_16SanitizationTypeE(nullptr, ResponseSanitizationType::Redirection); }));
    }
}

int main() {
    TestFields();
    TestHTTPFamily();
    TestHeaderMutation();
    TestCacheControl();
    TestTimes();
    TestDisposition();
    TestHTTP09();
    TestNull();
    TestDefaultConstruction();
    TestStatusCode();
    TestSetURL();
    TestExpectedContentLength();
    TestTypeAndSource();
    TestCertificateInfo();
    TestSanitize();
    return 0;
}

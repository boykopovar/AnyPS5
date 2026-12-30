#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using NKWebKit::WebCoreAbi::ResourceRequestBase;
using NKWebKit::WebCoreAbi::SecurityOrigin;
using NKWebKit::WebCoreAbi::SecurityOriginData;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;
using OriginRef = WebCore::Ref<SecurityOrigin>;

namespace {

constexpr std::size_t None = 0;

struct Form {
    int webKit;
    std::size_t dataSize;
    std::size_t portValue;
    std::size_t hasPort;
    std::size_t domain;
    std::size_t filePath;
    std::size_t isUnique;
    std::size_t universalAccess;
    std::size_t domainWasSetInDOM;
    std::size_t canLoadLocalResources;
    std::size_t storageBlockingPolicy;
    std::size_t enforcesFilePathSeparation;
    std::size_t needsStorageAccessFromFileURLsQuirk;
    std::size_t isPotentiallyTrustworthy;
    std::size_t hasTrust;
    std::size_t isLocal;
};

constexpr Form form610{610, 24, 18, 16, 32, 40, 48, 49, 50, 51, 52, 56, 57, 58, None, 59};
constexpr Form form613{613, 24, 16, 18, 32, 40, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57};
constexpr Form form616{616, 32, 16, 18, 40, 48, None, 56, 57, 58, None, 59, 60, 61, 62, 63};

constexpr std::pair<std::uint32_t, const Form*> programs[] = {
    {0, &form613},          {1, &form610},          {0x02000000, &form610}, {0x03200001, &form610},
    {0x05500000, &form610}, {0x05ffffff, &form610}, {0x06000000, &form613},
    {0x08ffffff, &form613}, {0x09000000, &form616}, {0x13400000, &form616}, {0xffffffff, &form616},
};

std::uint32_t sdkVersion;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "SecurityOriginVersions check failed at line %d for SDK version %08x\n", line, sdkVersion);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template<typename TFunction>
bool ThrowsNotImplemented(TFunction&& function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

StringImpl* Share(const String& string) {
    String copy(string);
    return std::exchange(copy.impl, nullptr);
}

std::string Narrow(const StringImpl* impl) {
    if (!impl) return "<null>";
    std::string result;
    const auto view = NKWebKit::WtfAbi::ViewOf(impl);
    for (unsigned i = 0; i < view.length; ++i) result.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, i)));
    return result;
}

std::string Narrow(const String& value) {
    return Narrow(value.impl);
}

template<typename TValue>
TValue At(const void* object, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const std::byte*>(object) + offset, sizeof(value));
    return value;
}

template<typename TValue>
void Put(void* object, std::size_t offset, TValue value) {
    std::memcpy(static_cast<std::byte*>(object) + offset, &value, sizeof(value));
}

std::string TextAt(const void* object, std::size_t offset) {
    return Narrow(At<const StringImpl*>(object, offset));
}

struct ParsedURL {
    explicit ParsedURL(std::string_view text) : input(Text(text)) {
        const URL base{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &input, nullptr);
        owner.impl = url.impl;
    }
    String input;
    URL url{};
    String owner;
};

OriginRef Create(std::string_view text) {
    const ParsedURL parsed(text);
    return _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&parsed.url);
}

std::string ToString(const OriginRef& origin) {
    return Narrow(_ZNK7WebCore14SecurityOrigin8toStringEv(origin.get()));
}

bool SameOrigin(const OriginRef& a, const OriginRef& b) {
    return _ZNK7WebCore14SecurityOrigin14isSameOriginAsERKS0_(a.get(), b.get());
}

bool CanAccess(const OriginRef& a, const OriginRef& b) {
    return _ZNK7WebCore14SecurityOrigin9canAccessERKS0_(a.get(), b.get());
}

bool CanAccessStorage(const OriginRef& origin, const OriginRef* top, std::uint32_t thirdParty = 1) {
    return _ZNK7WebCore14SecurityOrigin16canAccessStorageEPKS0_NS0_25ShouldAllowFromThirdPartyE(origin.get(), top ? top->get() : nullptr, thirdParty);
}

std::string CachePartition(const OriginRef& origin) {
    return Narrow(_ZNK7WebCore14SecurityOrigin23domainForCachePartitionEv(origin.get()));
}

bool IsUnique(const OriginRef& origin, const Form& form) {
    return form.isUnique ? At<bool>(origin.get(), form.isUnique) : At<std::uint32_t>(origin.get(), 32) == 1;
}

struct Data {
    alignas(8) std::array<std::byte, 40> bytes{};
    String protocol;
    String host;

    Data(const Form& form, const char* protocolText, const char* hostText, int port = -1)
        : protocol(protocolText ? Text(protocolText) : String()), host(hostText ? Text(hostText) : String()) {
        bytes.fill(std::byte{0xab});
        Put(bytes.data(), 0, protocol.impl);
        Put(bytes.data(), 8, host.impl);
        Put(bytes.data(), form.hasPort, port >= 0);
        Put(bytes.data(), form.portValue, static_cast<std::uint16_t>(port >= 0 ? port : 0xabab));
        if (form.webKit == 616) Put(bytes.data(), 24, std::uint32_t{0});
    }

    Data(std::uint64_t object, std::uint64_t process) {
        bytes.fill(std::byte{0xab});
        Put(bytes.data(), 0, object);
        Put(bytes.data(), 8, process);
        Put(bytes.data(), 24, std::uint32_t{1});
    }

    const SecurityOriginData* get() const { return reinterpret_cast<const SecurityOriginData*>(bytes.data()); }
};

bool Equal(const Data& a, const Data& b) {
    return _ZN7WebCoreeqERKNS_18SecurityOriginDataES2_(a.get(), b.get());
}

std::string ToString(const Data& data) {
    return Narrow(_ZNK7WebCore18SecurityOriginData8toStringEv(data.get()));
}

std::string DatabaseIdentifier(const Data& data) {
    return Narrow(_ZNK7WebCore18SecurityOriginData18databaseIdentifierEv(data.get()));
}

struct Result {
    alignas(8) std::array<std::byte, 40> bytes{};

    Result() { bytes.fill(std::byte{0xcd}); }
    SecurityOriginData* get() { return reinterpret_cast<SecurityOriginData*>(bytes.data()); }
    bool EndsAt(std::size_t size) const {
        for (std::size_t index = size; index < bytes.size(); ++index) {
            if (bytes[index] != std::byte{0xcd}) return false;
        }
        return true;
    }
    void ReleaseStrings() {
        String protocol(At<StringImpl*>(bytes.data(), 0));
        String host(At<StringImpl*>(bytes.data(), 8));
    }
};

void TestData(const Form& form) {
    const Data https(form, "https", "example.com", 8443);
    Require(ToString(https) == "https://example.com:8443");
    Require(DatabaseIdentifier(https) == "https_example.com_8443");
    Require(Equal(https, Data(form, "https", "example.com", 8443)));
    Require(!Equal(https, Data(form, "https", "example.com", 8444)));
    Require(!Equal(https, Data(form, "https", "example.com")));
    Require(!Equal(https, Data(form, "https", "example.org", 8443)));
    Require(!Equal(https, Data(form, "http", "example.com", 8443)));

    const Data noPort(form, "http", "example.com");
    Require(ToString(noPort) == "http://example.com");
    Require(DatabaseIdentifier(noPort) == "http_example.com_0");
    Require(Equal(noPort, Data(form, "http", "example.com")));
    Require(!Equal(noPort, Data(form, "http", "example.com", 0)));
    Require(ToString(Data(form, "http", "example.com", 0)) == "http://example.com:0");

    const Data empty(form, nullptr, nullptr);
    Require(ToString(empty) == (form.webKit == 610 ? "://" : "<null>"));
    Require(DatabaseIdentifier(empty) == "__0");

    Result copy;
    Require(_ZNK7WebCore18SecurityOriginData12isolatedCopyEv(copy.get(), https.get()) == copy.get());
    Require(copy.EndsAt(form.dataSize));
    Require(TextAt(copy.bytes.data(), 0) == "https" && TextAt(copy.bytes.data(), 8) == "example.com");
    Require(At<void*>(copy.bytes.data(), 0) != https.protocol.impl);
    Require(At<bool>(copy.bytes.data(), form.hasPort) && At<std::uint16_t>(copy.bytes.data(), form.portValue) == 8443);
    copy.ReleaseStrings();

    Result none;
    Require(_ZN7WebCore18SecurityOriginData9fromFrameEPNS_5FrameE(none.get(), nullptr) == none.get());
    Require(none.EndsAt(form.dataSize));
    Require(!At<void*>(none.bytes.data(), 0) && !At<void*>(none.bytes.data(), 8) && !At<bool>(none.bytes.data(), form.hasPort));
    if (form.webKit == 616) Require(At<std::uint32_t>(none.bytes.data(), 24) == 0);

    const auto origin = _ZNK7WebCore18SecurityOriginData14securityOriginEv(https.get());
    Require(!IsUnique(origin, form) && ToString(origin) == "https://example.com:8443");
}

void TestOpaqueData() {
    const Data opaque(5, 9);
    Require(ToString(opaque) == "<null>");
    Require(DatabaseIdentifier(opaque) == "__0");
    Require(Equal(opaque, Data(5, 9)));
    Require(!Equal(opaque, Data(5, 10)));
    Require(!Equal(opaque, Data(6, 9)));
    Require(!Equal(opaque, Data(form616, nullptr, nullptr)));
    Result copy;
    _ZNK7WebCore18SecurityOriginData12isolatedCopyEv(copy.get(), opaque.get());
    Require(At<std::uint64_t>(copy.bytes.data(), 0) == 5 && At<std::uint64_t>(copy.bytes.data(), 8) == 9 && At<std::uint32_t>(copy.bytes.data(), 24) == 1);
    Require(ToString(_ZNK7WebCore18SecurityOriginData14securityOriginEv(opaque.get())) == "null");
}

void TestLegacyOriginParts(const Form& form) {
    using Port = NKWebKit::WebCoreAbi::OptionalPort610;
    constexpr auto create = _ZN7WebCore14SecurityOrigin6createERKN3WTF6StringES4_NS1_8OptionalItEE;
    const String protocol = Text("https");
    const String host = Text("example.com");
    const Port port{true, 8443};
    if (form.webKit != 610) {
        Require(ThrowsNotImplemented([&] { create(&protocol, &host, &port); }));
        return;
    }

    const auto check = [&](const char* scheme, const char* name, int supplied, int expectedPort, std::string_view expected) {
        const Data data(form, scheme, name, supplied);
        const auto* optional = reinterpret_cast<const Port*>(data.bytes.data() + form.hasPort);
        const auto before = data.bytes;
        const auto origin = create(&data.protocol, &data.host, optional);
        Require(data.bytes == before);
        Require(ToString(origin) == expected);
        Require(At<bool>(origin.get(), 8 + form.hasPort) == (expectedPort >= 0));
        if (expectedPort >= 0) Require(At<std::uint16_t>(origin.get(), 8 + form.portValue) == expectedPort);
        const auto reference = _ZNK7WebCore18SecurityOriginData14securityOriginEv(data.get());
        Require(ToString(reference) == expected && IsUnique(origin, form) == IsUnique(reference, form));
        Require(TextAt(origin.get(), form.domain) == TextAt(reference.get(), form.domain));
    };
    check("HTTPS", "Ex%61mple.COM", 8443, 8443, "https://example.com:8443");
    check("https", "example.com", 443, -1, "https://example.com");
    check("https", "example.com", 0, 0, "https://example.com:0");
    check("http", "example.com:81", -1, 81, "http://example.com:81");
    check("http", "example.com:81", 80, 81, "http://example.com:81");
    check("http", "example.com:81", 65535, 65535, "http://example.com:65535");
    check("file", "server", 1, 1, "file://");
    check("blob", "example.com", 9, 9, "://:9");
    check("https", nullptr, -1, -1, "null");

    const auto protocolRefs = protocol.impl->refCount;
    const auto hostRefs = host.impl->refCount;
    GuestPages pages;
    auto* flag = pages.LastBytes(2);
    const auto* partial = reinterpret_cast<const Port*>(flag);
    *flag = 0;
    Require(ToString(create(&protocol, &host, partial)) == "https://example.com");
    const auto reject = [&](const String* scheme, const String* name, const Port* optional) {
        try {
            create(scheme, name, optional);
        } catch (const std::invalid_argument&) {
            Require(protocol.impl->refCount == protocolRefs && host.impl->refCount == hostRefs);
            return;
        }
        Require(false);
    };
    *flag = 1;
    reject(&protocol, &host, partial);
    auto* malformed = pages.LastBytes(sizeof(Port));
    *malformed = 2;
    reject(&protocol, &host, reinterpret_cast<const Port*>(malformed));
    reject(nullptr, &host, &port);
    reject(&protocol, nullptr, &port);
    reject(&protocol, reinterpret_cast<const String*>(pages.LastBytes(0)), &port);
    const auto* unreadable = reinterpret_cast<const StringImpl*>(pages.LastBytes(0));
    reject(&protocol, reinterpret_cast<const String*>(&unreadable), &port);
    reject(&protocol, &host, nullptr);
    reject(&protocol, &host, reinterpret_cast<const Port*>(pages.LastBytes(0)));
}

void TestOriginOfData(const Form& form) {
    const auto create = [&](const char* protocol, const char* host, int port = -1) {
        const Data data(form, protocol, host, port);
        return _ZNK7WebCore18SecurityOriginData14securityOriginEv(data.get());
    };
    const auto file = create("file", "server", 1);
    Require(TextAt(file.get(), 16) == "server" && TextAt(file.get(), form.filePath) == "/");
    Require(At<bool>(file.get(), 8 + form.hasPort) && At<std::uint16_t>(file.get(), 8 + form.portValue) == 1);
    Require(ToString(create("https", "a.example", 443)) == "https://a.example");
    if (form.webKit == 616) {
        Require(ToString(create("HTTPS", "A.example", 1)) == "HTTPS://A.example:1");
        Require(ToString(create("blob", "a.example")) == "blob://a.example");
        Require(ThrowsNotImplemented([&] { create("x-local", "a.example"); }));
        return;
    }
    Require(ToString(create("HTTPS", "A.example", 1)) == "https://a.example:1");
    const auto blob = create("blob", "a.example", 9);
    Require(IsUnique(blob, form) == (form.webKit == 613) && ToString(blob) == (form.webKit == 610 ? "://:9" : "null"));
    Require(TextAt(blob.get(), 8).empty() && TextAt(blob.get(), 16).empty() && TextAt(blob.get(), form.domain).empty());
    Require(At<bool>(blob.get(), 8 + form.hasPort) && At<std::uint16_t>(blob.get(), 8 + form.portValue) == 9);
    Require(IsUnique(create("blob", "a b"), form));
    const auto local = create("x-local", "a.example", 9);
    Require(IsUnique(local, form) == (form.webKit == 613) && At<bool>(local.get(), form.isLocal) == (form.webKit == 610));
    Require(At<bool>(local.get(), 8 + form.hasPort) && At<std::uint16_t>(local.get(), 8 + form.portValue) == 9);
}

void TestOriginObject(const Form& form) {
    const auto https = Create("https://Example.com:8443/a");
    const void* object = https.get();
    Require(At<unsigned>(object, 0) == 1);
    Require(TextAt(object, 8) == "https" && TextAt(object, 16) == "example.com");
    Require(At<bool>(object, 8 + form.hasPort) && At<std::uint16_t>(object, 8 + form.portValue) == 8443);
    if (form.webKit == 616) Require(At<std::uint32_t>(object, 32) == 0);
    Require(TextAt(object, form.domain) == "example.com" && !At<void*>(object, form.filePath));
    const bool knowsTrust = form.webKit == 610;
    for (std::size_t offset = form.filePath + 8; offset < 64; ++offset) Require(At<std::uint8_t>(object, offset) == (knowsTrust && offset == form.isPotentiallyTrustworthy));

    const auto file = Create("file:///tmp/a%20b");
    Require(TextAt(file.get(), form.filePath) == "/tmp/a b");
    for (std::size_t offset = form.filePath + 8; offset < 64; ++offset)
        Require(At<std::uint8_t>(file.get(), offset) == (offset == form.canLoadLocalResources || offset == form.isLocal || (knowsTrust && offset == form.isPotentiallyTrustworthy)));

    const auto unique = _ZN7WebCore14SecurityOrigin12createUniqueEv();
    Require(IsUnique(unique, form) && ToString(unique) == "null" && TextAt(unique.get(), form.domain).empty());
    for (std::size_t offset = form.filePath + 8; offset < 64; ++offset)
        Require(At<std::uint8_t>(unique.get(), offset) == ((form.isUnique && offset == form.isUnique) || (form.hasTrust && offset == form.hasTrust)));
    if (form.webKit == 616) Require(At<std::uint64_t>(unique.get(), 8) && At<std::uint64_t>(unique.get(), 16) == _ZN7WebCore7Process10identifierEv());
    else Require(TextAt(unique.get(), 8).empty() && TextAt(unique.get(), 16).empty() && !At<bool>(unique.get(), 8 + form.hasPort));
    const auto copy = _ZNK7WebCore14SecurityOrigin12isolatedCopyEv(unique.get());
    Require(IsUnique(copy, form) && SameOrigin(unique, copy) == (form.webKit == 616));
    const auto other = _ZN7WebCore14SecurityOrigin12createUniqueEv();
    Require(!SameOrigin(unique, other));
    Require(_ZNK7WebCore14SecurityOrigin5equalEPKS0_(unique.get(), other.get()) != (form.webKit == 616));
    Require(_ZNK7WebCore14SecurityOrigin20isSameSchemeHostPortERKS0_(unique.get(), other.get()) != (form.webKit == 616));
}

void TestOriginFields(const Form& form) {
    const auto file = Create("file:///tmp/a");
    Require(ToString(file) == "file://");
    Put(file.get(), form.enforcesFilePathSeparation, true);
    Require(ToString(file) == "null");

    const auto a = Create("https://a.example");
    const auto b = Create("https://b.example");
    Require(!CanAccess(a, b));
    Put(a.get(), form.universalAccess, true);
    Require(CanAccess(a, b) && !CanAccess(b, a));
    Put(a.get(), form.universalAccess, false);
    const auto same = Create("https://a.example");
    Require(CanAccess(a, same));
    Put(a.get(), form.domainWasSetInDOM, true);
    Require(!CanAccess(a, same));
    Put(b.get(), form.domainWasSetInDOM, true);
    Require(!CanAccess(a, b));
    const String domain = Text("example");
    const String own(At<StringImpl*>(a.get(), form.domain));
    const String other(At<StringImpl*>(b.get(), form.domain));
    Put(a.get(), form.domain, Share(domain));
    Put(b.get(), form.domain, Share(domain));
    Require(CanAccess(a, b));

    const auto source = Create("https://c.example:1");
    for (std::size_t offset = form.filePath + 8; offset <= form.isLocal; ++offset) {
        const bool isUpperPolicyByte = form.webKit == 610 && offset > form.storageBlockingPolicy && offset < form.enforcesFilePathSeparation;
        Put(source.get(), offset, std::uint8_t{!isUpperPolicyByte});
        const auto copy = _ZNK7WebCore14SecurityOrigin12isolatedCopyEv(source.get());
        Require(std::memcmp(reinterpret_cast<std::byte*>(copy.get()) + form.filePath + 8, reinterpret_cast<std::byte*>(source.get()) + form.filePath + 8, 64 - form.filePath - 8) == 0);
    }
}

void TestStorage(const Form& form) {
    const auto origin = Create("https://a.example");
    const auto top = Create("https://top.example");
    if (form.webKit == 616) {
        Require(CachePartition(origin) == "a.example");
        Require(ThrowsNotImplemented([&] { CanAccessStorage(origin, nullptr); }));
        return;
    }
    const auto block = [&](const OriginRef& target, std::uint8_t policy) { Put(target.get(), form.storageBlockingPolicy, policy); };
    Require(CachePartition(origin).empty());
    Require(CanAccessStorage(origin, nullptr) && CanAccessStorage(origin, &top));
    Require(!CanAccessStorage(_ZN7WebCore14SecurityOrigin12createUniqueEv(), nullptr));
    block(origin, 1);
    Require(CachePartition(origin) == "a.example");
    Require(CanAccessStorage(origin, nullptr) && !CanAccessStorage(origin, &top) && CanAccessStorage(origin, &top, 0));
    block(origin, 2);
    Require(CachePartition(origin).empty());
    Require(!CanAccessStorage(origin, nullptr) && !CanAccessStorage(origin, &top, 0));
    block(origin, 0);
    block(top, 2);
    Require(!CanAccessStorage(origin, &top, 0) && CanAccessStorage(origin, nullptr));
    block(top, 1);
    Require(!CanAccessStorage(origin, &top) && CanAccessStorage(origin, &top, 0) && CanAccessStorage(top, &top));
    const auto same = Create("https://top.example/other");
    Require(CanAccessStorage(same, &top));
    Put(origin.get(), form.universalAccess, true);
    Require(CanAccessStorage(origin, &top));

    const auto file = Create("file:///tmp/a");
    Require(!CanAccessStorage(file, nullptr) && CanAccessStorage(file, nullptr, 0));
    Put(file.get(), form.needsStorageAccessFromFileURLsQuirk, true);
    Require(CanAccessStorage(file, nullptr));
    Put(file.get(), form.needsStorageAccessFromFileURLsQuirk, false);
    Put(file.get(), form.universalAccess, true);
    Require(CanAccessStorage(file, nullptr));
}

void TestSchemesAndHosts(const Form& form) {
    const bool is610 = form.webKit == 610;
    const auto custom = Create("custom://host/path");
    Require(IsUnique(custom, form) != is610);
    Require(ToString(custom) == (is610 ? "custom://host" : "null"));
    Require(IsUnique(Create("http://"), form));
    Require(IsUnique(Create("ftp://a.example"), form));

    const auto isLocal = [](std::string_view text) {
        return _ZN7WebCore14SecurityOrigin30isLocalHostOrLoopbackIPAddressEN3WTF10StringViewE({text.data(), static_cast<unsigned>(text.size()), true});
    };
    Require(isLocal("localhost") && isLocal("127.0.0.1") && !isLocal("a.example"));
    Require(isLocal("a.localhost") != is610);

    if (!is610) return;
    const auto isTrusted = [&](std::string_view text) { return At<bool>(Create(text).get(), form.isPotentiallyTrustworthy); };
    Require(isTrusted("https://a.example") && isTrusted("http://localhost") && isTrusted("http://127.0.0.1:80") && isTrusted("file:///a"));
    Require(!isTrusted("http://a.example") && !isTrusted("custom://host"));
}

void TestAllowlist(const Form& form) {
    const auto origin = Create("https://a.example:1");
    const auto unique = _ZN7WebCore14SecurityOrigin12createUniqueEv();
    const ParsedURL target("https://b.example/x");
    const auto canRequest = [&](const OriginRef& source) { return _ZNK7WebCore14SecurityOrigin10canRequestERKN3WTF3URLE(source.get(), &target.url); };
    const String protocol = Text("https");
    const String host = Text("b.example");
    Require(!canRequest(origin));
    for (const auto* source : {&origin, &unique}) _ZN7WebCore14SecurityPolicy29addOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(source->get(), &protocol, &host, false);
    Require(canRequest(origin) && !canRequest(unique) && !canRequest(Create("https://a.example:2")));
    _ZN7WebCore14SecurityPolicy32removeOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(origin.get(), &protocol, &host, false);
    Require(!canRequest(origin));

    const auto file = Create("file:///a");
    const auto separatedFile = Create("file:///a");
    Put(separatedFile.get(), form.enforcesFilePathSeparation, true);
    _ZN7WebCore14SecurityPolicy29addOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(file.get(), &protocol, &host, false);
    Require(canRequest(file) && canRequest(separatedFile) == (form.webKit != 610));
    _ZN7WebCore14SecurityPolicy32removeOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(file.get(), &protocol, &host, false);
    Require(!canRequest(file) && !canRequest(separatedFile));

    const ParsedURL localTarget("x-local://b.example/x");
    const String localProtocol = Text("x-local");
    const auto displaysLocal = [&] { return _ZNK7WebCore14SecurityOrigin10canDisplayERKN3WTF3URLE(unique.get(), &localTarget.url); };
    Require(!displaysLocal());
    _ZN7WebCore14SecurityPolicy29addOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(separatedFile.get(), &localProtocol, &host, false);
    Require(displaysLocal() == (form.webKit == 610));
    _ZN7WebCore14SecurityPolicy32removeOriginAccessAllowlistEntryERKNS_14SecurityOriginERKN3WTF6StringES7_b(separatedFile.get(), &localProtocol, &host, false);
    Require(!displaysLocal());
}

void TestReferrers(const Form& form) {
    const bool is610 = form.webKit == 610;
    ResourceRequestBase request = ResourceRequestBase();
    request.resourceRequestUpdated = true;
    const auto referrer = [&] { return Narrow(_ZNK7WebCore19ResourceRequestBase12httpReferrerEv(&request)); };
    const auto set = [&](const std::string& text) {
        const String value = Text(text);
        _ZN7WebCore19ResourceRequestBase15setHTTPReferrerERKN3WTF6StringE(&request, &value);
        return referrer();
    };
    const auto setToOrigin = [&](const std::string& text) {
        Require(set(text) == text);
        _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(&request);
        return referrer();
    };
    Require(setToOrigin("https://user@a.example:8443/page?q") == "https://a.example:8443/");
    Require(setToOrigin("http://a.example:80/page") == "http://a.example/");
    Require(setToOrigin("file:///tmp/page") == "file:///");
    Require(setToOrigin("custom://host:9/page") == (is610 ? "custom://host:9/" : "<null>"));
    Require(setToOrigin("data:text/plain,x") == "<null>");

    const std::string path(4096, 'a');
    Require(set("custom://host:9/" + path) == (is610 ? "custom://host:9" : "null"));
    Require(set("data:text/plain," + path) == "null");
    if (!is610) Require(set("https://user@a.example:8443/" + path) == "https://a.example:8443/");
    _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(&request);
}

}  // namespace

int main() {
    _ZN7WebCore20LegacySchemeRegistry24registerURLSchemeAsLocalERKN3WTF6StringE(Text("x-local"));
    _ZN7WebCore20LegacySchemeRegistry27registerURLSchemeAsNoAccessERKN3WTF6StringE(Text("ftp"));
    for (const auto& [version, form] : programs) {
        sdkVersion = version;
        ProgramSdkVersion::Set(version);
        TestData(*form);
        if (form->webKit == 616) TestOpaqueData();
        TestLegacyOriginParts(*form);
        TestOriginOfData(*form);
        TestOriginObject(*form);
        TestOriginFields(*form);
        TestStorage(*form);
        TestSchemesAndHosts(*form);
        TestAllowlist(*form);
        TestReferrers(*form);
    }
    return 0;
}

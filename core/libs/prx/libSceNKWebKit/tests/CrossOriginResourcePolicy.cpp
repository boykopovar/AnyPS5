#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramOrigin.hpp"
#include "prx/libSceNKWebKit/tests/ProgramResponse.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::OpaqueOriginIdentifier;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

constexpr std::uint32_t Sdk400 = 0x04000000;
constexpr std::uint32_t Sdk500 = 0x05000000;
constexpr std::byte untouched{0xab};

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "cross origin resource policy: check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

template<typename TOperation>
bool ThrowsInvalidArgument(TOperation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename TOperation>
bool StopsByName(TOperation operation) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        operation();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

String Text(std::string_view value, bool wide = false) {
    if (wide) {
        const std::u16string units(value.begin(), value.end());
        return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
    }
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(value.data()), static_cast<unsigned>(value.size()));
}

struct Address {
    URL url{};

    explicit Address(std::string_view address) {
        const String text = Text(address);
        const URL base{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
    }
    Address(const Address&) = delete;
    Address& operator=(const Address&) = delete;
    ~Address() { NKWebKit::WtfAbi::Release(url.impl); }
};

struct Response : ProgramResponse {
    explicit Response(std::string_view address, std::optional<std::string_view> policy = std::nullopt, bool wide = false) {
        const Address location(address);
        Head().url = location.url;
        if (Head().url.impl) Head().url.impl->refCount += 2;
        if (policy) _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&Head(), HTTPHeaderName::CrossOriginResourcePolicy, Text(*policy, wide));
    }
};

template<typename T>
T At(const void* object, std::size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const std::byte*>(object) + offset, sizeof(value));
    return value;
}

std::string Plain(const StringImpl* impl) {
    std::string text;
    if (!impl) return text;
    const auto view = NKWebKit::WtfAbi::ViewOf(impl);
    for (unsigned index = 0; index < view.length; ++index) text += static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    return text;
}

struct Result {
    static constexpr std::size_t domain = 8;
    static constexpr std::size_t failingURL = 16;
    static constexpr std::size_t description = 56;
    static constexpr std::size_t errorCode = 64;
    static constexpr std::size_t type = 68;
    static constexpr std::size_t verificationError = 72;
    static constexpr std::size_t verificationDescription = 80;
    static constexpr std::size_t sslErrors = 88;
    static constexpr std::size_t isClientCertificateRequired = 92;
    static constexpr std::size_t isLegacyTLSError = 93;

    alignas(8) std::array<std::byte, 104> bytes;

    Result(const ProgramOrigin& origin, const URL& requestURL, const Response& response) {
        bytes.fill(untouched);
        Require(_ZN7WebCore33validateCrossOriginResourcePolicyERKNS_14SecurityOriginERKN3WTF3URLERKNS_16ResourceResponseE(bytes.data(), origin.Get(), &requestURL, &response.Head()) == bytes.data());
    }
    Result(const Result&) = delete;
    Result& operator=(const Result&) = delete;
    ~Result() {
        if (!Cancelled()) return;
        for (const auto offset : {domain, failingURL, description}) NKWebKit::WtfAbi::Release(At<StringImpl*>(bytes.data(), offset));
    }

    bool Cancelled() const { return At<std::uint8_t>(bytes.data(), 0) == 1; }
};

bool Cancels(const ProgramOrigin& origin, std::string_view address, std::optional<std::string_view> policy, bool wide = false) {
    const Address request("https://request.example/");
    return Result(origin, request.url, Response(address, policy, wide)).Cancelled();
}

void TestPolicies() {
    const ProgramOrigin origin(Text("https"), Text("a.example.com"));
    constexpr std::string_view other = "https://other.org/x";
    constexpr std::string_view sibling = "https://b.example.com/x";
    for (const std::string_view policy : {"same-origin", " same-origin", "same-origin\t", "\r\n same-origin \n"}) {
        for (const bool wide : {false, true}) {
            Require(Cancels(origin, other, policy, wide));
            Require(Cancels(origin, sibling, policy, wide));
            Require(!Cancels(origin, "https://a.example.com/x", policy, wide));
        }
    }
    for (const std::string_view policy : {"same-site", "\t same-site "}) {
        Require(Cancels(origin, other, policy));
        Require(!Cancels(origin, sibling, policy));
        Require(Cancels(origin, sibling, "same-origin"));
    }
    for (const std::string_view policy : {"", " ", "\t\r\n", "Same-Origin", "SAME-SITE", "cross-origin", "same-origi", "same-origin2", "same-origin, same-site", "same-origin;", "same origin", "\vsame-origin", "\fsame-site"})
        Require(!Cancels(origin, other, policy));
    Require(!Cancels(origin, other, std::nullopt));
}

void TestSites() {
    constexpr std::string_view site = "same-site";
    const ProgramOrigin origin(Text("https"), Text("a.b.example.co.uk"));
    Require(!Cancels(origin, "https://example.co.uk/", site));
    Require(!Cancels(origin, "http://c.example.co.uk/", site));
    Require(!Cancels(origin, "https://c.d.example.co.uk:8443/", site));
    Require(Cancels(origin, "https://notexample.co.uk/", site));
    Require(Cancels(origin, "https://co.uk/", site));
    Require(Cancels(origin, "https://example.co.uk.org/", site));
    Require(Cancels(origin, "https://xample.co.uk/", site));

    const ProgramOrigin plain(Text("http"), Text("a.example.com"));
    Require(Cancels(plain, "https://b.example.com/", site));
    Require(!Cancels(plain, "http://b.example.com/", site));
    Require(!Cancels(plain, "http://a.example.com:81/", site));
    const ProgramOrigin upper(Text("HTTP"), Text("a.example.com"));
    Require(!Cancels(upper, "https://b.example.com/", site));

    const ProgramOrigin suffix(Text("https"), Text("com"));
    Require(!Cancels(suffix, "https://a.com/", site));
    Require(Cancels(suffix, "https://a.org/", site));
    const ProgramOrigin local(Text("https"), Text("localhost"));
    Require(!Cancels(local, "https://localhost:81/", site));
    Require(Cancels(local, "https://otherhost/", site));

    ProgramOrigin relaxed(Text("https"), Text("a.example.com"));
    relaxed.Edit([](auto& value) {
        value.domain = Text("other.org");
        value.domainWasSetInDOM = true;
    });
    Require(!Cancels(relaxed, "https://b.example.com/", site));
    Require(Cancels(relaxed, "https://b.other.org/", site));

    const ProgramOrigin noHost(Text("https"), Text(""));
    Require(!Cancels(noHost, "data:text/plain,x", site));
    Require(Cancels(noHost, "https://nullorigin/", site));
    Require(Cancels(noHost, "https://a.example.com/", site));
    Require(Cancels(origin, "data:text/plain,x", site));

    const ProgramOrigin opaque(OpaqueOriginIdentifier{1, 1});
    Require(Cancels(opaque, "https://a.example.com/", site));
    Require(Cancels(opaque, "data:text/plain,x", site));
    Require(Cancels(opaque, "https://a.example.com/", "same-origin"));
    Require(!Cancels(opaque, "https://a.example.com/", "cross-origin"));
}

void TestError(bool hasLaterFlags) {
    const ProgramOrigin origin(Text("https"), Text("a.example.com"));
    const Address request("https://request.example/start");
    const Response response("https://other.org/x?y#z", "same-origin");
    {
        const Result result(origin, request.url, response);
        const auto* bytes = result.bytes.data();
        Require(result.Cancelled());
        Require(Plain(At<StringImpl*>(bytes, Result::domain)) == "WebKitInternal");
        Require(At<StringImpl*>(bytes, Result::failingURL) == request.url.impl && request.url.impl->refCount == 4);
        Require(std::memcmp(bytes + Result::failingURL, &request.url, sizeof(URL)) == 0);
        const auto* description = At<StringImpl*>(bytes, Result::description);
        Require(Plain(description) == "Cancelled load to https://other.org/x?y#z because it violates the resource's Cross-Origin-Resource-Policy response header.");
        Require((description->hashAndFlags & 4) && description->refCount == 2);
        Require(At<int>(bytes, Result::errorCode) == 0 && At<std::uint8_t>(bytes, Result::type) == 2);
        Require(At<int>(bytes, Result::verificationError) == 0 && !At<StringImpl*>(bytes, Result::verificationDescription) && At<unsigned>(bytes, Result::sslErrors) == 0);
        Require(!hasLaterFlags || (bytes[Result::isClientCertificateRequired] == std::byte{0} && bytes[Result::isLegacyTLSError] == std::byte{0}));
        for (std::size_t index = 96; index < result.bytes.size(); ++index) Require(bytes[index] == untouched);
    }
    Require(request.url.impl->refCount == 2 && response.Head().url.impl->refCount == 2);

    constexpr std::string_view reason = " because it violates the resource's Cross-Origin-Resource-Policy response header.";
    const std::string site = "https://other.org/";
    for (const std::size_t length : {1023, 1024, 1025, 3000}) {
        const std::string address = site + std::string(500, 'a') + std::string(length - 500 - site.size(), 'b');
        const std::string shown = length > 1024 ? address.substr(0, 511) + "..." + address.substr(length - 510) : address;
        const Result cancelled(origin, request.url, Response(address, "same-origin"));
        Require(Plain(At<StringImpl*>(cancelled.bytes.data(), Result::description)) == "Cancelled load to " + shown + std::string(reason));
    }

    const Result allowed(origin, request.url, Response("https://a.example.com/", "same-origin"));
    Require(allowed.bytes[0] == std::byte{0});
    for (std::size_t index = 1; index < allowed.bytes.size(); ++index) Require(allowed.bytes[index] == untouched);
}

void TestInvalidArguments() {
    const ProgramOrigin origin(Text("https"), Text("a.example.com"));
    const Address request("https://request.example/");
    const Response response("https://other.org/", "same-origin");
    alignas(8) std::array<std::byte, 104> result;
    const auto validate = [&](void* storage, const auto* securityOrigin, const URL* url, const auto* head) {
        _ZN7WebCore33validateCrossOriginResourcePolicyERKNS_14SecurityOriginERKN3WTF3URLERKNS_16ResourceResponseE(storage, securityOrigin, url, head);
    };
    const NKWebKit::WebCoreAbi::SecurityOrigin* noOrigin = nullptr;
    const NKWebKit::WebCoreAbi::ResourceResponseBase* noResponse = nullptr;
    Require(ThrowsInvalidArgument([&] { validate(nullptr, origin.Get(), &request.url, &response.Head()); }));
    Require(ThrowsInvalidArgument([&] { validate(result.data(), noOrigin, &request.url, &response.Head()); }));
    Require(ThrowsInvalidArgument([&] { validate(result.data(), origin.Get(), nullptr, &response.Head()); }));
    Require(ThrowsInvalidArgument([&] { validate(result.data(), origin.Get(), &request.url, noResponse); }));
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto sdk : {ProgramSdk::Sdk300, Sdk400, Sdk500}) {
        ProgramSdk::Use(sdk);
        TestPolicies();
        TestSites();
        TestError(sdk != ProgramSdk::Sdk300);
        TestInvalidArguments();
    }
    for (const auto sdk : {ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(sdk);
        const ProgramOrigin origin(Text("https"), Text("a.example.com"));
        Require(StopsByName([&] { Cancels(origin, "https://other.org/", "same-origin"); }));
    }
    ProgramSdk::Use(ProgramSdk::Sdk300);
    std::puts("cross origin resource policy: ok");
    return 0;
}

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramResponse.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using NKWebKit::ContentPolicy::HeaderType;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyClient;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders;
using NKWebKit::WebCoreAbi::ResourceRequestBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;
using Messages = std::vector<std::string>;
using ProgramURL = NKWebKit::NetworkAbi::URL;

void Check(bool value, int line, std::string_view input = {}) {
    if (value) return;
    std::fprintf(stderr, "content security policy: check failed at line %d %.*s\n", line, static_cast<int>(input.size()), input.data());
    std::abort();
}

#define Require(...) Check((__VA_ARGS__), __LINE__)

constexpr std::uint32_t Sdk300 = 0x03000000;
constexpr std::uint32_t Sdk400 = 0x04000000;
constexpr std::uint32_t Sdk500 = 0x05000000;
constexpr std::uint32_t Sdk600 = 0x06000000;
constexpr std::uint32_t Sdk800 = 0x08000000;
constexpr std::uint32_t Sdk900 = 0x09000000;
constexpr std::uint32_t Sdk1100 = 0x11000000;
constexpr std::array ServedSdks{Sdk300, Sdk400, Sdk500, Sdk600, Sdk800};

std::uint32_t programSdk{};

void UseSdk(std::uint32_t version) {
    programSdk = version;
    ProgramSdkVersion::Set(version);
}

template<typename TOperation>
bool Stops(TOperation operation) {
    try {
        operation();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template<typename TOperation>
bool StopsWithName(TOperation operation, std::string_view name) {
    try {
        operation();
    } catch (const std::exception& error) {
        return std::string_view(error.what()).find(name) != std::string_view::npos;
    }
    return false;
}

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

String WideText(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

std::string Read(const StringImpl* string) {
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index)));
    return text;
}

ProgramURL ParseURL(std::string_view text) {
    ProgramURL url;
    const ProgramURL base;
    const String string = Text(text);
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url.value, &base.value, &string, nullptr);
    return url;
}

struct Client {
    const void* const* table = Table().data();
    Messages messages;
    std::function<void()> onMessage;

    ContentSecurityPolicyClient* Get() { return reinterpret_cast<ContentSecurityPolicyClient*>(this); }

private:
    static void APS5_VABI AddConsoleMessage(Client* self, std::uint8_t source, std::uint8_t level, const String* message, unsigned long long requestIdentifier) {
        Require(source == 8 && level == 2 && !requestIdentifier);
        self->messages.push_back(Read(message->impl));
        if (self->onMessage) self->onMessage();
    }
    static const std::array<const void*, 6>& Table() {
        static const std::array<const void*, 6> table{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&AddConsoleMessage), nullptr, nullptr};
        return table;
    }
};

ContentSecurityPolicyResponseHeaders MakeHeaders(String enforced, String reported = {}, int status = 200) {
    ContentSecurityPolicyResponseHeaders headers;
    if (enforced.impl) headers.headers.Append({std::move(enforced), HeaderType::Enforce});
    if (reported.impl) headers.headers.Append({std::move(reported), HeaderType::Report});
    headers.httpStatusCode = status;
    return headers;
}

class Policy {
public:
    static constexpr unsigned char Untouched = 0xa5;

    explicit Policy(ContentSecurityPolicyClient* client, std::string_view address = "https://own.example/a") {
        m_bytes.fill(Untouched);
        ProgramURL url = ParseURL(address);
        _ZN7WebCore21ContentSecurityPolicyC1EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(Get(), &url.value, client);
        Require(!url.value.impl);
    }
    Policy(const Policy&) = delete;
    Policy& operator=(const Policy&) = delete;
    ~Policy() { _ZN7WebCore21ContentSecurityPolicyD1Ev(Get()); }

    void* Get() { return m_bytes.data(); }

    template<typename T>
    T& At(std::size_t offset) { return *reinterpret_cast<T*>(m_bytes.data() + offset); }
    template<typename T>
    T& StateAt(std::size_t offset) { return At<T>(stateOffset() + offset); }

    void Receive(const ContentSecurityPolicyResponseHeaders& headers, int reportParsingErrors = 1) {
        String referrer = Text("http://referrer/");
        _ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE(Get(), &headers, &referrer, reportParsingErrors);
        Require(!referrer.impl);
    }
    ContentSecurityPolicyResponseHeaders ResponseHeaders() { return _ZNK7WebCore21ContentSecurityPolicy15responseHeadersEv(Get()); }
    bool OverridesXFrameOptions() { return _ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv(Get()); }
    std::uint32_t SandboxFlags() { return StateAt<std::uint32_t>(56); }
    std::string Upgrade(std::string_view address, int requestType) {
        ProgramURL url = ParseURL(address);
        _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERN3WTF3URLENS0_19InsecureRequestTypeE(Get(), &url.value, requestType);
        return Read(url.value.impl);
    }
    bool IsUntouchedFrom(std::size_t offset) const {
        for (; offset < m_bytes.size(); ++offset)
            if (m_bytes[offset] != Untouched) return false;
        return true;
    }

private:
    static std::size_t stateOffset() { return programSdk < Sdk500 ? 56 : 104; }

    alignas(16) std::array<unsigned char, 256> m_bytes;
};

Messages MessagesOf(const ContentSecurityPolicyResponseHeaders& headers) {
    Client client;
    Policy policy(client.Get());
    policy.Receive(headers);
    return client.messages;
}

Messages MessagesOf(std::string_view header) {
    return MessagesOf(MakeHeaders(Text(header)));
}

Messages ReportOnlyMessagesOf(std::string_view header) {
    return MessagesOf(MakeHeaders({}, Text(header)));
}

std::string InvalidSource(std::string_view name, std::string_view source) {
    return "The source list for Content Security Policy directive '" + std::string(name) + "' contains an invalid source: '" + std::string(source) + "'. It will be ignored.";
}

void RequireSources(std::string_view name, std::initializer_list<std::string_view> sources, bool isValid) {
    for (const std::string_view source : sources) {
        const Messages expected = isValid ? Messages{} : Messages{InvalidSource(name, source)};
        Check(MessagesOf(std::string(name) + " " + std::string(source)) == expected, __LINE__, source);
    }
}

void TestLayout() {
    struct Form {
        std::uint32_t sdk;
        std::size_t state;
        std::size_t size;
    };
    for (const Form form : {Form{Sdk300, 56, 176}, Form{Sdk400, 56, 176}, Form{Sdk500, 104, 224}, Form{Sdk600, 104, 232}, Form{Sdk800, 104, 232}}) {
        UseSdk(form.sdk);
        Client client;
        Policy policy(client.Get());
        const bool isForm610 = form.sdk < Sdk600;
        Require(policy.IsUntouchedFrom(form.size));
        Require(!policy.At<void*>(0) && policy.At<Client*>(8) == &client);
        Require(Read(policy.At<StringImpl*>(16)) == "https://own.example/a");
        Require(policy.At<std::uint8_t>(form.state + 61) == 1);
        Require(!policy.At<std::uint32_t>(form.state + 56) && !policy.At<int>(form.state + 64));

        policy.Receive(MakeHeaders(Text("sandbox; upgrade-insecure-requests; frame-ancestors a"), {}, 418));
        Require(policy.At<std::uint32_t>(form.state + 16 + 12) == 1);
        Require(Read(policy.At<StringImpl*>(form.state + 48)) == "http://referrer/");
        Require(policy.At<std::uint32_t>(form.state + 56) == 0xffffffff);
        Require(policy.At<std::uint8_t>(form.state + 61) == 1 && policy.At<std::uint8_t>(form.state + 62) == 1);
        Require(policy.At<int>(form.state + 64) == 418);
        if (!isForm610) Require(policy.At<std::uint8_t>(224) == 1);

        const std::size_t cachedValue = form.state + 88 + (isForm610 ? 8 : 0);
        const std::size_t cachedFlag = form.state + 88 + (isForm610 ? 0 : 24);
        Require(!policy.At<std::uint8_t>(cachedFlag));
        policy.ResponseHeaders();
        Require(policy.At<std::uint8_t>(cachedFlag) == 1);
        Require(policy.At<std::uint32_t>(cachedValue + 12) == 1 && policy.At<int>(cachedValue + 16) == 418);
        Require(policy.IsUntouchedFrom(form.size));
    }
}

void TestDocumentAddress() {
    for (const std::uint32_t sdk : {Sdk500, Sdk600, Sdk800}) {
        UseSdk(sdk);
        const bool isForm610 = sdk < Sdk600;
        const std::size_t valueOffset = isForm610 ? 64 : 56;
        const std::size_t flagOffset = isForm610 ? 56 : 96;
        const ProgramURL address = ParseURL("https://own.example/page");
        {
            Policy policy(nullptr);
            Require(!policy.At<std::uint8_t>(flagOffset));
            std::construct_at(&policy.At<URL>(valueOffset), address.value)->impl->refCount += 2;
            policy.At<std::uint8_t>(flagOffset) = 1;
            policy.Receive(MakeHeaders(Text("sandbox")));
            Require(address.value.impl->refCount == 4);
        }
        Require(address.value.impl->refCount == 2);
    }
}

void TestLaterForm() {
    for (const std::uint32_t sdk : {Sdk900, Sdk1100}) {
        UseSdk(sdk);
        alignas(16) std::array<std::byte, 256> bytes{};
        ProgramURL url = ParseURL("https://own.example/");
        const auto headers = MakeHeaders(Text("sandbox"));
        String referrer;
        Require(StopsWithName([&] { _ZN7WebCore21ContentSecurityPolicyC1EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(bytes.data(), &url.value, nullptr); }, "_ZN7WebCore21ContentSecurityPolicyC1EON3WTF3URLEPNS_27ContentSecurityPolicyClientE"));
        Require(url.value.impl);
        Require(StopsWithName([&] { _ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE(bytes.data(), &headers, &referrer, 1); }, "didReceiveHeaders"));
        Require(StopsWithName([&] { _ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv(bytes.data()); }, "overridesXFrameOptions"));
        alignas(URL) std::array<std::byte, 192> request{};
        Require(StopsWithName([&] { _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERNS_15ResourceRequestENS0_19InsecureRequestTypeE(bytes.data(), reinterpret_cast<ResourceRequestBase*>(request.data()), 0); }, "upgradeInsecureRequestIfNeeded"));
        Require(request == std::array<std::byte, 192>{});
        Require(StopsWithName([&] { _ZN7WebCore21ContentSecurityPolicyD2Ev(bytes.data()); }, "ContentSecurityPolicyD2Ev"));
    }
}

void TestClient() {
    for (const std::uint32_t sdk : {Sdk300, Sdk800, Sdk900}) {
        UseSdk(sdk);
        ContentSecurityPolicyClient client{};
        _ZN7WebCore27ContentSecurityPolicyClientC2Ev(&client);
        Require(!client.table[-1] && !client.table[-2]);
        const void* const pureVirtual = client.table[3];
        if (sdk == Sdk900) {
            Require(client.table[0] == pureVirtual);
        } else {
            Require(client.table[0] != pureVirtual && client.table[4] == pureVirtual && client.table[5] == pureVirtual);
            reinterpret_cast<void APS5_VABI (*)(ContentSecurityPolicyClient*, void*)>(const_cast<void*>(client.table[0]))(&client, nullptr);
        }
        const auto callDestructor = [&](std::size_t slot) { reinterpret_cast<void APS5_VABI (*)(ContentSecurityPolicyClient*)>(const_cast<void*>(client.table[slot]))(&client); };
        callDestructor(1);
        Require(StopsWithName([&] { callDestructor(2); }, "ContentSecurityPolicyClientD0Ev"));

        ContentSecurityPolicyClient copy{};
        const ContentSecurityPolicyClient derived{nullptr};
        _ZN7WebCore27ContentSecurityPolicyClientC2ERKS0_(&copy, &derived);
        Require(copy.table == client.table);
        _ZN7WebCore27ContentSecurityPolicyClientD1Ev(&copy);
        Require(copy.table == client.table);
        Require(StopsWithName([&] { _ZN7WebCore27ContentSecurityPolicyClientD0Ev(&copy); }, "ContentSecurityPolicyClientD0Ev"));
        Require(Stops([] { _ZN7WebCore27ContentSecurityPolicyClientC2Ev(nullptr); }));
        Require(Stops([&] { _ZN7WebCore27ContentSecurityPolicyClientC2ERKS0_(nullptr, &derived); }));
    }
}

void TestResponseHeaders() {
    using Constructor = decltype(_ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE);
    const auto set = [](ProgramResponse& response, std::string_view name, std::string_view value) {
        const String nameString = Text(name);
        const String valueString = Text(value);
        _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&response.Head(), nameString, valueString);
    };
    for (const std::uint32_t sdk : {Sdk300, Sdk500, Sdk800, Sdk900}) {
        UseSdk(sdk);
        for (Constructor* const constructor : {&_ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE, &_ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE}) {
            ProgramResponse response;
            response.SetStatus(404);
            ContentSecurityPolicyResponseHeaders headers;
            const auto rebuild = [&] {
                std::destroy_at(&headers);
                std::memset(static_cast<void*>(&headers), 0xa5, sizeof(headers));
                constructor(&headers, &response.Head());
            };
            rebuild();
            Require(!headers.headers.Size() && headers.httpStatusCode == 404 && !headers.isEmptyForMarkable);

            set(response, "content-security-policy-report-only", "img-src a");
            rebuild();
            Require(headers.headers.Size() == 1 && headers.headers[0].type == HeaderType::Report && Read(headers.headers[0].text.impl) == "img-src a");

            set(response, "Content-Security-Policy", "sandbox");
            rebuild();
            Require(headers.headers.Size() == 2);
            Require(headers.headers[0].type == HeaderType::Enforce && Read(headers.headers[0].text.impl) == "sandbox");
            Require(headers.headers[1].type == HeaderType::Report && Read(headers.headers[1].text.impl) == "img-src a");
            Require(Stops([&] { constructor(nullptr, &response.Head()); }));
            Require(Stops([&] { constructor(&headers, nullptr); }));
        }
    }
}

void TestPolicies() {
    for (const std::uint32_t sdk : ServedSdks) {
        UseSdk(sdk);
        const bool isForm610 = sdk < Sdk600;
        Client client;
        Policy policy(client.Get());
        Require(!policy.ResponseHeaders().headers.Size() && !policy.ResponseHeaders().httpStatusCode);

        policy.Receive(MakeHeaders(Text(" img-src a, ,sandbox;,"), WideText(u"img-src b; report-uri /r"), 201));
        const auto headers = policy.ResponseHeaders();
        Require(headers.httpStatusCode == 201 && headers.headers.Size() == 4 && headers.headers.Capacity() == 4);
        Require(Read(headers.headers[0].text.impl) == (isForm610 ? " img-src a" : "img-src a") && headers.headers[0].type == HeaderType::Enforce);
        Require(Read(headers.headers[1].text.impl) == " " && Read(headers.headers[2].text.impl) == "sandbox;");
        Require(Read(headers.headers[3].text.impl) == "img-src b; report-uri /r" && headers.headers[3].type == HeaderType::Report);
        Require(headers.headers[0].text.impl->hashAndFlags & 4);
        Require(!(headers.headers[3].text.impl->hashAndFlags & 4));

        policy.Receive(MakeHeaders({}, {}, 500));
        Require(policy.ResponseHeaders().httpStatusCode == 201);
        policy.Receive(MakeHeaders(Text(""), {}, 500));
        Require(policy.ResponseHeaders().httpStatusCode == 500 && policy.ResponseHeaders().headers.Size() == 4);
        policy.Receive(MakeHeaders(Text(",a"), {}, 500));
        Require(policy.ResponseHeaders().headers.Size() == 6 && !policy.ResponseHeaders().headers[4].text.impl->length);
        Require(client.messages == Messages{"Unrecognized Content-Security-Policy directive 'a'.\n"});
    }
}

void TestFrameOptions() {
    UseSdk(Sdk800);
    Client client;
    Policy policy(client.Get());
    Require(!policy.OverridesXFrameOptions());
    policy.Receive(MakeHeaders(Text("img-src a"), Text("frame-ancestors a; report-uri /r")));
    Require(!policy.OverridesXFrameOptions());
    Require(client.messages == Messages{"The Content Security Policy directive 'frame-ancestors' is ignored when delivered in a report-only policy."});
    policy.Receive(MakeHeaders(Text("img-src b, FRAME-Ancestors 'none'")));
    Require(policy.OverridesXFrameOptions());
}

void CheckRequestUpgrades(Policy& policy) {
    constexpr std::size_t requestSize = 184;
    constexpr std::size_t flagsOffset = 180;
    constexpr unsigned char resourceRequestUpdated = 1 << 1;
    constexpr unsigned char platformRequestUpdated = 1 << 2;
    constexpr unsigned char otherFlags = 0xff & ~(resourceRequestUpdated | platformRequestUpdated);
    alignas(URL) std::array<unsigned char, requestSize + 16> request;
    request.fill(Policy::Untouched);
    const ProgramURL insecure = ParseURL("http://a.b/c");
    URL& url = *std::construct_at(reinterpret_cast<URL*>(request.data()), insecure.value);
    url.impl->refCount += 2;
    const auto upgrade = [&](int requestType) {
        request[flagsOffset] = otherFlags | platformRequestUpdated;
        _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERNS_15ResourceRequestENS0_19InsecureRequestTypeE(policy.Get(), reinterpret_cast<ResourceRequestBase*>(request.data()), requestType);
        Require(request[flagsOffset] == (otherFlags | resourceRequestUpdated));
        for (std::size_t index = sizeof(URL); index < request.size(); ++index) Require(index == flagsOffset || request[index] == Policy::Untouched);
        return Read(url.impl);
    };
    constexpr int load = 0;
    constexpr int navigation = 2;
    Require(upgrade(navigation) == "http://a.b/c" && insecure.value.impl->refCount == 4);
    Require(upgrade(load) == "https://a.b/c" && insecure.value.impl->refCount == 2);
    Require(Read(insecure.value.impl) == "http://a.b/c");
    NKWebKit::WtfAbi::Release(url.impl);
}

void TestUpgrades() {
    constexpr int load = 0;
    constexpr int formSubmission = 1;
    constexpr int navigation = 2;
    for (const std::uint32_t sdk : ServedSdks) {
        UseSdk(sdk);
        Policy policy(nullptr);
        Require(policy.Upgrade("http://a.b/c", load) == "http://a.b/c");
        policy.Receive(MakeHeaders({}, Text("upgrade-insecure-requests; report-uri /r")));
        Require(policy.Upgrade("http://a.b/c", load) == "http://a.b/c");
        policy.Receive(MakeHeaders(Text("upgrade-insecure-requests")));
        Require(policy.Upgrade("http://a.b/c?d#e", load) == "https://a.b/c?d#e");
        Require(policy.Upgrade("http://a.b:8080/", formSubmission) == "https://a.b:8080/");
        Require(policy.Upgrade("ws://a.b/", load) == "wss://a.b/");
        Require(policy.Upgrade("http://a.b/c", navigation) == "http://a.b/c");
        for (const std::string_view other : {"https://a.b/", "wss://a.b/", "ftp://a.b/", "about:blank"}) Check(policy.Upgrade(other, load) == other, __LINE__, other);

        CheckRequestUpgrades(policy);
        Require(Stops([&] { _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERN3WTF3URLENS0_19InsecureRequestTypeE(policy.Get(), nullptr, load); }));
    }
}

void TestDirectives() {
    const auto unrecognized = [](std::string_view name) { return "Unrecognized Content-Security-Policy directive '" + std::string(name) + "'.\n"; };
    for (const std::uint32_t sdk : ServedSdks) {
        UseSdk(sdk);
        for (const std::string_view name : {"base-uri", "child-src", "connect-src", "default-src", "font-src", "form-action", "frame-ancestors", "frame-src", "img-src", "media-src", "object-src", "script-src", "style-src", "report-uri", "sandbox", "upgrade-insecure-requests", "block-all-mixed-content", "Script-SRC"}) {
            Check(MessagesOf(name).empty(), __LINE__, name);
            const std::string twice = std::string(name) + " /r;" + std::string(name) + " /r";
            const Messages messages = MessagesOf(twice);
            Check(!messages.empty() && messages.back() == "Ignoring duplicate Content-Security-Policy directive '" + std::string(name) + "'.\n", __LINE__, name);
        }
        for (const std::string_view name : {"script-src-elem", "script-src-attr", "style-src-elem", "style-src-attr"}) Check(MessagesOf(name) == (sdk < Sdk600 ? Messages{unrecognized(name)} : Messages{}), __LINE__, name);
        for (const std::string_view name : {"manifest-src", "worker-src", "report-to", "x", "1-2"}) Check(MessagesOf(name) == Messages{unrecognized(name)}, __LINE__, name);
    }
    Require(MessagesOf("; \t;\v;").empty());
    Require(MessagesOf("a_b c; 'self' d") == Messages{unrecognized("a_b"), unrecognized("'self'")});
    Require(MessagesOf("img-src/ a") == Messages{unrecognized("img-src/")});
    Require(MessagesOf("report-uri; report-uri").empty());
    Require(MessagesOf("Allow") == Messages{"The 'allow' directive has been replaced with 'default-src'. Please use that directive instead, as 'allow' has no effect."});
    Require(MessagesOf("options a") == Messages{"The 'options' directive has been replaced with 'unsafe-inline' and 'unsafe-eval' source expressions for the 'script-src' and 'style-src' directives. Please use those directives instead, as 'options' has no effect."});
    Require(MessagesOf("policy-uri a") == Messages{"The 'policy-uri' directive has been removed from the specification. Please specify a complete policy via the Content-Security-Policy header."});
    Require(MessagesOf("Img-Src a \x7f b; sandbox") == Messages{"The value for Content Security Policy directive 'Img-Src' contains an invalid character: 'a \x7f b'. Non-whitespace characters outside ASCII 0x21-0x7E must be percent-encoded, as described in RFC 3986, section 2.1: http://tools.ietf.org/html/rfc3986#section-2.1."});
    Require(MessagesOf(MakeHeaders(WideText(u"img-src a\u0121"))).size() == 1);
}

void TestReportOnly() {
    UseSdk(Sdk800);
    const auto ignored = [](std::string_view name) { return "The Content Security Policy directive '" + std::string(name) + "' is ignored when delivered in a report-only policy."; };
    const auto undelivered = [](std::string_view header) { return "The Content Security Policy '" + std::string(header) + "' was delivered in report-only mode, but does not specify a 'report-uri'; the policy will have no effect. Please either add a 'report-uri' directive, or deliver the policy via the 'Content-Security-Policy' header."; };
    Require(ReportOnlyMessagesOf("img-src a; report-uri /r").empty());
    Require(ReportOnlyMessagesOf("img-src a; report-uri ") == Messages{undelivered("img-src a; report-uri ")});
    Require(ReportOnlyMessagesOf("sandbox x; sandbox; upgrade-insecure-requests; report-uri /r") == Messages{ignored("sandbox"), ignored("sandbox"), ignored("upgrade-insecure-requests")});

    Client client;
    Policy policy(client.Get());
    policy.Receive(MakeHeaders({}, Text("sandbox; report-uri /r")));
    Require(!policy.SandboxFlags());
}

void TestPluginTypes() {
    UseSdk(Sdk800);
    const auto invalid = [](std::string_view type) { return "Invalid plugin type in 'plugin-types' Content Security Policy directive: '" + std::string(type) + "'.\n"; };
    Require(MessagesOf("plugin-types") == Messages{"'plugin-types' Content Security Policy directive is empty; all plugins will be blocked.\n"});
    Require(MessagesOf("plugin-types a/b application/x-java").empty());
    Require(MessagesOf("plugin-types a a/ /b a/b/c a/b/ a/b") == Messages{invalid("a"), invalid("a/"), invalid("/b"), invalid("a/b/c"), invalid("a/b/")});
}

void TestSandbox() {
    for (const std::uint32_t sdk : ServedSdks) {
        UseSdk(sdk);
        const auto flags = [](std::string_view tokens) {
            Policy policy(nullptr);
            policy.Receive(MakeHeaders(Text("sandbox " + std::string(tokens))));
            return ~policy.SandboxFlags();
        };
        Require(!flags(""));
        Require(flags("allow-same-origin") == 1 << 2);
        Require(flags("allow-forms") == 1 << 3);
        Require(flags("ALLOW-scripts") == (1 << 4 | 1 << 7));
        Require(flags("allow-top-navigation") == (1 << 5 | 1 << 10));
        Require(flags("allow-popups") == 1 << 6);
        Require(flags("allow-pointer-lock") == 1 << 8);
        Require(flags("allow-popups-to-escape-sandbox") == 1 << 9);
        Require(flags("allow-top-navigation-by-user-activation") == 1 << 10);
        Require(flags("allow-modals") == 1 << 12);
        Require(flags("allow-storage-access-by-user-activation") == 1 << 13);
        Require(flags("allow-forms\tallow-popups x allow-forms") == (1 << 3 | 1 << 6));
        Require(MessagesOf("sandbox x allow-forms") == Messages{"Error while parsing the 'sandbox' Content Security Policy directive: 'x' is an invalid sandbox flag."});
        Require(MessagesOf("sandbox x\fy allow-downloads") == Messages{"Error while parsing the 'sandbox' Content Security Policy directive: 'x', 'y', 'allow-downloads' are invalid sandbox flags."});
        Require(MessagesOf("sandbox allow-forms\vallow-popups").size() == 1);

        std::string longValue = "sandbox";
        std::string longList;
        for (int number = 0; number < 5000; ++number) {
            const std::string token = "x" + std::to_string(number);
            longValue += " " + token;
            longList += (number ? ", '" : "'") + token + "'";
        }
        Require(MessagesOf(longValue) == Messages{"Error while parsing the 'sandbox' Content Security Policy directive: " + longList + " are invalid sandbox flags."});

        Policy policy(nullptr);
        policy.Receive(MakeHeaders(Text("sandbox allow-forms allow-popups, sandbox allow-popups allow-scripts")));
        Require(~policy.SandboxFlags() == 1 << 6);
    }
}

void TestSources() {
    const std::string longDigest(86, 'A');
    const std::string tooLongDigest(88, 'A');
    for (const std::uint32_t sdk : ServedSdks) {
        UseSdk(sdk);
        const bool isForm610 = sdk < Sdk600;
        RequireSources("img-src", {"'self'", "'SELF'x", "'none'", "*", "*.a.b", "a.b:", "*.", "*:80", "a.b", "a.b:80", "a.b:*", "a.b:65535", "a.b/", "a.b/c%20", "http:", "h+t.p-1:", "http://a", "http://*:*/x", "'unsafe-inline'", "'unsafe-eval'"}, true);
        RequireSources("img-src", {"'none'x", "*a", "a..b", ".a", "a_b", "http://a.b:", "a.b:8x", "a.b:65536", "a.b:99999999999999999999", "/", ":", ":80", "1h:", "h_t:", "http:/x", "http://", "http:///x", "http://:80/"}, false);
        RequireSources("img-src", {"a.b:0"}, isForm610);
        RequireSources("img-src", {"'nonce-abc'", "'NONCE-a+/-_='x"}, true);
        RequireSources("img-src", {"'nonce-'", "'nonce-abc", "'nonce-a.b'"}, false);
        RequireSources("img-src", {"'sha256-YWJj'", "'SHA384-YWJjZA=='x", "'sha512-a-_b='", "'sha256-a+/bcd=='"}, true);
        RequireSources("img-src", {"'sha1-YWJj'", "'sha256-'", "'sha256-YWJjZ'", "'sha256-a+_b'", "'sha256-YWJj==='", "'sha256-YWJj"}, false);
        RequireSources("img-src", {"'sha256-a+/bcd='"}, !isForm610);
        RequireSources("img-src", {"'sha512-" + longDigest + "=='"}, true);
        RequireSources("img-src", {"'sha512-" + tooLongDigest + "'"}, false);
        RequireSources("img-src", {"'unsafe-hashes'", "'report-sample'"}, !isForm610);
        RequireSources("script-src", {"'strict-dynamic'"}, !isForm610);
        RequireSources("Script-Src", {"'strict-dynamic'"}, false);
        Require(MessagesOf("script-src 'strict-dynamic' a_b a..b").empty() == !isForm610);
        Require(MessagesOf("script-src a_b 'strict-dynamic'").size() == (isForm610 ? 2 : 1));
        Require(MessagesOf("img-src a 'none'") == Messages{InvalidSource("img-src", "'none'") + " Note that 'none' has no effect unless it is the only expression in the source list."});

        const std::string path = "The source list for Content Security Policy directive 'img-src' contains a source with an invalid path: ";
        Require(MessagesOf("img-src a/b?c#d") == Messages{path + "'/b?c#d'. The query component, including the '?', will be ignored."});
        Require(MessagesOf("img-src a/b#c?d") == Messages{path + "'/b#c?d'. The fragment identifier, including the '#', will be ignored."});
        Require(MessagesOf("Img-Src Script-Src") == Messages{"The Content Security Policy directive 'Img-Src' contains 'Script-Src' as a source expression. Did you mean 'Img-Src ...; Script-Src...' (note the semicolon)?"});
        for (const std::string_view name : {"base-uri", "connect-src", "default-src", "font-src", "form-action", "frame-src", "img-src", "media-src", "object-src", "plugin-types", "report-uri", "sandbox", "script-src", "style-src"}) Check(MessagesOf("child-src " + std::string(name)).size() == 1, __LINE__, name);
        for (const std::string_view name : {"child-src", "frame-ancestors", "upgrade-insecure-requests", "block-all-mixed-content", "script-src-elem"}) Check(MessagesOf("child-src " + std::string(name)).empty(), __LINE__, name);
    }
}

void TestReporting() {
    UseSdk(Sdk800);
    const auto headers = MakeHeaders(Text("a, b, sandbox"));
    Client client;
    Policy policy(client.Get());
    policy.Receive(headers, 0);
    Require(client.messages.empty() && policy.StateAt<std::uint8_t>(61) == 1 && policy.SandboxFlags());
    policy.StateAt<std::uint8_t>(61) = 0;
    policy.Receive(headers);
    Require(client.messages.size() == 2 && !policy.StateAt<std::uint8_t>(61));
    policy.StateAt<std::uint8_t>(61) = 1;

    client.onMessage = [&] { policy.At<Client*>(8) = nullptr; };
    policy.Receive(headers);
    Require(client.messages.size() == 3);
    policy.At<Client*>(8) = &client;

    Client failing;
    Policy other(failing.Get());
    failing.onMessage = [] { throw std::runtime_error("message"); };
    other.StateAt<std::uint8_t>(61) = 0;
    Require(StopsWithName([&] { other.Receive(headers, 1); }, "message"));
    Require(!other.StateAt<std::uint8_t>(61) && !other.ResponseHeaders().headers.Size());
    failing.onMessage = nullptr;
    other.Receive(headers);
    Require(other.ResponseHeaders().headers.Size() == 3 && failing.messages.size() == 3);
}

void TestInvalidArguments() {
    UseSdk(Sdk800);
    const auto headers = MakeHeaders(Text("sandbox"));
    alignas(16) std::array<std::byte, 256> bytes{};
    String referrer;
    ProgramURL url;
    const auto receive = [&](void* self, const ContentSecurityPolicyResponseHeaders* received, String* target) {
        return Stops([&] { _ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE(self, received, target, 1); });
    };
    Require(receive(nullptr, &headers, &referrer) && receive(bytes.data(), nullptr, &referrer) && receive(bytes.data(), &headers, nullptr));
    Require(Stops([&] { _ZN7WebCore21ContentSecurityPolicyC2EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(nullptr, &url.value, nullptr); }));
    Require(Stops([&] { _ZN7WebCore21ContentSecurityPolicyC2EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(bytes.data(), nullptr, nullptr); }));
    Require(Stops([] { _ZN7WebCore21ContentSecurityPolicyD2Ev(nullptr); }));
    Require(Stops([] { _ZNK7WebCore21ContentSecurityPolicy15responseHeadersEv(nullptr); }));
    Require(Stops([] { _ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv(nullptr); }));
}

}  // namespace

int main() {
    TestLayout();
    TestDocumentAddress();
    TestLaterForm();
    TestClient();
    TestResponseHeaders();
    TestPolicies();
    TestFrameOptions();
    TestUpgrades();
    TestDirectives();
    TestReportOnly();
    TestPluginTypes();
    TestSandbox();
    TestSources();
    TestReporting();
    TestInvalidArguments();
    std::puts("content security policy: all checks passed");
}

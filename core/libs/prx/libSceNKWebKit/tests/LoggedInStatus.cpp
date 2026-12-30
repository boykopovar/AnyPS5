#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::WebCoreAbi::LoggedInStatus;
using NKWebKit::WebCoreAbi::RegistrableDomain;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using Authentication = LoggedInStatus::AuthenticationType;

constexpr double day = 86400;
constexpr double longest = 90 * day;
constexpr double longestUnmanaged = 7 * day;
constexpr std::string_view missingDomain = "IsLoggedIn status can only be set for origins with a registrable domain.";
constexpr std::string_view missingUsername = "IsLoggedIn requires a non-empty username.";
constexpr std::string_view longUsername = "IsLoggedIn usernames cannot be longer than 64";
constexpr std::string_view spacedUsername = "IsLoggedIn usernames cannot contain whitespace or newlines.";

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "logged in status: check failed at line %d\n", line);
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

String Text(std::string_view value) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(value.data()), static_cast<unsigned>(value.size()));
}

String WideText(std::u16string_view value) {
    return _ZN3WTF10StringImpl6createEPKDsj(value.data(), static_cast<unsigned>(value.size()));
}

double Now() {
    return _ZN3WTF8WallTime3nowEv().m_value;
}

template<typename T>
T At(const void* object, std::size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const std::byte*>(object) + offset, sizeof(value));
    return value;
}

struct Created {
    alignas(8) std::array<std::byte, 24> bytes;

    Created(const String& domain, const String& username, Authentication authentication, const double* timeToLive = nullptr, std::uint8_t tokenType = 0) {
        bytes.fill(std::byte{0xab});
        const RegistrableDomain registrable{domain};
        void* const returned = timeToLive
            ? _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeENS4_7SecondsE(bytes.data(), &registrable, &username, tokenType, authentication, {*timeToLive})
            : _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeE(bytes.data(), &registrable, &username, tokenType, authentication);
        Require(returned == bytes.data());
    }
    Created(const Created&) = delete;
    Created& operator=(const Created&) = delete;
    ~Created() {
        if (!HasStatus()) {
            NKWebKit::WtfAbi::Release(At<StringImpl*>(bytes.data(), 8));
            return;
        }
        NKWebKit::WtfAbi::Release(At<StringImpl*>(Status(), 0));
        NKWebKit::WtfAbi::Release(At<StringImpl*>(Status(), 8));
        _ZN3WTF8fastFreeEPv(Status());
    }

    bool HasStatus() const { return At<std::uint8_t>(bytes.data(), 16) == 1; }
    LoggedInStatus* Status() const { return At<LoggedInStatus*>(bytes.data(), 0); }
    double TimeToLive() const { return At<double>(Status(), 32); }
    bool Failed(int code, std::string_view message) const {
        const auto* text = At<const StringImpl*>(bytes.data(), 8);
        return At<std::uint8_t>(bytes.data(), 16) == 0 && At<int>(bytes.data(), 0) == code && text->refCount == 2
            && text->length == message.size() && (text->hashAndFlags & 4) && std::memcmp(text->data, message.data(), message.size()) == 0;
    }
};

void TestErrors() {
    constexpr int invalidCharacterError = 3;
    constexpr int syntaxError = 9;
    constexpr int securityError = 14;
    const String missing;
    const String empty = Text("");
    const String domain = Text("example.com");
    const String username = Text("someone");
    for (const auto& name : {missing, empty, Text("nullOrigin"), WideText(u"nullOrigin")}) {
        Require(Created(name, username, Authentication::WebAuthn).Failed(securityError, missingDomain));
        Require(Created(name, missing, Authentication::WebAuthn).Failed(securityError, missingDomain));
    }
    for (const std::string_view name : {std::string_view("nullorigin"), std::string_view("nullOrigin."), std::string_view("nullOrigi"), std::string_view("nullOrigin\0", 11)}) Require(Created(Text(name), username, Authentication::WebAuthn).HasStatus());
    Require(Created(domain, missing, Authentication::WebAuthn).Failed(syntaxError, missingUsername));
    Require(Created(domain, empty, Authentication::Unmanaged).Failed(syntaxError, missingUsername));
    Require(Created(domain, Text(std::string(64, 'a')), Authentication::WebAuthn).HasStatus());
    Require(Created(domain, Text(std::string(65, 'a')), Authentication::WebAuthn).Failed(syntaxError, longUsername));
    Require(Created(domain, Text(std::string(65, ' ')), Authentication::WebAuthn).Failed(syntaxError, longUsername));
    for (const char unit : {' ', '\t', '\n', '\v', '\f', '\r'}) {
        for (const std::size_t index : {0, 3, 6}) {
            std::string spaced = "someone";
            spaced[index] = unit;
            Require(Created(domain, Text(spaced), Authentication::PasswordManager).Failed(invalidCharacterError, spacedUsername));
        }
    }
    for (const char unit : {'\x08', '\x0e', '\x1f', '!', '\x7f', '\x85', '\xa0'}) Require(Created(domain, Text(std::string("some") + unit), Authentication::WebAuthn).HasStatus());
    for (const char16_t unit : {u' ', u'\n', u'\u1680', u'\u2000', u'\u200a', u'\u2028', u'\u205f', u'\u3000'})
        Require(Created(domain, WideText(std::u16string(u"\u0416") + unit), Authentication::WebAuthn).Failed(invalidCharacterError, spacedUsername));
    for (const char16_t unit : {u'\u00a0', u'\u200b', u'\u2029', u'\u202f', u'\ufeff', u'\u4e00'})
        Require(Created(domain, WideText(std::u16string(u"\u0416") + unit), Authentication::WebAuthn).HasStatus());
}

void TestStatus() {
    const String domain = Text("example.com");
    const String username = Text("someone");
    for (const auto authentication : {Authentication::WebAuthn, Authentication::PasswordManager, Authentication::Unmanaged}) {
        for (const std::uint8_t tokenType : {0, 1}) {
            const double before = Now();
            const Created created(domain, username, authentication, nullptr, tokenType);
            const double after = Now();
            Require(created.HasStatus());
            const auto* status = created.Status();
            Require(At<StringImpl*>(status, 0) == domain.impl && At<StringImpl*>(status, 8) == username.impl);
            Require(domain.impl->refCount == 4 && username.impl->refCount == 4);
            Require(At<std::uint8_t>(status, 16) == tokenType && At<std::uint8_t>(status, 17) == static_cast<std::uint8_t>(authentication));
            Require(At<double>(status, 24) >= before && At<double>(status, 24) <= after);
            Require(created.TimeToLive() == (authentication == Authentication::Unmanaged ? longestUnmanaged : longest));
        }
    }
    Require(domain.impl->refCount == 2 && username.impl->refCount == 2);
}

void TestTimeToLive() {
    const String domain = Text("example.com");
    const String username = Text("someone");
    constexpr double infinity = std::numeric_limits<double>::infinity();
    for (const auto authentication : {Authentication::PasswordManager, Authentication::Unmanaged}) {
        const double limit = authentication == Authentication::Unmanaged ? longestUnmanaged : longest;
        for (const double chosen : {0.0, 5.5, limit - 1, limit, limit + 1, infinity, -3.0, -infinity}) {
            const double expected = chosen < limit ? chosen : limit;
            const Created created(domain, username, authentication, &chosen);
            Require(created.TimeToLive() == expected);
            _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(created.Status(), {1000});
            Require(created.TimeToLive() == 1000);
            _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(created.Status(), {chosen});
            Require(created.TimeToLive() == expected);
        }
        const double notANumber = std::numeric_limits<double>::quiet_NaN();
        const Created created(domain, username, authentication, &notANumber);
        Require(std::isnan(created.TimeToLive()));
        _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(created.Status(), {1000});
        _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(created.Status(), {notANumber});
        Require(std::isnan(created.TimeToLive()));
    }
}

void TestExpiry() {
    const String domain = Text("example.com");
    const String username = Text("someone");
    const double hour = 3600;
    const Created created(domain, username, Authentication::WebAuthn, &hour);
    auto* status = created.Status();
    const double before = Now();
    const double expiry = _ZNK7WebCore14LoggedInStatus6expiryEv(status).m_value;
    const double after = Now();
    Require(expiry >= before + hour && expiry <= after + hour);
    Require(!_ZNK7WebCore14LoggedInStatus10hasExpiredEv(status));

    const double twoHoursAgo = before - 2 * hour;
    std::memcpy(reinterpret_cast<std::byte*>(status) + 24, &twoHoursAgo, sizeof(twoHoursAgo));
    Require(_ZNK7WebCore14LoggedInStatus10hasExpiredEv(status));
    Require(_ZNK7WebCore14LoggedInStatus6expiryEv(status).m_value >= before + hour);
    _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(status, {3 * hour});
    Require(!_ZNK7WebCore14LoggedInStatus10hasExpiredEv(status));
    _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(status, {-1});
    Require(_ZNK7WebCore14LoggedInStatus10hasExpiredEv(status));
}

void TestInvalidArguments() {
    const RegistrableDomain domain{Text("example.com")};
    const String username = Text("someone");
    alignas(8) std::array<std::byte, 24> result;
    const auto create = [&](void* storage, const RegistrableDomain* registrable, const String* name) {
        _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeE(storage, registrable, name, 0, Authentication::WebAuthn);
    };
    Require(ThrowsInvalidArgument([&] { create(nullptr, &domain, &username); }));
    Require(ThrowsInvalidArgument([&] { create(result.data(), nullptr, &username); }));
    Require(ThrowsInvalidArgument([&] { create(result.data(), &domain, nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(nullptr, {1}); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore14LoggedInStatus10hasExpiredEv(nullptr); }));
    Require(ThrowsInvalidArgument([] { _ZNK7WebCore14LoggedInStatus6expiryEv(nullptr); }));
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto sdk : {ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(sdk);
        TestErrors();
        TestStatus();
        TestTimeToLive();
        TestExpiry();
        TestInvalidArguments();
    }
    ProgramSdk::Use(ProgramSdk::Sdk300);
    std::puts("logged in status: ok");
    return 0;
}

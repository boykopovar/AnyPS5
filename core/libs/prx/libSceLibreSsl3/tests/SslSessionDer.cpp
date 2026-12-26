#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <source_location>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using Bytes = std::vector<unsigned char>;

constexpr std::int32_t Tls12Version = 0x0303;
constexpr std::int64_t SessionTime = 1700000000;
constexpr std::int64_t SessionTimeout = 7200;
constexpr std::int64_t SessionVerifyResult = 20;
constexpr std::int64_t DefaultTimeout = 3;
constexpr std::uint16_t MinimalCipher = 0x1301;
constexpr std::uint16_t SessionCipher = 0xc02f;
constexpr std::uint32_t TicketLifetime = 7200;
constexpr std::string_view Hostname = "session.test";

constexpr std::uint16_t CapturedCipher = 0xcca9;
constexpr std::int64_t CapturedTls12Time = 1797343240;
constexpr std::int64_t CapturedTls13Time = 1797343254;
constexpr std::int64_t CapturedTimeout = 7200;
constexpr std::int64_t CapturedVerifyResult = 18;
constexpr std::int32_t Tls13Version = 0x0304;
constexpr std::uint16_t Tls13Cipher = 0x1303;

std::unordered_map<void*, std::size_t> allocations;
int allocationsUntilFailure = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 SSL_SESSION DER check failed at line %u\n", location.line());
    std::abort();
}

template <typename Callable>
void RequireFault(Callable call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()).find("faults on") != std::string_view::npos) return;
    }
    Require(false, location);
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return nullptr;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    void* result = std::malloc(size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, size);
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) {
    if (allocationsUntilFailure == 0) {
        allocationsUntilFailure = -1;
        return nullptr;
    }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    void* result = std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, count * size);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (!pointer) return Allocate_nid_no_patch(size);
    Require(allocations.erase(pointer) == 1);
    void* result = std::realloc(pointer, size == 0 ? 1 : size);
    Require(result != nullptr);
    allocations.emplace(result, size);
    return result;
}

void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) {
    throw std::runtime_error("unexpected aligned allocation");
}

void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) {
    throw std::runtime_error("unexpected aligned reallocation");
}

int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) {
    throw std::runtime_error("unexpected posix_memalign");
}

constexpr std::uint64_t Error(int reason) {
    return 0x0dfff000u | static_cast<std::uint64_t>(reason);
}

void RequireQueue(std::initializer_list<int> reasons, std::source_location location = std::source_location::current()) {
    for (const int reason : reasons) Require(ERR_get_error_nid_postfix() == Error(reason), location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void DrainErrors() {
    while (ERR_get_error_nid_postfix() != 0) {}
}

Bytes Hex(const char* text) {
    Bytes bytes;
    for (std::size_t index = 0; text[index] != '\0'; index += 2) {
        const char pair[3] = {text[index], text[index + 1], '\0'};
        bytes.push_back(static_cast<unsigned char>(std::strtoul(pair, nullptr, 16)));
    }
    return bytes;
}

Bytes Join(std::initializer_list<Bytes> parts) {
    Bytes result;
    for (const Bytes& part : parts) result.insert(result.end(), part.begin(), part.end());
    return result;
}

Bytes LengthPrefix(std::size_t length) {
    if (length < 0x80) return Bytes{static_cast<unsigned char>(length)};
    Bytes bytes;
    for (std::size_t remaining = length; remaining != 0; remaining >>= 8)
        bytes.insert(bytes.begin(), static_cast<unsigned char>(remaining));
    bytes.insert(bytes.begin(), static_cast<unsigned char>(0x80 | bytes.size()));
    return bytes;
}

Bytes Tlv(unsigned char tag, const Bytes& content) {
    Bytes result{tag};
    const Bytes length = LengthPrefix(content.size());
    result.insert(result.end(), length.begin(), length.end());
    result.insert(result.end(), content.begin(), content.end());
    return result;
}

Bytes Sequence(const Bytes& content) {
    return Tlv(0x30, content);
}

Bytes Integer(std::uint64_t value) {
    Bytes content;
    for (int shift = 56; shift >= 0; shift -= 8) {
        const auto byte = static_cast<unsigned char>(value >> shift);
        if (content.empty() && byte == 0) continue;
        content.push_back(byte);
    }
    if (content.empty()) content.push_back(0);
    if ((content.front() & 0x80) != 0) content.insert(content.begin(), 0);
    return Tlv(0x02, content);
}

Bytes Range(unsigned char first, std::size_t count) {
    Bytes bytes;
    for (std::size_t index = 0; index < count; ++index) bytes.push_back(static_cast<unsigned char>(first + index));
    return bytes;
}

Bytes Slice(const Bytes& bytes, std::size_t offset, std::size_t count) {
    return Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
        bytes.begin() + static_cast<std::ptrdiff_t>(offset + count));
}

Bytes Text(std::string_view text) {
    return Bytes(text.begin(), text.end());
}

Bytes CapturedTls12Session() {
    return Hex(
        "3082028a020101020203030402cca9042042c7b08cdb7724b4a81f482a6f3060676909e6070593e7190ea7c81d78c078"
        "0604306cffacc271273c6cf1119c5adb8d9cd323ecca844fecee8cf09df8b69eb79f1b498da6cbbcb9b77ac8e8d35bb5"
        "58cedca10602046b214808a20402021c20a3820144308201403081e6a003020102020900a7cfb189044eaf4f300a0608"
        "2a8648ce3d04030230173115301306035504030c0c73657373696f6e2e74657374301e170d3236313231353133353735"
        "385a170d3336313231323133353735385a30173115301306035504030c0c73657373696f6e2e74657374305930130607"
        "2a8648ce3d020106082a8648ce3d0301070342000491b796e0f4f2a48f9725bbfff8753ad2daadfe18be21efd2fbab7a"
        "646637020e91cb7273fc3d6e0f7944607331d4b9a556f1ef156c1f207c6ff078b23815bd8ea31b301930170603551d11"
        "0410300e820c73657373696f6e2e74657374300a06082a8648ce3d0403020349003046022100ace43c24768a0c6b97d3"
        "2d7572c2dc29408412a39b4882c027ed0ddacf4187a6022100bab02b1106c19b77e0704bf8c540991b60e983d374f2c9"
        "457b28c1155e370ed0a4020400a503020112a60e040c73657373696f6e2e74657374a90402021c20aa81b30481b0fb57"
        "a241558bc1184b1b678417db0e50c84859feb7332224a341d59b79001f6bf02395571b11d2550a9853bd7d7ab4e429f2"
        "bc7e4b00fb87653410528f88cdf463bff4a499170ec840da595f394283a120a9080fb1e13f3186d84a2b3e7d3fbf3471"
        "3815ee8b7e97b97363599b1e7b506fe47809c672044df9f36f3d31c3467ef2a4c7a754d2d78507444ab5dbee8a7f80e5"
        "9dafecc9e07e521f333f0369b8086c19c2f680e9f64c25c03a79aed49acc");
}

Bytes CapturedTls13Session() {
    return Hex(
        "3082017e020101020203040402130304000400a10602046b214816a20402021c20a3820144308201403081e6a0030201"
        "02020900a7cfb189044eaf4f300a06082a8648ce3d04030230173115301306035504030c0c73657373696f6e2e746573"
        "74301e170d3236313231353133353735385a170d3336313231323133353735385a30173115301306035504030c0c7365"
        "7373696f6e2e746573743059301306072a8648ce3d020106082a8648ce3d0301070342000491b796e0f4f2a48f9725bb"
        "fff8753ad2daadfe18be21efd2fbab7a646637020e91cb7273fc3d6e0f7944607331d4b9a556f1ef156c1f207c6ff078"
        "b23815bd8ea31b301930170603551d110410300e820c73657373696f6e2e74657374300a06082a8648ce3d0403020349"
        "003046022100ace43c24768a0c6b97d32d7572c2dc29408412a39b4882c027ed0ddacf4187a6022100bab02b1106c19b"
        "77e0704bf8c540991b60e983d374f2c9457b28c1155e370ed0a4020400a503020112a60e040c73657373696f6e2e7465"
        "7374");
}

Bytes FixtureCertificate() {
    return Slice(CapturedTls12Session(), 117, 324);
}

Bytes FixtureTicket() {
    return Range(0x01, 16);
}

LibreSsl3X509* DecodeFixtureCertificate() {
    const Bytes certificate = FixtureCertificate();
    std::span<const unsigned char> input(certificate);
    auto* decoded = reinterpret_cast<LibreSsl3X509*>(DecodeCertificate_nid_no_patch(input));
    Require(decoded != nullptr);
    Require(input.empty());
    return decoded;
}

void FreeSession(LibreSsl3SslSession* session) {
    if (session->peerCert) FreeCertificate_nid_no_patch(static_cast<LibreSsl3X509*>(session->peerCert));
    free_nid_postfix(session->tlsextHostname);
    free_nid_postfix(session->tlsextTick);
    free_nid_postfix(session);
}

void RequireCertificate(const void* certificate, const Bytes& expected,
    std::source_location location = std::source_location::current()) {
    Require(certificate != nullptr, location);
    Require(static_cast<const LibreSsl3X509*>(certificate)->references == 1, location);
    unsigned char* encoded = nullptr;
    const int length = i2d_X509_nid_postfix(static_cast<const LibreSsl3Certificate*>(certificate), &encoded);
    Require(length == static_cast<int>(expected.size()), location);
    Require(std::equal(expected.begin(), expected.end(), encoded), location);
    free_nid_postfix(encoded);
}

Bytes MinimalEncoding() {
    return Hex("3013020101020203030402130104000400a4020400");
}

Bytes MinimalContent() {
    return Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa4, Tlv(0x04, Bytes{})),
    });
}

LibreSsl3SslSession MinimalSession() {
    LibreSsl3SslSession session{};
    session.sslVersion = Tls12Version;
    session.cipherValue = MinimalCipher;
    return session;
}

LibreSsl3SslSession TimedSession() {
    LibreSsl3SslSession session = MinimalSession();
    session.time = SessionTime;
    session.timeout = SessionTimeout;
    return session;
}

struct SessionFields {
    bool peer = false;
    bool hostname = false;
    bool lifetime = false;
    bool ticket = false;
};

Bytes TimedPrefix() {
    return Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x13, 0x01}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa1, Integer(SessionTime)),
        Tlv(0xa2, Integer(SessionTimeout)),
    });
}

Bytes EmptyContext() {
    return Tlv(0xa4, Tlv(0x04, Bytes{}));
}

Bytes TimedEncoding(const SessionFields& fields, const Bytes& peerContent = FixtureCertificate()) {
    Bytes content = TimedPrefix();
    if (fields.peer) content = Join({content, Tlv(0xa3, peerContent)});
    content = Join({content, EmptyContext()});
    if (fields.hostname) content = Join({content, Tlv(0xa6, Tlv(0x04, Text(Hostname)))});
    if (fields.lifetime) content = Join({content, Tlv(0xa9, Integer(TicketLifetime))});
    if (fields.ticket) content = Join({content, Tlv(0xaa, Tlv(0x04, FixtureTicket()))});
    return Sequence(content);
}

LibreSsl3SslSession FullSession() {
    LibreSsl3SslSession session{};
    session.sslVersion = Tls12Version;
    session.masterKeyLength = sizeof(session.masterKey);
    for (std::size_t index = 0; index < sizeof(session.masterKey); ++index)
        session.masterKey[index] = static_cast<unsigned char>(index);
    session.sessionIdLength = sizeof(session.sessionId);
    for (std::size_t index = 0; index < sizeof(session.sessionId); ++index)
        session.sessionId[index] = static_cast<unsigned char>(0xa0 + index);
    session.sidCtxLength = sizeof(session.sidCtx);
    for (std::size_t index = 0; index < sizeof(session.sidCtx); ++index)
        session.sidCtx[index] = static_cast<unsigned char>(0xc0 + index);
    session.verifyResult = SessionVerifyResult;
    session.timeout = SessionTimeout;
    session.time = SessionTime;
    session.references = 3;
    session.peerCertType = 4;
    session.cipherValue = SessionCipher;
    return session;
}

Bytes ExpectedFullEncoding() {
    return Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0xc0, 0x2f}),
        Tlv(0x04, Range(0xa0, 32)),
        Tlv(0x04, Range(0x00, 48)),
        Tlv(0xa1, Integer(SessionTime)),
        Tlv(0xa2, Integer(SessionTimeout)),
        Tlv(0xa4, Tlv(0x04, Range(0xc0, 32))),
        Tlv(0xa5, Integer(SessionVerifyResult)),
    }));
}

Bytes Encode(LibreSsl3SslSession& session) {
    const int length = i2d_SSL_SESSION_nid_postfix(&session, nullptr);
    Require(length > 0);
    Bytes encoded(static_cast<std::size_t>(length));
    unsigned char* cursor = encoded.data();
    Require(i2d_SSL_SESSION_nid_postfix(&session, &cursor) == length);
    Require(cursor == encoded.data() + encoded.size());
    return encoded;
}

LibreSsl3SslSession* Decode(const Bytes& der, const unsigned char*& cursor) {
    cursor = der.data();
    return d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
}

void RequireRejected(const Bytes& der, std::source_location location = std::source_location::current()) {
    DrainErrors();
    const unsigned char* cursor = der.data();
    LibreSsl3SslSession* session = d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
    Require(session == nullptr, location);
    Require(cursor == der.data(), location);
    Require(ERR_get_error_nid_postfix() == 0, location);
    Require(allocations.empty(), location);
}

void TestMinimalExactBytes() {
    LibreSsl3SslSession session = MinimalSession();
    Require(Encode(session) == MinimalEncoding());
}

void TestIntegerBoundaries() {
    LibreSsl3SslSession session = MinimalSession();
    session.time = 0x00ff000000000000;
    const Bytes expected = Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x13, 0x01}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa1, Join({Bytes{0x02, 0x08}, Hex("00ff000000000000")})),
        Tlv(0xa4, Tlv(0x04, Bytes{})),
    }));
    Require(Encode(session) == expected);

    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* decoded = Decode(expected, cursor);
    Require(decoded != nullptr);
    Require(cursor == expected.data() + expected.size());
    Require(decoded->time == 0x00ff000000000000);
    Require(decoded->timeout == DefaultTimeout);
    free_nid_postfix(decoded);
    Require(allocations.empty());
}

void TestFullRoundTrip() {
    LibreSsl3SslSession session = FullSession();
    const Bytes expected = ExpectedFullEncoding();
    Require(Encode(session) == expected);

    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* decoded = Decode(expected, cursor);
    Require(decoded != nullptr);
    Require(cursor == expected.data() + expected.size());
    Require(decoded->sslVersion == Tls12Version);
    Require(decoded->cipherValue == SessionCipher);
    Require(decoded->masterKeyLength == sizeof(session.masterKey));
    Require(std::memcmp(decoded->masterKey, session.masterKey, sizeof(session.masterKey)) == 0);
    Require(decoded->sessionIdLength == sizeof(session.sessionId));
    Require(std::memcmp(decoded->sessionId, session.sessionId, sizeof(session.sessionId)) == 0);
    Require(decoded->sidCtxLength == sizeof(session.sidCtx));
    Require(std::memcmp(decoded->sidCtx, session.sidCtx, sizeof(session.sidCtx)) == 0);
    Require(decoded->verifyResult == SessionVerifyResult);
    Require(decoded->timeout == SessionTimeout);
    Require(decoded->time == SessionTime);
    Require(decoded->references == 1);
    Require(decoded->peerCert == nullptr);
    Require(decoded->peerCertType == 0);
    Require(decoded->tlsextHostname == nullptr);
    Require(decoded->tlsextTick == nullptr);
    Require(decoded->tlsextTicklen == 0);
    Require(decoded->tlsextTickLifetimeHint == 0);
    Require(Encode(*decoded) == expected);
    free_nid_postfix(decoded);
    Require(allocations.empty());
}

void RequireCapturedCommon(LibreSsl3SslSession& session, const Bytes& captured) {
    Require(session.timeout == CapturedTimeout);
    Require(session.sidCtxLength == 0);
    Require(session.verifyResult == CapturedVerifyResult);
    Require(session.references == 1);
    Require(session.tlsextHostname != nullptr && std::string_view(session.tlsextHostname) == Hostname);
    RequireCertificate(session.peerCert, FixtureCertificate());
    Require(Encode(session) == captured);
}

void TestCapturedSessions() {
    const Bytes tls12 = CapturedTls12Session();
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* session = Decode(tls12, cursor);
    Require(session != nullptr);
    Require(cursor == tls12.data() + tls12.size());
    Require(session->sslVersion == Tls12Version);
    Require(session->cipherValue == CapturedCipher);
    Require(session->sessionIdLength == 32);
    Require(std::equal(session->sessionId, session->sessionId + 32, tls12.begin() + 17));
    Require(session->masterKeyLength == 48);
    Require(std::equal(session->masterKey, session->masterKey + 48, tls12.begin() + 51));
    Require(session->time == CapturedTls12Time);
    Require(session->tlsextTickLifetimeHint == TicketLifetime);
    Require(session->tlsextTicklen == 176);
    Require(std::equal(session->tlsextTick, session->tlsextTick + 176, tls12.begin() + 478));
    RequireCapturedCommon(*session, tls12);
    FreeSession(session);
    Require(allocations.empty());

    const Bytes tls13 = CapturedTls13Session();
    session = Decode(tls13, cursor);
    Require(session != nullptr);
    Require(cursor == tls13.data() + tls13.size());
    Require(session->sslVersion == Tls13Version);
    Require(session->cipherValue == Tls13Cipher);
    Require(session->sessionIdLength == 0);
    Require(session->masterKeyLength == 0);
    Require(session->time == CapturedTls13Time);
    Require(session->tlsextTickLifetimeHint == 0);
    Require(session->tlsextTick == nullptr);
    Require(session->tlsextTicklen == 0);
    RequireCapturedCommon(*session, tls13);
    FreeSession(session);
    Require(allocations.empty());
}

void TestSessionFree() {
    const Bytes captured = CapturedTls12Session();
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* session = Decode(captured, cursor);
    Require(session != nullptr);
    Require(session->references == 1);
    Require(SSL_SESSION_up_ref_nid_postfix(session) == 1);
    Require(session->references == 2);
    SSL_SESSION_free_nid_disambig1_nid_postfix(session);
    Require(session->references == 1);
    Require(std::string_view(session->tlsextHostname) == Hostname);
    Require(session->peerCert != nullptr);
    Require(!allocations.empty());
    SSL_SESSION_free_nid_disambig1_nid_postfix(session);
    Require(allocations.empty());
    SSL_SESSION_free_nid_disambig1_nid_postfix(nullptr);
    RequireFault([] {
        SSL_SESSION_free_nid_disambig1_nid_postfix(reinterpret_cast<LibreSsl3SslSession*>(std::uintptr_t{1}));
    });
    Require(allocations.empty());
}

void TestFieldRoundTrips() {
    LibreSsl3X509* peer = DecodeFixtureCertificate();
    const std::size_t baseline = allocations.size();
    char hostname[] = "session.test";
    Bytes ticket = FixtureTicket();
    const SessionFields cases[] = {
        {true, false, false, false},
        {false, true, false, false},
        {false, false, true, false},
        {false, false, false, true},
        {true, true, true, true},
    };
    for (const SessionFields& fields : cases) {
        LibreSsl3SslSession session = TimedSession();
        if (fields.peer) session.peerCert = peer;
        if (fields.hostname) session.tlsextHostname = hostname;
        if (fields.lifetime) session.tlsextTickLifetimeHint = TicketLifetime;
        if (fields.ticket) {
            session.tlsextTick = ticket.data();
            session.tlsextTicklen = ticket.size();
        }
        const Bytes expected = TimedEncoding(fields);
        Require(Encode(session) == expected);

        const unsigned char* cursor = nullptr;
        LibreSsl3SslSession* decoded = Decode(expected, cursor);
        Require(decoded != nullptr);
        Require(cursor == expected.data() + expected.size());
        Require(decoded->time == SessionTime);
        Require(decoded->timeout == SessionTimeout);
        if (fields.peer) {
            RequireCertificate(decoded->peerCert, FixtureCertificate());
        } else {
            Require(decoded->peerCert == nullptr);
        }
        if (fields.hostname) {
            Require(decoded->tlsextHostname != nullptr && std::string_view(decoded->tlsextHostname) == Hostname);
        } else {
            Require(decoded->tlsextHostname == nullptr);
        }
        Require(decoded->tlsextTickLifetimeHint == (fields.lifetime ? TicketLifetime : 0));
        if (fields.ticket) {
            Require(decoded->tlsextTicklen == ticket.size());
            Require(std::equal(ticket.begin(), ticket.end(), decoded->tlsextTick));
        } else {
            Require(decoded->tlsextTick == nullptr && decoded->tlsextTicklen == 0);
        }
        Require(Encode(*decoded) == expected);
        FreeSession(decoded);
        Require(allocations.size() == baseline);
    }
    FreeCertificate_nid_no_patch(peer);
    Require(allocations.empty());
}

void TestLibreSslFieldRules() {
    const Bytes emptyTicket = Sequence(Join({TimedPrefix(), EmptyContext(), Tlv(0xaa, Tlv(0x04, Bytes{}))}));
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* session = Decode(emptyTicket, cursor);
    Require(session != nullptr);
    Require(cursor == emptyTicket.data() + emptyTicket.size());
    Require(session->tlsextTick == nullptr);
    Require(session->tlsextTicklen == 0);
    Require(Encode(*session) == TimedEncoding({}));
    FreeSession(session);
    Require(allocations.empty());

    const Bytes emptyHostname = Sequence(Join({TimedPrefix(), EmptyContext(), Tlv(0xa6, Tlv(0x04, Bytes{}))}));
    session = Decode(emptyHostname, cursor);
    Require(session != nullptr);
    Require(session->tlsextHostname != nullptr && session->tlsextHostname[0] == '\0');
    Require(Encode(*session) == emptyHostname);
    FreeSession(session);
    Require(allocations.empty());

    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xa6, Tlv(0x04, Bytes{'a', 0x00, 'b'}))})));
    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xa6, Tlv(0x04, Bytes{0x00}))})));

    const Bytes trailing = TimedEncoding({true, false, false, false}, Join({FixtureCertificate(), Bytes{0x05, 0x00}}));
    session = Decode(trailing, cursor);
    Require(session != nullptr);
    Require(cursor == trailing.data() + trailing.size());
    RequireCertificate(session->peerCert, FixtureCertificate());
    Require(Encode(*session) == TimedEncoding({true, false, false, false}));
    FreeSession(session);
    Require(allocations.empty());

    const Bytes zeroLifetime = Sequence(Join({TimedPrefix(), EmptyContext(), Tlv(0xa9, Integer(0))}));
    session = Decode(zeroLifetime, cursor);
    Require(session != nullptr);
    Require(Encode(*session) == TimedEncoding({}));
    FreeSession(session);
    Require(allocations.empty());

    const Bytes maximumLifetime = Sequence(Join({MinimalContent(), Tlv(0xa9, Integer(0xffffffffu))}));
    session = Decode(maximumLifetime, cursor);
    Require(session != nullptr);
    Require(session->tlsextTickLifetimeHint == 0xffffffffu);
    FreeSession(session);
    Require(allocations.empty());
    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xa9, Integer(0x100000000u))})));

    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xa6, Tlv(0x02, Bytes{0x01}))})));
    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xa6, Join({Tlv(0x04, Bytes{'a'}), Bytes{0x05, 0x00}}))})));
    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xaa, Tlv(0x02, Bytes{0x01}))})));
    RequireRejected(Sequence(Join({MinimalContent(), Tlv(0xaa, Join({Tlv(0x04, Bytes{0x01}), Bytes{0x05, 0x00}}))})));
    RequireRejected(Sequence(Join({
        MinimalContent(),
        Tlv(0xa6, Tlv(0x04, Text(Hostname))),
        Tlv(0xaa, Tlv(0x02, Bytes{0x01})),
    })));
}

void RequireCertificateRejected(const Bytes& der, std::source_location location = std::source_location::current()) {
    DrainErrors();
    const unsigned char* cursor = der.data();
    LibreSsl3SslSession* session = d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
    Require(session == nullptr, location);
    Require(cursor == der.data(), location);
    Require(ERR_get_error_nid_postfix() != 0, location);
    Require(allocations.empty(), location);
    DrainErrors();
}

void TestPeerCertificateFailures() {
    const Bytes certificate = FixtureCertificate();
    RequireCertificateRejected(TimedEncoding({true, false, false, false}, Bytes{}));
    RequireCertificateRejected(TimedEncoding({true, false, false, false}, Slice(certificate, 0, certificate.size() - 1)));
    Bytes wrongSignature = certificate;
    Require(wrongSignature[wrongSignature.size() - 75] == 0x03);
    wrongSignature[wrongSignature.size() - 75] = 0x04;
    RequireCertificateRejected(TimedEncoding({true, false, false, false}, wrongSignature));

    RequireRejected(Sequence(Join({TimedPrefix(), Tlv(0xa3, certificate), Tlv(0xa4, Tlv(0x02, Bytes{0x01}))})));
    RequireRejected(Sequence(Join({
        TimedPrefix(),
        Tlv(0xa3, certificate),
        EmptyContext(),
        Tlv(0xa6, Tlv(0x04, Text(Hostname))),
        Tlv(0xa9, Integer(0x100000000u)),
    })));
}

void TestTwoCallConvention() {
    LibreSsl3SslSession session = FullSession();
    const Bytes expected = ExpectedFullEncoding();

    const int sizeOnly = i2d_SSL_SESSION_nid_postfix(&session, nullptr);
    Require(sizeOnly == static_cast<int>(expected.size()));

    unsigned char* allocated = nullptr;
    Require(i2d_SSL_SESSION_nid_postfix(&session, &allocated) == sizeOnly);
    Require(allocated != nullptr);
    Require(std::memcmp(allocated, expected.data(), expected.size()) == 0);
    Require(allocations.size() == 1);
    free_nid_postfix(allocated);
    Require(allocations.empty());

    std::vector<unsigned char> manual(expected.size() + 4, 0xcc);
    unsigned char* writePointer = manual.data();
    Require(i2d_SSL_SESSION_nid_postfix(&session, &writePointer) == sizeOnly);
    Require(writePointer == manual.data() + expected.size());
    Require(std::memcmp(manual.data(), expected.data(), expected.size()) == 0);
    Require(manual[expected.size()] == 0xcc);
    Require(allocations.empty());

    std::vector<unsigned char> offsetBytes(expected.size() + 8, 0xcc);
    unsigned char* offsetPointer = offsetBytes.data() + 4;
    Require(i2d_SSL_SESSION_nid_postfix(&session, &offsetPointer) == sizeOnly);
    Require(offsetPointer == offsetBytes.data() + 4 + expected.size());
    Require(std::memcmp(offsetBytes.data() + 4, expected.data(), expected.size()) == 0);
    Require(offsetBytes[0] == 0xcc);
    Require(offsetBytes[3] == 0xcc);
    Require(offsetBytes[4 + expected.size()] == 0xcc);
    Require(allocations.empty());
}

void TestDecodeIntoExisting() {
    const Bytes der = ExpectedFullEncoding();
    LibreSsl3X509* shared = DecodeFixtureCertificate();
    shared->references = 2;
    LibreSsl3SslSession existing{};
    existing.references = 7;
    existing.peerCertType = 4;
    existing.peerCert = shared;
    existing.cipherValue = 0x0a0a;
    LibreSsl3SslSession* slot = &existing;
    const unsigned char* cursor = der.data();
    LibreSsl3SslSession* decoded =
        d2i_SSL_SESSION_nid_postfix(&slot, &cursor, static_cast<std::int64_t>(der.size()));
    Require(decoded == &existing);
    Require(slot == &existing);
    Require(cursor == der.data() + der.size());
    Require(existing.references == 7);
    Require(existing.peerCertType == 4);
    Require(existing.peerCert == nullptr);
    Require(existing.sslVersion == Tls12Version);
    Require(existing.cipherValue == SessionCipher);
    Require(existing.masterKeyLength == 48);
    Require(existing.sessionIdLength == 32);
    Require(existing.sidCtxLength == 32);
    Require(existing.verifyResult == SessionVerifyResult);
    Require(existing.timeout == SessionTimeout);
    Require(existing.time == SessionTime);
    Require(shared->references == 1);
    FreeCertificate_nid_no_patch(shared);
    Require(allocations.empty());

    LibreSsl3SslSession* empty = nullptr;
    cursor = der.data();
    decoded = d2i_SSL_SESSION_nid_postfix(&empty, &cursor, static_cast<std::int64_t>(der.size()));
    Require(decoded != nullptr);
    Require(empty == decoded);
    Require(decoded->references == 1);
    free_nid_postfix(decoded);
    Require(allocations.empty());

    const Bytes captured = CapturedTls12Session();
    LibreSsl3SslSession* held = nullptr;
    cursor = captured.data();
    decoded = d2i_SSL_SESSION_nid_postfix(&held, &cursor, static_cast<std::int64_t>(captured.size()));
    Require(decoded != nullptr && decoded == held);
    cursor = der.data();
    Require(d2i_SSL_SESSION_nid_postfix(&held, &cursor, static_cast<std::int64_t>(der.size())) == decoded);
    Require(held == decoded);
    Require(held->peerCert == nullptr);
    Require(held->tlsextHostname == nullptr);
    Require(held->tlsextTick == nullptr);
    Require(held->tlsextTicklen == 176);
    Require(held->tlsextTickLifetimeHint == 0);
    Require(Encode(*held) == der);
    Require(allocations.size() == 1);
    const Bytes emptyTicket = Sequence(Join({TimedPrefix(), EmptyContext(), Tlv(0xaa, Tlv(0x04, Bytes{}))}));
    cursor = emptyTicket.data();
    Require(d2i_SSL_SESSION_nid_postfix(&held, &cursor, static_cast<std::int64_t>(emptyTicket.size())) == decoded);
    Require(held->tlsextTick == nullptr);
    Require(held->tlsextTicklen == 0);
    Require(allocations.size() == 1);
    cursor = captured.data();
    Require(d2i_SSL_SESSION_nid_postfix(&held, &cursor, static_cast<std::int64_t>(captured.size())) == decoded);
    RequireCapturedCommon(*held, captured);

    const std::size_t before = allocations.size();
    const LibreSsl3SslSession snapshot = *held;
    const Bytes broken = Sequence(Join({TimedPrefix(), Tlv(0xa3, FixtureCertificate()), Tlv(0xa4, Tlv(0x02, Bytes{0x01}))}));
    cursor = broken.data();
    Require(d2i_SSL_SESSION_nid_postfix(&held, &cursor, static_cast<std::int64_t>(broken.size())) == nullptr);
    Require(cursor == broken.data());
    Require(held == decoded);
    Require(allocations.size() == before);
    Require(std::memcmp(held, &snapshot, sizeof(snapshot)) == 0);
    FreeSession(held);
    Require(allocations.empty());
}

struct CachedEncoding {
    const unsigned char* bytes;
    std::int64_t length;
    std::int32_t modified;
    std::int32_t padding;
};

static_assert(sizeof(CachedEncoding) == sizeof(LibreSsl3CertificateInfo::encoding));

void TestPeerCertificate() {
    const Bytes certificateContent{0x02, 0x01, 0x05};
    const Bytes certificate = Sequence(certificateContent);
    LibreSsl3CertificateInfo info{};
    const CachedEncoding encoding{certificateContent.data(), static_cast<std::int64_t>(certificateContent.size()), 0, 0};
    std::memcpy(info.encoding, &encoding, sizeof(encoding));
    LibreSsl3Certificate stored{};
    stored.certInfo = &info;

    LibreSsl3SslSession session = MinimalSession();
    session.peerCert = &stored;
    const Bytes expected = Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x13, 0x01}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa3, certificate),
        Tlv(0xa4, Tlv(0x04, Bytes{})),
    }));
    Require(Encode(session) == expected);
    RequireCertificateRejected(expected);
}

void TestOptionalDefaults() {
    const Bytes minimal = MinimalEncoding();
    const auto before = static_cast<std::int64_t>(std::time(nullptr));
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* session = Decode(minimal, cursor);
    Require(session != nullptr);
    Require(cursor == minimal.data() + minimal.size());
    Require(session->sslVersion == Tls12Version);
    Require(session->cipherValue == MinimalCipher);
    Require(session->masterKeyLength == 0);
    Require(session->sessionIdLength == 0);
    Require(session->sidCtxLength == 0);
    Require(session->verifyResult == 0);
    Require(session->timeout == DefaultTimeout);
    Require(session->time >= before);
    Require(session->time <= static_cast<std::int64_t>(std::time(nullptr)));
    Require(session->references == 1);
    Require(session->peerCertType == 0);
    Require(session->peerCert == nullptr);
    Require(session->tlsextHostname == nullptr);
    Require(session->tlsextTick == nullptr);
    Require(session->tlsextTicklen == 0);
    Require(session->tlsextTickLifetimeHint == 0);
    free_nid_postfix(session);
    Require(allocations.empty());

    const Bytes zeroFields = Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa1, Integer(0)),
        Tlv(0xa2, Integer(0)),
        Tlv(0xa4, Tlv(0x04, Bytes{})),
        Tlv(0xa5, Integer(0)),
    }));
    session = Decode(zeroFields, cursor);
    Require(session != nullptr);
    Require(session->timeout == DefaultTimeout);
    Require(session->time >= before);
    Require(session->verifyResult == 0);
    free_nid_postfix(session);
    Require(allocations.empty());

    const Bytes zeroLifetime = Sequence(Join({
        MinimalContent(),
        Tlv(0xa9, Integer(0)),
    }));
    session = Decode(zeroLifetime, cursor);
    Require(session != nullptr);
    Require(cursor == zeroLifetime.data() + zeroLifetime.size());
    Require(session->tlsextTickLifetimeHint == 0);
    free_nid_postfix(session);
    Require(allocations.empty());
}

void TestTrailingData() {
    const Bytes der = Sequence(Join({
        MinimalContent(),
        Bytes{0x05, 0x00},
    }));
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* session = Decode(der, cursor);
    Require(session != nullptr);
    Require(cursor == der.data() + der.size());
    Require(session->sslVersion == Tls12Version);
    free_nid_postfix(session);
    Require(allocations.empty());

    Bytes padded = der;
    padded.insert(padded.end(), {0xcc, 0xcc, 0xcc});
    cursor = nullptr;
    session = Decode(padded, cursor);
    Require(session != nullptr);
    Require(cursor == padded.data() + der.size());
    free_nid_postfix(session);
    Require(allocations.empty());
}

void TestTruncatedInput() {
    const Bytes der = ExpectedFullEncoding();
    for (std::size_t length = 0; length < der.size(); ++length) {
        DrainErrors();
        const unsigned char* cursor = der.data();
        LibreSsl3SslSession* session =
            d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(length));
        Require(session == nullptr);
        Require(cursor == der.data());
        Require(ERR_get_error_nid_postfix() == 0);
        Require(allocations.empty());
    }
}

void TestMalformed() {
    RequireRejected(Tlv(0x31, MinimalContent()));
    RequireRejected(Sequence(Join({
        Tlv(0x04, Bytes{0x01}),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa4, Tlv(0x04, Bytes{})),
    })));

    Bytes overlongOuter = MinimalEncoding();
    overlongOuter[1] = 0x14;
    RequireRejected(overlongOuter);

    RequireRejected(Bytes{0x30, 0x80, 0x00, 0x00});
    RequireRejected(Bytes{0x30, 0x84, 0x00, 0x00, 0x00, 0x00});
    RequireRejected(Bytes{0x30, 0x82, 0x00, 0x80});
    RequireRejected(Bytes{0x30});
    RequireRejected(Bytes{0x1f, 0x00});

    RequireRejected(Sequence(Join({
        Integer(2),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Tlv(0x02, Bytes{0x00, 0x01}),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Tlv(0x02, Bytes{0x81}),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Tlv(0x02, Bytes{}),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(0x80000000u),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));

    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Range(0x00, 33)),
        Tlv(0x04, Bytes{}),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Range(0x00, 49)),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa4, Tlv(0x04, Range(0x00, 33))),
    })));

    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa1, Tlv(0x04, Bytes{0x01})),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa4, Tlv(0x02, Bytes{0x01})),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa4, Join({Tlv(0x04, Bytes{}), Bytes{0x05, 0x00}})),
    })));
    RequireRejected(Sequence(Join({
        Integer(1),
        Integer(Tls12Version),
        Tlv(0x04, Bytes{0x00, 0x00}),
        Tlv(0x04, Bytes{}),
        Tlv(0x04, Bytes{}),
        Tlv(0xa1, Tlv(0x02, Bytes{0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00})),
    })));
}

void RequireEncodeRejected(LibreSsl3SslSession& session, std::source_location location = std::source_location::current()) {
    DrainErrors();
    Require(i2d_SSL_SESSION_nid_postfix(&session, nullptr) == -1, location);
    unsigned char* untouched = nullptr;
    Require(i2d_SSL_SESSION_nid_postfix(&session, &untouched) == -1, location);
    Require(untouched == nullptr, location);
    Require(allocations.empty(), location);
    DrainErrors();
}

void TestArgumentErrors() {
    DrainErrors();
    Require(i2d_SSL_SESSION_nid_postfix(nullptr, nullptr) == 0);
    unsigned char* untouched = reinterpret_cast<unsigned char*>(0x10);
    Require(i2d_SSL_SESSION_nid_postfix(nullptr, &untouched) == 0);
    Require(untouched == reinterpret_cast<unsigned char*>(0x10));
    Require(ERR_get_error_nid_postfix() == 0);

    LibreSsl3SslSession session = MinimalSession();
    session.sslVersion = -1;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.time = -1;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.timeout = -1;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.verifyResult = -1;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.sessionIdLength = 33;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.masterKeyLength = 49;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.sidCtxLength = 33;
    RequireEncodeRejected(session);
    session = MinimalSession();
    session.sslVersion = 0x7fffffff;
    Require(i2d_SSL_SESSION_nid_postfix(&session, nullptr) > 0);

    const Bytes der = MinimalEncoding();
    DrainErrors();
    const unsigned char* cursor = der.data();
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, nullptr, 4) == nullptr);
    RequireQueue({102});
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, -1) == nullptr);
    RequireQueue({102});
    Require(cursor == der.data());
    const unsigned char* nullInput = nullptr;
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &nullInput, 4) == nullptr);
    RequireQueue({102});
    Require(allocations.empty());
}

class ReadOnlyPage {
public:
    template <typename Value>
    explicit ReadOnlyPage(const Value& value) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        page = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(page != nullptr);
#else
        bytes = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        page = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED);
#endif
        std::memcpy(page, &value, sizeof(value));
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(page, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(page, bytes, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, bytes);
#endif
    }

    template <typename Value>
    Value* As() const {
        return static_cast<Value*>(page);
    }

private:
    void* page = nullptr;
    std::size_t bytes = 0;
};

void TestGuestFaults() {
    DrainErrors();
    RequireFault([&] { i2d_SSL_SESSION_nid_postfix(reinterpret_cast<LibreSsl3SslSession*>(0x10), nullptr); });
    LibreSsl3SslSession session = MinimalSession();
    RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, reinterpret_cast<unsigned char**>(0x10)); });
    unsigned char* unwritable = reinterpret_cast<unsigned char*>(0x10);
    RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, &unwritable); });
    Require(unwritable == reinterpret_cast<unsigned char*>(0x10));
    Require(allocations.empty());
    {
        const ReadOnlyPage output(static_cast<unsigned char*>(nullptr));
        RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, output.As<unsigned char*>()); });
        Require(*output.As<unsigned char*>() == nullptr);
        Require(allocations.empty());
    }
    {
        const int length = i2d_SSL_SESSION_nid_postfix(&session, nullptr);
        Require(length > 0);
        Bytes buffer(static_cast<std::size_t>(length));
        const ReadOnlyPage output(buffer.data());
        RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, output.As<unsigned char*>()); });
        Require(*output.As<unsigned char*>() == buffer.data());
        Require(allocations.empty());
    }

    LibreSsl3SslSession unreadableHostname = MinimalSession();
    unreadableHostname.tlsextHostname = reinterpret_cast<char*>(0x10);
    RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&unreadableHostname, nullptr); });
    LibreSsl3SslSession unreadableTicket = MinimalSession();
    unreadableTicket.tlsextTick = reinterpret_cast<unsigned char*>(0x10);
    unreadableTicket.tlsextTicklen = 4;
    RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&unreadableTicket, nullptr); });
    Require(allocations.empty());

    const Bytes captured = CapturedTls12Session();
    const auto decodeInto = [&](LibreSsl3SslSession** output, const unsigned char** input) {
        d2i_SSL_SESSION_nid_postfix(output, input, static_cast<std::int64_t>(captured.size()));
    };
    LibreSsl3SslSession* unreadable = reinterpret_cast<LibreSsl3SslSession*>(0x10);
    const unsigned char* cursor = captured.data();
    RequireFault([&] { decodeInto(&unreadable, &cursor); });
    Require(cursor == captured.data());
    Require(allocations.empty());
    {
        const ReadOnlyPage existing(MinimalSession());
        LibreSsl3SslSession* slot = existing.As<LibreSsl3SslSession>();
        RequireFault([&] { decodeInto(&slot, &cursor); });
        Require(cursor == captured.data());
        Require(existing.As<LibreSsl3SslSession>()->cipherValue == MinimalCipher);
        Require(allocations.empty());
    }
    {
        const ReadOnlyPage input(captured.data());
        RequireFault([&] { decodeInto(nullptr, input.As<const unsigned char*>()); });
        Require(*input.As<const unsigned char*>() == captured.data());
        Require(allocations.empty());
    }
    {
        const ReadOnlyPage output(static_cast<LibreSsl3SslSession*>(nullptr));
        RequireFault([&] { decodeInto(output.As<LibreSsl3SslSession*>(), &cursor); });
        Require(*output.As<LibreSsl3SslSession*>() == nullptr);
        Require(allocations.empty());
    }
    DrainErrors();
}

void TestFieldAllocationFailures() {
    const Bytes hostname = TimedEncoding({false, true, false, false});
    DrainErrors();
    allocationsUntilFailure = 0;
    const unsigned char* cursor = hostname.data();
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(hostname.size())) == nullptr);
    Require(cursor == hostname.data());
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());

    const Bytes ticket = TimedEncoding({false, true, false, true});
    allocationsUntilFailure = 1;
    cursor = ticket.data();
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(ticket.size())) == nullptr);
    Require(cursor == ticket.data());
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());

    const Bytes captured = CapturedTls12Session();
    for (int failure = 0;; ++failure) {
        DrainErrors();
        allocationsUntilFailure = failure;
        cursor = captured.data();
        LibreSsl3SslSession* session =
            d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(captured.size()));
        const bool exhausted = allocationsUntilFailure != -1;
        allocationsUntilFailure = -1;
        if (session) {
            Require(exhausted);
            Require(cursor == captured.data() + captured.size());
            FreeSession(session);
            Require(allocations.empty());
            break;
        }
        Require(!exhausted);
        Require(cursor == captured.data());
        Require(allocations.empty());
    }
    DrainErrors();
}

void TestAllocationFailures() {
    LibreSsl3SslSession session = FullSession();
    allocationsUntilFailure = 0;
    Require(i2d_SSL_SESSION_nid_postfix(&session, nullptr) > 0);
    unsigned char* allocated = nullptr;
    Require(i2d_SSL_SESSION_nid_postfix(&session, &allocated) == -1);
    Require(allocated == nullptr);
    Require(allocations.empty());

    const Bytes der = ExpectedFullEncoding();
    DrainErrors();
    allocationsUntilFailure = 0;
    const unsigned char* cursor = der.data();
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size())) == nullptr);
    Require(cursor == der.data());
    RequireQueue({65});
    Require(allocations.empty());
}

void TestCipherValue() {
    DrainErrors();
    LibreSsl3SslSession unset = MinimalSession();
    unset.cipherValue = 0;
    Require(i2d_SSL_SESSION_nid_postfix(&unset, nullptr) == 0);
    unsigned char* untouched = nullptr;
    Require(i2d_SSL_SESSION_nid_postfix(&unset, &untouched) == 0);
    Require(untouched == nullptr);
    std::array<unsigned char, 32> buffer{};
    buffer.fill(0xcc);
    unsigned char* writePointer = buffer.data();
    Require(i2d_SSL_SESSION_nid_postfix(&unset, &writePointer) == 0);
    Require(writePointer == buffer.data());
    Require(std::all_of(buffer.begin(), buffer.end(), [](unsigned char byte) { return byte == 0xcc; }));
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());

    for (const std::uint16_t value : std::initializer_list<std::uint16_t>{0x0001, 0x00ff, 0x0100, 0x1303, 0xc02f, 0xff00, 0xffff}) {
        LibreSsl3SslSession session = MinimalSession();
        session.cipherValue = value;
        const Bytes encoded = Encode(session);
        const Bytes suite = Tlv(0x04, Bytes{static_cast<unsigned char>(value >> 8), static_cast<unsigned char>(value)});
        Require(encoded.size() == MinimalEncoding().size());
        Require(std::equal(suite.begin(), suite.end(), encoded.begin() + 9));
        const unsigned char* cursor = nullptr;
        LibreSsl3SslSession* decoded = Decode(encoded, cursor);
        Require(decoded != nullptr);
        Require(cursor == encoded.data() + encoded.size());
        Require(decoded->cipherValue == value);
        const Bytes again = Encode(*decoded);
        Require(again.size() > 9 + suite.size());
        Require(std::equal(suite.begin(), suite.end(), again.begin() + 9));
        free_nid_postfix(decoded);
        Require(allocations.empty());
    }

    const Bytes zeroSuite = Sequence(MinimalContent());
    const unsigned char* cursor = nullptr;
    LibreSsl3SslSession* decoded = Decode(zeroSuite, cursor);
    Require(decoded != nullptr);
    Require(decoded->cipherValue == 0);
    Require(i2d_SSL_SESSION_nid_postfix(decoded, nullptr) == 0);
    free_nid_postfix(decoded);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());
}

void TestExactBytesNegativeControl() {
    LibreSsl3SslSession session = MinimalSession();
    const Bytes expected = MinimalEncoding();
    Require(Encode(session) == expected);

    LibreSsl3SslSession keyed = MinimalSession();
    keyed.masterKeyLength = 4;
    keyed.masterKey[0] = 0x11;
    keyed.masterKey[1] = 0x22;
    keyed.masterKey[2] = 0x33;
    keyed.masterKey[3] = 0x44;
    const Bytes encodedKeyed = Encode(keyed);
    const Bytes keyElement {0x04, 0x04, 0x11, 0x22, 0x33, 0x44};
    Bytes corrupted = encodedKeyed;
    auto at = std::search(corrupted.begin(), corrupted.end(), keyElement.begin(), keyElement.end());
    Require(at != corrupted.end());
    *(at + 5) ^= 0x01;
    const unsigned char* cursor = corrupted.data();
    auto* decoded = d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(corrupted.size()));
    Require(decoded != nullptr);
    Require(decoded->masterKeyLength == 4);
    Require(decoded->masterKey[3] == 0x45);
    Require(std::memcmp(decoded->masterKey, keyed.masterKey, 3) == 0);
    free_nid_postfix(decoded);

    Bytes shortened = expected;
    shortened[1] = static_cast<unsigned char>(shortened[1] - 1);
    const unsigned char* shortCursor = shortened.data();
    Require(d2i_SSL_SESSION_nid_postfix(nullptr, &shortCursor,
        static_cast<std::int64_t>(shortened.size())) == nullptr);
    DrainErrors();
}

}

int main() {
    std::array<void*, 10> api{};
    api[0] = reinterpret_cast<void*>(Allocate_nid_no_patch);
    api[1] = reinterpret_cast<void*>(Free_nid_no_patch);
    api[2] = reinterpret_cast<void*>(Callocate_nid_no_patch);
    api[3] = reinterpret_cast<void*>(Reallocate_nid_no_patch);
    api[4] = reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch);
    api[5] = reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch);
    api[6] = reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch);
    ApplicationHeapRegister_nid_no_patch(api.data());
    DrainErrors();
    TestMinimalExactBytes();
    TestIntegerBoundaries();
    TestFullRoundTrip();
    TestTwoCallConvention();
    TestDecodeIntoExisting();
    TestPeerCertificate();
    TestCapturedSessions();
    TestSessionFree();
    TestFieldRoundTrips();
    TestLibreSslFieldRules();
    TestPeerCertificateFailures();
    TestOptionalDefaults();
    TestTrailingData();
    TestTruncatedInput();
    TestMalformed();
    TestArgumentErrors();
    TestGuestFaults();
    TestAllocationFailures();
    TestFieldAllocationFailures();
    TestCipherValue();
    TestExactBytesNegativeControl();
    Require(allocations.empty());
    std::puts("libSceLibreSsl3 SSL_SESSION DER tests passed");
}

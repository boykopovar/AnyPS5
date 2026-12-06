#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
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

std::unordered_map<void*, std::size_t> allocations;
int allocationsUntilFailure = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 SSL_SESSION DER check failed at line %u\n", location.line());
    std::abort();
}

template <typename Callable>
void RequireNotImplemented(Callable call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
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
    Require(Encode(*decoded) == expected);
    free_nid_postfix(decoded);
    Require(allocations.empty());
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
    LibreSsl3SslSession existing{};
    existing.references = 7;
    existing.peerCertType = 4;
    existing.peerCert = reinterpret_cast<void*>(0x1234);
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
    Require(allocations.empty());

    LibreSsl3SslSession* empty = nullptr;
    cursor = der.data();
    decoded = d2i_SSL_SESSION_nid_postfix(&empty, &cursor, static_cast<std::int64_t>(der.size()));
    Require(decoded != nullptr);
    Require(empty == decoded);
    Require(decoded->references == 1);
    free_nid_postfix(decoded);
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

    DrainErrors();
    const unsigned char* cursor = expected.data();
    RequireNotImplemented([&] {
        d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(expected.size()));
    });
    Require(cursor == expected.data());
    Require(allocations.empty());
    DrainErrors();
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

void TestUnrepresentableFields() {
    const Bytes hostname = Sequence(Join({
        MinimalContent(),
        Tlv(0xa6, Tlv(0x04, Bytes{'a', 'b'})),
    }));
    const Bytes lifetime = Sequence(Join({MinimalContent(), Tlv(0xa9, Integer(5))}));
    const Bytes ticket = Sequence(Join({MinimalContent(), Tlv(0xaa, Tlv(0x04, Bytes{0x01}))}));
    for (const Bytes& der : {hostname, lifetime, ticket}) {
        DrainErrors();
        const unsigned char* cursor = der.data();
        RequireNotImplemented([&] {
            d2i_SSL_SESSION_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
        });
        Require(cursor == der.data());
        Require(allocations.empty());
        DrainErrors();
    }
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

class ReadOnlyPointer {
public:
    explicit ReadOnlyPointer(unsigned char* value) {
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
        *static_cast<unsigned char**>(page) = value;
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(page, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(page, bytes, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPointer() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, bytes);
#endif
    }

    unsigned char** Get() const { return static_cast<unsigned char**>(page); }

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
        const ReadOnlyPointer output(nullptr);
        RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, output.Get()); });
        Require(*output.Get() == nullptr);
        Require(allocations.empty());
    }
    {
        const int length = i2d_SSL_SESSION_nid_postfix(&session, nullptr);
        Require(length > 0);
        Bytes buffer(static_cast<std::size_t>(length));
        const ReadOnlyPointer output(buffer.data());
        RequireFault([&] { i2d_SSL_SESSION_nid_postfix(&session, output.Get()); });
        Require(*output.Get() == buffer.data());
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
    TestOptionalDefaults();
    TestTrailingData();
    TestTruncatedInput();
    TestMalformed();
    TestUnrepresentableFields();
    TestArgumentErrors();
    TestGuestFaults();
    TestAllocationFailures();
    TestCipherValue();
    TestExactBytesNegativeControl();
    Require(allocations.empty());
    std::puts("libSceLibreSsl3 SSL_SESSION DER tests passed");
}

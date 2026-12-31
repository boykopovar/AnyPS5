#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint64_t TooLarge = 0x0DFFF0DF;
constexpr std::uint64_t TooSmall = 0x0DFFF0E0;
constexpr std::uint64_t WrongIntegerType = 0x0DFFF0E1;

void Require(bool condition, const char* message, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "line %u: %s\n", location.line(), message);
    std::abort();
}

class ReadOnlyPage {
public:
    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr, "read-only page allocation failed");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "page size query failed");
        bytes = static_cast<std::size_t>(page);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != nullptr && data != MAP_FAILED, "read-only page allocation failed");
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }

    template <typename T>
    T* Set(const T& value) {
        Require(sizeof(value) <= bytes, "read-only page too small");
        std::memcpy(data, &value, sizeof(value));
        return static_cast<T*>(data);
    }

    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0, "read-only page protection failed");
#else
        Require(mprotect(data, bytes, PROT_READ) == 0, "read-only page protection failed");
#endif
    }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

class FencedPage {
public:
    FencedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "fenced page allocation failed");
        DWORD previous{};
        Require(VirtualProtect(data + bytes, bytes, PAGE_NOACCESS, &previous) != 0, "fence protection failed");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "page size query failed");
        bytes = static_cast<std::size_t>(page);
        void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "fenced page allocation failed");
        data = static_cast<unsigned char*>(mapped);
        Require(mprotect(data + bytes, bytes, PROT_NONE) == 0, "fence protection failed");
#endif
    }

    ~FencedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes * 2);
#endif
    }

    unsigned char* data = nullptr;
    std::size_t bytes = 0;
};

template <typename TCall>
void Rejects(TCall call, const char* message, std::source_location location = std::source_location::current()) {
    errno = EINVAL;
    bool threw = false;
    try {
        call();
    } catch (const std::overflow_error&) {
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && errno == EINVAL, message, location);
}

template<class TObject>
struct Guarded {
    std::array<std::uint64_t, 2> before;
    TObject object;
    std::array<std::uint64_t, 2> after;
};

template<class TObject>
std::array<unsigned char, sizeof(Guarded<TObject>)> Bytes(const Guarded<TObject>& guarded) {
    std::array<unsigned char, sizeof(Guarded<TObject>)> bytes;
    std::memcpy(bytes.data(), &guarded, sizeof(guarded));
    return bytes;
}

template<class TObject>
bool Same(const Guarded<TObject>& guarded, const std::array<unsigned char, sizeof(Guarded<TObject>)>& expected) {
    return std::memcmp(&guarded, expected.data(), sizeof(guarded)) == 0;
}

template<class TObject, class TRetain>
void CheckRetain(TRetain retain, std::size_t referenceOffset) {
    const std::size_t offset = offsetof(Guarded<TObject>, object) + referenceOffset;
    Guarded<TObject> guarded;
    for (std::int32_t initial : {-2, 0, 1, 37, std::numeric_limits<std::int32_t>::max() - 1}) {
        std::memset(&guarded, 0xA5, sizeof(guarded));
        guarded.object.references = initial;
        auto expected = Bytes(guarded);
        const std::int32_t next = initial + 1;
        std::memcpy(expected.data() + offset, &next, sizeof(next));
        Require(retain(&guarded.object) == (next > 1), "retain return value");
        Require(Same(guarded, expected), "retain changed bytes outside the reference count");
    }
    Rejects([&] { retain(reinterpret_cast<TObject*>(0x10)); }, "retain of an unmapped object did not reject");
    {
        TObject value;
        std::memset(&value, 0x6B, sizeof(value));
        value.references = 3;
        ReadOnlyPage page;
        TObject* readOnly = page.Set(value);
        page.Protect();
        Rejects([&] { retain(readOnly); }, "retain of a read-only object did not reject");
        Require(std::memcmp(readOnly, &value, sizeof(value)) == 0, "rejected retain changed a read-only object");
    }
    errno = EINVAL;
    guarded.object.references = 5;
    Require(retain(&guarded.object) == 1 && guarded.object.references == 6 && errno == EINVAL, "retain changed errno");
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.references = 1;
    auto expected = Bytes(guarded);
    std::atomic<bool> start = false;
    std::array<std::thread, 4> threads;
    for (auto& thread : threads) {
        thread = std::thread([&] {
            while (!start.load())
                std::this_thread::yield();
            for (int index = 0; index < 1000; ++index)
                Require(retain(&guarded.object) == 1, "concurrent retain");
        });
    }
    start = true;
    for (auto& thread : threads)
        thread.join();
    const std::int32_t finalCount = 4001;
    std::memcpy(expected.data() + offset, &finalCount, sizeof(finalCount));
    Require(Same(guarded, expected), "concurrent count or adjacent bytes changed");
}

void CheckVersionName() {
    const std::array<std::pair<std::int32_t, const char*>, 10> cases = {{{0x0301, "TLSv1"},
                                                                         {0x0302, "TLSv1.1"},
                                                                         {0x0303, "TLSv1.2"},
                                                                         {0x0304, "TLSv1.3"},
                                                                         {0xFEFF, "DTLSv1"},
                                                                         {0xFEFD, "DTLSv1.2"},
                                                                         {0x0300, "unknown"},
                                                                         {0x0305, "unknown"},
                                                                         {0xFEFE, "unknown"},
                                                                         {0, "unknown"}}};
    for (const auto& [version, name] : cases) {
        Guarded<LibreSsl3Ssl> guarded;
        std::memset(&guarded, 0x5A, sizeof(guarded));
        guarded.object.version = version;
        const auto expected = Bytes(guarded);
        Require(std::strcmp(SSL_get_version_nid_postfix(&guarded.object), name) == 0, "version name");
        Require(Same(guarded, expected), "version name changed the connection");
    }
    bool threw = false;
    try {
        SSL_get_version_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null connection");
}

void APS5_VABI InfoLine(const LibreSsl3Ssl*, int, int) {}

void CheckInfoCallback() {
    Guarded<LibreSsl3Ssl> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = TLS_method_nid_postfix();
    auto expected = Bytes(guarded);
    const auto offset = offsetof(Guarded<LibreSsl3Ssl>, object) + 312;
    const LibreSsl3InfoCallback callback = InfoLine;
    SSL_set_info_callback_nid_postfix(&guarded.object, callback);
    std::memcpy(expected.data() + offset, &callback, sizeof(callback));
    Require(Same(guarded, expected), "callback stored outside offset 312");
    SSL_set_info_callback_nid_postfix(&guarded.object, nullptr);
    std::memset(expected.data() + offset, 0, sizeof(callback));
    Require(Same(guarded, expected), "null callback did not clear offset 312");
    bool threw = false;
    try {
        SSL_set_info_callback_nid_postfix(nullptr, callback);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null SSL");
}

void CheckAlpnProtos() {
    Guarded<LibreSsl3Ssl> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = TLS_method_nid_postfix();
    guarded.object.alpnClientProtoList = nullptr;
    guarded.object.alpnClientProtoListLength = 0;
    const auto start = Bytes(guarded);
    const auto offset = offsetof(Guarded<LibreSsl3Ssl>, object) + 264;
    const auto Stored = [&](const std::uint8_t* list, std::uint64_t length) {
        auto expected = start;
        const auto* pointer = guarded.object.alpnClientProtoList;
        std::memcpy(expected.data() + offset, &pointer, sizeof(pointer));
        std::memcpy(expected.data() + offset + 8, &length, sizeof(length));
        return Same(guarded, expected) && guarded.object.alpnClientProtoListLength == length &&
               (length == 0 ? pointer == nullptr : pointer != list && std::memcmp(pointer, list, length) == 0);
    };
    const std::uint8_t both[] = {2, 'h', '2', 8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, both, sizeof(both)) == 0, "valid list");
    Require(Stored(both, sizeof(both)), "valid list not copied to offsets 264 and 272");
    const std::uint8_t one[] = {2, 'h', '2'};
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, one, sizeof(one)) == 0, "replacement list");
    Require(Stored(one, sizeof(one)), "replacement list not copied");
    const std::uint8_t truncated[] = {3, 'h', '2'};
    const std::uint8_t empty[] = {2, 'h', '2', 0};
    const std::uint8_t trailing[] = {2, 'h', '2', 4, 'h'};
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, truncated, sizeof(truncated)) == 1, "truncated name");
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, empty, sizeof(empty)) == 1, "empty name");
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, trailing, sizeof(trailing)) == 1, "truncated last name");
    Require(Stored(one, sizeof(one)), "malformed list changed the SSL");
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, one, 0) == 0, "zero length");
    Require(Stored(nullptr, 0), "zero length did not clear the list");
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, both, sizeof(both)) == 0, "valid list again");
    Require(SSL_set_alpn_protos_nid_postfix(&guarded.object, nullptr, sizeof(both)) == 0, "null list");
    Require(Stored(nullptr, 0), "null list did not clear the list");
    bool threw = false;
    try {
        SSL_set_alpn_protos_nid_postfix(nullptr, one, sizeof(one));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null SSL");
}

void CheckQuic() {
    Guarded<LibreSsl3Ssl> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = TLS_method_nid_postfix();
    guarded.object.quicMethod = nullptr;
    guarded.object.quicTransportParams = nullptr;
    guarded.object.quicTransportParamsLength = 0;
    Require(SSL_is_quic_nid_postfix(&guarded.object) == 0, "SSL without a QUIC method");
    const int method = 0;
    guarded.object.quicMethod = &method;
    Require(SSL_is_quic_nid_postfix(&guarded.object) == 1, "SSL with a QUIC method");
    const auto start = Bytes(guarded);
    const auto offset = offsetof(Guarded<LibreSsl3Ssl>, object) + 280;
    const auto Stored = [&](const std::uint8_t* params, std::uint64_t length) {
        auto expected = start;
        const auto* pointer = guarded.object.quicTransportParams;
        std::memcpy(expected.data() + offset, &pointer, sizeof(pointer));
        std::memcpy(expected.data() + offset + 8, &length, sizeof(length));
        return Same(guarded, expected) && guarded.object.quicTransportParamsLength == length && pointer != nullptr &&
               pointer != params && (length == 0 || std::memcmp(pointer, params, length) == 0);
    };
    const std::uint8_t first[] = {0x01, 0x04, 0x80, 0x00, 0x75, 0x30};
    Require(SSL_set_quic_transport_params_nid_postfix(&guarded.object, first, sizeof(first)) == 1, "parameters");
    Require(Stored(first, sizeof(first)), "parameters not copied to offsets 280 and 288");
    const std::uint8_t second[] = {0x04, 0x01, 0x10};
    Require(SSL_set_quic_transport_params_nid_postfix(&guarded.object, second, sizeof(second)) == 1, "replacement");
    Require(Stored(second, sizeof(second)), "replacement not copied");
    Require(SSL_set_quic_transport_params_nid_postfix(&guarded.object, nullptr, 0) == 1, "empty parameters");
    Require(Stored(nullptr, 0), "empty parameters not stored as a zero-length allocation");
    Require(SSL_set_quic_transport_params_nid_postfix(&guarded.object, first, sizeof(first)) == 1, "parameters again");
    const auto before = Bytes(guarded);
    bool threw = false;
    try {
        SSL_set_quic_transport_params_nid_postfix(&guarded.object, nullptr, 1);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && Same(guarded, before), "null parameters with a length");
    threw = false;
    try {
        SSL_set_quic_transport_params_nid_postfix(nullptr, first, sizeof(first));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null SSL for SSL_set_quic_transport_params");
    threw = false;
    try {
        SSL_is_quic_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null SSL for SSL_is_quic");
    free_nid_postfix(guarded.object.quicTransportParams);
}

struct Versions {
    std::uint16_t minTls;
    std::uint16_t maxTls;
    std::uint16_t minProto;
    std::uint16_t maxProto;
};

template<class TSet>
void CheckBound(TSet set, const LibreSsl3SslMethod& method, Versions initial, std::uint16_t version, int result,
                Versions final, const char* message, std::source_location location = std::source_location::current()) {
    Guarded<LibreSsl3SslCtx> guarded;
    std::memset(&guarded, 0xA5, sizeof(guarded));
    guarded.object.method = &method;
    guarded.object.minTlsVersion = initial.minTls;
    guarded.object.maxTlsVersion = initial.maxTls;
    guarded.object.minProtoVersion = initial.minProto;
    guarded.object.maxProtoVersion = initial.maxProto;
    auto expected = Bytes(guarded);
    const std::array<std::uint16_t, 4> fields = {final.minTls, final.maxTls, final.minProto, final.maxProto};
    std::memcpy(expected.data() + offsetof(Guarded<LibreSsl3SslCtx>, object) + 128, fields.data(), sizeof(fields));
    Require(set(&guarded.object, version) == result, message, location);
    Require(Same(guarded, expected), message, location);
}

void CheckVersionBounds() {
    const auto setMin = SSL_CTX_set_min_proto_version_nid_postfix;
    const auto setMax = SSL_CTX_set_max_proto_version_nid_postfix;
    const LibreSsl3SslMethod tls{0, 0, 0x0304, 0x0301, 0x0304};
    const Versions full{0x0301, 0x0304, 0, 0};
    CheckBound(setMin, tls, {0x0302, 0x0304, 0x0302, 0}, 0, 1, full, "TLS minimum 0 resets to the method minimum");
    CheckBound(setMax, tls, {0x0301, 0x0302, 0, 0x0302}, 0, 1, full, "TLS maximum 0 resets to the method maximum");
    CheckBound(setMin, tls, full, 0x0303, 1, {0x0303, 0x0304, 0x0303, 0}, "TLS minimum 1.2");
    CheckBound(setMin, tls, full, 0x0304, 1, {0x0304, 0x0304, 0x0304, 0}, "TLS minimum equal to the maximum");
    CheckBound(setMin, tls, full, 0x0300, 1, {0x0301, 0x0304, 0x0301, 0}, "TLS minimum raised to the method minimum");
    CheckBound(setMin, tls, full, 0x0305, 0, full, "TLS minimum above the maximum");
    CheckBound(setMax, tls, full, 0x0303, 1, {0x0301, 0x0303, 0, 0x0303}, "TLS maximum 1.2");
    CheckBound(setMax, tls, full, 0x0301, 1, {0x0301, 0x0301, 0, 0x0301}, "TLS maximum equal to the minimum");
    CheckBound(setMax, tls, full, 0x0305, 1, {0x0301, 0x0304, 0, 0x0304}, "TLS maximum lowered to the method maximum");
    CheckBound(setMax, tls, full, 0x0300, 0, full, "TLS maximum below the minimum");
    for (std::uint16_t version : {0xFEFF, 0xFEFD}) {
        CheckBound(setMin, tls, full, version, 0, full, "DTLS minimum on a TLS method");
        CheckBound(setMax, tls, full, version, 1, {0x0301, 0x0304, 0, 0x0304}, "DTLS maximum on a TLS method");
    }

    const LibreSsl3SslMethod narrow{0, 0, 0x0303, 0x0301, 0x0303};
    CheckBound(setMin, narrow, {0x0301, 0x0304, 0, 0}, 0x0302, 1, {0x0302, 0x0304, 0x0302, 0},
               "clamping the stored maximum leaves it unchanged");
    const LibreSsl3SslMethod empty{0, 0, 0, 0, 0};
    CheckBound(setMax, empty, {0, 0, 0x0301, 0x0301}, 0x0303, 1, {0, 0, 0x0301, 0}, "a TLS bound of 0 is stored");

    const LibreSsl3SslMethod inverted{0, 0, 0x0303, 0x0303, 0x0302};
    CheckBound(setMin, inverted, {0x0302, 0x0303, 0, 0}, 0x0302, 0, {0x0302, 0x0303, 0, 0}, "inverted method range");
    CheckBound(setMax, inverted, {0x0302, 0x0303, 0, 0}, 0x0303, 0, {0x0302, 0x0303, 0, 0}, "inverted method range");
    CheckBound(setMin, tls, {0x0301, 0x0302, 0, 0x0304}, 0x0303, 0, {0x0301, 0x0302, 0, 0x0304},
               "minimum above the stored TLS maximum");
    CheckBound(setMax, tls, {0x0303, 0x0304, 0x0301, 0}, 0x0302, 0, {0x0303, 0x0304, 0x0301, 0},
               "maximum below the stored TLS minimum");
    CheckBound(setMin, narrow, {0x0301, 0x0304, 0, 0}, 0x0304, 0, {0x0301, 0x0304, 0, 0}, "range above the method");
    const LibreSsl3SslMethod upper{0, 0, 0x0304, 0x0302, 0x0304};
    CheckBound(setMax, upper, {0x0301, 0x0304, 0, 0}, 0x0301, 0, {0x0301, 0x0304, 0, 0}, "range below the method");

    const LibreSsl3SslMethod dtls{1, 0, 0xFEFD, 0x0302, 0x0303};
    const Versions dtlsFull{0x0302, 0x0303, 0, 0};
    CheckBound(setMin, dtls, dtlsFull, 0xFEFF, 1, {0x0302, 0x0303, 0xFEFF, 0}, "DTLS minimum 1.0");
    CheckBound(setMin, dtls, dtlsFull, 0xFEFD, 1, {0x0303, 0x0303, 0xFEFD, 0}, "DTLS minimum 1.2");
    CheckBound(setMax, dtls, dtlsFull, 0xFEFD, 1, {0x0302, 0x0303, 0, 0xFEFD}, "DTLS maximum 1.2");
    CheckBound(setMax, dtls, dtlsFull, 0xFEFF, 1, {0x0302, 0x0302, 0, 0xFEFF}, "DTLS maximum 1.0");
    CheckBound(setMin, dtls, {0x0303, 0x0303, 0xFEFD, 0}, 0, 1, dtlsFull, "DTLS minimum 0");
    CheckBound(setMax, dtls, {0x0302, 0x0302, 0, 0xFEFF}, 0, 1, dtlsFull, "DTLS maximum 0");
    for (std::uint16_t version : {0x0302, 0x0303, 0xFEFE, 0xFEFC, 0x0100}) {
        CheckBound(setMin, dtls, dtlsFull, version, 0, dtlsFull, "DTLS minimum outside the DTLS versions");
        CheckBound(setMax, dtls, dtlsFull, version, 0, dtlsFull, "DTLS maximum outside the DTLS versions");
    }
    CheckBound(setMin, dtls, {0x0302, 0x0302, 0, 0}, 0xFEFD, 0, {0x0302, 0x0302, 0, 0},
               "DTLS minimum above the maximum");
    const LibreSsl3SslMethod anyDtls{-1, 0, 0xFEFD, 0x0302, 0x0303};
    CheckBound(setMin, anyDtls, dtlsFull, 0xFEFF, 1, {0x0302, 0x0303, 0xFEFF, 0}, "nonzero dtls flag");
    CheckBound(setMin, anyDtls, dtlsFull, 0x0302, 0, dtlsFull, "nonzero dtls flag rejects TLS versions");
    const LibreSsl3SslMethod dtlsTls10{1, 0, 0, 0x0301, 0x0301};
    CheckBound(setMax, dtlsTls10, {0x0301, 0x0301, 0, 0}, 0xFEFF, 0, {0x0301, 0x0301, 0, 0},
               "clamped maximum without a DTLS form");
    CheckBound(setMin, dtlsTls10, {0x0302, 0x0301, 0xFEFF, 0}, 0, 1, {0x0301, 0x0301, 0, 0},
               "DTLS minimum 0 is not converted");
    const LibreSsl3SslMethod dtlsTls13{1, 0, 0, 0x0304, 0x0304};
    CheckBound(setMin, dtlsTls13, {0x0304, 0x0304, 0, 0}, 0xFEFF, 0, {0x0304, 0x0304, 0, 0},
               "clamped minimum without a DTLS form");
}

void CheckContextTimeout() {
    Guarded<LibreSsl3SslCtx> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = TLS_method_nid_postfix();
    guarded.object.sessionTimeout = 7200;
    auto expected = Bytes(guarded);
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, 7200) == 7200, "same timeout");
    Require(Same(guarded, expected), "same timeout changed the context");
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, 300) == 7200, "previous timeout");
    Require(guarded.object.sessionTimeout == 300, "new timeout");
    guarded.object.sessionTimeout = 7200;
    Require(Same(guarded, expected), "timeout changed another field");
    const auto large = std::numeric_limits<std::int64_t>::max();
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, large) == 7200, "timeout before the 64-bit value");
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, -1) == large, "64-bit timeout");
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, 0) == -1, "negative timeout");
    Require(SSL_CTX_set_timeout_nid_postfix(&guarded.object, 0) == 0, "zero timeout");
    Require(SSL_CTX_set_timeout_nid_postfix(nullptr, 300) == 0, "null context");
}

void CheckForeignMethodContextTimeout() {
    LibreSslCtx parent{};
    parent.method = TLS_client_method_nid_postfix();
    parent.sessionTimeout = 7200;
    parent.references = 7;
    auto* child = reinterpret_cast<LibreSsl3SslCtx*>(&parent);
    Require(SSL_CTX_set_timeout_nid_postfix(child, 300) == 7200, "foreign method previous timeout");
    Require(parent.sessionTimeout == 300, "foreign method timeout write");
    Require(parent.references == 7, "foreign timeout changed references");
    Require(SSL_CTX_set_timeout_nid_postfix(child, 0) == 300, "foreign method zero timeout");
    Require(parent.sessionTimeout == 0, "foreign method zero timeout write");
    Require(parent.references == 7, "foreign zero timeout changed references");
}

void CheckContextVerifyMode() {
    Guarded<LibreSsl3SslCtx> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = TLS_method_nid_postfix();
    for (const std::int32_t mode : {0, 1, 3, 0x13, -1, std::numeric_limits<std::int32_t>::max(),
                                    std::numeric_limits<std::int32_t>::min()}) {
        guarded.object.verifyMode = mode;
        auto expected = Bytes(guarded);
        Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(&guarded.object) == mode, "verify mode");
        Require(Same(guarded, expected), "verify mode getter changed the context");
    }
    bool thrown = false;
    try {
        SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, "null context throws");
}

void CheckParentContextVerifyMode() {
    auto* context = static_cast<LibreSslCtx*>(SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix()));
    Require(context != nullptr, "parent context");
    auto* child = reinterpret_cast<LibreSsl3SslCtx*>(context);
    Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(child) == 0, "parent context starts without verification");
    SSL_CTX_set_verify_nid_postfix(context, 1, nullptr);
    Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(child) == 1, "parent context verify mode");
    SSL_CTX_set_verify_nid_postfix(context, 3, nullptr);
    Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(child) == 3, "parent context verify mode changed");
    SSL_CTX_free_nid_postfix(context);
}

void CheckForeignMethodContextVerifyMode() {
    LibreSslCtx parent{};
    parent.method = TLS_client_method_nid_postfix();
    std::memset(parent.sidCtx, 0x5A, sizeof(parent.sidCtx));
    auto* child = reinterpret_cast<LibreSsl3SslCtx*>(&parent);
    for (const int mode : {0, 1, 3, 0x13, -1, std::numeric_limits<int>::max(), std::numeric_limits<int>::min()}) {
        parent.verifyMode = mode;
        Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(child) == mode, "foreign method context verify mode");
        Require(SSL_CTX_get_verify_mode_nid_postfix(&parent) == mode, "module and parent getters agree");
    }
}

void CheckContextQuicMethod() {
    const LibreSsl3SslMethod tls{0, 0, 0x0303, 0x0301, 0x0304};
    const LibreSsl3SslMethod dtls{1, 0, 0xfefd, 0x0302, 0x0303};
    const int firstMethod = 1;
    const int secondMethod = 2;
    Guarded<LibreSsl3SslCtx> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    guarded.object.method = &tls;
    guarded.object.quicMethod = nullptr;
    auto expected = Bytes(guarded);
    Require(SSL_CTX_set_quic_method_nid_postfix(&guarded.object, &firstMethod) == 1, "TLS context accepts a QUIC method");
    Require(guarded.object.quicMethod == &firstMethod, "QUIC method stored");
    Require(SSL_CTX_set_quic_method_nid_postfix(&guarded.object, &secondMethod) == 1, "QUIC method replaced");
    Require(guarded.object.quicMethod == &secondMethod, "replacement stored");
    Require(SSL_CTX_set_quic_method_nid_postfix(&guarded.object, nullptr) == 1, "QUIC method cleared");
    Require(Same(guarded, expected), "QUIC method changed another field");
    guarded.object.method = &dtls;
    guarded.object.quicMethod = &firstMethod;
    expected = Bytes(guarded);
    Require(SSL_CTX_set_quic_method_nid_postfix(&guarded.object, &secondMethod) == 0, "DTLS context refuses a QUIC method");
    Require(SSL_CTX_set_quic_method_nid_postfix(&guarded.object, nullptr) == 0, "DTLS context refuses a clear");
    Require(Same(guarded, expected), "DTLS refusal changed the context");
    guarded.object.method = nullptr;
    expected = Bytes(guarded);
    bool thrown = false;
    try {
        SSL_CTX_set_quic_method_nid_postfix(&guarded.object, &firstMethod);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown && Same(guarded, expected), "context without a method throws without changes");
    thrown = false;
    try {
        SSL_CTX_set_quic_method_nid_postfix(nullptr, &firstMethod);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, "null context throws");
}

void CheckClientRandom() {
    LibreSsl3Ssl3State state;
    std::array<unsigned char, sizeof(state)> stateBytes;
    for (std::size_t index = 0; index < stateBytes.size(); ++index)
        stateBytes[index] = static_cast<unsigned char>(index * 7 + 3);
    std::memcpy(&state, stateBytes.data(), sizeof(state));
    LibreSsl3Ssl ssl;
    std::memset(&ssl, 0x5A, sizeof(ssl));
    ssl.method = TLS_method_nid_postfix();
    ssl.s3 = &state;
    const std::size_t limits[] = {0, 1, 10, 31, 32, 33, 64, std::numeric_limits<std::size_t>::max()};
    for (std::size_t limit : limits) {
        Require(SSL_get_client_random_nid_postfix(nullptr, nullptr, limit) == 32, "null output with a null SSL");
        Require(SSL_get_client_random_nid_postfix(&ssl, nullptr, limit) == 32, "null output");
        std::array<unsigned char, 48> out;
        out.fill(0xEE);
        const auto copied = std::min<std::size_t>(limit, 32);
        Require(SSL_get_client_random_nid_postfix(&ssl, out.data(), limit) == copied, "copied length");
        for (std::size_t index = 0; index < out.size(); ++index)
            Require(out[index] == (index < copied ? stateBytes[40 + index] : 0xEE), "client random bytes or untouched tail");
    }
    Require(std::memcmp(&state, stateBytes.data(), sizeof(state)) == 0, "SSL3 state unchanged");
    FencedPage fenced;
    unsigned char* const fencedOut = fenced.data + fenced.bytes - 32;
    const std::size_t hugeLimits[] = {33, fenced.bytes, std::numeric_limits<std::size_t>::max() / 2,
                                      std::numeric_limits<std::size_t>::max()};
    for (std::size_t limit : hugeLimits) {
        std::memset(fenced.data, 0xEE, fenced.bytes);
        Require(SSL_get_client_random_nid_postfix(&ssl, fencedOut, limit) == 32, "huge limit copies the 32-byte random");
        Require(std::memcmp(fencedOut, stateBytes.data() + 40, 32) == 0, "huge limit client random bytes");
        Require(std::all_of(fenced.data, fencedOut, [](unsigned char value) { return value == 0xEE; }),
                "huge limit wrote before the output");
    }
    ssl.s3 = nullptr;
    std::array<unsigned char, 4> out{};
    Require(SSL_get_client_random_nid_postfix(&ssl, out.data(), 0) == 0, "an empty copy does not read SSL3 state");
}

struct VersionResult {
    std::int64_t value;
    std::uint64_t error;
    std::uint64_t following;
};

VersionResult ReadVersion(Asn1String* version) {
    LibreSsl3X509CertInfo info{};
    info.version = version;
    LibreSsl3X509 certificate;
    std::memset(&certificate, 0xA5, sizeof(certificate));
    certificate.certInfo = &info;
    ERR_clear_error_nid_postfix();
    VersionResult result;
    result.value = X509_get_version_nid_postfix(&certificate);
    result.error = ERR_get_error_nid_postfix();
    result.following = ERR_get_error_nid_postfix();
    return result;
}

void CheckVersion(std::int32_t type, std::vector<unsigned char> bytes, std::int64_t value, std::uint64_t error,
                  const char* message, std::source_location location = std::source_location::current()) {
    Asn1String integer{static_cast<std::int32_t>(bytes.size()), type, bytes.data(), 0};
    const auto result = ReadVersion(&integer);
    Require(result.value == value && result.error == error && result.following == 0, message, location);
}

void CheckTlsMethod() {
    const auto* method = TLS_method_nid_postfix();
    Require(method != nullptr, "TLS method");
    Require(method->dtls == 0 && method->server == 1, "TLS method role");
    Require(method->version == 0x0304, "TLS method version");
    Require(method->minTlsVersion == 0x0301 && method->maxTlsVersion == 0x0304, "TLS method range");
    Require(TLS_method_nid_postfix() == method, "TLS method is shared");
    Require(TLS_server_method_nid_postfix() == method, "TLS server method is the TLS method");
    const Versions full{0x0301, 0x0304, 0, 0};
    CheckBound(SSL_CTX_set_min_proto_version_nid_postfix, *method, full, 0x0303, 1, {0x0303, 0x0304, 0x0303, 0},
               "TLS method minimum");
    CheckBound(SSL_CTX_set_max_proto_version_nid_postfix, *method, full, 0x0303, 1, {0x0301, 0x0303, 0, 0x0303},
               "TLS method maximum");
}

void CheckX509Version() {
    const auto absent = ReadVersion(nullptr);
    Require(absent.value == 0 && absent.error == 0, "absent version");
    unsigned char byte = 2;
    for (unsigned char* data : {&byte, static_cast<unsigned char*>(nullptr)}) {
        Asn1String empty{0, 2, data, 0};
        const auto result = ReadVersion(&empty);
        Require(result.value == 0 && result.error == 0, "empty integer");
    }
    for (std::int32_t type : {2, 4}) {
        Asn1String negativeLength{-1, type, &byte, 0};
        const auto result = ReadVersion(&negativeLength);
        Require(result.value == -1 && result.error == 0, "negative length");
    }
    const auto maximum = std::numeric_limits<std::int64_t>::max();
    const auto minimum = std::numeric_limits<std::int64_t>::min();
    CheckVersion(2, {0x02}, 2, 0, "encoded version 2");
    CheckVersion(2, {0x00, 0x02}, 2, 0, "leading zero");
    CheckVersion(2, {0x01, 0x00}, 256, 0, "big-endian magnitude");
    CheckVersion(2, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0}, 0x123456789ABCDEF0, 0, "eight bytes");
    CheckVersion(2, {0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, maximum, 0, "largest value");
    CheckVersion(2, {0x00, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, maximum, 0, "nine bytes with a leading zero");
    std::vector<unsigned char> padded(20, 0x00);
    padded.push_back(0x05);
    CheckVersion(2, padded, 5, 0, "many leading zeros");
    CheckVersion(0x102, {0x01}, -1, 0, "negative one");
    CheckVersion(0x102, {0x00}, 0, 0, "negative zero");
    CheckVersion(0x102, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, minimum, 0, "smallest value");
    CheckVersion(4, {0x02}, -1, WrongIntegerType, "octet string type");
    CheckVersion(0x100, {0x02}, -1, WrongIntegerType, "negative flag alone");
    CheckVersion(2, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, -1, TooLarge, "positive value above the maximum");
    CheckVersion(2, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, -1, TooLarge, "64-bit positive value");
    CheckVersion(2, {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, -1, TooLarge, "nine significant bytes");
    CheckVersion(0x102, {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, -1, TooLarge,
                 "nine significant negative bytes");
    CheckVersion(0x102, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}, -1, TooSmall, "negative value below the minimum");
}

void APS5_VABI KeylogLine(const LibreSsl3Ssl*, const char*) {}

void CheckKeylogCallback() {
    Guarded<LibreSsl3SslCtx> guarded;
    std::memset(&guarded, 0x5A, sizeof(guarded));
    auto expected = Bytes(guarded);
    const auto offset = offsetof(Guarded<LibreSsl3SslCtx>, object) + 552;
    const LibreSsl3KeylogCallback callback = KeylogLine;
    SSL_CTX_set_keylog_callback_nid_postfix(&guarded.object, callback);
    std::memcpy(expected.data() + offset, &callback, sizeof(callback));
    Require(Same(guarded, expected), "callback stored outside offset 552");
    SSL_CTX_set_keylog_callback_nid_postfix(&guarded.object, nullptr);
    std::memset(expected.data() + offset, 0, sizeof(callback));
    Require(Same(guarded, expected), "null callback did not clear offset 552");
    bool threw = false;
    try {
        SSL_CTX_set_keylog_callback_nid_postfix(nullptr, callback);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null context");
}

void CheckGuestPointers() {
    const auto* unmappedSsl = reinterpret_cast<LibreSsl3Ssl*>(0x10);
    auto* unmappedContext = reinterpret_cast<LibreSsl3SslCtx*>(0x10);
    const auto* unmappedBytes = reinterpret_cast<std::uint8_t*>(0x10);
    const std::uint8_t one[] = {2, 'h', '2'};
    const LibreSsl3SslMethod tls{0, 0, 0x0304, 0x0301, 0x0304};
    const int quic = 1;

    Rejects([&] { SSL_set_info_callback_nid_postfix(const_cast<LibreSsl3Ssl*>(unmappedSsl), InfoLine); },
            "info callback on an unmapped SSL");
    Rejects([&] { SSL_set_alpn_protos_nid_postfix(const_cast<LibreSsl3Ssl*>(unmappedSsl), one, sizeof(one)); },
            "ALPN on an unmapped SSL");
    Rejects([&] { SSL_get_version_nid_postfix(unmappedSsl); }, "version of an unmapped SSL");
    Rejects([&] { SSL_get_client_random_nid_postfix(unmappedSsl, std::array<unsigned char, 32>{}.data(), 32); },
            "client random of an unmapped SSL");
    Rejects([&] { SSL_CTX_set_min_proto_version_nid_postfix(unmappedContext, 0x0303); }, "minimum on an unmapped context");
    Rejects([&] { SSL_CTX_set_max_proto_version_nid_postfix(unmappedContext, 0x0303); }, "maximum on an unmapped context");
    Rejects([&] { SSL_CTX_set_timeout_nid_postfix(unmappedContext, 300); }, "timeout on an unmapped context");
    Rejects([&] { SSL_CTX_set_quic_method_nid_postfix(unmappedContext, &quic); }, "QUIC method on an unmapped context");
    Rejects([&] { SSL_CTX_set_keylog_callback_nid_postfix(unmappedContext, KeylogLine); }, "keylog on an unmapped context");

    LibreSsl3SslCtx context;
    std::memset(&context, 0x5A, sizeof(context));
    context.method = reinterpret_cast<const LibreSsl3SslMethod*>(0x10);
    std::array<unsigned char, sizeof(context)> contextBytes;
    std::memcpy(contextBytes.data(), &context, sizeof(context));
    Rejects([&] { SSL_CTX_set_min_proto_version_nid_postfix(&context, 0x0303); }, "minimum with an unmapped method");
    Rejects([&] { SSL_CTX_set_max_proto_version_nid_postfix(&context, 0x0303); }, "maximum with an unmapped method");
    Rejects([&] { SSL_CTX_set_quic_method_nid_postfix(&context, &quic); }, "QUIC method with an unmapped method");
    Require(std::memcmp(&context, contextBytes.data(), sizeof(context)) == 0, "rejected context call changed the context");

    std::memset(&context, 0x5A, sizeof(context));
    context.method = TLS_method_nid_postfix();
    context.minTlsVersion = 0x0301;
    context.maxTlsVersion = 0x0304;
    context.minProtoVersion = 0;
    context.maxProtoVersion = 0;
    context.quicMethod = nullptr;
    {
        ReadOnlyPage page;
        LibreSsl3SslCtx* readOnly = page.Set(context);
        page.Protect();
        Rejects([&] { SSL_CTX_set_min_proto_version_nid_postfix(readOnly, 0x0303); }, "minimum on a read-only context");
        Rejects([&] { SSL_CTX_set_max_proto_version_nid_postfix(readOnly, 0x0303); }, "maximum on a read-only context");
        Rejects([&] { SSL_CTX_set_timeout_nid_postfix(readOnly, 300); }, "timeout on a read-only context");
        Rejects([&] { SSL_CTX_set_quic_method_nid_postfix(readOnly, &quic); }, "QUIC method on a read-only context");
        Rejects([&] { SSL_CTX_set_keylog_callback_nid_postfix(readOnly, KeylogLine); }, "keylog on a read-only context");
        Require(std::memcmp(readOnly, &context, sizeof(context)) == 0, "rejected call changed a read-only context");
        Require(SSL_CTX_set_min_proto_version_nid_postfix(readOnly, 0x0305) == 0, "refused minimum needs no write");
    }

    LibreSsl3Ssl ssl;
    std::memset(&ssl, 0x5A, sizeof(ssl));
    ssl.method = TLS_method_nid_postfix();
    ssl.alpnClientProtoList = nullptr;
    ssl.alpnClientProtoListLength = 0;
    ssl.s3 = reinterpret_cast<LibreSsl3Ssl3State*>(0x10);
    std::array<unsigned char, sizeof(ssl)> sslBytes;
    std::memcpy(sslBytes.data(), &ssl, sizeof(ssl));
    std::array<unsigned char, 32> out;
    out.fill(0xEE);
    Rejects([&] { SSL_get_client_random_nid_postfix(&ssl, out.data(), out.size()); }, "client random with unmapped SSL3 state");
    Require(std::all_of(out.begin(), out.end(), [](unsigned char value) { return value == 0xEE; }), "rejected random wrote output");
    Rejects([&] { SSL_set_alpn_protos_nid_postfix(&ssl, unmappedBytes, 3); }, "unmapped ALPN list");
    Require(std::memcmp(&ssl, sslBytes.data(), sizeof(ssl)) == 0, "rejected SSL call changed the SSL");

    LibreSsl3Ssl3State state{};
    std::memset(state.clientRandom, 0x77, sizeof(state.clientRandom));
    ssl.s3 = &state;
    Rejects([&] { SSL_get_client_random_nid_postfix(&ssl, reinterpret_cast<unsigned char*>(0x10), 32); },
            "client random into unmapped output");
    {
        ReadOnlyPage page;
        auto* readOnlyOut = page.Set(out);
        page.Protect();
        Rejects([&] { SSL_get_client_random_nid_postfix(&ssl, readOnlyOut->data(), 32); }, "client random into read-only output");
        Require(*readOnlyOut == out, "rejected random changed read-only output");
    }
    {
        ReadOnlyPage page;
        LibreSsl3Ssl* readOnly = page.Set(ssl);
        page.Protect();
        Rejects([&] { SSL_set_info_callback_nid_postfix(readOnly, InfoLine); }, "info callback on a read-only SSL");
        Rejects([&] { SSL_set_alpn_protos_nid_postfix(readOnly, one, sizeof(one)); }, "ALPN on a read-only SSL");
        Require(std::memcmp(readOnly, &ssl, sizeof(ssl)) == 0, "rejected SSL call changed a read-only SSL");
    }

    FencedPage fenced;
    std::memset(fenced.data, 1, fenced.bytes);
    const auto pageLength = static_cast<std::uint32_t>(fenced.bytes);
    for (std::uint32_t length : {pageLength + 1, pageLength * 3, std::numeric_limits<std::uint32_t>::max()}) {
        std::array<unsigned char, sizeof(ssl)> before;
        std::memcpy(before.data(), &ssl, sizeof(ssl));
        Rejects([&] { SSL_set_alpn_protos_nid_postfix(&ssl, fenced.data, length); }, "ALPN list running into a fence");
        Require(std::memcmp(&ssl, before.data(), sizeof(ssl)) == 0, "rejected oversized ALPN changed the SSL");
    }
    fenced.data[fenced.bytes - 2] = 0;
    Require(SSL_set_alpn_protos_nid_postfix(&ssl, fenced.data, std::numeric_limits<std::uint32_t>::max()) == 1,
            "malformed oversized ALPN is refused before the fence");
    fenced.data[fenced.bytes - 2] = 1;
    Require(SSL_set_alpn_protos_nid_postfix(&ssl, fenced.data, pageLength) == 0, "ALPN list ending at a fence");
    Require(ssl.alpnClientProtoListLength == pageLength && std::memcmp(ssl.alpnClientProtoList, fenced.data, pageLength) == 0,
            "ALPN list ending at a fence copied");
    Require(SSL_set_alpn_protos_nid_postfix(&ssl, nullptr, 0) == 0, "ALPN list cleared");
}

} // namespace

extern "C" void* APS5_VABI libreSsl3NewContext_nid_no_patch(const void* method);

void CheckContextConstruction() {
    bool refused = false;
    try {
        libreSsl3NewContext_nid_no_patch(TLS_method_nid_postfix());
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "SSL_CTX_new refuses the libSceLibreSsl3 TLS_method");
    refused = false;
    try {
        libreSsl3NewContext_nid_no_patch(TLS_server_method_nid_postfix());
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "SSL_CTX_new refuses the libSceLibreSsl3 TLS_server_method");
    auto* context = static_cast<LibreSslCtx*>(libreSsl3NewContext_nid_no_patch(TLS_client_method_nid_postfix()));
    Require(context != nullptr, "SSL_CTX_new still builds a context from a libSceLibreSsl method");
    SSL_CTX_free_nid_postfix(context);
}

void CheckSessionOwnership() {
    LibreSsl3SslSession session{};
    session.references = 2;
    LibreSslSsl ssl{};
    const auto refuses = [](const auto& call) {
        try {
            call();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    Require(!refuses([&] { SSL_SESSION_free_nid_disambig1_nid_postfix(&session); }), "SSL_SESSION_free releases a libSceLibreSsl3 reference");
    Require(refuses([&] { SSL_set_session_nid_disambig1_nid_postfix(&ssl, &session); }), "SSL_set_session refuses a libSceLibreSsl3 session");
    Require(session.references == 1 && ssl.session == nullptr, "a refused set leaves the session untouched");
    SSL_SESSION_free_nid_disambig1_nid_postfix(nullptr);
    Require(SSL_set_session_nid_disambig1_nid_postfix(&ssl, nullptr) == 1 && ssl.session == nullptr, "SSL_set_session accepts a null session");
    LibreSsl3Ssl ssl3{};
    Require(SSL_get1_session_nid_disambig1_nid_postfix(&ssl3) == nullptr, "SSL_get1_session returns null without a session");
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(&ssl3) == nullptr, "SSL_get_peer_certificate returns null without a session");
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(nullptr) == nullptr, "SSL_get_peer_certificate returns null for a null SSL");
    LibreSsl3SslSession returnedSession{};
    returnedSession.references = 1;
    LibreSsl3Ssl withSession{};
    withSession.session = &returnedSession;
    Require(SSL_get1_session_nid_disambig1_nid_postfix(&withSession) == &returnedSession, "SSL_get1_session returns a libSceLibreSsl3 session");
    Require(returnedSession.references == 2, "SSL_get1_session retains a libSceLibreSsl3 session");
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(&withSession) == nullptr, "SSL_get_peer_certificate returns null without a peer certificate");
}

int main() {
    void* api[10]{};
    ApplicationHeapRegister_nid_no_patch(api);
    CheckRetain<LibreSslSsl>(SSL_up_ref_nid_postfix, 168);
    CheckRetain<LibreSsl3SslSession>(SSL_SESSION_up_ref_nid_postfix, 184);
    CheckSessionOwnership();
    CheckVersionName();
    CheckInfoCallback();
    CheckAlpnProtos();
    CheckQuic();
    CheckVersionBounds();
    CheckClientRandom();
    CheckContextTimeout();
    CheckForeignMethodContextTimeout();
    CheckContextVerifyMode();
    CheckParentContextVerifyMode();
    CheckForeignMethodContextVerifyMode();
    CheckContextQuicMethod();
    CheckContextConstruction();
    CheckRetain<LibreSsl3X509>(X509_up_ref_nid_postfix, 28);
    CheckTlsMethod();
    CheckX509Version();
    CheckKeylogCallback();
    CheckGuestPointers();
    return 0;
}

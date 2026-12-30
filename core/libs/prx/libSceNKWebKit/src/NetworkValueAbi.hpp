#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/CacheControlAbi.hpp"
#include "prx/libSceNKWebKit/src/CredentialBaseAbi.hpp"
#include "prx/libSceNKWebKit/src/HttpHeaderMapAbi.hpp"
#include "prx/libSceNKWebKit/src/ParsedContentRangeAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceErrorAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace NKWebKit::NetworkAbi {

template<typename T, bool TKeepsCapacity = false>
struct Vector {
    T* buffer{};
    unsigned capacity{};
    unsigned size{};

    Vector() = default;
    Vector(const Vector& other) : Vector() {
        Append(other, 0, TKeepsCapacity ? other.capacity : other.size);
    }
    Vector(Vector&& other) noexcept
        : buffer(std::exchange(other.buffer, nullptr)), capacity(std::exchange(other.capacity, 0)), size(std::exchange(other.size, 0)) {}
    ~Vector() {
        Clear();
    }

    Vector& operator=(const Vector& other) {
        if (this == &other) return *this;
        Check();
        other.Check();
        if (other.size > capacity) Clear();
        while (size > other.size) std::destroy_at(buffer + --size);
        std::copy_n(other.buffer, size, buffer);
        Append(other, size, std::max(capacity, other.size));
        return *this;
    }

    void Check() const {
        if (size > capacity || (capacity && !buffer)) throw std::invalid_argument("invalid WTF::Vector");
    }

    void Allocate(unsigned count) {
        if (!count) return;
        buffer = static_cast<T*>(_ZN3WTF10fastMallocEm(std::size_t{count} * sizeof(T)));
        capacity = count;
    }

    void Append(const Vector& other, unsigned start, unsigned newCapacity) {
        other.Check();
        if (!capacity) Allocate(newCapacity);
        for (unsigned index = start; index < other.size; ++index) {
            std::construct_at(buffer + size, other.buffer[index]);
            ++size;
        }
    }

    void Clear() {
        for (unsigned index = size; index; --index) std::destroy_at(buffer + index - 1);
        _ZN3WTF8fastFreeEPv(buffer);
        buffer = nullptr;
        capacity = 0;
        size = 0;
    }
};

struct URL {
    WtfAbi::URL value{};

    URL() = default;
    explicit URL(const WtfAbi::URL& source) : value(source) {
        if (value.impl) value.impl->refCount += 2;
    }
    URL(const URL& other) : URL(other.value) {}
    URL(URL&& other) noexcept : value(other.value) {
        other.value = {};
    }
    ~URL() {
        WtfAbi::Release(value.impl);
    }
    URL& operator=(URL other) noexcept {
        std::swap(value, other.value);
        return *this;
    }
};

using Certificate = Vector<std::uint8_t>;
using CertificateChain = Vector<Certificate>;
using LegacyCertificate = Vector<std::uint8_t, true>;
using LegacyCertificateChain = Vector<LegacyCertificate, true>;

struct CertificateInfo {
    int verificationError{};
    CertificateChain certificateChain;
    Certificate privateKey;
    WtfAbi::String privateKeyPassword;
};

struct LegacyCertificateInfo {
    int verificationError{};
    WtfAbi::String verificationErrorDescription;
    LegacyCertificateChain certificateChain;
};

struct CertificateInfoSdk400 {
    int verificationError{};
    WtfAbi::String verificationErrorDescription;
    LegacyCertificateChain certificateChain;
    LegacyCertificate privateKey;
    WtfAbi::String privateKeyPassword;
};

template<typename T>
struct FlagAfterValue {
    union {
        T value;
    };
    bool hasValue{};

    FlagAfterValue() {}
    ~FlagAfterValue() {}
};

template<typename T>
struct FlagBeforeValue {
    bool hasValue{};
    union {
        T value;
    };

    FlagBeforeValue() {}
    ~FlagBeforeValue() {}
};

template<typename TStorage>
struct Optional : TStorage {
    using TStorage::hasValue;
    using TStorage::value;

    Optional() = default;
    Optional(const Optional& other) : Optional() {
        *this = other;
    }
    ~Optional() {
        Reset();
    }

    Optional& operator=(const Optional& other) {
        if (!other.hasValue) {
            Reset();
        } else if (hasValue) {
            value = other.value;
        } else {
            std::construct_at(&value, other.value);
            hasValue = true;
        }
        return *this;
    }

    void EmplaceEmpty() {
        std::construct_at(&value);
        hasValue = true;
    }

    void Reset() {
        if (hasValue) std::destroy_at(&value);
        hasValue = false;
    }
};

using OptionalCertificateInfo = Optional<FlagAfterValue<CertificateInfo>>;
using LegacyOptionalCertificateInfo = Optional<FlagBeforeValue<LegacyCertificateInfo>>;
using OptionalCertificateInfoSdk400 = Optional<FlagBeforeValue<CertificateInfoSdk400>>;

struct HTTPHeaderMap {
    Vector<HttpAbi::CommonHeader> common;
    Vector<HttpAbi::UncommonHeader> uncommon;
};

struct LegacyHTTPHeaderMap {
    Vector<HttpAbi::CommonHeader, true> common;
    Vector<HttpAbi::UncommonHeader, true> uncommon;
};

template<typename T>
struct SharedPointer {
    T* data{};

    SharedPointer() = default;
    SharedPointer(const SharedPointer& other) : data(other.data) {
        if (data) ++data->refCount;
    }
    ~SharedPointer() {
        if (!data || --data->refCount) return;
        std::destroy_at(data);
        _ZN3WTF8fastFreeEPv(data);
    }
    SharedPointer& operator=(SharedPointer other) noexcept {
        std::swap(data, other.data);
        return *this;
    }
};

template<typename T>
struct BoxData {
    std::atomic<unsigned> refCount;
    T value;
};

template<typename T>
using Box = SharedPointer<BoxData<T>>;

struct LegacyNetworkLoadMetrics {
    double times[9];
    WtfAbi::String protocol;
    bool flags[6];
    WtfAbi::String remoteAddress;
    WtfAbi::String connectionIdentifier;
    WtfAbi::String tlsProtocol;
    WtfAbi::String tlsCipher;
    std::uint8_t priority;
    LegacyHTTPHeaderMap requestHeaders;
    std::uint64_t byteCounts[5];
};

struct InspectorLoadMetrics {
    unsigned refCount;
    std::uint8_t priority;
    WtfAbi::String remoteAddress;
    WtfAbi::String connectionIdentifier;
    WtfAbi::String tlsProtocol;
    WtfAbi::String tlsCipher;
    HTTPHeaderMap requestHeaders;
    std::uint64_t byteCounts[3];
};

template<std::size_t TTimes>
struct LoadMetrics {
    double times[TTimes];
    WtfAbi::String protocol;
    std::uint16_t redirectCount;
    std::uint8_t flags;
    std::uint8_t privacyStance;
    std::uint64_t byteCounts[2];
    SharedPointer<InspectorLoadMetrics> inspectorMetrics;
};

using NetworkLoadMetrics = LoadMetrics<10>;
using NetworkLoadMetrics616 = LoadMetrics<11>;

template<typename THeaders>
struct ResponseHeadWith {
    URL url;
    WtfAbi::String mimeType;
    long long expectedContentLength{};
    WtfAbi::String textEncodingName;
    WtfAbi::String httpStatusText;
    WtfAbi::String httpVersion;
    THeaders httpHeaderFields;
};

using ResponseHead = ResponseHeadWith<HTTPHeaderMap>;
using LegacyResponseHead = ResponseHeadWith<LegacyHTTPHeaderMap>;

struct ResponseTail {
    static constexpr std::uint8_t IsNull = 1;
    static constexpr std::uint8_t SourceMask = 0x0f;
    static constexpr std::uint8_t TypeMask = 0x70;
    static constexpr unsigned TypeShift = 4;
    static constexpr std::uint8_t TypeDefault = 2;

    double age = std::numeric_limits<double>::quiet_NaN();
    double date = std::numeric_limits<double>::quiet_NaN();
    double expires = std::numeric_limits<double>::quiet_NaN();
    double lastModified = std::numeric_limits<double>::quiet_NaN();
    WebCoreAbi::ParsedContentRange contentRange{0, 0, WebCoreAbi::ParsedContentRange::invalidLength};
    HttpAbi::CacheControlDirectives cacheControlDirectives;
    std::uint8_t parsedHeadersAndRedirection{};
    std::uint8_t nullLevelAndTainting = IsNull;
    std::uint8_t sourceAndType = TypeDefault << TypeShift;
    std::int16_t httpStatusCode{};

    void MarkNotNull() {
        nullLevelAndTainting &= static_cast<std::uint8_t>(~IsNull);
    }
    std::uint8_t Source() const {
        return sourceAndType & SourceMask;
    }
    void SetType(std::uint8_t type) {
        sourceAndType = static_cast<std::uint8_t>((sourceAndType & ~TypeMask) | ((type << TypeShift) & TypeMask));
    }
};

struct ResponseTail616 {
    static constexpr std::uint8_t IsNull = 1;
    static constexpr std::uint8_t SourceMask = 0x3c;
    static constexpr unsigned SourceShift = 2;
    static constexpr std::uint8_t TypeMask = 0x07;
    static constexpr std::uint8_t TypeDefault = 2;

    std::int16_t httpStatusCode{};
    std::uint8_t nullLevelAndConnection = IsNull;
    double age = std::numeric_limits<double>::quiet_NaN();
    double date = std::numeric_limits<double>::quiet_NaN();
    double expires = std::numeric_limits<double>::quiet_NaN();
    double lastModified = std::numeric_limits<double>::quiet_NaN();
    WebCoreAbi::ParsedContentRange contentRange{0, 0, WebCoreAbi::ParsedContentRange::invalidLength};
    HttpAbi::CacheControlDirectives cacheControlDirectives;
    std::uint8_t parsedHeadersAndRedirection{};
    std::uint8_t taintingAndSource{};
    std::uint8_t type = TypeDefault;

    void MarkNotNull() {
        nullLevelAndConnection &= static_cast<std::uint8_t>(~IsNull);
    }
    std::uint8_t Source() const {
        return (taintingAndSource & SourceMask) >> SourceShift;
    }
    void SetType(std::uint8_t newType) {
        type = static_cast<std::uint8_t>((type & ~TypeMask) | (newType & TypeMask));
    }
};

template<typename THead, typename TMetrics, typename TCertificateInfo, typename TTail>
struct Response {
    THead head;
    Box<TMetrics> networkLoadMetrics;
    TCertificateInfo certificateInfo;
    TTail tail;
};

using ResourceResponse = Response<ResponseHead, NetworkLoadMetrics, OptionalCertificateInfo, ResponseTail>;
using ResourceResponse616 = Response<ResponseHead, NetworkLoadMetrics616, OptionalCertificateInfo, ResponseTail616>;
using LegacyResourceResponse = Response<LegacyResponseHead, LegacyNetworkLoadMetrics, LegacyOptionalCertificateInfo, ResponseTail>;
using ResourceResponseSdk400 = Response<LegacyResponseHead, LegacyNetworkLoadMetrics, OptionalCertificateInfoSdk400, ResponseTail>;

struct ResourceError {
    WtfAbi::String domain;
    URL failingURL;
    WtfAbi::String localizedDescription;
    int errorCode{};
    WebCoreAbi::ResourceErrorType type{};
    bool isSanitized{};
    unsigned sslErrors{};
    int tlsVerificationError{};
    WtfAbi::String tlsVerificationErrorDescription;
};

struct ResourceError616 {
    WtfAbi::String domain;
    URL failingURL;
    WtfAbi::String localizedDescription;
    int errorCode{};
    WebCoreAbi::ResourceErrorType type{};
    bool isSanitized{};
    int tlsVerificationError{};
    WtfAbi::String tlsVerificationErrorDescription;
};

struct LegacyResourceError {
    WtfAbi::String domain;
    URL failingURL;
    WtfAbi::String localizedDescription;
    int errorCode{};
    WebCoreAbi::ResourceErrorType type{};
    int tlsVerificationError{};
    WtfAbi::String tlsVerificationErrorDescription;
    unsigned sslErrors{};
};

struct ResourceErrorSdk400 {
    WtfAbi::String domain;
    URL failingURL;
    WtfAbi::String localizedDescription;
    int errorCode{};
    WebCoreAbi::ResourceErrorType type{};
    int tlsVerificationError{};
    WtfAbi::String tlsVerificationErrorDescription;
    unsigned sslErrors{};
    bool isClientCertificateRequired{};
    bool isLegacyTLSError{};
};

struct ProtectionSpace {
    static constexpr std::uint8_t ServerHTTP = 1;
    static constexpr std::uint8_t ServerHTTPS = 2;
    static constexpr std::uint8_t ServerFTP = 3;
    static constexpr std::uint8_t ServerFTPS = 4;
    static constexpr std::uint8_t ServerProxyHTTP = 5;
    static constexpr std::uint8_t ServerProxySOCKS = 8;
    static constexpr std::uint8_t AuthenticationSchemeDefault = 1;
    static constexpr std::uint8_t AuthenticationSchemeHTTPBasic = 2;
    static constexpr std::uint8_t AuthenticationSchemeClientCertificateRequested = 7;

    WtfAbi::String host{WtfAbi::EmptyStringImpl()};
    WtfAbi::String realm{WtfAbi::EmptyStringImpl()};
    std::int32_t port{};
    std::uint8_t serverType = ServerHTTP;
    std::uint8_t authenticationScheme = AuthenticationSchemeDefault;
    bool isHashTableDeletedValue{};
    CertificateInfo certificateInfo;
};

template<typename TCertificateInfo>
struct LegacyProtectionSpaceWith {
    WtfAbi::String host{WtfAbi::EmptyStringImpl()};
    std::int32_t port{};
    std::uint32_t serverType = ProtectionSpace::ServerHTTP;
    WtfAbi::String realm{WtfAbi::EmptyStringImpl()};
    std::uint32_t authenticationScheme = ProtectionSpace::AuthenticationSchemeDefault;
    bool isHashTableDeletedValue{};
    TCertificateInfo certificateInfo;
};

using LegacyProtectionSpace = LegacyProtectionSpaceWith<LegacyCertificateInfo>;
using ProtectionSpaceSdk400 = LegacyProtectionSpaceWith<CertificateInfoSdk400>;

struct Credential {
    WtfAbi::String user{WtfAbi::EmptyStringImpl()};
    WtfAbi::String password{WtfAbi::EmptyStringImpl()};
    WebCoreAbi::CredentialPersistence persistence = WebCoreAbi::CredentialPersistenceNone;
};

struct CredentialSdk400 {
    Credential base;
    OptionalCertificateInfoSdk400 certificateInfo;
};

template<typename TSpace, typename TCredential, typename TResponse, typename TError>
struct ChallengeBase {
    unsigned char isNull = 1;
    TSpace protectionSpace;
    TCredential proposedCredential;
    unsigned previousFailureCount{};
    TResponse failureResponse;
    TError error;
};

using AuthenticationChallengeBase = ChallengeBase<ProtectionSpace, Credential, ResourceResponse, ResourceError>;
using AuthenticationChallengeBase616 = ChallengeBase<ProtectionSpace, Credential, ResourceResponse616, ResourceError616>;
using LegacyAuthenticationChallengeBase = ChallengeBase<LegacyProtectionSpace, Credential, LegacyResourceResponse, LegacyResourceError>;
using AuthenticationChallengeBaseSdk400 = ChallengeBase<ProtectionSpaceSdk400, CredentialSdk400, ResourceResponseSdk400, ResourceErrorSdk400>;

struct AuthenticationClient {
    struct VTable {
        const void* receivedCredential;
        const void* receivedRequestToContinueWithoutCredential;
        const void* receivedCancellation;
        const void* receivedRequestToPerformDefaultHandling;
        const void* receivedChallengeRejection;
        const void* destroy;
        const void* deletingDestroy;
        void(APS5_VABI* ref)(AuthenticationClient*);
        void(APS5_VABI* deref)(AuthenticationClient*);
    };

    const VTable* vptr;
};

struct AuthenticationClientRef {
    AuthenticationClient* ptr{};

    AuthenticationClientRef() = default;
    AuthenticationClientRef(const AuthenticationClientRef& other) : ptr(other.ptr) {
        if (ptr) ptr->vptr->ref(ptr);
    }
    ~AuthenticationClientRef() {
        if (ptr) ptr->vptr->deref(ptr);
    }
    AuthenticationClientRef& operator=(AuthenticationClientRef other) noexcept {
        std::swap(ptr, other.ptr);
        return *this;
    }
};

template<typename TBase>
struct ChallengeWithClient {
    TBase base;
    AuthenticationClientRef authenticationClient;
    unsigned char isForMainResource{};
    unsigned char isInMainFrame{};
    URL requestURL;
};

using AuthenticationChallenge = ChallengeWithClient<AuthenticationChallengeBase>;
using LegacyAuthenticationChallenge = ChallengeWithClient<LegacyAuthenticationChallengeBase>;
using AuthenticationChallengeSdk400 = ChallengeWithClient<AuthenticationChallengeBaseSdk400>;

struct AuthenticationChallenge616 {
    AuthenticationChallengeBase616 base;
    unsigned char isForMainResource{};
    unsigned char isInMainFrame{};
    URL requestURL;
};

static_assert(sizeof(Vector<std::uint8_t>) == 16);
static_assert(sizeof(HTTPHeaderMap) == sizeof(HttpAbi::HTTPHeaderMap));
static_assert(sizeof(LegacyHTTPHeaderMap) == sizeof(HttpAbi::HTTPHeaderMap));
static_assert(sizeof(URL) == 40);

static_assert(sizeof(CertificateInfo) == 48);
static_assert(offsetof(CertificateInfo, certificateChain) == 8);
static_assert(offsetof(CertificateInfo, privateKey) == 24);
static_assert(offsetof(CertificateInfo, privateKeyPassword) == 40);
static_assert(sizeof(LegacyCertificateInfo) == 32);
static_assert(offsetof(LegacyCertificateInfo, verificationErrorDescription) == 8);
static_assert(offsetof(LegacyCertificateInfo, certificateChain) == 16);
static_assert(sizeof(CertificateInfoSdk400) == 56);
static_assert(offsetof(CertificateInfoSdk400, verificationErrorDescription) == 8);
static_assert(offsetof(CertificateInfoSdk400, certificateChain) == 16);
static_assert(offsetof(CertificateInfoSdk400, privateKey) == 32);
static_assert(offsetof(CertificateInfoSdk400, privateKeyPassword) == 48);

static_assert(sizeof(LegacyNetworkLoadMetrics) == 200);
static_assert(offsetof(LegacyNetworkLoadMetrics, protocol) == 72);
static_assert(offsetof(LegacyNetworkLoadMetrics, remoteAddress) == 88);
static_assert(offsetof(LegacyNetworkLoadMetrics, tlsCipher) == 112);
static_assert(offsetof(LegacyNetworkLoadMetrics, requestHeaders) == 128);
static_assert(offsetof(BoxData<LegacyNetworkLoadMetrics>, value) == 8);
static_assert(sizeof(InspectorLoadMetrics) == 96);
static_assert(offsetof(InspectorLoadMetrics, priority) == 4);
static_assert(offsetof(InspectorLoadMetrics, remoteAddress) == 8);
static_assert(offsetof(InspectorLoadMetrics, requestHeaders) == 40);
static_assert(offsetof(InspectorLoadMetrics, byteCounts) == 72);
static_assert(sizeof(NetworkLoadMetrics) == 120);
static_assert(offsetof(NetworkLoadMetrics, protocol) == 80);
static_assert(offsetof(NetworkLoadMetrics, privacyStance) == 91);
static_assert(offsetof(NetworkLoadMetrics, inspectorMetrics) == 112);
static_assert(sizeof(NetworkLoadMetrics616) == 128);
static_assert(offsetof(NetworkLoadMetrics616, protocol) == 88);
static_assert(offsetof(NetworkLoadMetrics616, inspectorMetrics) == 120);

static_assert(sizeof(ResponseHead) == 112);
static_assert(offsetof(ResponseHead, mimeType) == 40);
static_assert(offsetof(ResponseHead, httpHeaderFields) == 80);
static_assert(sizeof(ResponseTail) == 96);
static_assert(offsetof(ResponseTail, contentRange) == 32);
static_assert(offsetof(ResponseTail, cacheControlDirectives) == 56);
static_assert(offsetof(ResponseTail, parsedHeadersAndRedirection) == 88);
static_assert(offsetof(ResponseTail, httpStatusCode) == 92);
static_assert(sizeof(ResourceResponse) == 272);
static_assert(offsetof(ResourceResponse, certificateInfo) == 120);
static_assert(offsetof(OptionalCertificateInfo, hasValue) == 48);
static_assert(offsetof(ResourceResponse, tail) == 176);
static_assert(sizeof(ResponseTail616) == 104);
static_assert(offsetof(ResponseTail616, nullLevelAndConnection) == 2);
static_assert(offsetof(ResponseTail616, age) == 8);
static_assert(offsetof(ResponseTail616, contentRange) == 40);
static_assert(offsetof(ResponseTail616, cacheControlDirectives) == 64);
static_assert(offsetof(ResponseTail616, parsedHeadersAndRedirection) == 96);
static_assert(offsetof(ResponseTail616, type) == 98);
static_assert(sizeof(ResourceResponse616) == 280);
static_assert(offsetof(ResourceResponse616, certificateInfo) == 120);
static_assert(offsetof(ResourceResponse616, tail) == 176);
static_assert(sizeof(LegacyResourceResponse) == 256);
static_assert(offsetof(LegacyResourceResponse, certificateInfo) == 120);
static_assert(offsetof(LegacyOptionalCertificateInfo, value) == 8);
static_assert(offsetof(LegacyResourceResponse, tail) == 160);
static_assert(sizeof(ResourceResponseSdk400) == 280);
static_assert(offsetof(ResourceResponseSdk400, certificateInfo) == 120);
static_assert(offsetof(OptionalCertificateInfoSdk400, value) == 8);
static_assert(offsetof(ResourceResponseSdk400, tail) == 184);

static_assert(sizeof(ResourceError) == 80);
static_assert(offsetof(ResourceError, type) == 60);
static_assert(offsetof(ResourceError, isSanitized) == 61);
static_assert(offsetof(ResourceError, sslErrors) == 64);
static_assert(offsetof(ResourceError, tlsVerificationError) == 68);
static_assert(offsetof(ResourceError, tlsVerificationErrorDescription) == 72);
static_assert(sizeof(ResourceError616) == 80);
static_assert(offsetof(ResourceError616, type) == 60);
static_assert(offsetof(ResourceError616, isSanitized) == 61);
static_assert(offsetof(ResourceError616, tlsVerificationError) == 64);
static_assert(offsetof(ResourceError616, tlsVerificationErrorDescription) == 72);
static_assert(sizeof(LegacyResourceError) == 88);
static_assert(offsetof(LegacyResourceError, type) == 60);
static_assert(offsetof(LegacyResourceError, tlsVerificationError) == 64);
static_assert(offsetof(LegacyResourceError, tlsVerificationErrorDescription) == 72);
static_assert(offsetof(LegacyResourceError, sslErrors) == 80);
static_assert(sizeof(ResourceErrorSdk400) == 88);
static_assert(offsetof(ResourceErrorSdk400, tlsVerificationError) == 64);
static_assert(offsetof(ResourceErrorSdk400, tlsVerificationErrorDescription) == 72);
static_assert(offsetof(ResourceErrorSdk400, sslErrors) == 80);
static_assert(offsetof(ResourceErrorSdk400, isClientCertificateRequired) == 84);
static_assert(offsetof(ResourceErrorSdk400, isLegacyTLSError) == 85);

static_assert(sizeof(ProtectionSpace) == 72);
static_assert(offsetof(ProtectionSpace, port) == 16);
static_assert(offsetof(ProtectionSpace, serverType) == 20);
static_assert(offsetof(ProtectionSpace, isHashTableDeletedValue) == 22);
static_assert(offsetof(ProtectionSpace, certificateInfo) == 24);
static_assert(sizeof(LegacyProtectionSpace) == 64);
static_assert(offsetof(LegacyProtectionSpace, serverType) == 12);
static_assert(offsetof(LegacyProtectionSpace, realm) == 16);
static_assert(offsetof(LegacyProtectionSpace, isHashTableDeletedValue) == 28);
static_assert(offsetof(LegacyProtectionSpace, certificateInfo) == 32);
static_assert(sizeof(ProtectionSpaceSdk400) == 88);
static_assert(offsetof(ProtectionSpaceSdk400, certificateInfo) == 32);

static_assert(sizeof(Credential) == sizeof(WebCoreAbi::CredentialBase));
static_assert(offsetof(Credential, persistence) == offsetof(WebCoreAbi::CredentialBase, persistence));
static_assert(sizeof(CredentialSdk400) == 88);
static_assert(offsetof(CredentialSdk400, certificateInfo) == 24);

static_assert(sizeof(AuthenticationChallengeBase) == 464);
static_assert(offsetof(AuthenticationChallengeBase, proposedCredential) == 80);
static_assert(offsetof(AuthenticationChallengeBase, previousFailureCount) == 104);
static_assert(offsetof(AuthenticationChallengeBase, failureResponse) == 112);
static_assert(offsetof(AuthenticationChallengeBase, error) == 384);
static_assert(sizeof(AuthenticationChallengeBase616) == 472);
static_assert(offsetof(AuthenticationChallengeBase616, failureResponse) == 112);
static_assert(offsetof(AuthenticationChallengeBase616, error) == 392);
static_assert(sizeof(LegacyAuthenticationChallengeBase) == 448);
static_assert(offsetof(LegacyAuthenticationChallengeBase, proposedCredential) == 72);
static_assert(offsetof(LegacyAuthenticationChallengeBase, previousFailureCount) == 96);
static_assert(offsetof(LegacyAuthenticationChallengeBase, failureResponse) == 104);
static_assert(offsetof(LegacyAuthenticationChallengeBase, error) == 360);
static_assert(sizeof(AuthenticationChallengeBaseSdk400) == 560);
static_assert(offsetof(AuthenticationChallengeBaseSdk400, proposedCredential) == 96);
static_assert(offsetof(AuthenticationChallengeBaseSdk400, previousFailureCount) == 184);
static_assert(offsetof(AuthenticationChallengeBaseSdk400, failureResponse) == 192);
static_assert(offsetof(AuthenticationChallengeBaseSdk400, error) == 472);
static_assert(offsetof(AuthenticationClient::VTable, ref) == 56);
static_assert(sizeof(LegacyAuthenticationChallenge) == 504);
static_assert(offsetof(LegacyAuthenticationChallenge, authenticationClient) == 448);
static_assert(offsetof(LegacyAuthenticationChallenge, isInMainFrame) == 457);
static_assert(offsetof(LegacyAuthenticationChallenge, requestURL) == 464);
static_assert(sizeof(AuthenticationChallengeSdk400) == 616);
static_assert(offsetof(AuthenticationChallengeSdk400, authenticationClient) == 560);
static_assert(offsetof(AuthenticationChallengeSdk400, isInMainFrame) == 569);
static_assert(offsetof(AuthenticationChallengeSdk400, requestURL) == 576);
static_assert(sizeof(AuthenticationChallenge) == 520);
static_assert(offsetof(AuthenticationChallenge, authenticationClient) == 464);
static_assert(offsetof(AuthenticationChallenge, isInMainFrame) == 473);
static_assert(offsetof(AuthenticationChallenge, requestURL) == 480);
static_assert(sizeof(AuthenticationChallenge616) == 520);
static_assert(offsetof(AuthenticationChallenge616, isForMainResource) == 472);
static_assert(offsetof(AuthenticationChallenge616, isInMainFrame) == 473);
static_assert(offsetof(AuthenticationChallenge616, requestURL) == 480);

}  // namespace NKWebKit::NetworkAbi

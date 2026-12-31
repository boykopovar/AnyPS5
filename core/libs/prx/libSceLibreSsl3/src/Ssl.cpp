#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Reference.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

constexpr std::uint16_t Tls1Version = 0x0301;
constexpr std::uint16_t Tls11Version = 0x0302;
constexpr std::uint16_t Tls12Version = 0x0303;
constexpr std::uint16_t Tls13Version = 0x0304;
constexpr std::uint16_t Dtls1Version = 0xfeff;
constexpr std::uint16_t Dtls12Version = 0xfefd;

std::uint16_t TlsVersion(std::uint16_t dtlsVersion) {
    if (dtlsVersion == Dtls1Version) return Tls11Version;
    if (dtlsVersion == Dtls12Version) return Tls12Version;
    return 0;
}

std::uint16_t DtlsVersion(std::uint16_t tlsVersion) {
    if (tlsVersion == Tls11Version) return Dtls1Version;
    if (tlsVersion == Tls12Version) return Dtls12Version;
    return 0;
}

int SetVersionBound(const LibreSsl3SslMethod& method, std::uint16_t version, bool minimum, std::uint16_t otherBound,
                    std::uint16_t& tlsVersion, std::uint16_t& protoVersion) {
    if (version == 0) {
        tlsVersion = minimum ? method.minTlsVersion : method.maxTlsVersion;
        protoVersion = 0;
        return 1;
    }
    const bool dtls = method.dtls != 0;
    const auto requested = dtls ? TlsVersion(version) : version;
    if (requested == 0) return 0;
    const auto low = minimum ? requested : otherBound;
    const auto high = minimum ? otherBound : requested;
    if (method.minTlsVersion > method.maxTlsVersion || low > high) return 0;
    if (low > method.maxTlsVersion || high < method.minTlsVersion) return 0;
    const auto bound = minimum ? std::max(low, method.minTlsVersion) : std::min(high, method.maxTlsVersion);
    const auto proto = dtls ? DtlsVersion(bound) : bound;
    if (dtls && proto == 0) return 0;
    tlsVersion = bound;
    protoVersion = proto;
    return 1;
}

template <typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&destination, source, sizeof(T));
    errno = savedErrno;
    return ok;
}

void CopyGuestBytesIn(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

void CopyGuestBytesOut(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template <typename T>
T ReadGuest(const T* source, const char* function) {
    T value{};
    CopyGuestBytesIn(&value, source, sizeof(T), function);
    return value;
}

template <typename T>
void WriteGuest(T* destination, const std::type_identity_t<T>& value, const char* function) {
    CopyGuestBytesOut(destination, &value, sizeof(T), function);
}

template <typename TObject, typename TField>
TField ReadField(const TObject* object, TField TObject::* field, const char* function) {
    return ReadGuest(&(object->*field), function);
}

template <typename TObject, typename TField>
void WriteField(TObject* object, TField TObject::* field, const std::type_identity_t<TField>& value,
                const char* function) {
    WriteGuest(&(object->*field), value, function);
}

bool ParentContext(const LibreSsl3SslCtx* context, const char* function) {
    const void* method = ReadField(context, &LibreSsl3SslCtx::method, function);
    return method == TLS_client_method_nid_postfix() || method == SSLv23_server_method_nid_postfix() ||
           method == DTLSv1_client_method_nid_postfix() || method == DTLSv1_server_method_nid_postfix();
}

bool ValidGuestAlpnList(const std::uint8_t* list, std::uint32_t length, const char* function) {
    std::array<std::uint8_t, 4096> chunk;
    std::uint32_t next = 0;
    for (std::uint32_t offset = 0; offset < length;) {
        const auto size = std::min<std::uint32_t>(chunk.size(), length - offset);
        CopyGuestBytesIn(chunk.data(), list + offset, size, function);
        offset += size;
        while (next < offset) {
            const std::uint32_t nameLength = chunk[next - (offset - size)];
            if (nameLength == 0 || nameLength > length - next - 1)
                return false;
            next += nameLength + 1;
        }
    }
    return true;
}

template <typename TLength>
int ReplaceAlpnList(std::uint8_t** list, TLength* listLength, const std::uint8_t* protos, std::uint32_t protosLength,
                    const char* function) {
    auto* const previous = ReadGuest(list, function);
    WriteGuest(list, nullptr, function);
    WriteGuest(listLength, 0, function);
    free_nid_postfix(previous);
    if (protosLength == 0)
        return 0;
    auto* copy = static_cast<std::uint8_t*>(malloc_nid_postfix(protosLength));
    if (!copy)
        return 1;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(copy, protos, protosLength);
    errno = savedErrno;
    if (!copied) {
        free_nid_postfix(copy);
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
    WriteGuest(list, copy, function);
    WriteGuest(listLength, protosLength, function);
    return 0;
}

LibreSslSslInternal* ParentInternal(LibreSsl3Ssl* ssl, const char* function) {
    return ReadField(reinterpret_cast<const LibreSslSsl*>(ssl), &LibreSslSsl::internal, function);
}

int SetContextVersionBound(LibreSsl3SslCtx* context, std::uint16_t version, bool minimum, const char* function) {
    if (context && ParentContext(context, function)) {
        auto* const parent = reinterpret_cast<LibreSslCtx*>(context);
        const auto* parentMethod = static_cast<const LibreSslMethod*>(ReadField(parent, &LibreSslCtx::method, function));
        const LibreSslMethodInternal* methodInternal = ReadField(parentMethod, &LibreSslMethod::internal, function);
        const std::uint16_t methodLow = ReadField(methodInternal, &LibreSslMethodInternal::minVersion, function);
        const bool dtls = TlsVersion(methodLow) != 0;
        const auto tlsEquivalent = [dtls](std::uint16_t value) { return dtls ? TlsVersion(value) : value; };
        const LibreSsl3SslMethod range{dtls, 0, 0, tlsEquivalent(methodLow),
                                       tlsEquivalent(ReadField(methodInternal, &LibreSslMethodInternal::maxVersion, function))};
        LibreSslCtxInternal* const internal = ReadField(parent, &LibreSslCtx::internal, function);
        std::uint16_t low = tlsEquivalent(ReadField(internal, &LibreSslCtxInternal::minVersion, function));
        std::uint16_t high = tlsEquivalent(ReadField(internal, &LibreSslCtxInternal::maxVersion, function));
        std::uint16_t protoVersion = 0;
        const int result = minimum ? SetVersionBound(range, version, true, high, low, protoVersion)
                                   : SetVersionBound(range, version, false, low, high, protoVersion);
        if (!result) return 0;
        const std::uint16_t bound = minimum ? low : high;
        WriteField(internal, minimum ? &LibreSslCtxInternal::minVersion : &LibreSslCtxInternal::maxVersion,
                   dtls ? DtlsVersion(bound) : bound, function);
        return 1;
    }
    const auto* method =
        context ? static_cast<const LibreSsl3SslMethod*>(ReadField(context, &LibreSsl3SslCtx::method, function)) : nullptr;
    if (!method)
        throw std::invalid_argument(std::string(function) + " requires a context with a method");
    const LibreSsl3SslMethod methodCopy = ReadGuest(method, function);
    static_assert(offsetof(LibreSsl3SslCtx, maxProtoVersion) - offsetof(LibreSsl3SslCtx, minTlsVersion) == 3 * sizeof(std::uint16_t));
    std::array<std::uint16_t, 4> versions{};
    CopyGuestBytesIn(versions.data(), &context->minTlsVersion, sizeof(versions), function);
    auto& [minTls, maxTls, minProto, maxProto] = versions;
    const int result = minimum ? SetVersionBound(methodCopy, version, true, maxTls, minTls, minProto)
                               : SetVersionBound(methodCopy, version, false, minTls, maxTls, maxProto);
    if (!result) return 0;
    CopyGuestBytesOut(&context->minTlsVersion, versions.data(), sizeof(versions), function);
    return 1;
}

template <typename T>
int RetainGuest(T* object, const char* function) {
    std::int32_t* const references = &object->references;
    std::int32_t current{};
    if (!CopyGuestInPreservingErrno(current, references) || !GuestWritable_nid_no_patch(references, sizeof(current)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return Retain_nid_no_patch(*references);
}

const LibreSslSession* ParentSession(const LibreSsl3Ssl* ssl, const char* function) {
    return static_cast<const LibreSslSession*>(ReadField(reinterpret_cast<const LibreSslSsl*>(ssl), &LibreSslSsl::session, function));
}

void FreeZero(void* data, std::size_t length) {
    if (!data)
        return;
    auto* bytes = static_cast<volatile unsigned char*>(data);
    for (std::size_t i = 0; i < length; ++i)
        bytes[i] = 0;
    free_nid_postfix(data);
}

bool ParentLayout(const LibreSsl3Ssl* ssl, const char* function) {
    const LibreSsl3SslMethod* method = ReadField(ssl, &LibreSsl3Ssl::method, function);
    return method != nullptr && method != TLS_method_nid_postfix();
}

} // namespace

extern "C" {

int APS5_VABI SSL_up_ref_nid_postfix(LibreSslSsl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_up_ref requires an SSL");
    return RetainGuest(ssl, __func__);
}

const LibreSsl3SslMethod* APS5_VABI TLS_method_nid_postfix() {
    static constexpr LibreSsl3SslMethod method{0, 1, Tls13Version, Tls1Version, Tls13Version};
    return &method;
}

const LibreSsl3SslMethod* APS5_VABI TLS_server_method_nid_postfix() {
    return TLS_method_nid_postfix();
}

void* LibreSslNewContext_nid_no_patch(const void* method);

void* APS5_VABI libreSsl3NewContext_nid_no_patch(const void* method) {
    if (method == TLS_method_nid_postfix()) NotImplemented_nid_no_patch("SSL_CTX_new with the libSceLibreSsl3 TLS_method");
    return LibreSslNewContext_nid_no_patch(method);
}
APS5_EXPORT("lhgt7StD7RM", libreSsl3NewContext_nid_no_patch);

void APS5_VABI SSL_set_info_callback_nid_postfix(LibreSsl3Ssl* ssl, LibreSsl3InfoCallback callback) {
    if (!ssl)
        throw std::invalid_argument("SSL_set_info_callback requires an SSL");
    if (ParentLayout(ssl, __func__)) {
        WriteField(ParentInternal(ssl, __func__), &LibreSslSslInternal::infoCallback, reinterpret_cast<void*>(callback), __func__);
        return;
    }
    WriteField(ssl, &LibreSsl3Ssl::infoCallback, reinterpret_cast<void*>(callback), __func__);
}

int APS5_VABI SSL_set_alpn_protos_nid_postfix(LibreSsl3Ssl* ssl, const std::uint8_t* protos, std::uint32_t protosLength) {
    if (!ssl)
        throw std::invalid_argument("SSL_set_alpn_protos requires an SSL");
    if (!protos)
        protosLength = 0;
    if (protosLength > 0 && !ValidGuestAlpnList(protos, protosLength, __func__))
        return 1;
    if (ParentLayout(ssl, __func__)) {
        auto* const internal = reinterpret_cast<unsigned char*>(ParentInternal(ssl, __func__));
        return ReplaceAlpnList(reinterpret_cast<std::uint8_t**>(internal + SslLayout::InternalAlpnList),
                               reinterpret_cast<unsigned int*>(internal + SslLayout::InternalAlpnListLength), protos,
                               protosLength, __func__);
    }
    return ReplaceAlpnList(&ssl->alpnClientProtoList, &ssl->alpnClientProtoListLength, protos, protosLength, __func__);
}

int APS5_VABI SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(LibreSsl3SslCtx* context, const std::uint8_t* protos, std::uint32_t protosLength) {
    if (!context)
        GuestFault_nid_no_patch(__func__);
    if (!protos)
        protosLength = 0;
    if (protosLength > 0 && !ValidGuestAlpnList(protos, protosLength, __func__))
        return 1;
    if (ParentContext(context, __func__)) {
        auto* const internal = ReadField(reinterpret_cast<const LibreSslCtx*>(context), &LibreSslCtx::internal, __func__);
        return ReplaceAlpnList(&internal->alpnClientProtoList, &internal->alpnClientProtoListLen, protos, protosLength, __func__);
    }
    return ReplaceAlpnList(&context->alpnClientProtoList, &context->alpnClientProtoListLength, protos, protosLength, __func__);
}

int APS5_VABI SSL_is_quic_nid_postfix(const LibreSsl3Ssl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_is_quic requires an SSL");
    if (ParentLayout(ssl, __func__))
        return 0;
    return ReadField(ssl, &LibreSsl3Ssl::quicMethod, __func__) != nullptr ? 1 : 0;
}

int APS5_VABI SSL_set_quic_transport_params_nid_postfix(LibreSsl3Ssl* ssl, const std::uint8_t* params, std::size_t paramsLength) {
    if (!ssl)
        throw std::invalid_argument("SSL_set_quic_transport_params requires an SSL");
    if (!params && paramsLength > 0)
        throw std::invalid_argument("SSL_set_quic_transport_params requires parameters for a non-zero length");
    if (ParentLayout(ssl, __func__))
        NotImplemented_nid_no_patch("SSL_set_quic_transport_params on a libSceLibreSsl connection");
    auto* const oldParams = ReadField(ssl, &LibreSsl3Ssl::quicTransportParams, __func__);
    const auto oldLength = ReadField(ssl, &LibreSsl3Ssl::quicTransportParamsLength, __func__);
    WriteField(ssl, &LibreSsl3Ssl::quicTransportParams, static_cast<std::uint8_t*>(nullptr), __func__);
    WriteField(ssl, &LibreSsl3Ssl::quicTransportParamsLength, std::size_t{0}, __func__);
    FreeZero(oldParams, oldLength);
    auto* copy = static_cast<std::uint8_t*>(malloc_nid_postfix(paramsLength));
    if (!copy)
        return 0;
    const int savedErrno = errno;
    const bool copied = paramsLength == 0 || GuestCopyIn_nid_no_patch(copy, params, paramsLength);
    errno = savedErrno;
    if (!copied) {
        FreeZero(copy, paramsLength);
        GuestFault_nid_no_patch(__func__);
    }
    WriteField(ssl, &LibreSsl3Ssl::quicTransportParams, copy, __func__);
    WriteField(ssl, &LibreSsl3Ssl::quicTransportParamsLength, paramsLength, __func__);
    return 1;
}

int APS5_VABI SSL_SESSION_up_ref_nid_postfix(LibreSsl3SslSession* session) {
    if (!session)
        throw std::invalid_argument("SSL_SESSION_up_ref requires a session");
    return RetainGuest(session, __func__);
}

int APS5_VABI SSL_set_session_nid_disambig1_nid_postfix(LibreSslSsl* ssl, LibreSsl3SslSession* session) {
    if (session) NotImplemented_nid_no_patch("SSL_set_session with a libSceLibreSsl3 session");
    if (!ssl) APS5_INVALID_ARG_EX;
    LibreSslClearSession_nid_no_patch(ssl);
    return 1;
}

LibreSsl3SslSession* APS5_VABI SSL_get1_session_nid_disambig1_nid_postfix(LibreSsl3Ssl* ssl) {
    if (!ssl) APS5_INVALID_ARG_EX;
    if (ParentLayout(ssl, __func__)) {
        if (ParentSession(ssl, __func__) == nullptr) return nullptr;
        NotImplemented_nid_no_patch("SSL_get1_session of a libSceLibreSsl session");
    }
    auto* const session = static_cast<LibreSsl3SslSession*>(ReadField(ssl, &LibreSsl3Ssl::session, __func__));
    if (!session) return nullptr;
    SSL_SESSION_up_ref_nid_postfix(session);
    return session;
}

LibreSsl3X509* APS5_VABI SSL_get_peer_certificate_nid_disambig1_nid_postfix(const LibreSsl3Ssl* ssl) {
    if (!ssl) return nullptr;
    if (ParentLayout(ssl, __func__)) {
        const LibreSslSession* session = ParentSession(ssl, __func__);
        if (session == nullptr || ReadField(session, &LibreSslSession::peer, __func__) == nullptr) return nullptr;
        NotImplemented_nid_no_patch("SSL_get_peer_certificate of a libSceLibreSsl session");
    }
    const auto* const session = static_cast<const LibreSsl3SslSession*>(ReadField(ssl, &LibreSsl3Ssl::session, __func__));
    if (!session) return nullptr;
    auto* const certificate = static_cast<LibreSsl3X509*>(ReadField(session, &LibreSsl3SslSession::peerCert, __func__));
    if (!certificate) return nullptr;
    X509_up_ref_nid_postfix(certificate);
    return certificate;
}

const char* APS5_VABI SSL_get_version_nid_postfix(const LibreSsl3Ssl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_get_version requires an SSL");
    switch (ReadField(ssl, &LibreSsl3Ssl::version, __func__)) {
    case Tls1Version: return "TLSv1";
    case Tls11Version: return "TLSv1.1";
    case Tls12Version: return "TLSv1.2";
    case Tls13Version: return "TLSv1.3";
    case Dtls1Version: return "DTLSv1";
    case Dtls12Version: return "DTLSv1.2";
    default: return "unknown";
    }
}

void* APS5_VABI SSL_get_wbio_nid_disambig1_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_get_wbio requires an SSL");
    return ReadField(ssl, &LibreSslSsl::wbio, __func__);
}

void* APS5_VABI SSL_get_rbio_nid_disambig1_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_get_rbio requires an SSL");
    return ReadField(ssl, &LibreSslSsl::rbio, __func__);
}

int APS5_VABI SSL_version_nid_disambig1_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl)
        throw std::invalid_argument("SSL_version requires an SSL");
    return ReadField(ssl, &LibreSslSsl::version, __func__);
}

int APS5_VABI SSL_CTX_set_min_proto_version_nid_postfix(LibreSsl3SslCtx* context, std::uint16_t version) {
    return SetContextVersionBound(context, version, true, __func__);
}

int APS5_VABI SSL_CTX_set_max_proto_version_nid_postfix(LibreSsl3SslCtx* context, std::uint16_t version) {
    return SetContextVersionBound(context, version, false, __func__);
}

std::int64_t APS5_VABI SSL_CTX_set_timeout_nid_postfix(LibreSsl3SslCtx* context, std::int64_t timeout) {
    if (!context) return 0;
    const auto* method = ReadField(context, &LibreSsl3SslCtx::method, __func__);
    if (method == TLS_method_nid_postfix()) {
        const auto previous = ReadField(context, &LibreSsl3SslCtx::sessionTimeout, __func__);
        WriteField(context, &LibreSsl3SslCtx::sessionTimeout, timeout, __func__);
        return previous;
    }
    auto* parent = reinterpret_cast<LibreSslCtx*>(context);
    const auto previous = ReadField(parent, &LibreSslCtx::sessionTimeout, __func__);
    WriteField(parent, &LibreSslCtx::sessionTimeout, timeout, __func__);
    return previous;
}

int APS5_VABI SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(const LibreSsl3SslCtx* context) {
    if (!context)
        throw std::invalid_argument("SSL_CTX_get_verify_mode requires a context");
    const auto* method = ReadField(context, &LibreSsl3SslCtx::method, __func__);
    if (method == TLS_method_nid_postfix())
        return ReadField(context, &LibreSsl3SslCtx::verifyMode, __func__);
    return ReadField(reinterpret_cast<const LibreSslCtx*>(context), &LibreSslCtx::verifyMode, __func__);
}

int APS5_VABI SSL_CTX_set_quic_method_nid_postfix(LibreSsl3SslCtx* context, const void* quicMethod) {
    const auto* method =
        context ? static_cast<const LibreSsl3SslMethod*>(ReadField(context, &LibreSsl3SslCtx::method, __func__)) : nullptr;
    if (!method)
        throw std::invalid_argument("SSL_CTX_set_quic_method requires a context with a method");
    if (ReadGuest(&method->dtls, __func__)) return 0;
    WriteField(context, &LibreSsl3SslCtx::quicMethod, quicMethod, __func__);
    return 1;
}

std::size_t APS5_VABI SSL_get_client_random_nid_postfix(const LibreSsl3Ssl* ssl, unsigned char* out, std::size_t maxOut) {
    constexpr std::size_t randomSize = sizeof(LibreSsl3Ssl3State::clientRandom);
    if (!out) return randomSize;
    if (!ssl)
        throw std::invalid_argument("SSL_get_client_random requires an SSL");
    const auto length = std::min(randomSize, maxOut);
    if (length == 0) return 0;
    const auto* state = ParentLayout(ssl, __func__)
        ? static_cast<const LibreSsl3Ssl3State*>(ReadField(reinterpret_cast<const LibreSslSsl*>(ssl), &LibreSslSsl::s3, __func__))
        : ReadField(ssl, &LibreSsl3Ssl::s3, __func__);
    if (!state)
        throw std::invalid_argument("SSL_get_client_random requires SSL3 state");
    std::array<unsigned char, randomSize> random;
    CopyGuestBytesIn(random.data(), state->clientRandom, random.size(), __func__);
    CopyGuestBytesOut(out, random.data(), length, __func__);
    return length;
}

void APS5_VABI SSL_CTX_set_keylog_callback_nid_postfix(LibreSsl3SslCtx* context, LibreSsl3KeylogCallback callback) {
    if (!context)
        throw std::invalid_argument("SSL_CTX_set_keylog_callback requires a context");
    if (ParentContext(context, __func__)) return;
    WriteField(context, &LibreSsl3SslCtx::keylogCallback, reinterpret_cast<void*>(callback), __func__);
}

}

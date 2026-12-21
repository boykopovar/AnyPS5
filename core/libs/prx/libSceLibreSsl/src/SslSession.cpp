#include "prx/libSceLibreSsl/include/Api.hpp"
#include <cstddef>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <cerrno>

static_assert(sizeof(LibreSslCertKey) == 24);
static_assert(offsetof(LibreSslCertKey, privatekey) == 8);
static_assert(sizeof(LibreSslCert) == 256);
static_assert(sizeof(LibreSslSession) == 232);
static_assert(offsetof(LibreSslSession, cipher) == 168);

namespace {

const LibreSslSsl& Connection(const LibreSslSsl* ssl, const char* function) {
    if (!ssl) GuestFault_nid_no_patch(function);
    return *ssl;
}

LibreSslSession* Session(const LibreSslSsl* ssl, const char* function) {
    return static_cast<LibreSslSession*>(Connection(ssl, function).session);
}

const LibreSslCertKey* CurrentKey(const LibreSslSsl* ssl, const char* function) {
    const LibreSslCert* cert = static_cast<const LibreSslCert*>(Connection(ssl, function).cert);
    if (!cert) return nullptr;
    if (!cert->key) GuestFault_nid_no_patch(function);
    return cert->key;
}

template <typename T>
T CopyGuestRecord(const T* source, const char* function) {
    T value {};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return value;
}

template <typename T>
T& ValidatedGuest(T* object, const char* function) {
    CopyGuestRecord(object, function);
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(object, sizeof(T));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(function);
    return *object;
}

}

extern "C" {

LibreSslSession* APS5_VABI SSL_get_session_nid_postfix(const LibreSslSsl* ssl) {
    return Session(ssl, __func__);
}

LibreSslSession* APS5_VABI SSL_get1_session_nid_postfix(LibreSslSsl* ssl) {
    LibreSslSession* session = Session(ssl, __func__);
    if (session) std::atomic_ref<std::int32_t>(session->references).fetch_add(1);
    return session;
}

LibreSslX509* APS5_VABI SSL_get_peer_certificate_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl) return nullptr;
    const LibreSslSession* session = Session(ssl, __func__);
    if (!session) return nullptr;
    auto* peer = static_cast<LibreSslX509*>(session->peer);
    if (!peer) return nullptr;
    std::atomic_ref<std::int32_t>(peer->references).fetch_add(1);
    return peer;
}

void APS5_VABI SSL_SESSION_free_nid_postfix(LibreSslSession* session) {
    if (!session) return;
    LibreSslSession& record = ValidatedGuest(session, __func__);
    if (std::atomic_ref<std::int32_t>(record.references).fetch_sub(1) > 1) return;
    if (record.peer) NotImplemented_nid_no_patch("SSL_SESSION_free: peer certificate");
    if (record.ciphers) NotImplemented_nid_no_patch("SSL_SESSION_free: shared cipher list");
    if (record.internal) NotImplemented_nid_no_patch("SSL_SESSION_free: session internals");
    free_nid_postfix(record.tlsextHostname);
    free_nid_postfix(record.tlsextTick);
    free_nid_postfix(session);
}

void LibreSslClearSession_nid_no_patch(LibreSslSsl* ssl) {
    SSL_SESSION_free_nid_postfix(static_cast<LibreSslSession*>(ssl->session));
    ssl->session = nullptr;
}

int APS5_VABI SSL_set_session_nid_postfix(LibreSslSsl* ssl, LibreSslSession* session) {
    if (!ssl) APS5_INVALID_ARG_EX;
    LibreSslSsl& connection = ValidatedGuest(ssl, __func__);
    if (!session) {
        SSL_SESSION_free_nid_postfix(static_cast<LibreSslSession*>(connection.session));
        connection.session = nullptr;
        return 1;
    }
    LibreSslSession& record = ValidatedGuest(session, __func__);
    auto* const previous = static_cast<LibreSslSession*>(connection.session);
    if (previous) ValidatedGuest(previous, __func__);
    std::atomic_ref<std::int32_t>(record.references).fetch_add(1);
    SSL_SESSION_free_nid_postfix(previous);
    connection.session = session;
    connection.verifyResult = record.verifyResult;
    return 1;
}

const void* APS5_VABI SSL_get_current_cipher_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslSession* session = Session(ssl, __func__);
    return session ? session->cipher : nullptr;
}

void* APS5_VABI SSL_get_certificate_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslCertKey* key = CurrentKey(ssl, __func__);
    return key ? key->x509 : nullptr;
}

void* APS5_VABI SSL_get_privatekey_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslCertKey* key = CurrentKey(ssl, __func__);
    return key ? key->privatekey : nullptr;
}

}

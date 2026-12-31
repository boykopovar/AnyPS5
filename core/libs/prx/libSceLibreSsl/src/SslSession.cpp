#include "prx/libSceLibreSsl/include/Api.hpp"
#include <cstddef>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <atomic>

static_assert(sizeof(LibreSslCertKey) == 24);
static_assert(offsetof(LibreSslCertKey, privatekey) == 8);
static_assert(sizeof(LibreSslCert) == 256);
static_assert(sizeof(LibreSslSession) == 232);
static_assert(offsetof(LibreSslSession, cipher) == 168);

namespace {

template <typename T>
T ReadField(const T* source, const char* function) {
    T value{};
    if (!source || !GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

template <typename T>
void WriteField(T* destination, const T& value, const char* function) {
    if (!destination || !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

std::int32_t AtomicAddRef(std::int32_t* references, std::int32_t delta, const char* function) {
    const GuestArena::HostWrite write(references, sizeof(*references));
    if (!write.Open() || !GuestWritable_nid_no_patch(references, sizeof(*references))) GuestFault_nid_no_patch(function);
    return std::atomic_ref<std::int32_t>(*references).fetch_add(delta);
}

LibreSslSession* Session(const LibreSslSsl* ssl, const char* function) {
    return static_cast<LibreSslSession*>(ReadField(ssl ? &ssl->session : nullptr, function));
}

const LibreSslCertKey* CurrentKey(const LibreSslSsl* ssl, const char* function) {
    const LibreSslCert* cert = static_cast<const LibreSslCert*>(ReadField(ssl ? &ssl->cert : nullptr, function));
    if (!cert) return nullptr;
    const LibreSslCertKey* key = ReadField(&cert->key, function);
    if (!key) GuestFault_nid_no_patch(function);
    return key;
}

}

extern "C" {

LibreSslSession* APS5_VABI SSL_get_session_nid_postfix(const LibreSslSsl* ssl) {
    return Session(ssl, __func__);
}

LibreSslSession* APS5_VABI SSL_get1_session_nid_postfix(LibreSslSsl* ssl) {
    LibreSslSession* session = Session(ssl, __func__);
    if (session) AtomicAddRef(&session->references, 1, __func__);
    return session;
}

LibreSslX509* APS5_VABI SSL_get_peer_certificate_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl) return nullptr;
    const LibreSslSession* session = Session(ssl, __func__);
    if (!session) return nullptr;
    auto* peer = static_cast<LibreSslX509*>(ReadField(&session->peer, __func__));
    if (!peer) return nullptr;
    AtomicAddRef(&peer->references, 1, __func__);
    return peer;
}

void APS5_VABI SSL_SESSION_free_nid_postfix(LibreSslSession* session) {
    if (!session) return;
    if (AtomicAddRef(&session->references, -1, __func__) > 1) return;
    const LibreSslSession local = ReadField(session, __func__);
    if (local.peer) NotImplemented_nid_no_patch("SSL_SESSION_free: peer certificate");
    if (local.ciphers) NotImplemented_nid_no_patch("SSL_SESSION_free: shared cipher list");
    if (local.internal) NotImplemented_nid_no_patch("SSL_SESSION_free: session internals");
    free_nid_postfix(local.tlsextHostname);
    free_nid_postfix(local.tlsextTick);
    free_nid_postfix(session);
}

void LibreSslClearSession_nid_no_patch(LibreSslSsl* ssl) {
    if (!ssl) GuestFault_nid_no_patch(__func__);
    SSL_SESSION_free_nid_postfix(static_cast<LibreSslSession*>(ReadField(&ssl->session, __func__)));
    void* cleared = nullptr;
    WriteField(&ssl->session, cleared, __func__);
}

int APS5_VABI SSL_set_session_nid_postfix(LibreSslSsl* ssl, LibreSslSession* session) {
    if (!ssl) APS5_INVALID_ARG_EX;
    if (!session) {
        LibreSslClearSession_nid_no_patch(ssl);
        return 1;
    }
    AtomicAddRef(&session->references, 1, __func__);
    const auto verifyResult = ReadField(&session->verifyResult, __func__);
    SSL_SESSION_free_nid_postfix(static_cast<LibreSslSession*>(ReadField(&ssl->session, __func__)));
    void* nextSession = session;
    WriteField(&ssl->session, nextSession, __func__);
    WriteField(&ssl->verifyResult, verifyResult, __func__);
    return 1;
}

const void* APS5_VABI SSL_get_current_cipher_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslSession* session = Session(ssl, __func__);
    return session ? ReadField(&session->cipher, __func__) : nullptr;
}

void* APS5_VABI SSL_get_certificate_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslCertKey* key = CurrentKey(ssl, __func__);
    return key ? ReadField(&key->x509, __func__) : nullptr;
}

void* APS5_VABI SSL_get_privatekey_nid_postfix(const LibreSslSsl* ssl) {
    const LibreSslCertKey* key = CurrentKey(ssl, __func__);
    return key ? ReadField(&key->privatekey, __func__) : nullptr;
}

}

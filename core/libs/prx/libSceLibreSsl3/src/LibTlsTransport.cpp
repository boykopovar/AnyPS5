/* Derived from LibreSSL 4.0.0 libtls tls_server.c, tls.c and tls_client.c at
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libtls/tls_server.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libtls/tls.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libtls/tls_client.c */
/* Altered: TLS roles, server context creation and the socket I/O use mbedTLS and guest descriptors instead of libssl. */
/* $OpenBSD: tls_server.c,v 1.51 2024/03/26 08:54:48 joshua Exp $ */
/*
 * Copyright (c) 2014 Joel Sing <jsing@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#include "prx/libSceLibreSsl3/include/LibTls.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Cipher.hpp"
#include "prx/libSceLibreSsl/include/CipherList.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/include/Api.hpp"

#ifdef _WIN32
#include <winsock2.h>
#else
#include <cerrno>
#include <sys/socket.h>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "prx/libSceSsl/MbedSocketIo.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr std::int64_t WantPollIn = -2;
constexpr std::int64_t WantPollOut = -3;
constexpr std::size_t TransferChunkSize = 16 * 1024;
constexpr std::uint32_t TlsProtocol12 = 0x08;
constexpr std::uint32_t TlsProtocol13 = 0x10;
constexpr int SecurityLevelMinimumBits = 80;
constexpr std::uint64_t CipherAuthNull = 0x4;
constexpr std::uint64_t CipherMacMd5 = 0x1;

std::vector<unsigned char> NulTerminated(const unsigned char* data, std::size_t length) {
    std::vector<unsigned char> buffer(data, data + length);
    if (buffer.empty() || buffer.back() != 0) buffer.push_back(0);
    return buffer;
}

bool OfferedAtDefaultSecurityLevel(const LibreSsl3Cipher& cipher) {
    return cipher.strengthBits >= SecurityLevelMinimumBits && (cipher.authentication & CipherAuthNull) == 0 &&
        (cipher.mac & CipherMacMd5) == 0;
}

std::vector<int> CipherSuites(const char* rules) {
    std::vector<int> suites;
    LibreSslStack* list = nullptr;
    LibreSslStack* byId = nullptr;
    suites.reserve(LibreSslCipherCount_nid_no_patch() + 4);
    if (!LibreSslCreateCipherList_nid_no_patch(&list, &byId, rules, true))
        return {};
    for (int index = 0; index < list->num; ++index) {
        const auto* cipher = reinterpret_cast<const LibreSsl3Cipher*>(list->data[index]);
        if (OfferedAtDefaultSecurityLevel(*cipher))
            suites.push_back(static_cast<int>(SSL_CIPHER_get_id_nid_postfix(cipher) & 0xffff));
    }
    sk_free_nid_postfix(list);
    sk_free_nid_postfix(byId);
    suites.push_back(0);
    return suites;
}

struct Session {
    std::mutex mutex;
    std::shared_ptr<void> socketOwner;
    std::uintptr_t socket;
    bool verifyName;
    bool connected = false;
    bool handshaken = false;
    bool closed = false;
    bool closing = false;
    bool pendingOutput = false;
    bool closeNotifyQueued = false;
    bool failed = false;
    bool peerCloseNotify = false;
    bool eofWithoutCloseNotify = false;
    int hostError = 0;
    std::size_t queuedWrite = 0;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_ssl_config config;
    std::vector<int> suites;
    mbedtls_ssl_context ssl;
    mbedtls_x509_crt authorities;
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;

    Session(std::shared_ptr<void> owner, std::uintptr_t native, bool nameVerification)
        : socketOwner(std::move(owner)), socket(native), verifyName(nameVerification) {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_ssl_config_init(&config);
        mbedtls_ssl_init(&ssl);
        mbedtls_x509_crt_init(&authorities);
        mbedtls_x509_crt_init(&certificate);
        mbedtls_pk_init(&key);
    }

    ~Session() {
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&config);
        mbedtls_x509_crt_free(&authorities);
        mbedtls_x509_crt_free(&certificate);
        mbedtls_pk_free(&key);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
    }

    static int Send(void* argument, const unsigned char* buffer, std::size_t length) {
        auto& session = *static_cast<Session*>(argument);
        const int result = MbedSocketIo::Send(session.socketOwner, session.socket, session.hostError, buffer, length);
        if (result >= 0) session.pendingOutput = static_cast<std::size_t>(result) < std::min<std::size_t>(length, INT_MAX);
        else if (result == MBEDTLS_ERR_SSL_WANT_WRITE) session.pendingOutput = true;
        return result;
    }

    static int Receive(void* argument, unsigned char* buffer, std::size_t length) {
        auto& session = *static_cast<Session*>(argument);
        return MbedSocketIo::Receive(session.socketOwner, session.socket, session.hostError, buffer, length);
    }

    static int Verify(void* argument, mbedtls_x509_crt*, int, std::uint32_t* flags) {
        const auto& session = *static_cast<Session*>(argument);
        if (!session.verifyName) *flags &= ~MBEDTLS_X509_BADCERT_CN_MISMATCH;
        return 0;
    }

    int Configure(const TlsTransportConfig& settings, const char* servername) {
        if ((settings.protocols & (TlsProtocol12 | TlsProtocol13)) == 0) return MBEDTLS_ERR_SSL_BAD_CONFIG;
        int result = mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0);
        if (result != 0) return result;
        const bool client = settings.role == TlsRole::Client;
        result = mbedtls_ssl_config_defaults(&config, client ? MBEDTLS_SSL_IS_CLIENT : MBEDTLS_SSL_IS_SERVER,
            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        if (result != 0) return result;
        mbedtls_ssl_conf_authmode(&config, client || settings.verifyClient
            ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
        if (settings.ciphers) {
            suites = CipherSuites(settings.ciphers);
            if (suites.empty()) return MBEDTLS_ERR_SSL_ALLOC_FAILED;
            mbedtls_ssl_conf_ciphersuites(&config, suites.data());
        }
        mbedtls_ssl_conf_verify(&config, Verify, this);
        if ((settings.protocols & TlsProtocol12) != 0) {
            mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        } else {
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
            mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_3);
#else
            return MBEDTLS_ERR_SSL_BAD_CONFIG;
#endif
        }
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
        if ((settings.protocols & TlsProtocol13) != 0) {
            mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_3);
        } else {
            mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        }
#else
        mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
#endif
        if (!client || (settings.cert && settings.certLength) || (settings.key && settings.keyLength)) {
            if (settings.cert && settings.certLength) {
                const auto pem = NulTerminated(settings.cert, settings.certLength);
                result = mbedtls_x509_crt_parse(&certificate, pem.data(), pem.size());
                if (result != 0) return result;
                if (certificate.raw.p == nullptr) return MBEDTLS_ERR_X509_BAD_INPUT_DATA;
            }
            if (settings.key && settings.keyLength) {
                const auto pem = NulTerminated(settings.key, settings.keyLength);
                result = mbedtls_pk_parse_key(&key, pem.data(), pem.size(), nullptr, 0,
                    mbedtls_ctr_drbg_random, &random);
                if (result != 0) return result;
            }
            if (certificate.raw.p == nullptr || mbedtls_pk_get_type(&key) == MBEDTLS_PK_NONE ||
                mbedtls_pk_check_pair(&certificate.pk, &key, mbedtls_ctr_drbg_random, &random) != 0)
                return MBEDTLS_ERR_X509_BAD_INPUT_DATA;
            result = mbedtls_ssl_conf_own_cert(&config, &certificate, &key);
            if (result != 0) return result;
        }
        if (client || settings.verifyClient) {
            std::vector<unsigned char> ca;
            if (settings.ca && settings.caLength) {
                ca.assign(settings.ca, settings.ca + settings.caLength);
            } else {
                const char* const sandbox = sceKernelGetFsSandboxRandomWord();
                if (!sandbox) return MBEDTLS_ERR_X509_FILE_IO_ERROR;
                const std::string path = std::string("/") + sandbox + "/common/cert/CA_LIST.cer";
                const int descriptor = sceKernelOpen(path.c_str(), 0, 0);
                if (descriptor < 0) return MBEDTLS_ERR_X509_FILE_IO_ERROR;
                std::array<char, 16384> buffer{};
                for (;;) {
                    const auto count = sceKernelRead(descriptor, buffer.data(), buffer.size());
                    if (count < 0) {
                        sceKernelClose(descriptor);
                        return MBEDTLS_ERR_X509_FILE_IO_ERROR;
                    }
                    if (count == 0) break;
                    ca.insert(ca.end(), buffer.begin(), buffer.begin() + count);
                }
                sceKernelClose(descriptor);
            }
            if (ca.empty() || ca.back() != 0) ca.push_back(0);
            result = mbedtls_x509_crt_parse(&authorities, ca.data(), ca.size());
            if (result < 0 || authorities.raw.p == nullptr)
                return result < 0 ? result : MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
            mbedtls_ssl_conf_ca_chain(&config, &authorities, nullptr);
        }
        result = mbedtls_ssl_setup(&ssl, &config);
        if (result != 0) return result;
        if (client) {
            if (servername) {
                result = mbedtls_ssl_set_hostname(&ssl, servername);
                if (result != 0) return result;
            } else if (verifyName) {
                return MBEDTLS_ERR_X509_BAD_INPUT_DATA;
            } else {
                result = mbedtls_ssl_set_hostname(&ssl, nullptr);
                if (result != 0) return result;
            }
        }
        mbedtls_ssl_set_bio(&ssl, this, Send, Receive, nullptr);
        connected = true;
        return 0;
    }

    std::int64_t Map(int result) const {
        if (result == MBEDTLS_ERR_SSL_WANT_READ) return WantPollIn;
        if (result == MBEDTLS_ERR_SSL_WANT_WRITE) return WantPollOut;
        return -1;
    }

    std::string Error(int result, const char* operation) const {
        char message[256];
        mbedtls_strerror(result, message, sizeof(message));
        std::string error(operation);
        error += ": ";
        error += message;
        if (hostError) error += ", host socket error " + std::to_string(hostError);
        return error;
    }
};

std::mutex sessionsMutex;
std::unordered_map<TlsContext*, std::shared_ptr<Session>> sessions;

std::shared_ptr<Session> Find(TlsContext* context) {
    std::lock_guard lock(sessionsMutex);
    const auto found = sessions.find(context);
    return found == sessions.end() ? nullptr : found->second;
}

void SetError(TlsContext* context, Session& session, int result, const char* operation) {
    const auto error = session.Error(result, operation);
    TlsTransportSetError_nid_no_patch(context, error.c_str());
}

std::int64_t Handshake(TlsContext* context, Session& session) {
    if (!session.connected || session.closed) {
        TlsTransportSetError_nid_no_patch(context, "context not connected");
        return -1;
    }
    if (session.failed) {
        TlsTransportSetError_nid_no_patch(context, "connection is failed");
        return -1;
    }
    if (session.closing) {
        TlsTransportSetError_nid_no_patch(context, "connection is closing");
        return -1;
    }
    if (session.handshaken) {
        TlsTransportSetError_nid_no_patch(context, "handshake already completed");
        return -1;
    }
    session.hostError = 0;
    const int result = mbedtls_ssl_handshake(&session.ssl);
    if (result == 0) {
        session.handshaken = true;
        return 0;
    }
    const auto mapped = session.Map(result);
    if (mapped == WantPollIn || mapped == WantPollOut) return mapped;
    session.failed = true;
    SetError(context, session, result, "handshake");
    return -1;
}

int CloseResult(TlsContext* context, const Session& session) {
    if (!session.eofWithoutCloseNotify) return 0;
    TlsTransportSetError_nid_no_patch(context, "EOF without close notify");
    return -1;
}

int ValidateServer(const TlsTransportConfig& settings, char* error, std::size_t length) {
    const auto fail = [error, length](const char* message) {
        std::snprintf(error, length, "%s", message);
        return -1;
    };
    const bool haveCert = settings.cert && settings.certLength;
    const bool haveKey = settings.key && settings.keyLength;
    if (!haveCert && !haveKey) return fail("private/public key mismatch");
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&random);
    mbedtls_x509_crt_init(&certificate);
    mbedtls_pk_init(&key);
    const auto certPem = haveCert ? NulTerminated(settings.cert, settings.certLength)
                                  : std::vector<unsigned char>();
    const auto keyPem = haveKey ? NulTerminated(settings.key, settings.keyLength)
                                : std::vector<unsigned char>();
    int outcome = 0;
    if (mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) != 0) {
        outcome = fail("failed to read private key");
    } else if (haveCert && (mbedtls_x509_crt_parse(&certificate, certPem.data(), certPem.size()) != 0 ||
                            certificate.raw.p == nullptr)) {
        outcome = fail("failed to load certificate");
    } else if (haveKey && mbedtls_pk_parse_key(&key, keyPem.data(), keyPem.size(), nullptr, 0,
                                               mbedtls_ctr_drbg_random, &random) != 0) {
        outcome = fail("failed to read private key");
    } else if (!haveCert || !haveKey || mbedtls_pk_get_type(&key) == MBEDTLS_PK_NONE ||
               mbedtls_pk_check_pair(&certificate.pk, &key, mbedtls_ctr_drbg_random, &random) != 0) {
        outcome = fail("private/public key mismatch");
    }
    mbedtls_pk_free(&key);
    mbedtls_x509_crt_free(&certificate);
    mbedtls_ctr_drbg_free(&random);
    mbedtls_entropy_free(&entropy);
    return outcome;
}

}

extern "C" {

int TlsTransportValidateServer_nid_no_patch(const TlsTransportConfig* config, char* error, std::size_t length) {
    if (!config || !error || !length) return -1;
    return ValidateServer(*config, error, length);
}

int TlsTransportClose_nid_no_patch(TlsContext* context) {
    const auto session = Find(context);
    if (!session) return 0;
    std::unique_lock lock(session->mutex);
    if (session->closed) return CloseResult(context, *session);
    if (!session->connected) return 0;
    if (session->failed) {
        session->closed = true;
        session->socketOwner.reset();
        session->socket = static_cast<std::uintptr_t>(-1);
        return CloseResult(context, *session);
    }
    session->hostError = 0;
    session->closing = true;
    int result = 0;
    if (session->pendingOutput && !session->closeNotifyQueued) {
        result = mbedtls_ssl_close_notify(&session->ssl);
        if (result == MBEDTLS_ERR_SSL_WANT_READ) return static_cast<int>(WantPollIn);
        if (result == MBEDTLS_ERR_SSL_WANT_WRITE) return static_cast<int>(WantPollOut);
        if (result != 0) {
            session->closed = true;
            session->socketOwner.reset();
            session->socket = static_cast<std::uintptr_t>(-1);
            if (session->eofWithoutCloseNotify) return CloseResult(context, *session);
            SetError(context, *session, result, "shutdown");
            return -1;
        }
    }
    if (!session->closeNotifyQueued) session->closeNotifyQueued = true;
    result = mbedtls_ssl_close_notify(&session->ssl);
    if (result == MBEDTLS_ERR_SSL_WANT_READ) return static_cast<int>(WantPollIn);
    if (result == MBEDTLS_ERR_SSL_WANT_WRITE) return static_cast<int>(WantPollOut);
    session->closed = true;
    session->socketOwner.reset();
    session->socket = static_cast<std::uintptr_t>(-1);
    if (result != 0 && !session->eofWithoutCloseNotify) {
        SetError(context, *session, result, "shutdown");
        return -1;
    }
    return CloseResult(context, *session);
}

void TlsTransportFree_nid_no_patch(TlsContext* context) {
    std::lock_guard lock(sessionsMutex);
    sessions.erase(context);
}

int TlsTransportConnect_nid_no_patch(TlsContext* context, int socket, const char* servername) {
    TlsTransportClearError_nid_no_patch(context);
    if (!context || socket < 0) {
        TlsTransportSetError_nid_no_patch(context, "invalid file descriptor");
        return -1;
    }
    TlsTransportConfig settings{};
    if (!TlsTransportGetConfig_nid_no_patch(context, &settings) || settings.role != TlsRole::Client) {
        TlsTransportSetError_nid_no_patch(context, "not a client context");
        return -1;
    }
    if (Find(context)) {
        TlsTransportSetError_nid_no_patch(context, "context already connected");
        return -1;
    }
    std::string host;
    if (servername && CopyGuestString_nid_no_patch(servername, 1024, host) != 0) {
        TlsTransportSetError_nid_no_patch(context, "invalid server name");
        return -1;
    }
    if (!host.empty() && host.back() == '.') host.pop_back();
    if (settings.verifyName && host.empty()) {
        TlsTransportSetError_nid_no_patch(context, "server name not specified");
        return -1;
    }
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (!KernelLookupSocketNative_nid_no_patch(socket, &owner, &native)) {
        TlsTransportSetError_nid_no_patch(context, "invalid socket");
        return -1;
    }
    auto session = std::make_shared<Session>(std::move(owner), native, settings.verifyName);
    const int result = session->Configure(settings, host.empty() ? nullptr : host.c_str());
    if (result != 0) {
        SetError(context, *session, result, "TLS setup");
        return -1;
    }
    {
        std::lock_guard lock(sessionsMutex);
        if (sessions.contains(context)) {
            TlsTransportSetError_nid_no_patch(context, "context already connected");
            return -1;
        }
        sessions.emplace(context, std::move(session));
    }
    return 0;
}

int TlsTransportAccept_nid_no_patch(TlsContext* context, TlsContext** cctx, int socket) {
    if (cctx) *cctx = nullptr;
    TlsTransportClearError_nid_no_patch(context);
    if (!context || !cctx) {
        TlsTransportSetError_nid_no_patch(context, "invalid operation for context");
        return -1;
    }
    TlsTransportConfig settings{};
    if (!TlsTransportGetConfig_nid_no_patch(context, &settings) || settings.role != TlsRole::Server) {
        TlsTransportSetError_nid_no_patch(context, "not a server context");
        return -1;
    }
    if (!settings.serverReady) {
        TlsTransportSetError_nid_no_patch(context, "ssl failure");
        return -1;
    }
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    if (socket < 0 || !KernelLookupSocketNative_nid_no_patch(socket, &owner, &native)) {
        TlsTransportSetError_nid_no_patch(context, "ssl file descriptor failure");
        return -1;
    }
    std::unique_ptr<TlsContext, decltype(&tls_free_nid_postfix)> accepted(
        TlsTransportAcceptContext_nid_no_patch(context), &tls_free_nid_postfix);
    if (!accepted) {
        TlsTransportSetError_nid_no_patch(context, "connection context failure");
        return -1;
    }
    auto session = std::make_shared<Session>(std::move(owner), native, settings.verifyName);
    const int result = session->Configure(settings, nullptr);
    if (result != 0) {
        SetError(context, *session, result, "ssl failure");
        return -1;
    }
    {
        std::lock_guard lock(sessionsMutex);
        if (sessions.contains(accepted.get())) {
            TlsTransportSetError_nid_no_patch(context, "context already connected");
            return -1;
        }
        sessions.emplace(accepted.get(), std::move(session));
    }
    *cctx = accepted.release();
    return 0;
}

int TlsTransportHandshake_nid_no_patch(TlsContext* context) {
    TlsTransportClearError_nid_no_patch(context);
    TlsTransportConfig settings{};
    if (!TlsTransportGetConfig_nid_no_patch(context, &settings) || settings.role == TlsRole::Server) {
        TlsTransportSetError_nid_no_patch(context, "invalid operation for context");
        return -1;
    }
    const auto session = Find(context);
    if (!session) {
        TlsTransportSetError_nid_no_patch(context, "context not connected");
        return -1;
    }
    std::unique_lock lock(session->mutex);
    return static_cast<int>(Handshake(context, *session));
}

std::int64_t TlsTransportRead_nid_no_patch(TlsContext* context, void* buffer, std::size_t length) {
    TlsTransportClearError_nid_no_patch(context);
    if (length > static_cast<std::size_t>(INT_MAX) || (length && !buffer)) {
        TlsTransportSetError_nid_no_patch(context, "invalid read buffer");
        return -1;
    }
    const auto session = Find(context);
    if (!session) {
        TlsTransportSetError_nid_no_patch(context, "context not connected");
        return -1;
    }
    std::unique_lock lock(session->mutex);
    if (session->closed || session->failed) {
        TlsTransportSetError_nid_no_patch(context, session->failed ? "connection is failed" : "connection is closed");
        return -1;
    }
    if (!session->handshaken) {
        const auto result = Handshake(context, *session);
        if (result != 0) return result;
    }
    if (length == 0) return 0;
    const std::size_t chunk = std::min(length, TransferChunkSize);
    if (!GuestWritable_nid_no_patch(buffer, chunk)) {
        TlsTransportSetError_nid_no_patch(context, "invalid read buffer");
        return -1;
    }
    if (session->peerCloseNotify) return 0;
    std::vector<unsigned char> output(chunk);
    session->hostError = 0;
    const int result = mbedtls_ssl_read(&session->ssl, output.data(), chunk);
    if (result > 0) {
        if (!GuestCopyOut_nid_no_patch(buffer, output.data(), static_cast<std::size_t>(result))) {
            TlsTransportSetError_nid_no_patch(context, "invalid read buffer");
            return -1;
        }
        return result;
    }
    if (result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) session->peerCloseNotify = true;
    else if (result == 0) session->eofWithoutCloseNotify = true;
    if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
    const auto mapped = session->Map(result);
    if (mapped == WantPollIn || mapped == WantPollOut) return mapped;
    session->failed = true;
    SetError(context, *session, result, "read");
    return -1;
}

std::int64_t TlsTransportWrite_nid_no_patch(TlsContext* context, const void* buffer, std::size_t length) {
    TlsTransportClearError_nid_no_patch(context);
    if (length > static_cast<std::size_t>(INT_MAX) || (length && !buffer)) {
        TlsTransportSetError_nid_no_patch(context, "invalid write buffer");
        return -1;
    }
    const auto session = Find(context);
    if (!session) {
        TlsTransportSetError_nid_no_patch(context, "context not connected");
        return -1;
    }
    std::unique_lock lock(session->mutex);
    if (session->closed || session->failed) {
        TlsTransportSetError_nid_no_patch(context, session->failed ? "connection is failed" : "connection is closed");
        return -1;
    }
    if (session->closing) {
        TlsTransportSetError_nid_no_patch(context, "connection is closing");
        return -1;
    }
    if (!session->handshaken) {
        const auto result = Handshake(context, *session);
        if (result != 0) return result;
    }
    if (length < session->queuedWrite) {
        TlsTransportSetError_nid_no_patch(context, "write failed: bad write retry");
        return -1;
    }
    if (length == 0) return 0;
    if (session->queuedWrite && !session->pendingOutput) return static_cast<std::int64_t>(std::exchange(session->queuedWrite, 0));
    const std::size_t chunk = session->queuedWrite ? session->queuedWrite : std::min(length, TransferChunkSize);
    std::vector<unsigned char> input(chunk);
    if (!GuestCopyIn_nid_no_patch(input.data(), buffer, chunk)) {
        TlsTransportSetError_nid_no_patch(context, "invalid write buffer");
        return -1;
    }
    session->hostError = 0;
    int result = 0;
    if (session->pendingOutput && !session->queuedWrite) result = mbedtls_ssl_write(&session->ssl, input.data(), 0);
    if (result == 0) {
        result = mbedtls_ssl_write(&session->ssl, input.data(), chunk);
        if (result == MBEDTLS_ERR_SSL_WANT_WRITE)
            session->queuedWrite = std::min(chunk, static_cast<std::size_t>(mbedtls_ssl_get_max_out_record_payload(&session->ssl)));
    }
    if (result >= 0) {
        session->queuedWrite = 0;
        return result;
    }
    const auto mapped = session->Map(result);
    if (mapped == WantPollIn || mapped == WantPollOut) return mapped;
    session->failed = true;
    SetError(context, *session, result, "write");
    return -1;
}

}

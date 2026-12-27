#include "prx/libc/include/General.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/LibTls.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "tests/SslCertificateFixture.hpp"

#ifdef _WIN32
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

using ConnectSocket = int (APS5_VABI*)(TlsContext*, int, const char*);
using Handshake = int (APS5_VABI*)(TlsContext*);
using Read = std::int64_t (APS5_VABI*)(TlsContext*, void*, std::size_t);
using Write = std::int64_t (APS5_VABI*)(TlsContext*, const void*, std::size_t);

static_assert(std::is_same_v<decltype(&tls_connect_socket_nid_postfix), ConnectSocket>);
static_assert(std::is_same_v<decltype(&tls_handshake_nid_postfix), Handshake>);
static_assert(std::is_same_v<decltype(&tls_read_nid_postfix), Read>);
static_assert(std::is_same_v<decltype(&tls_write_nid_postfix), Write>);

namespace {

constexpr std::int64_t WantPollIn = -2;
constexpr std::int64_t WantPollOut = -3;
constexpr int GuestSocketLevel = 0xffff;
constexpr int GuestSendBuffer = 0x1001;
constexpr int GuestSocketType = 0x1008;
constexpr int GuestNonBlocking = 0x1200;
constexpr short PollIn = 1;
constexpr short PollOut = 4;

enum class ServerMode { Exchange, ExchangeWithoutNotify, DelayedExchange, HandshakeOnly, Reset, PendingWrite, RenegotiatePendingWrite, StalledAlert };

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "libtls transport test failed at line %d\n", line);
    std::abort();
}

#define Check(condition) Require((condition), __LINE__)

struct Server {
    mbedtls_net_context listener;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_x509_crt certificate;
    mbedtls_x509_crt clientAuthorities;
    mbedtls_pk_context key;
    mbedtls_ssl_config config;
    std::uint16_t port = 0;
    std::atomic<bool> sawCloseNotify{false};
    std::atomic<std::size_t> receivedBytes{0};
    std::atomic<std::size_t> acceptedBytes{0};
    std::atomic<bool> clientStalled{false};
    std::atomic<bool> clientWriteRejected{false};

    Server() {
        mbedtls_net_init(&listener);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        mbedtls_x509_crt_init(&certificate);
        mbedtls_x509_crt_init(&clientAuthorities);
        mbedtls_pk_init(&key);
        mbedtls_ssl_config_init(&config);
        Check(mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, nullptr, 0) == 0);
        Check(mbedtls_x509_crt_parse(&certificate,
            reinterpret_cast<const unsigned char*>(ServerPem), sizeof(ServerPem)) == 0);
        Check(mbedtls_x509_crt_parse(&clientAuthorities,
            reinterpret_cast<const unsigned char*>(RootPem), sizeof(RootPem)) == 0);
        Check(mbedtls_pk_parse_key(&key, reinterpret_cast<const unsigned char*>(ServerKey),
            sizeof(ServerKey), nullptr, 0, mbedtls_ctr_drbg_random, &drbg) == 0);
        Check(mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER,
            MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0);
        mbedtls_ssl_conf_read_timeout(&config, 5000);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &drbg);
        Check(mbedtls_ssl_conf_own_cert(&config, &certificate, &key) == 0);
        Check(mbedtls_net_bind(&listener, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP) == 0);
        sockaddr_in address{};
#ifdef _WIN32
        int size = sizeof(address);
#else
        socklen_t size = sizeof(address);
#endif
        Check(getsockname(listener.fd, reinterpret_cast<sockaddr*>(&address), &size) == 0);
        port = ntohs(address.sin_port);
    }

    ~Server() {
        mbedtls_ssl_config_free(&config);
        mbedtls_pk_free(&key);
        mbedtls_x509_crt_free(&clientAuthorities);
        mbedtls_x509_crt_free(&certificate);
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
        mbedtls_net_free(&listener);
    }

    static void Await(const std::atomic<bool>& flag) {
        for (int attempt = 0; attempt < 5000 && !flag; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    bool AwaitCloseNotify(mbedtls_ssl_context& ssl) {
        std::array<unsigned char, 16384> buffer{};
        int retries = 0;
        for (;;) {
            const int count = mbedtls_ssl_read(&ssl, buffer.data(), buffer.size());
            if (count == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return true;
            if (count > 0) {
                receivedBytes += static_cast<std::size_t>(count);
                continue;
            }
            if (count != MBEDTLS_ERR_SSL_WANT_READ && count != MBEDTLS_ERR_SSL_WANT_WRITE) return false;
            if (++retries > 500) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    void RequireClientCertificate() {
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&config, &clientAuthorities, nullptr);
    }

    void ClearClientCertificateRequirement() {
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_NONE);
    }

    std::thread Spawn(ServerMode mode) {
        sawCloseNotify = false;
        receivedBytes = 0;
        clientStalled = false;
        clientWriteRejected = false;
        mbedtls_ssl_conf_renegotiation(&config,
            mode == ServerMode::RenegotiatePendingWrite || mode == ServerMode::StalledAlert
            ? MBEDTLS_SSL_RENEGOTIATION_ENABLED : MBEDTLS_SSL_RENEGOTIATION_DISABLED);
        mbedtls_ssl_conf_renegotiation_enforced(&config, MBEDTLS_SSL_RENEGOTIATION_NOT_ENFORCED);
        return std::thread([this, mode]() {
            mbedtls_net_context client;
            mbedtls_ssl_context ssl;
            mbedtls_net_init(&client);
            mbedtls_ssl_init(&ssl);
            if (mbedtls_net_poll(&listener, MBEDTLS_NET_POLL_READ, 5000) == 1 &&
                mbedtls_net_accept(&listener, &client, nullptr, 0, nullptr) == 0 &&
                mbedtls_ssl_setup(&ssl, &config) == 0) {
                mbedtls_ssl_set_bio(&ssl, &client, mbedtls_net_send, nullptr, mbedtls_net_recv_timeout);
                if (mode == ServerMode::DelayedExchange) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(30));
                }
                if (mode == ServerMode::StalledAlert) {
                    const int receiveBuffer = 8192;
                    Check(setsockopt(client.fd, SOL_SOCKET, SO_RCVBUF,
                        reinterpret_cast<const char*>(&receiveBuffer), sizeof(receiveBuffer)) == 0);
                }
                if (mbedtls_ssl_handshake(&ssl) == 0 && mode != ServerMode::HandshakeOnly) {
                    if (mode == ServerMode::Reset) {
                        unsigned char signal = 0;
                        if (mbedtls_ssl_read(&ssl, &signal, 1) == 1) {
                            linger immediate{1, 0};
                            Check(setsockopt(client.fd, SOL_SOCKET, SO_LINGER,
                                reinterpret_cast<const char*>(&immediate), sizeof(immediate)) == 0);
#ifdef _WIN32
                            closesocket(client.fd);
#else
                            close(client.fd);
#endif
                            client.fd = -1;
                        }
                    } else if (mode == ServerMode::PendingWrite) {
                        Await(clientStalled);
                        Await(clientWriteRejected);
                    } else if (mode == ServerMode::RenegotiatePendingWrite) {
                        Await(clientStalled);
                        std::array<unsigned char, 4096> buffer{};
                        while (receivedBytes < acceptedBytes) {
                            const int count = mbedtls_ssl_read(&ssl, buffer.data(), buffer.size());
                            if (count <= 0) break;
                            receivedBytes += static_cast<std::size_t>(count);
                        }
                        Check(mbedtls_ssl_renegotiate(&ssl) == 0);
                    } else if (mode == ServerMode::StalledAlert) {
                        Await(clientStalled);
                        Check(mbedtls_ssl_renegotiate(&ssl) == 0);
                        Await(clientWriteRejected);
                    } else {
                        std::array<unsigned char, 4> request{};
                        std::size_t received = 0;
                        while (received < request.size()) {
                            const int count = mbedtls_ssl_read(&ssl, request.data() + received,
                                request.size() - received);
                            if (count <= 0) break;
                            received += static_cast<std::size_t>(count);
                        }
                        if (received == request.size() && std::memcmp(request.data(), "ping", 4) == 0) {
                            if (mode == ServerMode::DelayedExchange) {
                                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                            }
                            mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char*>("pong"), 4);
                            if (mode == ServerMode::ExchangeWithoutNotify) Check(shutdown(client.fd, 1) == 0);
                            else mbedtls_ssl_close_notify(&ssl);
                        }
                    }
                    sawCloseNotify = AwaitCloseNotify(ssl);
                }
            }
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&client);
        });
    }
};

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size ? size : 1); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { return std::calloc(count ? count : 1, size ? size : 1); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size ? size : 1); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

int OpenGuestSocket(std::uint16_t port) {
    const int descriptor = socket_nid_postfix(2, 1, 6);
    Check(descriptor >= 0);
    std::array<std::uint8_t, 16> address{
        16, 2, static_cast<std::uint8_t>(port >> 8), static_cast<std::uint8_t>(port), 127, 0, 0, 1
    };
    Check(connect_nid_postfix(descriptor, address.data(), 16) == 0);
    return descriptor;
}

void WaitSocket(int descriptor, std::int64_t code) {
    GuestPollDescriptor pollfd{
        descriptor,
        code == WantPollIn ? PollIn : PollOut,
        0
    };
    Check(poll_nid_postfix(&pollfd, 1, 5000) == 1);
}

TlsConfig* MakeConfig(const char* ca, std::size_t caLength) {
    TlsConfig* config = tls_config_new_nid_postfix();
    Check(config != nullptr);
    Check(tls_config_set_ca_mem_nid_postfix(config,
        reinterpret_cast<const std::uint8_t*>(ca), caLength) == 0);
    return config;
}

void TestHandshakeAndExchange(Server& server) {
    auto thread = server.Spawn(ServerMode::Exchange);
    const int sock = OpenGuestSocket(server.port);
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_handshake_nid_postfix(client) == 0);
    Check(tls_error_nid_postfix(client) == nullptr);

    Check(tls_write_nid_postfix(client, nullptr, 0) == 0);
    Check(tls_read_nid_postfix(client, nullptr, 0) == 0);
    Check(tls_write_nid_postfix(client, "ping", 4) == 4);

    std::array<char, 8> reply{};
    std::size_t total = 0;
    Check(tls_read_nid_postfix(client, const_cast<char*>("ro"), 2) == -1);
    Check(tls_error_nid_postfix(client) != nullptr);
    while (total < 4) {
        const auto count = tls_read_nid_postfix(client, reply.data() + total, reply.size() - total);
        Check(count > 0);
        total += static_cast<std::size_t>(count);
    }
    Check(total == 4 && std::memcmp(reply.data(), "pong", 4) == 0);
    Check(tls_read_nid_postfix(client, reply.data(), reply.size()) == 0);
    Check(tls_close_nid_postfix(client) == 0);
    Check(tls_read_nid_postfix(client, reply.data(), reply.size()) == -1);
    Check(tls_error_nid_postfix(client) != nullptr);

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(close_nid_postfix(sock) == 0);
}

void TestCloseAfterEof(Server& server, bool notified) {
    auto thread = server.Spawn(notified ? ServerMode::Exchange : ServerMode::ExchangeWithoutNotify);
    const int sock = OpenGuestSocket(server.port);
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr && tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_write_nid_postfix(client, "ping", 4) == 4);
    std::array<char, 8> reply{};
    std::size_t total = 0;
    while (total < 4) {
        const auto count = tls_read_nid_postfix(client, reply.data() + total, reply.size() - total);
        Check(count > 0);
        total += static_cast<std::size_t>(count);
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        Check(tls_read_nid_postfix(client, reply.data(), reply.size()) == 0);
        Check(tls_error_nid_postfix(client) == nullptr);
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        Check(tls_close_nid_postfix(client) == (notified ? 0 : -1));
        const char* const error = tls_error_nid_postfix(client);
        Check(notified ? error == nullptr : error != nullptr && std::strcmp(error, "EOF without close notify") == 0);
    }
    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(close_nid_postfix(sock) == 0);
}

void TestImplicitHandshakeAndNoVerifyName(Server& server, const char* servername) {
    auto thread = server.Spawn(ServerMode::Exchange);
    const int sock = OpenGuestSocket(server.port);
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    tls_config_insecure_noverifyname_nid_postfix(config);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, servername) == 0);
    Check(tls_write_nid_postfix(client, "ping", 4) == 4);

    std::array<char, 8> reply{};
    std::size_t total = 0;
    while (total < 4) {
        const auto count = tls_read_nid_postfix(client, reply.data() + total, reply.size() - total);
        Check(count > 0);
        total += static_cast<std::size_t>(count);
    }
    Check(total == 4 && std::memcmp(reply.data(), "pong", 4) == 0);
    Check(tls_close_nid_postfix(client) == 0);

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(close_nid_postfix(sock) == 0);
}

void TestNonBlockingPoll(Server& server) {
    auto thread = server.Spawn(ServerMode::DelayedExchange);
    const int sock = OpenGuestSocket(server.port);
    const int nonBlocking = 1;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestNonBlocking,
        &nonBlocking, sizeof(nonBlocking)) == 0);

    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);

    bool sawPollIn = false;
    for (;;) {
        const int result = tls_handshake_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        if (result == WantPollIn) sawPollIn = true;
        WaitSocket(sock, result);
    }
    Check(sawPollIn);

    const char* request = "ping";
    std::size_t sent = 0;
    while (sent < 4) {
        const auto result = tls_write_nid_postfix(client, request + sent, 4 - sent);
        if (result > 0) {
            sent += static_cast<std::size_t>(result);
            continue;
        }
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    std::array<char, 8> reply{};
    std::size_t received = 0;
    bool sawReadPollIn = false;
    while (received < 4) {
        const auto result = tls_read_nid_postfix(client, reply.data() + received,
            reply.size() - received);
        if (result > 0) {
            received += static_cast<std::size_t>(result);
            continue;
        }
        Check(result == WantPollIn || result == WantPollOut);
        if (result == WantPollIn) sawReadPollIn = true;
        WaitSocket(sock, result);
    }
    Check(sawReadPollIn);
    Check(received == 4 && std::memcmp(reply.data(), "pong", 4) == 0);

    for (;;) {
        const int result = tls_close_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(close_nid_postfix(sock) == 0);
}

void TestCloseWithPendingWrite(Server& server) {
    auto thread = server.Spawn(ServerMode::PendingWrite);
    const int sock = OpenGuestSocket(server.port);
    const int nonBlocking = 1;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestNonBlocking,
        &nonBlocking, sizeof(nonBlocking)) == 0);

    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);

    for (;;) {
        const int result = tls_handshake_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    std::array<char, 16384> payload{};
    std::size_t accepted = 0;
    int stalls = 0;
    for (int attempt = 0; attempt < 20000 && stalls < 200; ++attempt) {
        const auto result = tls_write_nid_postfix(client, payload.data(), payload.size());
        if (result == WantPollOut) {
            ++stalls;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else {
            Check(result == static_cast<std::int64_t>(payload.size()));
            ++accepted;
            stalls = 0;
        }
    }
    Check(stalls >= 200);
    server.clientStalled = true;

    Check(tls_close_nid_postfix(client) == WantPollOut);
    Check(tls_write_nid_postfix(client, payload.data(), payload.size()) == -1);
    Check(tls_error_nid_postfix(client) != nullptr);
    server.clientWriteRejected = true;

    for (;;) {
        const int result = tls_close_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(server.receivedBytes == (accepted + 1) * payload.size());
    Check(close_nid_postfix(sock) == 0);
}

void TestResumedWriteLength(Server& server, std::size_t retryLength, ServerMode mode = ServerMode::PendingWrite) {
    constexpr std::size_t queuedLength = 4096;
    auto thread = server.Spawn(mode);
    const int sock = OpenGuestSocket(server.port);
    const int nonBlocking = 1;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestNonBlocking,
        &nonBlocking, sizeof(nonBlocking)) == 0);

    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    if (mode == ServerMode::RenegotiatePendingWrite) Check(tls_config_set_protocols_nid_postfix(config, 0x08) == 0);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);

    for (;;) {
        const int result = tls_handshake_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    std::array<char, 16384> payload{};
    std::size_t accepted = 0;
    int stalls = 0;
    for (int attempt = 0; attempt < 20000 && stalls < 200; ++attempt) {
        const auto result = tls_write_nid_postfix(client, payload.data(), queuedLength);
        if (result == WantPollOut) {
            ++stalls;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else {
            Check(result == static_cast<std::int64_t>(queuedLength));
            accepted += queuedLength;
            stalls = 0;
        }
    }
    Check(stalls >= 200);

    if (retryLength < queuedLength) {
        Check(tls_write_nid_postfix(client, payload.data(), retryLength) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
    }
    server.acceptedBytes = accepted;
    server.clientStalled = true;
    server.clientWriteRejected = true;
    if (mode == ServerMode::RenegotiatePendingWrite) {
        char byte = 0;
        WaitSocket(sock, WantPollIn);
        Check(tls_read_nid_postfix(client, &byte, 1) == WantPollIn);
    }

    const std::size_t total = std::max(retryLength, queuedLength);
    std::size_t sent = 0;
    while (sent < total) {
        const auto result = tls_write_nid_postfix(client, payload.data() + sent, total - sent);
        if (result == WantPollOut) {
            WaitSocket(sock, result);
            continue;
        }
        Check(result > 0);
        if (sent == 0) Check(result == static_cast<std::int64_t>(queuedLength));
        sent += static_cast<std::size_t>(result);
    }

    for (;;) {
        const int result = tls_close_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(server.receivedBytes == accepted + total);
    Check(close_nid_postfix(sock) == 0);
}

#ifdef _WIN32
void TestWriteBehindStalledAlert(Server& server) {
    auto thread = server.Spawn(ServerMode::StalledAlert);
    const int sock = OpenGuestSocket(server.port);
    const int nonBlocking = 1;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestNonBlocking,
        &nonBlocking, sizeof(nonBlocking)) == 0);
    const int largeBuffer = 262144;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestSendBuffer,
        &largeBuffer, sizeof(largeBuffer)) == 0);

    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    Check(tls_config_set_protocols_nid_postfix(config, 0x08) == 0);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);

    for (;;) {
        const int result = tls_handshake_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    std::array<char, 4096> payload{};
    constexpr std::size_t records = 48;
    for (std::size_t record = 0; record < records; ++record) {
        Check(tls_write_nid_postfix(client, payload.data(), payload.size()) == static_cast<std::int64_t>(payload.size()));
    }
    const int smallBuffer = 1;
    Check(setsockopt_nid_postfix(sock, GuestSocketLevel, GuestSendBuffer,
        &smallBuffer, sizeof(smallBuffer)) == 0);
    server.clientStalled = true;

    char byte = 0;
    WaitSocket(sock, WantPollIn);
    Check(tls_read_nid_postfix(client, &byte, 1) == WantPollOut);
    Check(tls_write_nid_postfix(client, payload.data(), payload.size()) == WantPollOut);
    server.clientWriteRejected = true;

    std::size_t sent = 0;
    while (sent < payload.size()) {
        const auto result = tls_write_nid_postfix(client, payload.data() + sent, payload.size() - sent);
        if (result == WantPollOut) {
            WaitSocket(sock, result);
            continue;
        }
        Check(result > 0);
        sent += static_cast<std::size_t>(result);
    }

    for (;;) {
        const int result = tls_close_nid_postfix(client);
        if (result == 0) break;
        Check(result == WantPollIn || result == WantPollOut);
        WaitSocket(sock, result);
    }

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    thread.join();
    Check(server.sawCloseNotify);
    Check(server.receivedBytes == (records + 1) * payload.size());
    Check(close_nid_postfix(sock) == 0);
}
#endif

void TestErrors(Server& server) {
    {
        auto thread = server.Spawn(ServerMode::HandshakeOnly);
        const int sock = OpenGuestSocket(server.port);
        TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
        TlsContext* client = tls_client_nid_postfix();
        Check(client != nullptr);
        Check(tls_configure_nid_postfix(client, config) == 0);
        Check(tls_connect_socket_nid_postfix(client, sock, nullptr) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        Check(tls_connect_socket_nid_postfix(client, sock, "wrong.example") == 0);
        Check(tls_handshake_nid_postfix(client) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        char byte = 0;
        Check(tls_handshake_nid_postfix(client) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        Check(tls_read_nid_postfix(client, &byte, sizeof(byte)) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        Check(tls_write_nid_postfix(client, "a", 1) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        Check(tls_close_nid_postfix(client) == 0);
        tls_free_nid_postfix(client);
        tls_config_free_nid_postfix(config);
        Check(close_nid_postfix(sock) == 0);
        thread.join();
    }
    {
        auto thread = server.Spawn(ServerMode::HandshakeOnly);
        const int sock = OpenGuestSocket(server.port);
        TlsConfig* config = MakeConfig(ClientPem, sizeof(ClientPem) - 1);
        TlsContext* client = tls_client_nid_postfix();
        Check(client != nullptr);
        Check(tls_configure_nid_postfix(client, config) == 0);
        Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
        Check(tls_handshake_nid_postfix(client) == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        tls_free_nid_postfix(client);
        tls_config_free_nid_postfix(config);
        Check(close_nid_postfix(sock) == 0);
        thread.join();
    }
    auto checkConnectFails = [](TlsConfig* config, int sock) {
        TlsContext* client = tls_client_nid_postfix();
        Check(client != nullptr);
        Check(tls_configure_nid_postfix(client, config) == 0);
        Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == -1);
        Check(tls_error_nid_postfix(client) != nullptr);
        tls_free_nid_postfix(client);
    };
    {
        const int sock = socket_nid_postfix(2, 1, 6);
        Check(sock >= 0);
        TlsConfig* certConfig = MakeConfig(RootPem, sizeof(RootPem) - 1);
        const std::uint8_t dummyCert[] = {'c', 'e', 'r', 't'};
        Check(tls_config_set_cert_mem_nid_postfix(certConfig, dummyCert, sizeof(dummyCert)) == 0);
        checkConnectFails(certConfig, sock);
        tls_config_free_nid_postfix(certConfig);

        TlsConfig* keyConfig = MakeConfig(RootPem, sizeof(RootPem) - 1);
        const std::uint8_t dummyKey[] = {'k', 'e', 'y'};
        Check(tls_config_set_key_mem_nid_postfix(keyConfig, dummyKey, sizeof(dummyKey)) == 0);
        checkConnectFails(keyConfig, sock);
        tls_config_free_nid_postfix(keyConfig);
        Check(close_nid_postfix(sock) == 0);
    }
    server.RequireClientCertificate();
    {
        auto thread = server.Spawn(ServerMode::HandshakeOnly);
        const int sock = OpenGuestSocket(server.port);
        TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
        Check(tls_config_set_cert_mem_nid_postfix(config,
            reinterpret_cast<const std::uint8_t*>(ClientPem), sizeof(ClientPem) - 1) == 0);
        Check(tls_config_set_key_mem_nid_postfix(config,
            reinterpret_cast<const std::uint8_t*>(ClientKey), sizeof(ClientKey) - 1) == 0);
        TlsContext* client = tls_client_nid_postfix();
        Check(client != nullptr);
        Check(tls_configure_nid_postfix(client, config) == 0);
        Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
        Check(tls_handshake_nid_postfix(client) == 0);
        Check(tls_close_nid_postfix(client) == 0);
        tls_free_nid_postfix(client);
        tls_config_free_nid_postfix(config);
        Check(close_nid_postfix(sock) == 0);
        thread.join();
    }
    server.ClearClientCertificateRequirement();
}

class ScopedSystemCaDir {
public:
    ScopedSystemCaDir() {
        static std::atomic<std::uint64_t> counter{0};
        guestDir_ = std::string("/") + sceKernelGetFsSandboxRandomWord() + "/common/cert";
        const auto stamp = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        const auto id = counter.fetch_add(1, std::memory_order_relaxed);
        hostDir_ = std::filesystem::temp_directory_path() /
            ("anyps5_libtls_sys_ca_" + std::to_string(stamp) + "_" + std::to_string(id));
        Check(std::filesystem::create_directories(hostDir_));
        AddPathAlias_nid_no_patch(guestDir_.c_str(), hostDir_.string().c_str());
    }

    ~ScopedSystemCaDir() {
        RemovePathAlias_nid_no_patch(guestDir_.c_str());
        std::error_code ec;
        std::filesystem::remove_all(hostDir_, ec);
    }

    ScopedSystemCaDir(const ScopedSystemCaDir&) = delete;
    ScopedSystemCaDir& operator=(const ScopedSystemCaDir&) = delete;

    void Block() {
        BlockPathAlias_nid_no_patch(guestDir_.c_str());
    }

    void ClearFile() {
        AddPathAlias_nid_no_patch(guestDir_.c_str(), hostDir_.string().c_str());
        std::error_code ec;
        std::filesystem::remove(hostDir_ / "CA_LIST.cer", ec);
    }

    void WriteFile(const char* data, std::size_t size) {
        AddPathAlias_nid_no_patch(guestDir_.c_str(), hostDir_.string().c_str());
        std::ofstream stream(hostDir_ / "CA_LIST.cer", std::ios::binary | std::ios::trunc);
        Check(stream.is_open());
        if (size > 0) {
            stream.write(data, static_cast<std::streamsize>(size));
            Check(stream.good());
        }
        stream.close();
        Check(!stream.fail());
    }

private:
    std::string guestDir_;
    std::filesystem::path hostDir_;
};

void CheckCallerOwnsSocket(int sock, bool expectedOwned) {
    std::shared_ptr<void> owner;
    std::uintptr_t native = 0;
    const bool found = KernelLookupSocketNative_nid_no_patch(sock, &owner, &native);
    Check(found == expectedOwned);
    if (expectedOwned) {
        Check(native != 0);
        int sockType = 0;
        std::uint32_t length = sizeof(sockType);
        Check(getsockopt_nid_postfix(sock, GuestSocketLevel, GuestSocketType, &sockType, &length) == 0);
        Check(length == sizeof(sockType) && sockType == 1);
    }
}

void RunPingPongWithConfig(Server& server, TlsConfig* config) {
    const int sock = OpenGuestSocket(server.port);
    auto thread = server.Spawn(ServerMode::Exchange);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_error_nid_postfix(client) == nullptr);
    Check(tls_handshake_nid_postfix(client) == 0);
    Check(tls_error_nid_postfix(client) == nullptr);
    Check(tls_write_nid_postfix(client, "ping", 4) == 4);

    std::array<char, 8> reply{};
    std::size_t total = 0;
    while (total < 4) {
        const auto count = tls_read_nid_postfix(client, reply.data() + total, reply.size() - total);
        Check(count > 0);
        total += static_cast<std::size_t>(count);
    }
    Check(total == 4 && std::memcmp(reply.data(), "pong", 4) == 0);
    Check(tls_read_nid_postfix(client, reply.data(), reply.size()) == 0);
    Check(tls_close_nid_postfix(client) == 0);

    tls_free_nid_postfix(client);
    thread.join();
    Check(server.sawCloseNotify);
    CheckCallerOwnsSocket(sock, true);
    Check(close_nid_postfix(sock) == 0);
    CheckCallerOwnsSocket(sock, false);
}

void RunSystemCaSuccess(Server& server) {
    TlsConfig* config = tls_config_new_nid_postfix();
    Check(config != nullptr);
    RunPingPongWithConfig(server, config);
    tls_config_free_nid_postfix(config);
}

void RunSystemCaSetupFailure(Server* server) {
    int sock = -1;
    std::thread thread;
    if (server != nullptr) {
        sock = OpenGuestSocket(server->port);
        thread = server->Spawn(ServerMode::HandshakeOnly);
    } else {
        sock = socket_nid_postfix(2, 1, 6);
        Check(sock >= 0);
    }

    TlsConfig* config = tls_config_new_nid_postfix();
    Check(config != nullptr);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == -1);
    const char* err = tls_error_nid_postfix(client);
    Check(err != nullptr && std::strncmp(err, "TLS setup:", 10) == 0);
    Check(tls_handshake_nid_postfix(client) == -1);
    Check(tls_error_nid_postfix(client) != nullptr);

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    CheckCallerOwnsSocket(sock, true);
    Check(close_nid_postfix(sock) == 0);
    CheckCallerOwnsSocket(sock, false);
    if (thread.joinable()) thread.join();
}

void RunSystemCaVerifyFailure(Server& server) {
    const int sock = OpenGuestSocket(server.port);
    auto thread = server.Spawn(ServerMode::HandshakeOnly);
    TlsConfig* config = tls_config_new_nid_postfix();
    Check(config != nullptr);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_error_nid_postfix(client) == nullptr);
    Check(tls_handshake_nid_postfix(client) == -1);
    const char* err = tls_error_nid_postfix(client);
    Check(err != nullptr && std::strncmp(err, "handshake:", 10) == 0);

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    CheckCallerOwnsSocket(sock, true);
    Check(close_nid_postfix(sock) == 0);
    CheckCallerOwnsSocket(sock, false);
    thread.join();
}

void RunExplicitCaPrecedence(Server& server) {
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    RunPingPongWithConfig(server, config);
    tls_config_free_nid_postfix(config);
}

void TestSystemCaFallback(Server& server) {
    ScopedSystemCaDir sandboxCa;

    sandboxCa.WriteFile(RootPem, sizeof(RootPem) - 1);
    RunSystemCaSuccess(server);

    sandboxCa.Block();
    RunSystemCaSetupFailure(nullptr);
    RunSystemCaSetupFailure(&server);
    RunExplicitCaPrecedence(server);

    sandboxCa.ClearFile();
    RunSystemCaSetupFailure(nullptr);
    RunSystemCaSetupFailure(&server);
    RunExplicitCaPrecedence(server);

    sandboxCa.WriteFile("", 0);
    RunSystemCaSetupFailure(nullptr);
    RunSystemCaSetupFailure(&server);

    constexpr char invalidPem[] = "not a certificate\n";
    sandboxCa.WriteFile(invalidPem, sizeof(invalidPem) - 1);
    RunSystemCaSetupFailure(&server);
    RunExplicitCaPrecedence(server);

    sandboxCa.WriteFile(ClientPem, sizeof(ClientPem) - 1);
    RunSystemCaVerifyFailure(server);
    RunExplicitCaPrecedence(server);

    for (int round = 0; round < 3; ++round) {
        sandboxCa.ClearFile();
        RunSystemCaSetupFailure(nullptr);
        sandboxCa.WriteFile(ClientPem, sizeof(ClientPem) - 1);
        RunSystemCaVerifyFailure(server);
        sandboxCa.WriteFile(RootPem, sizeof(RootPem) - 1);
        RunSystemCaSuccess(server);
    }
}

std::vector<int> OfferedSuites(Server& server, const char* preset, const char* rejected = nullptr) {
    std::vector<unsigned char> hello;
    std::thread thread([&server, &hello] {
        mbedtls_net_context client;
        mbedtls_net_init(&client);
        if (mbedtls_net_poll(&server.listener, MBEDTLS_NET_POLL_READ, 5000) == 1 &&
            mbedtls_net_accept(&server.listener, &client, nullptr, 0, nullptr) == 0) {
            std::array<unsigned char, 4096> buffer{};
            while (hello.size() < 5 || hello.size() < 5u + (hello[3] << 8 | hello[4])) {
                const int count = mbedtls_net_recv_timeout(&client, buffer.data(), buffer.size(), 5000);
                if (count <= 0) break;
                hello.insert(hello.end(), buffer.begin(), buffer.begin() + count);
            }
        }
        mbedtls_net_free(&client);
    });
    const int sock = OpenGuestSocket(server.port);
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    Check(tls_config_set_ciphers_nid_postfix(config, preset) == 0);
    if (rejected) Check(tls_config_set_ciphers_nid_postfix(config, rejected) == -1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_handshake_nid_postfix(client) == -1);
    thread.join();
    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    Check(close_nid_postfix(sock) == 0);

    constexpr std::size_t SessionIdLength = 5 + 4 + 2 + 32;
    Check(hello.size() > SessionIdLength);
    std::size_t at = SessionIdLength + 1 + hello[SessionIdLength];
    Check(hello.size() >= at + 2);
    const std::size_t end = at + 2 + (hello[at] << 8 | hello[at + 1]);
    Check(hello.size() >= end);
    std::vector<int> suites;
    for (at += 2; at < end; at += 2) {
        const int suite = hello[at] << 8 | hello[at + 1];
        if (suite != 0x00FF) suites.push_back(suite);
    }
    return suites;
}

std::vector<int> Negotiable(std::initializer_list<int> suites) {
    std::vector<int> known;
    for (const int suite : suites)
        if (mbedtls_ssl_ciphersuite_from_id(suite)) known.push_back(suite);
    return known;
}

void TestPresetCiphers(Server& server) {
    const auto secure = Negotiable({0x1302, 0x1303, 0x1301, 0xC030, 0xC02C, 0xCCA9, 0xCCA8, 0xC02F, 0xC02B,
        0x009F, 0xCCAA, 0x009E});
    const auto compat = Negotiable({0x1302, 0x1303, 0x1301, 0xC030, 0xC02C, 0xC028, 0xC024, 0xC014, 0xC00A,
        0x009F, 0x006B, 0x0039, 0xCCA9, 0xCCA8, 0xCCAA, 0x00C4, 0x0088, 0x009D, 0x003D, 0x0035, 0x00C0, 0x0084,
        0xC02F, 0xC02B, 0xC027, 0xC023, 0xC013, 0xC009, 0x009E, 0x0067, 0x0033, 0x00BE, 0x0045, 0x009C, 0x003C,
        0x002F, 0x00BA, 0x0041});
    auto legacy = compat;
    for (const int suite : Negotiable({0xC012, 0xC008, 0x0016, 0x000A})) legacy.push_back(suite);
    auto all = compat;
    for (const int suite : Negotiable({0xC011, 0xC007, 0x0005, 0x0004, 0xC012, 0xC008, 0x0016, 0x000A}))
        all.push_back(suite);

    Check(OfferedSuites(server, "secure") == secure);
    Check(OfferedSuites(server, "default") == secure);
    Check(OfferedSuites(server, "compat") == compat);
    Check(OfferedSuites(server, "legacy") == legacy);
    Check(OfferedSuites(server, "all") == all);
    Check(OfferedSuites(server, "insecure") == all);
}

void TestCustomCiphers(Server& server) {
    const char* mixed = "ADH:RC4-MD5:NULL-SHA:ECDHE-RSA-AES128-GCM-SHA256:AES128-SHA";
    const auto expected = Negotiable({0x1302, 0x1303, 0x1301, 0xC02F, 0x002F});
    Check(OfferedSuites(server, mixed) == expected);
    Check(OfferedSuites(server, mixed, "bogus") == expected);
    Check(OfferedSuites(server, "ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:+ECDHE-RSA-AES128-SHA:!TLSv1.3") ==
        Negotiable({0xC014, 0xC013}));
}

void TestReset(Server& server) {
    auto thread = server.Spawn(ServerMode::Reset);
    const int sock = OpenGuestSocket(server.port);
    TlsConfig* config = MakeConfig(RootPem, sizeof(RootPem) - 1);
    TlsContext* client = tls_client_nid_postfix();
    Check(client != nullptr);
    Check(tls_configure_nid_postfix(client, config) == 0);
    Check(tls_connect_socket_nid_postfix(client, sock, "localhost") == 0);
    Check(tls_handshake_nid_postfix(client) == 0);
    Check(tls_write_nid_postfix(client, "p", 1) == 1);

    std::array<char, 8> reply{};
    Check(tls_read_nid_postfix(client, reply.data(), reply.size()) == -1);
    const char* err = tls_error_nid_postfix(client);
    Check(err != nullptr && std::strncmp(err, "read:", 5) == 0);
    Check(std::strstr(err, "host socket error") == nullptr);

    tls_free_nid_postfix(client);
    tls_config_free_nid_postfix(config);
    Check(close_nid_postfix(sock) == 0);
    thread.join();
}

}

int main() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    RegisterHeap();
    Server server;
    TestHandshakeAndExchange(server);
    TestCloseAfterEof(server, false);
    TestCloseAfterEof(server, true);
    TestImplicitHandshakeAndNoVerifyName(server, "mismatch.example");
    TestImplicitHandshakeAndNoVerifyName(server, nullptr);
    TestNonBlockingPoll(server);
    TestCloseWithPendingWrite(server);
    TestResumedWriteLength(server, 16384);
    TestResumedWriteLength(server, 1024);
    TestResumedWriteLength(server, 4096, ServerMode::RenegotiatePendingWrite);
    TestResumedWriteLength(server, 0);
#ifdef _WIN32
    TestWriteBehindStalledAlert(server);
#endif
    TestErrors(server);
    TestSystemCaFallback(server);
    TestPresetCiphers(server);
    TestCustomCiphers(server);
    TestReset(server);
    std::puts("libtls transport tests passed");
    return 0;
}

#include "prx/libcurl/src/CurlHost.hpp"
#include "prx/libcurl/libcurl.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/SslCertificateFixture.hpp"
#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_cache.h>
#include <mbedtls/x509_crt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

extern "C" int CurlTlsSeed_nid_no_patch(mbedtls_ctr_drbg_context* random, int (*entropy)(void*, unsigned char*, std::size_t), void* state,
                                        const unsigned char* custom, std::size_t length);

namespace {

constexpr std::uint32_t TimeoutMilliseconds = 5000;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "failure at %u\n", location.line());
    std::exit(1);
}

void RequireResult(CURLcode actual, CURLcode expected, std::source_location location = std::source_location::current()) {
    if (actual == expected) return;
    std::fprintf(stderr, "failure at %u: curl returned %d, expected %d\n", location.line(), static_cast<int>(actual), static_cast<int>(expected));
    std::exit(1);
}

template<std::size_t TSize>
const unsigned char* Bytes(const char (&text)[TSize]) {
    return reinterpret_cast<const unsigned char*>(text);
}

std::string Pattern(std::size_t length) {
    std::string bytes(length, '\0');
    for (std::size_t index = 0; index < length; ++index) bytes[index] = static_cast<char>(index * 31 + index / 251);
    return bytes;
}

struct ServerOptions {
    std::size_t connections = 1;
    bool requireClientCertificate = false;
    bool closeNotify = true;
    std::string reply = "HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nsecure";
    bool closeAfterReply = false;
};

class Server {
public:
    explicit Server(ServerOptions value = {}) : options(std::move(value)) {
        mbedtls_net_init(&listener);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_x509_crt_init(&certificate);
        mbedtls_x509_crt_init(&authority);
        mbedtls_pk_init(&key);
        mbedtls_ssl_config_init(&config);
        mbedtls_ssl_cache_init(&cache);
        Require(mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) == 0);
        Require(mbedtls_x509_crt_parse(&certificate, Bytes(ServerPem), sizeof(ServerPem)) == 0);
        Require(mbedtls_x509_crt_parse(&authority, Bytes(RootPem), sizeof(RootPem)) == 0);
        Require(mbedtls_pk_parse_key(&key, Bytes(ServerKey), sizeof(ServerKey), nullptr, 0, mbedtls_ctr_drbg_random, &random) == 0);
        Require(mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
        mbedtls_ssl_conf_read_timeout(&config, TimeoutMilliseconds);
        mbedtls_ssl_conf_authmode(&config, options.requireClientCertificate ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_ca_chain(&config, &authority, nullptr);
        mbedtls_ssl_conf_verify(&config, RecordClient, this);
        mbedtls_ssl_conf_session_cache(&config, this, FindSession, StoreSession);
        Require(mbedtls_ssl_conf_own_cert(&config, &certificate, &key) == 0);
        Require(mbedtls_net_bind(&listener, "127.0.0.1", "0", MBEDTLS_NET_PROTO_TCP) == 0);
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        Require(getsockname(listener.fd, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = std::to_string(ntohs(address.sin_port));
        thread = std::thread([this] { Serve(); });
    }

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    ~Server() {
        Finish();
        mbedtls_ssl_cache_free(&cache);
        mbedtls_ssl_config_free(&config);
        mbedtls_pk_free(&key);
        mbedtls_x509_crt_free(&authority);
        mbedtls_x509_crt_free(&certificate);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
        mbedtls_net_free(&listener);
    }

    void Finish() {
        if (thread.joinable()) thread.join();
    }

    const std::string& Port() const {
        return port;
    }

    std::size_t accepted = 0;
    std::size_t resumed = 0;
    std::vector<std::string> requests;
    std::string clientName;

private:
    ServerOptions options;
    std::string port;
    std::thread thread;
    mbedtls_net_context listener;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt certificate;
    mbedtls_x509_crt authority;
    mbedtls_pk_context key;
    mbedtls_ssl_config config;
    mbedtls_ssl_cache_context cache;

    static int RecordClient(void* opaque, mbedtls_x509_crt* received, int depth, std::uint32_t*) {
        char name[256];
        if (depth != 0) return 0;
        Require(mbedtls_x509_dn_gets(name, sizeof(name), &received->subject) > 0);
        static_cast<Server*>(opaque)->clientName = name;
        return 0;
    }

    static int FindSession(void* opaque, const unsigned char* id, std::size_t length, mbedtls_ssl_session* session) {
        auto& server = *static_cast<Server*>(opaque);
        const int result = mbedtls_ssl_cache_get(&server.cache, id, length, session);
        if (result == 0) ++server.resumed;
        return result;
    }

    static int StoreSession(void* opaque, const unsigned char* id, std::size_t length, const mbedtls_ssl_session* session) {
        return mbedtls_ssl_cache_set(&static_cast<Server*>(opaque)->cache, id, length, session);
    }

    void Serve() {
        while (accepted < options.connections) {
            if (mbedtls_net_poll(&listener, MBEDTLS_NET_POLL_READ, TimeoutMilliseconds) != MBEDTLS_NET_POLL_READ) return;
            mbedtls_net_context client;
            mbedtls_net_init(&client);
            Require(mbedtls_net_accept(&listener, &client, nullptr, 0, nullptr) == 0);
            ++accepted;
            mbedtls_ssl_context tls;
            mbedtls_ssl_init(&tls);
            Require(mbedtls_ssl_setup(&tls, &config) == 0);
            mbedtls_ssl_set_bio(&tls, &client, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
            if (mbedtls_ssl_handshake(&tls) == 0) Exchange(tls);
            mbedtls_ssl_free(&tls);
            mbedtls_net_free(&client);
        }
    }

    static bool ReadRequest(mbedtls_ssl_context& tls, std::string& request) {
        std::array<unsigned char, 4096> buffer;
        std::size_t total = std::string::npos;
        while (request.size() < total) {
            const int count = mbedtls_ssl_read(&tls, buffer.data(), buffer.size());
            if (count <= 0) return false;
            request.append(reinterpret_cast<const char*>(buffer.data()), static_cast<std::size_t>(count));
            const auto end = request.find("\r\n\r\n");
            if (total != std::string::npos || end == std::string::npos) continue;
            const auto field = request.find("Content-Length: ");
            total = end + 4 + (field < end ? std::strtoul(request.c_str() + field + 16, nullptr, 10) : 0);
        }
        return true;
    }

    void Exchange(mbedtls_ssl_context& tls) {
        for (std::string request; ReadRequest(tls, request); request.clear()) {
            requests.push_back(request);
            for (std::size_t sent = 0; sent < options.reply.size();) {
                const int count = mbedtls_ssl_write(&tls, reinterpret_cast<const unsigned char*>(options.reply.data()) + sent, options.reply.size() - sent);
                if (count <= 0) return;
                sent += static_cast<std::size_t>(count);
            }
            if (options.closeAfterReply) break;
        }
        if (options.closeNotify) mbedtls_ssl_close_notify(&tls);
    }
};

size_t APS5_VABI Write(char* buffer, size_t size, size_t count, void* opaque) {
    static_cast<std::string*>(opaque)->append(buffer, size * count);
    return size * count;
}

class Client {
public:
    explicit Client(const Server& server, const std::string& host = "localhost") {
        Require(easy != nullptr);
        Set(CURLOPT_URL, ("https://" + host + ":" + server.Port() + "/").c_str());
        addresses = curl_slist_append(nullptr, ("localhost:" + server.Port() + ":127.0.0.1").c_str());
        Require(addresses != nullptr);
        Set(CURLOPT_RESOLVE, addresses);
        Set(CURLOPT_NOPROXY, "*");
        Set(CURLOPT_CAPATH, nullptr);
        Set(CURLOPT_TIMEOUT, std::int64_t{10});
        Set(CURLOPT_WRITEFUNCTION, Write);
        Set(CURLOPT_WRITEDATA, &body);
    }

    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    ~Client() {
        curl_easy_cleanup_nid_postfix(easy);
        curl_slist_free_all(addresses);
    }

    template<class TValue>
    void Set(CURLoption option, TValue value) {
        Require(curl_easy_setopt_nid_postfix(easy, option, value) == CURLE_OK);
    }

    CURLcode Perform() {
        body.clear();
        return static_cast<CURLcode>(curl_easy_perform_nid_postfix(easy));
    }

    std::string body;

private:
    decltype(curl_easy_init_nid_postfix()) easy = curl_easy_init_nid_postfix();
    decltype(curl_slist_append(nullptr, nullptr)) addresses = nullptr;
};

class GuestFiles {
public:
    GuestFiles() {
        Require(mkdir_nid_postfix(directory.c_str(), 0755) == 0);
        root = Add("root.pem", RootPem);
        stranger = Add("stranger.pem", ClientPem);
        certificate = Add("client.pem", ClientPem);
        key = Add("client.key", ClientKey);
        MakePins();
    }

    GuestFiles(const GuestFiles&) = delete;
    GuestFiles& operator=(const GuestFiles&) = delete;

    ~GuestFiles() {
        for (const auto& name : names) Require(remove_nid_postfix(name.c_str()) == 0);
        Require(rmdir_nid_postfix(directory.c_str()) == 0);
    }

    std::string root;
    std::string stranger;
    std::string certificate;
    std::string key;
    std::string serverPin;
    std::string clientPin;
    std::string serverPublicKey;
    std::string clientPublicKey;

private:
    std::string directory = "/anyps5-curl-https-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    std::vector<std::string> names;

    std::string Add(const std::string& name, const std::string& text) {
        const std::string path = directory + "/" + name;
        auto* file = fopen_nid_postfix(path.c_str(), "wb");
        Require(file != nullptr);
        Require(fwrite_nid_postfix(text.data(), 1, text.size(), file) == text.size());
        Require(fclose_nid_postfix(file) == 0);
        names.push_back(path);
        return path;
    }

    template<std::size_t TSize>
    std::pair<std::string, std::string> Pin(const std::string& name, const char (&pem)[TSize]) {
        mbedtls_x509_crt parsed;
        mbedtls_x509_crt_init(&parsed);
        Require(mbedtls_x509_crt_parse(&parsed, Bytes(pem), TSize) == 0);
        std::array<unsigned char, 1024> buffer{};
        const int length = mbedtls_pk_write_pubkey_der(&parsed.pk, buffer.data(), buffer.size());
        Require(length > 0);
        std::array<unsigned char, 32> digest;
        Require(mbedtls_sha256(buffer.data() + buffer.size() - length, static_cast<std::size_t>(length), digest.data(), 0) == 0);
        std::array<unsigned char, 64> encoded{};
        std::size_t encodedLength = 0;
        Require(mbedtls_base64_encode(encoded.data(), encoded.size(), &encodedLength, digest.data(), digest.size()) == 0);
        Require(mbedtls_pk_write_pubkey_pem(&parsed.pk, buffer.data(), buffer.size()) == 0);
        mbedtls_x509_crt_free(&parsed);
        return {"sha256//" + std::string(reinterpret_cast<const char*>(encoded.data()), encodedLength),
            Add(name, reinterpret_cast<const char*>(buffer.data()))};
    }

    void MakePins() {
        std::tie(serverPin, serverPublicKey) = Pin("server.pub", ServerPem);
        std::tie(clientPin, clientPublicKey) = Pin("client.pub", ClientPem);
    }
};

void TestFailedSeed() {
    bool available = false;
    const auto entropy = [](void* state, unsigned char* output, std::size_t length) {
        std::memset(output, 0x5a, length);
        return *static_cast<bool*>(state) ? 0 : -1;
    };
    mbedtls_ctr_drbg_context random;
    mbedtls_ctr_drbg_init(&random);
    std::array<unsigned char, 32> output;
    Require(CurlTlsSeed_nid_no_patch(&random, entropy, &available, nullptr, 0) == MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED);
    Require(mbedtls_ctr_drbg_random(&random, output.data(), output.size()) == MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED);
    available = true;
    Require(mbedtls_ctr_drbg_random(&random, output.data(), output.size()) == 0);
    mbedtls_ctr_drbg_free(&random);
}

void TestTrustedTransfer(const GuestFiles& files) {
    const std::string upload = Pattern(200000);
    const std::string download = Pattern(300000);
    Server server({.reply = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(download.size()) + "\r\n\r\n" + download});
    {
        Client client(server);
        client.Set(CURLOPT_CAINFO, files.root.c_str());
        client.Set(CURLOPT_POSTFIELDSIZE, static_cast<std::int64_t>(upload.size()));
        client.Set(CURLOPT_POSTFIELDS, upload.data());
        client.Set(CURLOPT_EXPECT_100_TIMEOUT_MS, std::int64_t{1});
        for (int round = 0; round < 2; ++round) {
            RequireResult(client.Perform(), CURLE_OK);
            Require(client.body == download);
        }
    }
    server.Finish();
    Require(server.accepted == 1 && server.requests.size() == 2);
    for (const auto& request : server.requests) Require(request.starts_with("POST / HTTP/1.1\r\n") && request.ends_with("\r\n\r\n" + upload));
}

void TestPeerVerification(const GuestFiles& files) {
    struct Case {
        const char* host;
        const std::string* authority;
        std::int64_t verifyPeer;
        std::int64_t verifyHost;
        CURLcode expected;
    };
    for (const auto& [host, authority, verifyPeer, verifyHost, expected] : {
             Case{"localhost", &files.root, 1, 2, CURLE_OK},
             Case{"localhost", &files.stranger, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"localhost", nullptr, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"localhost", &files.stranger, 0, 2, CURLE_OK},
             Case{"127.0.0.1", &files.root, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"127.0.0.1", &files.root, 1, 0, CURLE_OK},
             Case{"localhost", nullptr, 0, 2, CURLE_OK},
             Case{"127.0.0.1", &files.root, 0, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"127.0.0.1", nullptr, 0, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"localhost", &files.stranger, 1, 0, CURLE_PEER_FAILED_VERIFICATION},
             Case{"127.0.0.1", nullptr, 0, 0, CURLE_OK}}) {
        Server server;
        {
            Client client(server, host);
            client.Set(CURLOPT_CAINFO, authority ? authority->c_str() : nullptr);
            client.Set(CURLOPT_SSL_VERIFYPEER, verifyPeer);
            client.Set(CURLOPT_SSL_VERIFYHOST, verifyHost);
            RequireResult(client.Perform(), expected);
            Require(client.body == (expected == CURLE_OK ? "secure" : ""));
        }
        server.Finish();
        Require(server.accepted == 1 && server.requests.size() == (expected == CURLE_OK ? 1 : 0));
    }
}

void TestClientCertificate(const GuestFiles& files) {
    for (const bool present : {false, true}) {
        Server server({.requireClientCertificate = true});
        {
            Client client(server);
            client.Set(CURLOPT_CAINFO, files.root.c_str());
            if (present) {
                client.Set(CURLOPT_SSLCERT, files.certificate.c_str());
                client.Set(CURLOPT_SSLKEY, files.key.c_str());
            }
            RequireResult(client.Perform(), present ? CURLE_OK : CURLE_SSL_CONNECT_ERROR);
        }
        server.Finish();
        Require(server.requests.size() == (present ? 1 : 0));
        Require((server.clientName.find("CN=AnyPS5 fixture client") != std::string::npos) == present);
    }
}

void TestMissingClientCertificateKeepsItsError(const GuestFiles& files) {
    Server server({.requireClientCertificate = true});
    Client client(server, "127.0.0.1");
    client.Set(CURLOPT_CAINFO, files.root.c_str());
    client.Set(CURLOPT_SSL_VERIFYHOST, std::int64_t{0});
    RequireResult(client.Perform(), CURLE_SSL_CONNECT_ERROR);
}

void TestClientCertificateNeedsVerifiedServer(const GuestFiles& files) {
    struct Case {
        const char* host;
        const std::string* authority;
        std::int64_t verifyPeer;
        std::int64_t verifyHost;
        CURLcode expected;
    };
    for (const auto& [host, authority, verifyPeer, verifyHost, expected] : {
             Case{"localhost", &files.stranger, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"localhost", nullptr, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"127.0.0.1", &files.root, 1, 2, CURLE_PEER_FAILED_VERIFICATION},
             Case{"127.0.0.1", &files.root, 1, 0, CURLE_OK},
             Case{"localhost", &files.stranger, 0, 2, CURLE_OK}}) {
        Server server({.requireClientCertificate = true});
        {
            Client client(server, host);
            client.Set(CURLOPT_CAINFO, authority ? authority->c_str() : nullptr);
            client.Set(CURLOPT_SSL_VERIFYPEER, verifyPeer);
            client.Set(CURLOPT_SSL_VERIFYHOST, verifyHost);
            client.Set(CURLOPT_SSLCERT, files.certificate.c_str());
            client.Set(CURLOPT_SSLKEY, files.key.c_str());
            RequireResult(client.Perform(), expected);
        }
        server.Finish();
        Require(server.accepted == 1 && server.requests.size() == (expected == CURLE_OK ? 1 : 0));
        Require(server.clientName.empty() == (expected != CURLE_OK));
    }
}

void TestPinnedPublicKey(const GuestFiles& files) {
    for (const auto& [pin, expected] : {
             std::pair{files.serverPin, CURLE_OK},
             std::pair{files.serverPublicKey, CURLE_OK},
             std::pair{files.clientPin, CURLE_SSL_PINNEDPUBKEYNOTMATCH},
             std::pair{files.clientPublicKey, CURLE_SSL_PINNEDPUBKEYNOTMATCH}}) {
        Server server;
        {
            Client client(server);
            client.Set(CURLOPT_CAINFO, files.root.c_str());
            client.Set(CURLOPT_PINNEDPUBLICKEY, pin.c_str());
            RequireResult(client.Perform(), expected);
        }
        server.Finish();
        Require(server.requests.size() == (expected == CURLE_OK ? 1 : 0));
    }
}

void TestProtocolVersions(const GuestFiles& files) {
    for (const auto& [version, expected] : {
             std::pair{std::int64_t{CURL_SSLVERSION_TLSv1_0}, CURLE_OK},
             std::pair{std::int64_t{CURL_SSLVERSION_TLSv1_2}, CURLE_OK},
             std::pair{std::int64_t{CURL_SSLVERSION_TLSv1_2} | CURL_SSLVERSION_MAX_TLSv1_2, CURLE_OK},
             std::pair{std::int64_t{CURL_SSLVERSION_TLSv1_3}, CURLE_SSL_CONNECT_ERROR}}) {
        Server server;
        Client client(server);
        client.Set(CURLOPT_CAINFO, files.root.c_str());
        client.Set(CURLOPT_SSLVERSION, version);
        RequireResult(client.Perform(), expected);
    }
}

void TestSessionReuse(const GuestFiles& files) {
    for (const bool cached : {false, true}) {
        Server server({.connections = 2});
        {
            Client client(server);
            client.Set(CURLOPT_CAINFO, files.root.c_str());
            client.Set(CURLOPT_PINNEDPUBLICKEY, files.serverPin.c_str());
            client.Set(CURLOPT_FORBID_REUSE, std::int64_t{1});
            client.Set(CURLOPT_SSL_SESSIONID_CACHE, std::int64_t{cached});
            for (int round = 0; round < 2; ++round) {
                RequireResult(client.Perform(), CURLE_OK);
                Require(client.body == "secure");
            }
        }
        server.Finish();
        Require(server.accepted == 2 && server.requests.size() == 2 && server.resumed == (cached ? 1 : 0));
    }
}

void TestRejectedSessionIsNotReused(const GuestFiles& files) {
    Server server({.connections = 3});
    {
        Client client(server, "127.0.0.1");
        client.Set(CURLOPT_CAINFO, files.root.c_str());
        client.Set(CURLOPT_SSL_VERIFYPEER, std::int64_t{0});
        client.Set(CURLOPT_SSL_VERIFYHOST, std::int64_t{0});
        RequireResult(client.Perform(), CURLE_OK);
        client.Set(CURLOPT_SSL_VERIFYHOST, std::int64_t{2});
        for (int round = 0; round < 2; ++round) RequireResult(client.Perform(), CURLE_PEER_FAILED_VERIFICATION);
    }
    server.Finish();
    Require(server.accepted == 3 && server.requests.size() == 1 && server.resumed == 0);
}

void TestShutdown(const GuestFiles& files) {
    for (const bool notify : {true, false}) {
        Server server({.closeNotify = notify, .reply = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nsecure", .closeAfterReply = true});
        Client client(server);
        client.Set(CURLOPT_CAINFO, files.root.c_str());
        RequireResult(client.Perform(), notify ? CURLE_OK : CURLE_RECV_ERROR);
        Require(client.body == "secure");
    }
}

}

int main() {
#ifdef _WIN32
    WSADATA data;
    Require(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    Require(curl_global_init_nid_postfix(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    TestFailedSeed();
    {
        const GuestFiles files;
        TestTrustedTransfer(files);
        TestPeerVerification(files);
        TestClientCertificate(files);
        TestMissingClientCertificateKeepsItsError(files);
        TestClientCertificateNeedsVerifiedServer(files);
        TestPinnedPublicKey(files);
        TestProtocolVersions(files);
        TestSessionReuse(files);
        TestRejectedSessionIsNotReused(files);
        TestShutdown(files);
    }
    curl_global_cleanup_nid_postfix();
#ifdef _WIN32
    WSACleanup();
#endif
}

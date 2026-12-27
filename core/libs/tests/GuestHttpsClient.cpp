#include "prx/libSceHttp/libSceHttp.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SslCertificateFixture.hpp"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <csignal>
#endif
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;

constexpr std::size_t PayloadSize = 100000;

void Check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

std::uint8_t Byte(std::size_t offset) { return static_cast<std::uint8_t>(offset % 251); }

std::string Payload(std::size_t first, std::size_t size) {
    std::string bytes(size, '\0');
    for (std::size_t index = 0; index < size; ++index) bytes[index] = static_cast<char>(Byte(first + index));
    return bytes;
}

struct Identity {
    const char* certificate;
    std::size_t certificateSize;
    const char* key;
    std::size_t keySize;
};

constexpr Identity Trusted{ServerPem, sizeof(ServerPem), ServerKey, sizeof(ServerKey)};
constexpr Identity Expired{ExpiredServerPem, sizeof(ExpiredServerPem), ExpiredServerKey, sizeof(ExpiredServerKey)};
constexpr Identity Future{FutureServerPem, sizeof(FutureServerPem), FutureServerKey, sizeof(FutureServerKey)};
constexpr Identity Address{AddressServerPem, sizeof(AddressServerPem), AddressServerKey, sizeof(AddressServerKey)};

class Peer {
public:
    explicit Peer(mbedtls_net_context accepted) : client(accepted) {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_x509_crt_init(&certificate);
        mbedtls_pk_init(&key);
        mbedtls_ssl_config_init(&config);
        mbedtls_ssl_init(&ssl);
    }

    ~Peer() {
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&config);
        mbedtls_pk_free(&key);
        mbedtls_x509_crt_free(&certificate);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
        mbedtls_net_free(&client);
    }

    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;

    bool Accept(const Identity& identity) {
        const auto bytes = [](const char* text) { return reinterpret_cast<const unsigned char*>(text); };
        Check(mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) == 0 &&
            mbedtls_x509_crt_parse(&certificate, bytes(identity.certificate), identity.certificateSize) == 0 &&
            mbedtls_pk_parse_key(&key, bytes(identity.key), identity.keySize, nullptr, 0, mbedtls_ctr_drbg_random, &random) == 0 &&
            mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0 &&
            mbedtls_ssl_conf_own_cert(&config, &certificate, &key) == 0, "server configuration failed");
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
        mbedtls_ssl_conf_read_timeout(&config, 5000);
        mbedtls_ssl_conf_sni(&config, RecordName, this);
        Check(mbedtls_ssl_setup(&ssl, &config) == 0, "server session setup failed");
        mbedtls_ssl_set_bio(&ssl, this, Transmit, nullptr, Receive);
        secure = mbedtls_ssl_handshake(&ssl) == 0;
        return secure;
    }

    std::string Request() {
        std::string request;
        std::vector<char> buffer(16384);
        while (!request.ends_with("\r\n\r\n")) {
            auto* const bytes = reinterpret_cast<unsigned char*>(buffer.data());
            const int count = secure ? mbedtls_ssl_read(&ssl, bytes, buffer.size()) : mbedtls_net_recv_timeout(&client, bytes, buffer.size(), 5000);
            if (count <= 0) return {};
            request.append(buffer.data(), static_cast<std::size_t>(count));
        }
        return request;
    }

    void Write(const std::string& text) {
        for (std::size_t sent = 0; sent < text.size();) {
            const auto* const bytes = reinterpret_cast<const unsigned char*>(text.data() + sent);
            const int count = secure ? mbedtls_ssl_write(&ssl, bytes, text.size() - sent) : mbedtls_net_send(&client, bytes, text.size() - sent);
            if (count <= 0) return;
            sent += static_cast<std::size_t>(count);
        }
    }

    void WriteEmptyRecords() {
        for (int index = 0; index < 3; ++index) Check(mbedtls_ssl_write(&ssl, nullptr, 0) == 0, "writing an empty record failed");
    }

    void Notify() { mbedtls_ssl_close_notify(&ssl); }

    bool ReceiveHello() {
        unsigned char byte;
        return mbedtls_net_recv_timeout(&client, &byte, 1, 5000) == 1;
    }

    bool PeerNotified() {
        unsigned char byte;
        return mbedtls_ssl_read(&ssl, &byte, 1) == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    }

    std::string name;
    bool fragmented = false;

private:
    static int RecordName(void* argument, mbedtls_ssl_context*, const unsigned char* text, std::size_t size) {
        static_cast<Peer*>(argument)->name.assign(reinterpret_cast<const char*>(text), size);
        return 0;
    }

    static int Transmit(void* argument, const unsigned char* data, std::size_t size) {
        auto& peer = *static_cast<Peer*>(argument);
        if (!peer.fragmented) return mbedtls_net_send(&peer.client, data, size);
        if (++peer.fragments % 16 == 0) std::this_thread::sleep_for(1ms);
        return mbedtls_net_send(&peer.client, data, std::min<std::size_t>(size, 61));
    }

    static int Receive(void* argument, unsigned char* data, std::size_t size, std::uint32_t timeout) {
        return mbedtls_net_recv_timeout(&static_cast<Peer*>(argument)->client, data, size, timeout);
    }

    mbedtls_net_context client;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;
    mbedtls_ssl_config config;
    mbedtls_ssl_context ssl;
    bool secure = false;
    unsigned fragments = 0;
};

class Server {
public:
    using Handler = std::function<void(Peer&, int)>;

    explicit Server(Handler action, const char* address = "127.0.0.1") : handler(std::move(action)) {
        mbedtls_net_init(&listener);
        available = mbedtls_net_bind(&listener, address, "0", MBEDTLS_NET_PROTO_TCP) == 0;
        if (!available) {
            Check(std::strcmp(address, "::1") == 0, std::string("cannot listen on ") + address);
            return;
        }
        sockaddr_storage bound{};
        socklen_t size = sizeof(bound);
        Check(getsockname(listener.fd, reinterpret_cast<sockaddr*>(&bound), &size) == 0, "listener has no port");
        port = std::to_string(ntohs(bound.ss_family == AF_INET6 ? reinterpret_cast<sockaddr_in6*>(&bound)->sin6_port
            : reinterpret_cast<sockaddr_in*>(&bound)->sin_port));
        thread = std::thread([this] { Serve(); });
    }

    ~Server() {
        stopping = true;
        if (thread.joinable()) thread.join();
        mbedtls_net_free(&listener);
    }

    int Accepted() {
        stopping = true;
        if (thread.joinable()) thread.join();
        if (!failure.empty()) throw std::runtime_error(failure);
        return accepted;
    }

    bool Available() const { return available; }
    std::string Url(const std::string& host, const std::string& target = "/payload.bin", const std::string& scheme = "https") const {
        return scheme + "://" + host + ":" + port + target;
    }

    std::string port;

private:
    void Serve() {
        for (;;) {
            const bool last = stopping;
            if (mbedtls_net_poll(&listener, MBEDTLS_NET_POLL_READ, last ? 0 : 20) != MBEDTLS_NET_POLL_READ) {
                if (last) return;
                continue;
            }
            mbedtls_net_context client;
            mbedtls_net_init(&client);
            if (mbedtls_net_accept(&listener, &client, nullptr, 0, nullptr) != 0) {
                if (!last) continue;
                failure = "a waiting connection was not accepted";
                return;
            }
            Peer peer(client);
            try { handler(peer, accepted++); } catch (const std::exception& error) { failure = error.what(); }
        }
    }

    Handler handler;
    mbedtls_net_context listener;
    std::thread thread;
    std::atomic_bool stopping = false;
    bool available = false;
    int accepted = 0;
    std::string failure;
};

std::string Answer(const std::string& request) {
    const auto field = request.find("\r\nRange: bytes=");
    Check(field != std::string::npos, "request has no range");
    char* cursor = nullptr;
    const auto first = std::strtoull(request.c_str() + field + 15, &cursor, 10);
    const auto last = std::min<unsigned long long>(std::strtoull(cursor + 1, nullptr, 10), PayloadSize - 1);
    const auto body = Payload(first, last - first + 1);
    return "HTTP/1.1 206 Partial Content\r\nETag: \"v1\"\r\nContent-Range: bytes " + std::to_string(first) + "-" + std::to_string(last) + "/" +
        std::to_string(PayloadSize) + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

void Respond(Peer& peer, const Identity& identity) {
    Check(peer.Accept(identity), "a valid connection was refused");
    const auto request = peer.Request();
    Check(!request.empty(), "a valid connection sent no request");
    peer.Write(Answer(request));
    peer.Notify();
}

std::string Location(const std::string& url) {
    return "HTTP/1.1 302 Found\r\nLocation: " + url + "\r\nContent-Length: 0\r\n\r\n";
}

using Client = std::unique_ptr<Aps5HttpClient, decltype(&Aps5HttpClient_Destroy_nid_postfix)>;
Client Create() { return Client(Aps5HttpClient_Create_nid_postfix(), Aps5HttpClient_Destroy_nid_postfix); }
bool Open(const Client& client, const std::string& url) { return Aps5HttpClient_Open_nid_postfix(client.get(), url.c_str()) == 1; }

void Read(const Client& client, std::size_t offset, std::size_t size) {
    std::vector<std::uint8_t> bytes(4096);
    while (size) {
        const auto count = Aps5HttpClient_Read_nid_postfix(client.get(), bytes.data(), static_cast<std::int32_t>(std::min(size, bytes.size())));
        Check(count > 0, "read made no progress");
        for (std::int32_t index = 0; index < count; ++index) Check(bytes[index] == Byte(offset + index), "read returned wrong bytes");
        offset += static_cast<std::size_t>(count);
        size -= static_cast<std::size_t>(count);
    }
}

void Trust(const std::string& text) {
    const auto path = std::filesystem::current_path() / sceKernelGetFsSandboxRandomWord() / "common" / "cert" / "CA_LIST.cer";
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    Check(static_cast<bool>(file.flush()), "writing the CA list failed");
}

void CheckSource() {
    std::vector<std::string> names;
    bool notified = false;
    Server server([&](Peer& peer, int index) {
        peer.fragmented = index == 0;
        Check(peer.Accept(Trusted), "a valid connection was refused");
        names.push_back(peer.name);
        const auto request = peer.Request();
        Check(request.find("\r\nHost: localhost:") != std::string::npos, "request host differs");
        Check((request.find("\r\nIf-Range: \"v1\"\r\n") != std::string::npos) == (index != 0), "request validator differs");
        if (index == 1) peer.WriteEmptyRecords();
        peer.Write(Answer(request));
        if (index == 0) notified = peer.PeerNotified();
    });
    const auto client = Create();
    Check(Open(client, server.Url("localhost")), "HTTPS source did not open");
    Check(Aps5HttpClient_GetSize_nid_postfix(client.get()) == PayloadSize, "HTTPS source size differs");
    Read(client, 0, PayloadSize);
    Check(Aps5HttpClient_Seek_nid_postfix(client.get(), 10, 0) == 10, "HTTPS seek failed");
    Read(client, 10, 1000);
    Check(Aps5HttpClient_Seek_nid_postfix(client.get(), -5, 2) == PayloadSize - 5, "HTTPS end seek failed");
    Read(client, PayloadSize - 5, 5);
    Check(server.Accepted() == 4, "HTTPS range request count differs");
    Check(std::all_of(names.begin(), names.end(), [](const auto& name) { return name == "localhost"; }), "server name indication differs");
    Check(notified, "the client did not close its TLS stream");
}

void CheckHosts() {
    const auto open = [](const Identity& identity, const std::string& host, const std::string& expectedName, const char* address = "127.0.0.1") {
        std::string name = "unset";
        Server server([&](Peer& peer, int) { Respond(peer, identity); name = peer.name; }, address);
        if (!server.Available()) return false;
        Check(Open(Create(), server.Url(host)), "HTTPS host did not open: " + host);
        Check(server.Accepted() == 1 && name == expectedName, "server name indication differs: " + host);
        return true;
    };
    open(Trusted, "LOCALHOST", "LOCALHOST");
    open(Trusted, "localhost.", "localhost");
    open(Address, "127.0.0.1", "");
    open(Address, "127.0.0.1.", "");
    if (!open(Address, "[::1]", "", "::1")) std::puts("HTTPS IPv6 host: SKIPPED, no IPv6 loopback");
    const auto client = Create();
    Server unused([](Peer&, int) {});
    Check(!Open(client, unused.Url("[name:part]")) && unused.Accepted() == 1, "invalid IPv6 host was accepted");
}

void CheckRefusals() {
    const auto refuse = [](const Identity& identity, const std::string& host, const std::string& reason) {
        bool handshake = true;
        Server server([&](Peer& peer, int) { handshake = peer.Accept(identity); });
        const auto client = Create();
        Check(!Open(client, server.Url(host)), reason + " was accepted");
        Check(Aps5HttpClient_GetSize_nid_postfix(client.get()) == -1, reason + " left a source open");
        Check(server.Accepted() == 1 && !handshake, reason + " completed a handshake or was retried");
    };
    refuse(Trusted, "media.override.invalid", "a wrong host name");
    refuse(Trusted, "127.0.0.1", "an address missing from the certificate");
    refuse(Address, "127.0.0.2", "an address other than those in the certificate");
    refuse(Address, "localhost", "a common name beside other alternative names");
    refuse(Expired, "localhost", "an expired certificate");
    refuse(Future, "localhost", "a future certificate");
    Trust(ClientPem);
    refuse(Trusted, "localhost", "an untrusted certificate");
    refuse(Address, "127.0.0.1", "an untrusted address certificate");
    for (const char* list : {"", "no certificate\n"}) {
        Trust(list);
        Server server([](Peer&, int) {});
        bool failed = false;
        try { Open(Create(), server.Url("localhost")); }
        catch (const std::exception& error) { failed = std::string(error.what()).find("CA_LIST.cer") != std::string::npos; }
        Check(failed && server.Accepted() == 0, "a CA list without certificates was not reported before connecting");
    }
    Trust(RootPem);
    Server plain([](Peer& peer, int) {
        peer.ReceiveHello();
        peer.Write("HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n");
    });
    Check(!Open(Create(), plain.Url("localhost")) && plain.Accepted() == 1, "a plain HTTP server was accepted");
    Server closing([](Peer& peer, int) { peer.ReceiveHello(); });
    Check(!Open(Create(), closing.Url("localhost")) && closing.Accepted() == 1, "a handshake that ended early was accepted");
}

void CheckReconnect() {
    Server server([](Peer& peer, int index) {
        if (index == 1) Check(!peer.Accept(Expired), "a reconnect accepted an expired certificate");
        else Respond(peer, Trusted);
    });
    const auto client = Create();
    Check(Open(client, server.Url("localhost")), "reconnect source did not open");
    Check(Aps5HttpClient_Seek_nid_postfix(client.get(), 90000, 0) == 90000, "reconnect seek failed");
    std::uint8_t byte = 0xa5;
    bool failed = false;
    try { Aps5HttpClient_Read_nid_postfix(client.get(), &byte, 1); } catch (const std::exception&) { failed = true; }
    Check(failed && byte == 0xa5, "a refused reconnect returned data");
    Read(client, 90000, 100);
    Check(server.Accepted() == 3, "reconnect count differs");
}

void CheckRedirects() {
    Server target([](Peer& peer, int) { Respond(peer, Trusted); });
    Server plain([&](Peer& peer, int) {
        peer.Request();
        peer.Write(Location(target.Url("localhost")));
    });
    const auto upgraded = Create();
    Check(Open(upgraded, plain.Url("localhost", "/", "http")), "redirect from HTTP to HTTPS failed");
    Check(Aps5HttpClient_Seek_nid_postfix(upgraded.get(), 90000, 0) == 90000, "redirected seek failed");
    Read(upgraded, 90000, 100);
    Check(plain.Accepted() == 1, "a redirected source was reopened from its first URL");
    Server secure([&](Peer& peer, int index) {
        Check(peer.Accept(Trusted), "redirecting connection was refused");
        const auto request = peer.Request();
        if (index == 0) peer.Write(Location("//localhost:" + target.port + "/network"));
        else if (index == 1) peer.Write(Location("/relative"));
        else {
            Check(request.starts_with("GET /relative "), "relative redirect target differs");
            peer.Write(Answer(request));
        }
    });
    Check(Open(Create(), secure.Url("localhost")), "network-path redirect left HTTPS");
    Check(Open(Create(), secure.Url("localhost")), "relative redirect left HTTPS");
    Check(secure.Accepted() == 3 && target.Accepted() == 3, "redirect connection count differs");
    Server insecure([](Peer& peer, int) { peer.Write(Answer(peer.Request())); });
    Server downgrading([&](Peer& peer, int) {
        Check(peer.Accept(Trusted), "downgrading connection was refused");
        peer.Request();
        peer.Write(Location(insecure.Url("localhost", "/", "http")));
    });
    Check(!Open(Create(), downgrading.Url("localhost")), "redirect from HTTPS to HTTP was followed");
    Check(downgrading.Accepted() == 1 && insecure.Accepted() == 0, "redirect from HTTPS to HTTP connected");
    Server untrusted([](Peer& peer, int) { Check(!peer.Accept(Expired), "redirect target with an expired certificate was accepted"); });
    Server leading([&](Peer& peer, int) {
        peer.Request();
        peer.Write(Location(untrusted.Url("localhost")));
    });
    Check(!Open(Create(), leading.Url("localhost", "/", "http")) && untrusted.Accepted() == 1, "redirect skipped certificate verification");
}

void CheckTruncation() {
    const auto open = [](const std::string& reply, bool notify) {
        Server server([&](Peer& peer, int) {
            Check(peer.Accept(Trusted), "truncating connection was refused");
            peer.Request();
            peer.Write(reply);
            if (notify) peer.Notify();
        });
        const auto client = Create();
        const bool opened = Open(client, server.Url("localhost"));
        if (opened) {
            Check(Aps5HttpClient_GetSize_nid_postfix(client.get()) == 1000, "complete body size differs");
            Read(client, 0, 1000);
        }
        Check(server.Accepted() == 1, "truncated response was retried");
        return opened;
    };
    const auto body = Payload(0, 1000);
    Check(open("HTTP/1.1 200 OK\r\n\r\n" + body, true), "a body ended by close_notify was refused");
    Check(!open("HTTP/1.1 200 OK\r\n\r\n" + body, false), "a body cut without close_notify was accepted");
    Check(open("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n" + body, false), "a complete sized body without close_notify was refused");
    Check(!open("HTTP/1.1 200 OK\r\nContent-Length: 1001\r\n\r\n" + body, false), "a short sized body was accepted");
    Check(!open("HTTP/1.1 200 OK\r\nContent-Length: 1001\r\n\r\n" + body, true), "a short sized body with close_notify was accepted");
    Check(!open("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3e8\r\n" + body + "\r\n", false), "a chunked body without its end was accepted");
}

void CheckLongRequest() {
    const std::string target = "/" + std::string(4 * 1024 * 1024, 'a');
    Server server([&](Peer& peer, int) {
        Check(peer.Accept(Trusted), "long request connection was refused");
        std::this_thread::sleep_for(200ms);
        const auto request = peer.Request();
        Check(request.starts_with("GET " + target + " HTTP/1.1\r\n"), "a long request changed in transit");
        peer.Write(Answer(request));
    });
    Check(Open(Create(), server.Url("localhost", target)) && server.Accepted() == 1, "a long request failed");
}

void CheckCancellation() {
    enum class Phase { Handshake, Read, Write };
    for (const auto phase : {Phase::Handshake, Phase::Read, Phase::Write}) {
        std::promise<void> reached;
        std::promise<void> release;
        auto released = release.get_future();
        Server server([&](Peer& peer, int index) {
            if (index != 0) return Respond(peer, Trusted);
            if (phase == Phase::Handshake) Check(peer.ReceiveHello(), "client sent no hello");
            else Check(peer.Accept(Trusted), "cancelled connection was refused");
            if (phase == Phase::Read) {
                peer.Request();
                peer.Write("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\npartial");
            }
            reached.set_value();
            released.wait_for(10s);
        });
        const auto client = Create();
        const auto url = server.Url("localhost", phase == Phase::Write ? "/" + std::string(32 * 1024 * 1024, 'a') : "/payload.bin");
        auto opening = std::async(std::launch::async, [&] { return Open(client, url); });
        const bool ready = reached.get_future().wait_for(5s) == std::future_status::ready;
        const bool blocked = opening.wait_for(500ms) == std::future_status::timeout;
        Aps5HttpClient_Stop_nid_postfix(client.get());
        const bool stopped = opening.wait_for(1s) == std::future_status::ready;
        release.set_value();
        const std::string name = phase == Phase::Handshake ? "handshake" : phase == Phase::Read ? "read" : "write";
        Check(ready && blocked, "the " + name + " did not block");
        Check(stopped && !opening.get(), "stop did not cancel the " + name);
        Check(!Open(client, server.Url("localhost")), "a stopped client opened a source");
        Aps5HttpClient_Start_nid_postfix(client.get());
        Check(Open(client, server.Url("localhost")), "restart after a stopped " + name + " failed");
        Read(client, 0, 100);
        server.Accepted();
    }
}

}

int main() {
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0 || _putenv_s("ANYPS5_DNS_OVERRIDE", "localhost=127.0.0.1,localhost.=127.0.0.1,media.override.invalid=127.0.0.1,127.0.0.1.=127.0.0.1,127.0.0.2=127.0.0.1,name:part=127.0.0.1") != 0) return 1;
#else
    std::signal(SIGPIPE, SIG_IGN);
    if (setenv("ANYPS5_DNS_OVERRIDE", "localhost=127.0.0.1,localhost.=127.0.0.1,media.override.invalid=127.0.0.1,127.0.0.1.=127.0.0.1,127.0.0.2=127.0.0.1,name:part=127.0.0.1", 1) != 0) return 1;
#endif
    try {
        Trust(RootPem);
        const std::pair<const char*, void (*)()> checks[] = {{"source", CheckSource}, {"hosts", CheckHosts}, {"refusals", CheckRefusals},
            {"reconnect", CheckReconnect}, {"redirects", CheckRedirects}, {"truncation", CheckTruncation},
            {"long request", CheckLongRequest}, {"cancellation", CheckCancellation}};
        for (const auto& [name, check] : checks) {
            const auto start = std::chrono::steady_clock::now();
            check();
            std::printf("HTTPS client %s passed in %lld ms\n", name,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "HTTPS client: %s\n", error.what());
        return 1;
    }
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#endif

#include "prx/libSceHttp/src/ClientTls.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <mbedtls/ecp.h>
#include <mbedtls/oid.h>
#include <algorithm>
#include <mutex>
#include <stdexcept>

namespace HttpTls {

namespace {

void Require(int result, const char* message) {
    if (result != 0) throw std::runtime_error(message);
}

struct Descriptor {
    int value;
    ~Descriptor() {
        if (value < 0) return;
        try { sceKernelClose(value); } catch (...) {}
    }
};

std::string ReadSystemAuthorities(const std::string& path) {
    const Descriptor descriptor{sceKernelOpen(path.c_str(), 0, 0)};
    if (descriptor.value < 0) throw std::runtime_error("HTTP client: cannot open the system CA list " + path);
    std::string text;
    std::array<char, 16384> buffer;
    for (;;) {
        const auto count = sceKernelRead(descriptor.value, buffer.data(), buffer.size());
        if (count < 0) throw std::runtime_error("HTTP client: cannot read the system CA list " + path);
        if (count == 0) return text;
        text.append(buffer.data(), static_cast<std::size_t>(count));
    }
}

}

Credentials::Credentials() {
    static std::mutex setup;
    const std::lock_guard lock(setup);
    mbedtls_ecp_grp_id_list();
    const char* const word = sceKernelGetFsSandboxRandomWord();
    if (!word) throw std::runtime_error("HTTP client: the sandbox word for the system CA list is not available");
    const auto path = std::string("/") + word + "/common/cert/CA_LIST.cer";
    const auto text = ReadSystemAuthorities(path);
    const int parsed = mbedtls_x509_crt_parse(&authorities.value, reinterpret_cast<const unsigned char*>(text.c_str()), text.size() + 1);
    if (parsed < 0 || !authorities.value.raw.p) throw std::runtime_error("HTTP client: the system CA list " + path + " has no usable certificate");
    Require(mbedtls_ctr_drbg_seed(&random.value, mbedtls_entropy_func, &entropy.value, nullptr, 0), "HTTP client: TLS random generator setup failed");
    Require(mbedtls_ssl_config_defaults(&config.value, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT),
        "HTTP client: TLS configuration failed");
    mbedtls_ssl_conf_authmode(&config.value, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_min_tls_version(&config.value, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_dhm_min_bitlen(&config.value, 2048);
    mbedtls_ssl_conf_ca_chain(&config.value, &authorities.value, nullptr);
    mbedtls_ssl_conf_rng(&config.value, mbedtls_ctr_drbg_random, &random.value);
}

const mbedtls_ssl_config& Credentials::Config() const { return config.value; }

Session::Session(const Credentials& credentials, std::string host, void* transport, mbedtls_ssl_send_t* send, mbedtls_ssl_recv_t* receive) {
    if (host.ends_with('.')) host.pop_back();
    if (inet_pton(AF_INET, host.c_str(), address.data()) == 1) addressSize = 4;
    else if (inet_pton(AF_INET6, host.c_str(), address.data()) == 1) addressSize = 16;
    else if (host.find(':') != std::string::npos) throw std::invalid_argument("HTTP client: invalid IPv6 TLS host");
    if (host.empty()) throw std::invalid_argument("HTTP client: empty TLS host");
    Require(mbedtls_ssl_setup(&ssl.value, &credentials.Config()), "HTTP client: TLS session setup failed");
    if (mbedtls_ssl_set_hostname(&ssl.value, addressSize ? nullptr : host.c_str()) != 0) throw std::invalid_argument("HTTP client: invalid TLS host");
    if (addressSize) mbedtls_ssl_set_verify(&ssl.value, CheckAddress, this);
    mbedtls_ssl_set_bio(&ssl.value, transport, send, receive, nullptr);
}

int Session::CheckAddress(void* argument, mbedtls_x509_crt* certificate, int depth, std::uint32_t* flags) {
    if (depth != 0) return 0;
    auto& session = *static_cast<Session*>(argument);
    session.addressMatched = false;
    if (mbedtls_x509_crt_has_ext_type(certificate, MBEDTLS_X509_EXT_SUBJECT_ALT_NAME)) {
        for (const auto* name = &certificate->subject_alt_names; name; name = name->next) {
            if ((name->buf.tag & MBEDTLS_ASN1_TAG_VALUE_MASK) == MBEDTLS_X509_SAN_IP_ADDRESS && name->buf.len == session.addressSize &&
                std::equal(name->buf.p, name->buf.p + name->buf.len, session.address.begin())) session.addressMatched = true;
        }
    }
    if (!session.addressMatched) *flags |= MBEDTLS_X509_BADCERT_CN_MISMATCH;
    return 0;
}

int Session::Track(int result) {
    if (result < 0 && result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE && result != MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) failed = true;
    return result;
}

int Session::Handshake() { return Track(mbedtls_ssl_handshake(&ssl.value)); }

bool Session::Verified() const {
    return mbedtls_ssl_get_verify_result(&ssl.value) == 0 && (addressSize == 0 || addressMatched);
}

int Session::Write(const char* data, std::size_t size) {
    return Track(mbedtls_ssl_write(&ssl.value, reinterpret_cast<const unsigned char*>(data), size));
}

int Session::Read(char* data, std::size_t size) {
    return Track(mbedtls_ssl_read(&ssl.value, reinterpret_cast<unsigned char*>(data), size));
}

void Session::Close() {
    if (!failed) mbedtls_ssl_close_notify(&ssl.value);
}

}

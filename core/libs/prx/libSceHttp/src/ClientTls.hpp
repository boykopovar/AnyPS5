#pragma once

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace HttpTls {

template<typename TValue, void (*Initialize)(TValue*), void (*Release)(TValue*)>
struct Owned {
    TValue value;
    Owned() { Initialize(&value); }
    ~Owned() { Release(&value); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
};

class Credentials {
public:
    Credentials();
    const mbedtls_ssl_config& Config() const;

private:
    Owned<mbedtls_entropy_context, mbedtls_entropy_init, mbedtls_entropy_free> entropy;
    Owned<mbedtls_ctr_drbg_context, mbedtls_ctr_drbg_init, mbedtls_ctr_drbg_free> random;
    Owned<mbedtls_x509_crt, mbedtls_x509_crt_init, mbedtls_x509_crt_free> authorities;
    Owned<mbedtls_ssl_config, mbedtls_ssl_config_init, mbedtls_ssl_config_free> config;
};

class Session {
public:
    Session(const Credentials& credentials, std::string host, void* transport, mbedtls_ssl_send_t* send, mbedtls_ssl_recv_t* receive);
    int Handshake();
    bool Verified() const;
    int Write(const char* data, std::size_t size);
    int Read(char* data, std::size_t size);
    void Close();

private:
    int Track(int result);
    static int CheckAddress(void* argument, mbedtls_x509_crt* certificate, int depth, std::uint32_t* flags);

    Owned<mbedtls_ssl_context, mbedtls_ssl_init, mbedtls_ssl_free> ssl;
    std::array<std::uint8_t, 16> address{};
    std::size_t addressSize = 0;
    bool addressMatched = false;
    bool failed = false;
};

}

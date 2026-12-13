#pragma once

#include "prx/libSceLibreSsl/include/TlsEngine.hpp"

#include <cstddef>
#include <cstdint>

struct CertificateKey {
    void* certificate;
    void* privateKey;
    const void* digest;
};

struct Certificate {
    CertificateKey* key;
    int valid;
    std::uint64_t maskKeyExchange;
    std::uint64_t maskAuthentication;
    void* dhTemporary;
    void* dhTemporaryCallback;
    int dhTemporaryAuto;
    void* ecdhTemporary;
    void* ecdhTemporaryCallback;
    int ecdhTemporaryAuto;
    CertificateKey keys[7];
    int references;
};

static_assert(sizeof(CertificateKey) == 24);
static_assert(offsetof(CertificateKey, certificate) == 0);
static_assert(offsetof(CertificateKey, privateKey) == 8);
static_assert(offsetof(CertificateKey, digest) == 16);
static_assert(sizeof(Certificate) == 256);
static_assert(offsetof(Certificate, key) == 0);
static_assert(offsetof(Certificate, valid) == 8);
static_assert(offsetof(Certificate, maskKeyExchange) == 16);
static_assert(offsetof(Certificate, maskAuthentication) == 24);
static_assert(offsetof(Certificate, dhTemporary) == 32);
static_assert(offsetof(Certificate, dhTemporaryCallback) == 40);
static_assert(offsetof(Certificate, dhTemporaryAuto) == 48);
static_assert(offsetof(Certificate, ecdhTemporary) == 56);
static_assert(offsetof(Certificate, ecdhTemporaryCallback) == 64);
static_assert(offsetof(Certificate, ecdhTemporaryAuto) == 72);
static_assert(offsetof(Certificate, keys) == 80);
static_assert(offsetof(Certificate, references) == 248);

struct SslPkey {
    int type;
    int saveType;
    int references;
    const void* ameth;
    void* engine;
    void* key;
    int saveParameters;
    void* attributes;
};

static_assert(sizeof(SslPkey) == 56);
static_assert(offsetof(SslPkey, type) == 0);
static_assert(offsetof(SslPkey, saveType) == 4);
static_assert(offsetof(SslPkey, references) == 8);
static_assert(offsetof(SslPkey, ameth) == 16);
static_assert(offsetof(SslPkey, engine) == 24);
static_assert(offsetof(SslPkey, key) == 32);
static_assert(offsetof(SslPkey, saveParameters) == 40);
static_assert(offsetof(SslPkey, attributes) == 48);

Certificate* NewCertificate();
Certificate* DuplicateCertificate(const Certificate& source, const char* function);
void FreeCertificate(Certificate* certificate, const char* function);
void RetainCertificate(void* certificate, const char* function);
void ReleaseCertificate(void* certificate, const char* function);
int UseCertificate(Certificate& certificate, void* guestCertificate, const char* function);
int UsePrivateKey(Certificate& certificate, void* guestKey, const char* function);
int CheckCertificateKeyPair(const Certificate& certificate, const char* function);
void PresentIdentity(void* certificateSlot, LibreSslTls::Connection& connection, const char* function);
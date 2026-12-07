#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/SslIdentity.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/x509_crt.h>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int PkeyTypeRsa = 6;
constexpr int PkeyTypeEc = 408;
constexpr int PkeyTypeGostR3410_2001 = 811;
constexpr int PkeyTypeGostR3410_2001Cc = 851;
constexpr std::int64_t MaxDerLength = 64 * 1024 * 1024;
constexpr int ErrLibSsl = 20;
constexpr int ErrFunctionNone = 0xfff;
constexpr int ReasonNullX509 = 67;
constexpr int ReasonNoCertificateAssigned = 177;
constexpr int ReasonNoPrivateKeyAssigned = 190;
constexpr int ReasonUnknownCertificateType = 247;
constexpr int ReasonX509Lib = 268;

void PutSslError(int reason) {
    LibreSslPutError_nid_no_patch(ErrLibSsl, ErrFunctionNone, reason);
}

template <typename T>
T GuestField(const void* address, const char* function) {
    T value {};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, address, sizeof(T));
    errno = savedErrno;
    if (!copied) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <typename T>
T CopyGuestRecord(const T* source, const char* function) {
    T value {};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!copied) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <typename T>
T& ValidatedGuest(T* object, const char* function) {
    CopyGuestRecord(object, function);
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(object, sizeof(T));
    errno = savedErrno;
    if (!writable) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return *object;
}

LibreSslCtxInternal& CertificateOwner(LibreSslCtx* ctx, const char* function) {
    if (!ctx) throw std::invalid_argument(std::string(function) + ": null context");
    LibreSslCtxInternal* internal = GuestField<LibreSslCtxInternal*>(&ctx->internal, function);
    if (!internal) throw std::invalid_argument(std::string(function) + ": null internal state");
    return *internal;
}

Certificate* CertificateStorage(LibreSslCtx* ctx, const char* function) {
    LibreSslCtxInternal& internal = CertificateOwner(ctx, function);
    void* certificate = GuestField<void*>(&internal.cert, function);
    if (!certificate) throw std::invalid_argument(std::string(function) + ": context without certificate storage");
    return static_cast<Certificate*>(certificate);
}

void ReadDer(const LibreSslX509CertInfo& info, std::vector<unsigned char>& der, const char* function) {
    if (!info.enc.enc || info.enc.len <= 0) return;
    if (info.enc.len > MaxDerLength)
        NotImplemented_nid_no_patch((std::string(function) + ": an implausible certificate encoding length").c_str());
    der.resize(static_cast<std::size_t>(info.enc.len));
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(der.data(), info.enc.enc, der.size());
    errno = savedErrno;
    if (!copied) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

std::vector<unsigned char> ReadDer(const LibreSslX509* certificate, const char* function) {
    std::vector<unsigned char> der;
    if (certificate && certificate->certificateInfo)
        ReadDer(*static_cast<const LibreSslX509CertInfo*>(certificate->certificateInfo), der, function);
    return der;
}

struct ParsedCertificate {
    mbedtls_x509_crt crt;

    ParsedCertificate() { mbedtls_x509_crt_init(&crt); }
    ~ParsedCertificate() { mbedtls_x509_crt_free(&crt); }
};

int CertificateKeyType(const ParsedCertificate& certificate) {
    return mbedtls_pk_get_type(&certificate.crt.pk);
}

void RequireModelledKeyType(int type, const char* function) {
    if (type == MBEDTLS_PK_ECKEY)
        NotImplemented_nid_no_patch((std::string(function) + ": the EC public key of a certificate").c_str());
    if (type != MBEDTLS_PK_RSA)
        NotImplemented_nid_no_patch((std::string(function) + ": a certificate public key of an unmodelled type").c_str());
}

std::vector<unsigned char> BigEndianBytes(const mbedtls_mpi& value) {
    std::vector<unsigned char> bytes(static_cast<std::size_t>(mbedtls_mpi_size(&value)));
    if (bytes.empty()) return bytes;
    mbedtls_mpi_write_binary(&value, bytes.data(), bytes.size());
    return bytes;
}

std::vector<unsigned char> BigEndianBytes(const Bignum& value) {
    std::vector<unsigned char> bytes;
    for (int word = value.top - 1; word >= 0; --word)
        for (int byte = 7; byte >= 0; --byte)
            bytes.push_back(static_cast<unsigned char>(value.d[word] >> (8 * byte)));
    std::size_t first = 0;
    while (first < bytes.size() && bytes[first] == 0) ++first;
    bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(first));
    return bytes;
}

bool SameInteger(const std::vector<unsigned char>& left, const std::vector<unsigned char>& right) {
    return left.size() == right.size() && std::memcmp(left.data(), right.data(), left.size()) == 0;
}

void* PubkeyFromDer(const std::vector<unsigned char>& der, const char* function) {
    ParsedCertificate certificate;
    if (mbedtls_x509_crt_parse(&certificate.crt, der.data(), der.size()) != 0) return nullptr;
    RequireModelledKeyType(CertificateKeyType(certificate), function);
    mbedtls_mpi modulus, exponent;
    mbedtls_mpi_init(&modulus);
    mbedtls_mpi_init(&exponent);
    const int exported = mbedtls_rsa_export(mbedtls_pk_rsa(certificate.crt.pk), &modulus, nullptr, nullptr, nullptr, &exponent);
    if (exported != 0) {
        mbedtls_mpi_free(&modulus);
        mbedtls_mpi_free(&exponent);
        return nullptr;
    }
    std::vector<unsigned char> modulusBytes = BigEndianBytes(modulus);
    std::vector<unsigned char> exponentBytes = BigEndianBytes(exponent);
    mbedtls_mpi_free(&modulus);
    mbedtls_mpi_free(&exponent);
    Bignum* modulusValue = BN_bin2bn_nid_postfix(modulusBytes.data(), static_cast<int>(modulusBytes.size()), nullptr);
    Bignum* exponentValue = BN_bin2bn_nid_postfix(exponentBytes.data(), static_cast<int>(exponentBytes.size()), nullptr);
    if (!modulusValue || !exponentValue) {
        if (modulusValue) BN_free_nid_postfix(modulusValue);
        if (exponentValue) BN_free_nid_postfix(exponentValue);
        return nullptr;
    }
    auto* rsa = static_cast<LibreSslRsa*>(RSA_new_nid_postfix());
    if (!rsa) {
        BN_free_nid_postfix(modulusValue);
        BN_free_nid_postfix(exponentValue);
        return nullptr;
    }
    rsa->n = modulusValue;
    rsa->e = exponentValue;
    void* pkey = EVP_PKEY_new_nid_postfix();
    if (!pkey) {
        RSA_free_nid_postfix(rsa);
        return nullptr;
    }
    EVP_PKEY_set1_RSA_nid_postfix(pkey, rsa);
    RSA_free_nid_postfix(rsa);
    return pkey;
}

void* PubkeyFromX509(const LibreSslX509* certificate, const char* function) {
    if (!certificate || !certificate->certificateInfo) return nullptr;
    const std::vector<unsigned char> der = ReadDer(certificate, function);
    if (der.empty()) return nullptr;
    return PubkeyFromDer(der, function);
}

int CheckPair(const LibreSslX509* certificate, const SslPkey& pkey, const char* function) {
    std::vector<unsigned char> der = ReadDer(certificate, function);
    if (der.empty()) return 0;
    ParsedCertificate parsed;
    if (mbedtls_x509_crt_parse(&parsed.crt, der.data(), der.size()) != 0) return 0;
    RequireModelledKeyType(CertificateKeyType(parsed), function);
    if (pkey.type != PkeyTypeRsa)
        NotImplemented_nid_no_patch((std::string(function) + ": checking a certificate against a key that is not RSA").c_str());
    const auto* rsa = static_cast<const LibreSslRsa*>(pkey.key);
    if (!rsa || !rsa->n || !rsa->e) return 0;
    mbedtls_mpi modulus, exponent;
    mbedtls_mpi_init(&modulus);
    mbedtls_mpi_init(&exponent);
    const int exported = mbedtls_rsa_export(mbedtls_pk_rsa(parsed.crt.pk), &modulus, nullptr, nullptr, nullptr, &exponent);
    if (exported != 0) {
        mbedtls_mpi_free(&modulus);
        mbedtls_mpi_free(&exponent);
        return 0;
    }
    const bool equal = SameInteger(BigEndianBytes(modulus), BigEndianBytes(*static_cast<const Bignum*>(rsa->n)))
        && SameInteger(BigEndianBytes(exponent), BigEndianBytes(*static_cast<const Bignum*>(rsa->e)));
    mbedtls_mpi_free(&modulus);
    mbedtls_mpi_free(&exponent);
    return equal ? 1 : 0;
}

int CheckPair(const void* guestCertificate, const void* guestKey, const char* function) {
    if (!guestCertificate || !guestKey) throw std::invalid_argument(std::string(function) + ": null certificate or key");
    return CheckPair(static_cast<const LibreSslX509*>(guestCertificate), *static_cast<const SslPkey*>(guestKey), function);
}

int KeySlot(int type) {
    if (type == PkeyTypeRsa) return 0;
    if (type == PkeyTypeEc) return 1;
    if (type == PkeyTypeGostR3410_2001 || type == PkeyTypeGostR3410_2001Cc) return 2;
    return -1;
}

bool ReadActiveKey(Certificate* certificate, CertificateKey& active, const char* function) {
    if (!certificate) return false;
    CertificateKey* key = GuestField<CertificateKey*>(&certificate->key, function);
    if (!key) return false;
    active = GuestField<CertificateKey>(key, function);
    return active.certificate != nullptr;
}

}

Certificate* NewCertificate() {
    auto* certificate = static_cast<Certificate*>(calloc_nid_postfix(1, sizeof(Certificate)));
    if (!certificate) return nullptr;
    certificate->key = &certificate->keys[0];
    certificate->references = 1;
    return certificate;
}

Certificate* DuplicateCertificate(const Certificate& source, const char* function) {
    if (source.dhTemporary || source.ecdhTemporary) NotImplemented_nid_no_patch("SSL_new: duplicating temporary DH or ECDH parameters");
    if (!source.key) throw std::invalid_argument(std::string(function) + ": certificate without an active key");
    auto* copy = static_cast<Certificate*>(calloc_nid_postfix(1, sizeof(Certificate)));
    if (!copy) return nullptr;
    copy->key = &copy->keys[source.key - &source.keys[0]];
    copy->valid = source.valid;
    copy->maskKeyExchange = source.maskKeyExchange;
    copy->maskAuthentication = source.maskAuthentication;
    copy->dhTemporaryCallback = source.dhTemporaryCallback;
    copy->dhTemporaryAuto = source.dhTemporaryAuto;
    copy->ecdhTemporaryCallback = source.ecdhTemporaryCallback;
    copy->ecdhTemporaryAuto = source.ecdhTemporaryAuto;
    copy->references = 1;
    for (std::size_t index = 0; index < std::size(source.keys); ++index) {
        if (source.keys[index].certificate) RetainCertificate(source.keys[index].certificate, function);
        if (source.keys[index].privateKey)
            std::atomic_ref<int>(const_cast<SslPkey&>(*static_cast<const SslPkey*>(source.keys[index].privateKey)).references).fetch_add(1);
        copy->keys[index] = source.keys[index];
    }
    return copy;
}

void FreeCertificate(Certificate* certificate, const char* function) {
    if (!certificate) return;
    if (std::atomic_ref<int>(certificate->references).fetch_sub(1) - 1 > 0) return;
    if (certificate->dhTemporary || certificate->ecdhTemporary) NotImplemented_nid_no_patch("freeing temporary DH or ECDH parameters");
    for (CertificateKey& key : certificate->keys) {
        if (key.certificate) ReleaseCertificate(key.certificate, function);
        if (key.privateKey) EVP_PKEY_free_nid_postfix(key.privateKey);
    }
    free_nid_postfix(certificate);
}

void RetainCertificate(void* certificate, const char* function) {
    auto& x509 = ValidatedGuest(static_cast<LibreSslX509*>(certificate), function);
    if (x509.references < 1)
        throw std::invalid_argument(std::string(function) + ": malformed certificate reference count");
    ++x509.references;
}

void ReleaseCertificate(void* certificate, const char* function) {
    if (!certificate) return;
    auto& x509 = ValidatedGuest(static_cast<LibreSslX509*>(certificate), function);
    if (x509.references < 1)
        throw std::invalid_argument(std::string(function) + ": malformed certificate reference count");
    if (x509.references == 1)
        NotImplemented_nid_no_patch((std::string(function) + ": releasing the last reference to a certificate").c_str());
    --x509.references;
}

int UseCertificate(Certificate& certificate, void* guestCertificate, const char* function) {
    if (!guestCertificate) {
        PutSslError(ReasonNullX509);
        return 0;
    }
    auto& x509 = ValidatedGuest(static_cast<LibreSslX509*>(guestCertificate), function);
    const std::vector<unsigned char> der = ReadDer(&x509, function);
    void* pkey = der.empty() ? nullptr : PubkeyFromDer(der, function);
    if (!pkey) {
        PutSslError(ReasonX509Lib);
        return 0;
    }
    const auto& fresh = *static_cast<const SslPkey*>(pkey);
    const int slot = KeySlot(fresh.type);
    if (slot < 0) {
        EVP_PKEY_free_nid_postfix(pkey);
        PutSslError(ReasonUnknownCertificateType);
        return 0;
    }
    CertificateKey& active = certificate.keys[slot];
    if (active.privateKey) {
        EVP_PKEY_copy_parameters_nid_postfix(pkey, active.privateKey);
        ERR_clear_error_nid_postfix();
        if (!CheckPair(&x509, *static_cast<const SslPkey*>(active.privateKey), function)) {
            EVP_PKEY_free_nid_postfix(active.privateKey);
            active.privateKey = nullptr;
            ERR_clear_error_nid_postfix();
        }
    }
    EVP_PKEY_free_nid_postfix(pkey);
    ReleaseCertificate(active.certificate, function);
    RetainCertificate(guestCertificate, function);
    active.certificate = guestCertificate;
    certificate.key = &certificate.keys[slot];
    certificate.valid = 0;
    return 1;
}

int UsePrivateKey(Certificate& certificate, void* guestKey, const char* function) {
    if (!guestKey) {
        PutSslError(ReasonNullX509);
        return 0;
    }
    auto& pkey = *static_cast<SslPkey*>(guestKey);
    const int slot = KeySlot(pkey.type);
    if (slot < 0) {
        PutSslError(ReasonUnknownCertificateType);
        return 0;
    }
    CertificateKey& active = certificate.keys[slot];
    if (active.certificate) {
        const auto* x509 = static_cast<const LibreSslX509*>(active.certificate);
        if (void* pktmp = PubkeyFromX509(x509, function)) {
            EVP_PKEY_copy_parameters_nid_postfix(pktmp, guestKey);
            EVP_PKEY_free_nid_postfix(pktmp);
            ERR_clear_error_nid_postfix();
        }
        if (!CheckPair(x509, pkey, function)) {
            ReleaseCertificate(active.certificate, function);
            active.certificate = nullptr;
            return 0;
        }
    }
    EVP_PKEY_free_nid_postfix(active.privateKey);
    std::atomic_ref<int>(pkey.references).fetch_add(1);
    active.privateKey = guestKey;
    certificate.key = &certificate.keys[slot];
    certificate.valid = 0;
    return 1;
}

int CheckCertificateKeyPair(const Certificate& certificate, const char* function) {
    const CertificateKey& active = *certificate.key;
    if (!active.certificate || !active.privateKey) return 0;
    return CheckPair(active.certificate, active.privateKey, function);
}

extern "C" {

int APS5_VABI SSL_CTX_use_certificate_nid_postfix(LibreSslCtx* ctx, void* certificate) {
    if (certificate == nullptr) {
        PutSslError(ReasonNullX509);
        return 0;
    }
    return UseCertificate(*CertificateStorage(ctx, __func__), certificate, __func__);
}

int APS5_VABI SSL_CTX_use_PrivateKey_nid_postfix(LibreSslCtx* ctx, void* pkey) {
    if (pkey == nullptr) {
        PutSslError(ReasonNullX509);
        return 0;
    }
    return UsePrivateKey(*CertificateStorage(ctx, __func__), pkey, __func__);
}

int APS5_VABI SSL_CTX_check_private_key_nid_postfix(const LibreSslCtx* ctx) {
    if (!ctx) {
        PutSslError(ReasonNoCertificateAssigned);
        return 0;
    }
    LibreSslCtxInternal* internal = GuestField<LibreSslCtxInternal*>(&ctx->internal, __func__);
    if (!internal) throw std::invalid_argument(std::string(__func__) + ": null internal state");
    void* certificate = GuestField<void*>(&internal->cert, __func__);
    CertificateKey active {};
    if (!ReadActiveKey(static_cast<Certificate*>(certificate), active, __func__)) {
        PutSslError(ReasonNoCertificateAssigned);
        return 0;
    }
    if (!active.privateKey) {
        PutSslError(ReasonNoPrivateKeyAssigned);
        return 0;
    }
    return CheckPair(active.certificate, active.privateKey, __func__);
}

int APS5_VABI SSL_check_private_key_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl) {
        PutSslError(ReasonNullX509);
        return 0;
    }
    const LibreSslSsl record = CopyGuestRecord(ssl, __func__);
    CertificateKey active {};
    if (!ReadActiveKey(static_cast<Certificate*>(record.cert), active, __func__)) {
        PutSslError(ReasonNoCertificateAssigned);
        return 0;
    }
    if (!active.privateKey) {
        PutSslError(ReasonNoPrivateKeyAssigned);
        return 0;
    }
    return CheckPair(active.certificate, active.privateKey, __func__);
}

int APS5_VABI X509_check_private_key_nid_postfix(const LibreSslX509* certificate, const void* key) {
    if (!certificate) throw std::invalid_argument(std::string(__func__) + ": null certificate");
    if (!key) throw std::invalid_argument(std::string(__func__) + ": null key");
    return CheckPair(certificate, key, __func__);
}

}
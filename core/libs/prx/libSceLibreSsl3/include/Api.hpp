#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "SceTypes.hpp"
#include "EvpDigest.hpp"
#include "OcspCertId.hpp"
#include "prx/libSceLibreSsl3/include/Key.hpp"
#include "prx/libSceLibreSsl3/include/Ssl.hpp"
#include "prx/libSceLibreSsl3/include/X509.hpp"
#include "prx/libSceLibreSsl3/include/X509V3Context.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Cipher.hpp"
#include "prx/libSceLibreSsl3/include/EcdsaSig.hpp"
#include "prx/libSceLibreSsl3/include/PkeyContext.hpp"
#include "prx/libSceLibreSsl3/include/LibTls.hpp"

using LibreSsl3KeylogCallback = void (APS5_VABI*)(const LibreSsl3Ssl* ssl, const char* line);
struct LibreSsl3Pkcs8PrivKeyInfo;

struct LibreSsl3Pkcs7;

struct LibreSsl3Stack {
    int num;
    char** data;
    int sorted;
    int numAlloc;
    void* comp;
};

struct LibreSsl3ExtensionsCertInfo {
    unsigned char beforeExtensions[72];
    const LibreSsl3Stack* extensions;
    unsigned char rest[24];
};

struct LibreSsl3ExtensionsX509 {
    const LibreSsl3ExtensionsCertInfo* certInfo;
    unsigned char rest[208];
};

struct LibreSsl3Asn1String {
    int length;
    int type;
    unsigned char* data;
    std::int64_t flags;
};

inline constexpr int LibreSsl3Asn1Undefined = -1;

struct LibreSsl3Asn1Type {
    int type;
    void* value;
};

struct LibreSsl3X509Algor {
    void* algorithm;
    LibreSsl3Asn1Type* parameter;
};

struct LibreSsl3X509Pubkey {
    LibreSsl3X509Algor* algor;
    LibreSsl3Asn1String* publicKey;
    void* pkey;
};

static_assert(sizeof(LibreSsl3Asn1String) == 24);
static_assert(offsetof(LibreSsl3Asn1String, data) == 8);
static_assert(sizeof(LibreSsl3Asn1Type) == 16);
static_assert(offsetof(LibreSsl3Asn1Type, value) == 8);
static_assert(sizeof(LibreSsl3X509Algor) == 16);
static_assert(offsetof(LibreSsl3X509Algor, parameter) == 8);
static_assert(sizeof(LibreSsl3X509Pubkey) == 24);
static_assert(offsetof(LibreSsl3X509Pubkey, publicKey) == 8);

using LibreSsl3ErrorCallback = int (APS5_VABI *)(const char* text, std::size_t length, void* userData);
struct LibreSsl3CertificateInfo {
    void* version;
    void* serialNumber;
    void* signature;
    void* issuer;
    void* validity;
    void* subject;
    LibreSsl3X509Pubkey* key;
    void* issuerUid;
    void* subjectUid;
    const LibreSsl3Stack* extensions;
    unsigned char encoding[24];
};

struct LibreSsl3Certificate {
    const LibreSsl3CertificateInfo* certInfo;
    const LibreSsl3X509Algor* sigAlg;
    unsigned char rest[200];
};

struct LibreSsl3X509Extension {
    const LibreSslAsn1Object* object;
    int critical;
    void* value;
};

static_assert(sizeof(LibreSsl3CertificateInfo) == 104);
static_assert(offsetof(LibreSsl3CertificateInfo, key) == 48);
static_assert(offsetof(LibreSsl3CertificateInfo, extensions) == 72);
static_assert(sizeof(LibreSsl3Certificate) == 216);
static_assert(offsetof(LibreSsl3Certificate, sigAlg) == 8);
static_assert(sizeof(LibreSsl3X509Extension) == 24);

struct LibreSsl3Revoked {
    Asn1String* serialNumber;
    Asn1String* revocationDate;
    const LibreSsl3Stack* extensions;
    const LibreSsl3Stack* issuer;
    int reason;
    int sequence;
};

struct LibreSsl3CrlInfo {
    Asn1String* version;
    LibreSsl3X509Algor* sigAlg;
    LibreSslX509Name* issuer;
    Asn1String* lastUpdate;
    Asn1String* nextUpdate;
    const LibreSsl3Stack* revoked;
    const LibreSsl3Stack* extensions;
    unsigned char encoding[24];
};

struct LibreSsl3X509Crl {
    LibreSsl3CrlInfo* crl;
    LibreSsl3X509Algor* sigAlg;
    Asn1String* signature;
    int references;
    int flags;
    void* akid;
    void* idp;
    int idpFlags;
    int idpReasons;
    Asn1String* crlNumber;
    Asn1String* baseCrlNumber;
    unsigned char hash[64];
    const LibreSsl3Stack* issuers;
};

static_assert(sizeof(LibreSsl3Revoked) == 40);
static_assert(offsetof(LibreSsl3Revoked, revocationDate) == 8);
static_assert(offsetof(LibreSsl3Revoked, reason) == 32);
static_assert(sizeof(LibreSsl3CrlInfo) == 80);
static_assert(offsetof(LibreSsl3CrlInfo, lastUpdate) == 24);
static_assert(offsetof(LibreSsl3CrlInfo, extensions) == 48);
static_assert(sizeof(LibreSsl3X509Crl) == 144);
static_assert(offsetof(LibreSsl3X509Crl, references) == 24);
static_assert(offsetof(LibreSsl3X509Crl, flags) == 28);
static_assert(offsetof(LibreSsl3X509Crl, akid) == 32);
static_assert(offsetof(LibreSsl3X509Crl, idpReasons) == 52);
static_assert(offsetof(LibreSsl3X509Crl, crlNumber) == 56);
static_assert(offsetof(LibreSsl3X509Crl, baseCrlNumber) == 64);
static_assert(offsetof(LibreSsl3X509Crl, hash) == 72);
static_assert(offsetof(LibreSsl3X509Crl, issuers) == 136);

struct LibreSsl3Dh {
    int pad;
    int version;
    const void* p;
    const void* g;
    std::int64_t length;
    const void* pubKey;
    const void* privKey;
    int flags;
    void* methodMontP;
    const void* q;
    unsigned char rest[56];
};

struct LibreSsl3Dsa {
    int pad;
    std::int64_t version;
    const void* p;
    const void* q;
    const void* g;
    const void* pubKey;
    const void* privKey;
    unsigned char rest[56];
};

struct Asn1Object_nid_no_patch {
    const char* shortName;
    const char* longName;
    int nid;
    int length;
    const unsigned char* data;
    int flags;
};

static_assert(sizeof(Asn1Object_nid_no_patch) == 40);
static_assert(offsetof(Asn1Object_nid_no_patch, nid) == 16);
static_assert(offsetof(Asn1Object_nid_no_patch, length) == 20);
static_assert(offsetof(Asn1Object_nid_no_patch, data) == 24);
static_assert(offsetof(Asn1Object_nid_no_patch, flags) == 32);

Asn1Object_nid_no_patch* DuplicateObject_nid_no_patch(const Asn1Object_nid_no_patch* source);
LibreSslX509NameEntry* X509_NAME_ENTRY_dup_nid_no_patch(const LibreSslX509NameEntry* entry);

struct LibreSsl3X509Validity {
    void* notBefore;
    void* notAfter;
};

struct LibreSsl3ValidityCertInfo {
    void* version;
    void* serialNumber;
    void* signature;
    void* issuer;
    LibreSsl3X509Validity* validity;
    unsigned char rest[64];
};

struct LibreSsl3ValidityX509 {
    LibreSsl3ValidityCertInfo* certInfo;
    const void* sigAlg;
    const void* signature;
    unsigned char rest[192];
};

struct Asn1Type {
    std::int32_t type;
    std::int32_t padding;
    union {
        void* pointer;
        std::int32_t boolean;
    } value;
};

static_assert(sizeof(Asn1Type) == 16);

extern "C" {

void APS5_VABI ASN1_INTEGER_free_nid_postfix(Asn1String* integer);
void APS5_VABI ASN1_OBJECT_free_nid_postfix(Asn1Object_nid_no_patch* object);
unsigned char* APS5_VABI ASN1_STRING_data_nid_disambig1_nid_postfix(const Asn1String* string);
const unsigned char* APS5_VABI ASN1_STRING_get0_data_nid_postfix(const Asn1String* string);
int APS5_VABI ASN1_STRING_length_nid_disambig1_nid_postfix(const Asn1String* string);
int APS5_VABI ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(unsigned char** output, Asn1String* value);
int APS5_VABI ASN1_STRING_type_nid_disambig1_nid_postfix(const Asn1String* string);
int APS5_VABI BIO_up_ref_nid_postfix(LibreSsl::Bio* bio);
int APS5_VABI AES_wrap_key_nid_postfix(AesKey* key, const unsigned char* iv, unsigned char* out, const unsigned char* in, std::uint32_t inlen);
void APS5_VABI ASN1_TYPE_free_nid_postfix(Asn1Type* value);
LibreSsl3EcdsaSig* APS5_VABI ECDSA_SIG_new_nid_postfix(void);
int APS5_VABI ECDSA_SIG_set0_nid_postfix(LibreSsl3EcdsaSig* signature, Bignum* r, Bignum* s);
void APS5_VABI ECDSA_SIG_free_nid_postfix(LibreSsl3EcdsaSig* signature);
int APS5_VABI RSA_bits_nid_postfix(const LibreSsl3Rsa* rsa);
int APS5_VABI BN_is_negative_nid_postfix(const Bignum* value);
int APS5_VABI BIO_write_nid_disambig1_nid_postfix(LibreSsl::Bio* bio, const void* source, int size);
Bignum* APS5_VABI BN_bin2bn_nid_disambig1_nid_postfix(const unsigned char* bytes, int length, Bignum* result);
int APS5_VABI EVP_CIPHER_nid_nid_postfix(const LibreSsl3EvpCipher* cipher);
void APS5_VABI ERR_load_ERR_strings_nid_postfix();
void* APS5_VABI ENGINE_by_id_nid_disambig1_nid_postfix(const char* id);
int APS5_VABI ENGINE_ctrl_cmd_nid_disambig1_nid_postfix(void* engine, const char* command, std::int64_t value, void* pointer, void* function, int optional);
int APS5_VABI ENGINE_finish_nid_disambig1_nid_postfix(void* engine);
int APS5_VABI ENGINE_free_nid_disambig1_nid_postfix(void* engine);
const char* APS5_VABI ENGINE_get_id_nid_disambig1_nid_postfix(const void* engine);
int APS5_VABI ENGINE_init_nid_disambig1_nid_postfix(void* engine);
void* APS5_VABI ENGINE_load_private_key_nid_disambig1_nid_postfix(void* engine, const char* keyId, void* uiMethod, void* callbackData);
int APS5_VABI ENGINE_set_default_nid_disambig1_nid_postfix(void* engine, unsigned int flags);
void APS5_VABI BIO_vfree_nid_postfix(LibreSsl::Bio* bio);
int APS5_VABI CRYPTO_memcmp_nid_postfix(const void* first, const void* second, std::size_t length);
void APS5_VABI DH_get0_key_nid_postfix(const LibreSsl3Dh* dh, const void** pubKey, const void** privKey);
void APS5_VABI DH_get0_pqg_nid_postfix(const LibreSsl3Dh* dh, const void** p, const void** q, const void** g);
void APS5_VABI DSA_get0_key_nid_postfix(const LibreSsl3Dsa* dsa, const void** pubKey, const void** privKey);
void APS5_VABI DSA_get0_pqg_nid_postfix(const LibreSsl3Dsa* dsa, const void** p, const void** q, const void** g);
int APS5_VABI EC_KEY_up_ref_nid_postfix(LibreSsl3EcKey* key);
EcGroup* APS5_VABI EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(int nid);
EcKey* APS5_VABI EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(int nid);
void APS5_VABI ERR_load_crypto_strings_nid_postfix();
std::uint64_t APS5_VABI ERR_peek_last_error_nid_postfix();
void APS5_VABI ERR_print_errors_cb_nid_postfix(LibreSsl3ErrorCallback callback, void* userData);
int APS5_VABI EVP_CIPHER_CTX_set_flags_nid_postfix(LibreSslEvpCipherCtx* context, int flags);
int APS5_VABI EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context);
int APS5_VABI EVP_DigestInit_nid_postfix(LibreSsl3::DigestContext* context, const LibreSsl3::DigestMethod* digest);
int APS5_VABI EVP_DigestSignFinal_nid_postfix(LibreSsl3::DigestContext* ctx, unsigned char* sigret,
    std::size_t* siglen);
int APS5_VABI EVP_DigestSignInit_nid_postfix(LibreSsl3::DigestContext* ctx,
    LibreSsl3PkeyContext** pctx, const LibreSsl3::DigestMethod* type, void* engine,
    LibreSsl3EvpPkey* pkey);
int APS5_VABI EVP_DigestVerifyFinal_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* ctx,
    const unsigned char* sig, std::size_t siglen);
int APS5_VABI EVP_DigestVerifyInit_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* ctx,
    LibreSsl3PkeyContext** pctx, const LibreSsl3::DigestMethod* type, void* engine,
    LibreSsl3EvpPkey* pkey);
int APS5_VABI EVP_EncryptInit_nid_postfix(LibreSslEvpCipherCtx* context, const LibreSslEvpCipher* cipher, const unsigned char* key, const unsigned char* iv);
int APS5_VABI EVP_EncryptUpdate_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written, const unsigned char* in, int length);
int APS5_VABI EVP_DecryptUpdate_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written, const unsigned char* in, int length);
int APS5_VABI EVP_CipherUpdate_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written, const unsigned char* in, int length);
int APS5_VABI EVP_EncryptFinal_ex_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written);
int APS5_VABI EVP_DecryptFinal_ex_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written);
int APS5_VABI EVP_CipherFinal_ex_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context, unsigned char* out, int* written);
void APS5_VABI EVP_MD_CTX_free_nid_postfix(LibreSsl3::DigestContext* context);
int APS5_VABI EVP_MD_CTX_init_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* context);
LibreSsl3::DigestContext* APS5_VABI EVP_MD_CTX_new_nid_postfix();
LibreSsl3EvpPkey* APS5_VABI EVP_PKCS82PKEY_nid_postfix(const LibreSsl3Pkcs8PrivKeyInfo* info);
LibreSsl3PkeyContext* APS5_VABI EVP_PKEY_CTX_new_nid_postfix(LibreSsl3EvpPkey* key, void* engine);
LibreSsl3PkeyContext* APS5_VABI EVP_PKEY_CTX_new_id_nid_postfix(int keyType, void* engine);
int APS5_VABI EVP_PKEY_CTX_ctrl_nid_postfix(LibreSsl3PkeyContext* context, int keyType, int operationType, int command,
    int first, void* second);
int APS5_VABI EVP_PKEY_encrypt_init_nid_postfix(LibreSsl3PkeyContext* context);
int APS5_VABI EVP_PKEY_encrypt_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* output,
    std::size_t* outputLength, const unsigned char* input, std::size_t inputLength);
int APS5_VABI EVP_PKEY_decrypt_init_nid_postfix(LibreSsl3PkeyContext* context);
int APS5_VABI EVP_PKEY_decrypt_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* output,
    std::size_t* outputLength, const unsigned char* input, std::size_t inputLength);
void* APS5_VABI EVP_PKEY_get0_DH_nid_postfix(LibreSsl3EvpPkey* key);
void* APS5_VABI EVP_PKEY_get0_DSA_nid_postfix(LibreSsl3EvpPkey* key);
LibreSsl3Rsa* APS5_VABI EVP_PKEY_get0_RSA_nid_postfix(LibreSsl3EvpPkey* key);
LibreSsl3Rsa* APS5_VABI EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key);
LibreSsl3EcKey* APS5_VABI EVP_PKEY_get1_EC_KEY_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key);
LibreSsl3EvpPkey* APS5_VABI EVP_PKEY_new_nid_disambig1_nid_postfix(void);
void APS5_VABI EVP_PKEY_free_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key, LibreSsl3Rsa* rsa);
int APS5_VABI EVP_PKEY_copy_parameters_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* to, const LibreSsl3EvpPkey* from);
LibreSsl3EvpPkey* APS5_VABI EVP_PKEY_new_mac_key_nid_postfix(int type, void* engine, const unsigned char* key, int keyLength);
int APS5_VABI EVP_PKEY_set1_EC_KEY_nid_postfix(LibreSsl3EvpPkey* key, LibreSsl3EcKey* ec);
int APS5_VABI EVP_PKEY_size_nid_postfix(const LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_up_ref_nid_postfix(LibreSsl3EvpPkey* key);
int APS5_VABI EVP_SignFinal_nid_postfix(LibreSsl3::DigestContext* ctx, unsigned char* sigret,
    unsigned int* siglen, LibreSsl3EvpPkey* pkey);
int APS5_VABI EVP_VerifyFinal_nid_postfix(LibreSsl3::DigestContext* ctx, const unsigned char* sigbuf,
    unsigned int siglen, LibreSsl3EvpPkey* pkey);
const LibreSsl3::DigestMethod* APS5_VABI EVP_sha1_nid_postfix();
const LibreSsl3::DigestMethod* APS5_VABI EVP_sha224_nid_postfix();
int APS5_VABI OBJ_cmp_nid_postfix(const void* first, const void* second);
Asn1Object_nid_no_patch* APS5_VABI OBJ_txt2obj_nid_postfix(const char* text, int noName);
int APS5_VABI i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(char* buffer, int bufferLength, const LibreSslAsn1Object* object);
int APS5_VABI i2a_ASN1_OBJECT_nid_disambig1_nid_postfix(LibreSsl::Bio* bio, const LibreSslAsn1Object* object);
void APS5_VABI OCSP_CERTID_free_nid_postfix(OCSP_CERTID* id);
OCSP_CERTID* APS5_VABI OCSP_cert_to_id_nid_postfix(const EvpMd* digest, const LibreSsl3Certificate* subject, const LibreSsl3Certificate* issuer);
int APS5_VABI OCSP_resp_find_status_nid_postfix(LibreSslOcspBasicResponse* bs, OCSP_CERTID* id, int* status, int* reason, Asn1String** revtime, Asn1String** thisupd, Asn1String** nextupd);
const char* APS5_VABI OpenSSL_version_nid_postfix(int type);
int APS5_VABI CRYPTO_num_locks_nid_disambig1_nid_postfix(void);
int APS5_VABI CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(void* callback);
void APS5_VABI CRYPTO_THREADID_set_numeric_nid_disambig1_nid_postfix(void* id, std::uint64_t value);
LibreSsl3Rsa* APS5_VABI PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
    FileStream* stream, LibreSsl3Rsa** rsa, LibreSslPemPasswordCallback passwordCallback, void* userData);
void APS5_VABI PKCS7_free_nid_postfix(LibreSsl3Pkcs7* pkcs7);
void APS5_VABI PKCS8_PRIV_KEY_INFO_free_nid_postfix(LibreSsl3Pkcs8PrivKeyInfo* info);
int APS5_VABI RSA_check_key_nid_postfix(const LibreSsl3Rsa* rsa);
int APS5_VABI RSA_generate_key_ex_nid_disambig1_nid_postfix(LibreSsl3Rsa* rsa, int bits, Bignum* exponent, void* callback);
void APS5_VABI RSA_get0_key_nid_postfix(const LibreSsl3Rsa* rsa, const void** n, const void** e, const void** d);
void APS5_VABI RSA_free_nid_disambig1_nid_postfix(LibreSsl3Rsa* rsa);
LibreSsl3Rsa* APS5_VABI RSA_new_nid_disambig1_nid_postfix();
int APS5_VABI RSA_size_nid_disambig1_nid_postfix(const LibreSsl3Rsa* rsa);
int APS5_VABI RSA_flags_nid_disambig1_nid_postfix(const LibreSsl3Rsa* rsa);
int APS5_VABI RSA_public_encrypt_nid_disambig1_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSsl3Rsa* rsa, int padding);
int APS5_VABI RSA_public_decrypt_nid_disambig1_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSsl3Rsa* rsa, int padding);
int APS5_VABI RSA_private_encrypt_nid_disambig1_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSsl3Rsa* rsa, int padding);
int APS5_VABI RSA_private_decrypt_nid_disambig1_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSsl3Rsa* rsa, int padding);
int APS5_VABI RSA_sign_nid_disambig1_nid_postfix(int type, const unsigned char* message, unsigned int messageLength, unsigned char* signature, unsigned int* signatureLength, LibreSsl3Rsa* rsa);
int APS5_VABI RSA_verify_nid_disambig1_nid_postfix(int type, const unsigned char* message, unsigned int messageLength, const unsigned char* signature, unsigned int signatureLength, LibreSsl3Rsa* rsa);
int APS5_VABI RSA_padding_add_PKCS1_PSS_nid_disambig1_nid_postfix(LibreSsl3Rsa* rsa, unsigned char* encoded, const unsigned char* messageHash, const LibreSsl3::DigestMethod* digest, int saltLength);
int APS5_VABI RSA_verify_PKCS1_PSS_nid_disambig1_nid_postfix(LibreSsl3Rsa* rsa, const unsigned char* messageHash, const LibreSsl3::DigestMethod* digest, const unsigned char* encoded, int saltLength);
int APS5_VABI RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(LibreSsl3Rsa* rsa, unsigned char* encoded,
    const unsigned char* messageHash, const LibreSsl3::DigestMethod* digest, const LibreSsl3::DigestMethod* maskDigest,
    int saltLength);
int APS5_VABI RSA_up_ref_nid_postfix(LibreSsl3Rsa* rsa);
int APS5_VABI SSL_CTX_add0_chain_cert_nid_postfix(LibreSslCtx* context, LibreSsl3X509* certificate);
int APS5_VABI SSL_CTX_clear_chain_certs_nid_postfix(LibreSslCtx* context);
int APS5_VABI SSL_CTX_set_max_proto_version_nid_postfix(LibreSsl3SslCtx* context, std::uint16_t version);
int APS5_VABI SSL_CTX_set_min_proto_version_nid_postfix(LibreSsl3SslCtx* context, std::uint16_t version);
int APS5_VABI SSL_CTX_up_ref_nid_postfix(LibreSslCtx* ctx);
int APS5_VABI SSL_SESSION_up_ref_nid_postfix(LibreSsl3SslSession* session);
void APS5_VABI SSL_SESSION_free_nid_disambig1_nid_postfix(LibreSsl3SslSession* session);
int APS5_VABI SSL_set_session_nid_disambig1_nid_postfix(LibreSslSsl* ssl, LibreSsl3SslSession* session);
LibreSsl3SslSession* APS5_VABI SSL_get1_session_nid_disambig1_nid_postfix(LibreSsl3Ssl* ssl);
LibreSsl3X509* APS5_VABI SSL_get_peer_certificate_nid_disambig1_nid_postfix(const LibreSsl3Ssl* ssl);
std::size_t APS5_VABI SSL_get_client_random_nid_postfix(const LibreSsl3Ssl* ssl, unsigned char* out, std::size_t maxOut);
int APS5_VABI SSL_up_ref_nid_postfix(LibreSslSsl* ssl);
void APS5_VABI X509_INFO_free_nid_disambig1_nid_postfix(LibreSslX509Info* info);
int APS5_VABI X509_PUBKEY_get0_param_nid_postfix(void** publicKeyAlgorithm, const unsigned char** publicKey, int* publicKeyLength, void** algorithm, const void* pub);
void APS5_VABI X509_STORE_CTX_free_nid_postfix(LibreSslX509StoreContext* context);
int APS5_VABI X509_STORE_CTX_init_nid_postfix(LibreSslX509StoreContext* context, LibreSslX509Store* store, LibreSsl3X509* leaf, LibreSslStack* untrusted);
LibreSslX509StoreContext* APS5_VABI X509_STORE_CTX_new_nid_postfix(void);
void APS5_VABI X509_STORE_free_nid_disambig1_nid_postfix(LibreSslX509Store* store);
int APS5_VABI X509_STORE_up_ref_nid_postfix(LibreSslX509Store* store);
void APS5_VABI X509_free_nid_disambig1_nid_postfix(LibreSslX509* certificate);
const LibreSsl3Stack* APS5_VABI X509_get0_extensions_nid_postfix(const LibreSsl3ExtensionsX509* certificate);
const void* APS5_VABI X509_get0_notAfter_nid_postfix(const LibreSsl3ValidityX509* certificate);
const void* APS5_VABI X509_get0_notBefore_nid_postfix(const LibreSsl3ValidityX509* certificate);
void APS5_VABI X509_get0_signature_nid_postfix(const void** signature, const void** algorithm, const LibreSsl3ValidityX509* certificate);
void* APS5_VABI X509_get_ext_nid_postfix(const LibreSsl3ExtensionsX509* certificate, int loc);
int APS5_VABI X509_get_ext_count_nid_postfix(const LibreSsl3ExtensionsX509* certificate);
std::int64_t APS5_VABI X509_get_version_nid_postfix(const LibreSsl3X509* certificate);
int APS5_VABI X509_set_version_nid_postfix(LibreSsl3X509* certificate, std::int64_t version);
void* APS5_VABI X509_getm_notAfter_nid_postfix(const LibreSsl3ValidityX509* certificate);
void* APS5_VABI X509_getm_notBefore_nid_postfix(const LibreSsl3ValidityX509* certificate);
int APS5_VABI X509_up_ref_nid_postfix(LibreSsl3X509* certificate);
void* APS5_VABI d2i_ASN1_INTEGER_nid_postfix(void** output, const unsigned char** input, std::int64_t length);
EcKey* APS5_VABI d2i_ECParameters_nid_postfix(EcKey** key, const unsigned char** in, std::int64_t length);
LibreSsl3Pkcs7* APS5_VABI d2i_PKCS7_nid_postfix(LibreSsl3Pkcs7** output, const unsigned char** input, std::int64_t length);
LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI d2i_PKCS8_PRIV_KEY_INFO_bio_nid_postfix(
    LibreSsl::Bio* bio, LibreSsl3Pkcs8PrivKeyInfo** output);
LibreSsl3EvpPkey* APS5_VABI d2i_PrivateKey_bio_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey** output);
LibreSsl3Rsa* APS5_VABI d2i_RSAPublicKey_bio_nid_postfix(LibreSsl::Bio* bio, LibreSsl3Rsa** output);
LibreSsl3Rsa* APS5_VABI d2i_RSA_PUBKEY_nid_disambig1_nid_postfix(LibreSsl3Rsa** output, const unsigned char** input, std::int64_t length);
LibreSsl3Certificate* APS5_VABI d2i_X509_bio_nid_postfix(LibreSsl::Bio* bio, LibreSsl3Certificate** output);
EcKey* APS5_VABI o2i_ECPublicKey_nid_postfix(EcKey** key, const unsigned char** in, std::int64_t length);
unsigned char* APS5_VABI MD5_nid_postfix(const unsigned char* data, std::size_t length, unsigned char* digest);
unsigned char* APS5_VABI SHA1_nid_postfix(const unsigned char* data, std::size_t length, unsigned char* digest);

void APS5_VABI BN_clear_free_nid_postfix(LibreSsl3Bignum* number);
void APS5_VABI BIO_clear_flags_nid_postfix(LibreSsl::Bio* bio, int flags);
void APS5_VABI BIO_set_flags_nid_postfix(LibreSsl::Bio* bio, int flags);
Bignum* APS5_VABI BN_dup_nid_postfix(const Bignum* source);
int APS5_VABI BN_hex2bn_nid_disambig1_nid_postfix(Bignum** number, const char* text);
const char* APS5_VABI ERR_func_error_string_nid_postfix(std::uint64_t error);
const char* APS5_VABI X509_verify_cert_error_string_nid_disambig1_nid_postfix(std::int64_t error);
int APS5_VABI EVP_CIPHER_block_size_nid_disambig1_nid_postfix(const LibreSsl3EvpCipher* cipher);
int APS5_VABI EVP_CIPHER_iv_length_nid_postfix(const LibreSsl3EvpCipher* cipher);
int APS5_VABI EVP_CIPHER_key_length_nid_postfix(const LibreSsl3EvpCipher* cipher);
const void* APS5_VABI EVP_MD_CTX_md_nid_postfix(const void* context);
void APS5_VABI EVP_PKEY_CTX_free_nid_postfix(LibreSsl3PkeyContext* context);
int APS5_VABI EVP_PKEY_assign_nid_postfix(LibreSsl3EvpPkey* key, int type, void* data);
int APS5_VABI EVP_PKEY_bits_nid_postfix(const LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_derive_set_peer_nid_postfix(LibreSsl3PkeyContext* context, LibreSsl3EvpPkey* peer);
LibreSsl3EcKey* APS5_VABI EVP_PKEY_get0_EC_KEY_nid_postfix(LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_verify_nid_postfix(LibreSsl3PkeyContext* context, const unsigned char* signature,
    std::size_t signatureLength, const unsigned char* content, std::size_t contentLength);
int APS5_VABI EVP_PKEY_verify_init_nid_postfix(LibreSsl3PkeyContext* context);
const void* APS5_VABI EVP_get_digestbyname_nid_postfix(const char* name);
const EvpMd* APS5_VABI EVP_sha512_256_nid_postfix();
const EvpMd* APS5_VABI EVP_ecdsa_nid_postfix();
int APS5_VABI HKDF_nid_postfix(std::uint8_t* outKey, std::size_t outLength, const EvpMd* digest, const std::uint8_t* secret, std::size_t secretLength, const std::uint8_t* salt, std::size_t saltLength, const std::uint8_t* info, std::size_t infoLength);
void APS5_VABI HMAC_CTX_free_nid_postfix(void* context);
void* APS5_VABI HMAC_CTX_new_nid_postfix();
unsigned char* APS5_VABI HMAC_nid_disambig1_nid_postfix(const EvpMd* digest, const void* key, int keyLength, const unsigned char* data, std::size_t length,
    unsigned char* output, std::uint32_t* outputLength);
int APS5_VABI OPENSSL_init_ssl_nid_postfix(std::uint64_t options, const void* settings);
LibreSsl3EvpPkey* APS5_VABI PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(LibreSsl::Bio* bio,
    LibreSsl3EvpPkey** key, LibreSslPemPasswordCallback passwordCallback, void* userData);
LibreSsl3EvpPkey* APS5_VABI PEM_read_bio_PUBKEY_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey** key,
    LibreSslPemPasswordCallback passwordCallback, void* userData);
std::uint64_t APS5_VABI SSL_CIPHER_get_id_nid_postfix(const LibreSsl3Cipher* cipher);
char* APS5_VABI SSL_CIPHER_get_version_nid_disambig1_nid_postfix(const void* cipher);
int APS5_VABI SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(const LibreSsl3Cipher* cipher, std::int32_t* algorithmBits);
const char* APS5_VABI SSL_CIPHER_get_name_nid_disambig1_nid_postfix(const LibreSsl3Cipher* cipher);
int APS5_VABI SSL_CTX_add1_chain_cert_nid_postfix(LibreSslCtx* context, LibreSsl3X509* certificate);
int APS5_VABI SSL_CTX_set0_chain_nid_postfix(LibreSslCtx* context, LibreSslStack* chain);
std::int64_t APS5_VABI SSL_CTX_set_timeout_nid_postfix(LibreSsl3SslCtx* context, std::int64_t timeout);
int APS5_VABI SSL_CTX_set_quic_method_nid_postfix(LibreSsl3SslCtx* context, const void* quicMethod);
int APS5_VABI SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(const LibreSsl3SslCtx* context);
std::int64_t APS5_VABI SSL_SESSION_get_timeout_nid_postfix(const void* session);
std::int64_t APS5_VABI SSL_SESSION_set_time_nid_postfix(void* session, std::int64_t time);
std::uint64_t APS5_VABI SSL_SESSION_get_master_key_nid_postfix(const void* session, unsigned char* out, std::uint64_t outLength);
int APS5_VABI SSL_do_handshake_nid_postfix(LibreSslSsl* ssl);
const char* APS5_VABI SSL_get_version_nid_postfix(const LibreSsl3Ssl* ssl);
const char* APS5_VABI SSL_alert_desc_string_long_nid_disambig1_nid_postfix(int value);
void* APS5_VABI SSL_get_wbio_nid_disambig1_nid_postfix(const LibreSslSsl* ssl);
void* APS5_VABI SSL_get_rbio_nid_disambig1_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_version_nid_disambig1_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_set_alpn_protos_nid_postfix(LibreSsl3Ssl* ssl, const std::uint8_t* protos, std::uint32_t protosLength);
int APS5_VABI SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(LibreSsl3SslCtx* context, const std::uint8_t* protos, std::uint32_t protosLength);
using LibreSsl3InfoCallback = void (APS5_VABI*)(const LibreSsl3Ssl* ssl, int type, int value);
void APS5_VABI SSL_set_info_callback_nid_postfix(LibreSsl3Ssl* ssl, LibreSsl3InfoCallback callback);
const LibreSsl3SslMethod* APS5_VABI TLS_method_nid_postfix();
const LibreSsl3SslMethod* APS5_VABI TLS_server_method_nid_postfix();
void APS5_VABI X509_EXTENSION_free_nid_postfix(void* extension);
const LibreSslAsn1Object* APS5_VABI X509_EXTENSION_get_object_nid_disambig1_nid_postfix(const LibreSsl3X509Extension* extension);
Asn1String* APS5_VABI X509_EXTENSION_get_data_nid_disambig1_nid_postfix(const LibreSsl3X509Extension* extension);
int APS5_VABI X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(const LibreSsl3X509Extension* extension);
char* APS5_VABI X509_NAME_oneline_nid_disambig1_nid_postfix(const void* name, char* buffer, int length);
void* APS5_VABI X509_STORE_CTX_get0_param_nid_postfix(LibreSslX509StoreContext* context);
int APS5_VABI X509_STORE_load_locations_nid_postfix(LibreSslX509Store* store, const char* file, const char* directory);
int APS5_VABI X509_STORE_add_cert_nid_disambig1_nid_postfix(LibreSslX509Store* store, LibreSslX509* certificate);
int APS5_VABI X509_STORE_add_crl_nid_disambig1_nid_postfix(LibreSslX509Store* store, LibreSslX509Crl* crl);
int APS5_VABI X509_VERIFY_PARAM_set_flags_nid_postfix(LibreSslX509VerifyParam* param, std::uint64_t flags);
void* APS5_VABI X509_get0_pubkey_nid_postfix(const LibreSsl3Certificate* certificate);
LibreSsl3EvpPkey* APS5_VABI X509_get_pubkey_nid_disambig1_nid_postfix(const LibreSsl3Certificate* certificate);
LibreSsl3SslSession* APS5_VABI d2i_SSL_SESSION_nid_postfix(LibreSsl3SslSession** session, const unsigned char** input, std::int64_t length);
LibreSsl3X509Crl* APS5_VABI d2i_X509_CRL_nid_postfix(LibreSsl3X509Crl** output, const unsigned char** input, std::int64_t length);
int APS5_VABI i2d_SSL_SESSION_nid_postfix(LibreSsl3SslSession* session, unsigned char** output);
int APS5_VABI i2d_X509_nid_postfix(const LibreSsl3Certificate* certificate, unsigned char** output);
void APS5_VABI sk_free_nid_postfix(LibreSslStack* stack);
void APS5_VABI sk_pop_free_nid_disambig1_nid_postfix(LibreSslStack* stack, StackElementFree release);
LibreSslStack* APS5_VABI sk_new_nid_postfix(StackCompare compare);
void* APS5_VABI sk_pop_nid_disambig1_nid_postfix(LibreSslStack* stack);
int APS5_VABI sk_num_nid_disambig1_nid_postfix(const LibreSslStack* stack);
int APS5_VABI sk_push_nid_postfix(LibreSslStack* stack, void* element);
void* APS5_VABI sk_value_nid_disambig1_nid_postfix(const LibreSslStack* stack, int index);
std::int64_t APS5_VABI tls_read_nid_postfix(TlsContext* context, void* buffer, std::size_t length);
std::int64_t APS5_VABI tls_write_nid_postfix(TlsContext* context, const void* buffer, std::size_t length);
void APS5_VABI EC_KEY_set_asn1_flag_nid_postfix(EcKey* key, int flag);
void APS5_VABI BIO_set_init_nid_postfix(LibreSsl::Bio* bio, int init);
int APS5_VABI EC_POINT_get_affine_coordinates_GFp_nid_postfix(const EcGroup* group, const EcPoint* point, LibreSsl3Bignum* x, LibreSsl3Bignum* y, void* context);
int APS5_VABI SSL_SESSION_get_protocol_version_nid_postfix(const void* session);
int APS5_VABI X509_NAME_add_entry_by_txt_nid_postfix(LibreSslX509Name* name, const char* field, int type,
    const unsigned char* bytes, int len, int loc, int set);
void APS5_VABI BIO_meth_free_nid_postfix(LibreSsl::BioMethod* method);
int APS5_VABI tls_handshake_nid_postfix(TlsContext* context);
void APS5_VABI AUTHORITY_KEYID_free_nid_postfix(void* authorityKeyId);
void* APS5_VABI X509V3_EXT_d2i_nid_postfix(LibreSsl3X509Extension* extension);
int APS5_VABI ASN1_INTEGER_set_nid_postfix(Asn1String* integer, std::int64_t value);
std::int64_t APS5_VABI ASN1_INTEGER_get_nid_disambig1_nid_postfix(const Asn1String* value);
int APS5_VABI RSA_set0_factors_nid_postfix(LibreSsl3Rsa* rsa, LibreSsl3Bignum* p, LibreSsl3Bignum* q);
int APS5_VABI X509_set_pubkey_nid_postfix(LibreSsl3X509* certificate, LibreSsl3EvpPkey* key);
int APS5_VABI BIO_get_shutdown_nid_postfix(LibreSsl::Bio* bio);
void APS5_VABI ERR_print_errors_fp_nid_postfix(std::FILE* file);
int APS5_VABI BIO_meth_set_write_nid_postfix(LibreSsl::BioMethod* method, decltype(LibreSsl::BioMethod::write) write);
int APS5_VABI BIO_meth_set_create_nid_postfix(LibreSsl::BioMethod* method, decltype(LibreSsl::BioMethod::create) create);
void APS5_VABI X509_CRL_free_nid_postfix(LibreSsl3X509Crl* crl);
int APS5_VABI BIO_meth_set_read_nid_postfix(LibreSsl::BioMethod* method, decltype(LibreSsl::BioMethod::read) read);
int APS5_VABI EC_POINT_set_affine_coordinates_GFp_nid_postfix(const EcGroup* group, EcPoint* point, const LibreSsl3Bignum* x, const LibreSsl3Bignum* y, void* context);
int APS5_VABI SSL_CTX_set_max_early_data_nid_postfix(void* ctx, std::uint32_t maxEarlyData);
int APS5_VABI i2d_PUBKEY_nid_postfix(LibreSsl3EvpPkey* key, unsigned char** output);
void APS5_VABI ERR_load_X509_strings_nid_postfix(void);
int APS5_VABI X509_cmp_current_time_nid_postfix(const Asn1String* time);
int APS5_VABI X509_get_ext_by_NID_nid_postfix(const LibreSsl3Certificate* certificate, int nid, int lastpos);
int APS5_VABI EVP_PKEY_security_bits_nid_postfix(const LibreSsl3EvpPkey* key);
int APS5_VABI X509_check_akid_nid_postfix(void* issuer, void* authorityKeyId);
void APS5_VABI SSL_set_quic_use_legacy_codepoint_nid_postfix(void* ssl, int useLegacy);
int APS5_VABI SSL_CTX_set_default_verify_paths_nid_postfix(LibreSslCtx* context);
int APS5_VABI SSL_CTX_get_ex_new_index_nid_disambig1_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction);
int APS5_VABI SSL_get_ex_new_index_nid_disambig1_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction);
const char* APS5_VABI ERR_lib_error_string_nid_postfix(std::uint64_t error);
int APS5_VABI BIO_meth_set_ctrl_nid_postfix(LibreSsl::BioMethod* method, decltype(LibreSsl::BioMethod::control) ctrl);
void APS5_VABI DES_set_key_unchecked_nid_postfix(const unsigned char* key, unsigned char* schedule);
LibreSsl3Rsa* APS5_VABI RSAPublicKey_dup_nid_postfix(const LibreSsl3Rsa* rsa);
int APS5_VABI AES_unwrap_key_nid_postfix(AesKey* key, const unsigned char* iv, unsigned char* out, const unsigned char* in, unsigned int length);
int APS5_VABI ASN1_OCTET_STRING_cmp_nid_postfix(const Asn1String* first, const Asn1String* second);
int APS5_VABI X509_print_nid_postfix(LibreSsl::Bio* bio, const LibreSsl3Certificate* certificate);
int APS5_VABI X509_print_ex_nid_disambig1_nid_postfix(LibreSsl::Bio* bio, const LibreSsl3Certificate* certificate, std::uint64_t nameFlags, std::uint64_t certFlags);
int APS5_VABI X509_CRL_get0_by_cert_nid_postfix(LibreSsl3X509Crl* crl, LibreSsl3Revoked** revoked, const LibreSsl3Certificate* certificate);
void APS5_VABI ERR_load_PEM_strings_nid_postfix(void);
void APS5_VABI OpenSSL_add_all_digests_nid_postfix(void);
int APS5_VABI EVP_PKEY_base_id_nid_postfix(const LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_id_nid_disambig1_nid_postfix(const LibreSsl3EvpPkey* key);
int APS5_VABI EVP_PKEY_type_nid_disambig1_nid_postfix(int type);
int APS5_VABI Unknown_PBYz0kpXwg8_nid_no_patch();
LibreSsl3Certificate* APS5_VABI X509_new_nid_postfix();
void APS5_VABI RSA_get0_factors_nid_postfix(const LibreSsl3Rsa* rsa, const void** p, const void** q);
const LibreSsl3Stack* APS5_VABI SSL_get0_verified_chain_nid_postfix(const LibreSsl3Ssl* ssl);
int APS5_VABI RSA_set0_crt_params_nid_postfix(LibreSsl3Rsa* rsa, LibreSsl3Bignum* dmp1, LibreSsl3Bignum* dmq1, LibreSsl3Bignum* iqmp);
int APS5_VABI EVP_PKEY_derive_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* key, std::size_t* keyLength);
int APS5_VABI EVP_PKEY_sign_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* signature,
    std::size_t* signatureLength, const unsigned char* content, std::size_t contentLength);
int APS5_VABI X509_get_signature_nid_nid_postfix(const LibreSsl3Certificate* certificate);
int APS5_VABI EVP_PKEY_derive_init_nid_postfix(LibreSsl3PkeyContext* context);
LibreSsl3X509Extension* APS5_VABI X509V3_EXT_conf_nid_nid_postfix(void* conf,
    LibreSsl3X509V3Context* ctx, int ext_nid, const char* value);
int APS5_VABI X509_sign_nid_postfix(LibreSsl3Certificate* certificate, LibreSsl3EvpPkey* key,
    const EvpMd* digest);
int APS5_VABI SSL_get_peer_quic_transport_params_nid_postfix();
void* APS5_VABI BIO_get_data_nid_postfix(LibreSsl::Bio* bio);
LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI EVP_PKEY2PKCS8_nid_postfix(const LibreSsl3EvpPkey* key);
Asn1String* APS5_VABI ASN1_TIME_new_nid_postfix();
int APS5_VABI X509_set_issuer_name_nid_postfix(LibreSsl3Certificate* certificate, LibreSslX509Name* name);
LibreSslX509Name* X509_NAME_dup_nid_no_patch(const LibreSslX509Name* name);
void X509_NAME_free_nid_no_patch(LibreSslX509Name* name);
void X509_PUBKEY_free_nid_no_patch(LibreSsl3X509Pubkey* pubkey);
int APS5_VABI X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(const LibreSslX509Name* name, int nid, int lastpos);
int APS5_VABI X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(const LibreSslX509Name* name, int nid, char* buffer, int length);
int APS5_VABI X509_add_ext_nid_postfix(void* x509, const void* extension, int location);
int APS5_VABI tls_connect_socket_nid_postfix(TlsContext* context, int socket, const char* servername);
Asn1String* APS5_VABI X509_gmtime_adj_nid_postfix(Asn1String* time, std::int64_t adjustment);
int APS5_VABI SSL_process_quic_post_handshake_nid_postfix(void* ssl);
void APS5_VABI EC_POINT_clear_free_nid_postfix(EcPoint* point);
LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(
    LibreSsl3Pkcs8PrivKeyInfo** output, const unsigned char** input, std::int64_t length);
LibreSsl3EcdsaSig* APS5_VABI ECDSA_do_sign_nid_postfix(const unsigned char* digest, int digestLength, EcKey* key);
int APS5_VABI SSL_CTX_set_ciphersuites_nid_postfix(LibreSsl3SslCtx* context, const char* ciphersuites);
int APS5_VABI SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(LibreSslCtx* ctx, const char* rules);
int APS5_VABI PEM_write_bio_PrivateKey_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey* key,
    const LibreSsl3EvpCipher* cipher, unsigned char* keyString, int keyLength,
    LibreSslPemPasswordCallback passwordCallback, void* userData);
void APS5_VABI RSA_get0_crt_params_nid_postfix(const LibreSsl3Rsa* rsa, const void** dmp1, const void** dmq1, const void** iqmp);
void APS5_VABI BIO_set_data_nid_postfix(LibreSsl::Bio* bio, void* data);
void APS5_VABI SSL_CTX_set_keylog_callback_nid_postfix(LibreSsl3SslCtx* context, LibreSsl3KeylogCallback callback);
void APS5_VABI X509_ALGOR_get0_nid_postfix(const void** outObject, int* outType, const void** outValue, const LibreSsl3X509Algor* algor);
int APS5_VABI ASN1_STRING_set_nid_postfix(Asn1String* string, const void* data, int length);
void APS5_VABI BIO_set_shutdown_nid_postfix(LibreSsl::Bio* bio, int shutdown);
int APS5_VABI i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(const LibreSsl3Pkcs8PrivKeyInfo* info, unsigned char** output);
int APS5_VABI BN_div_nid_postfix(Bignum* quotient, Bignum* remainder, const Bignum* numerator,
                                 const Bignum* divisor, BignumContext* context);
void* APS5_VABI X509_CRL_get_ext_d2i_nid_postfix(const LibreSsl3X509Crl* crl, int nid, int* crit, int* idx);
int APS5_VABI X509_digest_nid_postfix(const LibreSsl3Certificate* certificate, const EvpMd* type, unsigned char* digest, std::uint32_t* size);
void APS5_VABI X509V3_set_ctx_nid_postfix(LibreSsl3X509V3Context* context, LibreSslX509* issuer, LibreSslX509* subject, void* request, void* crl, int flags);
int APS5_VABI BIO_meth_set_destroy_nid_postfix(LibreSsl::BioMethod* method, decltype(LibreSsl::BioMethod::destroy) destroy);
int APS5_VABI RSA_pkey_ctx_ctrl_nid_postfix(LibreSsl3PkeyContext* context, int operationType, int command,
    int first, void* second);
int APS5_VABI ASN1_get_object_nid_postfix(const unsigned char** input, std::int64_t* length, int* tag, int* tagClass, std::int64_t maximum);
int APS5_VABI SSL_provide_quic_data_nid_postfix();
LibreSsl::BioMethod* APS5_VABI BIO_meth_new_nid_postfix(int type, const char* name);
LibreSsl3EvpPkey* APS5_VABI d2i_PUBKEY_nid_postfix(
    LibreSsl3EvpPkey** output, const unsigned char** input, std::int64_t length);
int APS5_VABI OBJ_find_sigid_algs_nid_postfix(int signatureNid, int* digestNid, int* keyNid);
int APS5_VABI ECDSA_do_verify_nid_postfix(const unsigned char* digest, int digestLength, const LibreSsl3EcdsaSig* signature, EcKey* key);
const char* APS5_VABI ERR_reason_error_string_nid_postfix(std::uint64_t error);
int APS5_VABI X509_add1_ext_i2d_nid_postfix(LibreSsl3ExtensionsX509* certificate, int nid, void* value, int crit,
    std::uint64_t flags);
int APS5_VABI EC_GROUP_cmp_nid_postfix(const EcGroup* a, const EcGroup* b, void* ctx);
int APS5_VABI EC_GROUP_order_bits_nid_postfix(const EcGroup* group);
int APS5_VABI EVP_PKEY_sign_init_nid_postfix(LibreSsl3PkeyContext* context);
EcPoint* APS5_VABI EC_POINT_dup_nid_postfix(const EcPoint* source, const EcGroup* group);
int APS5_VABI RSA_set0_key_nid_postfix(LibreSsl3Rsa* rsa, LibreSsl3Bignum* n, LibreSsl3Bignum* e, LibreSsl3Bignum* d);
int APS5_VABI EVP_PKEY_cmp_nid_postfix(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second);
LibreSslStack* APS5_VABI d2i_ASN1_SEQUENCE_ANY_nid_postfix(LibreSslStack** output, const unsigned char** input, std::int64_t length);
int APS5_VABI PKCS5_PBKDF2_HMAC_nid_postfix(const char* password, int passwordLength, const unsigned char* salt, int saltLength, int iterations, const EvpMd* digest, int keyLength, unsigned char* output);
void APS5_VABI ASN1_OCTET_STRING_free_nid_postfix(Asn1String* string);
int APS5_VABI tls_config_parse_protocols_nid_postfix(std::uint32_t* protocols, const char* text);
void APS5_VABI SSL_CTX_set_post_handshake_auth_nid_postfix(void* ctx, int value);
int APS5_VABI ASN1_TIME_diff_nid_postfix(int* days, int* seconds, const Asn1String* from, const Asn1String* to);
int APS5_VABI OBJ_obj2txt_nid_postfix(char* buffer, int bufferLength, const Asn1Object_nid_no_patch* object, int noName);
const char* APS5_VABI OBJ_nid2sn_nid_disambig1_nid_postfix(int nid);
int APS5_VABI OBJ_sn2nid_nid_disambig1_nid_postfix(const char* name);
int APS5_VABI OBJ_obj2nid_nid_disambig1_nid_postfix(const LibreSslAsn1Object* object);
int APS5_VABI OBJ_create_nid_disambig1_nid_postfix(const char* oid, const char* shortName, const char* longName);
void APS5_VABI OBJ_cleanup_nid_disambig1_nid_postfix(void);
int APS5_VABI CONF_modules_load_file_nid_disambig1_nid_postfix(const char* filename, const char* appname, std::uint64_t flags);
int APS5_VABI SSL_set_quic_transport_params_nid_postfix(LibreSsl3Ssl* ssl, const std::uint8_t* params, std::size_t paramsLength);
int APS5_VABI SSL_is_quic_nid_postfix(const LibreSsl3Ssl* ssl);
LibreSsl3X509Pubkey* APS5_VABI X509_get_X509_PUBKEY_nid_postfix(const LibreSsl3Certificate* certificate);
void APS5_VABI ECDSA_SIG_get0_nid_postfix(const LibreSsl3EcdsaSig* sig, const void** r, const void** s);
int APS5_VABI EVP_MD_block_size_nid_postfix(const void* md);

}

#pragma once

#include <vector>
#include "SceTypes.hpp"
#include "Bio.hpp"
#include "Cmac.hpp"

#include "prx/libc/include/FileStream.hpp"

struct Asn1String {
    std::int32_t length;
    std::int32_t type;
    unsigned char* data;
    std::int64_t flags;
};

struct LibreSslGeneralName {
    std::int32_t type;
    void* value;
};

struct LibreSslX509VerifyParamId {
    void* hosts;
    std::uint32_t hostFlags;
    char* peerName;
    char* email;
    std::uint64_t emailLength;
    unsigned char* ip;
    std::uint64_t ipLength;
};

struct LibreSslX509VerifyParam {
    char* name;
    std::int64_t checkTime;
    std::uint64_t inheritanceFlags;
    std::uint64_t flags;
    std::int32_t purpose;
    std::int32_t trust;
    std::int32_t depth;
    void* policies;
    LibreSslX509VerifyParamId* id;
};

struct LibreSslX509Store {
    std::int32_t cache;
    void* objects;
    void* lookupMethods;
    LibreSslX509VerifyParam* param;
    void* callbacks[11];
    void* exData;
    std::int32_t references;
};

struct LibreSslX509LookupMethod {
    const char* name;
    void* newItem;
    void* free;
    void* init;
    void* shutdown;
    void* ctrl;
    void* getBySubject;
    void* getByIssuerSerial;
    void* getByFingerprint;
    void* getByAlias;
};

struct LibreSslX509Lookup {
    std::int32_t init;
    std::int32_t skip;
    LibreSslX509LookupMethod* method;
    char* methodData;
    LibreSslX509Store* storeContext;
};

struct LibreSslExData {
    void* stack;
};

using LibreSslExNew = int (APS5_VABI*)(void* parent, void* pointer, LibreSslExData* data, int index, std::int64_t argl, void* argp);
using LibreSslExFree = void (APS5_VABI*)(void* parent, void* pointer, LibreSslExData* data, int index, std::int64_t argl, void* argp);
using LibreSslExDup = int (APS5_VABI*)(LibreSslExData* to, LibreSslExData* from, void* fromData, int index, std::int64_t argl, void* argp);

inline constexpr int MaxRounds = 14;

struct AesKey {
    std::uint32_t roundKeys[4 * (MaxRounds + 1)];
    std::int32_t rounds;
};

struct CryptoThreadId {
    void* ptr;
    std::uint64_t val;
};

struct LibreSslAsn1Object {
    const char* shortName;
    const char* longName;
    std::int32_t nid;
    std::int32_t length;
    const unsigned char* data;
    std::int32_t flags;
};

struct Md4Context {
    std::uint32_t A, B, C, D;
    std::uint32_t Nl, Nh;
    std::uint32_t data[16];
    std::uint32_t num;
};

struct Md5Context {
    std::uint32_t A, B, C, D;
    std::uint32_t Nl, Nh;
    std::uint32_t data[16];
    std::uint32_t num;
};

struct Sha1Context {
    std::uint32_t h[5];
    std::uint32_t Nl, Nh;
    std::uint32_t data[16];
    std::uint32_t num;
};

struct Sha256Context {
    std::uint32_t h[8];
    std::uint32_t Nl, Nh;
    std::uint32_t data[16];
    std::uint32_t num, mdLength;
};

struct Sha512Context {
    std::uint64_t h[8];
    std::uint64_t Nl, Nh;
    std::uint64_t data[16];
    std::uint32_t num, mdLength;
};

struct Bignum {
    std::uint64_t* d;
    int top;
    int dmax;
    int neg;
    int flags;
};

struct BignumContext {
    std::vector<std::size_t> marks;
};

using StackCompare = int (APS5_VABI*)(const void*, const void*);
using StackElementFree = void (APS5_VABI*)(void*);

struct LibreSslStack {
    int num;
    char** data;
    int sorted;
    int numAlloc;
    StackCompare comp;
};

using UiSessionFunction = int (APS5_VABI*)(void*);
using UiStringFunction = int (APS5_VABI*)(void*, void*);
using UiPromptFunction = char* (APS5_VABI*)(void*, const char*, const char*);

struct LibreSslUiMethod {
    char* name;
    UiSessionFunction openSession;
    UiStringFunction writeString;
    UiSessionFunction flush;
    UiStringFunction readString;
    UiSessionFunction closeSession;
    UiPromptFunction constructPrompt;
};

struct LibreSslUi {
    const LibreSslUiMethod* method;
    void* strings;
    void* userData;
    LibreSslExData exData;
    std::int32_t flags;
};

struct LibreSslUiString {
    std::int32_t type;
    const char* outputString;
    std::int32_t inputFlags;
    char* resultBuffer;
    union {
        struct {
            std::int32_t resultMinimum;
            std::int32_t resultMaximum;
            const char* testBuffer;
        } stringData;
        struct {
            const char* actionDescription;
            const char* okCharacters;
            const char* cancelCharacters;
        } booleanData;
    } data;
    std::int32_t flags;
};

struct LibreSslRsaMethod {
    const char* name;
    void* operations[8];
    int flags;
    char* appData;
    void* sign;
    void* verify;
    void* keygen;
};

struct LibreSslRsa {
    int pad;
    std::int64_t version;
    const LibreSslRsaMethod* meth;
    void* engine;
    void* n;
    void* e;
    void* d;
    void* p;
    void* q;
    void* dmp1;
    void* dmq1;
    void* iqmp;
    void* exData;
    int references;
    int flags;
    void* methodModN;
    void* methodModP;
    void* methodModQ;
    void* blinding;
    void* mtBlinding;
};

struct LibreSslX509Name;
struct LibreSslX509CertInfo;

struct LibreSslAsn1Type {
    std::int32_t type;
    void* value;
};

struct LibreSslX509Algorithm {
    LibreSslAsn1Object* algorithm;
    LibreSslAsn1Type* parameter;
};

struct LibreSslX509Validity {
    Asn1String* notBefore;
    Asn1String* notAfter;
};

struct LibreSslX509PublicKey {
    LibreSslX509Algorithm* algorithm;
    Asn1String* publicKey;
    void* key;
};

struct LibreSslX509Extension {
    LibreSslAsn1Object* object;
    std::int32_t critical;
    Asn1String* value;
};

struct LibreSslX509 {
    LibreSslX509CertInfo* certificateInfo;
    LibreSslX509Algorithm* signatureAlgorithm;
    Asn1String* signature;
    std::int32_t valid;
    std::int32_t references;
    char* name;
    LibreSslExData exData;
    std::int64_t pathLength;
    std::int64_t proxyPathLength;
    std::uint64_t extensionFlags;
    std::uint64_t keyUsage;
    std::uint64_t extendedKeyUsage;
    std::uint64_t netscapeCertType;
    Asn1String* subjectKeyId;
    void* authorityKeyId;
    void* policyCache;
    void* crlDistributionPoints;
    LibreSslStack* alternativeNames;
    void* nameConstraints;
    unsigned char sha1Hash[20];
    void* auxiliary;
};

struct LibreSslX509Info {
    LibreSslX509* certificate;
    void* crl;
    void* privateKey;
    const void* cipher;
    unsigned char iv[16];
    std::int32_t encryptedLength;
    char* encryptedData;
    std::int32_t references;
};

struct LibreSslOtherName {
    LibreSslAsn1Object* typeId;
    LibreSslAsn1Type* value;
};

struct LibreSslEdiPartyName {
    Asn1String* nameAssigner;
    Asn1String* partyName;
};

inline constexpr int LibreSslX509LookupFail = 0;
inline constexpr int LibreSslX509LookupX509 = 1;
inline constexpr int LibreSslX509LookupCrl = 2;

struct LibreSslX509Object {
    int type;
    int padding;
    void* data;
};

struct LibreSslX509CrlInfo {
    void* version;
    void* signatureAlgorithm;
    void* issuer;
    void* lastUpdate;
    void* nextUpdate;
    void* revoked;
    void* extensions;
    unsigned char encoding[24];
};

struct LibreSslX509Crl {
    LibreSslX509CrlInfo* crl;
    void* signatureAlgorithm;
    void* signature;
    std::int32_t references;
    std::int32_t flags;
    void* akid;
    void* idp;
    std::int32_t idpFlags;
    std::int32_t idpReasons;
    void* crlNumber;
    void* baseCrlNumber;
    unsigned char sha1Hash[20];
    void* issuers;
    void* method;
    void* methodData;
};

static_assert(sizeof(LibreSslX509CrlInfo) == 80);
static_assert(offsetof(LibreSslX509CrlInfo, issuer) == 16);
static_assert(sizeof(LibreSslX509Crl) == 120);
static_assert(offsetof(LibreSslX509Crl, references) == 24);
static_assert(offsetof(LibreSslX509Crl, sha1Hash) == 72);
static_assert(offsetof(LibreSslX509Crl, issuers) == 96);

using LibreSslPemPasswordCallback = int(APS5_VABI*)(char*, int, int, void*);

struct LibreSslX509StoreContext {
    void* store;
    int currentMethod;
    void* cert;
    void* untrusted;
    void* crls;
    void* param;
    void* otherContext;
    void* callbacks[12];
    int valid;
    int lastUntrusted;
    void* chain;
    void* tree;
    int explicitPolicy;
    int errorDepth;
    int error;
    void* currentCert;
    void* currentIssuer;
    void* currentCrl;
    int currentCrlScore;
    unsigned int currentReasons;
    LibreSslX509StoreContext* parent;
    void* exData;
};

struct LibreSslSslInternal {
    unsigned char beforeOptions[8];
    std::uint64_t options;
    std::uint64_t mode;
    unsigned char beforeHandshakeFunc[32];
    void* handshakeFunc;
    void* msgCallback;
    void* msgCallbackArg;
    unsigned char beforeVerifyCallback[8];
    void* verifyCallback;
    void* infoCallback;
    unsigned char beforeTlsextDebugArg[8];
    void* tlsextDebugArg;
    unsigned char beforeRwstate[36];
    int rwstate;
    unsigned char beforeShutdown[8];
    int shutdown;
    unsigned char beforeReadAhead[40];
    int readAhead;
    int hit;
    unsigned char beforeAeadReadCtx[20];
    void* aeadReadCtx;
    void* aeadWriteCtx;
    void* encWriteCtx;
    void* writeHash;
    LibreSslExData exData;
    unsigned char beforeMaxCertList[16];
    std::int64_t maxCertList;
    unsigned char beforeState[108];
    int state;
    unsigned char rest[16];
};

struct LibreSslSsl {
    int version;
    const void* method;
    void* rbio;
    void* wbio;
    void* bbio;
    int server;
    void* s3;
    void* d1;
    void* param;
    void* cipherList;
    void* cert;
    unsigned int sidCtxLength;
    unsigned char sidCtx[32];
    void* session;
    int verifyMode;
    int error;
    int errorCode;
    void* ctx;
    std::int64_t verifyResult;
    int references;
    int clientVersion;
    unsigned int maxSendFragment;
    char* tlsextHostname;
    int tlsextStatusType;
    void* initialCtx;
    void* encReadCtx;
    void* readHash;
    LibreSslSslInternal* internal;
};

struct LibreSslCtxInternal {
    std::uint16_t minVersion;
    std::uint16_t maxVersion;
    std::uint64_t options;
    std::uint64_t mode;
    void* newSessionCb;
    void* removeSessionCb;
    void* getSessionCb;
    void* appVerifyCallback;
    void* appVerifyArg;
    void* clientCertCb;
    void* appGenCookieCb;
    void* appVerifyCookieCb;
    void* infoCallback;
    void* msgCallback;
    void* msgCallbackArg;
    void* defaultVerifyCallback;
    void* generateSessionId;
    void* tlsextServernameCallback;
    void* tlsextServernameArg;
    void* tlsextTicketKeyCb;
    void* tlsextStatusCb;
    void* tlsextStatusArg;
    void* sessions;
    std::uint64_t sessionCacheSize;
    void* sessionCacheHead;
    void* sessionCacheTail;
    int sessionCacheMode;
    int sessConnect;
    int sessConnectRenegotiate;
    int sessConnectGood;
    int sessAccept;
    int sessAcceptRenegotiate;
    int sessAcceptGood;
    int sessMiss;
    int sessTimeout;
    int sessCacheFull;
    int sessHit;
    int sessCbHit;
    void* exData;
    void* cipherListById;
    void* cert;
    void* clientCa;
    std::int64_t maxCertList;
    int readAhead;
    int quietShutdown;
    unsigned int maxSendFragment;
    void* clientCertEngine;
    unsigned char tlsextTickKeyName[16];
    unsigned char tlsextTickHmacKey[16];
    unsigned char tlsextTickAesKey[16];
    void* srtpProfiles;
    void* nextProtosAdvertisedCb;
    void* nextProtosAdvertisedCbArg;
    void* nextProtoSelectCb;
    void* nextProtoSelectCbArg;
    void* alpnSelectCb;
    void* alpnSelectCbArg;
    unsigned char* alpnClientProtoList;
    unsigned int alpnClientProtoListLen;
    std::uint64_t tlsextEcpointformatlistLength;
    std::uint8_t* tlsextEcpointformatlist;
    std::uint64_t tlsextSupportedgroupsLength;
    std::uint16_t* tlsextSupportedgroups;
};

struct LibreSslCtx {
    const void* method;
    void* cipherList;
    void* certStore;
    std::int64_t sessionTimeout;
    int references;
    void* extraCerts;
    int verifyMode;
    unsigned int sidCtxLength;
    unsigned char sidCtx[32];
    void* param;
    void* defaultPasswdCallback;
    void* defaultPasswdCallbackUserdata;
    LibreSslCtxInternal* internal;
};

struct LibreSslMethod;

using SslNewFunction = int (APS5_VABI*)(LibreSslSsl*);
using SslClearFunction = void (APS5_VABI*)(LibreSslSsl*);
using SslStateFunction = int (APS5_VABI*)(LibreSslSsl*);
using SslReadFunction = int (APS5_VABI*)(LibreSslSsl*, void*, int);
using SslWriteFunction = int (APS5_VABI*)(LibreSslSsl*, const void*, int);
using SslPendingFunction = int (APS5_VABI*)(const LibreSslSsl*);
using SslMessageFunction = std::int64_t (APS5_VABI*)(LibreSslSsl*, int, int, int, std::int64_t, int*);
using SslReadBytesFunction = int (APS5_VABI*)(LibreSslSsl*, int, unsigned char*, int, int);
using SslWriteBytesFunction = int (APS5_VABI*)(LibreSslSsl*, int, const void*, int);
using SslGetMethodFunction = const LibreSslMethod* (APS5_VABI*)(int);
using SslTimeoutFunction = std::int64_t (APS5_VABI*)(void);
using SslVersionFunction = int (APS5_VABI*)(void);

struct LibreSslEncMethod {
    void* enc;
    unsigned int encFlags;
};

struct LibreSslMethodInternal {
    int version;
    std::uint16_t minVersion;
    std::uint16_t maxVersion;
    SslNewFunction sslNew;
    SslClearFunction sslClear;
    SslClearFunction sslFree;
    SslStateFunction sslAccept;
    SslStateFunction sslConnect;
    SslReadFunction sslRead;
    SslReadFunction sslPeek;
    SslWriteFunction sslWrite;
    SslStateFunction sslShutdown;
    SslStateFunction sslRenegotiate;
    SslStateFunction sslRenegotiateCheck;
    SslMessageFunction sslGetMessage;
    SslReadBytesFunction sslReadBytes;
    SslWriteBytesFunction sslWriteBytes;
    SslPendingFunction sslPending;
    SslGetMethodFunction getSslMethod;
    SslTimeoutFunction getTimeout;
    SslVersionFunction sslVersion;
    const LibreSslEncMethod* ssl3Enc;
};

struct LibreSslMethod {
    SslStateFunction dispatchAlert;
    int (APS5_VABI* numCiphers)(void);
    const void* (APS5_VABI* getCipher)(unsigned int);
    const void* (APS5_VABI* getCipherByChar)(const unsigned char*);
    int (APS5_VABI* putCipherByChar)(const void*, unsigned char*);
    const LibreSslMethodInternal* internal;
};

struct EvpMdContext;

struct EvpMd {
    std::int32_t type;
    std::int32_t pkeyType;
    std::int32_t mdSize;
    std::uint64_t flags;
    int (APS5_VABI* init)(EvpMdContext* context);
    int (APS5_VABI* update)(EvpMdContext* context, const void* data, std::size_t length);
    int (APS5_VABI* finalize)(EvpMdContext* context, unsigned char* digest);
    int (APS5_VABI* copy)(EvpMdContext* to, const EvpMdContext* from);
    int (APS5_VABI* cleanup)(EvpMdContext* context);
    void* sign;
    void* verify;
    std::int32_t requiredPkeyType[5];
    std::int32_t blockSize;
    std::int32_t contextSize;
    int (APS5_VABI* control)(EvpMdContext* context, int command, int argument, void* pointer);
};

struct EvpMdContext {
    const EvpMd* digest;
    void* engine;
    std::uint64_t flags;
    void* mdData;
    void* pkeyContext;
    int (APS5_VABI* update)(EvpMdContext* context, const void* data, std::size_t length);
};

inline constexpr std::size_t HmacMaxBlock = 128;

struct HmacContext {
    const EvpMd* md;
    EvpMdContext mdContext;
    EvpMdContext innerContext;
    EvpMdContext outerContext;
    std::uint32_t keyLength;
    unsigned char key[HmacMaxBlock];
};

struct LibreSslEvpCipherCtx;

struct LibreSslEvpCipher {
    int nid;
    int blockSize;
    int keyLength;
    int ivLength;
    std::uint64_t flags;
    int (APS5_VABI* init)(LibreSslEvpCipherCtx* ctx, const unsigned char* key, const unsigned char* iv, int encrypt);
    int (APS5_VABI* doCipher)(LibreSslEvpCipherCtx* ctx, unsigned char* out, const unsigned char* in, std::size_t length);
    int (APS5_VABI* cleanup)(LibreSslEvpCipherCtx* ctx);
    int contextSize;
    int (APS5_VABI* setAsn1Parameters)(LibreSslEvpCipherCtx* ctx, void* type);
    int (APS5_VABI* getAsn1Parameters)(LibreSslEvpCipherCtx* ctx, void* type);
    int (APS5_VABI* control)(LibreSslEvpCipherCtx* ctx, int type, int arg, void* pointer);
    void* applicationData;
};

struct LibreSslEvpCipherCtx {
    const LibreSslEvpCipher* cipher;
    void* engine;
    int encrypt;
    int bufLen;
    unsigned char oiv[16];
    unsigned char iv[16];
    unsigned char buf[32];
    int num;
    void* appData;
    int keyLen;
    std::uint64_t flags;
    void* cipherData;
    int finalUsed;
    int blockMask;
    unsigned char final[32];
};

struct EcGroup;
struct EcKey;
struct EcPoint;

struct LibreSslOcspResponse {
    Asn1String* responseStatus;
    void* responseBytes;
};

struct LibreSslOcspResponderId {
    int type;
    union {
        void* byName;
        Asn1String* byKey;
    } value;
};

struct LibreSslOcspResponseData {
    Asn1String* version;
    LibreSslOcspResponderId* responderId;
    Asn1String* producedAt;
    LibreSslStack* responses;
    LibreSslStack* responseExtensions;
};

struct LibreSslOcspBasicResponse {
    LibreSslOcspResponseData* tbsResponseData;
    void* signatureAlgorithm;
    Asn1String* signature;
    LibreSslStack* certs;
};

static_assert(sizeof(LibreSslOcspResponderId) == 16);
static_assert(offsetof(LibreSslOcspResponderId, value) == 8);
static_assert(sizeof(LibreSslOcspResponseData) == 40);
static_assert(offsetof(LibreSslOcspResponseData, responderId) == 8);
static_assert(offsetof(LibreSslOcspResponseData, responses) == 24);
static_assert(sizeof(LibreSslOcspBasicResponse) == 32);
static_assert(offsetof(LibreSslOcspBasicResponse, certs) == 24);

struct LibreSslOcspResponseBytes {
    LibreSslAsn1Object* responseType;
    Asn1String* response;
};

struct LibreSslOcspRevokedInfo {
    Asn1String* revocationTime;
    Asn1String* revocationReason;
};

struct LibreSslOcspCertStatus {
    int type;
    void* value;
};

struct LibreSslOcspSingleResponse {
    void* certId;
    LibreSslOcspCertStatus* certStatus;
    Asn1String* thisUpdate;
    Asn1String* nextUpdate;
    void* singleExtensions;
};

struct LibreSslX509NameEntry {
    void* object;
    void* value;
    int set;
    int size;
};

struct LibreSslX509Name {
    LibreSslStack* entries;
    int modified;
    void* bytes;
    unsigned char* canonEnc;
    int canonEnclen;
};

struct LibreSslAsn1Encoding {
    unsigned char* enc;
    std::int64_t len;
    int modified;
};

struct LibreSslX509Algor {
    void* algorithm;
    void* parameter;
};

struct LibreSslAsn1TypeValue {
    int type;
    int padding;
    union {
        void* pointer;
        std::int32_t boolean;
    } value;
};

struct LibreSslX509Pubkey {
    LibreSslX509Algor* algor;
    Asn1String* publicKey;
    void* pkey;
};

struct LibreSslX509CertInfo {
    Asn1String* version;
    Asn1String* serialNumber;
    LibreSslX509Algorithm* signature;
    LibreSslX509Name* issuer;
    LibreSslX509Validity* validity;
    LibreSslX509Name* subject;
    LibreSslX509PublicKey* key;
    Asn1String* issuerUid;
    Asn1String* subjectUid;
    LibreSslStack* extensions;
    LibreSslAsn1Encoding enc;
};

struct LibreSslCertKey {
    void* x509;
    void* privatekey;
    const void* digest;
};

struct LibreSslCert {
    LibreSslCertKey* key;
    int valid;
    std::uint64_t maskKeyExchange;
    std::uint64_t maskAuthentication;
    void* dhTemporary;
    void* dhTemporaryCallback;
    int dhTemporaryAuto;
    void* ecdhTemporary;
    void* ecdhTemporaryCallback;
    int ecdhTemporaryAuto;
    LibreSslCertKey keys[7];
    int references;
};

struct LibreSslSession {
    std::int32_t sslVersion;
    std::int32_t masterKeyLength;
    unsigned char masterKey[48];
    unsigned int sessionIdLength;
    unsigned char sessionId[32];
    unsigned int sidCtxLength;
    unsigned char sidCtx[32];
    void* peer;
    std::int64_t verifyResult;
    std::int64_t timeout;
    std::int64_t time;
    std::int32_t references;
    std::int32_t padding;
    const void* cipher;
    std::uint64_t cipherId;
    void* ciphers;
    char* tlsextHostname;
    unsigned char* tlsextTick;
    std::size_t tlsextTickLength;
    std::int64_t tlsextTickLifetimeHint;
    void* internal;
};

static_assert(sizeof(LibreSslSession) == 232);
static_assert(offsetof(LibreSslSession, references) == 160);
static_assert(offsetof(LibreSslSession, cipher) == 168);

extern "C" {

std::int64_t APS5_VABI ASN1_INTEGER_get_nid_postfix(const Asn1String* value);
unsigned char* APS5_VABI ASN1_STRING_data_nid_postfix(Asn1String* value);
int APS5_VABI ASN1_STRING_length_nid_postfix(const Asn1String* value);
int APS5_VABI ASN1_STRING_print_nid_postfix(LibreSsl::Bio* bio, const Asn1String* value);
int APS5_VABI ASN1_STRING_to_UTF8_nid_postfix(unsigned char** output, Asn1String* value);
int APS5_VABI ASN1_STRING_type_nid_postfix(Asn1String* value);
int APS5_VABI ASN1_TIME_print_nid_postfix(LibreSsl::Bio* bio, const Asn1String* time);
std::int64_t APS5_VABI BIO_ctrl_nid_postfix(LibreSsl::Bio* bio, int command, std::int64_t argument, void* pointer);
const LibreSsl::BioMethod* APS5_VABI BIO_f_ssl_nid_postfix(void);
int APS5_VABI BIO_free_nid_postfix(LibreSsl::Bio* bio);
LibreSsl::Bio* APS5_VABI BIO_new_nid_postfix(const LibreSsl::BioMethod* method);
LibreSsl::Bio* APS5_VABI BIO_new_fp_nid_postfix(void* stream, int closeFlag);
LibreSsl::Bio* APS5_VABI BIO_new_mem_buf_nid_postfix(const void* source, int size);
LibreSsl::Bio* APS5_VABI BIO_new_socket_nid_postfix(int socket, int closeFlag);
int APS5_VABI BIO_printf_nid_postfix(LibreSsl::Bio* bio, const char* format, ...);
int APS5_VABI BIO_puts_nid_postfix(LibreSsl::Bio* bio, const char* source);
const LibreSsl::BioMethod* APS5_VABI BIO_s_file_nid_postfix();
const LibreSsl::BioMethod* APS5_VABI BIO_s_mem_nid_postfix();
int APS5_VABI BIO_write_nid_postfix(LibreSsl::Bio* bio, const void* source, int size);
void APS5_VABI BN_CTX_end_nid_postfix(BignumContext* ctx);
void APS5_VABI BN_CTX_free_nid_postfix(BignumContext* ctx);
BignumContext* APS5_VABI BN_CTX_new_nid_postfix(void);
void APS5_VABI BN_CTX_start_nid_postfix(BignumContext* ctx);
int APS5_VABI BN_add_word_nid_postfix(Bignum* a, std::uint64_t w);
Bignum* APS5_VABI BN_bin2bn_nid_postfix(const unsigned char* s, int len, Bignum* ret);
int APS5_VABI BN_bn2bin_nid_postfix(const Bignum* a, unsigned char* to);
void APS5_VABI BN_free_nid_postfix(Bignum* a);
int APS5_VABI BN_hex2bn_nid_postfix(Bignum** a, const char* str);
Bignum* APS5_VABI BN_mod_inverse_nid_postfix(Bignum* r, const Bignum* a, const Bignum* n, BignumContext*);
int APS5_VABI BN_mul_nid_postfix(Bignum* r, const Bignum* a, const Bignum* b, BignumContext*);
Bignum* APS5_VABI BN_new_nid_postfix(void);
int APS5_VABI BN_num_bits_nid_postfix(const Bignum* a);
int APS5_VABI BN_print_nid_postfix(LibreSsl::Bio* bio, const Bignum* a);
int APS5_VABI BN_set_word_nid_postfix(Bignum* a, std::uint64_t w);
int APS5_VABI BN_sub_word_nid_postfix(Bignum* a, std::uint64_t w);
void APS5_VABI CMAC_CTX_free_nid_postfix(LibreSslCmac* context);
LibreSslCmac* APS5_VABI CMAC_CTX_new_nid_postfix();
int APS5_VABI CMAC_Final_nid_postfix(LibreSslCmac* context, unsigned char* output, std::size_t* length);
int APS5_VABI CMAC_Init_nid_postfix(LibreSslCmac* context, const void* key, std::size_t keyLength, const LibreSslCipher* cipher, void* engine);
int APS5_VABI CMAC_Update_nid_postfix(LibreSslCmac* context, const void* data, std::size_t length);
void APS5_VABI CONF_modules_free_nid_postfix(void);
int APS5_VABI CONF_modules_load_file_nid_postfix(const char* filename, const char* appname, std::uint64_t flags);
int APS5_VABI CRYPTO_THREADID_set_callback_nid_postfix(void* callback);
void APS5_VABI CRYPTO_THREADID_set_numeric_nid_postfix(CryptoThreadId* id, std::uint64_t value);
void APS5_VABI CRYPTO_cleanup_all_ex_data_nid_postfix(void);
int APS5_VABI CRYPTO_num_locks_nid_postfix(void);
void APS5_VABI CRYPTO_set_add_lock_callback_nid_postfix(void* callback);
void APS5_VABI CRYPTO_set_locking_callback_nid_postfix(void* callback);
void APS5_VABI DES_ecb_encrypt_nid_postfix(const unsigned char* input, unsigned char* output, const unsigned char* schedule, int enc);
int APS5_VABI DES_set_key_nid_postfix(const unsigned char* key, unsigned char* schedule);
void APS5_VABI DES_set_odd_parity_nid_postfix(unsigned char* key);
const LibreSslMethod* APS5_VABI DTLSv1_client_method_nid_postfix(void);
const LibreSslMethod* APS5_VABI DTLSv1_server_method_nid_postfix(void);
int APS5_VABI ECDH_compute_key_nid_postfix(void* out, std::size_t outLength, const EcPoint* publicKey, EcKey* key, void* (APS5_VABI* kdf)(const void* in, std::size_t inLength, void* out, std::size_t* outLength));
int APS5_VABI ECDSA_sign_nid_postfix(int type, const unsigned char* digest, int digestLength, unsigned char* signature, unsigned int* signatureLength, EcKey* key);
int APS5_VABI ECDSA_size_nid_postfix(const EcKey* key);
int APS5_VABI ECDSA_verify_nid_postfix(int type, const unsigned char* digest, int digestLength, const unsigned char* signature, int signatureLength, EcKey* key);
void APS5_VABI EC_GROUP_free_nid_postfix(EcGroup* group);
int APS5_VABI EC_GROUP_get_degree_nid_postfix(const EcGroup* group);
EcGroup* APS5_VABI EC_GROUP_new_by_curve_name_nid_postfix(int nid);
int APS5_VABI EC_KEY_check_key_nid_postfix(const EcKey* key);
void APS5_VABI EC_KEY_free_nid_postfix(EcKey* key);
int APS5_VABI EC_KEY_generate_key_nid_postfix(EcKey* key);
const EcGroup* APS5_VABI EC_KEY_get0_group_nid_postfix(const EcKey* key);
const Bignum* APS5_VABI EC_KEY_get0_private_key_nid_postfix(const EcKey* key);
const EcPoint* APS5_VABI EC_KEY_get0_public_key_nid_postfix(const EcKey* key);
EcKey* APS5_VABI EC_KEY_new_nid_postfix(void);
EcKey* APS5_VABI EC_KEY_new_by_curve_name_nid_postfix(int nid);
int APS5_VABI EC_KEY_set_group_nid_postfix(EcKey* key, const EcGroup* group);
int APS5_VABI EC_KEY_set_private_key_nid_postfix(EcKey* key, const Bignum* privateKey);
int APS5_VABI EC_KEY_set_public_key_nid_postfix(EcKey* key, const EcPoint* point);
void APS5_VABI EC_POINT_free_nid_postfix(EcPoint* point);
int APS5_VABI EC_POINT_mul_nid_postfix(const EcGroup* group, EcPoint* result, const Bignum* generatorScalar, const EcPoint* point, const Bignum* pointScalar, BignumContext* context);
EcPoint* APS5_VABI EC_POINT_new_nid_postfix(const EcGroup* group);
int APS5_VABI EC_POINT_oct2point_nid_postfix(const EcGroup* group, EcPoint* point, const unsigned char* buffer, std::size_t length, void* context);
std::size_t APS5_VABI EC_POINT_point2oct_nid_postfix(const EcGroup* group, const EcPoint* point, int form, unsigned char* buffer, std::size_t length, void* context);
void* APS5_VABI ENGINE_by_id_nid_postfix(const char* id);
void APS5_VABI ENGINE_cleanup_nid_postfix(void);
int APS5_VABI ENGINE_ctrl_nid_postfix(void* engine, int command, std::int64_t number, void* pointer, void* function);
int APS5_VABI ENGINE_ctrl_cmd_nid_postfix(void* engine, const char* command, std::int64_t number, void* pointer, void* function, int optional);
int APS5_VABI ENGINE_finish_nid_postfix(void* engine);
int APS5_VABI ENGINE_free_nid_postfix(void* engine);
void* APS5_VABI ENGINE_get_first_nid_postfix(void);
const char* APS5_VABI ENGINE_get_id_nid_postfix(const void* engine);
void* APS5_VABI ENGINE_get_next_nid_postfix(void* engine);
int APS5_VABI ENGINE_init_nid_postfix(void* engine);
void APS5_VABI ENGINE_load_builtin_engines_nid_postfix(void);
void* APS5_VABI ENGINE_load_private_key_nid_postfix(void* engine, const char* keyId, void* uiMethod, void* callbackData);
int APS5_VABI ENGINE_set_default_nid_postfix(void* engine, unsigned int flags);
void APS5_VABI ERR_clear_error_nid_postfix();
char* APS5_VABI ERR_error_string_nid_postfix(std::uint64_t error, char* buffer);
void APS5_VABI ERR_error_string_n_nid_postfix(std::uint64_t error, char* buffer, std::size_t length);
void APS5_VABI ERR_free_strings_nid_postfix();
std::uint64_t APS5_VABI ERR_get_error_nid_postfix();
std::uint64_t APS5_VABI ERR_peek_error_nid_postfix();
void APS5_VABI ERR_remove_thread_state_nid_postfix(const void* id);
int APS5_VABI EVP_CIPHER_CTX_cleanup_nid_postfix(LibreSslEvpCipherCtx* ctx);
int APS5_VABI EVP_CIPHER_CTX_ctrl_nid_postfix(LibreSslEvpCipherCtx* ctx, int type, int arg, void* pointer);
void APS5_VABI EVP_CIPHER_CTX_free_nid_postfix(LibreSslEvpCipherCtx* ctx);
void APS5_VABI EVP_CIPHER_CTX_init_nid_postfix(LibreSslEvpCipherCtx* ctx);
void LibreSslCipherCtxClear_nid_no_patch(LibreSslEvpCipherCtx* ctx, const char* function);
LibreSslEvpCipherCtx* APS5_VABI EVP_CIPHER_CTX_new_nid_postfix(void);
int APS5_VABI EVP_CIPHER_CTX_set_padding_nid_postfix(LibreSslEvpCipherCtx* ctx, int pad);
int APS5_VABI EVP_CIPHER_block_size_nid_postfix(const LibreSslEvpCipher* cipher);
int APS5_VABI EVP_CipherFinal_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl);
int APS5_VABI EVP_CipherInit_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, const LibreSslEvpCipher* cipher, void* engine, const unsigned char* key, const unsigned char* iv, int encrypt);
int APS5_VABI EVP_CipherUpdate_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl, const unsigned char* in, int inl);
int APS5_VABI EVP_DecryptFinal_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl);
int APS5_VABI EVP_DecryptInit_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, const LibreSslEvpCipher* cipher, void* engine, const unsigned char* key, const unsigned char* iv);
int APS5_VABI EVP_DecryptUpdate_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl, const unsigned char* in, int inl);
int APS5_VABI EVP_Digest_nid_postfix(const void* data, std::size_t length, unsigned char* digest, std::uint32_t* size, const EvpMd* type, void* engine);
int APS5_VABI EVP_DigestFinal_ex_nid_postfix(EvpMdContext* context, unsigned char* digest, std::uint32_t* size);
int APS5_VABI EVP_DigestInit_ex_nid_postfix(EvpMdContext* context, const EvpMd* type, void* engine);
int APS5_VABI EVP_DigestUpdate_nid_postfix(EvpMdContext* context, const void* data, std::size_t length);
int APS5_VABI EVP_DigestVerifyFinal_nid_postfix(EvpMdContext* context, unsigned char* signature, std::size_t signatureLength);
int APS5_VABI EVP_DigestVerifyInit_nid_postfix(EvpMdContext* context, void** pctx, const EvpMd* type, void* engine, void* pkey);
int APS5_VABI EVP_EncryptFinal_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl);
int APS5_VABI EVP_EncryptInit_ex_nid_postfix(LibreSslEvpCipherCtx* ctx, const LibreSslEvpCipher* cipher, void* engine, const unsigned char* key, const unsigned char* iv);
int APS5_VABI EVP_EncryptUpdate_nid_postfix(LibreSslEvpCipherCtx* ctx, unsigned char* out, int* outl, const unsigned char* in, int inl);
int APS5_VABI EVP_MD_CTX_cleanup_nid_postfix(EvpMdContext* context);
EvpMdContext* APS5_VABI EVP_MD_CTX_create_nid_postfix(void);
void APS5_VABI EVP_MD_CTX_destroy_nid_postfix(EvpMdContext* context);
void APS5_VABI EVP_MD_CTX_init_nid_postfix(EvpMdContext* context);
int LibreSslMdCtxCleanup_nid_no_patch(EvpMdContext* context, bool (*releaseKeyContext)(const EvpMdContext&), const char* function);
void LibreSslMdCtxDestroy_nid_no_patch(EvpMdContext* context, bool (*releaseKeyContext)(const EvpMdContext&), const char* function);
int APS5_VABI EVP_MD_size_nid_postfix(const EvpMd* md);
int APS5_VABI EVP_PKEY_copy_parameters_nid_postfix(void* to, const void* from);
void APS5_VABI EVP_PKEY_free_nid_postfix(void* pkey);
EcKey* APS5_VABI EVP_PKEY_get1_EC_KEY_nid_postfix(void* pkey);
LibreSslRsa* APS5_VABI EVP_PKEY_get1_RSA_nid_postfix(void* pkey);
int APS5_VABI EVP_PKEY_id_nid_postfix(const void* value);
void* APS5_VABI EVP_PKEY_new_nid_postfix(void);
int APS5_VABI EVP_PKEY_set1_RSA_nid_postfix(void* pkey, LibreSslRsa* key);
int APS5_VABI EVP_PKEY_type_nid_postfix(int type);
const LibreSslCipher* APS5_VABI EVP_aes_128_cbc_nid_postfix();
const LibreSslEvpCipher* APS5_VABI EVP_aes_128_cfb8_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_128_ctr_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_128_gcm_nid_postfix(void);
const LibreSslCipher* APS5_VABI EVP_aes_192_cbc_nid_postfix();
const LibreSslEvpCipher* APS5_VABI EVP_aes_192_cfb8_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_192_ctr_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_192_gcm_nid_postfix(void);
const LibreSslCipher* APS5_VABI EVP_aes_256_cbc_nid_postfix();
const LibreSslEvpCipher* APS5_VABI EVP_aes_256_cfb8_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_256_ctr_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_256_gcm_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_128_wrap_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_192_wrap_nid_postfix(void);
const LibreSslEvpCipher* APS5_VABI EVP_aes_256_wrap_nid_postfix(void);
void APS5_VABI EVP_cleanup_nid_postfix(void);
const EvpMd* APS5_VABI EVP_md5_nid_postfix(void);
const EvpMd* APS5_VABI EVP_sha256_nid_postfix(void);
const EvpMd* APS5_VABI EVP_sha384_nid_postfix(void);
const EvpMd* APS5_VABI EVP_sha512_nid_postfix(void);
void APS5_VABI GENERAL_NAMES_free_nid_postfix(LibreSslStack* names);
void APS5_VABI GENERAL_NAME_free_nid_postfix(LibreSslGeneralName* name);
unsigned char* APS5_VABI HMAC_nid_postfix(const EvpMd* md, const void* key, int keyLength, const unsigned char* data, std::size_t length, unsigned char* digest, std::uint32_t* digestLength);
void APS5_VABI HMAC_CTX_cleanup_nid_postfix(HmacContext* context);
void APS5_VABI HMAC_CTX_init_nid_postfix(HmacContext* context);
int APS5_VABI HMAC_Final_nid_postfix(HmacContext* context, unsigned char* digest, std::uint32_t* length);
int APS5_VABI HMAC_Init_nid_postfix(HmacContext* context, const void* key, int length, const EvpMd* md);
int APS5_VABI HMAC_Init_ex_nid_postfix(HmacContext* context, const void* key, int length, const EvpMd* md, void* engine);
int APS5_VABI HMAC_Update_nid_postfix(HmacContext* context, const unsigned char* data, std::size_t length);
void APS5_VABI OBJ_cleanup_nid_postfix(void);
int APS5_VABI OBJ_create_nid_postfix(const char* oid, const char* shortName, const char* longName);
const char* APS5_VABI OBJ_nid2sn_nid_postfix(int nid);
int APS5_VABI OBJ_obj2nid_nid_postfix(const LibreSslAsn1Object* object);
int APS5_VABI OBJ_sn2nid_nid_postfix(const char* name);
void APS5_VABI OCSP_BASICRESP_free_nid_postfix(LibreSslOcspBasicResponse* response);
void APS5_VABI OCSP_RESPONSE_free_nid_postfix(LibreSslOcspResponse* response);
int APS5_VABI OCSP_basic_add1_cert_nid_postfix(LibreSslOcspBasicResponse* response, LibreSslX509* certificate);
int APS5_VABI OCSP_basic_verify_nid_postfix(LibreSslOcspBasicResponse* response, LibreSslStack* certificates, LibreSslX509Store* store, std::uint64_t flags);
const char* APS5_VABI OCSP_cert_status_str_nid_postfix(std::int64_t status);
int APS5_VABI OCSP_check_validity_nid_postfix(const Asn1String* thisUpdate, const Asn1String* nextUpdate, std::int64_t slack, std::int64_t maxAge);
const char* APS5_VABI OCSP_crl_reason_str_nid_postfix(std::int64_t reason);
int APS5_VABI OCSP_resp_count_nid_postfix(const void* basicResponse);
void* APS5_VABI OCSP_resp_get0_nid_postfix(const void* basicResponse, std::int32_t index);
LibreSslOcspBasicResponse* APS5_VABI OCSP_response_get1_basic_nid_postfix(LibreSslOcspResponse* response);
int APS5_VABI OCSP_response_status_nid_postfix(const LibreSslOcspResponse* response);
const char* APS5_VABI OCSP_response_status_str_nid_postfix(std::int64_t status);
int APS5_VABI OCSP_single_get0_status_nid_postfix(const LibreSslOcspSingleResponse* single, int* reason, Asn1String** revocationTime, Asn1String** thisUpdate, Asn1String** nextUpdate);
void APS5_VABI OPENSSL_add_all_algorithms_noconf_nid_postfix(void);
void APS5_VABI OPENSSL_load_builtin_modules_nid_postfix(void);
int APS5_VABI PEM_X509_INFO_read_bio_nid_postfix(void);
LibreSslRsa* APS5_VABI PEM_read_RSAPrivateKey_nid_postfix(void* stream, LibreSslRsa** rsa,
                                                    LibreSslPemPasswordCallback passwordCallback, void* userData);
LibreSslX509* APS5_VABI PEM_read_X509_nid_postfix(void* stream, LibreSslX509** certificate,
                                                  LibreSslPemPasswordCallback passwordCallback, void* userData);
void* APS5_VABI PEM_read_bio_PrivateKey_nid_postfix(LibreSsl::Bio* bio, void** key, LibreSslPemPasswordCallback callback,
                                                     void* userData);
LibreSslX509* APS5_VABI PEM_read_bio_X509_nid_postfix(LibreSsl::Bio* bio, LibreSslX509** certificate,
                                                      LibreSslPemPasswordCallback callback, void* userData);
LibreSslX509* APS5_VABI PEM_read_bio_X509_AUX_nid_postfix(LibreSsl::Bio* bio, LibreSslX509** certificate,
                                                          LibreSslPemPasswordCallback callback, void* userData);
int APS5_VABI PEM_write_bio_X509_nid_postfix(LibreSsl::Bio* bio, LibreSslX509* certificate);
void APS5_VABI PKCS12_PBE_add_nid_postfix(void);
void APS5_VABI PKCS12_free_nid_postfix(void* pkcs12);
int APS5_VABI PKCS12_parse_nid_postfix(void* p12, const char* pass, void** pkey, void** cert, void** ca);
int APS5_VABI RSA_flags_nid_postfix(const LibreSslRsa* rsa);
void APS5_VABI RSA_free_nid_postfix(LibreSslRsa* rsa);
int LibreSslHexToBignum_nid_no_patch(Bignum** a, const char* str);
Bignum* LibreSslBinToBignum_nid_no_patch(const unsigned char* s, int len, Bignum* ret);
EcGroup* LibreSslEcGroupNewByCurveName_nid_no_patch(int nid);
EcKey* LibreSslEcKeyNewByCurveName_nid_no_patch(int nid);
void LibreSslRsaFree_nid_no_patch(LibreSslRsa* rsa);
int LibreSslRsaSize_nid_no_patch(const LibreSslRsa* rsa);
int LibreSslRsaGenerateKey_nid_no_patch(LibreSslRsa* rsa, int bits, Bignum* exponent, void* callback, const char* function);
int LibreSslRsaGenerateKeyFields_nid_no_patch(void* keyFields, int bits, const Bignum* exponent, void* callback, const char* function);
int LibreSslRsaFlags_nid_no_patch(const LibreSslRsa* rsa);
int LibreSslRsaPublicEncrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int LibreSslRsaPublicDecrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int LibreSslRsaPrivateEncrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int LibreSslRsaPrivateDecrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int LibreSslRsaSign_nid_no_patch(int type, const unsigned char* digest, unsigned int digestLength, unsigned char* signature, unsigned int* signatureLength, LibreSslRsa* rsa);
int LibreSslRsaVerify_nid_no_patch(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* signature, unsigned int signatureLength, LibreSslRsa* rsa);
int LibreSslRsaPaddingAddPkcs1Pss_nid_no_patch(LibreSslRsa* rsa, unsigned char* em, const unsigned char* mHash, const EvpMd* hash, int saltLength);
int LibreSslRsaVerifyPkcs1Pss_nid_no_patch(LibreSslRsa* rsa, const unsigned char* mHash, const EvpMd* hash, const unsigned char* em, int saltLength);
int APS5_VABI RSA_generate_key_ex_nid_postfix(LibreSslRsa* rsa, int bits, Bignum* exponent, void* callback);
LibreSslRsa* APS5_VABI RSA_new_nid_postfix(void);
int APS5_VABI RSA_padding_add_PKCS1_PSS_nid_postfix(LibreSslRsa* rsa, unsigned char* em, const unsigned char* mHash, const EvpMd* hash, int saltLength);
int APS5_VABI RSA_private_decrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int APS5_VABI RSA_private_encrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int APS5_VABI RSA_public_decrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int APS5_VABI RSA_public_encrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
int APS5_VABI RSA_sign_nid_postfix(int type, const unsigned char* digest, unsigned int digestLength, unsigned char* signature, unsigned int* signatureLength, LibreSslRsa* rsa);
int APS5_VABI RSA_size_nid_postfix(const LibreSslRsa* rsa);
int APS5_VABI RSA_verify_nid_postfix(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* signature, unsigned int signatureLength, LibreSslRsa* rsa);
int APS5_VABI RSA_verify_PKCS1_PSS_nid_postfix(LibreSslRsa* rsa, const unsigned char* mHash, const EvpMd* hash, const unsigned char* em, int saltLength);
int APS5_VABI SSL_CIPHER_get_bits_nid_postfix(const void* cipher, std::int32_t* algorithmBits);
const char* APS5_VABI SSL_CIPHER_get_name_nid_postfix(const void* cipher);
char* APS5_VABI SSL_CIPHER_get_version_nid_postfix(const void* cipher);
int APS5_VABI SSL_CTX_add_client_CA_nid_postfix(LibreSslCtx* ctx, void* certificate);
std::int64_t APS5_VABI SSL_CTX_callback_ctrl_nid_postfix(LibreSslCtx* ctx, int cmd, void* callback);
int APS5_VABI SSL_CTX_check_private_key_nid_postfix(const LibreSslCtx* ctx);
std::int64_t APS5_VABI SSL_CTX_ctrl_nid_postfix(LibreSslCtx* ctx, int cmd, std::int64_t larg, void* parg);
void APS5_VABI SSL_CTX_free_nid_postfix(LibreSslCtx* ctx);
void* APS5_VABI SSL_CTX_get_cert_store_nid_postfix(LibreSslCtx* ctx);
void* APS5_VABI SSL_CTX_get_ex_data_nid_postfix(const LibreSslCtx* ctx, int index);
int APS5_VABI SSL_CTX_get_ex_new_index_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction);
int APS5_VABI SSL_CTX_get_verify_mode_nid_postfix(LibreSslCtx* ctx);
int APS5_VABI SSL_CTX_load_verify_locations_nid_postfix(LibreSslCtx* ctx, const char* file, const char* path);
int APS5_VABI SSL_CTX_load_verify_mem_nid_postfix(void);
LibreSslCtx* APS5_VABI SSL_CTX_new_nid_postfix(const LibreSslMethod* method);
void* LibreSslNewContext_nid_no_patch(const void* method);
void APS5_VABI SSL_CTX_sess_set_new_cb_nid_postfix(LibreSslCtx* ctx, void* callback);
int APS5_VABI SSL_CTX_set1_groups_list_nid_postfix(LibreSslCtx* ctx, const char* list);
int LibreSslSetCtxGroups_nid_no_patch(LibreSslCtx* ctx, const int* groups, std::size_t count);
void LibreSslClearSession_nid_no_patch(LibreSslSsl* ssl);
int APS5_VABI SSL_CTX_set_alpn_protos_nid_postfix(LibreSslCtx* ctx, const unsigned char* protos, unsigned int length);
void APS5_VABI SSL_CTX_set_alpn_select_cb_nid_postfix(LibreSslCtx* ctx, void* callback, void* arg);
void APS5_VABI SSL_CTX_set_cert_store_nid_postfix(LibreSslCtx* ctx, LibreSslX509Store* store);
void APS5_VABI SSL_CTX_set_cert_verify_callback_nid_postfix(LibreSslCtx* ctx, void* callback, void* arg);
int APS5_VABI SSL_CTX_set_cipher_list_nid_postfix(LibreSslCtx* ctx, const char* rules);
void APS5_VABI SSL_CTX_set_client_cert_cb_nid_postfix(LibreSslCtx* ctx, void* callback);
void APS5_VABI SSL_CTX_set_default_passwd_cb_nid_postfix(LibreSslCtx* ctx, void* callback);
void APS5_VABI SSL_CTX_set_default_passwd_cb_userdata_nid_postfix(LibreSslCtx* ctx, void* userdata);
int APS5_VABI SSL_CTX_set_ex_data_nid_postfix(LibreSslCtx* ctx, int index, void* value);
void APS5_VABI SSL_CTX_set_msg_callback_nid_postfix(LibreSslCtx* ctx, void* callback);
void APS5_VABI SSL_CTX_set_info_callback_nid_postfix(LibreSslCtx* ctx, void* callback);
void APS5_VABI SSL_CTX_set_next_proto_select_cb_nid_postfix(LibreSslCtx* ctx, void* callback, void* arg);
void APS5_VABI SSL_CTX_set_quiet_shutdown_nid_postfix(LibreSslCtx* ctx, int mode);
int APS5_VABI SSL_CTX_set_session_id_context_nid_postfix(LibreSslCtx* ctx, const unsigned char* sidCtx, unsigned int length);
void APS5_VABI SSL_CTX_set_verify_nid_postfix(LibreSslCtx* ctx, int mode, void* callback);
int APS5_VABI SSL_CTX_use_PrivateKey_nid_postfix(LibreSslCtx* ctx, void* pkey);
int APS5_VABI SSL_CTX_use_PrivateKey_ASN1_nid_postfix(int type, LibreSslCtx* ctx, const unsigned char* data, std::int64_t length);
int APS5_VABI SSL_CTX_use_PrivateKey_file_nid_postfix(LibreSslCtx* ctx, const char* file, int type);
int APS5_VABI SSL_CTX_use_certificate_nid_postfix(LibreSslCtx* ctx, void* certificate);
int APS5_VABI SSL_CTX_use_certificate_ASN1_nid_postfix(LibreSslCtx* context, int length, const unsigned char* data);
int APS5_VABI SSL_CTX_use_certificate_chain_file_nid_postfix(LibreSslCtx* ctx, const char* file);
int APS5_VABI SSL_CTX_use_certificate_file_nid_postfix(LibreSslCtx* ctx, const char* file, int type);
void APS5_VABI SSL_SESSION_free_nid_postfix(LibreSslSession* session);
int APS5_VABI SSL_accept_nid_postfix(LibreSslSsl* ssl);
const char* APS5_VABI SSL_alert_desc_string_long_nid_postfix(int value);
int APS5_VABI SSL_check_private_key_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_connect_nid_postfix(LibreSslSsl* ssl);
std::int64_t APS5_VABI SSL_ctrl_nid_postfix(LibreSslSsl* ssl, int command, std::int64_t argument, void* pointer);
void APS5_VABI SSL_free_nid_postfix(LibreSslSsl* ssl);
void APS5_VABI SSL_get0_alpn_selected_nid_postfix(const LibreSslSsl* ssl, const unsigned char** data, unsigned int* length);
void* APS5_VABI SSL_get0_param_nid_postfix(const LibreSslSsl* ssl);
LibreSslSession* APS5_VABI SSL_get1_session_nid_postfix(LibreSslSsl* ssl);
void* APS5_VABI SSL_get_SSL_CTX_nid_postfix(const LibreSslSsl* ssl);
void* APS5_VABI SSL_get_certificate_nid_postfix(const LibreSslSsl* ssl);
const void* APS5_VABI SSL_get_current_cipher_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_get_error_nid_postfix(const LibreSslSsl* ssl, int result);
void* APS5_VABI SSL_get_ex_data_nid_postfix(const LibreSslSsl* ssl, int index);
int APS5_VABI SSL_get_ex_data_X509_STORE_CTX_idx_nid_postfix(void);
int APS5_VABI SSL_get_ex_new_index_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction);
int APS5_VABI SSL_get_fd_nid_postfix(const LibreSslSsl* ssl);
LibreSslStack* APS5_VABI SSL_get_peer_cert_chain_nid_postfix(const LibreSslSsl* ssl);
LibreSslX509* APS5_VABI SSL_get_peer_certificate_nid_postfix(const LibreSslSsl* ssl);
void* APS5_VABI SSL_get_rbio_nid_postfix(const LibreSslSsl* ssl);
void* APS5_VABI SSL_get_privatekey_nid_postfix(const LibreSslSsl* ssl);
const char* APS5_VABI SSL_get_servername_nid_postfix(const LibreSslSsl* ssl, int type);
int APS5_VABI SSL_get_shutdown_nid_postfix(const LibreSslSsl* ssl);
std::int64_t APS5_VABI SSL_get_verify_result_nid_postfix(const LibreSslSsl* ssl);
void* APS5_VABI SSL_get_wbio_nid_postfix(const LibreSslSsl* ssl);
LibreSslSession* APS5_VABI SSL_get_session_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_library_init_nid_postfix(void);
void APS5_VABI SSL_load_error_strings_nid_postfix(void);
LibreSslSsl* APS5_VABI SSL_new_nid_postfix(LibreSslCtx* ctx);
int APS5_VABI SSL_peek_nid_postfix(LibreSslSsl* ssl, void* buffer, int length);
int APS5_VABI SSL_pending_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_read_nid_postfix(LibreSslSsl* ssl, void* buffer, int length);
int APS5_VABI SSL_select_next_proto_nid_postfix(unsigned char** output, unsigned char* outputLength, const unsigned char* peer, std::uint32_t peerLength, const unsigned char* supported, std::uint32_t supportedLength);
LibreSslCtx* APS5_VABI SSL_set_SSL_CTX_nid_postfix(LibreSslSsl* ssl, LibreSslCtx* ctx);
void APS5_VABI SSL_set_bio_nid_postfix(LibreSslSsl* ssl, void* rbio, void* wbio);
void APS5_VABI SSL_set_accept_state_nid_postfix(LibreSslSsl* ssl);
void APS5_VABI SSL_set_connect_state_nid_postfix(LibreSslSsl* ssl);
int APS5_VABI SSL_set_ex_data_nid_postfix(LibreSslSsl* ssl, int index, void* value);
int APS5_VABI SSL_set_fd_nid_postfix(LibreSslSsl* ssl, int fd);
int APS5_VABI SSL_set_session_nid_postfix(LibreSslSsl* ssl, LibreSslSession* session);
void APS5_VABI SSL_set_verify_nid_postfix(LibreSslSsl* ssl, int mode, void* callback);
int APS5_VABI SSL_shutdown_nid_postfix(LibreSslSsl* ssl);
int APS5_VABI SSL_use_PrivateKey_ASN1_nid_postfix(void);
int APS5_VABI SSL_use_certificate_ASN1_nid_postfix(void);
int APS5_VABI SSL_version_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_want_nid_postfix(const LibreSslSsl* ssl);
int APS5_VABI SSL_write_nid_postfix(LibreSslSsl* ssl, const void* buffer, int length);
std::uint64_t APS5_VABI SSLeay_nid_postfix(void);
const LibreSslMethod* APS5_VABI SSLv23_client_method_nid_postfix(void);
const LibreSslMethod* APS5_VABI SSLv23_server_method_nid_postfix(void);
const LibreSslMethod* APS5_VABI TLS_client_method_nid_postfix(void);
LibreSslUiMethod* APS5_VABI UI_OpenSSL_nid_postfix(void);
LibreSslUiMethod* APS5_VABI UI_create_method_nid_postfix(char* name);
void APS5_VABI UI_destroy_method_nid_postfix(LibreSslUiMethod* method);
void* APS5_VABI UI_get0_user_data_nid_postfix(const LibreSslUi* ui);
int APS5_VABI UI_get_input_flags_nid_postfix(const LibreSslUiString* string);
int APS5_VABI UI_get_string_type_nid_postfix(const LibreSslUiString* string);
UiSessionFunction APS5_VABI UI_method_get_closer_nid_postfix(const LibreSslUiMethod* method);
UiSessionFunction APS5_VABI UI_method_get_opener_nid_postfix(const LibreSslUiMethod* method);
UiStringFunction APS5_VABI UI_method_get_reader_nid_postfix(const LibreSslUiMethod* method);
UiStringFunction APS5_VABI UI_method_get_writer_nid_postfix(const LibreSslUiMethod* method);
int APS5_VABI UI_method_set_closer_nid_postfix(LibreSslUiMethod* method, UiSessionFunction closer);
int APS5_VABI UI_method_set_opener_nid_postfix(LibreSslUiMethod* method, UiSessionFunction opener);
int APS5_VABI UI_method_set_reader_nid_postfix(LibreSslUiMethod* method, UiStringFunction reader);
int APS5_VABI UI_method_set_writer_nid_postfix(LibreSslUiMethod* method, UiStringFunction writer);
int APS5_VABI UI_set_result_nid_postfix(LibreSslUi* ui, LibreSslUiString* string, const char* result);
int APS5_VABI X509V3_EXT_print_nid_postfix(LibreSsl::Bio* out, void* extension, std::uint64_t flag, int indent);
int APS5_VABI X509_EXTENSION_get_critical_nid_postfix(const void* extension);
void* APS5_VABI X509_EXTENSION_get_data_nid_postfix(const void* extension);
void* APS5_VABI X509_EXTENSION_get_object_nid_postfix(const void* extension);
void APS5_VABI X509_INFO_free_nid_postfix(LibreSslX509Info* info);
void APS5_VABI LibreSslX509InfoFree_nid_no_patch(LibreSslX509Info* info, void (APS5_VABI* releaseCertificate)(LibreSslX509*));
LibreSslX509LookupMethod* APS5_VABI X509_LOOKUP_file_nid_postfix(void);
void* APS5_VABI X509_NAME_ENTRY_get_data_nid_postfix(const LibreSslX509NameEntry* entry);
LibreSslX509NameEntry* APS5_VABI X509_NAME_get_entry_nid_postfix(const LibreSslX509Name* name, int loc);
int APS5_VABI X509_NAME_get_index_by_NID_nid_postfix(const LibreSslX509Name* name, int nid, int lastpos);
int APS5_VABI X509_NAME_get_text_by_NID_nid_postfix(const LibreSslX509Name* name, int nid, char* buf, int len);
int LibreSslX509NameIndex_nid_no_patch(const LibreSslX509Name* name, const LibreSslAsn1Object* object, int lastpos, const char* function);
char* APS5_VABI X509_NAME_oneline_nid_postfix(const void* name, char* buffer, int length);
int APS5_VABI X509_NAME_print_ex_nid_postfix(LibreSsl::Bio* bio, const LibreSslX509Name* name, int indent, std::uint64_t flags);
LibreSslStack* APS5_VABI X509_STORE_CTX_get1_chain_nid_postfix(LibreSslX509StoreContext* context);
void* APS5_VABI X509_STORE_CTX_get_chain_nid_postfix(LibreSslX509StoreContext* context);
void* APS5_VABI X509_STORE_CTX_get_current_cert_nid_postfix(LibreSslX509StoreContext* context);
int APS5_VABI X509_STORE_CTX_get_error_nid_postfix(LibreSslX509StoreContext* context);
int APS5_VABI X509_STORE_CTX_get_error_depth_nid_postfix(LibreSslX509StoreContext* context);
void* APS5_VABI X509_STORE_CTX_get_ex_data_nid_postfix(LibreSslX509StoreContext* context, int index);
void APS5_VABI X509_STORE_CTX_set_error_nid_postfix(LibreSslX509StoreContext* context, int error);
int APS5_VABI X509_STORE_add_cert_nid_postfix(LibreSslX509Store* store, LibreSslX509* certificate);
int APS5_VABI X509_STORE_add_crl_nid_postfix(LibreSslX509Store* store, LibreSslX509Crl* crl);
LibreSslX509Lookup* APS5_VABI X509_STORE_add_lookup_nid_postfix(LibreSslX509Store* store, LibreSslX509LookupMethod* method);
void APS5_VABI X509_STORE_free_nid_postfix(LibreSslX509Store* store);
void APS5_VABI LibreSslX509StoreFree_nid_no_patch(LibreSslX509Store* store, void (APS5_VABI* releaseCertificate)(LibreSslX509*));
LibreSslX509Store* APS5_VABI X509_STORE_new_nid_postfix(void);
int APS5_VABI X509_STORE_set_flags_nid_postfix(LibreSslX509Store* store, std::uint64_t flags);
int APS5_VABI X509_VERIFY_PARAM_set1_host_nid_postfix(LibreSslX509VerifyParam* param, const char* name, std::size_t length);
int APS5_VABI X509_VERIFY_PARAM_set1_ip_asc_nid_postfix(LibreSslX509VerifyParam* param, const char* text);
void APS5_VABI X509_VERIFY_PARAM_set_hostflags_nid_postfix(LibreSslX509VerifyParam* param, std::uint32_t flags);
int APS5_VABI X509_check_issued_nid_postfix(LibreSslX509* issuer, LibreSslX509* subject);
void APS5_VABI X509_free_nid_postfix(LibreSslX509* certificate);
void APS5_VABI LibreSslX509FreeWithKeyRelease_nid_no_patch(LibreSslX509* certificate, void (APS5_VABI* releaseKey)(void*));
void* APS5_VABI X509_get_ext_d2i_nid_postfix(const LibreSslX509* certificate, int nid, int* critical, int* index);
void* APS5_VABI X509_get_issuer_name_nid_postfix(const LibreSslX509* certificate);
void* APS5_VABI X509_get_pubkey_nid_postfix(LibreSslX509* certificate);
void* APS5_VABI X509_get_serialNumber_nid_postfix(const LibreSslX509* certificate);
void* APS5_VABI X509_get_subject_name_nid_postfix(const LibreSslX509* certificate);
int APS5_VABI X509_load_crl_file_nid_postfix(void);
int APS5_VABI X509_print_ex_nid_postfix(LibreSsl::Bio* bio, const LibreSslX509* certificate, std::uint64_t nameFlags, std::uint64_t certFlags);
int APS5_VABI X509_verify_cert_nid_postfix(void);
const char* APS5_VABI X509_verify_cert_error_string_nid_postfix(std::int64_t error);
LibreSslOcspResponse* APS5_VABI d2i_OCSP_RESPONSE_nid_postfix(LibreSslOcspResponse** response, const unsigned char** input, std::int64_t length);
void* APS5_VABI d2i_PKCS12_bio_nid_postfix(LibreSsl::Bio* bio, void** output);
void* APS5_VABI d2i_PKCS12_fp_nid_postfix(FileStream* stream, void** output);
LibreSslRsa* APS5_VABI d2i_RSA_PUBKEY_nid_postfix(LibreSslRsa** out, const unsigned char** input, std::int64_t length);
LibreSslX509* APS5_VABI d2i_X509_nid_postfix(LibreSslX509** certificate, const unsigned char** input, std::int64_t length);
int APS5_VABI i2a_ASN1_OBJECT_nid_postfix(LibreSsl::Bio* bio, const LibreSslAsn1Object* object);
int APS5_VABI i2d_X509_PUBKEY_nid_postfix(const LibreSslX509Pubkey* key, unsigned char** output);
int APS5_VABI i2t_ASN1_OBJECT_nid_postfix(char* buffer, int length, const LibreSslAsn1Object* object);
int APS5_VABI sceLibreSslGetMemoryPoolStats(void);
int APS5_VABI sceLibreSslInit(void);
int APS5_VABI sceLibreSslInitEx(void);
int APS5_VABI sceLibreSslInitEx2(void);
int APS5_VABI sceLibreSslTerm(void);
int APS5_VABI sk_num_nid_postfix(const LibreSslStack* stack);
void* APS5_VABI sk_pop_nid_postfix(LibreSslStack* stack);
void APS5_VABI sk_pop_free_nid_postfix(LibreSslStack* stack, StackElementFree release);
void* APS5_VABI sk_value_nid_postfix(const LibreSslStack* stack, int index);
int APS5_VABI AES_set_encrypt_key_nid_postfix(const unsigned char* userKey, int bits, AesKey* key);
int APS5_VABI AES_set_decrypt_key_nid_postfix(const unsigned char* userKey, int bits, AesKey* key);
void APS5_VABI AES_encrypt_nid_postfix(const unsigned char* in, unsigned char* out, const AesKey* key);
void APS5_VABI AES_decrypt_nid_postfix(const unsigned char* in, unsigned char* out, const AesKey* key);
void APS5_VABI AesEncryptBlock_nid_no_patch(const unsigned char* in, unsigned char* out, const AesKey* key);
void APS5_VABI AesDecryptBlock_nid_no_patch(const unsigned char* in, unsigned char* out, const AesKey* key);
void APS5_VABI AES_ecb_encrypt_nid_postfix(const unsigned char* in, unsigned char* out, const AesKey* key, int encrypt);
void APS5_VABI AES_cbc_encrypt_nid_postfix(const unsigned char* in, unsigned char* out, std::size_t length, const AesKey* key, unsigned char* ivec, int encrypt);
void APS5_VABI AES_cfb128_encrypt_nid_postfix(const unsigned char* in, unsigned char* out, std::size_t length, const AesKey* key, unsigned char* ivec, int* num, int encrypt);
void APS5_VABI AES_ctr128_encrypt_nid_postfix(const unsigned char* in, unsigned char* out, std::size_t length, const AesKey* key, unsigned char* ivec, unsigned char* ecountBuffer, unsigned* num);
int APS5_VABI MD4_Init_nid_postfix(Md4Context* context);
int APS5_VABI MD4_Update_nid_postfix(Md4Context* context, const void* data, std::size_t length);
int APS5_VABI MD4_Final_nid_postfix(unsigned char* digest, Md4Context* context);
int APS5_VABI MD5_Init_nid_postfix(Md5Context* context);
int APS5_VABI MD5_Update_nid_postfix(Md5Context* context, const void* data, std::size_t length);
int APS5_VABI MD5_Final_nid_postfix(unsigned char* digest, Md5Context* context);
int APS5_VABI SHA1_Init_nid_postfix(Sha1Context* context);
int APS5_VABI SHA1_Update_nid_postfix(Sha1Context* context, const void* data, std::size_t length);
int APS5_VABI SHA1_Final_nid_postfix(unsigned char* digest, Sha1Context* context);
int APS5_VABI SHA224_Init_nid_postfix(Sha256Context* context);
int APS5_VABI SHA256_Init_nid_postfix(Sha256Context* context);
int APS5_VABI SHA256_Update_nid_postfix(Sha256Context* context, const void* data, std::size_t length);
int APS5_VABI SHA224_Update_nid_postfix(Sha256Context* context, const void* data, std::size_t length);
int APS5_VABI SHA256_Final_nid_postfix(unsigned char* digest, Sha256Context* context);
int APS5_VABI SHA224_Final_nid_postfix(unsigned char* digest, Sha256Context* context);
unsigned char* APS5_VABI SHA256_nid_postfix(const unsigned char* data, std::size_t length, unsigned char* digest);
int APS5_VABI SHA384_Init_nid_postfix(Sha512Context* context);
int APS5_VABI SHA512_Init_nid_postfix(Sha512Context* context);
int APS5_VABI SHA512_Update_nid_postfix(Sha512Context* context, const void* data, std::size_t length);
int APS5_VABI SHA384_Update_nid_postfix(Sha512Context* context, const void* data, std::size_t length);
int APS5_VABI SHA512_Final_nid_postfix(unsigned char* digest, Sha512Context* context);
int APS5_VABI SHA384_Final_nid_postfix(unsigned char* digest, Sha512Context* context);
void APS5_VABI RAND_add_nid_postfix(const void*, int, double);
int APS5_VABI RAND_status_nid_postfix(void);
int APS5_VABI RAND_bytes_nid_postfix(unsigned char* buffer, int count);
int APS5_VABI RAND_load_file_nid_postfix(const char*, std::int64_t bytes);
const char* APS5_VABI RAND_file_name_nid_postfix(char* buffer, std::size_t size);
void* APS5_VABI CRYPTO_malloc_nid_postfix(int count, const char*, int);
void APS5_VABI CRYPTO_free_nid_postfix(void* pointer);
int APS5_VABI CRYPTO_set_mem_functions_nid_postfix(void*, void*, void*);

void* APS5_VABI NCONF_new_nid_no_patch(const void* method);
int APS5_VABI NCONF_load_nid_no_patch(void* conf, const char* file, long* eline);
void APS5_VABI NCONF_free_nid_no_patch(void* conf);
void* APS5_VABI NCONF_get_section_nid_no_patch(void* conf, const char* section);
const char* APS5_VABI NCONF_get_string_nid_no_patch(const void* conf, const char* section, const char* name);
int APS5_VABI sk_CONF_VALUE_num_nid_no_patch(const void* section);
void* APS5_VABI sk_CONF_VALUE_value_nid_no_patch(const void* section, int index);
int APS5_VABI CONF_modules_load_nid_no_patch(const void* cnf, const char* appname, std::uint64_t flags);
int APS5_VABI CONF_module_add_nid_no_patch(const char* name, int (*init)(void*, const void*), void (*finish)(void*));
int APS5_VABI LibreSslConfModulesLoadFile_nid_no_patch(
    const char* filename, const char* appname, std::uint64_t flags,
    int (APS5_VABI* createOid)(const char* oid, const char* shortName, const char* longName),
    void (APS5_VABI* cleanupOid)(void));
int APS5_VABI LibreSslX509PrintEx_nid_no_patch(
    LibreSsl::Bio* bio, const LibreSslX509* certificate, std::uint64_t nameFlags, std::uint64_t certFlags,
    int (APS5_VABI* writeObject)(LibreSsl::Bio*, const LibreSslAsn1Object*), bool libressl4);

}

#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

struct TestCtxInternal {
    unsigned char beforeExData[248];
    LibreSslStack* exData;
    unsigned char beforeQuietShutdown[36];
    int quietShutdown;
    unsigned char rest[168];
};

struct TestCtx {
    const void* method;
    void* cipherList;
    void* certStore;
    std::int64_t sessionTimeout;
    unsigned char beforeVerifyMode[16];
    int verifyMode;
    unsigned char beforeCallback[44];
    void* defaultPasswdCallback;
    void* defaultPasswdCallbackUserdata;
    TestCtxInternal* internal;
};

static_assert(sizeof(TestCtxInternal) == 464 && offsetof(TestCtxInternal, exData) == 248 && offsetof(TestCtxInternal, quietShutdown) == 292);
static_assert(sizeof(TestCtx) == 120 && offsetof(TestCtx, verifyMode) == 48 && offsetof(TestCtx, defaultPasswdCallback) == 96);

static LibreSslCtx* Context(TestCtx* ctx) {
    return reinterpret_cast<LibreSslCtx*>(ctx);
}

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL_CTX check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> static void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::exception&) { return; }
    Require(false, location);
}

static void TestUseCertificateNull() {
    constexpr std::uint64_t nullCertificateError = (20ULL << 24) | (0xfffULL << 12) | 67;
    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_certificate_nid_postfix(nullptr, nullptr) == 0);
    Require(ERR_get_error_nid_postfix() == nullCertificateError);
    Require(ERR_get_error_nid_postfix() == 0);

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_certificate_nid_postfix(reinterpret_cast<LibreSslCtx*>(1), nullptr) == 0);
    Require(ERR_peek_error_nid_postfix() == nullCertificateError);
    Require(ERR_get_error_nid_postfix() == nullCertificateError);
    Require(ERR_get_error_nid_postfix() == 0);

    TestCtx ctx;
    TestCtxInternal internal;
    auto* ctxBytes = reinterpret_cast<unsigned char*>(&ctx);
    auto* internalBytes = reinterpret_cast<unsigned char*>(&internal);
    for (std::size_t index = 0; index < sizeof(ctx); ++index) ctxBytes[index] = static_cast<unsigned char>(index * 13 + 7);
    for (std::size_t index = 0; index < sizeof(internal); ++index) internalBytes[index] = static_cast<unsigned char>(index * 17 + 11);
    ctx.internal = &internal;
    unsigned char ctxBefore[sizeof(ctx)];
    unsigned char internalBefore[sizeof(internal)];
    std::memcpy(ctxBefore, &ctx, sizeof(ctx));
    std::memcpy(internalBefore, &internal, sizeof(internal));
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(1, 2, 3);
    Require(SSL_CTX_use_certificate_nid_postfix(Context(&ctx), nullptr) == 0);
    Require(std::memcmp(ctxBefore, &ctx, sizeof(ctx)) == 0);
    Require(std::memcmp(internalBefore, &internal, sizeof(internal)) == 0);
    Require(ERR_get_error_nid_postfix() == ((1ULL << 24) | (2ULL << 12) | 3));
    Require(ERR_get_error_nid_postfix() == nullCertificateError);
    Require(ERR_get_error_nid_postfix() == 0);
}

static void TestUseCertificateNonNull() {
    int certificate = 0;
    ERR_clear_error_nid_postfix();
    RequireThrows([&] { SSL_CTX_use_certificate_nid_postfix(nullptr, &certificate); });
    Require(ERR_get_error_nid_postfix() == 0);
}

static void TestGetVerifyMode() {
    TestCtx ctx {};
    RequireThrows([] { SSL_CTX_get_verify_mode_nid_postfix(nullptr); });
    Require(SSL_CTX_get_verify_mode_nid_postfix(Context(&ctx)) == 0);
    ctx.verifyMode = 0x03;
    Require(SSL_CTX_get_verify_mode_nid_postfix(Context(&ctx)) == 0x03);
    ctx.verifyMode = -1;
    Require(SSL_CTX_get_verify_mode_nid_postfix(Context(&ctx)) == -1);
}

static void TestGetCertStore() {
    int store = 0;
    int ciphers = 0;
    TestCtx ctx {};
    RequireThrows([] { SSL_CTX_get_cert_store_nid_postfix(nullptr); });
    Require(SSL_CTX_get_cert_store_nid_postfix(Context(&ctx)) == nullptr);
    ctx.cipherList = &ciphers;
    ctx.certStore = &store;
    ctx.sessionTimeout = -1;
    Require(SSL_CTX_get_cert_store_nid_postfix(Context(&ctx)) == &store);
}

static void TestSetCertStore() {
    TestCtx ctx {};
    RequireThrows([] { SSL_CTX_set_cert_store_nid_postfix(nullptr, nullptr); });
    auto* oldStore = X509_STORE_new_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(oldStore != nullptr && store != nullptr);
    oldStore->references = 2;
    store->references = 2;
    ctx.certStore = oldStore;
    ctx.cipherList = reinterpret_cast<void*>(std::uintptr_t{0x1234});
    SSL_CTX_set_cert_store_nid_postfix(Context(&ctx), store);
    Require(ctx.certStore == store && ctx.cipherList == reinterpret_cast<void*>(std::uintptr_t{0x1234}));
    Require(oldStore->references == 1 && store->references == 2);
    X509_STORE_free_nid_postfix(oldStore);
    SSL_CTX_set_cert_store_nid_postfix(Context(&ctx), nullptr);
    Require(ctx.certStore == nullptr && store->references == 1);
    X509_STORE_free_nid_postfix(store);

    auto* clearedStore = X509_STORE_new_nid_postfix();
    Require(clearedStore != nullptr);
    clearedStore->references = 2;
    ctx.certStore = clearedStore;
    SSL_CTX_set_cert_store_nid_postfix(Context(&ctx), nullptr);
    Require(ctx.certStore == nullptr && clearedStore->references == 1);
    X509_STORE_free_nid_postfix(clearedStore);

}

static void TestLoadVerifyLocations() {
    TestCtx ctx {};
    ctx.certStore = reinterpret_cast<void*>(1);
    std::array<unsigned char, sizeof(ctx)> before {};
    std::memcpy(before.data(), &ctx, sizeof(ctx));
    LibreSslPutError_nid_no_patch(32, 0xfff, 67);
    LibreSslPutError_nid_no_patch(32, 0xfff, 68);
    Require(SSL_CTX_load_verify_locations_nid_postfix(Context(&ctx), nullptr, nullptr) == 0);
    Require(std::memcmp(before.data(), &ctx, sizeof(ctx)) == 0);
    Require(ERR_get_error_nid_postfix() == 0x20fff043);
    Require(ERR_get_error_nid_postfix() == 0x20fff044);
    Require(ERR_get_error_nid_postfix() == 0);
    RequireThrows([] { SSL_CTX_load_verify_locations_nid_postfix(nullptr, nullptr, nullptr); });
}

static void TestSetQuietShutdown() {
    TestCtxInternal internal {};
    TestCtx ctx {};
    RequireThrows([] { SSL_CTX_set_quiet_shutdown_nid_postfix(nullptr, 1); });
    RequireThrows([&] { SSL_CTX_set_quiet_shutdown_nid_postfix(Context(&ctx), 1); });
    ctx.internal = &internal;
    SSL_CTX_set_quiet_shutdown_nid_postfix(Context(&ctx), 1);
    Require(internal.quietShutdown == 1);
    SSL_CTX_set_quiet_shutdown_nid_postfix(Context(&ctx), INT_MIN);
    Require(internal.quietShutdown == INT_MIN);
    SSL_CTX_set_quiet_shutdown_nid_postfix(Context(&ctx), 0);
    Require(internal.quietShutdown == 0);
    for (unsigned char byte : internal.beforeQuietShutdown) Require(byte == 0);
    for (unsigned char byte : internal.rest) Require(byte == 0);
}

static void TestSetPasswordCallback() {
    int callback = 0;
    TestCtx ctx {};
    RequireThrows([&] { SSL_CTX_set_default_passwd_cb_nid_postfix(nullptr, &callback); });
    SSL_CTX_set_default_passwd_cb_nid_postfix(Context(&ctx), &callback);
    Require(ctx.defaultPasswdCallback == &callback && ctx.defaultPasswdCallbackUserdata == nullptr);
    SSL_CTX_set_default_passwd_cb_nid_postfix(Context(&ctx), nullptr);
    Require(ctx.defaultPasswdCallback == nullptr);
}

static void TestSetPasswordUserdata() {
    int userdata = 0;
    TestCtx ctx {};
    RequireThrows([&] { SSL_CTX_set_default_passwd_cb_userdata_nid_postfix(nullptr, &userdata); });
    SSL_CTX_set_default_passwd_cb_userdata_nid_postfix(Context(&ctx), &userdata);
    Require(ctx.defaultPasswdCallbackUserdata == &userdata && ctx.defaultPasswdCallback == nullptr && ctx.internal == nullptr);
    SSL_CTX_set_default_passwd_cb_userdata_nid_postfix(Context(&ctx), nullptr);
    Require(ctx.defaultPasswdCallbackUserdata == nullptr);
}

struct TestPkey {
    int type;
    int saveType;
    int references;
    const void* ameth;
    void* engine;
    void* key;
    int saveParameters;
    void* attributes;
};

struct TestCertificateKey {
    void* certificate;
    void* privateKey;
    const void* digest;
};

struct TestCertificate {
    TestCertificateKey* key;
    int valid;
    std::uint64_t maskKeyExchange;
    std::uint64_t maskAuthentication;
    void* dhTemporary;
    void* dhTemporaryCallback;
    int dhTemporaryAuto;
    void* ecdhTemporary;
    void* ecdhTemporaryCallback;
    int ecdhTemporaryAuto;
    TestCertificateKey keys[7];
    int references;
};

constexpr std::uint64_t ErrorCode(int library, int function, int reason) {
    return (static_cast<std::uint64_t>(library) << 24) |
           (static_cast<std::uint64_t>(function) << 12) |
           static_cast<std::uint64_t>(reason);
}

static void RequireErrorSequence(std::initializer_list<std::uint64_t> expected,
                                 std::source_location location = std::source_location::current()) {
    for (const std::uint64_t code : expected) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

static const unsigned char kRsa1Pkcs1Der[610] = {
    0x30, 0x82, 0x02, 0x5e, 0x02, 0x01, 0x00, 0x02, 0x81, 0x81, 0x00, 0xd7, 0x1b, 0xf7, 0x0a, 0x42,
    0x24, 0xd0, 0x57, 0x7f, 0x39, 0xb7, 0xde, 0xee, 0x09, 0x56, 0x02, 0x71, 0x66, 0x18, 0x8b, 0x5b,
    0xa2, 0x9c, 0x6b, 0xd2, 0x57, 0xb5, 0xe4, 0x3b, 0xdb, 0x4f, 0x3d, 0xc4, 0xa8, 0x45, 0xf3, 0x5b,
    0x24, 0xaf, 0x73, 0x65, 0x7a, 0xf7, 0xee, 0xbe, 0xe5, 0x78, 0xbe, 0xf5, 0xc3, 0x7f, 0x49, 0x6c,
    0xd3, 0x58, 0xad, 0x99, 0xd1, 0x4c, 0x3e, 0x83, 0xa4, 0x5e, 0x7b, 0x36, 0x01, 0x2e, 0x8a, 0xcb,
    0xb1, 0xfe, 0xad, 0x8b, 0xad, 0x5b, 0x21, 0x20, 0x5c, 0xee, 0x41, 0x4f, 0xf7, 0x11, 0x3c, 0x6c,
    0xec, 0x6f, 0x55, 0x0f, 0xc9, 0x51, 0x3e, 0x2e, 0x39, 0x72, 0x0e, 0xa0, 0xcc, 0xe6, 0x64, 0x40,
    0xfc, 0xac, 0xbc, 0xe9, 0x1a, 0xb2, 0x75, 0xe2, 0xe9, 0x62, 0xbe, 0x0b, 0xd0, 0x3c, 0x70, 0x60,
    0xf8, 0x61, 0x7d, 0x17, 0x9b, 0x0a, 0x6c, 0x64, 0xb6, 0xd4, 0x35, 0x02, 0x03, 0x01, 0x00, 0x01,
    0x02, 0x81, 0x80, 0x35, 0x91, 0xd8, 0x4e, 0xec, 0xb4, 0x00, 0x52, 0x99, 0xf3, 0x84, 0xcf, 0xf6,
    0xd5, 0xca, 0x5e, 0xa7, 0x60, 0xf6, 0xa1, 0xd5, 0xfb, 0x44, 0x1b, 0x31, 0xf1, 0xf7, 0xf1, 0x53,
    0xda, 0xc4, 0xfc, 0x2b, 0xfa, 0x80, 0x19, 0x1f, 0xcc, 0x9e, 0x09, 0x0d, 0xef, 0xb6, 0xc8, 0xf5,
    0x2f, 0x6e, 0x87, 0x97, 0xea, 0xcc, 0xcb, 0x3b, 0x57, 0xd2, 0xd0, 0xc0, 0xea, 0xb7, 0xa3, 0x25,
    0xe3, 0x8c, 0x47, 0x8b, 0xfd, 0x78, 0x83, 0xb9, 0xfa, 0xaa, 0xda, 0xcb, 0xd2, 0x4e, 0x26, 0xa3,
    0xb6, 0xea, 0x21, 0x4b, 0x12, 0x8f, 0xa5, 0xef, 0xf7, 0x03, 0x57, 0x37, 0x0f, 0xf9, 0x3a, 0x1b,
    0x62, 0x73, 0xf3, 0x86, 0xa8, 0xb3, 0x69, 0xfc, 0x4d, 0x75, 0x88, 0x43, 0x5e, 0x39, 0xf8, 0xf8,
    0x1b, 0x03, 0x72, 0x83, 0x80, 0xce, 0x63, 0x50, 0xff, 0xae, 0x4e, 0xc0, 0x81, 0x8d, 0xc2, 0xd9,
    0xfd, 0xbf, 0x8d, 0x02, 0x41, 0x00, 0xef, 0xe6, 0xb6, 0xe0, 0x2b, 0xad, 0x65, 0xbc, 0x0b, 0xb3,
    0x2b, 0x19, 0x86, 0xb3, 0xde, 0x0c, 0xf5, 0x23, 0x57, 0xa6, 0x4d, 0x19, 0x24, 0x69, 0xf3, 0x85,
    0xa2, 0x3f, 0x39, 0xc8, 0xe2, 0xdf, 0xa3, 0xdd, 0xfb, 0x2c, 0x09, 0x0b, 0x95, 0x92, 0x91, 0xc2,
    0x6d, 0x9b, 0xc6, 0xc2, 0xb9, 0x70, 0xf6, 0x92, 0x88, 0xfc, 0x19, 0xcb, 0xcc, 0x80, 0x68, 0x74,
    0x2a, 0x2a, 0x8c, 0xdc, 0x58, 0x17, 0x02, 0x41, 0x00, 0xe5, 0x8b, 0x58, 0xc3, 0x6a, 0x72, 0x49,
    0x95, 0x86, 0xbc, 0x6f, 0x5a, 0x27, 0x76, 0x6e, 0xfc, 0xd3, 0x5a, 0xf3, 0xd1, 0x73, 0xc6, 0x20,
    0xbc, 0xac, 0xf1, 0x58, 0xc9, 0xc5, 0xa4, 0x40, 0xb9, 0xd7, 0x2c, 0xd7, 0xe2, 0x70, 0xa3, 0x1f,
    0x13, 0x3d, 0x00, 0x60, 0xf9, 0x02, 0x41, 0x3d, 0x40, 0x9d, 0x2a, 0x38, 0xb6, 0xf7, 0x45, 0xf0,
    0xb9, 0x41, 0x85, 0xbc, 0x91, 0x16, 0xda, 0x19, 0x93, 0x02, 0x41, 0x00, 0xb6, 0x74, 0xce, 0x59,
    0xa8, 0x5e, 0x74, 0xa5, 0x94, 0x70, 0x6c, 0x33, 0x39, 0xd3, 0xca, 0xea, 0x27, 0xf6, 0xfd, 0x4e,
    0xaa, 0x0c, 0x99, 0x39, 0x4b, 0xd1, 0x33, 0x18, 0xcb, 0x26, 0x12, 0x06, 0xed, 0x66, 0x83, 0x05,
    0x76, 0xcb, 0xac, 0xb2, 0x90, 0xd1, 0x42, 0xf3, 0xdb, 0x33, 0x76, 0x3e, 0x88, 0x09, 0xe2, 0xcd,
    0x7a, 0x01, 0x1a, 0x43, 0xff, 0x2d, 0x7a, 0x74, 0x6a, 0x35, 0x9b, 0x79, 0x02, 0x41, 0x00, 0xdb,
    0x40, 0x1c, 0x4a, 0x9b, 0x74, 0x0a, 0x80, 0xfe, 0x2f, 0x22, 0x95, 0x14, 0x38, 0x75, 0x8e, 0x9c,
    0x3a, 0xb5, 0xc4, 0x8c, 0x36, 0xe4, 0xb2, 0x12, 0xe6, 0x7c, 0x0e, 0x4d, 0xef, 0xb3, 0xbb, 0x4e,
    0xa2, 0x10, 0x9a, 0xc3, 0x47, 0xab, 0xb8, 0xee, 0x7d, 0x5c, 0x22, 0xbc, 0x5a, 0xa0, 0x2d, 0x05,
    0x71, 0x7c, 0xb6, 0x96, 0xbd, 0x81, 0x4f, 0x12, 0x1c, 0xb1, 0x9e, 0x4c, 0x1b, 0x8a, 0x6d, 0x02,
    0x41, 0x00, 0xb5, 0x0f, 0xa6, 0x8e, 0x97, 0xf1, 0x79, 0xfa, 0x5f, 0xeb, 0x2c, 0x79, 0xa3, 0x07,
    0xf8, 0xc3, 0x10, 0xf5, 0x9b, 0xee, 0x68, 0x0c, 0x3a, 0xfe, 0xa9, 0x3a, 0x2c, 0xbc, 0x27, 0x98,
    0x97, 0xb7, 0xc2, 0x14, 0x83, 0x0f, 0x31, 0x85, 0x6c, 0xc2, 0xb3, 0x3a, 0x26, 0xf7, 0xe7, 0x4f,
    0x7b, 0xae, 0x14, 0xee, 0x1a, 0x24, 0x6a, 0x80, 0x28, 0x52, 0x3d, 0xee, 0x88, 0xab, 0x92, 0x52,
    0xc1, 0x46,
};

static const unsigned char kRsa1Pkcs8Der[636] = {
    0x30, 0x82, 0x02, 0x78, 0x02, 0x01, 0x00, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7,
    0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x04, 0x82, 0x02, 0x62, 0x30, 0x82, 0x02, 0x5e, 0x02, 0x01,
    0x00, 0x02, 0x81, 0x81, 0x00, 0xd7, 0x1b, 0xf7, 0x0a, 0x42, 0x24, 0xd0, 0x57, 0x7f, 0x39, 0xb7,
    0xde, 0xee, 0x09, 0x56, 0x02, 0x71, 0x66, 0x18, 0x8b, 0x5b, 0xa2, 0x9c, 0x6b, 0xd2, 0x57, 0xb5,
    0xe4, 0x3b, 0xdb, 0x4f, 0x3d, 0xc4, 0xa8, 0x45, 0xf3, 0x5b, 0x24, 0xaf, 0x73, 0x65, 0x7a, 0xf7,
    0xee, 0xbe, 0xe5, 0x78, 0xbe, 0xf5, 0xc3, 0x7f, 0x49, 0x6c, 0xd3, 0x58, 0xad, 0x99, 0xd1, 0x4c,
    0x3e, 0x83, 0xa4, 0x5e, 0x7b, 0x36, 0x01, 0x2e, 0x8a, 0xcb, 0xb1, 0xfe, 0xad, 0x8b, 0xad, 0x5b,
    0x21, 0x20, 0x5c, 0xee, 0x41, 0x4f, 0xf7, 0x11, 0x3c, 0x6c, 0xec, 0x6f, 0x55, 0x0f, 0xc9, 0x51,
    0x3e, 0x2e, 0x39, 0x72, 0x0e, 0xa0, 0xcc, 0xe6, 0x64, 0x40, 0xfc, 0xac, 0xbc, 0xe9, 0x1a, 0xb2,
    0x75, 0xe2, 0xe9, 0x62, 0xbe, 0x0b, 0xd0, 0x3c, 0x70, 0x60, 0xf8, 0x61, 0x7d, 0x17, 0x9b, 0x0a,
    0x6c, 0x64, 0xb6, 0xd4, 0x35, 0x02, 0x03, 0x01, 0x00, 0x01, 0x02, 0x81, 0x80, 0x35, 0x91, 0xd8,
    0x4e, 0xec, 0xb4, 0x00, 0x52, 0x99, 0xf3, 0x84, 0xcf, 0xf6, 0xd5, 0xca, 0x5e, 0xa7, 0x60, 0xf6,
    0xa1, 0xd5, 0xfb, 0x44, 0x1b, 0x31, 0xf1, 0xf7, 0xf1, 0x53, 0xda, 0xc4, 0xfc, 0x2b, 0xfa, 0x80,
    0x19, 0x1f, 0xcc, 0x9e, 0x09, 0x0d, 0xef, 0xb6, 0xc8, 0xf5, 0x2f, 0x6e, 0x87, 0x97, 0xea, 0xcc,
    0xcb, 0x3b, 0x57, 0xd2, 0xd0, 0xc0, 0xea, 0xb7, 0xa3, 0x25, 0xe3, 0x8c, 0x47, 0x8b, 0xfd, 0x78,
    0x83, 0xb9, 0xfa, 0xaa, 0xda, 0xcb, 0xd2, 0x4e, 0x26, 0xa3, 0xb6, 0xea, 0x21, 0x4b, 0x12, 0x8f,
    0xa5, 0xef, 0xf7, 0x03, 0x57, 0x37, 0x0f, 0xf9, 0x3a, 0x1b, 0x62, 0x73, 0xf3, 0x86, 0xa8, 0xb3,
    0x69, 0xfc, 0x4d, 0x75, 0x88, 0x43, 0x5e, 0x39, 0xf8, 0xf8, 0x1b, 0x03, 0x72, 0x83, 0x80, 0xce,
    0x63, 0x50, 0xff, 0xae, 0x4e, 0xc0, 0x81, 0x8d, 0xc2, 0xd9, 0xfd, 0xbf, 0x8d, 0x02, 0x41, 0x00,
    0xef, 0xe6, 0xb6, 0xe0, 0x2b, 0xad, 0x65, 0xbc, 0x0b, 0xb3, 0x2b, 0x19, 0x86, 0xb3, 0xde, 0x0c,
    0xf5, 0x23, 0x57, 0xa6, 0x4d, 0x19, 0x24, 0x69, 0xf3, 0x85, 0xa2, 0x3f, 0x39, 0xc8, 0xe2, 0xdf,
    0xa3, 0xdd, 0xfb, 0x2c, 0x09, 0x0b, 0x95, 0x92, 0x91, 0xc2, 0x6d, 0x9b, 0xc6, 0xc2, 0xb9, 0x70,
    0xf6, 0x92, 0x88, 0xfc, 0x19, 0xcb, 0xcc, 0x80, 0x68, 0x74, 0x2a, 0x2a, 0x8c, 0xdc, 0x58, 0x17,
    0x02, 0x41, 0x00, 0xe5, 0x8b, 0x58, 0xc3, 0x6a, 0x72, 0x49, 0x95, 0x86, 0xbc, 0x6f, 0x5a, 0x27,
    0x76, 0x6e, 0xfc, 0xd3, 0x5a, 0xf3, 0xd1, 0x73, 0xc6, 0x20, 0xbc, 0xac, 0xf1, 0x58, 0xc9, 0xc5,
    0xa4, 0x40, 0xb9, 0xd7, 0x2c, 0xd7, 0xe2, 0x70, 0xa3, 0x1f, 0x13, 0x3d, 0x00, 0x60, 0xf9, 0x02,
    0x41, 0x3d, 0x40, 0x9d, 0x2a, 0x38, 0xb6, 0xf7, 0x45, 0xf0, 0xb9, 0x41, 0x85, 0xbc, 0x91, 0x16,
    0xda, 0x19, 0x93, 0x02, 0x41, 0x00, 0xb6, 0x74, 0xce, 0x59, 0xa8, 0x5e, 0x74, 0xa5, 0x94, 0x70,
    0x6c, 0x33, 0x39, 0xd3, 0xca, 0xea, 0x27, 0xf6, 0xfd, 0x4e, 0xaa, 0x0c, 0x99, 0x39, 0x4b, 0xd1,
    0x33, 0x18, 0xcb, 0x26, 0x12, 0x06, 0xed, 0x66, 0x83, 0x05, 0x76, 0xcb, 0xac, 0xb2, 0x90, 0xd1,
    0x42, 0xf3, 0xdb, 0x33, 0x76, 0x3e, 0x88, 0x09, 0xe2, 0xcd, 0x7a, 0x01, 0x1a, 0x43, 0xff, 0x2d,
    0x7a, 0x74, 0x6a, 0x35, 0x9b, 0x79, 0x02, 0x41, 0x00, 0xdb, 0x40, 0x1c, 0x4a, 0x9b, 0x74, 0x0a,
    0x80, 0xfe, 0x2f, 0x22, 0x95, 0x14, 0x38, 0x75, 0x8e, 0x9c, 0x3a, 0xb5, 0xc4, 0x8c, 0x36, 0xe4,
    0xb2, 0x12, 0xe6, 0x7c, 0x0e, 0x4d, 0xef, 0xb3, 0xbb, 0x4e, 0xa2, 0x10, 0x9a, 0xc3, 0x47, 0xab,
    0xb8, 0xee, 0x7d, 0x5c, 0x22, 0xbc, 0x5a, 0xa0, 0x2d, 0x05, 0x71, 0x7c, 0xb6, 0x96, 0xbd, 0x81,
    0x4f, 0x12, 0x1c, 0xb1, 0x9e, 0x4c, 0x1b, 0x8a, 0x6d, 0x02, 0x41, 0x00, 0xb5, 0x0f, 0xa6, 0x8e,
    0x97, 0xf1, 0x79, 0xfa, 0x5f, 0xeb, 0x2c, 0x79, 0xa3, 0x07, 0xf8, 0xc3, 0x10, 0xf5, 0x9b, 0xee,
    0x68, 0x0c, 0x3a, 0xfe, 0xa9, 0x3a, 0x2c, 0xbc, 0x27, 0x98, 0x97, 0xb7, 0xc2, 0x14, 0x83, 0x0f,
    0x31, 0x85, 0x6c, 0xc2, 0xb3, 0x3a, 0x26, 0xf7, 0xe7, 0x4f, 0x7b, 0xae, 0x14, 0xee, 0x1a, 0x24,
    0x6a, 0x80, 0x28, 0x52, 0x3d, 0xee, 0x88, 0xab, 0x92, 0x52, 0xc1, 0x46,
};

static const unsigned char kRsa2Pkcs1Der[609] = {
    0x30, 0x82, 0x02, 0x5d, 0x02, 0x01, 0x00, 0x02, 0x81, 0x81, 0x00, 0xc0, 0x96, 0xe9, 0x8c, 0xbe,
    0x8e, 0x75, 0x34, 0x14, 0xe7, 0x43, 0xd3, 0x4d, 0x36, 0x22, 0x5d, 0x20, 0x18, 0x80, 0x4e, 0x95,
    0x66, 0x96, 0x11, 0x2f, 0xca, 0xb7, 0x49, 0xc6, 0x5b, 0x30, 0xdc, 0xed, 0x5f, 0xf9, 0x8d, 0x11,
    0x90, 0x32, 0x4d, 0x03, 0x2a, 0x3f, 0xd3, 0xdd, 0x1f, 0x39, 0x93, 0x19, 0xe5, 0x2e, 0xd9, 0xb1,
    0xe4, 0x23, 0xe2, 0x55, 0x2f, 0x16, 0x58, 0xdc, 0xe5, 0xed, 0xef, 0x4a, 0x88, 0xdb, 0x84, 0xf0,
    0x9f, 0xee, 0x22, 0x39, 0xd2, 0x94, 0x59, 0xc7, 0x60, 0x7c, 0x2c, 0x00, 0xb0, 0x54, 0x45, 0x88,
    0x77, 0x9b, 0x15, 0xf2, 0x4d, 0xe2, 0x03, 0x5e, 0x12, 0x93, 0x33, 0x9c, 0x72, 0x1f, 0xc3, 0xcb,
    0xae, 0x6c, 0xa8, 0xfc, 0xca, 0xb9, 0x01, 0x0a, 0x70, 0x53, 0x6a, 0x52, 0x57, 0xd2, 0xa6, 0xd4,
    0xf4, 0xe1, 0x98, 0x3c, 0x0a, 0x42, 0xa6, 0x21, 0xc6, 0x70, 0x09, 0x02, 0x03, 0x01, 0x00, 0x01,
    0x02, 0x81, 0x80, 0x1f, 0xa6, 0xed, 0xdd, 0x7e, 0xd8, 0x04, 0xf5, 0x39, 0x56, 0x44, 0xf4, 0x6e,
    0x65, 0x2e, 0x42, 0xa5, 0xea, 0xc0, 0xf3, 0xa9, 0x64, 0x41, 0xd7, 0xb3, 0x46, 0x1a, 0xd7, 0x9a,
    0x2d, 0x14, 0x9b, 0xca, 0xbb, 0x92, 0x55, 0x18, 0x04, 0xdd, 0xef, 0x80, 0x4c, 0xaa, 0x4e, 0xd4,
    0xb1, 0xb4, 0x11, 0xb4, 0x18, 0xd1, 0x99, 0x5f, 0xbe, 0x42, 0x13, 0x89, 0xb2, 0x82, 0x76, 0xba,
    0x5f, 0x63, 0xba, 0x3e, 0x0f, 0x42, 0xa8, 0x58, 0x34, 0x65, 0x45, 0xba, 0xa2, 0x00, 0x93, 0x80,
    0xf9, 0x7f, 0xd2, 0xfd, 0x2e, 0xf0, 0x6f, 0x71, 0xe3, 0xc0, 0x08, 0x36, 0xd9, 0xad, 0x4d, 0x68,
    0x2c, 0xc2, 0x6b, 0x28, 0xb6, 0x6e, 0x78, 0xa6, 0xe8, 0xd9, 0x65, 0xe9, 0x5a, 0xcb, 0xec, 0x34,
    0xb9, 0x94, 0x6e, 0x1d, 0xbe, 0xf1, 0xde, 0xcb, 0x7c, 0xb0, 0x40, 0x8b, 0xbb, 0x45, 0x00, 0x03,
    0x69, 0x78, 0x4d, 0x02, 0x41, 0x00, 0xef, 0xbc, 0x8a, 0xff, 0x2b, 0x37, 0x52, 0x18, 0xca, 0xde,
    0xe5, 0x2d, 0x91, 0xcd, 0xb9, 0xa3, 0xe2, 0x86, 0xea, 0x74, 0xea, 0x0d, 0x9e, 0x8d, 0x0e, 0x75,
    0x2f, 0xfc, 0xb3, 0x58, 0xf3, 0x3e, 0x11, 0xe8, 0x5b, 0x1d, 0xd0, 0xdc, 0xb8, 0xde, 0x34, 0x81,
    0xed, 0x9e, 0x26, 0x3f, 0x79, 0x4f, 0x99, 0x77, 0x1e, 0xea, 0x0b, 0x1d, 0x70, 0x4b, 0x7c, 0xab,
    0x51, 0x97, 0x51, 0x6d, 0xac, 0x43, 0x02, 0x41, 0x00, 0xcd, 0xa7, 0x93, 0xa0, 0xad, 0xe2, 0x8c,
    0xa1, 0xed, 0x97, 0x76, 0x18, 0x47, 0x6c, 0x30, 0xa2, 0x92, 0x26, 0x24, 0x79, 0xd5, 0xfa, 0x54,
    0x18, 0x5a, 0x85, 0x32, 0x4c, 0x20, 0xc6, 0x41, 0x4b, 0x87, 0x69, 0x1b, 0x72, 0x03, 0xd0, 0xac,
    0x49, 0x8a, 0x5a, 0x66, 0x4d, 0x8e, 0x77, 0x6a, 0x00, 0x0d, 0x03, 0x69, 0x6c, 0x2f, 0x2c, 0xc0,
    0x1b, 0x7a, 0x54, 0xa2, 0x06, 0x2d, 0x2b, 0xd3, 0xc3, 0x02, 0x41, 0x00, 0xa4, 0x06, 0xb4, 0x73,
    0x71, 0xf6, 0x1f, 0xcd, 0xa6, 0xc0, 0x6a, 0xbd, 0x8b, 0x0c, 0xde, 0xff, 0x2a, 0x76, 0x74, 0xe4,
    0x19, 0x5f, 0xc8, 0x23, 0x6a, 0xc8, 0xf3, 0x54, 0x4a, 0xc1, 0x89, 0x6b, 0xe6, 0x84, 0xbc, 0x12,
    0xe2, 0x5c, 0xa2, 0x80, 0x26, 0x1c, 0xdf, 0x9f, 0x5d, 0x3c, 0x00, 0x9c, 0x5d, 0xbc, 0x0b, 0x02,
    0xc7, 0x28, 0x15, 0x35, 0x10, 0xcf, 0x86, 0xbb, 0xa9, 0x93, 0x08, 0x51, 0x02, 0x40, 0x28, 0x5f,
    0x97, 0xa9, 0xd9, 0xb9, 0x3a, 0x26, 0xa8, 0x00, 0x2e, 0x1d, 0x02, 0x18, 0x89, 0x4b, 0xc1, 0x29,
    0x5f, 0xcb, 0xd3, 0x68, 0x3b, 0x8e, 0x34, 0x67, 0x25, 0xc2, 0xb0, 0x44, 0x7b, 0x99, 0x1a, 0x52,
    0x56, 0x23, 0x02, 0x00, 0xbb, 0x72, 0x0c, 0x89, 0x46, 0xc0, 0x3f, 0x11, 0xce, 0x6b, 0x88, 0x22,
    0x7d, 0x55, 0xd1, 0xc5, 0x15, 0x49, 0xcf, 0xb0, 0x41, 0xc6, 0xb8, 0xa3, 0x7c, 0x05, 0x02, 0x41,
    0x00, 0xe9, 0x1b, 0x24, 0x9d, 0x28, 0x96, 0x54, 0xd7, 0x24, 0xf7, 0xe4, 0xae, 0xbc, 0xc5, 0x6f,
    0xc2, 0xac, 0x43, 0xe3, 0xf2, 0xd4, 0xa7, 0x0e, 0xf0, 0xf5, 0x97, 0x3e, 0xf4, 0x67, 0x95, 0x72,
    0x39, 0x52, 0x22, 0x7b, 0xa7, 0x1f, 0x8c, 0xbc, 0x2f, 0x7b, 0x32, 0xd3, 0xd7, 0x81, 0x20, 0x9f,
    0xae, 0xf9, 0xcc, 0x46, 0x58, 0x4b, 0x08, 0x42, 0xd9, 0x60, 0x7f, 0xcb, 0xe9, 0xb4, 0xe2, 0x8f,
    0xc1,
};

static const unsigned char kEc1Der[121] = {
    0x30, 0x77, 0x02, 0x01, 0x01, 0x04, 0x20, 0x5f, 0x68, 0x08, 0x02, 0x79, 0xa3, 0x18, 0x26, 0x69,
    0x50, 0x28, 0x99, 0xdb, 0x5c, 0x2a, 0xf3, 0x54, 0xbd, 0xbc, 0x65, 0x96, 0x6f, 0xf6, 0xef, 0xff,
    0xd2, 0x8e, 0xcd, 0x92, 0xe2, 0x17, 0x64, 0xa0, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d,
    0x03, 0x01, 0x07, 0xa1, 0x44, 0x03, 0x42, 0x00, 0x04, 0x36, 0x7a, 0x35, 0x27, 0x4b, 0xc4, 0xe1,
    0x4f, 0xfa, 0x3e, 0xd6, 0x6b, 0x6e, 0xaf, 0xb9, 0x9a, 0x76, 0x8b, 0x7e, 0xad, 0x5c, 0xfe, 0x2e,
    0x70, 0x30, 0x49, 0x16, 0x06, 0x17, 0xfe, 0xa7, 0xa4, 0x03, 0x69, 0xed, 0x27, 0xce, 0x21, 0x44,
    0xa9, 0x8c, 0x9e, 0x01, 0x56, 0x27, 0x52, 0x0b, 0xb6, 0x36, 0x04, 0x98, 0xae, 0x7a, 0x35, 0x9d,
    0x44, 0x3b, 0xb4, 0xd5, 0xa8, 0xda, 0xf5, 0x3a, 0x43,
};

static const char kRsa1Pkcs1Pem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIICXgIBAAKBgQDXG/cKQiTQV385t97uCVYCcWYYi1uinGvSV7XkO9tPPcSoRfNb\n"
    "JK9zZXr37r7leL71w39JbNNYrZnRTD6DpF57NgEuisux/q2LrVshIFzuQU/3ETxs\n"
    "7G9VD8lRPi45cg6gzOZkQPysvOkasnXi6WK+C9A8cGD4YX0XmwpsZLbUNQIDAQAB\n"
    "AoGANZHYTuy0AFKZ84TP9tXKXqdg9qHV+0QbMfH38VPaxPwr+oAZH8yeCQ3vtsj1\n"
    "L26Hl+rMyztX0tDA6rejJeOMR4v9eIO5+qray9JOJqO26iFLEo+l7/cDVzcP+Tob\n"
    "YnPzhqizafxNdYhDXjn4+BsDcoOAzmNQ/65OwIGNwtn9v40CQQDv5rbgK61lvAuz\n"
    "KxmGs94M9SNXpk0ZJGnzhaI/Ocji36Pd+ywJC5WSkcJtm8bCuXD2koj8GcvMgGh0\n"
    "KiqM3FgXAkEA5YtYw2pySZWGvG9aJ3Zu/NNa89FzxiC8rPFYycWkQLnXLNficKMf\n"
    "Ez0AYPkCQT1AnSo4tvdF8LlBhbyRFtoZkwJBALZ0zlmoXnSllHBsMznTyuon9v1O\n"
    "qgyZOUvRMxjLJhIG7WaDBXbLrLKQ0ULz2zN2PogJ4s16ARpD/y16dGo1m3kCQQDb\n"
    "QBxKm3QKgP4vIpUUOHWOnDq1xIw25LIS5nwOTe+zu06iEJrDR6u47n1cIrxaoC0F\n"
    "cXy2lr2BTxIcsZ5MG4ptAkEAtQ+mjpfxefpf6yx5owf4wxD1m+5oDDr+qTosvCeY\n"
    "l7fCFIMPMYVswrM6JvfnT3uuFO4aJGqAKFI97oirklLBRg==\n"
    "-----END RSA PRIVATE KEY-----\n";

static const char kRsa1Pkcs8Pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIICeAIBADANBgkqhkiG9w0BAQEFAASCAmIwggJeAgEAAoGBANcb9wpCJNBXfzm3\n"
    "3u4JVgJxZhiLW6Kca9JXteQ72089xKhF81skr3NlevfuvuV4vvXDf0ls01itmdFM\n"
    "PoOkXns2AS6Ky7H+rYutWyEgXO5BT/cRPGzsb1UPyVE+LjlyDqDM5mRA/Ky86Rqy\n"
    "deLpYr4L0DxwYPhhfRebCmxkttQ1AgMBAAECgYA1kdhO7LQAUpnzhM/21cpep2D2\n"
    "odX7RBsx8ffxU9rE/Cv6gBkfzJ4JDe+2yPUvboeX6szLO1fS0MDqt6Ml44xHi/14\n"
    "g7n6qtrL0k4mo7bqIUsSj6Xv9wNXNw/5Ohtic/OGqLNp/E11iENeOfj4GwNyg4DO\n"
    "Y1D/rk7AgY3C2f2/jQJBAO/mtuArrWW8C7MrGYaz3gz1I1emTRkkafOFoj85yOLf\n"
    "o937LAkLlZKRwm2bxsK5cPaSiPwZy8yAaHQqKozcWBcCQQDli1jDanJJlYa8b1on\n"
    "dm7801rz0XPGILys8VjJxaRAudcs1+Jwox8TPQBg+QJBPUCdKji290XwuUGFvJEW\n"
    "2hmTAkEAtnTOWahedKWUcGwzOdPK6if2/U6qDJk5S9EzGMsmEgbtZoMFdsusspDR\n"
    "QvPbM3Y+iAnizXoBGkP/LXp0ajWbeQJBANtAHEqbdAqA/i8ilRQ4dY6cOrXEjDbk\n"
    "shLmfA5N77O7TqIQmsNHq7jufVwivFqgLQVxfLaWvYFPEhyxnkwbim0CQQC1D6aO\n"
    "l/F5+l/rLHmjB/jDEPWb7mgMOv6pOiy8J5iXt8IUgw8xhWzCszom9+dPe64U7hok\n"
    "aoAoUj3uiKuSUsFG\n"
    "-----END PRIVATE KEY-----\n";

static void* LoadPemKey(const char* pem) {
    LibreSsl::Bio* bio = BIO_new_mem_buf_nid_postfix(pem, static_cast<int>(std::strlen(pem)));
    Require(bio != nullptr);
    void* key = PEM_read_bio_PrivateKey_nid_postfix(bio, nullptr, nullptr, nullptr);
    Require(BIO_free_nid_postfix(bio) == 1);
    Require(key != nullptr);
    return key;
}

static void TestUsePrivateKey() {
    constexpr std::uint64_t nullParameter = 0x14fff043;
    TestCtx ctx {};
    unsigned char original[sizeof(ctx)];
    std::memcpy(original, &ctx, sizeof(ctx));
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 0xfff, 101);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(nullptr, nullptr) == 0);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(Context(&ctx), nullptr) == 0);
    Require(std::memcmp(&ctx, original, sizeof(ctx)) == 0);
    Require(ERR_get_error_nid_postfix() == 0x08fff065);
    Require(ERR_get_error_nid_postfix() == nullParameter);
    Require(ERR_get_error_nid_postfix() == nullParameter);

    auto* const inaccessible = reinterpret_cast<LibreSslCtx*>(1);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(inaccessible, nullptr) == 0);
    Require(ERR_get_error_nid_postfix() == nullParameter);

    RequireThrows([] { SSL_CTX_use_PrivateKey_nid_postfix(nullptr, reinterpret_cast<void*>(1)); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(inaccessible, reinterpret_cast<void*>(1)); });
    Require(std::memcmp(&ctx, original, sizeof(ctx)) == 0);
    Require(ERR_get_error_nid_postfix() == 0);

    LibreSslCtx* realCtx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(realCtx != nullptr);
    void* rsa1 = LoadPemKey(kRsa1Pkcs1Pem);
    auto* rsa1Pkey = static_cast<TestPkey*>(rsa1);
    Require(rsa1Pkey->references == 1);

    void* noneKey = EVP_PKEY_new_nid_postfix();
    Require(noneKey != nullptr);
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, noneKey) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(20, 0xfff, 247)});
    EVP_PKEY_free_nid_postfix(noneKey);
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(realCtx, reinterpret_cast<void*>(1)); });

    TestPkey hmacKey {};
    hmacKey.type = 855;
    hmacKey.references = 1;
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, &hmacKey) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(20, 0xfff, 247)});

    ERR_clear_error_nid_postfix();
    auto* certStruct = static_cast<TestCertificate*>(realCtx->internal->cert);
    certStruct->valid = 1;
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, rsa1) == 1);
    RequireErrorSequence({});
    Require(rsa1Pkey->references == 2);
    Require(certStruct->key == &certStruct->keys[0] && certStruct->keys[0].privateKey == rsa1 && certStruct->valid == 0);

    LibreSslSsl* ssl = SSL_new_nid_postfix(realCtx);
    Require(ssl != nullptr && SSL_get_privatekey_nid_postfix(ssl) == rsa1 && rsa1Pkey->references == 3);
    SSL_free_nid_postfix(ssl);
    Require(rsa1Pkey->references == 2);

    void* rsa2 = LoadPemKey(kRsa1Pkcs1Pem);
    auto* rsa2Pkey = static_cast<TestPkey*>(rsa2);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, rsa2) == 1);
    Require(rsa1Pkey->references == 1 && rsa2Pkey->references == 2);
    Require(certStruct->key == &certStruct->keys[0] && certStruct->keys[0].privateKey == rsa2);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, rsa2) == 1);
    Require(rsa2Pkey->references == 2);

    TestPkey dsaKey {};
    dsaKey.type = 116;
    dsaKey.references = 1;
    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, &dsaKey) == 1);
    RequireErrorSequence({});
    Require(dsaKey.references == 2 && certStruct->key == &certStruct->keys[2] && certStruct->keys[2].privateKey == &dsaKey);

    TestPkey gostKey {};
    gostKey.type = 811;
    gostKey.references = 1;
    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, &gostKey) == 1);
    RequireErrorSequence({});
    Require(gostKey.references == 2 && certStruct->key == &certStruct->keys[6] && certStruct->keys[6].privateKey == &gostKey);

    ssl = SSL_new_nid_postfix(realCtx);
    Require(ssl != nullptr && SSL_get_privatekey_nid_postfix(ssl) == &gostKey);
    RequireErrorSequence({ErrorCode(20, 0xfff, 274)});
    Require(gostKey.references == 3);
    SSL_free_nid_postfix(ssl);
    Require(gostKey.references == 2);

    TestPkey gostCcKey {};
    gostCcKey.type = 851;
    gostCcKey.references = 1;
    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, &gostCcKey) == 1);
    RequireErrorSequence({});
    Require(gostKey.references == 1 && gostCcKey.references == 2);
    Require(certStruct->key == &certStruct->keys[6] && certStruct->keys[6].privateKey == &gostCcKey);

    TestPkey ecKey {};
    ecKey.type = 408;
    ecKey.references = 1;
    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_nid_postfix(realCtx, &ecKey) == 1);
    RequireErrorSequence({});
    Require(ecKey.references == 2 && rsa2Pkey->references == 2);
    Require(certStruct->key == &certStruct->keys[5] && certStruct->keys[5].privateKey == &ecKey);

    ssl = SSL_new_nid_postfix(realCtx);
    Require(ssl != nullptr && SSL_get_privatekey_nid_postfix(ssl) == &ecKey);
    Require(ecKey.references == 3 && rsa2Pkey->references == 3 && dsaKey.references == 3 && gostCcKey.references == 3);
    SSL_free_nid_postfix(ssl);
    Require(ecKey.references == 2 && rsa2Pkey->references == 2 && dsaKey.references == 2 && gostCcKey.references == 2);

    void* const savedCertPtr = realCtx->internal->cert;
    realCtx->internal->cert = reinterpret_cast<void*>(1);
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(realCtx, rsa2); });
    realCtx->internal->cert = savedCertPtr;

#ifdef _WIN32
    void* readOnlyPage = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(readOnlyPage != nullptr);
    *static_cast<int*>(readOnlyPage) = 6;
    DWORD oldProtect = 0;
    Require(VirtualProtect(readOnlyPage, 4096, PAGE_READONLY, &oldProtect) != 0);
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(realCtx, readOnlyPage); });
    VirtualFree(readOnlyPage, 0, MEM_RELEASE);
#else
    void* readOnlyPage = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(readOnlyPage != MAP_FAILED);
    *static_cast<int*>(readOnlyPage) = 6;
    Require(mprotect(readOnlyPage, 4096, PROT_READ) == 0);
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(realCtx, readOnlyPage); });
    munmap(readOnlyPage, 4096);
#endif
    Require(certStruct->keys[0].privateKey == rsa2 && rsa2Pkey->references == 2);

    int fakeX509 = 0;
    certStruct->keys[0].certificate = &fakeX509;
    RequireThrows([&] { SSL_CTX_use_PrivateKey_nid_postfix(realCtx, rsa2); });
    RequireThrows([&] { SSL_new_nid_postfix(realCtx); });
    certStruct->keys[0].certificate = nullptr;

    SSL_CTX_free_nid_postfix(realCtx);
    Require(rsa1Pkey->references == 1 && rsa2Pkey->references == 1 && ecKey.references == 1 && dsaKey.references == 1 &&
            gostCcKey.references == 1);
    EVP_PKEY_free_nid_postfix(rsa1);
    EVP_PKEY_free_nid_postfix(rsa2);

    LibreSslCtx* lazyCertCtx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(lazyCertCtx != nullptr);
    void* const oldCert = lazyCertCtx->internal->cert;
    lazyCertCtx->internal->cert = nullptr;
    void* rsa1Second = LoadPemKey(kRsa1Pkcs1Pem);
    Require(SSL_CTX_use_PrivateKey_nid_postfix(lazyCertCtx, rsa1Second) == 1);
    Require(lazyCertCtx->internal->cert != nullptr && lazyCertCtx->internal->cert != oldCert);
    auto* lazyCert = static_cast<TestCertificate*>(lazyCertCtx->internal->cert);
    Require(lazyCert->keys[0].privateKey == rsa1Second && static_cast<TestPkey*>(rsa1Second)->references == 2);
    SSL_CTX_free_nid_postfix(lazyCertCtx);
    Require(static_cast<TestPkey*>(rsa1Second)->references == 1);
    EVP_PKEY_free_nid_postfix(rsa1Second);
    free_nid_postfix(oldCert);
}

static void TestUsePrivateKeyAsn1() {
    LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(ctx != nullptr);

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(999, ctx, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(6, 0xfff, 156), ErrorCode(13, 0xfff, 163), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)) == 1);
    RequireErrorSequence({ErrorCode(8, 5, 101)});

    LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
    Require(ssl != nullptr);
    void* installed = SSL_get_privatekey_nid_postfix(ssl);
    Require(installed != nullptr && EVP_PKEY_id_nid_postfix(installed) == 6);
    LibreSslRsa* rsa = EVP_PKEY_get1_RSA_nid_postfix(installed);
    Require(rsa != nullptr && RSA_size_nid_postfix(rsa) == 128);
    RSA_free_nid_postfix(rsa);
    Require(static_cast<TestPkey*>(installed)->references == 2);
    SSL_free_nid_postfix(ssl);
    Require(static_cast<TestPkey*>(installed)->references == 1);

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(19, ctx, kRsa2Pkcs1Der, sizeof(kRsa2Pkcs1Der)) == 1);
    RequireErrorSequence({});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, kRsa1Pkcs8Der, sizeof(kRsa1Pkcs8Der)) == 1);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4)});

    const unsigned char badDer[] = {0x30, 0x03, 0x02, 0x01};
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, badDer, sizeof(badDer)) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, badDer, 0) == 0);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, badDer, -5) == 0);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, nullptr, 0) == 0);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    RequireThrows([&] { SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, nullptr, 10); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, ctx, reinterpret_cast<const unsigned char*>(1), 16); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_ASN1_nid_postfix(408, ctx, kEc1Der, sizeof(kEc1Der)); });
    RequireThrows([] { SSL_CTX_use_PrivateKey_ASN1_nid_postfix(6, nullptr, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)); });

    SSL_CTX_free_nid_postfix(ctx);
}

static void WriteBytesFile(const std::filesystem::path& path, const void* data, std::size_t size) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Require(out.is_open());
    if (size > 0) out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    Require(out.good());
}

static void TestUsePrivateKeyFile() {
    constexpr int SslFileTypePem = 1;
    constexpr int SslFileTypeAsn1 = 2;
#ifdef _WIN32
    const int pid = static_cast<int>(_getpid());
#else
    const int pid = static_cast<int>(::getpid());
#endif
    const auto dir = std::filesystem::temp_directory_path() / ("anyps5-libressl-keyfile-" + std::to_string(pid));
    const std::string alias = "/anyps5-libressl-keyfile-" + std::to_string(pid);
    struct TempDirGuard {
        std::filesystem::path dir;
        std::string alias;
        bool registered = false;
        ~TempDirGuard() {
            if (registered) RemovePathAlias_nid_no_patch(alias.c_str());
            std::error_code ignored;
            std::filesystem::remove_all(dir, ignored);
        }
    } tempGuard{dir, alias, false};
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    Require(std::filesystem::create_directories(dir));
    AddPathAlias_nid_no_patch(alias.c_str(), dir.string().c_str());
    tempGuard.registered = true;

    const auto makeGuest = [&](const char* name, const void* data, std::size_t size) {
        const auto hostPath = dir / name;
        WriteBytesFile(hostPath, data, size);
        return alias + "/" + name;
    };

    const std::string rsa1Pkcs1Pem = makeGuest("rsa1_pkcs1.pem", kRsa1Pkcs1Pem, std::strlen(kRsa1Pkcs1Pem));
    const std::string rsa1Pkcs8Pem = makeGuest("rsa1_pkcs8.pem", kRsa1Pkcs8Pem, std::strlen(kRsa1Pkcs8Pem));
    const std::string rsa1Pkcs1Der = makeGuest("rsa1_pkcs1.der", kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der));
    const std::string rsa1Pkcs8Der = makeGuest("rsa1_pkcs8.der", kRsa1Pkcs8Der, sizeof(kRsa1Pkcs8Der));
    const std::string ec1Der = makeGuest("ec1.der", kEc1Der, sizeof(kEc1Der));
    const std::string missingFile = alias + "/missing.pem";
    const std::string emptyFile = makeGuest("empty.bin", "", 0);
    const std::string oneByteFile = makeGuest("one.bin", "\x30", 1);
    const std::string threeByteFile = makeGuest("three.bin", "\x30\x82\x01", 3);
    const std::string fourByteBadDer = makeGuest("bad.bin", "\x30\x03\x02\x01", 4);
    const unsigned char intMaxEofDer[] = {0x30, 0x84, 0x7f, 0xff, 0xff, 0xfa, 0x00, 0x00};
    const std::string intMaxEofFile = makeGuest("intmax_eof.der", intMaxEofDer, sizeof(intMaxEofDer));
    const unsigned char overIntMaxDer[] = {0x30, 0x84, 0x80, 0x00, 0x00, 0x00};
    const std::string overIntMaxFile = makeGuest("over_intmax.der", overIntMaxDer, sizeof(overIntMaxDer));
    const unsigned char threeElem[] = {0x30, 0x09, 0x02, 0x01, 0x00, 0x02, 0x01, 0x01, 0x02, 0x01, 0x02};
    const std::string threeElemFile = makeGuest("three_elem.der", threeElem, sizeof(threeElem));
    const unsigned char badNullThreeElem[] = {0x30, 0x09, 0x05, 0x01, 0x00, 0x02, 0x01, 0x01, 0x02, 0x01, 0x02};
    const std::string badNullThreeElemFile = makeGuest("bad_null_three_elem.der", badNullThreeElem, sizeof(badNullThreeElem));
    const unsigned char innerIndefDer[] = {0x30, 0x08, 0x30, 0x80, 0x02, 0x01, 0x00, 0x02, 0x01, 0x01};
    const std::string innerIndefFile = makeGuest("inner_indef.der", innerIndefDer, sizeof(innerIndefDer));
    const unsigned char outerIndefDer[] = {0x30, 0x80, 0x02, 0x01, 0x00, 0x00, 0x00};
    const std::string outerIndefFile = makeGuest("outer_indef.der", outerIndefDer, sizeof(outerIndefDer));
    const unsigned char sixElemDer[] = {0x30, 0x12, 0x02, 0x01, 0x00, 0x02, 0x01, 0x01, 0x02, 0x01,
                                        0x02, 0x02, 0x01, 0x03, 0x02, 0x01, 0x04, 0x02, 0x01, 0x05};
    const std::string sixElemFile = makeGuest("six_elem.der", sixElemDer, sizeof(sixElemDer));
    const char certPem[] = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
    const std::string certPemFile = makeGuest("cert.pem", certPem, std::strlen(certPem));

    LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(ctx != nullptr);

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, missingFile.c_str(), SslFileTypePem) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(2, 0xfff, 2), ErrorCode(32, 0xfff, 2), ErrorCode(20, 0xfff, 2)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs1Pem.c_str(), 99) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(20, 0xfff, 124)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs1Pem.c_str(), SslFileTypePem) == 1);
    RequireErrorSequence({ErrorCode(8, 5, 101)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs8Pem.c_str(), SslFileTypePem) == 1);
    RequireErrorSequence({});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, certPemFile.c_str(), SslFileTypePem) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(9, 0xfff, 108), ErrorCode(20, 0xfff, 9)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, emptyFile.c_str(), SslFileTypePem) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(9, 0xfff, 108), ErrorCode(20, 0xfff, 9)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs1Der.c_str(), SslFileTypeAsn1) == 1);
    RequireErrorSequence({});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs8Der.c_str(), SslFileTypeAsn1) == 1);
    RequireErrorSequence({});
    LibreSslSsl* installedFromFile = SSL_new_nid_postfix(ctx);
    Require(installedFromFile != nullptr);
    void* filePkey = SSL_get_privatekey_nid_postfix(installedFromFile);
    Require(filePkey != nullptr && EVP_PKEY_id_nid_postfix(filePkey) == 6);
    Require(static_cast<TestPkey*>(filePkey)->references == 2);
    SSL_free_nid_postfix(installedFromFile);
    Require(static_cast<TestPkey*>(filePkey)->references == 1);

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, emptyFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 123), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, oneByteFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 123), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, threeByteFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 123), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, fourByteBadDer.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 142), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, threeElemFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 167), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, rsa1Pkcs1Pem.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, intMaxEofFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 142), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, overIntMaxFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(13, 0xfff, 155), ErrorCode(20, 0xfff, 13)});

    ERR_clear_error_nid_postfix();
    Require(SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, badNullThreeElemFile.c_str(), SslFileTypeAsn1) == 0);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4), ErrorCode(20, 0xfff, 13)});

    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, innerIndefFile.c_str(), SslFileTypeAsn1); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, outerIndefFile.c_str(), SslFileTypeAsn1); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, sixElemFile.c_str(), SslFileTypeAsn1); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(ctx, ec1Der.c_str(), SslFileTypeAsn1); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(nullptr, rsa1Pkcs1Pem.c_str(), SslFileTypePem); });
    RequireThrows([&] { SSL_CTX_use_PrivateKey_file_nid_postfix(nullptr, rsa1Pkcs1Der.c_str(), SslFileTypeAsn1); });

    SSL_CTX_free_nid_postfix(ctx);
}

static void TestSslUsePrivateKeyAsn1() {
    LibreSslCtx* clientCtx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    LibreSslCtx* serverCtx = SSL_CTX_new_nid_postfix(SSLv23_server_method_nid_postfix());
    LibreSslSsl* clientSsl = SSL_new_nid_postfix(clientCtx);
    LibreSslSsl* serverSsl = SSL_new_nid_postfix(serverCtx);
    Require(clientSsl != nullptr && serverSsl != nullptr);

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(0, clientSsl, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(6, 0xfff, 156), ErrorCode(13, 0xfff, 163), ErrorCode(20, 78, 13)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(0, serverSsl, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(6, 0xfff, 156), ErrorCode(13, 0xfff, 163), ErrorCode(20, 80, 13)});

    const unsigned char badDer[] = {0x30, 0x03, 0x02, 0x01};
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(6, clientSsl, badDer, sizeof(badDer)) == 0);
    RequireErrorSequence({ErrorCode(8, 5, 101), ErrorCode(4, 0xfff, 4), ErrorCode(20, 78, 13)});

    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 5, 101);
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(6, clientSsl, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)) == 1);
    RequireErrorSequence({ErrorCode(8, 5, 101)});
    void* sslPkey = SSL_get_privatekey_nid_postfix(clientSsl);
    Require(sslPkey != nullptr && EVP_PKEY_id_nid_postfix(sslPkey) == 6);
    Require(static_cast<TestPkey*>(sslPkey)->references == 1);

    LibreSslSsl* freshFromCtx = SSL_new_nid_postfix(clientCtx);
    Require(SSL_get_privatekey_nid_postfix(freshFromCtx) == nullptr);
    SSL_free_nid_postfix(freshFromCtx);

    ERR_clear_error_nid_postfix();
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(6, clientSsl, kRsa1Pkcs8Der, sizeof(kRsa1Pkcs8Der)) == 1);
    RequireErrorSequence({ErrorCode(4, 0xfff, 4)});
    Require(SSL_get_privatekey_nid_postfix(clientSsl) != nullptr);

    void* const prevCert = clientSsl->cert;
    clientSsl->cert = nullptr;
    Require(SSL_use_PrivateKey_ASN1_nid_postfix(6, clientSsl, kRsa2Pkcs1Der, sizeof(kRsa2Pkcs1Der)) == 1);
    Require(clientSsl->cert != nullptr && clientSsl->cert != prevCert && SSL_get_privatekey_nid_postfix(clientSsl) != nullptr);
    void* const newCert = clientSsl->cert;
    clientSsl->cert = prevCert;
    SSL_free_nid_postfix(clientSsl);
    clientSsl = SSL_new_nid_postfix(clientCtx);
    void* const swapped = clientSsl->cert;
    clientSsl->cert = newCert;
    SSL_free_nid_postfix(clientSsl);
    free_nid_postfix(swapped);

    auto* const savedServerInternal = serverSsl->internal;
    serverSsl->internal = nullptr;
    RequireThrows([&] { SSL_use_PrivateKey_ASN1_nid_postfix(6, serverSsl, badDer, sizeof(badDer)); });
    serverSsl->internal = savedServerInternal;

    RequireThrows([&] { SSL_use_PrivateKey_ASN1_nid_postfix(6, serverSsl, reinterpret_cast<const unsigned char*>(1), 16); });
    RequireThrows([&] { SSL_use_PrivateKey_ASN1_nid_postfix(408, serverSsl, kEc1Der, sizeof(kEc1Der)); });
    RequireThrows([] { SSL_use_PrivateKey_ASN1_nid_postfix(0, nullptr, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)); });
    RequireThrows([] { SSL_use_PrivateKey_ASN1_nid_postfix(0, reinterpret_cast<LibreSslSsl*>(1), kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)); });
    RequireThrows([] { SSL_use_PrivateKey_ASN1_nid_postfix(6, nullptr, kRsa1Pkcs1Der, sizeof(kRsa1Pkcs1Der)); });

    SSL_free_nid_postfix(serverSsl);
    SSL_CTX_free_nid_postfix(serverCtx);
    SSL_CTX_free_nid_postfix(clientCtx);
}

static void TestSetExData() {
    TestCtxInternal internal {};
    TestCtx ctx {};
    int first = 1;
    int second = 2;
    RequireThrows([] { SSL_CTX_set_ex_data_nid_postfix(nullptr, 0, nullptr); });
    RequireThrows([&] { SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), 0, nullptr); });
    ctx.internal = &internal;
    Require(SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), 6, &first) == 1);
    Require(internal.exData && internal.exData->num == 7 && internal.exData->numAlloc == 8);
    Require(internal.exData->data[0] == nullptr && internal.exData->data[5] == nullptr);
    Require(internal.exData->data[6] == reinterpret_cast<char*>(&first));
    Require(SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), 6, &second) == 1);
    Require(internal.exData->data[6] == reinterpret_cast<char*>(&second));
    Require(SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), -1, nullptr) == 1);
    Require(internal.exData->num == 7 && internal.exData->data[6] == reinterpret_cast<char*>(&second));
    Require(internal.quietShutdown == 0);
    for (unsigned char byte : internal.beforeExData) Require(byte == 0);
    for (unsigned char byte : internal.beforeQuietShutdown) Require(byte == 0);
    for (unsigned char byte : internal.rest) Require(byte == 0);
    free_nid_postfix(internal.exData->data);
    free_nid_postfix(internal.exData);

    char* entries[4] {};
    LibreSslStack stack {2, entries, 1, 4, nullptr};
    entries[0] = reinterpret_cast<char*>(&first);
    internal.exData = &stack;
    Require(SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), 1, &second) == 1);
    Require(stack.num == 2 && entries[0] == reinterpret_cast<char*>(&first) && entries[1] == reinterpret_cast<char*>(&second));
    Require(stack.sorted == 1);
    Require(SSL_CTX_set_ex_data_nid_postfix(Context(&ctx), 2, nullptr) == 1);
    Require(stack.num == 3 && stack.sorted == 0 && entries[2] == nullptr);
    Require(internal.quietShutdown == 0);
}

static void TestGetExData() {
    int first = 1;
    int second = 2;
    char* slots[] = {reinterpret_cast<char*>(&first), reinterpret_cast<char*>(&second)};
    LibreSslStack stack {2, slots, 0, 2, nullptr};
    TestCtxInternal internal {};
    TestCtx ctx {};
    RequireThrows([] { SSL_CTX_get_ex_data_nid_postfix(nullptr, 0); });
    RequireThrows([&] { SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 0); });
    ctx.internal = &internal;
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 0) == nullptr);
    internal.exData = &stack;
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 0) == &first);
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 1) == &second);
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 2) == nullptr);
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), INT_MIN) == nullptr);
    internal.quietShutdown = 7;
    Require(SSL_CTX_get_ex_data_nid_postfix(Context(&ctx), 0) == &first);
}

int main() {
    void* heap[10] {};
    ApplicationHeapRegister_nid_no_patch(heap);
    TestUseCertificateNull();
    TestUseCertificateNonNull();
    TestGetVerifyMode();
    TestGetCertStore();
    TestSetCertStore();
    TestLoadVerifyLocations();
    TestSetQuietShutdown();
    TestSetPasswordCallback();
    TestSetPasswordUserdata();
    TestUsePrivateKey();
    TestUsePrivateKeyAsn1();
    TestUsePrivateKeyFile();
    TestSslUsePrivateKeyAsn1();
    TestSetExData();
    TestGetExData();
    return 0;
}

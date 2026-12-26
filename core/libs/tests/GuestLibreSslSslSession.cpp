#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>

struct TestCertKey {
    void* x509;
    void* privatekey;
    const void* digest;
};

struct TestCert {
    TestCertKey* key;
    TestCertKey pkeys[8];
    unsigned char rest[56];
};

struct TestSession {
    unsigned char beforeCipher[168];
    const void* cipher;
    unsigned char rest[56];
};

struct TestSsl {
    unsigned char beforeCert[80];
    TestCert* cert;
    unsigned char beforeSession[40];
    TestSession* session;
    unsigned char rest[96];
};

static_assert(sizeof(TestCertKey) == 24 && sizeof(TestCert) == 256);
static_assert(sizeof(TestSession) == 232 && offsetof(TestSession, cipher) == 168);
static_assert(sizeof(TestSsl) == 232 && offsetof(TestSsl, cert) == 80 && offsetof(TestSsl, session) == 128);

static const LibreSslSsl* Connection(const TestSsl* ssl) {
    return reinterpret_cast<const LibreSslSsl*>(ssl);
}

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL session check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> static void RequireFault(TAction action, const char* function, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.starts_with(function) && message.find("faults on") != std::string::npos, location);
        return;
    }
    Require(false, location);
}

static void TestGetSession() {
    TestSession session {};
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_session_nid_postfix(nullptr); }, "SSL_get_session_nid_postfix");
    Require(SSL_get_session_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    ssl.session = &session;
    Require(reinterpret_cast<TestSession*>(SSL_get_session_nid_postfix(Connection(&ssl))) == &session);
}

static void TestCurrentCipher() {
    int cipher = 0;
    TestSession session {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_current_cipher_nid_postfix(nullptr); }, "SSL_get_current_cipher_nid_postfix");
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.session = &session;
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == nullptr);
    session.cipher = &cipher;
    Require(SSL_get_current_cipher_nid_postfix(Connection(&ssl)) == &cipher);
}

static void TestGetCertificate() {
    int x509 = 0;
    int other = 0;
    int key = 0;
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_certificate_nid_postfix(nullptr); }, "SSL_get_certificate_nid_postfix");
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    RequireFault([&] { SSL_get_certificate_nid_postfix(Connection(&ssl)); }, "SSL_get_certificate_nid_postfix");
    cert.pkeys[0].x509 = &other;
    cert.pkeys[2].x509 = &x509;
    cert.pkeys[2].privatekey = &key;
    cert.key = &cert.pkeys[1];
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == nullptr);
    cert.key = &cert.pkeys[2];
    Require(SSL_get_certificate_nid_postfix(Connection(&ssl)) == &x509);
}

static void TestGetPrivateKey() {
    int x509 = 0;
    int key = 0;
    int other = 0;
    TestCert cert {};
    TestSsl ssl {};
    RequireFault([] { SSL_get_privatekey_nid_postfix(nullptr); }, "SSL_get_privatekey_nid_postfix");
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == nullptr);
    ssl.cert = &cert;
    RequireFault([&] { SSL_get_privatekey_nid_postfix(Connection(&ssl)); }, "SSL_get_privatekey_nid_postfix");
    cert.pkeys[0].privatekey = &other;
    cert.pkeys[3].x509 = &x509;
    cert.pkeys[3].privatekey = &key;
    cert.key = &cert.pkeys[1];
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == nullptr);
    cert.key = &cert.pkeys[3];
    Require(SSL_get_privatekey_nid_postfix(Connection(&ssl)) == &key);
}

int main() {
    TestGetSession();
    TestCurrentCipher();
    TestGetCertificate();
    TestGetPrivateKey();
    return 0;
}

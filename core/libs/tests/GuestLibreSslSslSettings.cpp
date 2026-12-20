#include "prx/libSceLibreSsl/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

struct TestSslInternal {
    unsigned char beforeOptions[8];
    std::uint64_t options;
    std::uint64_t mode;
    unsigned char beforeHandshakeFunc[32];
    void* handshakeFunc;
    void* msgCallback;
    void* msgCallbackArg;
    unsigned char beforeVerifyCallback[8];
    void* verifyCallback;
    unsigned char beforeTlsextDebugArg[16];
    void* tlsextDebugArg;
    unsigned char beforeShutdown[48];
    int shutdown;
    unsigned char beforeReadAhead[40];
    int readAhead;
    int hit;
    unsigned char beforeAeadReadCtx[20];
    void* aeadReadCtx;
    void* aeadWriteCtx;
    void* encWriteCtx;
    void* writeHash;
    unsigned char beforeMaxCertList[24];
    std::int64_t maxCertList;
    unsigned char beforeState[108];
    int state;
    int rstate;
    unsigned char rest[12];
};

struct TestSsl3Internal {
    unsigned char beforeTotalRenegotiations[336];
    int totalRenegotiations;
    int numRenegotiations;
    unsigned char beforeSendConnectionBinding[668];
    int sendConnectionBinding;
    unsigned char beforeAlpnSelected[8];
    const unsigned char* alpnSelected;
    unsigned int alpnSelectedLength;
    unsigned char rest[4];
};

struct TestSsl3 {
    std::int64_t flags;
    unsigned char beforeInternal[128];
    TestSsl3Internal* internal;
};

struct TestDtls1Internal {
    unsigned char beforeMtu[636];
    std::uint32_t mtu;
    unsigned char rest[4];
};

struct TestDtls1 {
    unsigned char beforeInternal[32];
    TestDtls1Internal* internal;
};

struct TestMethodInternal {
    int version;
    unsigned char beforeAccept[28];
    void* accept;
    void* connect;
    unsigned char rest[112];
};

struct TestMethod {
    unsigned char beforeInternal[40];
    TestMethodInternal* internal;
};

struct TestSsl {
    int version;
    unsigned char beforeMethod[4];
    TestMethod* method;
    unsigned char beforeServer[24];
    int server;
    unsigned char beforeS3[4];
    TestSsl3* s3;
    TestDtls1* d1;
    unsigned char beforeVerifyMode[72];
    int verifyMode;
    unsigned char beforeClientVersion[32];
    int clientVersion;
    unsigned int maxSendFragment;
    unsigned char beforeTlsextHostname[4];
    char* tlsextHostname;
    unsigned char beforeEncReadCtx[16];
    void* encReadCtx;
    void* readHash;
    TestSslInternal* internal;
};

static_assert(sizeof(TestSslInternal) == 432 && offsetof(TestSslInternal, options) == 8 && offsetof(TestSslInternal, mode) == 16);
static_assert(offsetof(TestSslInternal, handshakeFunc) == 56 && offsetof(TestSslInternal, msgCallback) == 64 && offsetof(TestSslInternal, msgCallbackArg) == 72);
static_assert(offsetof(TestSslInternal, verifyCallback) == 88 && offsetof(TestSslInternal, shutdown) == 168 && offsetof(TestSslInternal, readAhead) == 212);
static_assert(offsetof(TestSslInternal, aeadReadCtx) == 240 && offsetof(TestSslInternal, aeadWriteCtx) == 248 && offsetof(TestSslInternal, encWriteCtx) == 256);
static_assert(offsetof(TestSslInternal, writeHash) == 264 && offsetof(TestSslInternal, maxCertList) == 296);
static_assert(offsetof(TestSslInternal, state) == 412 && offsetof(TestSslInternal, rstate) == 416);
static_assert(sizeof(TestSsl3Internal) == 1040 && offsetof(TestSsl3Internal, sendConnectionBinding) == 1012);
static_assert(offsetof(TestSsl3Internal, totalRenegotiations) == 336 && offsetof(TestSsl3Internal, numRenegotiations) == 340);
static_assert(offsetof(TestSsl3, internal) == 136 && offsetof(TestSslInternal, hit) == 216 && offsetof(TestSslInternal, tlsextDebugArg) == 112);
static_assert(offsetof(TestSsl3Internal, alpnSelected) == 1024 && offsetof(TestSsl3Internal, alpnSelectedLength) == 1032);
static_assert(sizeof(TestSsl3) == 144 && sizeof(TestDtls1) == 40 && offsetof(TestDtls1Internal, mtu) == 636);
static_assert(sizeof(TestMethodInternal) == 160 && offsetof(TestMethodInternal, accept) == 32 && offsetof(TestMethodInternal, connect) == 40);
static_assert(sizeof(TestMethod) == 48 && sizeof(TestSsl) == 232 && offsetof(TestSsl, method) == 8 && offsetof(TestSsl, server) == 40);
static_assert(offsetof(TestSsl, s3) == 48 && offsetof(TestSsl, d1) == 56 && offsetof(TestSsl, verifyMode) == 136);
static_assert(offsetof(TestSsl, clientVersion) == 172 && offsetof(TestSsl, maxSendFragment) == 176 && offsetof(TestSsl, tlsextHostname) == 184);
static_assert(offsetof(TestSsl, encReadCtx) == 208 && offsetof(TestSsl, readHash) == 216 && offsetof(TestSsl, internal) == 224);

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL settings check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> static void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::exception&) { return; }
    Require(false, location);
}

template<typename T> static void Fill(T& value, unsigned char seed) {
    auto* bytes = reinterpret_cast<unsigned char*>(&value);
    for (std::size_t index = 0; index < sizeof(T); ++index) bytes[index] = static_cast<unsigned char>(seed + index);
}

template<typename T> static bool Same(const T& left, const T& right) {
    return std::memcmp(&left, &right, sizeof(T)) == 0;
}

struct Connection {
    TestSsl ssl;
    TestSslInternal internal;

    Connection() {
        Fill(ssl, 0x10);
        Fill(internal, 0x40);
        ssl.method = nullptr;
        ssl.s3 = nullptr;
        ssl.d1 = nullptr;
        ssl.encReadCtx = nullptr;
        ssl.readHash = nullptr;
        ssl.internal = &internal;
        internal.aeadReadCtx = nullptr;
        internal.aeadWriteCtx = nullptr;
        internal.encWriteCtx = nullptr;
        internal.writeHash = nullptr;
    }

    LibreSslSsl* Ssl() {
        return reinterpret_cast<LibreSslSsl*>(&ssl);
    }
};

static std::int64_t Control(Connection& connection, int command, std::int64_t argument, void* pointer = nullptr) {
    return SSL_ctrl_nid_postfix(connection.Ssl(), command, argument, pointer);
}

static void TestSetVerify() {
    int first = 0;
    int second = 0;
    Connection connection;
    Connection expected = connection;
    RequireThrows([&] { SSL_set_verify_nid_postfix(nullptr, 1, &first); });
    SSL_set_verify_nid_postfix(connection.Ssl(), 3, &first);
    expected.ssl.verifyMode = 3;
    expected.internal.verifyCallback = &first;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    SSL_set_verify_nid_postfix(connection.Ssl(), -1, nullptr);
    expected.ssl.verifyMode = -1;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    SSL_set_verify_nid_postfix(connection.Ssl(), 1, &second);
    expected.ssl.verifyMode = 1;
    expected.internal.verifyCallback = &second;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    connection.ssl.internal = nullptr;
    SSL_set_verify_nid_postfix(connection.Ssl(), 2, nullptr);
    Require(connection.ssl.verifyMode == 2);
    RequireThrows([&] { SSL_set_verify_nid_postfix(connection.Ssl(), 5, &first); });
    Require(connection.ssl.verifyMode == 2);
}

static void TestGetAlpnSelected() {
    static const unsigned char protocol[] = "h2";
    TestSsl3Internal stateInternal {};
    TestSsl3 state {};
    Connection connection;
    const Connection expected = connection;
    const unsigned char* data = reinterpret_cast<const unsigned char*>(1);
    unsigned int length = 77;
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(nullptr, &data, &length); });
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), nullptr, &length); });
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, nullptr); });
    SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, &length);
    Require(data == nullptr && length == 0);
    connection.ssl.s3 = &state;
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, &length); });
    state.internal = &stateInternal;
    Fill(stateInternal, 0x70);
    stateInternal.alpnSelected = protocol;
    stateInternal.alpnSelectedLength = 2;
    data = nullptr;
    SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, &length);
    Require(data == protocol && length == 2);
    data = nullptr;
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, reinterpret_cast<unsigned int*>(std::uintptr_t{0x10})); });
    Require(data == nullptr);
    length = 77;
    RequireThrows([&] { SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), reinterpret_cast<const unsigned char**>(std::uintptr_t{0x10}), &length); });
    Require(length == 77);
    stateInternal.alpnSelected = nullptr;
    stateInternal.alpnSelectedLength = 0;
    SSL_get0_alpn_selected_nid_postfix(connection.Ssl(), &data, &length);
    Require(data == nullptr && length == 0);
    connection.ssl.s3 = nullptr;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
}

static void TestSetConnectState() {
    int accept = 0;
    int connect = 0;
    TestMethodInternal methodInternal {};
    TestMethod method {};
    Fill(methodInternal, 0x30);
    methodInternal.accept = &accept;
    methodInternal.connect = &connect;
    method.internal = &methodInternal;
    Connection connection;
    connection.ssl.method = &method;
    connection.ssl.server = 1;
    connection.internal.shutdown = 3;
    connection.internal.state = 0x1234;
    Connection expected = connection;
    RequireThrows([] { SSL_set_connect_state_nid_postfix(nullptr); });
    SSL_set_connect_state_nid_postfix(connection.Ssl());
    expected.ssl.server = 0;
    expected.internal.shutdown = 0;
    expected.internal.state = 0x5000;
    expected.internal.handshakeFunc = &connect;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    methodInternal.connect = nullptr;
    connection.internal.handshakeFunc = &accept;
    SSL_set_connect_state_nid_postfix(connection.Ssl());
    Require(connection.internal.handshakeFunc == nullptr);
    connection.ssl.server = 1;
    method.internal = nullptr;
    RequireThrows([&] { SSL_set_connect_state_nid_postfix(connection.Ssl()); });
    connection.ssl.method = nullptr;
    RequireThrows([&] { SSL_set_connect_state_nid_postfix(connection.Ssl()); });
    connection.ssl.method = &method;
    method.internal = &methodInternal;
    connection.ssl.internal = nullptr;
    RequireThrows([&] { SSL_set_connect_state_nid_postfix(connection.Ssl()); });
    Require(connection.ssl.server == 1);
}

static void TestSetAcceptState() {
    int accept = 0;
    int connect = 0;
    TestMethodInternal methodInternal {};
    TestMethod method {};
    Fill(methodInternal, 0x30);
    methodInternal.accept = &accept;
    methodInternal.connect = &connect;
    method.internal = &methodInternal;
    Connection connection;
    connection.ssl.method = &method;
    connection.ssl.server = 0;
    connection.internal.shutdown = 3;
    connection.internal.state = 0x1234;
    Connection expected = connection;
    RequireThrows([] { SSL_set_accept_state_nid_postfix(nullptr); });
    SSL_set_accept_state_nid_postfix(connection.Ssl());
    expected.ssl.server = 1;
    expected.internal.shutdown = 0;
    expected.internal.state = 0x6000;
    expected.internal.handshakeFunc = &accept;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    methodInternal.accept = nullptr;
    connection.internal.handshakeFunc = &connect;
    SSL_set_accept_state_nid_postfix(connection.Ssl());
    Require(connection.internal.handshakeFunc == nullptr);
    connection.ssl.server = 0;
    method.internal = nullptr;
    RequireThrows([&] { SSL_set_accept_state_nid_postfix(connection.Ssl()); });
    connection.ssl.method = nullptr;
    RequireThrows([&] { SSL_set_accept_state_nid_postfix(connection.Ssl()); });
    connection.ssl.method = &method;
    method.internal = &methodInternal;
    connection.ssl.internal = nullptr;
    RequireThrows([&] { SSL_set_accept_state_nid_postfix(connection.Ssl()); });
    Require(connection.ssl.server == 0);
}

static void TestControlReadAhead() {
    Connection connection;
    Connection expected = connection;
    RequireThrows([] { SSL_ctrl_nid_postfix(nullptr, 40, 0, nullptr); });
    connection.internal.readAhead = -1;
    expected.internal.readAhead = -1;
    Require(Control(connection, 40, 5) == -1);
    Require(Control(connection, 41, INT64_C(0x123456789ABCDEF0)) == -1);
    expected.internal.readAhead = static_cast<int>(0x9ABCDEF0u);
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    Require(Control(connection, 40, 0) == INT64_C(-1698898192));
    Require(Control(connection, 41, 1) == INT64_C(-1698898192));
    Require(Control(connection, 40, 0) == 1);
    connection.ssl.internal = nullptr;
    RequireThrows([&] { Control(connection, 40, 0); });
    RequireThrows([&] { Control(connection, 41, 0); });
}

static void TestControlMessageCallbackArgument() {
    int argument = 0;
    Connection connection;
    Connection expected = connection;
    Require(Control(connection, 16, 9, &argument) == 1);
    expected.internal.msgCallbackArg = &argument;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    Require(Control(connection, 16, 0, nullptr) == 1);
    Require(connection.internal.msgCallbackArg == nullptr);
    connection.ssl.internal = nullptr;
    RequireThrows([&] { Control(connection, 16, 0, &argument); });
}

static void TestControlOptionsAndMode() {
    Connection connection;
    connection.internal.options = 0x4;
    connection.internal.mode = 0;
    Connection expected = connection;
    Require(Control(connection, 32, 0x10) == 0x14);
    Require(Control(connection, 32, INT64_C(0x100000000)) == INT64_C(0x100000014));
    Require(Control(connection, 77, 0x4) == INT64_C(0x100000010));
    Require(Control(connection, 32, 0) == INT64_C(0x100000010));
    Require(Control(connection, 32, -1) == -1);
    Require(Control(connection, 77, -1) == 0);
    Require(Control(connection, 33, 0x2) == 0x2);
    Require(Control(connection, 33, INT64_C(0x800000000)) == INT64_C(0x800000002));
    Require(Control(connection, 78, 0x2) == INT64_C(0x800000000));
    Require(Control(connection, 78, -1) == 0);
    Require(Control(connection, 33, 0x5) == 0x5);
    expected.internal.options = 0;
    expected.internal.mode = 0x5;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    connection.ssl.internal = nullptr;
    RequireThrows([&] { Control(connection, 32, 1); });
    RequireThrows([&] { Control(connection, 77, 1); });
    RequireThrows([&] { Control(connection, 33, 1); });
    RequireThrows([&] { Control(connection, 78, 1); });
}

static void TestControlMaxCertList() {
    Connection connection;
    connection.internal.maxCertList = 102400;
    Connection expected = connection;
    Require(Control(connection, 50, 7) == 102400);
    Require(Control(connection, 51, INT64_C(0x123456789)) == 102400);
    Require(Control(connection, 50, 0) == INT64_C(0x123456789));
    Require(Control(connection, 51, -5) == INT64_C(0x123456789));
    expected.internal.maxCertList = -5;
    Require(Same(connection.ssl, expected.ssl) && Same(connection.internal, expected.internal));
    connection.ssl.internal = nullptr;
    RequireThrows([&] { Control(connection, 50, 0); });
    RequireThrows([&] { Control(connection, 51, 0); });
}

static void TestControlMtu() {
    TestMethodInternal methodInternal {};
    TestMethod method {};
    TestDtls1Internal dtlsInternal {};
    TestDtls1 dtls {};
    Fill(dtlsInternal, 0x50);
    method.internal = &methodInternal;
    methodInternal.version = 0x0303;
    Connection connection;
    connection.ssl.internal = nullptr;
    Connection expected = connection;
    Require(Control(connection, 17, 227) == 0);
    Require(Control(connection, 17, -1) == 0);
    Require(Control(connection, 17, INT64_MIN) == 0);
    Require(SSL_ctrl_nid_postfix(nullptr, 17, 227, nullptr) == 0);
    Require(SSL_ctrl_nid_postfix(nullptr, 17, -1, nullptr) == 0);
    RequireThrows([] { SSL_ctrl_nid_postfix(nullptr, 17, 228, nullptr); });
    RequireThrows([&] { Control(connection, 17, 228); });
    connection.ssl.method = &method;
    expected.ssl.method = &method;
    Require(Control(connection, 17, 228) == 0);
    Require(Control(connection, 17, 1500) == 0);
    Require(Same(connection.ssl, expected.ssl));
    methodInternal.version = 0xFEFF;
    RequireThrows([&] { Control(connection, 17, 1500); });
    connection.ssl.d1 = &dtls;
    RequireThrows([&] { Control(connection, 17, 1500); });
    dtls.internal = &dtlsInternal;
    TestDtls1Internal dtlsExpected = dtlsInternal;
    Require(Control(connection, 17, 227) == 0);
    Require(Same(dtlsInternal, dtlsExpected));
    Require(Control(connection, 17, 228) == 228);
    dtlsExpected.mtu = 228;
    Require(Same(dtlsInternal, dtlsExpected));
    Require(Control(connection, 17, INT64_C(0x100000500)) == INT64_C(0x100000500));
    dtlsExpected.mtu = 0x500;
    Require(Same(dtlsInternal, dtlsExpected));
    method.internal = nullptr;
    RequireThrows([&] { Control(connection, 17, 1500); });
}

static void TestControlMaxSendFragment() {
    Connection connection;
    connection.ssl.internal = nullptr;
    connection.ssl.maxSendFragment = 16384;
    Connection expected = connection;
    for (std::int64_t argument : {INT64_C(511), INT64_C(16385), INT64_C(0), INT64_C(-1), INT64_C(0x100000200), INT64_C(1) << 60}) {
        Require(Control(connection, 52, argument) == 0);
        Require(Same(connection.ssl, expected.ssl));
    }
    Require(SSL_ctrl_nid_postfix(nullptr, 52, 511, nullptr) == 0);
    Require(SSL_ctrl_nid_postfix(nullptr, 52, 16385, nullptr) == 0);
    RequireThrows([] { SSL_ctrl_nid_postfix(nullptr, 52, 512, nullptr); });
    Require(Control(connection, 52, 512) == 1);
    expected.ssl.maxSendFragment = 512;
    Require(Same(connection.ssl, expected.ssl));
    Require(Control(connection, 52, 16384) == 1);
    expected.ssl.maxSendFragment = 16384;
    Require(Same(connection.ssl, expected.ssl));
    Require(Control(connection, 52, 4096) == 1);
    expected.ssl.maxSendFragment = 4096;
    Require(Same(connection.ssl, expected.ssl));
}

static void TestControlRenegotiationInfoSupport() {
    TestSsl3Internal stateInternal {};
    TestSsl3 state {};
    Connection connection;
    connection.ssl.internal = nullptr;
    Connection expected = connection;
    RequireThrows([] { SSL_ctrl_nid_postfix(nullptr, 76, 0, nullptr); });
    Require(Control(connection, 76, 1) == 0);
    connection.ssl.s3 = &state;
    RequireThrows([&] { Control(connection, 76, 0); });
    state.internal = &stateInternal;
    Fill(stateInternal, 0x60);
    stateInternal.sendConnectionBinding = 1;
    Require(Control(connection, 76, 0) == 1);
    stateInternal.sendConnectionBinding = -1;
    Require(Control(connection, 76, 0) == -1);
    stateInternal.sendConnectionBinding = 0;
    Require(Control(connection, 76, 0) == 0);
    connection.ssl.s3 = nullptr;
    Require(Same(connection.ssl, expected.ssl));
}

template<typename TAction> static void RequireNotImplemented(TAction action, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::exception& error) {
        Require(std::strstr(error.what(), "not implemented") != nullptr, location);
        return;
    }
    Require(false, location);
}

static void TestControlSsl3Commands() {
    TestMethodInternal methodInternal {};
    methodInternal.version = 0x0303;
    TestMethod method {};
    method.internal = &methodInternal;
    TestSsl3Internal stateInternal {};
    TestSsl3 state {};
    Connection connection;
    connection.ssl.method = &method;
    for (int command : {1, 8, 9, 10, 13, 57, 200}) RequireThrows([&] { SSL_ctrl_nid_postfix(nullptr, command, 0, nullptr); });
    connection.internal.hit = 1;
    Require(Control(connection, 8, 0) == 1);
    connection.internal.hit = 0;
    Require(Control(connection, 8, 0) == 0);
    Require(Control(connection, 1, 0) == 0);
    Require(Control(connection, 9, 0) == 0);
    int argument = 0;
    Require(Control(connection, 57, 5, &argument) == 1 && connection.internal.tlsextDebugArg == &argument);
    for (int command : {10, 11, 12, 13}) RequireThrows([&] { Control(connection, command, 0); });
    connection.ssl.s3 = &state;
    state.flags = 0x7fffffff00000005;
    Require(Control(connection, 13, 0) == 5);
    for (int command : {10, 11, 12}) RequireThrows([&] { Control(connection, command, 0); });
    state.internal = &stateInternal;
    Fill(stateInternal, 0x30);
    stateInternal.totalRenegotiations = 7;
    stateInternal.numRenegotiations = 3;
    TestSsl3Internal expected = stateInternal;
    Require(Control(connection, 12, 0) == 7);
    Require(Control(connection, 10, 0) == 3);
    Require(Same(stateInternal, expected));
    Require(Control(connection, 11, 0) == 3);
    expected.numRenegotiations = 0;
    Require(Same(stateInternal, expected));
    Require(Control(connection, 10, 0) == 0);
    for (int command : {-1, 0, 14, 15, 72, 73, 74, 75, 200}) Require(Control(connection, command, 1, &argument) == 0);
    for (int command : {2, 3, 4, 5, 6, 7, 65, 66, 67, 68, 69, 70, 71, 88, 89, 91, 92, 93, 108, 109, 115, 123, 124, 127, 130, 131, 132})
        RequireNotImplemented([&] { Control(connection, command, 0); });
    methodInternal.version = 0xFEFF;
    for (int command : {73, 74, 75}) RequireNotImplemented([&] { Control(connection, command, 0); });
    Require(Control(connection, 200, 0) == 0);
    connection.ssl.method = nullptr;
    for (int command : {1, 8, 200}) RequireThrows([&] { Control(connection, command, 0); });
}

static void TestControlNullConnection() {
    for (int command : {16, 32, 33, 50, 51, 77, 78}) RequireThrows([&] { SSL_ctrl_nid_postfix(nullptr, command, 1, nullptr); });
}

template<typename TAction> static void RequireFaults(TAction action, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::exception& error) {
        Require(std::strstr(error.what(), "faults on") != nullptr, location);
        return;
    }
    Require(false, location);
}

static void SetCertificate(Connection& connection, void* certificate) {
    static_assert(offsetof(LibreSslSsl, cert) == 80 && offsetof(TestSsl, beforeVerifyMode) == 64);
    std::memcpy(reinterpret_cast<unsigned char*>(&connection.ssl) + offsetof(LibreSslSsl, cert), &certificate, sizeof(certificate));
}

static void TestControlCertificateAuto() {
    TestMethodInternal methodInternal {};
    methodInternal.version = 0x0303;
    TestMethod method {};
    method.internal = &methodInternal;
    Connection connection;
    connection.ssl.method = &method;
    LibreSslCert certificate {};
    Fill(certificate, 0x70);
    SetCertificate(connection, &certificate);
    const Connection before = connection;
    LibreSslCert expected = certificate;
    Require(Control(connection, 94, 1) == 1);
    expected.ecdhTemporaryAuto = 1;
    Require(Same(certificate, expected));
    Require(Control(connection, 118, 0x100000002) == 1);
    expected.dhTemporaryAuto = 2;
    Require(Same(certificate, expected));
    Require(Control(connection, 94, 0) == 1);
    expected.ecdhTemporaryAuto = 0;
    Require(Same(certificate, expected));
    Require(Same(connection.ssl, before.ssl) && Same(connection.internal, before.internal));
    SetCertificate(connection, nullptr);
    RequireFaults([&] { Control(connection, 94, 1); });
    RequireFaults([&] { Control(connection, 118, 1); });
    SetCertificate(connection, reinterpret_cast<void*>(std::uintptr_t{0x10}));
    RequireFaults([&] { Control(connection, 94, 1); });
    SetCertificate(connection, &certificate);
    connection.ssl.method = nullptr;
    RequireThrows([&] { Control(connection, 94, 1); });
    RequireThrows([&] { Control(connection, 118, 1); });
    Require(Same(certificate, expected));
}

int main() {
    TestSetVerify();
    TestGetAlpnSelected();
    TestSetConnectState();
    TestSetAcceptState();
    TestControlReadAhead();
    TestControlMessageCallbackArgument();
    TestControlOptionsAndMode();
    TestControlMaxCertList();
    TestControlMtu();
    TestControlMaxSendFragment();
    TestControlRenegotiationInfoSupport();
    TestControlNullConnection();
    TestControlSsl3Commands();
    TestControlCertificateAuto();
    return 0;
}

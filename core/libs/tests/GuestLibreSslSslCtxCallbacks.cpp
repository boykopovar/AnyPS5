#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>

struct TestCallbacks {
    void* slots[58];
};

struct TestCtx {
    unsigned char beforeInternal[112];
    TestCallbacks* internal;
};

static_assert(sizeof(TestCallbacks) == 464 && sizeof(TestCtx) == 120);

static int Marker[4];

static bool OnlySlots(const TestCallbacks& callbacks, int first, void* firstValue, int second, void* secondValue) {
    for (int slot = 0; slot < 58; ++slot) {
        void* expected = slot == first ? firstValue : slot == second ? secondValue : nullptr;
        if (callbacks.slots[slot] != expected) return false;
    }
    return true;
}

static LibreSslCtx* Context(TestCtx* ctx) {
    return reinterpret_cast<LibreSslCtx*>(ctx);
}

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL_CTX callback check failed at line %u\n", location.line());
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

static void TestInfoCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_set_info_callback_nid_postfix(nullptr, &Marker[0]); }, "SSL_CTX_set_info_callback_nid_postfix");
    RequireFault([&] { SSL_CTX_set_info_callback_nid_postfix(Context(&ctx), &Marker[0]); }, "SSL_CTX_set_info_callback_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_set_info_callback_nid_postfix(Context(&ctx), &Marker[0]);
    Require(OnlySlots(callbacks, 11, &Marker[0], -1, nullptr));
    SSL_CTX_set_info_callback_nid_postfix(Context(&ctx), nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

static void TestNewSessionCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_sess_set_new_cb_nid_postfix(nullptr, &Marker[0]); }, "SSL_CTX_sess_set_new_cb_nid_postfix");
    RequireFault([&] { SSL_CTX_sess_set_new_cb_nid_postfix(Context(&ctx), &Marker[0]); }, "SSL_CTX_sess_set_new_cb_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_sess_set_new_cb_nid_postfix(Context(&ctx), &Marker[0]);
    Require(OnlySlots(callbacks, 3, &Marker[0], -1, nullptr));
    SSL_CTX_sess_set_new_cb_nid_postfix(Context(&ctx), nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

static void TestCertVerifyCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_set_cert_verify_callback_nid_postfix(nullptr, &Marker[0], &Marker[1]); }, "SSL_CTX_set_cert_verify_callback_nid_postfix");
    RequireFault([&] { SSL_CTX_set_cert_verify_callback_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]); }, "SSL_CTX_set_cert_verify_callback_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_set_cert_verify_callback_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]);
    Require(OnlySlots(callbacks, 6, &Marker[0], 7, &Marker[1]));
    SSL_CTX_set_cert_verify_callback_nid_postfix(Context(&ctx), nullptr, &Marker[2]);
    Require(OnlySlots(callbacks, 6, nullptr, 7, &Marker[2]));
    SSL_CTX_set_cert_verify_callback_nid_postfix(Context(&ctx), nullptr, nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

static void TestClientCertCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_set_client_cert_cb_nid_postfix(nullptr, &Marker[0]); }, "SSL_CTX_set_client_cert_cb_nid_postfix");
    RequireFault([&] { SSL_CTX_set_client_cert_cb_nid_postfix(Context(&ctx), &Marker[0]); }, "SSL_CTX_set_client_cert_cb_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_set_client_cert_cb_nid_postfix(Context(&ctx), &Marker[0]);
    Require(OnlySlots(callbacks, 8, &Marker[0], -1, nullptr));
    SSL_CTX_set_client_cert_cb_nid_postfix(Context(&ctx), nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

static void TestNextProtoSelectCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_set_next_proto_select_cb_nid_postfix(nullptr, &Marker[0], &Marker[1]); }, "SSL_CTX_set_next_proto_select_cb_nid_postfix");
    RequireFault([&] { SSL_CTX_set_next_proto_select_cb_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]); }, "SSL_CTX_set_next_proto_select_cb_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_set_next_proto_select_cb_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]);
    Require(OnlySlots(callbacks, 48, &Marker[0], 49, &Marker[1]));
    SSL_CTX_set_next_proto_select_cb_nid_postfix(Context(&ctx), nullptr, &Marker[2]);
    Require(OnlySlots(callbacks, 48, nullptr, 49, &Marker[2]));
    SSL_CTX_set_next_proto_select_cb_nid_postfix(Context(&ctx), nullptr, nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

static void TestAlpnSelectCallback() {
    TestCallbacks callbacks {};
    TestCtx ctx {};
    RequireFault([] { SSL_CTX_set_alpn_select_cb_nid_postfix(nullptr, &Marker[0], &Marker[1]); }, "SSL_CTX_set_alpn_select_cb_nid_postfix");
    RequireFault([&] { SSL_CTX_set_alpn_select_cb_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]); }, "SSL_CTX_set_alpn_select_cb_nid_postfix");
    ctx.internal = &callbacks;
    SSL_CTX_set_alpn_select_cb_nid_postfix(Context(&ctx), &Marker[0], &Marker[1]);
    Require(OnlySlots(callbacks, 50, &Marker[0], 51, &Marker[1]));
    SSL_CTX_set_alpn_select_cb_nid_postfix(Context(&ctx), nullptr, &Marker[2]);
    Require(OnlySlots(callbacks, 50, nullptr, 51, &Marker[2]));
    SSL_CTX_set_alpn_select_cb_nid_postfix(Context(&ctx), nullptr, nullptr);
    Require(OnlySlots(callbacks, -1, nullptr, -1, nullptr));
}

int main() {
    TestInfoCallback();
    TestNewSessionCallback();
    TestCertVerifyCallback();
    TestClientCertCallback();
    TestNextProtoSelectCallback();
    TestAlpnSelectCallback();
    return 0;
}

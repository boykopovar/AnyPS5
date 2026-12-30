#include "prx/libSceLibreSsl3/include/LibTls.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <type_traits>

using SetMemory = int (APS5_VABI*)(TlsConfig*, const std::uint8_t*, std::size_t);
using SetProtocols = int (APS5_VABI*)(TlsConfig*, std::uint32_t);
using SetFlag = void (APS5_VABI*)(TlsConfig*);
using SetCiphers = int (APS5_VABI*)(TlsConfig*, const char*);

static_assert(std::is_same_v<decltype(&tls_config_set_ca_mem_nid_postfix), SetMemory>);
static_assert(std::is_same_v<decltype(&tls_config_set_cert_mem_nid_postfix), SetMemory>);
static_assert(std::is_same_v<decltype(&tls_config_set_protocols_nid_postfix), SetProtocols>);
static_assert(std::is_same_v<decltype(&tls_config_verify_client_nid_postfix), SetFlag>);
static_assert(std::is_same_v<decltype(&tls_config_insecure_noverifyname_nid_postfix), SetFlag>);
static_assert(std::is_same_v<decltype(&tls_config_set_ciphers_nid_postfix), SetCiphers>);

namespace {

void Require(bool valid, int line) {
    if (valid) return;
    std::fprintf(stderr, "libtls settings test failed at line %d\n", line);
    std::abort();
}

#define Check(value) Require((value), __LINE__)

void TestConfiguration() {
    Check(tls_config_set_ca_mem_nid_postfix(nullptr, nullptr, 0) == -1);
    Check(tls_config_set_cert_mem_nid_postfix(nullptr, nullptr, 0) == -1);
    Check(tls_config_set_protocols_nid_postfix(nullptr, 24) == -1);
    tls_config_verify_client_nid_postfix(nullptr);
    tls_config_insecure_noverifyname_nid_postfix(nullptr);

    for (int iteration = 0; iteration != 8192; ++iteration) {
        TlsConfig* config = tls_config_new_nid_postfix();
        Check(config != nullptr);
        std::array<std::uint8_t, 257> ca{};
        for (std::size_t index = 0; index < ca.size(); ++index)
            ca[index] = static_cast<std::uint8_t>(index * 31 + iteration);

        Check(tls_config_set_ca_mem_nid_postfix(config, ca.data(), ca.size()) == 0);
        ca.fill(0xAA);
        Check(tls_config_set_protocols_nid_postfix(config, static_cast<std::uint32_t>(iteration)) == 0);
        tls_config_verify_client_nid_postfix(config);
        tls_config_insecure_noverifyname_nid_postfix(config);

        TlsContext* client = tls_client_nid_postfix();
        Check(client != nullptr);
        Check(tls_configure_nid_postfix(client, config) == 0);
        Check(tls_config_set_ca_mem_nid_postfix(config, nullptr, ca.size()) == 0);
        Check(tls_config_set_ca_mem_nid_postfix(config, ca.data(), ca.size()) == 0);
        Check(tls_config_set_ca_mem_nid_postfix(config, nullptr, 0) == 0);
        Check(tls_config_set_cert_mem_nid_postfix(config, nullptr, 0) == 0);
        Check(tls_config_set_cert_mem_nid_postfix(config, ca.data(), ca.size()) == 0);
        Check(tls_config_set_cert_mem_nid_postfix(config, ca.data(), 0) == 0);
        Check(tls_config_set_cert_mem_nid_postfix(config, nullptr, ca.size()) == 0);
        Check(tls_config_error_nid_postfix(config) == nullptr);

        tls_config_free_nid_postfix(config);
        Check(tls_close_nid_postfix(client) == 0);
        tls_free_nid_postfix(client);
    }
}

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Calloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

void RegisterHeap() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release), reinterpret_cast<void*>(Calloc),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign),
        reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

bool CiphersThrow(TlsConfig* config, const char* ciphers) {
    try {
        tls_config_set_ciphers_nid_postfix(config, ciphers);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TestCiphers() {
    Check(tls_config_set_ciphers_nid_postfix(nullptr, "secure") == -1);
    Check(tls_config_set_ciphers_nid_postfix(nullptr, "not a cipher") == -1);

    TlsConfig* config = tls_config_new_nid_postfix();
    Check(config != nullptr);
    for (int iteration = 0; iteration != 16; ++iteration) {
        Check(tls_config_set_ciphers_nid_postfix(config, nullptr) == 0);
        for (const char* name : {"default", "secure", "compat", "legacy", "all", "insecure",
                                 "DEFAULT", "Secure", "cOmPaT", "LEGACY", "ALL", "InSeCuRe",
                                 "TLSv1.3:TLSv1.2+AEAD+ECDHE:TLSv1.2+AEAD+DHE", "HIGH:!aNULL",
                                 "HIGH:MEDIUM:!aNULL", "ALL:!aNULL:!eNULL"})
            Check(tls_config_set_ciphers_nid_postfix(config, name) == 0);
    }
    const std::string caller = "compat";
    Check(tls_config_set_ciphers_nid_postfix(config, caller.c_str()) == 0);

    for (const char* name : {"ECDHE-RSA-AES128-GCM-SHA256", "TLSv1.3", "TLS_AES_128_GCM_SHA256", "TLSv1.3+AES128",
                             "AES128-SHA:a_b", "AES128-SHA::bogus", "AES128-SHA:@SECLEVEL=1", "CHACHA20:-TLSv1.3:@STRENGTH"})
        Check(tls_config_set_ciphers_nid_postfix(config, name) == 0);
    Check(tls_config_error_nid_postfix(config) == nullptr);

    for (const char* name : {"", "secur", "secure ", "securex", "high:!anull", "HIGH+3DES", "AEAD-AES128-GCM-SHA256",
                             "AES128-SHA:!", "AES128-SHA:@BOGUS", "AES128-SHA:@SECLEVEL=6"}) {
        Check(tls_config_set_ciphers_nid_postfix(config, name) == -1);
        const char* error = tls_config_error_nid_postfix(config);
        Check(error != nullptr && error == "no ciphers for '" + std::string(name) + "'");
    }
    Check(CiphersThrow(config, "AES128-SHA:@SECLEVEL=0"));
    Check(CiphersThrow(config, "AES128-SHA:@SECLEVEL=2"));
    Check(tls_config_set_ciphers_nid_postfix(config, "legacy") == 0);
    tls_config_free_nid_postfix(config);
}

}

int main() {
    RegisterHeap();
    TestConfiguration();
    TestCiphers();
    std::puts("libtls CA, certificate and verification settings tests passed");
    return 0;
}

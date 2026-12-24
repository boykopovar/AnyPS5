#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <string>
#include <vector>

namespace {

struct CipherView {
    std::int32_t valid;
    const char* name;
    std::uint64_t id;
};

constexpr std::uint64_t NoCipherMatch = 0x14FFF0B9;
constexpr std::uint64_t MallocFailed = 0x14FFF041;

int failReallocationAt = 0;
int reallocations = 0;

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Calloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }

void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    if (++reallocations == failReallocationAt) return nullptr;
    return std::realloc(pointer, size);
}

void* APS5_VABI Align(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

constexpr std::array<const char*, 22> RemovedNames{
    "DES-CBC-SHA", "EDH-DSS-DES-CBC-SHA", "EDH-DSS-DES-CBC3-SHA", "EDH-RSA-DES-CBC-SHA", "ADH-DES-CBC-SHA",
    "DHE-DSS-AES128-SHA", "DHE-DSS-AES256-SHA", "DHE-DSS-AES128-SHA256", "DHE-DSS-CAMELLIA128-SHA",
    "DHE-DSS-AES256-SHA256", "GOST2001-GOST89-GOST89", "GOST2001-NULL-GOST94", "DHE-DSS-CAMELLIA256-SHA",
    "DHE-DSS-AES128-GCM-SHA256", "DHE-DSS-AES256-GCM-SHA384", "DHE-DSS-CAMELLIA128-SHA256",
    "DHE-DSS-CAMELLIA256-SHA256", "ECDHE-RSA-CHACHA20-POLY1305-OLD", "ECDHE-ECDSA-CHACHA20-POLY1305-OLD",
    "DHE-RSA-CHACHA20-POLY1305-OLD", "GOST2012256-GOST89-GOST89", "GOST2012256-NULL-STREEBOG256"
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 SSL_CTX_set_cipher_list check failed at line %u\n", location.line());
    std::abort();
}

bool Removed(const std::string& name) {
    return std::find(RemovedNames.begin(), RemovedNames.end(), name) != RemovedNames.end();
}

std::vector<std::uint64_t> DrainErrors() {
    std::vector<std::uint64_t> codes;
    while (const std::uint64_t code = ERR_get_error_nid_postfix()) codes.push_back(code);
    return codes;
}

void FreeStack(void* pointer) {
    auto* const stack = static_cast<LibreSslStack*>(pointer);
    if (!stack) return;
    free_nid_postfix(stack->data);
    free_nid_postfix(stack);
}

struct Context {
    LibreSslCtxInternal internal{};
    LibreSslCtx ctx{};

    Context() { ctx.internal = &internal; }
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    ~Context() {
        FreeStack(ctx.cipherList);
        FreeStack(internal.cipherListById);
    }

    std::vector<std::string> Names() const {
        std::vector<std::string> names;
        const auto* const stack = static_cast<const LibreSslStack*>(ctx.cipherList);
        for (int index = 0; index < stack->num; ++index) names.emplace_back(reinterpret_cast<const CipherView*>(stack->data[index])->name);
        return names;
    }

    int ById() const { return static_cast<const LibreSslStack*>(internal.cipherListById)->num; }
};

void CheckRemovedSuitesAlone() {
    for (const char* name : RemovedNames) {
        Context parent;
        Require(SSL_CTX_set_cipher_list_nid_postfix(&parent.ctx, name) == 1);
        const std::vector<std::string> names = parent.Names();
        Require(std::find(names.begin(), names.end(), name) != names.end());
        Context module;
        Require(SSL_CTX_set_cipher_list_nid_postfix(&module.ctx, "AES128-SHA") == 1);
        Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, name) == 0);
        Require(DrainErrors() == std::vector<std::uint64_t>{NoCipherMatch});
        Require(module.Names().empty() && module.ById() == 0);
    }
}

void CheckRemovedSuitesSkipped() {
    for (const char* name : RemovedNames) {
        Context module;
        const std::string rules = std::string(name) + ":AES128-SHA";
        Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, rules.c_str()) == 1);
        Require(module.Names() == std::vector<std::string>{"AES128-SHA"} && module.ById() == 1);
    }
    Require(DrainErrors().empty());
}

void CheckAliases() {
    for (const char* rules : {"DSS", "aGOST01", "kGOST", "GOST94", "GOST89MAC", "STREEBOG256"}) {
        Context parent;
        Require(SSL_CTX_set_cipher_list_nid_postfix(&parent.ctx, rules) == 1);
        Context module;
        Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, rules) == 0);
        Require(DrainErrors() == std::vector<std::uint64_t>{NoCipherMatch});
    }
}

void CheckFilteredOrder() {
    for (const char* rules : {"ALL", "DEFAULT", "HIGH", "ALL:@STRENGTH", "COMPLEMENTOFDEFAULT", "CHACHA20:DES"}) {
        Context parent;
        Require(SSL_CTX_set_cipher_list_nid_postfix(&parent.ctx, rules) == 1);
        std::vector<std::string> expected = parent.Names();
        expected.erase(std::remove_if(expected.begin(), expected.end(), Removed), expected.end());
        Context module;
        Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, rules) == 1);
        Require(module.Names() == expected && module.ById() == static_cast<int>(expected.size()));
    }
    Context parent;
    Require(SSL_CTX_set_cipher_list_nid_postfix(&parent.ctx, "ALL") == 1);
    const std::vector<std::string> all = parent.Names();
    Require(std::count_if(all.begin(), all.end(), Removed) == 20);
    Require(DrainErrors().empty());
}

void CheckKeptSuites() {
    for (const char* name : {"EDH-RSA-DES-CBC3-SHA", "DES-CBC3-SHA", "ECDHE-RSA-CHACHA20-POLY1305", "DHE-RSA-AES128-SHA"}) {
        Context module;
        Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, name) == 1);
        Require(module.Names() == std::vector<std::string>{name});
    }
    Require(DrainErrors().empty());
}

void CheckFailedPush() {
    Context module;
    Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, "AES128-SHA") == 1);
    reallocations = 0;
    failReallocationAt = 1;
    Require(SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(&module.ctx, "ALL") == 0);
    failReallocationAt = 0;
    Require(DrainErrors() == std::vector<std::uint64_t>{MallocFailed});
    Require(module.Names() == std::vector<std::string>{"AES128-SHA"} && module.ById() == 1);
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release), reinterpret_cast<void*>(Calloc),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign),
        reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckRemovedSuitesAlone();
    CheckRemovedSuitesSkipped();
    CheckAliases();
    CheckFilteredOrder();
    CheckKeptSuites();
    CheckFailedPush();
    return 0;
}

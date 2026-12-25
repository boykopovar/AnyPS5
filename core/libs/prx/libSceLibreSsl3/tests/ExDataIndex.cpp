#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <vector>

namespace {

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Release(void* block) { std::free(block); }
void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void* block, std::size_t bytes) { return std::realloc(block, bytes ? bytes : 1); }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10]{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ex_data index check failed at line %u\n", location.line());
    std::abort();
}

struct FreeCall {
    void* parent;
    void* pointer;
    int index;
    std::int64_t argl;
    void* argp;
};

std::vector<FreeCall> freeCalls;
int appData = 0;
int ownData = 0;
char tag = 0;

void APS5_VABI RecordFree(void* parent, void* pointer, LibreSslExData*, int index, std::int64_t argl, void* argp) {
    freeCalls.push_back({parent, pointer, index, argl, argp});
}

void CheckSslIndexes() {
    ERR_clear_error_nid_postfix();
    const int first = SSL_get_ex_new_index_nid_disambig1_nid_postfix(7, &tag, nullptr, nullptr, RecordFree);
    Require(first == 1);
    const int second = SSL_get_ex_new_index_nid_disambig1_nid_postfix(0, nullptr, nullptr, nullptr, nullptr);
    Require(second == 2);
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr);
    Require(SSL_set_ex_data_nid_postfix(ssl, 0, &appData) == 1);
    Require(SSL_set_ex_data_nid_postfix(ssl, first, &ownData) == 1);
    Require(SSL_get_ex_data_nid_postfix(ssl, 0) == &appData);
    Require(SSL_get_ex_data_nid_postfix(ssl, first) == &ownData);
    Require(SSL_get_ex_data_nid_postfix(ssl, second) == nullptr);
    freeCalls.clear();
    SSL_free_nid_postfix(ssl);
    Require(freeCalls.size() == 1);
    Require(freeCalls[0].parent == ssl && freeCalls[0].pointer == &ownData && freeCalls[0].index == first);
    Require(freeCalls[0].argl == 7 && freeCalls[0].argp == &tag);
    SSL_CTX_free_nid_postfix(context);
    Require(SSL_get_ex_new_index_nid_postfix(0, nullptr, nullptr, nullptr, nullptr) == 3);
    Require(ERR_peek_error_nid_postfix() == 0);
}

void CheckContextIndexes() {
    ERR_clear_error_nid_postfix();
    const int first = SSL_CTX_get_ex_new_index_nid_disambig1_nid_postfix(9, &tag, nullptr, nullptr, RecordFree);
    Require(first == 1);
    const int second = SSL_CTX_get_ex_new_index_nid_disambig1_nid_postfix(0, nullptr, nullptr, nullptr, nullptr);
    Require(second == 2);
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    Require(SSL_CTX_set_ex_data_nid_postfix(context, 0, &appData) == 1);
    Require(SSL_CTX_set_ex_data_nid_postfix(context, first, &ownData) == 1);
    Require(SSL_CTX_get_ex_data_nid_postfix(context, 0) == &appData);
    Require(SSL_CTX_get_ex_data_nid_postfix(context, first) == &ownData);
    Require(SSL_CTX_get_ex_data_nid_postfix(context, second) == nullptr);
    freeCalls.clear();
    SSL_CTX_free_nid_postfix(context);
    Require(freeCalls.size() == 1);
    Require(freeCalls[0].parent == context && freeCalls[0].pointer == &ownData && freeCalls[0].index == first);
    Require(freeCalls[0].argl == 9 && freeCalls[0].argp == &tag);
    Require(ERR_peek_error_nid_postfix() == 0);
}

}

int main() {
    InitializeHeap();
    CheckSslIndexes();
    CheckContextIndexes();
    std::puts("LibreSSL3 ex_data index tests passed");
}

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>

namespace {

struct ThreadId {
    void* ptr;
    std::uint64_t val;
};

int marker = 0;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 thread callback check failed at line %u\n", location.line());
    std::abort();
}

void APS5_VABI FirstCallback(ThreadId* id) {
    id->val = 1;
}

void APS5_VABI SecondCallback(ThreadId* id) {
    id->val = 2;
}

void CheckLocks() {
    Require(CRYPTO_num_locks_nid_disambig1_nid_postfix() == 1);
    Require(CRYPTO_num_locks_nid_disambig1_nid_postfix() == 1);
}

void CheckCallbacks() {
    Require(CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(reinterpret_cast<void*>(&FirstCallback)) == 1);
    Require(CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(reinterpret_cast<void*>(&SecondCallback)) == 1);
    Require(CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(reinterpret_cast<void*>(&FirstCallback)) == 1);
    Require(CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(nullptr) == 1);
    Require(CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(reinterpret_cast<void*>(&SecondCallback)) == 1);
}

void CheckNumeric() {
    ThreadId id{&marker, 0x1122334455667788ull};
    CRYPTO_THREADID_set_numeric_nid_disambig1_nid_postfix(&id, 42);
    Require(id.ptr == &marker);
    Require(id.val == 0x1122334455667788ull);
    CRYPTO_THREADID_set_numeric_nid_disambig1_nid_postfix(&id, std::numeric_limits<std::uint64_t>::max());
    Require(id.ptr == &marker);
    Require(id.val == 0x1122334455667788ull);
}

}

int main() {
    CheckLocks();
    CheckCallbacks();
    CheckNumeric();
    return 0;
}

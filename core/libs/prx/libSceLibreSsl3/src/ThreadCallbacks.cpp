#include "prx/libSceLibreSsl3/include/Api.hpp"

#include <cstdint>

extern "C" int APS5_VABI CRYPTO_num_locks_nid_disambig1_nid_postfix(void) {
    return 1;
}

extern "C" int APS5_VABI CRYPTO_THREADID_set_callback_nid_disambig1_nid_postfix(void*) {
    return 1;
}

extern "C" void APS5_VABI CRYPTO_THREADID_set_numeric_nid_disambig1_nid_postfix(void*, std::uint64_t) {}

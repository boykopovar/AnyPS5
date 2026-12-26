#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

constexpr int ErrorLibraryEvp = 6;
constexpr int ReasonUnsupportedAlgorithm = 156;
constexpr std::uint64_t QueuedError = (static_cast<std::uint64_t>(ErrorLibraryEvp) << 24) | (0xfffu << 12) | ReasonUnsupportedAlgorithm;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 engine check failed at line %u\n", location.line());
    std::abort();
}

void CheckUnknownEngines() {
    ERR_clear_error_nid_postfix();
    for (const char* id : {"rdrand", "dynamic", "pkcs11", "openssl", ""}) {
        Require(ENGINE_by_id_nid_disambig1_nid_postfix(id) == nullptr);
        Require(ERR_peek_error_nid_postfix() == 0);
    }
}

void CheckQueueKept() {
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(ErrorLibraryEvp, 0xfff, ReasonUnsupportedAlgorithm);
    Require(ENGINE_by_id_nid_disambig1_nid_postfix("rdrand") == nullptr);
    Require(ERR_get_error_nid_postfix() == QueuedError);
    Require(ERR_get_error_nid_postfix() == 0);
}

void CheckStubAnswers() {
    ERR_clear_error_nid_postfix();
    int engine = 0;
    for (void* candidate : {static_cast<void*>(nullptr), static_cast<void*>(&engine)}) {
        Require(ENGINE_init_nid_disambig1_nid_postfix(candidate) == 0);
        Require(ENGINE_finish_nid_disambig1_nid_postfix(candidate) == 0);
        Require(ENGINE_free_nid_disambig1_nid_postfix(candidate) == 0);
        Require(ENGINE_ctrl_cmd_nid_disambig1_nid_postfix(candidate, "SO_PATH", 0, nullptr, nullptr, 0) == 0);
        Require(ENGINE_ctrl_cmd_nid_disambig1_nid_postfix(candidate, nullptr, 0, nullptr, nullptr, 1) == 0);
        Require(ENGINE_set_default_nid_disambig1_nid_postfix(candidate, 0) == 0);
        Require(ENGINE_set_default_nid_disambig1_nid_postfix(candidate, 0xffff) == 0);
        const char* id = ENGINE_get_id_nid_disambig1_nid_postfix(candidate);
        Require(id != nullptr && id[0] == '\0');
        Require(ENGINE_load_private_key_nid_disambig1_nid_postfix(candidate, "key", nullptr, nullptr) == nullptr);
    }
    Require(engine == 0);
    Require(ERR_peek_error_nid_postfix() == 0);
}

}

int main() {
    CheckStubAnswers();
    CheckUnknownEngines();
    CheckQueueKept();
    return 0;
}

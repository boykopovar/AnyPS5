#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "tests/GuardedBuffer.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 object lookup check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireRejected(TAction action, const char* message, std::source_location location = std::source_location::current()) {
    errno = 71;
    try {
        action();
    } catch (const std::invalid_argument& error) {
        Require(std::string(error.what()) == message, location);
        Require(errno == 71, location);
        return;
    }
    Require(false, location);
}

bool ShortNameIs(int nid, const char* expected) {
    const char* name = OBJ_nid2sn_nid_disambig1_nid_postfix(nid);
    return name != nullptr && std::strcmp(name, expected) == 0;
}

void TestNidToShortName() {
    ERR_clear_error_nid_postfix();
    Require(ShortNameIs(0, "UNDEF"));
    Require(ShortNameIs(6, "rsaEncryption"));
    Require(ShortNameIs(955, "Ed448ph"));
    Require(ShortNameIs(959, "KxRSA"));
    Require(ShortNameIs(967, "ChaCha20-Poly1305"));
    Require(ShortNameIs(1018, "ct_precert_scts"));
    Require(ShortNameIs(1022, "HKDF"));
    Require(ShortNameIs(1032, "SHA3-256"));
    Require(ShortNameIs(1055, "TLS1-PRF"));
    Require(ERR_get_error_nid_postfix() == 0);

    for (const int nid : {102, 1056, -1}) {
        Require(OBJ_nid2sn_nid_disambig1_nid_postfix(nid) == nullptr);
        Require(ERR_get_error_nid_postfix() == 0x08fff065);
        Require(ERR_get_error_nid_postfix() == 0);
    }
}

void TestShortNameToNid() {
    ERR_clear_error_nid_postfix();
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("UNDEF") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("rsaEncryption") == 6);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("Ed448ph") == 955);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("KxRSA") == 959);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("ChaCha20-Poly1305") == 967);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("ct_precert_scts") == 1018);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("HKDF") == 1022);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("SHA3-256") == 1032);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("TLS1-PRF") == 1055);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("NULL") == 393);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("sha3-256") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("") == 0);
    Require(ERR_get_error_nid_postfix() == 0);

    for (int nid = 0; nid < 1056; ++nid) {
        const char* name = OBJ_nid2sn_nid_disambig1_nid_postfix(nid);
        if (!name) continue;
        const int found = OBJ_sn2nid_nid_disambig1_nid_postfix(name);
        Require(found == nid || (nid == 404 && found == 393));
    }
    ERR_clear_error_nid_postfix();

    GuardedBuffer tail;
    char* const edge = tail.At<char>(5);
    std::memcpy(edge, "HKDF", 5);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix(edge) == 1022);
    char* const unterminated = tail.At<char>(4);
    std::memcpy(unterminated, "HKDF", 4);
    RequireRejected([&] { OBJ_sn2nid_nid_disambig1_nid_postfix(unterminated); }, "OBJ_sn2nid: unreadable name");
    RequireRejected([] { OBJ_sn2nid_nid_disambig1_nid_postfix(reinterpret_cast<const char*>(static_cast<std::uintptr_t>(0x10))); },
        "OBJ_sn2nid: unreadable name");
    RequireRejected([] { OBJ_sn2nid_nid_disambig1_nid_postfix(nullptr); }, "OBJ_sn2nid: null name");
}

void TestObjectToNid() {
    constexpr std::array<unsigned char, 10> sctList{0x2b, 0x06, 0x01, 0x04, 0x01, 0xd6, 0x79, 0x02, 0x04, 0x02};
    constexpr std::array<unsigned char, 9> sha3{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x08};
    constexpr std::array<unsigned char, 9> rsa{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
    constexpr std::array<unsigned char, 4> unknown{0x2a, 0x03, 0x04, 0x05};
    LibreSslAsn1Object object{};
    object.length = static_cast<std::int32_t>(sctList.size());
    object.data = sctList.data();
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 1018);
    object.length = static_cast<std::int32_t>(sha3.size());
    object.data = sha3.data();
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 1032);
    object.length = static_cast<std::int32_t>(rsa.size());
    object.data = rsa.data();
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 6);
    object.length = static_cast<std::int32_t>(unknown.size());
    object.data = unknown.data();
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 0);
    object.nid = 1022;
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 1022);
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(nullptr) == 0);
}

void TestAddedObjects() {
    const int added = OBJ_create_nid_postfix("1.3.6.1.4.1.99999.7", "aps5-lookup", "AnyPS5 lookup");
    Require(added > 0);
    std::string longOid = "1.2";
    for (int arc = 0; arc < 2047; ++arc) longOid += ".1";
    const int longAdded = OBJ_create_nid_postfix(longOid.c_str(), nullptr, nullptr);
    Require(longAdded > 0 && longAdded != added);
    std::vector<unsigned char> longData(2048, 0x01);
    longData[0] = 0x2a;
    LibreSslAsn1Object object {nullptr, nullptr, 0, static_cast<std::int32_t>(longData.size()), longData.data(), 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == longAdded);
    longData.back() = 0x02;
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 0);
    const LibreSslAsn1Object negative {nullptr, nullptr, 0, -1, nullptr, 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&negative) == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == added);
    OBJ_cleanup_nid_postfix();
    longData.back() = 0x01;
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 0);
}

void TestTextToObject() {
    ERR_clear_error_nid_postfix();
    for (const auto& [name, nid] : {std::pair{"HKDF", 1022}, std::pair{"SHA3-256", 1032}, std::pair{"acmeIdentifier", 1053}}) {
        auto* object = OBJ_txt2obj_nid_postfix(name, 0);
        Require(object != nullptr && object->nid == nid);
        ASN1_OBJECT_free_nid_postfix(object);
    }
    Require(ERR_get_error_nid_postfix() == 0);
}

} // namespace

int main() {
    TestNidToShortName();
    TestShortNameToNid();
    TestObjectToNid();
    TestTextToObject();
    TestAddedObjects();
    return 0;
}

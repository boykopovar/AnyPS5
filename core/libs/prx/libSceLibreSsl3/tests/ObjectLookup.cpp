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

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    try {
        action();
    } catch (const std::runtime_error&) {
        Require(errno == 71, location);
        return;
    }
    Require(false, location);
}

void TestAddedObjects() {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const char* const builtIn956 = OBJ_nid2sn_nid_disambig1_nid_postfix(956);
    Require(builtIn956 != nullptr);
    const int parentAdded = OBJ_create_nid_postfix("1.3.6.1.4.1.99999.90", "aps5-parent-only", "AnyPS5 parent only");
    Require(parentAdded == 956);
    Require(OBJ_nid2sn_nid_disambig1_nid_postfix(956) == builtIn956);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-parent-only") == 0);
    const std::array<unsigned char, 9> parentData{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x5a};
    const LibreSslAsn1Object parentProbe{nullptr, nullptr, 0, static_cast<std::int32_t>(parentData.size()), parentData.data(), 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&parentProbe) == 0);
    Require(std::strcmp(OBJ_nid2sn_nid_postfix(parentAdded), "aps5-parent-only") == 0);

    int added = 0;
    {
        std::string oid = "1.3.6.1.4.1.99999.7";
        std::string shortName = "aps5-lookup";
        std::string longName = "AnyPS5 lookup";
        added = OBJ_create_nid_disambig1_nid_postfix(oid.c_str(), shortName.c_str(), longName.c_str());
        oid.assign(oid.size(), 'x');
        shortName.assign(shortName.size(), 'y');
        longName.assign(longName.size(), 'z');
    }
    Require(added == 1056);
    const char* const addedShort = OBJ_nid2sn_nid_disambig1_nid_postfix(added);
    Require(addedShort != nullptr && std::strcmp(addedShort, "aps5-lookup") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == added);
    Require(OBJ_sn2nid_nid_postfix("aps5-lookup") == 0);
    Require(OBJ_nid2sn_nid_postfix(added) == nullptr);
    ERR_clear_error_nid_postfix();

    const std::array<unsigned char, 9> addedData{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x07};
    LibreSslAsn1Object addedProbe{nullptr, nullptr, 0, static_cast<std::int32_t>(addedData.size()), addedData.data(), 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&addedProbe) == added);
    const Asn1Object_nid_no_patch textProbe{nullptr, nullptr, 0, static_cast<int>(addedData.size()), addedData.data(), 0};
    std::array<char, 64> textBuffer{};
    Require(OBJ_obj2txt_nid_postfix(textBuffer.data(), static_cast<int>(textBuffer.size()), &textProbe, 0) == 13);
    Require(std::strcmp(textBuffer.data(), "AnyPS5 lookup") == 0);

    auto* const byShortText = OBJ_txt2obj_nid_postfix("aps5-lookup", 0);
    Require(byShortText != nullptr && byShortText->nid == added && byShortText->flags == 0);
    ASN1_OBJECT_free_nid_postfix(byShortText);
    auto* const byLongText = OBJ_txt2obj_nid_postfix("AnyPS5 lookup", 0);
    Require(byLongText != nullptr && byLongText->nid == added && byLongText->flags == 0);
    ASN1_OBJECT_free_nid_postfix(byLongText);

    const int dupData = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.7", "aps5-lookup-v2", "AnyPS5 lookup v2");
    Require(dupData == added + 1);
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&addedProbe) == dupData);
    Require(OBJ_nid2sn_nid_disambig1_nid_postfix(added) == addedShort && std::strcmp(addedShort, "aps5-lookup") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == added);
    Require(OBJ_obj2txt_nid_postfix(textBuffer.data(), static_cast<int>(textBuffer.size()), &textProbe, 0) == 16);
    Require(std::strcmp(textBuffer.data(), "AnyPS5 lookup v2") == 0);

    const int dupShort = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.8", "aps5-lookup", "AnyPS5 lookup 3");
    Require(dupShort == dupData + 1);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == dupShort);
    Require(OBJ_nid2sn_nid_disambig1_nid_postfix(added) == addedShort);
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&addedProbe) == dupData);
    auto* const longTextPreserved = OBJ_txt2obj_nid_postfix("AnyPS5 lookup", 0);
    Require(longTextPreserved != nullptr && longTextPreserved->nid == added);

    const int dupLong = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.9", nullptr, "AnyPS5 lookup");
    Require(dupLong == dupShort + 1);
    Require(OBJ_nid2sn_nid_disambig1_nid_postfix(dupLong) == nullptr);
    Require(ERR_get_error_nid_postfix() == 0);
    auto* const longTextReplaced = OBJ_txt2obj_nid_postfix("AnyPS5 lookup", 0);
    Require(longTextReplaced != nullptr && longTextReplaced->nid == dupLong);

    const int shadow = OBJ_create_nid_disambig1_nid_postfix("2.16.840.1.101.3.4.2.1", "CN", "ACME Identifier");
    Require(shadow == dupLong + 1);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("CN") == shadow);
    Require(std::strcmp(OBJ_nid2sn_nid_disambig1_nid_postfix(13), "CN") == 0);
    auto* const shadowLong = OBJ_txt2obj_nid_postfix("ACME Identifier", 0);
    Require(shadowLong != nullptr && shadowLong->nid == shadow);
    const std::array<unsigned char, 9> sha256Data{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
    const LibreSslAsn1Object sha256Probe{nullptr, nullptr, 0, static_cast<std::int32_t>(sha256Data.size()), sha256Data.data(), 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&sha256Probe) == shadow);

    std::string longOid = "1.2";
    for (int arc = 0; arc < 2047; ++arc) longOid += ".1";
    const int longAdded = OBJ_create_nid_disambig1_nid_postfix(longOid.c_str(), nullptr, nullptr);
    Require(longAdded == shadow + 1);
    std::vector<unsigned char> longData(2048, 0x01);
    longData[0] = 0x2a;
    LibreSslAsn1Object object{nullptr, nullptr, 0, static_cast<std::int32_t>(longData.size()), longData.data(), 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == longAdded);
    longData.back() = 0x02;
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 0);
    const LibreSslAsn1Object negative{nullptr, nullptr, 0, -1, nullptr, 0};
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&negative) == 0);
    const LibreSslAsn1Object nullData{nullptr, nullptr, 0, 200, nullptr, 0};
    RequireRejected([&] { OBJ_obj2nid_nid_disambig1_nid_postfix(&nullData); }, "OBJ_obj2nid: null encoded data");

    constexpr std::array invalidOids{
        std::pair{"", 0}, std::pair{"1", 138}, std::pair{"1.", 187}, std::pair{".1.2", 187},
        std::pair{"1..2", 187}, std::pair{"3.1", 122}, std::pair{"1.2.x", 130},
        std::pair{"1.2.3 ", 131}, std::pair{"1.40", 147}, std::pair{"1.2.18446744073709551616", 155},
    };
    for (const auto& [invalid, reason] : invalidOids) {
        ERR_clear_error_nid_postfix();
        Require(OBJ_create_nid_disambig1_nid_postfix(invalid, "aps5-bad", "AnyPS5 bad") == 0);
        const auto expected = reason == 0 ? 0u : (0x0dfff000u | static_cast<unsigned>(reason));
        Require(ERR_get_error_nid_postfix() == expected);
        Require(ERR_get_error_nid_postfix() == 0);
    }
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-bad") == 0);

    GuardedBuffer tail;
    char* const unterminatedOid = tail.At<char>(5);
    std::memcpy(unterminatedOid, "1.2.3", 5);
    char* const unterminatedName = tail.At<char>(4);
    std::memcpy(unterminatedName, "name", 4);
    const char* const badPtr = reinterpret_cast<const char*>(static_cast<std::uintptr_t>(0x10));
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix(nullptr, "aps5-bad", nullptr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix(badPtr, "aps5-bad", nullptr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix(unterminatedOid, "aps5-bad", nullptr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.10", badPtr, nullptr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.10", unterminatedName, nullptr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.10", nullptr, badPtr); });
    RequireFault([&] { OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.10", nullptr, unterminatedName); });

    const int beforeCleanup = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.11", nullptr, nullptr);
    Require(beforeCleanup == longAdded + 1);

    OBJ_cleanup_nid_postfix();
    Require(OBJ_nid2sn_nid_postfix(parentAdded) == nullptr);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == dupShort);

    const int parentAfter = OBJ_create_nid_postfix("1.3.6.1.4.1.99999.91", "aps5-parent-keep", nullptr);
    Require(parentAfter == parentAdded + 1);
    OBJ_cleanup_nid_disambig1_nid_postfix();
    Require(OBJ_sn2nid_nid_postfix("aps5-parent-keep") == parentAfter);

    longData.back() = 0x01;
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&object) == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("aps5-lookup") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("CN") == 13);
    auto* const builtInLong = OBJ_txt2obj_nid_postfix("ACME Identifier", 0);
    Require(builtInLong != nullptr && builtInLong->nid == 1053);
    Require(OBJ_obj2nid_nid_disambig1_nid_postfix(&sha256Probe) == 672);
    ERR_clear_error_nid_postfix();
    Require(OBJ_nid2sn_nid_disambig1_nid_postfix(added) == nullptr);
    Require(ERR_get_error_nid_postfix() == ((8ULL << 24) | (0xfffULL << 12) | 101));

    const int afterCleanup = OBJ_create_nid_disambig1_nid_postfix("1 3 6 1 4 1 99999 12", nullptr, nullptr);
    Require(afterCleanup == beforeCleanup + 1);
    OBJ_cleanup_nid_disambig1_nid_postfix();
    OBJ_cleanup_nid_postfix();
    ERR_clear_error_nid_postfix();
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

#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <source_location>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "OBJ_txt2obj check failed at line %u\n", location.line());
    std::abort();
}

bool SameData(const Asn1Object_nid_no_patch* object, std::span<const unsigned char> expected) {
    if (!object || object->length != static_cast<int>(expected.size()) || !object->data) return false;
    return std::memcmp(object->data, expected.data(), expected.size()) == 0;
}

void CheckNumeric() {
    constexpr std::array<unsigned char, 9> sha256WithRsa{
        0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
    ERR_clear_error_nid_postfix();
    auto* object = OBJ_txt2obj_nid_postfix("1.2.840.113549.1.1.11", 1);
    Require(object != nullptr);
    Require(SameData(object, sha256WithRsa));
    Require(object->nid == 0);
    Require(object->flags == 0x09);
    Require(OBJ_obj2nid_nid_postfix(reinterpret_cast<const LibreSslAsn1Object*>(object)) == 668);
    Require(ERR_get_error_nid_postfix() == 0);
    ASN1_OBJECT_free_nid_postfix(object);

    constexpr std::array<unsigned char, 2> small{0x2a, 0x03};
    auto* shortObject = OBJ_txt2obj_nid_postfix("1.2.3", 1);
    Require(SameData(shortObject, small));
    ASN1_OBJECT_free_nid_postfix(shortObject);

    constexpr std::array<unsigned char, 3> secondArc{0x88, 0x37, 0x03};
    auto* secondArcObject = OBJ_txt2obj_nid_postfix("2.999.3", 1);
    Require(SameData(secondArcObject, secondArc));
    ASN1_OBJECT_free_nid_postfix(secondArcObject);

    constexpr std::array<unsigned char, 9> rsaEncryption{
        0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
    auto* rsa = OBJ_txt2obj_nid_postfix("1.2.840.113549.1.1.1", 0);
    Require(SameData(rsa, rsaEncryption));
    Require(OBJ_obj2nid_nid_postfix(reinterpret_cast<const LibreSslAsn1Object*>(rsa)) == 6);
    ASN1_OBJECT_free_nid_postfix(rsa);
}

void CheckNames() {
    ERR_clear_error_nid_postfix();
    auto* shortNamed = OBJ_txt2obj_nid_postfix("sha256WithRSAEncryption", 0);
    Require(shortNamed != nullptr);
    Require(shortNamed->nid == 668);
    Require(SameData(shortNamed, std::array<unsigned char, 9>{
        0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b}));
    Require(ERR_get_error_nid_postfix() == 0);
    ASN1_OBJECT_free_nid_postfix(shortNamed);

    auto* longNamed = OBJ_txt2obj_nid_postfix("ACME Identifier", 0);
    Require(longNamed != nullptr);
    Require(longNamed->nid == 1053);
    ASN1_OBJECT_free_nid_postfix(longNamed);

    auto* exactOnly = OBJ_txt2obj_nid_postfix("ACME Identifier", 1);
    Require(exactOnly == nullptr);
    ERR_clear_error_nid_postfix();
}

void CheckInvalid() {
    for (const char* text : {"", "1", "1.", ".1.2", "1..2", "3.2", "1.2.x", "1.2.3 "}) {
        ERR_clear_error_nid_postfix();
        Require(OBJ_txt2obj_nid_postfix(text, 1) == nullptr);
        Require(ERR_get_error_nid_postfix() != 0);
    }
    ERR_clear_error_nid_postfix();
    Require(OBJ_txt2obj_nid_postfix(nullptr, 1) == nullptr);
}

void CheckArcSyntax() {
    constexpr std::array<unsigned char, 2> small{0x2a, 0x03};
    for (const char* text : {"1 2 3", "01.2.3"}) {
        auto* object = OBJ_txt2obj_nid_postfix(text, 1);
        Require(object != nullptr);
        Require(SameData(object, small));
        ASN1_OBJECT_free_nid_postfix(object);
    }

    struct Rejected {
        const char* text;
        std::uint64_t reason;
    };
    for (const Rejected rejected : {Rejected{"", 187}, {"1", 138}, {"1.", 187}, {" 1.2", 187}, {"1.2 ", 131}, {"1.2 3", 131},
                                    {"3.2", 122}, {"0.40", 147}, {"1.40", 147}, {"00.1", 187}, {"1.00.2", 187}, {"1.2.x", 130},
                                    {"x.2", 131}, {"2.184467440737095516150", 155}}) {
        ERR_clear_error_nid_postfix();
        Require(OBJ_txt2obj_nid_postfix(rejected.text, 1) == nullptr);
        Require(ERR_get_error_nid_postfix() == (0x0dfff000u | rejected.reason));
        Require(ERR_get_error_nid_postfix() == 0);
    }
}

void CheckAddedNames() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();
    const int added = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.15", "aps5-txt", "AnyPS5 Text Object");
    Require(added >= 1056);
    const std::array<unsigned char, 9> expected{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x0f};

    auto* byShort = OBJ_txt2obj_nid_postfix("aps5-txt", 0);
    Require(byShort != nullptr && byShort->nid == added && byShort->flags == 0 && SameData(byShort, expected));
    ASN1_OBJECT_free_nid_postfix(byShort);

    auto* byLong = OBJ_txt2obj_nid_postfix("AnyPS5 Text Object", 0);
    Require(byLong != nullptr && byLong->nid == added && byLong->flags == 0 && SameData(byLong, expected));
    ASN1_OBJECT_free_nid_postfix(byLong);

    Require(OBJ_txt2obj_nid_postfix("aps5-txt", 1) == nullptr);
    Require(OBJ_txt2obj_nid_postfix("AnyPS5 Text Object", 1) == nullptr);
    ERR_clear_error_nid_postfix();

    const int longReplaced = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.16", nullptr, "AnyPS5 Text Object");
    Require(longReplaced == added + 1);
    auto* updatedLong = OBJ_txt2obj_nid_postfix("AnyPS5 Text Object", 0);
    Require(updatedLong != nullptr && updatedLong->nid == longReplaced);
    auto* keptShort = OBJ_txt2obj_nid_postfix("aps5-txt", 0);
    Require(keptShort != nullptr && keptShort->nid == added);

    const int shadowBuiltInLong = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.17", nullptr, "ACME Identifier");
    Require(shadowBuiltInLong == longReplaced + 1);
    auto* shadowed = OBJ_txt2obj_nid_postfix("ACME Identifier", 0);
    Require(shadowed != nullptr && shadowed->nid == shadowBuiltInLong);

    OBJ_cleanup_nid_disambig1_nid_postfix();
    Require(OBJ_txt2obj_nid_postfix("aps5-txt", 0) == nullptr);
    Require(OBJ_txt2obj_nid_postfix("AnyPS5 Text Object", 0) == nullptr);
    ERR_clear_error_nid_postfix();
    auto* restored = OBJ_txt2obj_nid_postfix("ACME Identifier", 0);
    Require(restored != nullptr && restored->nid == 1053);
    Require(ERR_get_error_nid_postfix() == 0);
}

} // namespace

namespace {

void* APS5_VABI HeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI HeapFree(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

std::array<void*, 10> HeapApi() {
    return {reinterpret_cast<void*>(HeapAllocate), reinterpret_cast<void*>(HeapFree),
        reinterpret_cast<void*>(HeapCallocate), reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign)};
}

}

int main() {
    std::array<void*, 10> heapApi = HeapApi();
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckNumeric();
    CheckNames();
    CheckInvalid();
    CheckArcSyntax();
    CheckAddedNames();
    std::puts("libSceLibreSsl3 OBJ_txt2obj tests passed");
}

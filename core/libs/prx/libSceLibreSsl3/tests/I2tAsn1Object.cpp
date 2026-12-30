#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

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

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 object text check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::array<unsigned char, 10> SctList{0x2b, 0x06, 0x01, 0x04, 0x01, 0xd6, 0x79, 0x02, 0x04, 0x02};
constexpr std::array<unsigned char, 11> Jurisdiction{0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x03};
constexpr std::array<unsigned char, 9> Sha3{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x08};
constexpr std::array<unsigned char, 9> Rsa{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
constexpr std::array<unsigned char, 4> Unknown{0x2a, 0x03, 0x04, 0x05};

template<std::size_t Size> LibreSslAsn1Object Encoded(const std::array<unsigned char, Size>& data) {
    LibreSslAsn1Object object{};
    object.length = static_cast<std::int32_t>(Size);
    object.data = data.data();
    return object;
}

std::string Text(const LibreSslAsn1Object& object, int& result) {
    std::array<char, 64> buffer{};
    result = i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &object);
    return buffer.data();
}

std::string Written(const LibreSslAsn1Object* object, int& result) {
    LibreSsl::Bio* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    result = i2a_ASN1_OBJECT_nid_disambig1_nid_postfix(bio, object);
    char* data = nullptr;
    const auto length = BIO_ctrl_nid_postfix(bio, 3, 0, &data);
    std::string text(data, static_cast<std::size_t>(length));
    BIO_free_nid_postfix(bio);
    return text;
}

void TestText() {
    int result = 0;
    Require(Text(Encoded(SctList), result) == "CT Precertificate SCTs" && result == 22);
    Require(Text(Encoded(Jurisdiction), result) == "jurisdictionCountryName" && result == 23);
    Require(Text(Encoded(Sha3), result) == "sha3-256" && result == 8);
    Require(Text(Encoded(Rsa), result) == "rsaEncryption" && result == 13);
    Require(Text(Encoded(Unknown), result) == "1.2.3.4.5" && result == 9);

    const LibreSslAsn1Object sct = Encoded(SctList);
    std::array<char, 8> small{};
    small.fill('x');
    Require(i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(small.data(), 5, &sct) == 22);
    Require(std::strcmp(small.data(), "CT P") == 0);
    Require(i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(nullptr, 0, &sct) == 22);
    small.fill('x');
    Require(i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(small.data(), -1, &sct) == 0);
    Require(small[0] == 'x');
    Require(i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(small.data(), static_cast<int>(small.size()), nullptr) == 0);
    Require(small[0] == '\0');
}

void TestWrite() {
    int result = 0;
    LibreSslAsn1Object object = Encoded(SctList);
    Require(Written(&object, result) == "CT Precertificate SCTs" && result == 22);
    object = Encoded(Sha3);
    Require(Written(&object, result) == "sha3-256" && result == 8);
    object = Encoded(Unknown);
    Require(Written(&object, result) == "1.2.3.4.5" && result == 9);
    Require(Written(nullptr, result) == "NULL" && result == 4);
    object.data = nullptr;
    Require(Written(&object, result) == "NULL" && result == 4);

    const std::array<unsigned char, 2> truncated{0x55, 0x81};
    object = Encoded(truncated);
    Require(Written(&object, result) == "<INVALID>" && result == 9);

    std::vector<unsigned char> longOid{0x2a};
    std::string expected = "1.2";
    for (int arc = 0; arc < 100; ++arc) {
        longOid.push_back(0xff);
        longOid.push_back(0x7f);
        expected += ".16383";
    }
    object.length = static_cast<std::int32_t>(longOid.size());
    object.data = longOid.data();
    Require(Written(&object, result) == expected && result == static_cast<int>(expected.size()));

    LibreSsl::Bio* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    errno = 71;
    try {
        i2a_ASN1_OBJECT_nid_disambig1_nid_postfix(bio, reinterpret_cast<const LibreSslAsn1Object*>(static_cast<std::uintptr_t>(0x10)));
        Require(false);
    } catch (const std::invalid_argument& error) {
        Require(std::string(error.what()) == "i2a_ASN1_OBJECT: unreadable object");
        Require(errno == 71);
    }
    BIO_free_nid_postfix(bio);
}

void TestSetNidBeforeEncoding() {
    const std::array<unsigned char, 1> leadingContinuation{0x80};
    LibreSslAsn1Object named = Encoded(leadingContinuation);
    named.nid = 6;
    int result = 0;
    Require(Text(named, result) == "rsaEncryption" && result == 13);
    Require(Written(&named, result) == "rsaEncryption" && result == 13);
    std::array<char, 16> buffer{};
    buffer.fill('x');
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), reinterpret_cast<const Asn1Object_nid_no_patch*>(&named), 1) == 0);
    Require(buffer[0] == '\0');

    named.length = 0;
    Require(Text(named, result).empty() && result == 0);
    Require(Written(&named, result) == "<INVALID>" && result == 9);

    const LibreSslAsn1Object unnamed = Encoded(leadingContinuation);
    Require(Text(unnamed, result).empty() && result == 0);
    Require(Written(&unnamed, result) == "<INVALID>" && result == 9);
}

void TestEmptyTableName() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    const int nid = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.5.0", "", "");
    Require(nid >= 1056);
    const std::array<unsigned char, 10> registered{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x05, 0x00};
    int result = 0;

    LibreSslAsn1Object numbered = Encoded(registered);
    numbered.nid = nid;
    numbered.longName = "own";
    Require(Text(numbered, result).empty() && result == 0);
    Require(Written(&numbered, result).empty() && result == 0);
    std::array<char, 32> buffer{};
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), reinterpret_cast<const Asn1Object_nid_no_patch*>(&numbered), 1) == 21);
    Require(std::string(buffer.data()) == "1.3.6.1.4.1.99999.5.0");

    LibreSslAsn1Object matched = Encoded(registered);
    matched.longName = "own";
    Require(Text(matched, result).empty() && result == 0);
    Require(Written(&matched, result).empty() && result == 0);

    const int emptyLongNid = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.5.1", "aps5-empty-ln", "");
    Require(emptyLongNid == nid + 1);
    const std::array<unsigned char, 10> emptyLongOid{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x05, 0x01};
    LibreSslAsn1Object emptyLong = Encoded(emptyLongOid);
    emptyLong.longName = "own";
    Require(Text(emptyLong, result).empty() && result == 0);
    Require(Written(&emptyLong, result).empty() && result == 0);

    LibreSslAsn1Object mismatched = Encoded(Unknown);
    mismatched.nid = nid;
    mismatched.longName = "own";
    Require(Text(mismatched, result) == "own" && result == 3);
    Require(Written(&mismatched, result) == "own" && result == 3);

    const std::array<unsigned char, 1> leadingContinuation{0x80};
    LibreSslAsn1Object malformed = Encoded(leadingContinuation);
    malformed.nid = nid;
    Require(Text(malformed, result).empty() && result == 0);
    Require(Written(&malformed, result) == "<INVALID>" && result == 9);

    OBJ_cleanup_nid_disambig1_nid_postfix();
    Require(Text(numbered, result) == "own" && result == 3);
    Require(Written(&numbered, result) == "own" && result == 3);
    Require(Text(matched, result) == "own" && result == 3);
    Require(Written(&matched, result) == "own" && result == 3);
}

void TestAddedObjectsLongEncoding() {
    Require(OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.4", "aps5-text", "AnyPS5 text") >= 1056);
    std::vector<unsigned char> longOid(2048, 0x01);
    longOid[0] = 0x2a;
    std::string expected = "1.2";
    for (int arc = 0; arc < 2047; ++arc) expected += ".1";
    LibreSslAsn1Object object{};
    object.length = static_cast<std::int32_t>(longOid.size());
    object.data = longOid.data();
    std::vector<char> buffer(expected.size() + 1, 'x');
    Require(i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), &object) == static_cast<int>(expected.size()));
    Require(expected == buffer.data());
    int result = 0;
    Require(Written(&object, result) == expected && result == static_cast<int>(expected.size()));
    OBJ_cleanup_nid_disambig1_nid_postfix();
}

void TestModuleDynamicObjects() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    const int created = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.21", "aps5-i2t-sn", "AnyPS5 i2t long");
    Require(created >= 1056);
    const int shortOnly = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.22", "aps5-i2t-short-only", nullptr);
    Require(shortOnly == created + 1);
    const int nameless = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.23", nullptr, nullptr);
    Require(nameless == shortOnly + 1);

    constexpr std::array<unsigned char, 9> DynamicBoth{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x15};
    constexpr std::array<unsigned char, 9> DynamicShortOnly{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x16};
    constexpr std::array<unsigned char, 9> DynamicNameless{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x17};
    const LibreSslAsn1Object dynamicBoth = Encoded(DynamicBoth);
    const LibreSslAsn1Object dynamicShortOnly = Encoded(DynamicShortOnly);
    const LibreSslAsn1Object dynamicNameless = Encoded(DynamicNameless);

    int result = 0;
    Require(Text(dynamicBoth, result) == "AnyPS5 i2t long" && result == 15);
    Require(Written(&dynamicBoth, result) == "AnyPS5 i2t long" && result == 15);
    Require(Text(dynamicShortOnly, result) == "aps5-i2t-short-only" && result == 19);
    Require(Written(&dynamicShortOnly, result) == "aps5-i2t-short-only" && result == 19);
    Require(Text(dynamicNameless, result) == "1.3.6.1.4.1.99999.23" && result == 20);
    Require(Written(&dynamicNameless, result) == "1.3.6.1.4.1.99999.23" && result == 20);

    std::array<char, 64> numericBuffer{};
    Require(OBJ_obj2txt_nid_postfix(numericBuffer.data(), static_cast<int>(numericBuffer.size()),
                reinterpret_cast<const Asn1Object_nid_no_patch*>(&dynamicBoth), 1) == 20);
    Require(std::strcmp(numericBuffer.data(), "1.3.6.1.4.1.99999.21") == 0);

    LibreSslAsn1Object cachedBoth = Encoded(DynamicBoth);
    cachedBoth.nid = created;
    Require(Text(cachedBoth, result) == "AnyPS5 i2t long" && result == 15);
    Require(Written(&cachedBoth, result) == "AnyPS5 i2t long" && result == 15);

    LibreSslAsn1Object mismatchedCached = Encoded(DynamicShortOnly);
    mismatchedCached.nid = created;
    Require(Text(mismatchedCached, result) == "1.3.6.1.4.1.99999.22" && result == 20);
    Require(Written(&mismatchedCached, result) == "1.3.6.1.4.1.99999.22" && result == 20);

    constexpr std::array<unsigned char, 1> LeadingContinuation{0x80};
    LibreSslAsn1Object malformedCached = Encoded(LeadingContinuation);
    malformedCached.nid = created;
    Require(Text(malformedCached, result).empty() && result == 0);
    Require(Written(&malformedCached, result) == "<INVALID>" && result == 9);

    LibreSslAsn1Object carried = Encoded(DynamicNameless);
    carried.longName = "Carried Long";
    Require(Text(carried, result) == "Carried Long" && result == 12);
    Require(Written(&carried, result) == "Carried Long" && result == 12);

    OBJ_cleanup_nid_disambig1_nid_postfix();
    Require(Text(dynamicBoth, result) == "1.3.6.1.4.1.99999.21" && result == 20);
    Require(Written(&dynamicBoth, result) == "1.3.6.1.4.1.99999.21" && result == 20);
    Require(Text(dynamicShortOnly, result) == "1.3.6.1.4.1.99999.22" && result == 20);
    Require(Written(&dynamicShortOnly, result) == "1.3.6.1.4.1.99999.22" && result == 20);
    Require(Text(cachedBoth, result) == "1.3.6.1.4.1.99999.21" && result == 20);
    Require(Written(&cachedBoth, result) == "1.3.6.1.4.1.99999.21" && result == 20);

}

} // namespace

int main() {
    std::array<void*, 10> heapApi = HeapApi();
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    TestText();
    TestWrite();
    TestSetNidBeforeEncoding();
    TestEmptyTableName();
    TestAddedObjectsLongEncoding();
    TestModuleDynamicObjects();
    return 0;
}

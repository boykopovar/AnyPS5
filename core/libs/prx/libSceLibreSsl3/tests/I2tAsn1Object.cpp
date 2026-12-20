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
    int nid = 0;
    int index = 0;
    for (; nid < 1056; ++index) {
        Require(index < 128);
        const std::string oid = "1.3.6.1.4.1.99999.5." + std::to_string(index);
        nid = OBJ_create_nid_postfix(oid.c_str(), "", "");
        Require(nid > 0);
    }
    const std::array<unsigned char, 10> registered{0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x05, static_cast<unsigned char>(index - 1)};
    int result = 0;

    LibreSslAsn1Object numbered = Encoded(Unknown);
    numbered.nid = nid;
    numbered.longName = "own";
    Require(Text(numbered, result).empty() && result == 0);
    Require(Written(&numbered, result).empty() && result == 0);
    std::array<char, 16> buffer{};
    Require(OBJ_obj2txt_nid_postfix(buffer.data(), static_cast<int>(buffer.size()), reinterpret_cast<const Asn1Object_nid_no_patch*>(&numbered), 1) == 9);
    Require(std::string(buffer.data()) == "1.2.3.4.5");

    LibreSslAsn1Object matched = Encoded(registered);
    matched.longName = "own";
    Require(Text(matched, result).empty() && result == 0);
    Require(Written(&matched, result).empty() && result == 0);
    OBJ_cleanup_nid_postfix();
}

void TestAddedObjectsLongEncoding() {
    Require(OBJ_create_nid_postfix("1.3.6.1.4.1.99999.4", "aps5-text", "AnyPS5 text") > 0);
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
    OBJ_cleanup_nid_postfix();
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
    return 0;
}

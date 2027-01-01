#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void Require(bool condition, const char* what, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_NAME text check failed at line %u: %s\n", location.line(), what);
    std::abort();
}

int liveBlocks = 0;

void* APS5_VABI Allocate(std::size_t bytes) {
    ++liveBlocks;
    return std::malloc(bytes ? bytes : 1);
}

void APS5_VABI Release(void* block) {
    if (block) --liveBlocks;
    std::free(block);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) {
    ++liveBlocks;
    return std::calloc(count ? count : 1, bytes ? bytes : 1);
}

void* APS5_VABI Reallocate(void*, std::size_t) { return nullptr; }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10] {
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

constexpr std::uint64_t UnknownNidError = (8ULL << 24) | (0xfffULL << 12) | 101;
constexpr int NidCommonName = 13;
constexpr int NidCountryName = 14;
constexpr int NidJurisdictionCountryName = 958;
constexpr int Utf8String = 12;
constexpr int PrintableString = 19;
constexpr int BmpString = 30;

const unsigned char OidCountry[] = {0x55, 0x04, 0x06};
const unsigned char OidOrganization[] = {0x55, 0x04, 0x0a};
const unsigned char OidCommonName[] = {0x55, 0x04, 0x03};
const unsigned char OidJurisdictionCountry[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x03};

template <std::size_t Size>
LibreSslAsn1Object Decoded(const unsigned char (&oid)[Size]) {
    return LibreSslAsn1Object {nullptr, nullptr, 0, static_cast<std::int32_t>(Size), oid, 0};
}

const LibreSslAsn1Object Country = Decoded(OidCountry);
const LibreSslAsn1Object Organization = Decoded(OidOrganization);
const LibreSslAsn1Object CommonName = Decoded(OidCommonName);
const LibreSslAsn1Object JurisdictionCountry = Decoded(OidJurisdictionCountry);

class Builder {
public:
    Builder& Add(const LibreSslAsn1Object* object, int type, std::string bytes) {
        objects.push_back(object);
        types.push_back(type);
        values.push_back(std::move(bytes));
        return *this;
    }

    LibreSslX509Name* Build() {
        strings.resize(values.size());
        entries.resize(values.size());
        pointers.resize(values.size());
        for (std::size_t index = 0; index < values.size(); ++index) {
            strings[index] = Asn1String {static_cast<std::int32_t>(values[index].size()), types[index],
                reinterpret_cast<unsigned char*>(values[index].data()), 0};
            entries[index] = LibreSslX509NameEntry {const_cast<LibreSslAsn1Object*>(objects[index]), &strings[index],
                static_cast<int>(index), 0};
            pointers[index] = reinterpret_cast<char*>(&entries[index]);
        }
        stack = LibreSslStack {static_cast<int>(entries.size()), pointers.data(), 0, static_cast<int>(pointers.size()), nullptr};
        name = LibreSslX509Name {&stack, 0, nullptr, nullptr, 0};
        return &name;
    }

private:
    std::vector<const LibreSslAsn1Object*> objects;
    std::vector<int> types;
    std::vector<std::string> values;
    std::vector<Asn1String> strings;
    std::vector<LibreSslX509NameEntry> entries;
    std::vector<char*> pointers;
    LibreSslStack stack {};
    LibreSslX509Name name {};
};

int Text(const LibreSslX509Name* name, int nid, std::string& text, int length) {
    std::vector<char> buffer(static_cast<std::size_t>(length > 0 ? length : 0) + 8, 'Z');
    const int result = X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(name, nid, buffer.data(), length);
    text.assign(buffer.data(), buffer.size());
    return result;
}

void RequireEmptyQueue(const char* what) {
    Require(ERR_get_error_nid_postfix() == 0, what);
}

void CheckModuleNids() {
    Builder builder;
    builder.Add(&Country, PrintableString, "US").Add(&JurisdictionCountry, PrintableString, "US")
        .Add(&Organization, Utf8String, "Example Corp").Add(&CommonName, Utf8String, "www.example.com");
    LibreSslX509Name* name = builder.Build();
    ERR_clear_error_nid_postfix();
    Require(X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(name, NidJurisdictionCountryName, -1) == 1, "jurisdictionCountryName is found by its module NID");
    Require(X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(name, NidJurisdictionCountryName, 1) == -1, "the search continues after the last position");
    Require(X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(name, NidCountryName, -1) == 0, "countryName keeps its index");
    Require(X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(name, NidCommonName, -5) == 3, "a negative last position searches from the start");
    std::string text;
    Require(Text(name, NidJurisdictionCountryName, text, 3) == 2 && text.compare(0, 3, std::string("US\0", 3)) == 0, "the jurisdictionCountryName text");
    RequireEmptyQueue("found entries queue nothing");

    for (const int nid : {1056, 102}) {
        Require(X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(name, nid, -1) == -2, "an unknown NID gives -2");
        Require(ERR_get_error_nid_postfix() == UnknownNidError, "an unknown NID queues OBJ_R_UNKNOWN_NID for the index");
        Require(Text(name, nid, text, 16) == -1 && text[0] == 'Z', "an unknown NID gives -1 for the text");
        Require(ERR_get_error_nid_postfix() == UnknownNidError, "an unknown NID queues OBJ_R_UNKNOWN_NID for the text");
        RequireEmptyQueue("one error per call");
    }
}

void CheckBufferLength() {
    Builder builder;
    builder.Add(&CommonName, Utf8String, "www.example.com");
    LibreSslX509Name* name = builder.Build();
    std::string text;
    Require(Text(name, NidCommonName, text, 16) == 15 && text.compare(0, 17, std::string("www.example.com\0Z", 17)) == 0, "a buffer that just fits the text");
    Require(Text(name, NidCommonName, text, 15) == -1 && text.find_first_not_of('Z') == std::string::npos, "a buffer one byte short is left unchanged");
    Require(Text(name, NidCommonName, text, 1) == -1 && text[0] == 'Z', "a one-byte buffer cannot hold a nonempty text");
    Require(Text(name, NidCommonName, text, 0) == -1 && text[0] == 'Z', "a zero length");
    Require(Text(name, NidCommonName, text, -4) == -1 && text[0] == 'Z', "a negative length");
    Require(X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(name, NidCommonName, nullptr, 0) == 15, "a null buffer returns the text length");
    Require(Text(name, NidCountryName, text, 16) == -1 && text[0] == 'Z', "a missing attribute");
    RequireEmptyQueue("length failures queue nothing");

    Builder empty;
    empty.Add(&CommonName, Utf8String, "");
    LibreSslX509Name* emptyName = empty.Build();
    Require(Text(emptyName, NidCommonName, text, 1) == 0 && text[0] == '\0' && text[1] == 'Z', "an empty text fits a one-byte buffer");
    Require(X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(emptyName, NidCommonName, nullptr, 0) == 0, "an empty text has length 0");
    Require(liveBlocks == 0, "the converted text is released");
}

void CheckZeroByte() {
    Builder builder;
    builder.Add(&CommonName, Utf8String, std::string("www.bank.test\0.evil.test", 24));
    LibreSslX509Name* name = builder.Build();
    std::string text;
    Require(Text(name, NidCommonName, text, 64) == -1 && text.find_first_not_of('Z') == std::string::npos, "a text with a zero byte is refused");
    Require(X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(name, NidCommonName, nullptr, 0) == -1, "also without a buffer");
    RequireEmptyQueue("a zero byte queues nothing");
    Require(liveBlocks == 0, "the converted text is released");
}

void CheckUtf8() {
    Builder builder;
    builder.Add(&CommonName, BmpString, std::string("\0M\0\xfc\0l\0l\0e\0r", 12));
    LibreSslX509Name* name = builder.Build();
    std::string text;
    Require(Text(name, NidCommonName, text, 8) == 7 && text.compare(0, 8, std::string("M\xc3\xbcller\0", 8)) == 0, "a BMPString comes back as UTF-8");
    Require(X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(name, NidCommonName, nullptr, 0) == 7, "the length is the UTF-8 length");
    Require(Text(name, NidCommonName, text, 7) == -1, "the buffer has to fit the UTF-8 text");
    RequireEmptyQueue("converted text queues nothing");
    Require(liveBlocks == 0, "the converted text is released");
}

void CheckUnwritableBuffer() {
    Builder builder;
    builder.Add(&CommonName, Utf8String, "www.example.com");
    LibreSslX509Name* name = builder.Build();
    errno = 71;
    bool rejected = false;
    try {
        X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(name, NidCommonName, reinterpret_cast<char*>(std::uintptr_t {0x10}), 16);
    } catch (const std::invalid_argument&) {
        rejected = errno == 71;
    }
    Require(rejected, "an unwritable buffer throws with errno kept");
    Require(liveBlocks == 0, "the converted text is released when the copy fails");
}

} // namespace

int main() {
    InitializeHeap();
    CheckModuleNids();
    CheckBufferLength();
    CheckZeroByte();
    CheckUtf8();
    CheckUnwritableBuffer();
    Require(liveBlocks == 0, "every guest allocation is released");
    std::printf("X509_NAME text checks passed\n");
    return 0;
}

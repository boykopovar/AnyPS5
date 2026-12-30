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
    std::fprintf(stderr, "LibreSSL3 X509_NAME_oneline check failed at line %u: %s\n", location.line(), what);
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

const unsigned char OidCountry[] = {0x55, 0x04, 0x06};
const unsigned char OidOrganization[] = {0x55, 0x04, 0x0a};
const unsigned char OidBusinessCategory[] = {0x55, 0x04, 0x0f};
const unsigned char OidSerialNumber[] = {0x55, 0x04, 0x05};
const unsigned char OidCommonName[] = {0x55, 0x04, 0x03};
const unsigned char OidJurisdictionLocality[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x01};
const unsigned char OidJurisdictionState[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x02};
const unsigned char OidJurisdictionCountry[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x03};
const unsigned char OidSctList[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0xd6, 0x79, 0x02, 0x04, 0x02};
const unsigned char OidUnknown[] = {0x2a, 0x03, 0x04};

template <std::size_t Size>
LibreSslAsn1Object Decoded(const unsigned char (&oid)[Size]) {
    return LibreSslAsn1Object {nullptr, nullptr, 0, static_cast<std::int32_t>(Size), oid, 0};
}

class Builder {
public:
    Builder& Add(const LibreSslAsn1Object* object, std::string bytes) {
        objects.push_back(object);
        values.push_back(std::move(bytes));
        return *this;
    }

    LibreSslX509Name* Build() {
        strings.resize(values.size());
        entries.resize(values.size());
        pointers.resize(values.size());
        for (std::size_t index = 0; index < values.size(); ++index) {
            strings[index] = Asn1String {static_cast<std::int32_t>(values[index].size()), 12,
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
    std::vector<std::string> values;
    std::vector<Asn1String> strings;
    std::vector<LibreSslX509NameEntry> entries;
    std::vector<char*> pointers;
    LibreSslStack stack {};
    LibreSslX509Name name {};
};

std::string Allocated(const LibreSslX509Name* name) {
    char* result = X509_NAME_oneline_nid_disambig1_nid_postfix(name, nullptr, 0);
    Require(result != nullptr, "an allocated result");
    std::string text = result;
    free_nid_postfix(result);
    return text;
}

std::string Oneline(const LibreSslX509Name* name, int length) {
    std::vector<char> buffer(static_cast<std::size_t>(length) + 16, 'Z');
    char* result = X509_NAME_oneline_nid_disambig1_nid_postfix(name, buffer.data(), length);
    Require(result == buffer.data(), "a caller buffer is returned");
    return result;
}

void CheckExtendedValidationSubject() {
    const LibreSslAsn1Object country = Decoded(OidCountry);
    const LibreSslAsn1Object organization = Decoded(OidOrganization);
    const LibreSslAsn1Object category = Decoded(OidBusinessCategory);
    const LibreSslAsn1Object jurisdictionCountry = Decoded(OidJurisdictionCountry);
    const LibreSslAsn1Object jurisdictionState = Decoded(OidJurisdictionState);
    const LibreSslAsn1Object jurisdictionLocality = Decoded(OidJurisdictionLocality);
    const LibreSslAsn1Object serial = Decoded(OidSerialNumber);
    const LibreSslAsn1Object commonName = Decoded(OidCommonName);
    Builder subject;
    subject.Add(&country, "US").Add(&organization, "Example Corp").Add(&category, "Private Organization")
        .Add(&jurisdictionCountry, "US").Add(&jurisdictionState, "Delaware").Add(&jurisdictionLocality, "Wilmington")
        .Add(&serial, "1234567").Add(&commonName, "ev.example.com");
    Require(Allocated(subject.Build()) ==
            "/C=US/O=Example Corp/businessCategory=Private Organization/jurisdictionCountryName=US"
            "/jurisdictionStateOrProvinceName=Delaware/jurisdictionLocalityName=Wilmington/serialNumber=1234567"
            "/CN=ev.example.com",
        "the extended validation attributes take their short names from the module table");
    Require(liveBlocks == 0, "the allocated text is the only block and is released");
}

void CheckCallerBuffer() {
    const LibreSslAsn1Object country = Decoded(OidCountry);
    const LibreSslAsn1Object jurisdictionCountry = Decoded(OidJurisdictionCountry);
    Builder pair;
    pair.Add(&country, "US").Add(&jurisdictionCountry, "US");
    LibreSslX509Name* name = pair.Build();
    Require(Oneline(name, 33) == "/C=US/jurisdictionCountryName=US", "a buffer that just fits the module name");
    Require(Oneline(name, 32) == "/C=US", "an entry whose module name does not fit is left out");
}

void CheckShortNameBeforeLongName() {
    const LibreSslAsn1Object sctList = Decoded(OidSctList);
    Builder name;
    name.Add(&sctList, "v");
    Require(Allocated(name.Build()) == "/ct_precert_scts=v", "a module object prints its short name, not the long name of the text fallback");
}

void CheckNidWithoutData() {
    const LibreSslAsn1Object jurisdictionCountry {nullptr, nullptr, 958, 11, reinterpret_cast<const unsigned char*>(std::uintptr_t {0x10}), 0};
    Builder name;
    name.Add(&jurisdictionCountry, "US");
    Require(Allocated(name.Build()) == "/jurisdictionCountryName=US", "a module NID names the entry without reading its OID");
}

void CheckDottedFallback() {
    const LibreSslAsn1Object unknown = Decoded(OidUnknown);
    Builder name;
    name.Add(&unknown, "x");
    Require(Allocated(name.Build()) == "/1.2.3.4=x", "an OID outside the module table prints in dotted form");
    unsigned char longOid[41] {0x2a};
    for (std::size_t index = 1; index < sizeof(longOid); ++index) longOid[index] = 0x7f;
    const LibreSslAsn1Object longObject = Decoded(longOid);
    std::string dotted = "1.2";
    for (int arc = 0; arc < 19; ++arc) dotted += ".127";
    Builder longName;
    longName.Add(&longObject, "y");
    Require(Allocated(longName.Build()) == "/" + dotted + "=y", "the dotted form is cut to the 80-byte text buffer");
}

void CheckAddedObjectsLongOid() {
    Require(OBJ_create_nid_postfix("1.3.6.1.4.1.99999.5", "aps5-name", "AnyPS5 name") > 0, "an added object");
    std::vector<unsigned char> longOid(2048, 0x01);
    longOid[0] = 0x2a;
    const LibreSslAsn1Object longObject {nullptr, nullptr, 0, static_cast<std::int32_t>(longOid.size()), longOid.data(), 0};
    std::string dotted = "1.2";
    for (int arc = 0; arc < 38; ++arc) dotted += ".1";
    Builder name;
    name.Add(&longObject, "w");
    Require(Allocated(name.Build()) == "/" + dotted + "=w", "a 2048-byte OID prints its cut dotted form once objects are added");
    OBJ_cleanup_nid_postfix();
}

void CheckGuestPointers() {
    const auto* unmapped = reinterpret_cast<const unsigned char*>(std::uintptr_t {0x10});
    const LibreSslAsn1Object unreadable {nullptr, nullptr, 0, 3, unmapped, 0};
    Builder name;
    name.Add(&unreadable, "z");
    LibreSslX509Name* built = name.Build();
    char buffer[64] {'Z'};
    errno = 71;
    bool rejected = false;
    try {
        X509_NAME_oneline_nid_disambig1_nid_postfix(built, buffer, sizeof(buffer));
    } catch (const std::runtime_error&) {
        rejected = errno == 71;
    }
    Require(rejected, "unreadable OID bytes are rejected with errno kept");
    Require(buffer[0] == 'Z', "a rejected call leaves the caller buffer unchanged");
    Require(Allocated(nullptr) == "NO X509_NAME", "a null name");
}

void CheckModuleDynamicObjects() {
    OBJ_cleanup_nid_disambig1_nid_postfix();
    const int created = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.31", "aps5-oneline-sn", "AnyPS5 Oneline Long");
    Require(created >= 1056, "module OBJ_create assigns dynamic NID");
    const int longOnly = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.32", nullptr, "AnyPS5 Oneline Long Only");
    Require(longOnly == created + 1, "long-only OBJ_create assigns next dynamic NID");
    const int nameless = OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.33", nullptr, nullptr);
    Require(nameless == longOnly + 1, "nameless OBJ_create assigns next dynamic NID");

    const unsigned char oidDynamicBoth[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x1f};
    const unsigned char oidDynamicLongOnly[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x20};
    const unsigned char oidDynamicNameless[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x21};
    const LibreSslAsn1Object dynamicBoth = Decoded(oidDynamicBoth);
    const LibreSslAsn1Object dynamicLongOnly = Decoded(oidDynamicLongOnly);
    const LibreSslAsn1Object dynamicNameless = Decoded(oidDynamicNameless);

    Builder subject;
    subject.Add(&dynamicBoth, "a").Add(&dynamicLongOnly, "b").Add(&dynamicNameless, "c");
    Require(Allocated(subject.Build()) == "/aps5-oneline-sn=a/AnyPS5 Oneline Long Only=b/1.3.6.1.4.1.99999.33=c",
        "X509_NAME_oneline formats uncached dynamic OIDs using short name first, then formatter fallback");

    const LibreSslAsn1Object cachedBoth {nullptr, nullptr, created, sizeof(oidDynamicBoth), oidDynamicBoth, 0};
    Builder cachedSubject;
    cachedSubject.Add(&cachedBoth, "d");
    Require(Allocated(cachedSubject.Build()) == "/aps5-oneline-sn=d",
        "a cached dynamic NID matching its OID bytes uses its short name");

    const LibreSslAsn1Object mismatchedCached {nullptr, nullptr, created, sizeof(oidDynamicNameless), oidDynamicNameless, 0};
    Builder mismatchedSubject;
    mismatchedSubject.Add(&mismatchedCached, "e");
    Require(Allocated(mismatchedSubject.Build()) == "/1.3.6.1.4.1.99999.33=e",
        "a cached dynamic NID does not match a different OID encoding");

    Require(OBJ_create_nid_disambig1_nid_postfix("1.3.6.1.4.1.99999.34", "", "With empty short name") > nameless,
        "an empty short name can be registered");
    const unsigned char oidEmptyShortName[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x86, 0x8d, 0x1f, 0x22};
    const LibreSslAsn1Object emptyShortName = Decoded(oidEmptyShortName);
    Builder emptySubject;
    emptySubject.Add(&emptyShortName, "z");
    Require(Allocated(emptySubject.Build()) == "/=z", "the supplied empty short name takes precedence");

    OBJ_cleanup_nid_disambig1_nid_postfix();
    Require(Allocated(subject.Build()) == "/1.3.6.1.4.1.99999.31=a/1.3.6.1.4.1.99999.32=b/1.3.6.1.4.1.99999.33=c",
        "uncached dynamic OIDs fall back to dotted form after module OBJ_cleanup");
    Require(Allocated(cachedSubject.Build()) == "/1.3.6.1.4.1.99999.31=d",
        "cached dynamic OIDs fall back to dotted form after module OBJ_cleanup");

}

} // namespace

int main() {
    InitializeHeap();
    CheckExtendedValidationSubject();
    CheckCallerBuffer();
    CheckShortNameBeforeLongName();
    CheckNidWithoutData();
    CheckDottedFallback();
    CheckAddedObjectsLongOid();
    CheckGuestPointers();
    CheckModuleDynamicObjects();
    Require(liveBlocks == 0, "every guest allocation is released");
    std::printf("X509_NAME_oneline checks passed\n");
    return 0;
}
